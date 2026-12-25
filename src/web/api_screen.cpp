// Screen API: the values the profile provides, the layouts, the screen configuration
// (display.json), a preview of a page, which page is shown, navigation, brightness and
// rotation.

#include <Arduino.h>

#include <string>
#include <vector>

#include "animation_upload.h"
#include "app/app_state.h"
#include "app/runtime.h"
#include "app/safe_mode.h"
#include "dashcore/channels.h"
#include "dashcore/gauge.h"
#include "dashcore/layout.h"
#include "dashcore/nav.h"
#include "display/boot_screen.h"
#include "http.h"
#include "input/nav_input.h"
#include "server.h"
#include "storage/fs_util.h"
#include "storage/profile_store.h"
#include "tasks/tasks.h"

namespace web {
namespace {

// A display.json as the web page sends it. Eight pages with six gauges of five values each, every
// colour changed, and 30 values with a gradient and two alerts take 55 KB; on each page also a G-meter and
// all graphs, texts, icons and pictures that it can have, 87 KB.
constexpr size_t kMaxScreenJson = 96 * 1024;
// The longest that a choice of a page waits for something else that is being saved.
constexpr uint32_t kWaitForSaveMs = 3000;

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

// What a value in a slot of a preview shows, and whether the profile can decode it.
void putSlotValue(JsonObject o, const dash::AssignedValue& value, const dash::ScreenConfig& cfg,
                  const dash::ValueCatalog& catalog) {
    const dash::ValueDisplay d = dash::displayFor(value, cfg, catalog);
    o["label"] = d.label;
    o["unit"] = d.unit;
    o["available"] = catalog[size_t(value.slot)].available;
}

// GET /api/catalog: the active profile, the values it provides and every channel.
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
    addTexts(prof["warnings"].to<JsonArray>(), rt->profile.warnings);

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
        if (e.hasRange && e.source.fromCan()) {  // plausible range: the page warns about values outside it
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
    return sendFile(req, profiles::filePath(rt->profile.meta.id, "signals.json").c_str(), "application/json",
                    "The profile has no signal list.");
}

esp_err_t getScreen(httpd_req_t* req) {
    const auto rt = app::runtime();
    JsonDocument cfg;
    JsonDocument doc;
    doc["gen"] = app::runtimeGeneration();
    JsonArray w = doc["warnings"].to<JsonArray>();
    std::string stored;
    dash::ScreenConfig storedCfg;
    std::vector<std::string> storedWarnings;
    std::string parseErr;
    if (app::safeMode() && app::readStoredScreen(stored) &&
        dash::parseScreenConfig(stored.data(), stored.size(), storedCfg, storedWarnings, parseErr)) {
        // The screen shows the standard setup; the page edits yours, as stored.
        deserializeJson(cfg, dash::serializeScreenConfig(storedCfg));
        w.add("Safe mode: the dashboard shows the standard pages. These are your stored settings; saving them leaves safe mode.");
    } else {
        deserializeJson(cfg, dash::serializeScreenConfig(rt->screen));
        if (app::safeMode()) w.add("Safe mode: the dashboard shows the standard screen without your alerts (the stored settings could not be read).");
        addTexts(w, rt->screenWarnings);
    }
    doc["config"] = cfg;
    return sendJson(req, doc);
}

// The body as a display.json. On failure an error response has been sent.
bool readScreenConfig(httpd_req_t* req, dash::ScreenConfig& cfg, std::vector<std::string>& warnings) {
    std::string body;
    if (!readBody(req, body, kMaxScreenJson)) return false;
    std::string err;
    if (!dash::parseScreenConfig(body.data(), body.size(), cfg, warnings, err)) {
        sendError(req, "400 Bad Request", err);
        return false;
    }
    return true;
}

esp_err_t putScreen(httpd_req_t* req) {
    dash::ScreenConfig cfg;
    std::vector<std::string> warnings;
    if (!readScreenConfig(req, cfg, warnings)) return ESP_OK;
    std::string err;
    std::vector<std::string> after;
    if (!app::saveScreen(cfg, err, &after)) return sendError(req, "500 Internal Server Error", err);
    warnings.insert(warnings.end(), after.begin(), after.end());
    JsonDocument doc;
    doc["ok"] = true;
    doc["gen"] = app::runtimeGeneration();
    addTexts(doc["warnings"].to<JsonArray>(), warnings);
    return sendJson(req, doc);
}

// Preview of a custom page: its value items as slots (with "item", their index in
// "custom.items"), the status line as "status" and the clock as "clock". Its other items are not in it.
JsonDocument customPreview(const dash::PageConfig& page, const dash::ScreenConfig& cfg,
                           const dash::Viewport& vp, const app::Runtime& rt) {
    JsonDocument doc;
    putViewport(doc, vp);
    doc["fallback"] = false;
    doc["layout"] = dash::kCustomLayoutId;
    const std::vector<dash::Rect> rects = dash::arrangeCustom(page.custom, vp, 2);
    const auto assigned = dash::assignCustom(page.custom, cfg, rt.profile.catalog);
    JsonArray slots = doc["slots"].to<JsonArray>();
    for (size_t i = 0; i < page.custom.items.size(); ++i) {
        const dash::CustomItem& item = page.custom.items[i];
        if (!dash::sharesItemLimit(item.type)) continue;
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
            putSlotValue(o, assigned[i], cfg, rt.profile.catalog);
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
    dash::ScreenConfig cfg;
    std::vector<std::string> warnings;
    if (!readScreenConfig(req, cfg, warnings)) return ESP_OK;
    std::string pageText;
    size_t index = cfg.activePage;
    if (queryValue(req, "page", pageText)) index = size_t(strtoul(pageText.c_str(), nullptr, 10));
    if (index >= cfg.pages.size()) return sendError(req, "400 Bad Request", "No such page.");
    const dash::PageConfig& page = cfg.pages[index];

    const auto rt = app::runtime();
    const dash::Viewport vp = screenViewport();
    if (page.isCustom()) return sendJson(req, customPreview(page, cfg, vp, *rt));
    bool fallback = false;
    const dash::Layout* layout = dash::LayoutRegistry::forScreen(page.layout, vp, fallback);
    JsonDocument doc;
    putViewport(doc, vp);
    doc["fallback"] = fallback;
    if (layout == nullptr) return sendJson(req, doc);
    const dash::LayoutMeta& meta = layout->meta();
    doc["layout"] = meta.id;

    const dash::PagePlan plan = dash::planPage(*layout, page, cfg, rt->profile.catalog, vp);
    const std::vector<dash::AssignedValue>& assigned = plan.assigned;
    const dash::LayoutPlacement& p = plan.placement;

    JsonArray slots = doc["slots"].to<JsonArray>();
    for (size_t i = 0; i < meta.slots.size(); ++i) {
        JsonObject o = slots.add<JsonObject>();
        o["name"] = meta.slots[i].name;
        o["kind"] = kindName(meta.slots[i].kind);
        o["style"] = dash::widgetStyleName(page.styleOf(i));
        if (i < p.slots.size() && !p.slots[i].empty()) putRect(o["rect"].to<JsonObject>(), p.slots[i]);
        if (i < assigned.size() && assigned[i].slot >= 0) {
            o["key"] = rt->profile.catalog[size_t(assigned[i].slot)].source.key();
            putSlotValue(o, assigned[i], cfg, rt->profile.catalog);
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
    if (index < 0 || size_t(index) >= app::runtime()->screen.pages.size()) return sendError(req, "400 Bad Request", "That page does not exist.");
    // The choice before this one can just be on its way to the storage: that takes longer than the display or a knob can wait.
    if (!app::showPage(uint8_t(index), kWaitForSaveMs)) return sendError(req, "503 Service Unavailable", "The screen is busy. Try again.");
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
    if (!input::post(a)) return sendError(req, "503 Service Unavailable", "The screen is busy. Try again.");
    return sendOk(req);
}

void putDeviceJson(JsonDocument& doc) {
    const DeviceConfig cfg = app::getConfig();
    const DisplayConfig& d = cfg.display;
    doc["brightness"] = d.brightness;
    doc["rotation"] = d.rotation;
    doc["touch"] = d.touch;
    JsonObject hot = doc["hot"].to<JsonObject>();
    hot["dim"] = d.hot.enabled;
    hot["limitC"] = d.hot.limitC;
    hot["dimmed"] = app::status.displayDimmed.load();
    doc["width"] = d.width;
    doc["height"] = d.height;
    doc["round"] = d.round;
    doc["panel"] = panelTypeName(d.panel);
    JsonObject motion = doc["motion"].to<JsonObject>();
    motion["sensor"] = tasks::motionStatus().works;
    motion["levelled"] = cfg.motion.levelled;
    motion["filter"] = dash::motionFilterName(cfg.motion.filter);
    motion["turn"] = cfg.motion.turn;
}

// A startup animation as the display plays it ("DBA1", see dashcore/boot_anim.h), so the
// Display tab can show it: /api/startup/raccoon, cat, monkey (built in) or custom (uploaded).
esp_err_t getStartupAnimation(httpd_req_t* req) {
    const std::string name = uriTail(req, "/api/startup/");
    dash::StartupAnimation which;
    if (!dash::startupAnimationFromName(name.c_str(), which)) return sendError(req, "404 Not Found", "No such animation.");
    if (which == dash::StartupAnimation::Custom) {
        return sendFile(req, bootscreen::kCustomPath, "application/octet-stream", "No picture has been uploaded.");
    }
    size_t size = 0;
    const psram::Ptr<uint8_t> data = bootscreen::animationData(which, size);
    if (!data) return sendError(req, "404 Not Found", "No such animation.");
    return sendBytes(req, data.get(), size);
}

// PUT /api/startup/custom, body: your own startup animation, converted by the Display tab
// ("DBA1"). Checked completely (animation_upload.h) before it replaces the one stored;
// display.json "startup" then chooses it with "custom".
esp_err_t putStartupCustom(httpd_req_t* req) {
    JsonDocument doc;
    if (!storeAnimation(req, bootscreen::kCustomPath, "animation", "startup picture", doc)) return ESP_OK;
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

// All of it is checked before any of it is used.
esp_err_t putDevice(httpd_req_t* req) {
    JsonDocument body;
    if (!readJson(req, body)) return ESP_OK;
    const JsonVariantConst brightness = body["brightness"], rotation = body["rotation"], touch = body["touch"], h = body["hot"], m = body["motion"];
    const DeviceConfig now = app::getConfig();
    const int level = brightness | -1, quarters = rotation | -1;
    if (!brightness.isNull() && (level < 0 || level > 255)) return sendError(req, "400 Bad Request", "Brightness is 0 to 255.");
    if (!rotation.isNull() && (quarters < 0 || quarters > 3)) return sendError(req, "400 Bad Request", "Rotation is 0 to 3 quarter turns.");
    if (!touch.isNull() && !touch.is<bool>()) return sendError(req, "400 Bad Request", "Touch is true or false.");
    dash::HotConfig hot = now.display.hot;
    if (!h.isNull()) {
        hot.limitC = h["limitC"] | hot.limitC;
        hot.enabled = h["dim"] | hot.enabled;
        if ((!h["dim"].isNull() && !h["dim"].is<bool>()) || (!h["limitC"].isNull() && !h["limitC"].is<int>()) ||
            hot.limitC < dash::HotConfig::kMinC || hot.limitC > dash::HotConfig::kMaxC) {
            return sendError(req, "400 Bad Request", "Dimming when hot: dim is true or false, limitC 50 to 100.");
        }
    }
    MotionConfig motion = now.motion;
    if (!m.isNull()) {
        if (!m["filter"].isNull() && !dash::motionFilterFromName(m["filter"].as<const char*>(), motion.filter)) {
            return sendError(req, "400 Bad Request", "The filter is calm or quick.");
        }
        if (!m["turn"].isNull()) {
            const int turn = m["turn"] | dash::kMaxMotionTurn + 1;
            if (turn < -dash::kMaxMotionTurn || turn > dash::kMaxMotionTurn) {
                return sendError(req, "400 Bad Request", "The screen is turned -180 to 180 degrees.");
            }
            motion.turn = int16_t(turn);
        }
    }

    if (!brightness.isNull()) {
        app::requests.brightness.store(uint8_t(level));
        // Slider moves arrive in quick steps: save once it has stopped.
        app::updateConfigLater([&](DeviceConfig& c) { c.display.brightness = uint8_t(level); });
    }
    if (!rotation.isNull() || !touch.isNull() || !h.isNull() || !m.isNull()) {
        const bool saved = app::updateConfig([&](DeviceConfig& c) {
            if (!rotation.isNull()) c.display.rotation = uint8_t(quarters);
            if (!touch.isNull()) c.display.touch = touch.as<bool>();
            if (!h.isNull()) c.display.hot = hot;
            if (!m.isNull()) {
                c.motion.filter = motion.filter;
                c.motion.turn = motion.turn;
            }
        });
        if (!rotation.isNull()) app::requests.rotation.store(int8_t(quarters));
        if (!h.isNull()) app::requests.hotSettings.store(true);
        if (!rotation.isNull() || !m.isNull()) tasks::motionSettingsChanged();
        if (!saved) return sendError(req, "500 Internal Server Error", "The setting is used now, but could not be saved. Try again in a moment.");
    }
    JsonDocument doc;
    doc["ok"] = true;
    putDeviceJson(doc);
    return sendJson(req, doc);
}

// POST /api/device/level: the car stands still on a flat place now, so what the motion sensor measures is
// gravity. 409 with the reason when it cannot be done now.
esp_err_t postLevel(httpd_req_t* req) {
    dash::Vec3 rest;
    const dash::LevelProblem problem = tasks::levelMotion(rest);
    if (problem != dash::LevelProblem::None) return sendError(req, "409 Conflict", dash::levelProblemText(problem));
    const bool saved = app::updateConfig([&](DeviceConfig& c) {
        c.motion.levelled = true;
        c.motion.rest = rest;
    });
    tasks::motionSettingsChanged();
    if (!saved) return sendError(req, "500 Internal Server Error", "The setting could not be saved.");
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
    routeWithContent(s, "/api/screen", HTTP_PUT, putScreen);
    routeWithContent(s, "/api/preview", HTTP_POST, postPreview);
    route(s, "/api/layouts", HTTP_GET, getLayouts);
    routeWithContent(s, "/api/page", HTTP_POST, postPage);
    routeWithContent(s, "/api/nav", HTTP_POST, postNav);
    routeWithContent(s, "/api/startup/custom", HTTP_PUT, putStartupCustom);
    route(s, "/api/startup/custom", HTTP_DELETE, deleteStartupCustom);
    route(s, "/api/startup/*", HTTP_GET, getStartupAnimation);
    route(s, "/api/device", HTTP_GET, getDevice);
    routeWithContent(s, "/api/device", HTTP_PUT, putDevice);
    route(s, "/api/device/level", HTTP_POST, postLevel);
}

}  // namespace web
