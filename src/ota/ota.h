#pragma once

#include <ArduinoJson.h>
#include <esp_http_server.h>

#include <cstdint>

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

}  // namespace ota
