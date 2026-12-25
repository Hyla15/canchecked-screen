// For the bench only (hooks.h). What each command does is in tools/bench_hooks/README.md.
#include "hooks.h"

#if __has_include("app/own_heat.h")
#include "app/own_heat.h"
#endif

#include <Arduino.h>
#include <Preferences.h>
#include <driver/gpio.h>
#include <esp_attr.h>
#include <esp_private/gpio.h>
#include <esp_heap_caps.h>
#include <esp_rom_gpio.h>
#include <esp_random.h>
#include <esp_rtc_time.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lwip/sockets.h>
#include <soc/gpio_sig_map.h>
#include <soc/usb_serial_jtag_struct.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "app/app_state.h"
#include "app/runtime.h"
#include "net/wifi_manager.h"
#include "storage/fs_util.h"
#if __has_include("app/logs.h")
#include "app/logs.h"
#define BENCH_HAS_LOGS 1
#endif

namespace bench {

std::atomic<bool> trialOn{false};
std::string trial;
std::atomic<size_t> taken{0};
std::atomic<uint32_t> writes{0};
std::atomic<bool> saying{false};  // `bsay on`: tells at once when an alarm begins, and when the RPM is gone or there again
std::atomic<uint32_t> openTo{0};  // the address of the PC that is let in as on the own Wi-Fi

namespace {

constexpr int kSide = 466;
std::string buffer;  // `b+`, and the content of a request

// --- times since the restart that `bboot` asked for ---------------------------------------------

RTC_NOINIT_ATTR uint64_t rtcAskedUs;
RTC_NOINIT_ATTR uint32_t rtcAsked;
constexpr uint32_t kAsked = 0xBE4C4B00u, kAskedSim = 0xBE4C4B01u;
bool timed = false, simBoot = false;
uint64_t askedUs = 0;
std::atomic<uint32_t> appMs{0}, stripMs{0}, pageMs{0}, valueMs{0};

uint32_t sinceAsked() { return timed ? uint32_t((esp_rtc_get_time_us() - askedUs) / 1000) : millis(); }

// --- the display task's rounds --------------------------------------------------------------------

struct Rounds {
    static constexpr size_t kBins = 400;  // of half a millisecond
    uint32_t bins[kBins] = {};
    uint32_t n = 0, longestUs = 0;
    uint64_t sumUs = 0;
    void add(uint32_t us) {
        ++bins[std::min<size_t>(us / 500, kBins - 1)];
        ++n;
        sumUs += us;
        longestUs = std::max(longestUs, us);
    }
    float share(float p) const {  // the time that this share of them stays below, in ms
        uint32_t want = uint32_t(p * n), seen = 0;
        for (size_t i = 0; i < kBins; ++i) {
            seen += bins[i];
            if (seen > want) return (i + 1) * 0.5f;
        }
        return 0;
    }
    uint32_t over(uint32_t us) const {
        uint32_t c = 0;
        for (size_t i = us / 500; i < kBins; ++i) c += bins[i];
        return c;
    }
};
Rounds took, apart;  // how long a round takes; from the start of one to that of the next
uint32_t lastStartUs = 0;
std::atomic<bool> roundsAsked{false}, clearRounds{false};
Rounds tookCopy, apartCopy;
uint32_t lateWrites = 0, lateWritesCopy = 0;  // rounds of over 33 ms in which a piece of a log was written

// The console does not take what the PC sends any more: what the USB port and the console's task are doing.
void watchUsb(uint32_t nowMs) {
    static uint32_t lookedMs = 0, waits = 0;
    if (nowMs - lookedMs < 500) return;
    lookedMs = nowMs;
    if (!USB_SERIAL_JTAG.ep1_conf.serial_out_ep_data_avail) {
        waits = 0;
        return;
    }
    if (++waits % 20 != 4) return;
    const TaskHandle_t console = xTaskGetHandle("console");
    app::logf("[usb] unread for %lu x 0.5 s: ena %lx raw %lx st %lx conf %lx out1 %lx; console task state %d, stack %u", (unsigned long)waits,
              (unsigned long)USB_SERIAL_JTAG.int_ena.val, (unsigned long)USB_SERIAL_JTAG.int_raw.val, (unsigned long)USB_SERIAL_JTAG.int_st.val,
              (unsigned long)USB_SERIAL_JTAG.ep1_conf.val, (unsigned long)USB_SERIAL_JTAG.out_ep1_st.val,
              console ? int(eTaskGetState(console)) : -1, console ? unsigned(uxTaskGetStackHighWaterMark(console)) : 0);
}

// Newer firmware has the chip's sensor itself, and only one can have it.
float chipHeat() {
#if __has_include("app/own_heat.h")
    return app::ownHeat();
#else
    return temperatureRead();
#endif
}

// What the CAN transceiver's lines do: how much of the time they are low (dominant), and how often they change.
void showPins() {
    const CanConfig can = app::getConfig().can;
    const gpio_num_t pins[2] = {gpio_num_t(can.rxPin), gpio_num_t(can.txPin)};
    gpio_input_enable(pins[1]);  // it stays an output as well
    uint32_t low[2] = {}, changes[2] = {}, n = 0;
    int was[2] = {1, 1};
    for (const uint32_t t0 = micros(); micros() - t0 < 200000; ++n) {
        for (int i = 0; i < 2; ++i) {
            const int v = gpio_get_level(pins[i]);
            low[i] += v == 0;
            changes[i] += v != was[i];
            was[i] = v;
        }
    }
    Serial.printf("[pins] RX low %.1f %%, %lu changes; TX low %.1f %%, %lu changes in 200 ms\n", 100.0 * low[0] / n, (unsigned long)changes[0],
                  100.0 * low[1] / n, (unsigned long)changes[1]);
}

// --- what the panel shows ------------------------------------------------------------------------------

std::atomic<uint16_t*> shadow{nullptr};
std::atomic<bool> again{false};
uint16_t* shot = nullptr;
std::atomic<bool> wanted{false};

int nibble(char c) { return c <= '9' ? c - '0' : (c | 32) - 'a' + 10; }

void out(const char* s, size_t n) {
    while (n > 0) {
        const size_t k = Serial.write(reinterpret_cast<const uint8_t*>(s), n);
        s += k;
        n -= k;
        if (n > 0) delay(1);
    }
}

// --- requests to the dashboard's own web server --------------------------------------------------------

struct Answer {
    std::string status;
    size_t bytes = 0;
    uint32_t ms = 0;
};
enum class Show { Nothing, Text, Hex };

Answer request(const char* method, const char* path, Show show, size_t cutAt = 0, std::string* keep = nullptr) {
    Answer a;
    const uint32_t t0 = millis();
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in to = {};
    to.sin_family = AF_INET;
    to.sin_port = htons(80);
    to.sin_addr.s_addr = inet_addr("127.0.0.1");
    timeval wait = {4, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
    if (connect(fd, reinterpret_cast<sockaddr*>(&to), sizeof to) != 0) {
        close(fd);
        a.status = "no connection";
        return a;
    }
    const bool content = !strcmp(method, "POST") || !strcmp(method, "PUT");
    const std::string body = content ? buffer : std::string();
    char head[400];
    const int n = snprintf(head, sizeof head,
                           "%s %s HTTP/1.1\r\nHost: 192.168.4.1\r\nContent-Type: application/json\r\nContent-Length: %u\r\n\r\n",
                           method, path, unsigned(body.size()));
    send(fd, head, n, 0);
    const size_t whole = cutAt > 0 ? std::min(cutAt, body.size()) : body.size();
    for (size_t at = 0; at < whole;) {
        const int k = send(fd, body.data() + at, std::min<size_t>(whole - at, 4096), 0);
        if (k <= 0) break;
        at += size_t(k);
    }
    if (cutAt > 0) shutdown(fd, SHUT_WR);

    static char* const data = static_cast<char*>(heap_caps_malloc(2048, MALLOC_CAP_SPIRAM));
    static char* const line = static_cast<char*>(heap_caps_malloc(4097, MALLOC_CAP_SPIRAM));
    std::string start, tail;
    bool inBody = false, chunked = false;
    long length = -1;
    for (int k; (k = recv(fd, data, 2048, 0)) > 0;) {
        const char* p = data;
        size_t len = size_t(k);
        if (!inBody) {
            start.append(data, len);
            const size_t end = start.find("\r\n\r\n");
            if (end == std::string::npos) continue;
            inBody = true;
            const size_t cl = start.find("Content-Length: ");
            if (cl != std::string::npos && cl < end) length = atol(start.c_str() + cl + 16);
            chunked = length < 0;
            a.status = start.substr(9, start.find('\r') - 9);
            start.erase(0, end + 4);
            p = start.data();
            len = start.size();
        }
        a.bytes += len;
        if (keep != nullptr) keep->append(p, len);
        tail.append(p, len);
        if (tail.size() > 7) tail.erase(0, tail.size() - 7);
        if (show == Show::Text) out(p, len);
        if (show == Show::Hex) {
            for (size_t i = 0; i < len; ++i) sprintf(line + 2 * i, "%02x", uint8_t(p[i]));
            out(line, 2 * len);
            out("\n", 1);
        }
        if (chunked ? tail == "\r\n0\r\n\r\n" || tail == "0\r\n\r\n" : long(a.bytes) >= length) break;
    }
    close(fd);
    a.ms = millis() - t0;
    return a;
}

void tell(const Answer& a) {
    Serial.printf("\n[end %s, %u bytes in %lu ms]\n", a.status.c_str(), unsigned(a.bytes), (unsigned long)a.ms);
}

// --- how busy the cores are ---------------------------------------------------------------------------------

std::string lastLoad = "[load] none";  // for a script that had closed the port meanwhile

void showLoad(uint32_t seconds) {
    static std::vector<TaskStatus_t> before, after;
    const auto take = [](std::vector<TaskStatus_t>& to) {
        to.resize(uxTaskGetNumberOfTasks() + 4);
        configRUN_TIME_COUNTER_TYPE total = 0;
        to.resize(uxTaskGetSystemState(to.data(), to.size(), &total));
        return total;
    };
    const auto t0 = take(before);
    vTaskDelay(pdMS_TO_TICKS(seconds * 1000));
    const auto t1 = take(after);
    const float all = float(t1 - t0);
    std::vector<std::pair<float, std::string>> share;
    float idle[2] = {0, 0};
    for (const TaskStatus_t& t : after) {
        for (const TaskStatus_t& b : before) {
            if (b.xHandle != t.xHandle) continue;
            const float part = 100.0f * float(t.ulRunTimeCounter - b.ulRunTimeCounter) / all;
            if (!strcmp(t.pcTaskName, "IDLE0")) idle[0] = part;
            else if (!strcmp(t.pcTaskName, "IDLE1")) idle[1] = part;
            else if (part >= 0.05f) share.push_back({part, t.pcTaskName});
        }
    }
    std::sort(share.rbegin(), share.rend());
    char part[64];
    snprintf(part, sizeof part, "[load] core0 %.1f %% core1 %.1f %% busy; chip %.1f C;", 100 - idle[0], 100 - idle[1], chipHeat());
    lastLoad = part;
    for (const auto& s : share) {
        snprintf(part, sizeof part, " %s %.1f", s.second.c_str(), s.first);
        lastLoad += part;
    }
    Serial.println(lastLoad.c_str());
}

void showRounds() {
    roundsAsked.store(true);
    for (int i = 0; i < 300 && roundsAsked.load(); ++i) delay(5);
    const Rounds &t = tookCopy, &a = apartCopy;
    if (a.n == 0) {
        Serial.println("[rounds] none");
        return;
    }
    Serial.printf("[rounds] n %lu rate %.2f took p50 %.1f p95 %.1f p99 %.1f max %.1f over33 %lu over25 %lu over20 %lu over16 %lu "
                  "apart p1 %.1f p50 %.1f p95 %.1f p99 %.1f max %.1f over40 %lu over50 %lu latewrites %lu\n",
                  (unsigned long)a.n, 1e6 * a.n / double(a.sumUs), t.share(0.5f), t.share(0.95f), t.share(0.99f),
                  t.longestUs / 1000.0, (unsigned long)t.over(33000), (unsigned long)t.over(25000), (unsigned long)t.over(20000),
                  (unsigned long)t.over(16500), a.share(0.01f), a.share(0.5f), a.share(0.95f), a.share(0.99f), a.longestUs / 1000.0,
                  (unsigned long)t.over(40000), (unsigned long)t.over(50000), (unsigned long)lateWritesCopy);
}

// What is in use of the internal memory, by the size of the blocks.
void showHeap() {
    static constexpr size_t kEnds[] = {32, 64, 128, 256, 512, 1024, 2048, 3072, 4096, 6144, 9000, 20000, SIZE_MAX};
    static constexpr size_t kBins = sizeof kEnds / sizeof kEnds[0];
    struct Bins {
        uint32_t n[kBins] = {}, bytes[kBins] = {};
    } used;
    heap_caps_walk(MALLOC_CAP_INTERNAL, [](walker_heap_into_t, walker_block_info_t block, void* to) {
        if (!block.used) return true;
        size_t i = 0;
        while (block.size > kEnds[i]) ++i;
        ++static_cast<Bins*>(to)->n[i];
        static_cast<Bins*>(to)->bytes[i] += block.size;
        return true;
    }, &used);
    Serial.printf("[heap] free %u, largest %u;", unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)), unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
    for (size_t i = 0; i < kBins; ++i) {
        if (used.n[i]) Serial.printf(" to %u: %lu x, %lu;", unsigned(std::min<size_t>(kEnds[i], 99999)), (unsigned long)used.n[i], (unsigned long)used.bytes[i]);
    }
    Serial.println();
}

void showPanel() {
    wanted.store(true);
    for (int i = 0; i < 100 && wanted.load(); ++i) delay(10);
    static char* const line = static_cast<char*>(heap_caps_malloc(kSide * 4 + 2, MALLOC_CAP_SPIRAM));
    static const char* const digits = "0123456789abcdef";
    for (int y = 0; y < kSide; ++y) {
        char* o = line;
        const uint8_t* p = reinterpret_cast<const uint8_t*>(shot + y * kSide);
        for (int i = 0; i < kSide * 2; ++i) {
            *o++ = digits[p[i] >> 4];
            *o++ = digits[p[i] & 15];
        }
        *o++ = '\n';
        out(line, size_t(o - line));
    }
    Serial.println("[shot]");
}

}  // namespace

bool openFor(uint32_t peer) {  // 0: for anybody at all?
    static const bool read = [] {
        Preferences p;
        if (p.begin("bench", true)) openTo.store(p.getUInt("open", 0));
        return true;
    }();
    return read && openTo.load() != 0 && (peer == 0 || peer == openTo.load());
}

bool simProfile() { return simBoot || trialOn.load(); }

size_t extmem(size_t built) {
    Preferences p;
    const size_t tried = p.begin("bench", true) ? p.getUInt("ext", 0) : 0;
    return tried ? tried : built;
}

void started() {
    timed = esp_reset_reason() == ESP_RST_SW && (rtcAsked == kAsked || rtcAsked == kAskedSim);
    simBoot = timed && rtcAsked == kAskedSim;
    askedUs = rtcAskedUs;
    rtcAsked = 0;
    appMs.store(sinceAsked());
    Preferences p;
    if (p.begin("bench", true)) saying.store(p.getBool("say", false));
}

void strip(const uint16_t* px, int x, int y, int w, int h) {
    if (stripMs.load(std::memory_order_relaxed) == 0) stripMs.store(sinceAsked());
    uint16_t* const s = shadow.load(std::memory_order_relaxed);
    if (s == nullptr) return;
    for (int r = 0; r < h; ++r) {
        if (y + r >= 0 && y + r < kSide && x >= 0 && x + w <= kSide) memcpy(s + (y + r) * kSide + x, px + r * w, size_t(w) * 2);
    }
}

bool drawAgain() { return again.exchange(false); }

void flushed() {
    if (pageMs.load(std::memory_order_relaxed) == 0) pageMs.store(sinceAsked());
    if (valueMs.load(std::memory_order_relaxed) == 0) {
        const uint32_t now = millis();
        const auto rt = app::runtime();
        for (size_t slot = 0; rt && slot < rt->profile.catalog.fromCan(); ++slot) {
            if (app::values.read(slot, now, app::kStaleAfterMs).state != dash::ValueState::Fresh) continue;
            valueMs.store(sinceAsked());
            break;
        }
    }
    if (!wanted.load(std::memory_order_relaxed) || shadow.load() == nullptr) return;
    memcpy(shot, shadow.load(), kSide * kSide * 2);
    wanted.store(false);
}

void sayValues() {
    static bool there = false;
    if (!saying.load(std::memory_order_relaxed)) return;
    const auto rt = app::runtime();
    const int slot = rt ? rt->profile.catalog.findChannel(dash::Channel::Rpm) : -1;
    const uint32_t now = millis();
    const bool fresh = slot >= 0 && app::values.read(size_t(slot), now, app::kStaleAfterMs).state == dash::ValueState::Fresh;
    if (std::exchange(there, fresh) != fresh) Serial.printf("[say] values %s at %lu\n", fresh ? "there" : "gone", (unsigned long)now);
}

void alarm(const std::string& text, uint32_t nowMs) {
    if (saying.load()) Serial.printf("[say] alarm %s at %lu\n", text.c_str(), (unsigned long)nowMs);
}

void updated(uint32_t startUs, uint32_t tookUs) {
    if (clearRounds.exchange(false)) {
        took = Rounds{};
        apart = Rounds{};
        lastStartUs = 0;
    }
    watchUsb(millis());
    sayValues();
    took.add(tookUs);
    static uint32_t written = 0;
    const uint32_t now = writes.load(std::memory_order_relaxed);
    if (tookUs > 33000 && now != written) ++lateWrites;
    written = now;
    if (lastStartUs != 0) apart.add(startUs - lastStartUs);
    lastStartUs = startUs;
    if (!roundsAsked.load(std::memory_order_relaxed)) return;
    tookCopy = took;
    apartCopy = apart;
    lateWritesCopy = std::exchange(lateWrites, 0);
    took = Rounds{};
    apart = Rounds{};
    roundsAsked.store(false);
}

// Keeps the interrupts of the CAN task's core off for 1 ms to `mostUs`, `times` times: what an erase of the flash does.
void blockCan(uint32_t mostUs, uint32_t times) {
    struct Job {
        uint32_t mostUs, times;
        TaskHandle_t waits;
    } job{std::max<uint32_t>(mostUs, 1001), times, xTaskGetCurrentTaskHandle()};
    xTaskCreatePinnedToCore([](void* arg) {
        const Job& job = *static_cast<const Job*>(arg);
        for (uint32_t i = 0; i < job.times; ++i) {
            // Often twice, with only so much time in between that the buffer is emptied.
            for (uint32_t n = 1 + esp_random() % 2; n > 0; --n) {
                const uint32_t us = 1000 + esp_random() % (job.mostUs - 1000);
                portDISABLE_INTERRUPTS();
                const int64_t until = esp_timer_get_time() + us;
                while (esp_timer_get_time() < until) {}
                portENABLE_INTERRUPTS();
                if (n > 1) delayMicroseconds(esp_random() % 1000);
            }
            vTaskDelay(pdMS_TO_TICKS(2 + esp_random() % 8));
        }
        xTaskNotifyGive(job.waits);
        vTaskDelete(nullptr);
    }, "block", 3072, &job, 21, nullptr, 1);
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    Serial.printf("[block] %lu times\n", (unsigned long)times);
}

// `bcontact <open us> <closed us>`: the dashboard's own contact is bad for five seconds. For about so long at a time (half to one and a half
// times it) it does not see the bus, while what it sends, error frames, does get there: the worst for the ECU.
void badContact(uint32_t openUs, uint32_t closedUs) {
    static esp_timer_handle_t timer = nullptr;
    static uint32_t open, closed;
    static int64_t until;
    static volatile bool cut;
    open = std::max<uint32_t>(openUs, 60);
    closed = std::max<uint32_t>(closedUs, 60);
    until = esp_timer_get_time() + 5000000;
    cut = false;
    if (timer == nullptr) {
        const esp_timer_create_args_t args = {[](void*) {
            const bool over = esp_timer_get_time() > until;
            cut = !cut && !over;
            esp_rom_gpio_connect_in_signal(cut ? GPIO_MATRIX_CONST_ONE_INPUT : app::getConfig().can.rxPin, TWAI_RX_IDX, false);
            const uint32_t us = cut ? open : closed;
            if (!over) esp_timer_start_once(timer, us / 2 + esp_random() % us);
        }, nullptr, ESP_TIMER_TASK, "contact", true};
        esp_timer_create(&args, &timer);
    }
    esp_timer_stop(timer);
    esp_timer_start_once(timer, 100);
    Serial.println("[contact] bad for five seconds");
}

bool command(const char* name, char* a1, char* a2) {
    const auto is = [name](const char* word) { return strcmp(name, word) == 0; };
    if (is("b+") && a1) {
        for (const char* p = a1; p[0] && p[1]; p += 2) buffer.push_back(char(nibble(p[0]) << 4 | nibble(p[1])));
        Serial.printf("ok %u\n", unsigned(buffer.size()));
    } else if (is("bclear")) {
        buffer.clear();
        Serial.println("ok 0");
    } else if (is("btrial")) {
        trialOn.store(a1 && !strcmp(a1, "on"));
        trial = buffer;
        std::string err;
        app::reloadRuntime(err);
        clearRounds.store(true);
        Serial.printf("trial %d %s\n", int(trialOn.load()), err.c_str());
    } else if (is("bget") && a1) {
        tell(request("GET", a1, Show::Text));
    } else if (is("bhex") && a1) {
        tell(request("GET", a1, Show::Hex));
    } else if (is("btime") && a1) {
        tell(request("GET", a1, Show::Nothing));
    } else if (is("bdel") && a1) {
        tell(request("DELETE", a1, Show::Text));
    } else if (is("bpost") && a1) {
        tell(request("POST", a1, Show::Text));
    } else if (is("bput") && a1) {
        tell(request("PUT", a1, Show::Text));
    } else if (is("bcut") && a1 && a2) {
        tell(request("PUT", a1, Show::Text, size_t(atoi(a2)) * 1024));
    } else if (is("bkeep") && a1) {
        std::string kept;
        request("GET", a1, Show::Nothing, 0, &kept);
        buffer.swap(kept);
        Serial.printf("kept %u\n", unsigned(buffer.size()));
    } else if (is("bfill") && a1) {
        buffer.assign(size_t(atoi(a1)) * 1024, 'x');
        Serial.printf("filled %u\n", unsigned(buffer.size()));
    } else if (is("bloop") && a1 && a2) {
        const uint32_t t0 = millis();
        int n = 0;
        size_t bytes = 0;
        while (millis() - t0 < uint32_t(atoi(a2)) * 1000) {
            bytes += request("GET", a1, Show::Nothing).bytes;
            ++n;
        }
        Serial.printf("[loop %d requests, %u KB]\n", n, unsigned(bytes / 1024));
    } else if (is("btake") && a1) {
        taken.store(0);
        const size_t f = storage::freeBytes(), k = size_t(std::max(0, atoi(a1))) * 1024;
        taken.store(atoi(a1) < 0 || f < k ? 0 : f - k);
        Serial.printf("free %u KB, really %u\n", unsigned(storage::freeBytes() / 1024), unsigned(f / 1024));
    } else if (is("bspoil") && a1) {
        const std::string path = a1, kept = path + ".kept";
        std::string whole;
        if (storage::readFile(kept.c_str(), whole)) {
            const bool ok = storage::writeFileAtomic(path.c_str(), whole) && storage::removeFile(kept.c_str());
            Serial.printf("[spoil] %s\n", ok ? "back as it was" : "NOT put back");
        } else if (storage::readFile(path.c_str(), whole) && storage::writeFileAtomic(kept.c_str(), whole)) {
            const bool ok = storage::writeFileAtomic(path.c_str(), whole.substr(0, whole.size() / 2));
            Serial.printf("[spoil] %s: %u of %u bytes left\n", ok ? "done" : "FAILED", unsigned(whole.size() / 2), unsigned(whole.size()));
        } else {
            Serial.println("[spoil] no such file");
        }
    } else if (is("brecord") && a1) {
        logs::record(!strcmp(a1, "on"));
        Serial.printf("[record] %s\n", logs::recording() ? "on" : "off");
    } else if (is("bsize") && a1) {
        Serial.printf("[size] %ld\n", long(storage::storedSize(a1)));
    } else if (is("bsay") && a1) {
        saying.store(!strcmp(a1, "on"));
        Preferences p;
        if (p.begin("bench", false)) p.putBool("say", saying.load());
        Serial.println(saying.load() ? "[say] on, also after a restart" : "[say] off");
    } else if (is("bload")) {
        if (a1 && !strcmp(a1, "last")) Serial.println(lastLoad.c_str());
        else showLoad(uint32_t(a1 ? std::max(1, atoi(a1)) : 5));
    } else if (is("bext") && a1) {
        Preferences p;
        if (p.begin("bench", false)) p.putUInt("ext", strtoul(a1, nullptr, 10));
        Serial.println("[ext] from the next restart on malloc() takes what is larger than that from PSRAM; 0: as built");
    } else if (is("bblock") && a1 && a2) {
        blockCan(uint32_t(atoi(a1)), uint32_t(atoi(a2)));
    } else if (is("bcontact") && a1 && a2) {
        badContact(uint32_t(atoi(a1)), uint32_t(atoi(a2)));
    } else if (is("bpins")) {
        showPins();
    } else if (is("bheap")) {
        showHeap();
    } else if (is("brounds")) {
        showRounds();
    } else if (is("bboot")) {
        rtcAsked = a1 && !strcmp(a1, "me442") ? kAskedSim : kAsked;
        rtcAskedUs = esp_rtc_get_time_us();
        ESP.restart();
    } else if (is("btimes")) {
        Serial.printf("[times] app %lu first strip %lu page %lu values %lu ms since the %s\n", (unsigned long)appMs.load(),
                      (unsigned long)stripMs.load(), (unsigned long)pageMs.load(), (unsigned long)valueMs.load(),
                      timed ? "restart" : "start of the program");
    } else if (is("bopen") && a1) {
        const uint32_t to = ntohl(inet_addr(a1));
        openFor(0);
        openTo.store(to == INADDR_NONE ? 0 : to);
        Preferences p;
        if (p.begin("bench", false)) p.putUInt("open", openTo.load());
        Serial.printf("[open] %s\n", openTo.load() ? "for that address, also after a restart" : "for nobody");
    } else if (is("bpage") && a1) {
        // Opens the page on the home network with this password, as the Network tab does on the dashboard's own Wi-Fi.
        const std::string json = std::string("{\"page\":{\"open\":true,\"password\":\"") + a1 + "\"}}";
        std::string err;
        Serial.printf("[page] %s\n", net::change(json.data(), json.size(), err) ? "open" : err.c_str());
    } else if (is("bshadow")) {
        if (shot == nullptr) {
            shot = static_cast<uint16_t*>(heap_caps_calloc(kSide * kSide, 2, MALLOC_CAP_SPIRAM));
            shadow.store(static_cast<uint16_t*>(heap_caps_calloc(kSide * kSide, 2, MALLOC_CAP_SPIRAM)));
        }
        again.store(true);  // the copy only has what is drawn from now on
        Serial.println("ok");
    } else if (is("bshot") && shot != nullptr) {
        showPanel();
    } else {
        return false;
    }
    return true;
}

}  // namespace bench
