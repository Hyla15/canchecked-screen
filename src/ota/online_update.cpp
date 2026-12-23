#include "online_update.h"

#include <Arduino.h>
#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <freertos/FreeRTOS.h>
#include <mbedtls/platform.h>
#include <mbedtls/sha256.h>
#include <strings.h>

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "app/app_state.h"
#include "app/lock.h"
#include "app/firmware_info.h"
#include "app/safe_mode.h"
#include "dashcore/ms_time.h"
#include "dashcore/release_info.h"
#include "net/wifi_manager.h"
#include "ota.h"

#ifndef RELEASE_REPO
#define RELEASE_REPO "Hyla15/canchecked-screen"
#endif

namespace online {
namespace {

enum class State : uint8_t { Idle, Checking, UpToDate, Available, NoRelease, Downloading, Installed, Failed };

const char* stateName(State s) {
    switch (s) {
        case State::Idle: return "idle";
        case State::Checking: return "checking";
        case State::UpToDate: return "upToDate";
        case State::Available: return "available";
        case State::NoRelease: return "noRelease";
        case State::Downloading: return "downloading";
        case State::Installed: return "installed";
        case State::Failed: return "failed";
    }
    return "idle";
}

enum class Job : uint8_t { Check, Install };

constexpr uint32_t kFirstCheckDelayMs = 10000;            // after the internet came up
constexpr uint32_t kRecheckMs = 12UL * 3600UL * 1000UL;   // twice a day
constexpr uint32_t kRetryMs = 30UL * 60UL * 1000UL;       // after a failed automatic check
constexpr uint32_t kLookEveryMs = 1000;                   // how often loop() looks at Wi-Fi
constexpr size_t kMaxReleaseJson = 96 * 1024;
constexpr size_t kChunk = 4096;
constexpr int kTimeoutMs = 15000;
constexpr uint32_t kTaskStack = 12 * 1024;
constexpr UBaseType_t kTaskPriority = 3;  // below the net task and the web server
constexpr uint32_t kRestartAfterInstallMs = 3000;  // the page polls every 2 s: let it see "installed"
// A download that breaks off (weak Wi-Fi) continues where it stopped, with a new request for
// the rest. It fails after this many requests in a row that brought nothing.
constexpr int kMaxTriesWithoutProgress = 6;
constexpr uint32_t kFirstRetryWaitMs = 2000;  // doubles per try without progress
constexpr uint32_t kMaxRetryWaitMs = 15000;
constexpr uint32_t kWaitForWifiMs = 60000;    // for the home network to come back

SemaphoreHandle_t mutex = nullptr;  // guards the fields below
State state = State::Idle;
bool manualCheck = false;   // the running check was asked for by the user
dash::ReleaseInfo latest;   // the release the last check found (Available, Downloading)
std::string message;        // for Failed and NoRelease
uint32_t checkedAtMs = 0;   // millis() of the last finished check, 0 = never
bool lastCheckFailed = false;

std::atomic<bool> taskRunning{false};
std::atomic<uint32_t> received{0};
std::atomic<uint32_t> total{0};
std::atomic<uint32_t> resumes{0};     // times the download continued after a break
std::atomic<bool> retrying{false};    // waiting to continue after a break
uint32_t connectedSinceMs = 0;  // net task only
uint32_t lastLookMs = 0;        // net task only
Job job = Job::Check;           // set before the task starts

// Guards the state above for the tasks that share it.
struct Lock : app::Lock {
    Lock() : app::Lock(mutex) {}
};

bool haveInternet() { return net::status().sta == net::StaState::Connected; }

void setState(State s, const std::string& msg = std::string()) {
    Lock l;
    state = s;
    message = msg;
}

std::string userAgent() { return std::string(fwinfo::kApp) + "/" + fwinfo::version(); }

// One HTTPS request that follows redirects (GitHub sends downloads to another host).
class Request {
public:
    ~Request() {
        if (c_ != nullptr) {
            esp_http_client_close(c_);
            esp_http_client_cleanup(c_);
        }
    }

    // Sends a GET and reads the headers. Returns the HTTP status, or -1 with error().
    // `from` > 0 asks for the file from that byte on (a download that broke off).
    int open(const std::string& url, const char* accept, uint32_t from = 0) {
        esp_http_client_config_t cfg = {};
        cfg.url = url.c_str();
        cfg.crt_bundle_attach = esp_crt_bundle_attach;  // the CA certificates in the firmware
        cfg.timeout_ms = kTimeoutMs;
        // Over 4096 bytes: malloc() takes those from PSRAM. The check comes while the pages start.
        cfg.buffer_size = 4608;     // response headers: GitHub sends long ones
        cfg.buffer_size_tx = 4608;  // the request line: download addresses are long
        cfg.max_redirection_count = 5;
        cfg.keep_alive_enable = false;
        cfg.event_handler = onEvent;
        cfg.user_data = this;
        c_ = esp_http_client_init(&cfg);
        if (c_ == nullptr) return fail("Out of memory.");
        const std::string ua = userAgent();
        esp_http_client_set_header(c_, "User-Agent", ua.c_str());  // GitHub refuses requests without one
        esp_http_client_set_header(c_, "Accept", accept);
        // Kept for every redirect: github.com ignores it, its download server answers 206.
        const std::string range = "bytes=" + std::to_string(from) + "-";
        if (from > 0) esp_http_client_set_header(c_, "Range", range.c_str());
        for (int hop = 0; hop <= 5; ++hop) {
            contentRange_.clear();
            const esp_err_t err = esp_http_client_open(c_, 0);
            if (err != ESP_OK) {
                return fail(err == ESP_ERR_HTTP_CONNECT ? "Cannot reach GitHub. Does the network have internet?"
                                                        : std::string("Connecting to GitHub failed: ") + esp_err_to_name(err));
            }
            length_ = esp_http_client_fetch_headers(c_);
            const int status = esp_http_client_get_status_code(c_);
            if (status != 301 && status != 302 && status != 303 && status != 307 && status != 308) return status;
            char sink[256];
            while (esp_http_client_read(c_, sink, sizeof sink) > 0) {
            }
            if (esp_http_client_set_redirection(c_) != ESP_OK) return fail("GitHub sent a broken redirect.");
            esp_http_client_close(c_);
        }
        return fail("GitHub redirected too often.");
    }

    // Reads up to `len` bytes: > 0 data, 0 end, < 0 error.
    int read(char* buf, int len) { return esp_http_client_read(c_, buf, len); }
    bool complete() { return esp_http_client_is_complete_data_received(c_); }
    int64_t length() const { return length_; }
    const std::string& contentRange() const { return contentRange_; }  // "" if none
    const std::string& error() const { return error_; }

private:
    int fail(const std::string& message) {
        error_ = message;
        return -1;
    }

    static esp_err_t onEvent(esp_http_client_event_t* e) {
        if (e->event_id == HTTP_EVENT_ON_HEADER && e->user_data != nullptr && e->header_key != nullptr &&
            e->header_value != nullptr && strcasecmp(e->header_key, "Content-Range") == 0) {
            static_cast<Request*>(e->user_data)->contentRange_ = e->header_value;
        }
        return ESP_OK;
    }

    esp_http_client_handle_t c_ = nullptr;
    int64_t length_ = 0;
    std::string contentRange_;
    std::string error_;
};

std::string statusProblem(int status) {
    if (status == 403 || status == 429) return "GitHub does not answer for now (too many requests). Try again later.";
    if (status == 404) return "The release repository " RELEASE_REPO " was not found, or it is private.";
    return "GitHub answered with error " + std::to_string(status) + ".";
}

void runCheck() {
    const std::string url = "https://api.github.com/repos/" RELEASE_REPO "/releases/latest";
    app::logf("[update] looking for a new release of %s", RELEASE_REPO);
    Request r;
    const int status = r.open(url, "application/vnd.github+json");
    std::string problem;
    State result = State::Failed;
    dash::ReleaseInfo info;
    if (status < 0) {
        problem = r.error();
    } else if (status == 404) {
        // Also the answer for a repository without releases; tell those apart is not
        // possible without a second call, and both mean "nothing to install".
        result = State::NoRelease;
        problem = "No release has been published yet.";
    } else if (status != 200) {
        problem = statusProblem(status);
    } else {
        std::unique_ptr<char, void (*)(void*)> buf(static_cast<char*>(malloc(kMaxReleaseJson)), free);
        size_t got = 0;
        int n = 0;
        while (buf && got < kMaxReleaseJson && (n = r.read(buf.get() + got, int(kMaxReleaseJson - got))) > 0) got += size_t(n);
        if (!buf) {
            problem = "Out of memory.";
        } else if (n < 0) {
            problem = "The answer from GitHub was cut off.";
        } else if (dash::parseRelease(buf.get(), got, info, problem)) {
            result = dash::compareVersions(info.version, fwinfo::version()) > 0 ? State::Available : State::UpToDate;
        }
    }
    {
        Lock l;
        checkedAtMs = millis();
        lastCheckFailed = result == State::Failed;
        if (result == State::Available || result == State::UpToDate) latest = info;
        state = result;
        message = problem;
    }
    if (result == State::Available) {
        app::logf("[update] version %s is available (running %s)", info.version.c_str(), fwinfo::version());
    } else if (result == State::UpToDate) {
        app::logf("[update] up to date (latest release %s)", info.version.c_str());
    } else {
        app::logf("[update] check: %s", problem.c_str());
    }
}

// Waits before the next try of a download that broke off: longer after each try that
// brought nothing, and until the dashboard is back on its network (up to a minute).
void waitBeforeRetry(int triesWithoutProgress) {
    retrying.store(true);
    uint32_t waitMs = kFirstRetryWaitMs << (triesWithoutProgress < 4 ? triesWithoutProgress : 4);
    if (waitMs > kMaxRetryWaitMs) waitMs = kMaxRetryWaitMs;
    vTaskDelay(pdMS_TO_TICKS(waitMs));
    for (uint32_t waited = 0; !haveInternet() && waited < kWaitForWifiMs; waited += 500) vTaskDelay(pdMS_TO_TICKS(500));
    retrying.store(false);
}

void runInstall() {
    dash::ReleaseInfo info;
    {
        Lock l;
        info = latest;
    }
    const std::string refused = dash::installProblem(info);  // requestInstall() looked already
    if (!refused.empty()) {
        setState(State::Failed, refused);
        return;
    }
    app::logf("[update] downloading %s (%u KB)", info.version.c_str(), unsigned(info.assetSize / 1024));
    received.store(0);
    total.store(info.assetSize);
    resumes.store(0);
    retrying.store(false);

    ota::Installer installer;
    if (!installer.begin(info.assetSize)) {
        setState(State::Failed, installer.error());
        return;
    }
    std::unique_ptr<uint8_t, void (*)(void*)> buf(
        static_cast<uint8_t*>(heap_caps_malloc(kChunk, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)), heap_caps_free);
    if (!buf) {
        setState(State::Failed, "Out of memory.");
        return;
    }
    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    mbedtls_sha256_starts(&sha, 0);
    struct Free {
        mbedtls_sha256_context* c;
        ~Free() { mbedtls_sha256_free(c); }
    } freeSha{&sha};

    // One request per try: the first for the whole file, each next one for the rest after a
    // break. The SHA-256 and the installer simply go on with the bytes that follow.
    size_t got = 0;
    int triesWithoutProgress = 0;
    std::string problem;  // why the last try ended early
    while (got < info.assetSize) {
        if (triesWithoutProgress >= kMaxTriesWithoutProgress) {
            setState(State::Failed, problem + " The download stopped after " + std::to_string(got / 1024) +
                                        " KB. Nothing was changed.");
            app::logf("[update] download given up after %u KB: %s", unsigned(got / 1024), problem.c_str());
            return;
        }
        if (got > 0 || triesWithoutProgress > 0) waitBeforeRetry(triesWithoutProgress);
        const size_t before = got;
        {
            Request r;
            const int status = r.open(info.assetUrl, "application/octet-stream", uint32_t(got));
            int64_t skip = -1;
            if (status < 0) {
                problem = r.error();
            } else if (status == 429 || status >= 500) {
                problem = statusProblem(status);  // the server is busy: try again
            } else if ((skip = dash::resumeSkip(status, r.length(), r.contentRange(), got, info.assetSize)) < 0) {
                setState(State::Failed, status == 200 || status == 206
                                            ? "The download has another size than GitHub listed. Nothing was changed."
                                            : statusProblem(status));
                app::logf("[update] download refused: HTTP %d, %s", status, r.contentRange().c_str());
                return;
            } else {
                if (got > 0) {
                    resumes.fetch_add(1);
                    app::logf("[update] continuing at %u KB (HTTP %d)", unsigned(got / 1024), status);
                }
                // A server that does not resume sends the whole file again: pass over what is here.
                while (skip > 0) {
                    const int n = r.read(reinterpret_cast<char*>(buf.get()), int(skip < int64_t(kChunk) ? skip : int64_t(kChunk)));
                    if (n <= 0) break;
                    skip -= n;
                }
                while (skip == 0 && got < info.assetSize) {
                    const size_t want = info.assetSize - got < kChunk ? info.assetSize - got : kChunk;
                    const int n = r.read(reinterpret_cast<char*>(buf.get()), int(want));
                    if (n <= 0) break;
                    mbedtls_sha256_update(&sha, buf.get(), size_t(n));
                    if (!installer.write(buf.get(), size_t(n))) {
                        setState(State::Failed, installer.error());
                        app::logf("[update] refused: %s", installer.error().c_str());
                        return;
                    }
                    got += size_t(n);
                    received.store(uint32_t(got));
                }
                problem = "The connection to GitHub broke off.";
            }
        }  // closes the connection before the wait
        if (got < info.assetSize) {
            triesWithoutProgress = got > before ? 0 : triesWithoutProgress + 1;
            app::logf("[update] download interrupted at %u KB (%s)", unsigned(got / 1024), problem.c_str());
        }
    }
    uint8_t digest[32];
    mbedtls_sha256_finish(&sha, digest);
    if (std::memcmp(digest, info.sha256.data(), sizeof digest) != 0) {
        setState(State::Failed, "The download does not match the SHA-256 that GitHub lists. Nothing was changed.");
        app::logf("[update] SHA-256 mismatch, refused");
        return;
    }
    if (!installer.finish()) {
        setState(State::Failed, installer.error());
        return;
    }
    setState(State::Installed);
    app::logf("[update] %s installed (SHA-256 checked)%s, restarting", installer.version().c_str(),
              resumes.load() ? " after interruptions" : "");
    app::requestRestart(kRestartAfterInstallMs);
}

void worker(void*) {
    if (job == Job::Install) {
        runInstall();
        ota::release();
    } else {
        runCheck();
    }
    taskRunning.store(false);
    vTaskDelete(nullptr);
}

bool startTask(Job j, std::string& error) {
    if (taskRunning.exchange(true)) {
        error = "The dashboard is already busy with an update check or download.";
        return false;
    }
    job = j;
    if (xTaskCreatePinnedToCore(worker, "update", kTaskStack, nullptr, kTaskPriority, nullptr, 0) != pdPASS) {
        taskRunning.store(false);
        error = "Not enough memory to start right now.";
        return false;
    }
    return true;
}

}  // namespace

const char* repository() { return RELEASE_REPO; }

namespace {
// mbedTLS memory (the TLS session of the update check and download: some 40 KB of buffers)
// from PSRAM, so internal RAM, which Wi-Fi, the web server and the tasks need, stays free;
// internal RAM only when PSRAM has none. Measured on the board (3 restarts each, an update
// check each): the lowest free internal RAM went from 33-35 KB to 77-79 KB.
void* tlsCalloc(size_t n, size_t size) {
    void* p = heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p != nullptr ? p : heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}
void tlsFree(void* p) { heap_caps_free(p); }  // either heap
}  // namespace

void begin() {
    if (mutex == nullptr) mutex = xSemaphoreCreateMutex();
    configASSERT(mutex);
    mbedtls_platform_set_calloc_free(&tlsCalloc, &tlsFree);
}

void loop(uint32_t nowMs) {
    if (!dash::msElapsed(nowMs, lastLookMs, kLookEveryMs)) return;
    lastLookMs = nowMs;
    if (!haveInternet()) {
        connectedSinceMs = 0;
        return;
    }
    if (connectedSinceMs == 0) connectedSinceMs = nowMs | 1;
    if (taskRunning.load() || !dash::msElapsed(nowMs, connectedSinceMs, kFirstCheckDelayMs)) return;
    if (app::safeMode()) return;  // no automatic check in safe mode; "Check now" still works
    bool due;
    {
        Lock l;
        const bool busy = state == State::Downloading || state == State::Installed;
        due = !busy && (checkedAtMs == 0 ||
                         dash::msElapsed(nowMs, checkedAtMs, lastCheckFailed ? kRetryMs : kRecheckMs));
        if (due) {
            state = State::Checking;
            manualCheck = false;
        }
    }
    std::string ignored;
    if (due && !startTask(Job::Check, ignored)) {
        Lock l;
        state = State::Idle;
    }
}

bool requestCheck(std::string& error) {
    if (!haveInternet()) {
        error = "The dashboard has no internet. Connect it to a home network or a phone hotspot on the Network tab.";
        return false;
    }
    State before;
    {
        Lock l;
        if (state == State::Checking) return true;  // already on it
        if (state == State::Downloading || state == State::Installed) {
            error = "An update is being installed.";
            return false;
        }
        before = state;
        state = State::Checking;
        manualCheck = true;
    }
    if (!startTask(Job::Check, error)) {
        Lock l;
        state = before;
        return false;
    }
    return true;
}

bool requestInstall(const std::string& version, std::string& error) {
    if (!haveInternet()) {
        error = "The dashboard has no internet any more. Connect it on the Network tab and try again.";
        return false;
    }
    {
        Lock l;
        if (state != State::Available || latest.version != version) {
            error = "Version " + version + " is not the one the last check found. Check again.";
            return false;
        }
        error = dash::installProblem(latest);
        if (!error.empty()) {
            app::logf("[update] refused: %s", error.c_str());
            return false;
        }
    }
    if (!ota::claim()) {
        error = "Another update is running.";
        return false;
    }
    received.store(0);
    total.store(0);
    setState(State::Downloading);
    if (!startTask(Job::Install, error)) {
        ota::release();
        setState(State::Available);
        return false;
    }
    return true;
}

std::string availableVersion() {
    Lock l;
    return state == State::Available ? latest.version : std::string();
}

void describe(JsonObject out) {
    Lock l;
    out["repo"] = RELEASE_REPO;
    out["internet"] = haveInternet();
    out["state"] = stateName(state);
    out["manual"] = manualCheck;
    if (checkedAtMs != 0) out["checkedAgoS"] = dash::msAge(millis(), checkedAtMs) / 1000;
    if (!message.empty()) out["message"] = message;
    if (!latest.version.empty()) {
        JsonObject r = out["latest"].to<JsonObject>();
        r["version"] = latest.version;
        r["name"] = latest.name;
        if (state != State::Downloading && state != State::Installed) r["notes"] = latest.notes;
        r["published"] = latest.published;
        r["size"] = latest.assetSize;
        r["sha256"] = latest.hasDigest;
        const std::string problem = dash::installProblem(latest);
        if (!problem.empty()) r["problem"] = problem;
        r["newer"] = dash::compareVersions(latest.version, fwinfo::version()) > 0;
    }
    if (state == State::Downloading || state == State::Installed) {
        out["received"] = received.load();
        out["total"] = total.load();
        out["resumes"] = resumes.load();
        if (retrying.load()) out["retrying"] = true;
    }
}

}  // namespace online
