// Profiles API: the list of profiles, switching, uploading the files of a profile (staged,
// then committed all at once), downloading them, deleting a profile, and putting a built-in
// profile back. The browser parses the DBC and builds signals.json and mapping.json itself
// (web/js/profile/), so the dashboard only stores and checks files.

#include <Arduino.h>
#include <LittleFS.h>

#include <memory>
#include <string>
#include <vector>

#include "app/logs.h"
#include "app/runtime.h"
#include "dashcore/profile.h"
#include "dashcore/upload_room.h"
#include "http.h"
#include "server.h"
#include "storage/fs_util.h"
#include "storage/profile_store.h"

namespace web {
namespace {

constexpr size_t kMaxFileBytes = 4 * 1024 * 1024;
constexpr size_t kMaxWholeBytes = 512 * 1024;  // profile.json and mapping.json: they are read into memory, not in pieces
constexpr size_t kChunk = 4096;

void putProfileResult(JsonDocument& doc) {
    const auto rt = app::runtime();
    doc["gen"] = app::runtimeGeneration();
    doc["pg"] = rt ? rt->profileGeneration : 0;
    JsonObject loaded = doc["loaded"].to<JsonObject>();
    if (!rt) return;
    loaded["id"] = rt->profile.meta.id;
    loaded["fromSeed"] = rt->profileFromSeed;
    loaded["problem"] = rt->profileProblem;
    addTexts(loaded["warnings"].to<JsonArray>(), rt->profile.warnings);
}

// GET /api/profiles
esp_err_t getProfiles(httpd_req_t* req) {
    profiles::Index idx;
    std::vector<profiles::Summary> list;
    std::string err;
    if (!profiles::list(idx, list, err)) return sendError(req, "500 Internal Server Error", err);
    JsonDocument doc;
    doc["active"] = idx.active;
    JsonArray arr = doc["profiles"].to<JsonArray>();
    for (const profiles::Summary& s : list) {
        JsonObject o = arr.add<JsonObject>();
        o["id"] = s.id;
        o["name"] = s.info.meta.name;
        o["active"] = s.active;
        o["hasDbc"] = s.info.hasSource;
        o["fileName"] = s.info.fileName;
        o["version"] = s.info.version;
        o["size"] = s.info.size;
        o["createdAt"] = s.info.createdAt;
        o["updatedAt"] = s.info.updatedAt;
        o["bitrate"] = s.info.meta.bitrate;
        o["autoBitrate"] = s.info.meta.autoBitrate;
        if (!s.problem.empty()) o["problem"] = s.problem;
    }
    std::vector<profiles::Builtin> seeds;
    JsonArray b = doc["builtins"].to<JsonArray>();
    if (profiles::builtins(seeds, err)) {
        for (const profiles::Builtin& s : seeds) {
            JsonObject o = b.add<JsonObject>();
            o["id"] = s.id;
            o["name"] = s.name;
            o["installed"] = s.installed;
        }
    }
    doc["fsUsed"] = storage::usedToShow();
    doc["fsTotal"] = storage::totalBytes();
    doc["maxFile"] = kMaxFileBytes;
    putProfileResult(doc);
    return sendJson(req, doc);
}

// POST /api/profiles/active {"id": "emu_black"}
esp_err_t postActive(httpd_req_t* req) {
    JsonDocument body;
    if (!readJson(req, body, 256)) return ESP_OK;
    const std::string id = body["id"] | "";
    std::string err;
    const bool ok = app::changeProfiles([&](std::string& e) { return profiles::setActive(id, e); }, true, err);
    if (!ok) return sendError(req, "400 Bad Request", err);
    JsonDocument doc;
    doc["ok"] = true;
    putProfileResult(doc);
    return sendJson(req, doc);
}

bool fileParams(httpd_req_t* req, std::string& id, std::string& name) {
    if (!queryValue(req, "id", id) || !queryValue(req, "name", name)) {
        sendError(req, "400 Bad Request", "Give the profile id and the file name.");
        return false;
    }
    if (!dash::isValidProfileId(id)) {
        sendError(req, "400 Bad Request", dash::kProfileIdRule);
        return false;
    }
    if (!dash::isProfileFileName(name)) {
        sendError(req, "400 Bad Request", "A profile has profile.json, signals.json, mapping.json and source.dbc.");
        return false;
    }
    return true;
}

// PUT /api/profiles/file?id=<id>&name=<file>, body: the file. Stored next to the current
// file until POST /api/profiles/commit.
esp_err_t putFile(httpd_req_t* req) {
    std::string id;
    std::string name;
    if (!fileParams(req, id, name)) return ESP_OK;
    const bool whole = name == "profile.json" || name == "mapping.json";
    if (!checkUpload(req, whole ? kMaxWholeBytes : kMaxFileBytes,
                     whole ? "The file is larger than 512 KB, too large for the dashboard." : "The file is larger than 4 MB, too large for the dashboard.")) {
        return ESP_OK;
    }
    const size_t len = req->content_len;
    std::string err;
    if (!profiles::prepareStaging(id, err)) return sendError(req, "500 Internal Server Error", err);
    const std::string path = profiles::stagedPath(id, name);
    // Under a name that no commit looks for until the last piece is there and the whole was compared with
    // the request's code (receivePiece).
    const std::string part = path + ".tmp";
    std::unique_ptr<char[]> buf(new (std::nothrow) char[kChunk]);
    if (!buf) return sendError(req, "503 Service Unavailable", "Not enough memory right now. Try again in a moment.");
    File f = LittleFS.open(part.c_str(), "w");
    if (!f) return sendError(req, "500 Internal Server Error", "Cannot write " + path + ".");

    const logs::RoomChanges changes;
    // It is only whole when it is in the storage: so a log makes way for the piece that comes next, not for all of it.
    std::vector<uint32_t> gone;
    dash::PieceRoom room(len, storage::freeBytes(), storage::kSpareBytes);
    size_t got = 0;
    while (got < len) {
        const int n = receivePiece(req, buf.get(), len - got < kChunk ? len - got : kChunk);
        if (n <= 0) {
            f.close();
            LittleFS.remove(part.c_str());
            return sendBrokenUpload(req, gone);
        }
        const size_t needed = room.before(size_t(n));
        if (needed > 0 && !logs::makeRoom(needed, gone)) {
            f.close();
            LittleFS.remove(part.c_str());
            return sendError(req, "507 Insufficient Storage", dash::joined(storage::noRoomMessage(), dash::logsGoneText(gone)));
        }
        if (f.write(reinterpret_cast<const uint8_t*>(buf.get()), size_t(n)) != size_t(n)) {
            f.close();
            LittleFS.remove(part.c_str());
            return sendError(req, "507 Insufficient Storage", dash::joined("Writing failed: the dashboard's storage is full.", dash::logsGoneText(gone)));
        }
        got += size_t(n);
    }
    f.close();
    if (storage::storedSize(part.c_str()) != int32_t(len)) {
        LittleFS.remove(part.c_str());
        return sendError(req, "507 Insufficient Storage", dash::joined("Writing failed: the dashboard's storage is full.", dash::logsGoneText(gone)));
    }
    if (!LittleFS.rename(part.c_str(), path.c_str())) {
        LittleFS.remove(part.c_str());
        return sendError(req, "500 Internal Server Error", dash::joined("Cannot write " + path + ".", dash::logsGoneText(gone)));
    }
    storage::contentsChanged();
    JsonDocument doc;
    doc["ok"] = true;
    doc["size"] = got;
    return sendJson(req, doc);
}

// GET /api/profiles/file?id=<id>&name=<file>: the stored file as it is.
esp_err_t getFile(httpd_req_t* req) {
    std::string id;
    std::string name;
    if (!fileParams(req, id, name)) return ESP_OK;
    const bool json = name.size() > 5 && name.compare(name.size() - 5, 5, ".json") == 0;
    return sendFile(req, profiles::filePath(id, name).c_str(), json ? "application/json" : "application/octet-stream",
                    "The profile has no " + name + ".");
}

esp_err_t sendCommitResult(httpd_req_t* req, const profiles::CommitResult& result) {
    JsonDocument doc;
    doc["ok"] = true;
    doc["created"] = result.created;
    addTexts(doc["warnings"].to<JsonArray>(), result.warnings);
    putProfileResult(doc);
    return sendJson(req, doc);
}

// POST /api/profiles/commit {"id": "emu_black", "files": ["source.dbc", ...], "activate": true}
esp_err_t postCommit(httpd_req_t* req) {
    JsonDocument body;
    if (!readJson(req, body, 1024)) return ESP_OK;
    const std::string id = body["id"] | "";
    std::vector<std::string> files;
    for (JsonVariantConst v : body["files"].as<JsonArrayConst>()) files.push_back(v | "");
    const bool activate = body["activate"] | false;

    profiles::Index idx;
    std::string err;
    const bool isActive = profiles::readIndex(idx, err) && idx.active == id;
    profiles::CommitResult result;
    const bool ok = app::changeProfiles(
        [&](std::string& e) {
            if (!profiles::commit(id, files, result, e)) return false;
            return !activate || profiles::setActive(id, e);
        },
        activate || isActive, err);
    if (!ok) return sendError(req, "400 Bad Request", err);
    return sendCommitResult(req, result);
}

// The HTTP status for a built-in profile that could not be added.
const char* builtinErrorStatus(const std::string& id) {
    std::vector<profiles::Builtin> seeds;
    std::string err;
    if (!profiles::builtins(seeds, err)) return "500 Internal Server Error";
    for (const profiles::Builtin& s : seeds) {
        if (s.id == id) return s.installed ? "409 Conflict" : "400 Bad Request";
    }
    return "404 Not Found";
}

// POST /api/profiles/builtin {"id": "haltech"}: puts a built-in profile back in the list.
esp_err_t postBuiltin(httpd_req_t* req) {
    JsonDocument body;
    if (!readJson(req, body, 256)) return ESP_OK;
    const std::string id = body["id"] | "";
    std::string err;
    profiles::CommitResult result;
    if (!app::changeProfiles([&](std::string& e) { return profiles::addBuiltin(id, result, e); }, false, err)) {
        return sendError(req, builtinErrorStatus(id), err);
    }
    return sendCommitResult(req, result);
}

// DELETE /api/profiles?id=<id>
esp_err_t deleteProfile(httpd_req_t* req) {
    std::string id;
    if (!queryValue(req, "id", id)) return sendError(req, "400 Bad Request", "Which profile?");
    std::string err;
    if (!app::changeProfiles([&](std::string& e) { return profiles::remove(id, e); }, false, err)) {
        return sendError(req, "400 Bad Request", err);
    }
    return sendOk(req);
}

}  // namespace

void registerProfilesApi(httpd_handle_t s) {
    route(s, "/api/profiles", HTTP_GET, getProfiles);
    route(s, "/api/profiles", HTTP_DELETE, deleteProfile);
    routeWithContent(s, "/api/profiles/active", HTTP_POST, postActive);
    route(s, "/api/profiles/file", HTTP_GET, getFile);
    routeWithContent(s, "/api/profiles/file", HTTP_PUT, putFile);
    routeWithContent(s, "/api/profiles/commit", HTTP_POST, postCommit);
    routeWithContent(s, "/api/profiles/builtin", HTTP_POST, postBuiltin);
}

}  // namespace web
