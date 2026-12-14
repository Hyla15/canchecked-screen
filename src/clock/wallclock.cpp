#include "wallclock.h"

#include <Arduino.h>
#include <Wire.h>
#include <esp_sntp.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <sys/time.h>

#include <atomic>
#include <cstdlib>

#include "app/app_state.h"
#include "dashcore/clock_util.h"
#include "dashcore/ms_time.h"

namespace wallclock {
namespace {

// The board's I2C bus (touch, IMU and RTC; see docs/hardware.md) and the PCF85063.
constexpr int kSdaPin = 47;
constexpr int kSclPin = 48;
constexpr uint32_t kI2cHz = 400000;
constexpr uint8_t kRtcAddress = 0x51;
constexpr uint8_t kRegControl1 = 0x00;
constexpr uint8_t kRegSeconds = 0x04;
constexpr uint8_t kControl1Stop = 0x20;

// The internet's time wins over the phone's for this long after a sync.
constexpr uint32_t kInternetTrustMs = 24u * 3600u * 1000u;
// A smaller difference to the phone is left alone (the request itself takes some time).
constexpr int64_t kPhoneToleranceMs = 1000;

std::atomic<bool> timeValid{false};
std::atomic<uint8_t> source{uint8_t(Source::None)};
std::atomic<uint32_t> setAtMs{0};
std::atomic<bool> rtcFound{false};
std::atomic<bool> rtcKept{false};
std::atomic<bool> rtcWritePending{false};

SemaphoreHandle_t tzMutex = nullptr;
std::string tzWanted;  // guarded by tzMutex
std::string zoneName;  // guarded by tzMutex
std::atomic<uint32_t> tzGeneration{1};

bool sntpStarted = false;  // net task only
bool hadInternet = false;  // net task only

int64_t nowEpochMs() {
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return int64_t(tv.tv_sec) * 1000 + tv.tv_usec / 1000;
}

void setSystemTime(int64_t epochMs) {
    struct timeval tv;
    tv.tv_sec = time_t(epochMs / 1000);
    tv.tv_usec = suseconds_t((epochMs % 1000) * 1000);
    settimeofday(&tv, nullptr);
}

void markSet(Source s) {
    source.store(uint8_t(s));
    setAtMs.store(millis());
    timeValid.store(true);
}

bool rtcRead(uint8_t reg, uint8_t* out, size_t n) {
    Wire.beginTransmission(kRtcAddress);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom(kRtcAddress, uint8_t(n)) != n) return false;
    for (size_t i = 0; i < n; ++i) out[i] = uint8_t(Wire.read());
    return true;
}

bool rtcWrite(uint8_t reg, const uint8_t* data, size_t n) {
    Wire.beginTransmission(kRtcAddress);
    Wire.write(reg);
    Wire.write(data, n);
    return Wire.endTransmission() == 0;
}

// Net task: the system time into the RTC, in UTC.
void writeRtc() {
    uint8_t control = 0;
    if (rtcRead(kRegControl1, &control, 1) && (control & kControl1Stop)) {
        control = uint8_t(control & ~kControl1Stop);  // the clock must run
        rtcWrite(kRegControl1, &control, 1);
    }
    uint8_t regs[dash::kRtcRegCount];
    dash::rtcEncode(nowEpochMs() / 1000, regs);
    if (!rtcWrite(kRegSeconds, regs, sizeof regs)) app::logf("[clock] could not write the RTC");
}

// SNTP's callback (lwIP thread): only flags.
void onSntpSync(struct timeval*) {
    markSet(Source::Internet);
    rtcWritePending.store(true);
}

void startSntp() {
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_setservername(1, "time.google.com");
    sntp_set_time_sync_notification_cb(onSntpSync);
    esp_sntp_init();
}

void saveZone(const std::string& tz, const std::string& zone) {
    struct Change {
        const std::string* tz;
        const std::string* zone;
    } change{&tz, &zone};
    if (!app::updateConfig(
            [](DeviceConfig& c, void* ctx) {
                const Change* ch = static_cast<const Change*>(ctx);
                c.clock.tz = *ch->tz;
                c.clock.zone = *ch->zone;
            },
            &change)) {
        app::logf("[clock] could not save the time zone");
    }
}

}  // namespace

const char* sourceName(Source s) {
    switch (s) {
        case Source::Rtc: return "rtc";
        case Source::Phone: return "phone";
        case Source::Internet: return "internet";
        case Source::None: break;
    }
    return "none";
}

void begin(const DeviceConfig& cfg) {
    tzMutex = xSemaphoreCreateMutex();
    tzWanted = dash::validTimeZone(cfg.clock.tz) ? cfg.clock.tz : "";
    zoneName = cfg.clock.zone;

    if (!Wire.begin(kSdaPin, kSclPin, kI2cHz)) {
        Serial.println("Clock:   I2C did not start; no RTC");
        return;
    }
    uint8_t regs[dash::kRtcRegCount];
    if (!rtcRead(kRegSeconds, regs, sizeof regs)) {
        Serial.println("Clock:   no RTC found; the time comes from the phone or the internet");
        return;
    }
    rtcFound.store(true);
    int64_t epoch = 0;
    if (!dash::rtcDecode(regs, epoch)) {
        Serial.println("Clock:   the RTC lost the time (no backup battery?); waiting for the phone or the internet");
        return;
    }
    setSystemTime(epoch * 1000);
    markSet(Source::Rtc);
    rtcKept.store(true);
    Serial.printf("Clock:   time from the RTC, zone %s\n", zoneName.empty() ? "UTC" : zoneName.c_str());
}

void loop(uint32_t, bool internet) {
    if (internet && !sntpStarted) {
        startSntp();
        sntpStarted = true;
    } else if (internet && !hadInternet && sntpStarted) {
        esp_sntp_restart();  // back online: sync now rather than at the next poll
    }
    hadInternet = internet;

    if (rtcWritePending.exchange(false) && rtcFound.load()) writeRtc();
}

bool valid() { return timeValid.load(); }

bool localNow(struct tm& out) {
    if (!timeValid.load()) return false;
    static uint32_t applied = 0;
    const uint32_t gen = tzGeneration.load();
    if (gen != applied) {
        xSemaphoreTake(tzMutex, portMAX_DELAY);
        const std::string tz = tzWanted;
        xSemaphoreGive(tzMutex);
        setenv("TZ", tz.empty() ? "UTC0" : tz.c_str(), 1);
        tzset();
        applied = gen;
    }
    const time_t now = time(nullptr);
    localtime_r(&now, &out);
    return true;
}

bool setFromPhone(int64_t epochMs, const std::string& tz, const std::string& zone, std::string& err) {
    if (epochMs < dash::daysFromCivil(dash::kRtcMinYear, 1, 1) * 86400LL * 1000 ||
        epochMs > dash::daysFromCivil(2099, 12, 31) * 86400LL * 1000) {
        err = "The phone's clock is not set.";
        return false;
    }
    if (!tz.empty() && !dash::validTimeZone(tz)) {
        err = "Unknown time zone.";
        return false;
    }
    if (zone.size() > 64) {
        err = "Time zone name too long.";
        return false;
    }

    const bool internetFresh = Source(source.load()) == Source::Internet &&
                               !dash::msElapsed(millis(), setAtMs.load(), kInternetTrustMs);
    if (!timeValid.load() || !internetFresh) {
        const int64_t diff = epochMs - nowEpochMs();
        if (!timeValid.load() || diff > kPhoneToleranceMs || diff < -kPhoneToleranceMs) {
            setSystemTime(epochMs);
            markSet(Source::Phone);
            rtcWritePending.store(true);
            app::logf("[clock] time set by the phone (it was %s)",
                      timeValid.load() ? "off by more than a second" : "unknown");
        }
    }

    if (!tz.empty()) {
        xSemaphoreTake(tzMutex, portMAX_DELAY);
        const bool changed = tz != tzWanted || zone != zoneName;
        if (changed) {
            tzWanted = tz;
            zoneName = zone;
            tzGeneration.fetch_add(1);
        }
        xSemaphoreGive(tzMutex);
        if (changed) {
            app::logf("[clock] time zone %s (%s)", zone.c_str(), tz.c_str());
            saveZone(tz, zone);
        }
    }
    return true;
}

Status status() {
    Status s;
    s.valid = timeValid.load();
    s.source = Source(source.load());
    s.epochMs = s.valid ? nowEpochMs() : 0;
    s.setAgoS = s.source == Source::None ? 0 : dash::msAge(millis(), setAtMs.load()) / 1000;
    xSemaphoreTake(tzMutex, portMAX_DELAY);
    s.tz = tzWanted;
    s.zone = zoneName;
    xSemaphoreGive(tzMutex);
    s.rtcFound = rtcFound.load();
    s.rtcKept = rtcKept.load();
    return s;
}

}  // namespace wallclock
