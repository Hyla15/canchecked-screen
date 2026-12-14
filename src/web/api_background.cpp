// Background API: the pictures and GIFs behind the pages (display.json page "background",
// type "picture" or "gif", "file": "1" .. "4") and the sprites of the animals that walk over
// them, for the previews of the web page.
//
//   GET    /api/background         the stored files: id, size, width, height, frames, frameMs
//   GET    /api/background/<id>    a file ("DBA1", see dashcore/boot_anim.h)
//   PUT    /api/background/<id>    stores one, converted by the Display tab like the startup
//                                  picture; checked completely before it replaces the old one
//   DELETE /api/background/<id>    removes one; a page that still shows it gets its colour
//   GET    /api/critters/<animal>  the built-in sprites of raccoon, cat or monkey

#include <Arduino.h>
#include <LittleFS.h>
#include <esp_heap_caps.h>

#include <memory>
#include <string>

#include "app/app_state.h"
#include "dashcore/background.h"
#include "dashcore/boot_anim.h"
#include "display/backdrop.h"
#include "display/boot_screen.h"
#include "http.h"
#include "server.h"
#include "storage/fs_util.h"

namespace web {
namespace {

struct PsramFree {
    void operator()(uint8_t* p) const { heap_caps_free(p); }
};

// The id at the end of the URI ("/api/background/2?x" -> 2), 0 if it is not 1..kBackgroundFiles.
uint8_t idOf(httpd_req_t* req) {
    static const char kPrefix[] = "/api/background/";
    std::string rest = req->uri + sizeof kPrefix - 1;
    const size_t query = rest.find('?');
    if (query != std::string::npos) rest.resize(query);
    if (rest.size() != 1 || rest[0] < '1' || rest[0] > char('0' + dash::kBackgroundFiles)) return 0;
    return uint8_t(rest[0] - '0');
}

esp_err_t getBackgroundList(httpd_req_t* req) {
    JsonDocument doc;
    doc["max"] = dash::kBackgroundFiles;
    doc["maxBytes"] = dash::kMaxBackgroundBytes;
    doc["free"] = storage::freeBytes();
    JsonArray files = doc["files"].to<JsonArray>();
    for (uint8_t id = 1; id <= dash::kBackgroundFiles; ++id) {
        const std::string path = backdrop::filePath(id);
        File f = LittleFS.open(path.c_str(), "r");
        if (!f || f.isDirectory()) continue;
        uint8_t head[dash::kBootAnimHeaderBytes] = {};
        const size_t n = f.read(head, sizeof head);
        JsonObject o = files.add<JsonObject>();
        o["id"] = std::to_string(id);
        o["size"] = f.size();
        f.close();
        if (n == sizeof head) {
            o["width"] = head[4] | (head[5] << 8);
            o["height"] = head[6] | (head[7] << 8);
            o["frames"] = head[8] | (head[9] << 8);
            o["frameMs"] = head[10] | (head[11] << 8);
        }
    }
    return sendJson(req, doc);
}

esp_err_t getBackgroundFile(httpd_req_t* req) {
    const uint8_t id = idOf(req);
    if (id == 0) return sendError(req, "404 Not Found", "No such background (1 to 4).");
    const std::string path = backdrop::filePath(id);
    File f = LittleFS.open(path.c_str(), "r");
    if (!f || f.isDirectory()) return sendError(req, "404 Not Found", "No picture has been uploaded here.");
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    std::unique_ptr<char[]> buf(new (std::nothrow) char[4096]);
    if (!buf) {
        f.close();
        return sendError(req, "503 Service Unavailable", "Not enough memory right now.");
    }
    for (;;) {
        const size_t n = f.read(reinterpret_cast<uint8_t*>(buf.get()), 4096);
        if (n == 0) break;
        if (httpd_resp_send_chunk(req, buf.get(), n) != ESP_OK) {
            f.close();
            return ESP_FAIL;
        }
        liveDuringRequest();
    }
    f.close();
    return httpd_resp_send_chunk(req, nullptr, 0);
}

// The body is checked as the startup picture is: the format, every frame, and that it is no
// larger than the screen. The dashboard only stores it (a temporary file, then renamed).
esp_err_t putBackgroundFile(httpd_req_t* req) {
    constexpr size_t kSpareBytes = 64 * 1024;  // kept free on LittleFS for settings and journals
    constexpr int kMaxRecvTimeouts = 6;        // x recv_wait_timeout (5 s)
    const uint8_t id = idOf(req);
    if (id == 0) return sendError(req, "404 Not Found", "No such background (1 to 4).");
    const size_t len = req->content_len;
    if (len == 0) return sendError(req, "400 Bad Request", "The file is empty.");
    if (len > dash::kMaxBackgroundBytes) {
        return sendError(req, "413 Payload Too Large", "The picture is larger than 1 MB, too large for the dashboard.");
    }
    const std::string path = backdrop::filePath(id);
    size_t old = 0;
    {
        File f = LittleFS.open(path.c_str(), "r");
        if (f && !f.isDirectory()) old = f.size();
    }
    if (len + kSpareBytes > storage::freeBytes() + old) {
        return sendError(req, "507 Insufficient Storage",
                         "Not enough room on the dashboard (" + std::to_string(storage::freeBytes() / 1024) +
                             " KB free). Delete a background or a profile you no longer use.");
    }
    std::unique_ptr<uint8_t, PsramFree> buf(static_cast<uint8_t*>(heap_caps_malloc(len, MALLOC_CAP_SPIRAM)));
    if (!buf) return sendError(req, "503 Service Unavailable", "Not enough memory right now.");
    size_t got = 0;
    int timeouts = 0;
    while (got < len) {
        const int n = httpd_req_recv(req, reinterpret_cast<char*>(buf.get()) + got, len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < kMaxRecvTimeouts) continue;
        if (n <= 0) return sendError(req, "408 Request Timeout", "The upload broke off. Nothing was changed; try again.");
        timeouts = 0;
        got += size_t(n);
        liveDuringRequest();
    }
    const dash::Viewport vp = screenViewport();
    dash::BootAnim anim;
    std::string err;
    if (!bootscreen::checkCustom(buf.get(), len, vp.width(), vp.height(), anim, err)) {
        return sendError(req, "400 Bad Request", "The dashboard cannot show this file: " + err + ".");
    }
    storage::makeDirs(backdrop::kDir);
    if (!storage::writeFileAtomic(path.c_str(), buf.get(), len)) {
        return sendError(req, "500 Internal Server Error", "The picture could not be saved.");
    }
    app::requests.backgrounds.fetch_add(1);  // pages that show it load it again
    app::logf("[web] background %u stored: %ux%u, %u frames, %u bytes", unsigned(id), unsigned(anim.width),
              unsigned(anim.height), unsigned(anim.frameCount), unsigned(len));
    JsonDocument doc;
    doc["ok"] = true;
    doc["id"] = std::to_string(id);
    doc["size"] = len;
    doc["width"] = anim.width;
    doc["height"] = anim.height;
    doc["frames"] = anim.frameCount;
    doc["frameMs"] = anim.frameMs;
    return sendJson(req, doc);
}

esp_err_t deleteBackgroundFile(httpd_req_t* req) {
    const uint8_t id = idOf(req);
    if (id == 0) return sendError(req, "404 Not Found", "No such background (1 to 4).");
    if (!storage::removeFile(backdrop::filePath(id).c_str())) {
        return sendError(req, "500 Internal Server Error", "The picture could not be removed.");
    }
    app::requests.backgrounds.fetch_add(1);
    return sendOk(req);
}

esp_err_t getCritters(httpd_req_t* req) {
    static const char kPrefix[] = "/api/critters/";
    std::string name = req->uri + sizeof kPrefix - 1;
    const size_t query = name.find('?');
    if (query != std::string::npos) name.resize(query);
    dash::Animal animal = dash::Animal::None;
    size_t size = 0;
    const uint8_t* data = dash::animalFromName(name.c_str(), animal) ? backdrop::critterData(animal, size) : nullptr;
    if (data == nullptr) return sendError(req, "404 Not Found", "No such animal.");
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    return httpd_resp_send(req, reinterpret_cast<const char*>(data), ssize_t(size));
}

}  // namespace

void registerBackgroundApi(httpd_handle_t s) {
    route(s, "/api/background", HTTP_GET, getBackgroundList);
    route(s, "/api/background/*", HTTP_GET, getBackgroundFile);
    route(s, "/api/background/*", HTTP_PUT, putBackgroundFile);
    route(s, "/api/background/*", HTTP_DELETE, deleteBackgroundFile);
    route(s, "/api/critters/*", HTTP_GET, getCritters);
}

}  // namespace web
