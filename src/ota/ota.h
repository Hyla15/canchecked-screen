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
// normally (web server up for a few seconds, see confirmIfPending). If it crashes or is
// switched off before that, the bootloader goes back to the previous firmware. Either way
// the outcome is shown on the Update page (/config/update_last.json).
namespace ota {

// At boot, before the tasks start: works out what happened to a previous update.
void begin();

// Net task: confirms a pending new firmware once the web server has run for a while.
void confirmIfPending(uint32_t nowMs, uint32_t webStartedMs);

// POST /api/update, body: the raw .bin file.
esp_err_t handleUpload(httpd_req_t* req);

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
