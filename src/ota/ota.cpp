#include "ota.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <atomic>
#include <memory>
#include <string>

#include "app/app_state.h"
#include "app/firmware_info.h"
#include "dashcore/firmware_check.h"
#include "storage/fs_util.h"
#include "web/http.h"
#include "web/server.h"

namespace ota {
namespace {

constexpr const char* kPendingPath = "/config/update.json";
constexpr const char* kLastPath = "/config/update_last.json";
constexpr uint32_t kConfirmAfterMs = 8000;
constexpr size_t kChunk = 4096;
constexpr int kMaxRecvTimeouts = 6;  // x recv_wait_timeout (5 s): give up after 30 s

SemaphoreHandle_t mutex = nullptr;  // guards lastText
std::string lastText;               // update_last.json, "" if none
std::atomic<bool> busy{false};
std::atomic<uint32_t> received{0};
std::atomic<uint32_t> total{0};
std::atomic<bool> pendingVerify{false};

struct Lock {
    Lock() { xSemaphoreTake(mutex, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(mutex); }
};

void writeLast(const char* result, const std::string& version, const std::string& from,
               const char* message) {
    JsonDocument d;
    d["result"] = result;
    d["version"] = version;
    d["from"] = from;
    d["message"] = message;
    std::string text;
    serializeJson(d, text);
    storage::writeFileAtomic(kLastPath, text);
    Lock l;
    lastText = text;
}

struct Pending {
    std::string target;
    std::string version;
    std::string from;
};

bool readPending(Pending& p) {
    std::string text;
    if (!storage::readFile(kPendingPath, text)) return false;
    JsonDocument d;
    if (deserializeJson(d, text)) return false;
    p.target = d["target"] | "";
    p.version = d["version"] | "";
    p.from = d["from"] | "";
    return true;
}

void removePending() { storage::removeFile(kPendingPath); }

}  // namespace

void begin() {
    if (mutex == nullptr) mutex = xSemaphoreCreateMutex();
    const esp_partition_t* running = esp_ota_get_running_partition();
    esp_ota_img_states_t state;
    const bool pending = running != nullptr &&
                         esp_ota_get_state_partition(running, &state) == ESP_OK &&
                         state == ESP_OTA_IMG_PENDING_VERIFY;
    pendingVerify.store(pending);

    std::string text;
    if (storage::readFile(kLastPath, text)) {
        Lock l;
        lastText = text;
    }

    Pending p;
    if (!readPending(p)) return;
    if (running != nullptr && p.target == running->label) {
        if (!pending) {
            // Confirmed before, but the record was not finished (power loss): finish it now.
            writeLast("installed", p.version, p.from, "");
            removePending();
        }
        // Otherwise confirmIfPending() finishes it once this firmware has proven itself.
    } else {
        // The new firmware did not keep running and the bootloader went back to this one.
        writeLast("rolledBack", p.version, p.from,
                  "The new firmware did not start properly, so the dashboard went back to "
                  "the previous version.");
        removePending();
        app::logf("[update] version %s did not start; back on %s", p.version.c_str(), fwinfo::version());
    }
    if (pending) app::logf("[update] new firmware %s, confirming once it runs", fwinfo::version());
}

void confirmIfPending(uint32_t nowMs, uint32_t webStartedMs) {
    if (!pendingVerify.load() || !dash::firmwareProven(nowMs, webStartedMs, kConfirmAfterMs)) return;
    const esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
    if (err != ESP_OK) {
        app::logf("[update] could not confirm this firmware: %s", esp_err_to_name(err));
        return;
    }
    pendingVerify.store(false);
    app::logf("[update] firmware %s confirmed", fwinfo::version());
    Pending p;
    const esp_partition_t* running = esp_ota_get_running_partition();
    if (readPending(p) && running != nullptr && p.target == running->label) {
        writeLast("installed", p.version, p.from, "");
        removePending();
    }
}

bool uploading() { return busy.load(); }

bool claim() { return !busy.exchange(true); }

void release() { busy.store(false); }

Installer::Installer() = default;

Installer::~Installer() {
    if (open_) esp_ota_abort(handle_);
}

bool Installer::fail(const char* status, const std::string& message) {
    if (open_) esp_ota_abort(handle_);
    open_ = false;
    status_ = status;
    error_ = message;
    return false;
}

bool Installer::begin(size_t size) {
    part_ = esp_ota_get_next_update_partition(nullptr);
    if (part_ == nullptr) return fail("500 Internal Server Error", "There is no free update slot.");
    if (size < dash::kFirmwareHeaderBytes) {
        return fail("400 Bad Request", "The file is empty or too small to be firmware.");
    }
    if (size > part_->size) {
        return fail("413 Payload Too Large",
                    "The file is larger than the update space (" + std::to_string(part_->size / 1024) + " KB).");
    }
    checker_.reset(new dash::FirmwareChecker(dash::kChipIdEsp32S3,
                                             std::string(kFirmwareMarker, fwinfo::kMarkerPrefixLength),
                                             fwinfo::kApp, fwinfo::kHardware));
    // Sequential writes: the slot is erased sector by sector as data arrives, so nothing
    // stalls for seconds on one big erase.
    const esp_err_t err = esp_ota_begin(part_, OTA_WITH_SEQUENTIAL_WRITES, &handle_);
    if (err != ESP_OK) {
        return fail("500 Internal Server Error", std::string("Cannot start the update: ") + esp_err_to_name(err));
    }
    open_ = true;
    written_ = 0;
    total.store(uint32_t(size));
    received.store(0);
    app::logf("[update] writing %u KB into %s", unsigned(size / 1024), part_->label);
    return true;
}

bool Installer::write(const uint8_t* data, size_t len) {
    if (!open_) return false;
    if (!checker_->feed(data, len)) return fail("400 Bad Request", checker_->error());
    const esp_err_t err = esp_ota_write(handle_, data, len);
    if (err != ESP_OK) return fail("500 Internal Server Error", std::string("Writing the update failed: ") + esp_err_to_name(err));
    written_ += len;
    received.store(uint32_t(written_));
    return true;
}

bool Installer::finish() {
    if (!open_) return false;
    if (!checker_->finish()) return fail("400 Bad Request", checker_->error());
    open_ = false;  // esp_ota_end releases the handle, also when it fails
    esp_err_t err = esp_ota_end(handle_);
    if (err != ESP_OK) {
        app::logf("[update] image check failed: %s", esp_err_to_name(err));
        return fail("400 Bad Request", err == ESP_ERR_OTA_VALIDATE_FAILED
                                           ? "The file is damaged (its checksum does not match). Download it again."
                                           : std::string("The update could not be finished: ") + esp_err_to_name(err));
    }
    err = esp_ota_set_boot_partition(part_);
    if (err != ESP_OK) {
        return fail("500 Internal Server Error", std::string("Cannot select the new firmware: ") + esp_err_to_name(err));
    }
    version_ = checker_->id().version;
    JsonDocument pending;
    pending["target"] = part_->label;
    pending["version"] = version_;
    pending["from"] = fwinfo::version();
    std::string text;
    serializeJson(pending, text);
    storage::writeFileAtomic(kPendingPath, text);
    app::logf("[update] version %s ready in %s", version_.c_str(), part_->label);
    return true;
}

esp_err_t handleUpload(httpd_req_t* req) {
    if (!claim()) return web::sendError(req, "409 Conflict", "Another update is running.");
    struct Release {
        ~Release() { release(); }
    } releaseOnExit;

    const size_t len = req->content_len;
    Installer installer;
    if (!installer.begin(len)) return web::sendError(req, installer.status(), installer.error());

    std::unique_ptr<uint8_t, void (*)(void*)> buf(
        static_cast<uint8_t*>(heap_caps_malloc(kChunk, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)), heap_caps_free);
    if (!buf) return web::sendError(req, "500 Internal Server Error", "Out of memory.");

    size_t got = 0;
    int timeouts = 0;
    bool refused = false;
    while (got < len) {
        const size_t want = len - got < kChunk ? len - got : kChunk;
        const int n = httpd_req_recv(req, reinterpret_cast<char*>(buf.get()), want);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) {
            if (++timeouts <= kMaxRecvTimeouts) continue;
            app::logf("[update] upload stalled, nothing changed");
            return web::sendError(req, "408 Request Timeout", "The upload stopped. Nothing was changed.");
        }
        if (n <= 0) {
            // Connection gone (phone locked, Wi-Fi lost): nobody to answer.
            app::logf("[update] connection lost after %u KB, nothing changed", unsigned(got / 1024));
            return ESP_FAIL;
        }
        timeouts = 0;
        got += size_t(n);
        web::liveDuringRequest();
        if (refused) continue;  // read the rest so the answer arrives
        if (!installer.write(buf.get(), size_t(n))) refused = true;
    }
    if (!refused && !installer.finish()) refused = true;
    if (refused) {
        app::logf("[update] refused: %s", installer.error().c_str());
        return web::sendError(req, installer.status(), installer.error());
    }

    app::logf("[update] restarting into %s", installer.version().c_str());
    JsonDocument doc;
    doc["ok"] = true;
    doc["version"] = installer.version();
    doc["from"] = fwinfo::version();
    doc["restartInMs"] = kRestartDelayMs;
    const esp_err_t sent = web::sendJson(req, doc);
    app::requests.restartAtMs.store((millis() + kRestartDelayMs) | 1u);  // 0 means none
    return sent;
}

void describe(JsonObject out) {
    const esp_partition_t* running = esp_ota_get_running_partition();
    const esp_partition_t* next = esp_ota_get_next_update_partition(nullptr);
    out["version"] = fwinfo::version();
    out["built"] = fwinfo::buildDate();
    out["app"] = fwinfo::kApp;  // what an uploaded file must say (the browser checks first)
    out["hw"] = fwinfo::kHardware;
    out["chipId"] = dash::kChipIdEsp32S3;
    out["running"] = running ? running->label : "";
    out["next"] = next ? next->label : "";
    out["maxBytes"] = next ? next->size : 0;
    out["pendingVerify"] = pendingVerify.load();
    out["uploading"] = busy.load();
    out["received"] = received.load();
    out["total"] = total.load();
    std::string last;
    {
        Lock l;
        last = lastText;
    }
    JsonDocument d;
    if (!last.empty() && !deserializeJson(d, last)) out["last"] = d.as<JsonObjectConst>();
}

void clearLast() {
    storage::removeFile(kLastPath);
    Lock l;
    lastText.clear();
}

}  // namespace ota
