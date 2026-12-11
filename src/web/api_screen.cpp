// Screen API: the values the profile provides, the layouts, the screen configuration
// (display.json), a preview of a page, which page is shown, navigation, brightness and
// rotation.

#include <Arduino.h>
#include <LittleFS.h>
#include <esp_heap_caps.h>

#include <memory>
#include <string>
#include <vector>

#include "app/app_state.h"
#include "app/runtime.h"
#include "dashcore/channels.h"
#include "dashcore/gauge.h"
#include "dashcore/layout.h"
#include "dashcore/nav.h"
#include "dashcore/shift_light.h"
#include "display/boot_screen.h"
#include "http.h"
#include "input/nav_input.h"
#include "server.h"
#include "storage/fs_util.h"

namespace web {
namespace {

constexpr size_t kMaxScreenJson = 32 * 1024;

const char* kindName(dash::WidgetKind k) { return k == dash::WidgetKind::BigValue ? "big" : "value"; }

const char* settingTypeName(dash::SettingType t) {
    switch (t) {
        case dash::SettingType::Bool: return "bool";
        case dash::SettingType::Int: return "int";
        case dash::SettingType::Float: return "float";
    }
    return "int";
}

void putRect(JsonObject o, const dash::Rect& r) {
    o["x"] = r.x;
    o["y"] = r.y;
    o["w"] = r.w;
    o["h"] = r.h;
}

void putViewport(JsonDocument& doc, const dash::Viewport& vp) {
    JsonObject s = doc["screen"].to<JsonObject>();
    s["w"] = vp.width();
    s["h"] = vp.height();
    s["round"] = vp.round();
}

// The shift-light dots (when they are on), left to right: centre, radius and colour.
void putShiftLights(JsonDocument& doc, const dash::ScreenConfig& cfg, const dash::Viewport& vp) {
    if (!cfg.shiftLight.enabled) return;
    JsonArray dots = doc["shiftLights"].to<JsonArray>();
    const std::vector<dash::ShiftDot> placed = dash::shiftLightDots(vp);
    for (size_t i = 0; i < placed.size(); ++i) {
        JsonObject o = dots.add<JsonObject>();
        o["x"] = placed[i].x;
        o["y"] = placed[i].y;
        o["r"] = placed[i].r;
        char color[8];
        snprintf(color, sizeof color, "#%06lX", static_cast<unsigned long>(dash::shiftDotColor(int(i))));
        o["color"] = color;
    }
}

// The layout used for a page: the configured one, or the first that fits (as the screen does).
const dash::Layout* layoutFor(const std::string& id, const dash::Viewport& vp, bool& fallback) {
    const dash::Layout* l = dash::LayoutRegistry::find(id);
    fallback = l == nullptr || !l->supports(vp);
    if (fallback) {
        const auto ok = dash::LayoutRegistry::compatible(vp);
        l = ok.empty() ? nullptr : ok.front();
    }
    return l;
}

esp_err_t getCatalog(httpd_req_t* req) {
    const auto rt = app::runtime();
    JsonDocument doc;
    doc["gen"] = app::runtimeGeneration();
    doc["pg"] = rt->profileGeneration;
    JsonObject prof = doc["profile"].to<JsonObject>();
    prof["id"] = rt->profile.meta.id;
    prof["name"] = rt->profile.meta.name;
    prof["fromSeed"] = rt->profileFromSeed;
    prof["problem"] = rt->profileProblem;
    prof["bitrate"] = rt->profile.meta.bitrate;
    prof["autoBitrate"] = rt->profile.meta.autoBitrate;
    JsonArray warnings = prof["warnings"].to<JsonArray>();
    for (const std::string& w : rt->profile.warnings) warnings.add(w);

    const dash::ValueCatalog& cat = rt->profile.catalog;
    JsonArray values = doc["values"].to<JsonArray>();
    for (size_t slot = 0; slot < cat.size(); ++slot) {
        const dash::CatalogEntry& e = cat[slot];
        JsonObject o = values.add<JsonObject>();
        o["key"] = e.source.key();
        o["label"] = e.label;
        o["unit"] = e.unit;
        o["decimals"] = e.decimals;
        o["available"] = e.available;
        o["channel"] = e.source.kind == dash::ValueSource::Kind::Channel;
        if (e.hasRange) {  // plausible range: the page warns about values outside it
            o["min"] = e.rangeMin;
            o["max"] = e.rangeMax;
        }
        const dash::GaugeScale scale = dash::defaultGaugeScale(e);  // before display.json's overrides
        o["gaugeMin"] = scale.min;
        o["gaugeMax"] = scale.max;
        if (!e.signal.signal.empty()) {  // lets the page find bit names in signals.json
            o["msg"] = e.signal.msg;
            o["ext"] = e.signal.ext;
            o["signal"] = e.signal.signal;
        }
    }
    JsonArray channels = doc["channels"].to<JsonArray>();
    for (size_t i = 0; i < dash::kChannelCount; ++i) {
        const dash::ChannelInfo& c = dash::channelInfo(dash::Channel(i));
        JsonObject o = channels.add<JsonObject>();
        o["id"] = c.id;
        o["label"] = c.label;
        o["unit"] = c.unit;
        o["decimals"] = c.decimals;
        const int slot = cat.findChannel(c.channel);
        o["mapped"] = slot >= 0 && cat[size_t(slot)].available;
    }
    return sendJson(req, doc);
}

// signals.json of the active profile, streamed as it is (the browser lists free signals).
esp_err_t getSignals(httpd_req_t* req) {
    const auto rt = app::runtime();
    const std::string path = "/profiles/" + rt->profile.meta.id + "/signals.json";
    File f = LittleFS.open(path.c_str(), "r");
    if (!f || f.isDirectory()) return sendError(req, "404 Not Found", "The profile has no signal list.");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    char buf[1024];
    for (;;) {
        const size_t n = f.read(reinterpret_cast<uint8_t*>(buf), sizeof buf);
        if (n == 0) break;
        if (httpd_resp_send_chunk(req, buf, n) != ESP_OK) {
            f.close();
            return ESP_FAIL;
        }
        liveDuringRequest();
    }
    f.close();
    return httpd_resp_send_chunk(req, nullptr, 0);
}

esp_err_t getScreen(httpd_req_t* req) {
    const auto rt = app::runtime();
    JsonDocument cfg;
    deserializeJson(cfg, dash::serializeScreenConfig(rt->screen));
    JsonDocument doc;
    doc["gen"] = app::runtimeGeneration();
    doc["config"] = cfg;
    JsonArray w = doc["warnings"].to<JsonArray>();
    for (const std::string& s : rt->screenWarnings) w.add(s);
    return sendJson(req, doc);
}

esp_err_t putScreen(httpd_req_t* req) {
    std::string body;
    if (!readBody(req, body, kMaxScreenJson)) return ESP_OK;
    dash::ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    if (!dash::parseScreenConfig(body.data(), body.size(), cfg, warnings, err)) {
        return sendError(req, "400 Bad Request", err);
    }
    std::vector<std::string> after;
    if (!app::saveScreen(cfg, err, &after)) return sendError(req, "500 Internal Server Error", err);
    warnings.insert(warnings.end(), after.begin(), after.end());
    JsonDocument doc;
    doc["ok"] = true;
    doc["gen"] = app::runtimeGeneration();
    JsonArray w = doc["warnings"].to<JsonArray>();
    for (const std::string& s : warnings) w.add(s);
    return sendJson(req, doc);
}

// Preview of a custom page: its value items as slots (with "item", their index in
// "custom.items"), the status line as "status".
JsonDocument customPreview(const dash::PageConfig& page, const dash::ScreenConfig& cfg,
                           const dash::Viewport& vp, const app::Runtime& rt) {
    JsonDocument doc;
    putViewport(doc, vp);
    doc["fallback"] = false;
    doc["layout"] = dash::kCustomLayoutId;
    putShiftLights(doc, cfg, vp);
    const std::vector<dash::Rect> rects = dash::arrangeCustom(page.custom, vp, 2);
    const auto assigned = dash::assignCustom(page.custom, cfg, rt.profile.catalog);
    JsonArray slots = doc["slots"].to<JsonArray>();
    for (size_t i = 0; i < page.custom.items.size(); ++i) {
        const dash::CustomItem& item = page.custom.items[i];
        if (item.type == dash::CustomItemType::Status) {
            if (!rects[i].empty()) putRect(doc["status"].to<JsonObject>(), rects[i]);
            continue;
        }
        if (item.type == dash::CustomItemType::Clock) {
            if (!rects[i].empty()) putRect(doc["clock"].to<JsonObject>(), rects[i]);
            continue;
        }
        JsonObject o = slots.add<JsonObject>();
        o["name"] = "item" + std::to_string(i + 1);
        o["item"] = i;
        o["kind"] = item.big ? "big" : "value";
        o["style"] = dash::widgetStyleName(item.style);
        if (!rects[i].empty()) putRect(o["rect"].to<JsonObject>(), rects[i]);
        o["key"] = item.key;
        if (assigned[i].slot >= 0) {
            const dash::ValueDisplay d = dash::displayFor(assigned[i], cfg, rt.profile.catalog);
            o["label"] = d.label;
            o["unit"] = d.unit;
            o["available"] = rt.profile.catalog[size_t(assigned[i].slot)].available;
        } else {
            o["label"] = item.key;
            o["unit"] = "";
            o["available"] = false;
        }
    }
    return doc;
}

// POST /api/preview?page=N, body: a display.json (unsaved edits). Where each value would go.
esp_err_t postPreview(httpd_req_t* req) {
    std::string body;
    if (!readBody(req, body, kMaxScreenJson)) return ESP_OK;
    dash::ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    if (!dash::parseScreenConfig(body.data(), body.size(), cfg, warnings, err)) {
        return sendError(req, "400 Bad Request", err);
    }
    std::string pageText;
    size_t index = cfg.activePage;
    if (queryValue(req, "page", pageText)) index = size_t(strtoul(pageText.c_str(), nullptr, 10));
    if (index >= cfg.pages.size()) return sendError(req, "400 Bad Request", "No such page.");
    const dash::PageConfig& page = cfg.pages[index];

    const auto rt = app::runtime();
    const dash::Viewport vp = screenViewport();
    if (page.isCustom()) return sendJson(req, customPreview(page, cfg, vp, *rt));
    bool fallback = false;
    const dash::Layout* layout = layoutFor(page.layout, vp, fallback);
    JsonDocument doc;
    putViewport(doc, vp);
    doc["fallback"] = fallback;
    putShiftLights(doc, cfg, vp);
    if (layout == nullptr) return sendJson(req, doc);
    const dash::LayoutMeta& meta = layout->meta();
    doc["layout"] = meta.id;

    const auto assigned = dash::assignValues(meta, page, cfg, rt->profile.catalog);
    std::vector<bool> used(assigned.size());
    for (size_t i = 0; i < assigned.size(); ++i) used[i] = assigned[i].slot >= 0;
    const dash::LayoutPlacement p = layout->arrange(vp, page.settings, used);

    JsonArray slots = doc["slots"].to<JsonArray>();
    for (size_t i = 0; i < meta.slots.size(); ++i) {
        JsonObject o = slots.add<JsonObject>();
        o["name"] = meta.slots[i].name;
        o["kind"] = kindName(meta.slots[i].kind);
        o["style"] = dash::widgetStyleName(page.styleOf(i));
        if (i < p.slots.size() && !p.slots[i].empty()) putRect(o["rect"].to<JsonObject>(), p.slots[i]);
        if (i < assigned.size() && assigned[i].slot >= 0) {
            const dash::ValueDisplay d = dash::displayFor(assigned[i], cfg, rt->profile.catalog);
            o["key"] = rt->profile.catalog[size_t(assigned[i].slot)].source.key();
            o["label"] = d.label;
            o["unit"] = d.unit;
            o["available"] = rt->profile.catalog[size_t(assigned[i].slot)].available;
        }
    }
    if (!p.status.empty()) putRect(doc["status"].to<JsonObject>(), p.status);
    return sendJson(req, doc);
}

esp_err_t getLayouts(httpd_req_t* req) {
    const dash::Viewport vp = screenViewport();
    JsonDocument doc;
    putViewport(doc, vp);
    JsonArray list = doc["layouts"].to<JsonArray>();
    for (const dash::Layout* l : dash::LayoutRegistry::all()) {
        const dash::LayoutMeta& m = l->meta();
        JsonObject o = list.add<JsonObject>();
        o["id"] = m.id;
        o["name"] = m.name;
        o["description"] = m.description;
        o["fits"] = l->supports(vp);
        o["round"] = m.supportsRound;
        o["rect"] = m.supportsRect;
        JsonArray slots = o["slots"].to<JsonArray>();
        for (const dash::LayoutSlotSpec& s : m.slots) {
            JsonObject so = slots.add<JsonObject>();
            so["name"] = s.name;
            so["kind"] = kindName(s.kind);
            JsonArray pref = so["preferred"].to<JsonArray>();
            for (dash::Channel ch : s.preferred) pref.add(dash::channelInfo(ch).id);
        }
        JsonArray settings = o["settings"].to<JsonArray>();
        for (const dash::SettingSpec& s : m.settings) {
            JsonObject so = settings.add<JsonObject>();
            so["key"] = s.key;
            so["label"] = s.label;
            so["type"] = settingTypeName(s.type);
            so["default"] = s.defaultValue;
            so["min"] = s.min;
            so["max"] = s.max;
        }
        if (l->supports(vp)) {
            // Preview with every slot in use.
            const dash::LayoutPlacement p = l->arrange(vp, dash::LayoutSettings{}, std::vector<bool>(m.slots.size(), true));
            JsonArray rects = o["preview"].to<JsonArray>();
            for (const dash::Rect& r : p.slots) putRect(rects.add<JsonObject>(), r);
        }
    }
    return sendJson(req, doc);
}

esp_err_t postPage(httpd_req_t* req) {
    JsonDocument body;
    if (!readJson(req, body)) return ESP_OK;
    if (!body["index"].is<int>()) return sendError(req, "400 Bad Request", "Give the page index.");
    const int index = body["index"].as<int>();
    if (index < 0 || index > 255 || !app::showPage(uint8_t(index))) {
        return sendError(req, "400 Bad Request", "That page does not exist (or the screen is busy).");
    }
    JsonDocument doc;
    doc["ok"] = true;
    doc["page"] = index;
    return sendJson(req, doc);
}

esp_err_t postNav(httpd_req_t* req) {
    JsonDocument body;
    if (!readJson(req, body)) return ESP_OK;
    dash::NavAction a;
    if (!dash::navActionFromName(body["action"] | "", a)) {
        return sendError(req, "400 Bad Request", "Use left, right, up, down or click.");
    }
    if (!input::post(a)) return sendError(req, "503 Service Unavailable", "The screen is busy.");
    return sendOk(req);
}

void putDeviceJson(JsonDocument& doc) {
    const DisplayConfig d = app::getConfig().display;
    doc["brightness"] = d.brightness;
    doc["rotation"] = d.rotation;
    doc["width"] = d.width;
    doc["height"] = d.height;
    doc["round"] = d.round;
    doc["panel"] = panelTypeName(d.panel);
}

// A startup animation as the display plays it ("DBA1", see dashcore/boot_anim.h), so the
// Display tab can show it: /api/startup/raccoon, cat, monkey (built in) or custom (uploaded).
esp_err_t getStartupAnimation(httpd_req_t* req) {
    static const char kPrefix[] = "/api/startup/";
    std::string name = req->uri + sizeof kPrefix - 1;
    const size_t query = name.find('?');
    if (query != std::string::npos) name.resize(query);
    dash::StartupAnimation which;
    if (!dash::startupAnimationFromName(name.c_str(), which)) return sendError(req, "404 Not Found", "No such animation.");
    if (which == dash::StartupAnimation::Custom) {
        File f = LittleFS.open(bootscreen::kCustomPath, "r");
        if (!f || f.isDirectory()) return sendError(req, "404 Not Found", "No picture has been uploaded.");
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
    size_t size = 0;
    const uint8_t* data = bootscreen::animationData(which, size);
    if (data == nullptr) return sendError(req, "404 Not Found", "No such animation.");
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    return httpd_resp_send(req, reinterpret_cast<const char*>(data), ssize_t(size));
}

struct PsramFree {
    void operator()(uint8_t* p) const { heap_caps_free(p); }
};

// PUT /api/startup/custom, body: your own startup animation, converted by the Display tab
// ("DBA1"). Checked completely (every frame, and that it fits the screen) before it replaces
// the one stored; display.json "startup" then chooses it with "custom".
esp_err_t putStartupCustom(httpd_req_t* req) {
    constexpr size_t kSpareBytes = 64 * 1024;  // kept free on LittleFS for settings and journals
    constexpr int kMaxRecvTimeouts = 6;        // x recv_wait_timeout (5 s)
    const size_t len = req->content_len;
    if (len == 0) return sendError(req, "400 Bad Request", "The file is empty.");
    if (len > bootscreen::kCustomMaxBytes) {
        return sendError(req, "413 Payload Too Large", "The animation is larger than 1 MB, too large for the dashboard.");
    }
    if (len + kSpareBytes > storage::freeBytes()) {
        return sendError(req, "507 Insufficient Storage",
                         "Not enough room on the dashboard (" + std::to_string(storage::freeBytes() / 1024) +
                             " KB free). Delete a profile you no longer use.");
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
        return sendError(req, "400 Bad Request", "The dashboard cannot play this file: " + err + ".");
    }
    if (!storage::writeFileAtomic(bootscreen::kCustomPath, buf.get(), len)) {
        return sendError(req, "500 Internal Server Error", "The animation could not be saved.");
    }
    app::logf("[web] startup picture stored: %ux%u, %u frames, %u bytes", unsigned(anim.width),
              unsigned(anim.height), unsigned(anim.frameCount), unsigned(len));
    JsonDocument doc;
    doc["ok"] = true;
    doc["size"] = len;
    doc["width"] = anim.width;
    doc["height"] = anim.height;
    doc["frames"] = anim.frameCount;
    doc["frameMs"] = anim.frameMs;
    return sendJson(req, doc);
}

// DELETE /api/startup/custom: removes your own animation. With "custom" still chosen in
// display.json the dashboard then starts without one.
esp_err_t deleteStartupCustom(httpd_req_t* req) {
    if (!storage::removeFile(bootscreen::kCustomPath)) {
        return sendError(req, "500 Internal Server Error", "The picture could not be removed.");
    }
    return sendOk(req);
}

esp_err_t getDevice(httpd_req_t* req) {
    JsonDocument doc;
    putDeviceJson(doc);
    return sendJson(req, doc);
}

esp_err_t putDevice(httpd_req_t* req) {
    JsonDocument body;
    if (!readJson(req, body)) return ESP_OK;
    if (!body["brightness"].isNull()) {
        const int b = body["brightness"] | -1;
        if (b < 0 || b > 255) return sendError(req, "400 Bad Request", "Brightness is 0 to 255.");
        uint8_t level = uint8_t(b);
        app::requests.brightness.store(level);
        // Slider moves arrive in quick steps: save once it has stopped.
        app::updateConfigLater([](DeviceConfig& c, void* p) { c.display.brightness = *static_cast<uint8_t*>(p); },
                               &level);
    }
    if (!body["rotation"].isNull()) {
        const int r = body["rotation"] | -1;
        if (r < 0 || r > 3) return sendError(req, "400 Bad Request", "Rotation is 0 to 3 quarter turns.");
        uint8_t quarter = uint8_t(r);
        if (!app::updateConfig([](DeviceConfig& c, void* p) { c.display.rotation = *static_cast<uint8_t*>(p); },
                               &quarter)) {
            return sendError(req, "500 Internal Server Error", "The setting could not be saved.");
        }
        app::requests.rotation.store(int8_t(quarter));
    }
    JsonDocument doc;
    doc["ok"] = true;
    putDeviceJson(doc);
    return sendJson(req, doc);
}

}  // namespace

void registerScreenApi(httpd_handle_t s) {
    route(s, "/api/catalog", HTTP_GET, getCatalog);
    route(s, "/api/signals", HTTP_GET, getSignals);
    route(s, "/api/screen", HTTP_GET, getScreen);
    route(s, "/api/screen", HTTP_PUT, putScreen);
    route(s, "/api/preview", HTTP_POST, postPreview);
    route(s, "/api/layouts", HTTP_GET, getLayouts);
    route(s, "/api/page", HTTP_POST, postPage);
    route(s, "/api/nav", HTTP_POST, postNav);
    route(s, "/api/startup/custom", HTTP_PUT, putStartupCustom);
    route(s, "/api/startup/custom", HTTP_DELETE, deleteStartupCustom);
    route(s, "/api/startup/*", HTTP_GET, getStartupAnimation);
    route(s, "/api/device", HTTP_GET, getDevice);
    route(s, "/api/device", HTTP_PUT, putDevice);
}

}  // namespace web
