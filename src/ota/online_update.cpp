#include "online_update.h"

#include <Arduino.h>
#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <mbedtls/sha256.h>

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "app/app_state.h"
#include "app/firmware_info.h"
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
constexpr uint32_t kRestartAfterInstallMs = 3000;  // the page polls once a second: let it see "installed"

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
uint32_t connectedSinceMs = 0;  // net task only
uint32_t lastLookMs = 0;        // net task only
Job job = Job::Check;           // set before the task starts

struct Lock {
    Lock() { xSemaphoreTake(mutex, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(mutex); }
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
    int open(const std::string& url, const char* accept) {
        esp_http_client_config_t cfg = {};
        cfg.url = url.c_str();
        cfg.crt_bundle_attach = esp_crt_bundle_attach;  // the CA certificates in the firmware
        cfg.timeout_ms = kTimeoutMs;
        cfg.buffer_size = 4096;     // response headers: GitHub sends long ones
        cfg.buffer_size_tx = 4096;  // the request line: download addresses are long
        cfg.max_redirection_count = 5;
        cfg.keep_alive_enable = false;
        c_ = esp_http_client_init(&cfg);
        if (c_ == nullptr) return fail("Out of memory.");
        const std::string ua = userAgent();
        esp_http_client_set_header(c_, "User-Agent", ua.c_str());  // GitHub refuses requests without one
        esp_http_client_set_header(c_, "Accept", accept);
        for (int hop = 0; hop <= 5; ++hop) {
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
    const std::string& error() const { return error_; }

private:
    int fail(const std::string& message) {
        error_ = message;
        return -1;
    }

    esp_http_client_handle_t c_ = nullptr;
    int64_t length_ = 0;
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

void runInstall() {
    dash::ReleaseInfo info;
    {
        Lock l;
        info = latest;
    }
    app::logf("[update] downloading %s (%u KB)", info.version.c_str(), unsigned(info.assetSize / 1024));
    received.store(0);
    total.store(info.assetSize);

    ota::Installer installer;
    Request r;
    const int status = r.open(info.assetUrl, "application/octet-stream");
    if (status != 200) {
        setState(State::Failed, status < 0 ? r.error() : statusProblem(status));
        return;
    }
    if (r.length() > 0 && uint64_t(r.length()) != info.assetSize) {
        setState(State::Failed, "The download has another size than GitHub listed. Nothing was changed.");
        return;
    }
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

    size_t got = 0;
    while (got < info.assetSize) {
        const size_t want = info.assetSize - got < kChunk ? info.assetSize - got : kChunk;
        const int n = r.read(reinterpret_cast<char*>(buf.get()), int(want));
        if (n <= 0) {
            setState(State::Failed, "The download stopped after " + std::to_string(got / 1024) +
                                        " KB (connection lost?). Nothing was changed.");
            app::logf("[update] download stopped after %u KB", unsigned(got / 1024));
            return;
        }
        mbedtls_sha256_update(&sha, buf.get(), size_t(n));
        if (!installer.write(buf.get(), size_t(n))) {
            setState(State::Failed, installer.error());
            app::logf("[update] refused: %s", installer.error().c_str());
            return;
        }
        got += size_t(n);
        received.store(uint32_t(got));
    }
    uint8_t digest[32];
    mbedtls_sha256_finish(&sha, digest);
    if (info.hasDigest && std::memcmp(digest, info.sha256.data(), sizeof digest) != 0) {
        setState(State::Failed, "The download does not match the SHA-256 that GitHub lists. Nothing was changed.");
        app::logf("[update] SHA-256 mismatch, refused");
        return;
    }
    if (!installer.finish()) {
        setState(State::Failed, installer.error());
        return;
    }
    setState(State::Installed);
    app::logf("[update] %s installed%s, restarting", installer.version().c_str(),
              info.hasDigest ? " (SHA-256 checked)" : "");
    app::requests.restartAtMs.store((millis() + kRestartAfterInstallMs) | 1u);  // 0 means none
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

void begin() {
    if (mutex == nullptr) mutex = xSemaphoreCreateMutex();
    configASSERT(mutex);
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
    {
        Lock l;
        if (state == State::Checking) return true;  // already on it
        if (state == State::Downloading || state == State::Installed) {
            error = "An update is being installed.";
            return false;
        }
    }
    State before;
    {
        Lock l;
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
        r["notes"] = latest.notes;
        r["published"] = latest.published;
        r["size"] = latest.assetSize;
        r["sha256"] = latest.hasDigest;
        r["newer"] = dash::compareVersions(latest.version, fwinfo::version()) > 0;
    }
    if (state == State::Downloading || state == State::Installed) {
        out["received"] = received.load();
        out["total"] = total.load();
    }
}

}  // namespace online
