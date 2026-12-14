#pragma once

#include <esp_http_server.h>

#include <cstdint>

#include "dashcore/viewport.h"

// The web interface: static files built into the firmware (gzipped, see
// tools/embed_assets.py), the JSON API under /api, live values over a WebSocket (/ws) and
// the captive portal (requests for other hosts are sent to http://192.168.4.1/).
// esp_http_server runs in its own task on core 0.
namespace web {

// Starts the HTTP server on port 80. Call once Wi-Fi is up.
bool start();
bool running();
uint32_t startedMs();  // millis() when the server started, 0 if not running

// A fingerprint of the web page in this firmware: changes when any file of it changes.
const char* pageBuild();

// Net task: pushes live values to WebSocket clients every 100 ms.
void tick(uint32_t nowMs);

// Only inside a request handler that takes long (an upload, a large download): sends the
// live values when they are due. The server task runs one request at a time, so without
// this the Live tab would freeze, and its connection count as lost, until the request ends.
void liveDuringRequest();

// The screen as layouts see it (rotation applied), from the device config.
dash::Viewport screenViewport();

// Used by the API files. A request that is not a GET (it changes something) is refused
// before `fn` runs unless it comes from the dashboard's own page (dashcore/request_guard.h).
void route(httpd_handle_t s, const char* uri, httpd_method_t method, esp_err_t (*fn)(httpd_req_t*));
void registerScreenApi(httpd_handle_t s);
void registerSystemApi(httpd_handle_t s);
void registerCanApi(httpd_handle_t s);
void registerProfilesApi(httpd_handle_t s);
void registerBackgroundApi(httpd_handle_t s);

}  // namespace web
