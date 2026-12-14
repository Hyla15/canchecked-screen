#pragma once

#include <ArduinoJson.h>
#include <esp_http_server.h>

// Your own startup picture (PUT /api/startup/custom) and the page backgrounds
// (PUT /api/background/<id>) arrive the same way: an animation ("DBA1", dashcore/boot_anim.h)
// that the Display tab made from a picture or GIF.
namespace web {

// Stores the request body at `path` once it has been checked completely (its size, every
// frame, and that it fits the screen), in place of what was there (a temporary file, then
// renamed). `what` names it in the answers ("picture") and `logName` in the log ("background
// 2"). True with `answer` filled in (ok, size, width, height, frames, frameMs); otherwise an
// error response has been sent and the caller returns ESP_OK.
bool storeAnimation(httpd_req_t* req, const char* path, const char* what, const char* logName, JsonDocument& answer);

}  // namespace web
