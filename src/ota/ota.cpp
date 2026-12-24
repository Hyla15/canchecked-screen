#include "ota.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_image_format.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <freertos/FreeRTOS.h>

#include <atomic>
#include <memory>
#include <string>

#include "app/app_state.h"
#include "app/lock.h"
#include "app/firmware_info.h"
#include "dashcore/firmware_check.h"
#include "storage/fs_util.h"
#include "web/http.h"
#include "web/server.h"

namespace ota {
namespace {

constexpr const char* kPendingPath = "/config/update.json";
constexpr const char* kLastPath = "/config/update_last.json";
constexpr uint32_t kAliveMs = 1000;  // a task that came round this recently runs
constexpr size_t kChunk = 4096;

SemaphoreHandle_t mutex = nullptr;  // guards the next three
std::string lastText;               // update_last.json, "" if none
bool otherRead = false;             // whether otherVersion is known
std::string otherVersion;           // the firmware in the other slot, "" when there is none to use
std::atomic<bool> busy{false};
std::atomic<uint32_t> received{0};
std::atomic<uint32_t> total{0};
std::atomic<bool> pendingVerify{false};

// Guards the state above for the tasks that share it.
struct Lock : app::Lock {
    Lock() : app::Lock(mutex) {}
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
    std::string problem;  // why it went back by itself, "" when it did not say
};

bool readPending(Pending& p) {
    std::string text;
    if (!storage::readFile(kPendingPath, text)) return false;
    JsonDocument d;
    if (deserializeJson(d, text)) return false;
    p.target = d["target"] | "";
    p.version = d["version"] | "";
    p.from = d["from"] | "";
    p.problem = d["problem"] | "";
    return true;
}

void writePending(const Pending& p) {
    JsonDocument d;
    d["target"] = p.target;
    d["version"] = p.version;
    d["from"] = p.from;
    if (!p.problem.empty()) d["problem"] = p.problem;
    std::string text;
    serializeJson(d, text);
    storage::writeFileAtomic(kPendingPath, text);
}

void removePending() { storage::removeFile(kPendingPath); }

void setOther(const std::string& version) {
    Lock l;
    otherRead = true;
    otherVersion = version;
}

dash::FirmwareChecker dashboardChecker() {
    return dash::FirmwareChecker(dash::kChipIdEsp32S3, std::string(kFirmwareMarker, fwinfo::kMarkerPrefixLength),
                                 fwinfo::kApp, fwinfo::kHardware);
}

// Whether the bootloader gave up on the firmware in `part`.
bool didNotStart(const esp_partition_t* part) {
    esp_ota_img_states_t state;
    return esp_ota_get_state_partition(part, &state) == ESP_OK &&
           (state == ESP_OTA_IMG_INVALID || state == ESP_OTA_IMG_ABORTED);
}

// The version of the dashboard firmware in `part`, or "" when there is none that is whole: an
// empty slot, an update that broke off, or other firmware.
std::string versionIn(const esp_partition_t* part) {
    const esp_partition_pos_t pos = {part->address, part->size};
    esp_image_metadata_t meta = {};
    if (esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &pos, &meta) != ESP_OK) return "";
    const void* image = nullptr;
    esp_partition_mmap_handle_t map = 0;
    if (esp_partition_mmap(part, 0, meta.image_len, ESP_PARTITION_MMAP_DATA, &image, &map) != ESP_OK) return "";
    dash::FirmwareChecker checker = dashboardChecker();
    const bool ok = checker.feed(static_cast<const uint8_t*>(image), meta.image_len) && checker.finish();
    esp_partition_munmap(map);
    return ok ? checker.id().version : "";
}

// The previous firmware, "" when there is none to go back to. Read from the flash the first time
// it is asked: about half a second, so not while the dashboard starts. Not while an update writes
// the slot.
std::string previousVersion() {
    if (pendingVerify.load()) return "";
    {
        Lock l;
        if (otherRead) return otherVersion;
    }
    const esp_partition_t* other = esp_ota_get_next_update_partition(nullptr);
    const std::string version = other == nullptr || didNotStart(other) ? "" : versionIn(other);
    setOther(version);
    return version;
}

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
        writeLast("rolledBack", p.version, p.from, p.problem.c_str());
        removePending();
        app::logf("[update] version %s did not start; back on %s", p.version.c_str(), fwinfo::version());
    }
    if (pending) app::logf("[update] new firmware %s, confirming once it runs", fwinfo::version());
}

namespace {

// This new firmware does not work: to the previous one, with the reason for the Update page.
void goBack(const char* problem) {
    static bool tried = false;
    if (tried) return;  // there is nothing to go back to: it runs on as it is
    tried = true;
    Pending p;
    if (readPending(p)) {
        p.problem = problem;
        writePending(p);
    }
    app::logf("[update] %s Going back to the previous firmware.", problem);
    delay(300);  // let the serial log task print it
    const esp_err_t err = esp_ota_mark_app_invalid_rollback_and_reboot();
    app::logf("[update] could not go back: %s", esp_err_to_name(err));
}

}  // namespace

void confirmIfPending(uint32_t nowMs, uint32_t webStartedMs) {
    if (!pendingVerify.load()) return;
    dash::FirmwareTrial trial;
    trial.webStartedMs = webStartedMs;
    trial.displayRuns = app::status.displayBeat.within(nowMs, kAliveMs);
    trial.canRuns = app::status.canBeat.within(nowMs, kAliveMs);
    switch (trial.judge(nowMs)) {
        case dash::FirmwareTrial::Verdict::Wait: return;
        case dash::FirmwareTrial::Verdict::GoBack: goBack(trial.problem()); return;
        case dash::FirmwareTrial::Verdict::Keep: break;
    }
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

std::string versionOf(const std::string& fingerprint) {
    if (fingerprint.size() < 8) return "";
    const auto isOf = [&](const esp_app_desc_t& desc) {
        std::string hex;
        for (const uint8_t b : desc.app_elf_sha256) {
            hex += "0123456789abcdef"[b >> 4];
            hex += "0123456789abcdef"[b & 15];
        }
        return hex.compare(0, fingerprint.size(), fingerprint) == 0;
    };
    if (isOf(*esp_app_get_description())) return fwinfo::version();
    const esp_partition_t* other = esp_ota_get_next_update_partition(nullptr);
    esp_app_desc_t desc;
    if (other == nullptr || esp_ota_get_partition_description(other, &desc) != ESP_OK || !isOf(desc)) return "";
    return versionIn(other);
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
    checker_.reset(new dash::FirmwareChecker(dashboardChecker()));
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
    if (written_ == 0) setOther("");  // it is being written over, now that the beginning is right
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
    writePending({part_->label, version_, fwinfo::version(), ""});
    app::logf("[update] version %s ready in %s", version_.c_str(), part_->label);
    return true;
}

namespace {

// claim() until the end of the block; false when another update runs.
class ClaimedUpdate {
public:
    ClaimedUpdate() : mine_(claim()) {}
    ~ClaimedUpdate() {
        if (mine_) release();
    }
    ClaimedUpdate(const ClaimedUpdate&) = delete;
    ClaimedUpdate& operator=(const ClaimedUpdate&) = delete;
    explicit operator bool() const { return mine_; }

private:
    bool mine_;
};

// The answer when `version` is ready, and then the restart.
esp_err_t restartInto(httpd_req_t* req, const std::string& version) {
    app::logf("[update] restarting into %s", version.c_str());
    JsonDocument doc;
    doc["ok"] = true;
    doc["version"] = version;
    doc["from"] = fwinfo::version();
    doc["restartInMs"] = kRestartDelayMs;
    const esp_err_t sent = web::sendJson(req, doc);
    app::requestRestart(kRestartDelayMs);
    return sent;
}

}  // namespace

esp_err_t handleUpload(httpd_req_t* req) {
    const ClaimedUpdate claimed;
    if (!claimed) return web::sendError(req, "409 Conflict", "Another update is running.");

    const size_t len = req->content_len;
    Installer installer;
    if (!installer.begin(len)) return web::sendError(req, installer.status(), installer.error());

    std::unique_ptr<uint8_t, void (*)(void*)> buf(
        static_cast<uint8_t*>(heap_caps_malloc(kChunk, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)), heap_caps_free);
    if (!buf) return web::sendError(req, "500 Internal Server Error", "Out of memory.");

    size_t got = 0;
    bool refused = false;
    while (got < len) {
        const int n = web::receivePiece(req, buf.get(), len - got < kChunk ? len - got : kChunk);
        if (n == 0) {
            app::logf("[update] upload stalled, nothing changed");
            return web::sendError(req, "408 Request Timeout", "The upload stopped. Nothing was changed.");
        }
        if (n < 0) {
            // Connection gone (phone locked, Wi-Fi lost): nobody to answer.
            app::logf("[update] connection lost after %u KB, nothing changed", unsigned(got / 1024));
            return ESP_FAIL;
        }
        got += size_t(n);
        if (refused) continue;  // read the rest so the answer arrives
        if (!installer.write(buf.get(), size_t(n))) refused = true;
    }
    if (!refused && !installer.finish()) refused = true;
    if (refused) {
        app::logf("[update] refused: %s", installer.error().c_str());
        return web::sendError(req, installer.status(), installer.error());
    }

    return restartInto(req, installer.version());
}

esp_err_t handlePrevious(httpd_req_t* req) {
    JsonDocument body;
    if (!web::readJson(req, body, 256)) return ESP_OK;
    const ClaimedUpdate claimed;
    if (!claimed) return web::sendError(req, "409 Conflict", "Another update is running.");
    const std::string version = previousVersion();
    if (version.empty()) return web::sendError(req, "409 Conflict", "There is no previous firmware to go back to.");
    if (version != (body["version"] | "")) {
        return web::sendError(req, "409 Conflict", "The previous firmware is version " + version + ". Reload this page.");
    }
    // This checks the whole image once more.
    const esp_partition_t* part = esp_ota_get_next_update_partition(nullptr);
    const esp_err_t err = esp_ota_set_boot_partition(part);
    if (err != ESP_OK) {
        setOther("");
        return web::sendError(req, "500 Internal Server Error",
                              std::string("The previous firmware cannot be used: ") + esp_err_to_name(err));
    }
    writePending({part->label, version, fwinfo::version(), ""});
    return restartInto(req, version);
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
    const std::string previous = busy.load() ? "" : previousVersion();
    if (!previous.empty()) out["previous"]["version"] = previous;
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
