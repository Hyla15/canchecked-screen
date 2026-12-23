// Background API: the pictures and GIFs behind the pages (display.json page "background",
// type "picture" or "gif", "file": "1" .. "32") and the sprites of the animals that walk over
// them, for the previews of the web page.
//
//   GET    /api/background         the stored files: id, size, width, height, frames, frameMs
//   GET    /api/background/<id>    a file ("DBA1", see dashcore/boot_anim.h); ?first=1: its first
//                                  frame only, as a file of one frame (the small previews)
//   PUT    /api/background/<id>    stores one, converted by the Display tab like the startup
//                                  picture; checked completely before it replaces the old one
//   DELETE /api/background/<id>    removes one; a page that still shows it gets its colour
//   GET    /api/critters/<animal>  the built-in sprites of raccoon, cat or monkey

#include <Arduino.h>
#include <LittleFS.h>

#include <algorithm>
#include <string>
#include <vector>

#include "animation_upload.h"
#include "app/app_state.h"
#include "app/logs.h"
#include "dashcore/background.h"
#include "dashcore/boot_anim.h"
#include "display/backdrop.h"
#include "http.h"
#include "server.h"
#include "storage/fs_util.h"

namespace web {
namespace {

// The id of a place ("12"), or 0 when it is none: digits only, no leading zero, 1..kBackgroundFiles.
uint8_t placeId(const std::string& text) {
    if (text.empty() || text.size() > 2 || text[0] == '0') return 0;
    unsigned id = 0;
    for (char c : text) {
        if (c < '0' || c > '9') return 0;
        id = id * 10 + unsigned(c - '0');
    }
    return id <= dash::kBackgroundFiles ? uint8_t(id) : 0;
}

// The id at the end of the URI ("/api/background/12?x" -> 12). Not 1..kBackgroundFiles: an error
// response has been sent.
bool readId(httpd_req_t* req, uint8_t& id) {
    id = placeId(uriTail(req, "/api/background/"));
    if (id == 0) {
        sendError(req, "404 Not Found", "No such background (1 to " + std::to_string(dash::kBackgroundFiles) + ").");
        return false;
    }
    return true;
}

esp_err_t getBackgroundList(httpd_req_t* req) {
    JsonDocument doc;
    doc["max"] = dash::kBackgroundFiles;
    doc["maxBytes"] = dash::kMaxUploadedAnimBytes;
    doc["free"] = storage::freeToShow() + logs::bytesToGive();
    JsonArray files = doc["files"].to<JsonArray>();
    // The files that are there, from the folder: opening every place to find them would take 16 ms
    // each.
    std::vector<uint8_t> ids;
    const std::string prefix = std::string(backdrop::kDir) + "/";
    for (const std::string& path : storage::listDir(backdrop::kDir)) {
        if (path.size() <= prefix.size() + 5 || path.compare(0, prefix.size(), prefix) != 0) continue;
        if (path.compare(path.size() - 5, 5, ".anim") != 0) continue;
        const uint8_t id = placeId(path.substr(prefix.size(), path.size() - prefix.size() - 5));
        if (id != 0 && backdrop::filePath(id) == path) ids.push_back(id);
    }
    std::sort(ids.begin(), ids.end());
    for (const uint8_t id : ids) {
        const std::string path = backdrop::filePath(id);
        storage::OpenFile f;
        if (!f.open(path.c_str())) continue;
        uint8_t head[dash::kBootAnimHeaderBytes] = {};
        const size_t n = f.file().read(head, sizeof head);
        JsonObject o = files.add<JsonObject>();
        o["id"] = std::to_string(id);
        o["size"] = f.file().size();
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

// With "?first=1" only its first frame, as a file of one frame: what the small previews of the web
// page need, at a fraction of a GIF's bytes.
esp_err_t getBackgroundFile(httpd_req_t* req) {
    constexpr const char* kMissing = "No picture has been uploaded here.";
    uint8_t id = 0;
    if (!readId(req, id)) return ESP_OK;
    const std::string path = backdrop::filePath(id);
    std::string first;
    if (!queryValue(req, "first", first) || first != "1") {
        return sendFile(req, path.c_str(), "application/octet-stream", kMissing);
    }
    storage::OpenFile opened;
    if (!opened.open(path.c_str())) return sendError(req, "404 Not Found", kMissing);
    fs::File& f = opened.file();
    const size_t size = f.size();
    std::vector<uint8_t> head(std::min(size, dash::kBootAnimMaxHeadBytes));
    dash::BootAnim anim;
    std::string err;
    if (f.read(head.data(), head.size()) != head.size() || !dash::parseBootAnim(head.data(), size, anim, err)) {
        return sendError(req, "500 Internal Server Error", "The picture on the dashboard is broken.");
    }
    size_t from = 0, to = 0;
    const std::vector<uint8_t> before = dash::bootAnimFirstFrameHead(anim, from, to);
    return sendFilePart(req, f, from, to, "application/octet-stream", before);
}

// Checked as the startup picture is (animation_upload.h); the dashboard only stores it.
esp_err_t putBackgroundFile(httpd_req_t* req) {
    uint8_t id = 0;
    if (!readId(req, id)) return ESP_OK;
    const std::string logName = "background " + std::to_string(id);
    JsonDocument doc;
    if (!storeAnimation(req, backdrop::filePath(id).c_str(), "picture", logName.c_str(), doc)) return ESP_OK;
    app::requests.backgrounds.fetch_add(1);  // pages that show it load it again
    doc["id"] = std::to_string(id);
    return sendJson(req, doc);
}

esp_err_t deleteBackgroundFile(httpd_req_t* req) {
    uint8_t id = 0;
    if (!readId(req, id)) return ESP_OK;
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
    const psram::Ptr<uint8_t> data = dash::animalFromName(name.c_str(), animal) ? backdrop::critterData(animal, size) : nullptr;
    if (!data) return sendError(req, "404 Not Found", "No such animal.");
    return sendBytes(req, data.get(), size);
}

}  // namespace

void registerBackgroundApi(httpd_handle_t s) {
    route(s, "/api/background", HTTP_GET, getBackgroundList);
    route(s, "/api/background/*", HTTP_GET, getBackgroundFile);
    routeWithContent(s, "/api/background/*", HTTP_PUT, putBackgroundFile);
    route(s, "/api/background/*", HTTP_DELETE, deleteBackgroundFile);
    route(s, "/api/critters/*", HTTP_GET, getCritters);
}

}  // namespace web
