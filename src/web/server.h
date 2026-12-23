#pragma once

#include <esp_http_server.h>

#include <cstdint>
#include <string>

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

// Server task only. The key a page sends as the first message on /ws, before it gets live
// values: made at every start and whenever the access to the page changes (dash::PageAccess).
// Another website can open /ws, but not read /api/info, which has the key. On a home network it can be
// overheard: it opens the live values and nothing else.
const std::string& liveKey();

// True when the request came in over the dashboard's own Wi-Fi (dash::onOwnWifi).
bool onOwnWifi(httpd_req_t* req);

// A refusal that the page acts on (web/js/api.js). `lock`: "login" shows the login, "closed" says that
// the page is closed on this network, "session" makes the page start a session and ask once more. The
// first and the last come with a challenge to do that with.
esp_err_t sendLocked(httpd_req_t* req, const char* status, const char* lock, const char* message);
// The request has no code of a session that is open: it was not carried out.
esp_err_t sendNeedsSession(httpd_req_t* req);

// The screen as layouts see it (rotation applied), from the device config.
dash::Viewport screenViewport();

// Used by the API files. `fn` only runs for a request under /api/ that dash::checkRequest
// allows (dashcore/request_guard.h). A handler that reads the request's content needs
// routeWithContent(): from another network a request that has any is refused otherwise, as nothing
// would compare it with the request's code (coded_request.h).
void route(httpd_handle_t s, const char* uri, httpd_method_t method, esp_err_t (*fn)(httpd_req_t*));
void routeWithContent(httpd_handle_t s, const char* uri, httpd_method_t method, esp_err_t (*fn)(httpd_req_t*));
void registerScreenApi(httpd_handle_t s);
void registerSystemApi(httpd_handle_t s);
void registerCanApi(httpd_handle_t s);
void registerProfilesApi(httpd_handle_t s);
void registerBackgroundApi(httpd_handle_t s);
void registerMapsApi(httpd_handle_t s);
void registerLogsApi(httpd_handle_t s);

}  // namespace web
