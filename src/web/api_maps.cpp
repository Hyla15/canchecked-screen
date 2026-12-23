// Map API: what the correction maps have collected (app/maps.h). How they are set is in display.json, and
// so in /api/screen.
//
//   GET    /api/maps        every map of the pages with all its cells, and the files of maps that no
//                           page has any more
//   DELETE /api/maps/<id>   starts one again: nothing is left of what it collected

#include <string>

#include "app/maps.h"
#include "http.h"
#include "server.h"

namespace web {
namespace {

esp_err_t getMaps(httpd_req_t* req) {
    JsonDocument doc;
    JsonArray out = doc["maps"].to<JsonArray>();
    for (const maps::Info& m : maps::list()) {
        JsonObject o = out.add<JsonObject>();
        o["id"] = m.id;
        o["live"] = m.live;
        if (!m.live) continue;
        o["key"] = m.key;
        o["loaded"] = m.loaded;
        if (!m.problem.empty()) o["problem"] = m.problem;
        o["measuredUnit"] = m.measuredUnit;
        o["targetUnit"] = m.targetUnit;
        o["odd"] = m.odd;
        JsonArray cells = o["cells"].to<JsonArray>();
        for (size_t i = 0; i < m.cells.size(); ++i) {
            const dash::CorrectionMap::Cell& c = m.cells[i];
            if (c.count == 0) continue;
            JsonArray cell = cells.add<JsonArray>();
            cell.add(i);
            cell.add(c.count);
            cell.add(c.sum);
            cell.add(c.corrected);
            cell.add(c.correction);
        }
    }
    return sendJson(req, doc);
}

esp_err_t deleteMap(httpd_req_t* req) {
    const std::string id = uriTail(req, "/api/maps/");
    if (!maps::exists(id)) return sendError(req, "404 Not Found", "There is no such map.");
    if (!maps::clear(id)) return sendError(req, "500 Internal Server Error", "The map could not be cleared.");
    return sendOk(req);
}

}  // namespace

void registerMapsApi(httpd_handle_t s) {
    route(s, "/api/maps", HTTP_GET, getMaps);
    route(s, "/api/maps/*", HTTP_DELETE, deleteMap);
}

}  // namespace web
