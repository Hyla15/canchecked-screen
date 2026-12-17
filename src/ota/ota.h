#pragma once

#include <ArduinoJson.h>
#include <esp_http_server.h>
#include <esp_ota_ops.h>

#include <cstdint>
#include <memory>
#include <string>

namespace dash {
class FirmwareChecker;
}

// Firmware updates with rollback.
//
// An upload goes to the free OTA slot while the running firmware keeps working. The file is
// checked as it arrives (dash::FirmwareChecker) and by esp_ota_end() at the end; only then
// does the free slot become the boot slot. A failed or interrupted upload changes nothing.
//
// The new firmware boots in "pending verify" state. It confirms itself once it runs
// normally (the web server, the screen and the CAN task: dash::FirmwareTrial, see
// confirmIfPending). If it crashes or is switched off before that, the bootloader goes back to
// the previous firmware; if it runs but something does not work, it goes back by itself after a
// minute. Either way the outcome is shown on the Update page (/config/update_last.json).
//
// The previous firmware stays in the other slot until the next update, and can be chosen again
// (handlePrevious). It is on trial then like a new one.
namespace ota {

// At boot, before the tasks start: works out what happened to a previous update.
void begin();

// Net task: confirms a pending new firmware once it has proven itself, or goes back to the
// previous one when it does not.
void confirmIfPending(uint32_t nowMs, uint32_t webStartedMs);

// POST /api/update, body: the raw .bin file.
esp_err_t handleUpload(httpd_req_t* req);

// POST /api/update/previous {"version":"0.8.0"}: back to the firmware in the other slot.
esp_err_t handlePrevious(httpd_req_t* req);

// The version of the firmware on this dashboard whose fingerprint (SHA-256 of its ELF file) starts
// with `fingerprint`, also when it did not start properly; "" when it is in neither slot.
std::string versionOf(const std::string& fingerprint);

// State for GET /api/update.
void describe(JsonObject out);

// Forgets the last result (the user has read it).
void clearLast();

bool uploading();

// One update at a time, uploaded or downloaded. claim() returns false while another runs.
bool claim();
void release();

// Writes a firmware image into the free slot and checks it as it arrives. Used by the
// upload and by the online update. Destroying an unfinished installer changes nothing.
class Installer {
public:
    Installer();
    ~Installer();

    // Opens the free slot for an image of `size` bytes. False: see error() and status().
    bool begin(size_t size);
    // False: refused or a flash error; the slot is released, see error().
    bool write(const uint8_t* data, size_t len);
    // Final checks, then selects the new firmware for the next start and records it so the
    // result is shown after the restart. False: nothing changed, see error().
    bool finish();

    const std::string& error() const { return error_; }
    const char* status() const { return status_; }  // HTTP status for the error
    const std::string& version() const { return version_; }
    size_t written() const { return written_; }

private:
    bool fail(const char* status, const std::string& message);

    std::unique_ptr<dash::FirmwareChecker> checker_;
    const esp_partition_t* part_ = nullptr;
    esp_ota_handle_t handle_ = 0;
    bool open_ = false;
    size_t written_ = 0;
    std::string error_;
    const char* status_ = "400 Bad Request";
    std::string version_;
};

// Restart delay after a successful install, so the answer reaches the browser first.
constexpr uint32_t kRestartDelayMs = 2000;

}  // namespace ota
