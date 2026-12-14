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

#include <string>

#include "animation_upload.h"
#include "app/app_state.h"
#include "dashcore/background.h"
#include "dashcore/boot_anim.h"
#include "display/backdrop.h"
#include "http.h"
#include "server.h"
#include "storage/fs_util.h"

namespace web {
namespace {

// The id at the end of the URI ("/api/background/2?x" -> 2), 0 if it is not 1..kBackgroundFiles.
uint8_t idOf(httpd_req_t* req) {
    const std::string rest = uriTail(req, "/api/background/");
    if (rest.size() != 1 || rest[0] < '1' || rest[0] > char('0' + dash::kBackgroundFiles)) return 0;
    return uint8_t(rest[0] - '0');
}

esp_err_t getBackgroundList(httpd_req_t* req) {
    JsonDocument doc;
    doc["max"] = dash::kBackgroundFiles;
    doc["maxBytes"] = dash::kMaxUploadedAnimBytes;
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
    return sendFile(req, backdrop::filePath(id).c_str(), "application/octet-stream", "No picture has been uploaded here.");
}

// Checked as the startup picture is (animation_upload.h); the dashboard only stores it.
esp_err_t putBackgroundFile(httpd_req_t* req) {
    const uint8_t id = idOf(req);
    if (id == 0) return sendError(req, "404 Not Found", "No such background (1 to 4).");
    const std::string logName = "background " + std::to_string(id);
    JsonDocument doc;
    if (!storeAnimation(req, backdrop::filePath(id).c_str(), "picture", logName.c_str(), doc)) return ESP_OK;
    app::requests.backgrounds.fetch_add(1);  // pages that show it load it again
    doc["id"] = std::to_string(id);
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
    dash::Animal animal = dash::Animal::None;
    size_t size = 0;
    const std::string name = uriTail(req, "/api/critters/");
    const uint8_t* data = dash::animalFromName(name.c_str(), animal) ? backdrop::critterData(animal, size) : nullptr;
    if (data == nullptr) return sendError(req, "404 Not Found", "No such animal.");
    return sendBytes(req, data, size);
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
