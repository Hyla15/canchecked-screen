#include "device_config.h"

#include <ArduinoJson.h>
#include <LittleFS.h>

#include <string>

#include "storage/fs_start.h"
#include "storage/fs_util.h"

namespace {

constexpr const char* kConfigDir = "/config";
constexpr const char* kDevicePath = "/config/device.json";

template <typename T>
void readField(JsonVariantConst src, const char* key, T& dst) {
    JsonVariantConst v = src[key];
    if (!v.isNull() && v.is<T>()) dst = v.as<T>();
}

void readPin(JsonVariantConst src, const char* key, int8_t& dst) {
    JsonVariantConst v = src[key];
    if (v.is<int>()) {
        int p = v.as<int>();
        if (p >= -1 && p <= 48) dst = int8_t(p);
    }
}

}  // namespace

const char* panelTypeName(PanelType t) {
    switch (t) {
        case PanelType::Auto: return "auto";
        case PanelType::CO5300: return "co5300";
        case PanelType::SH8601: return "sh8601";
    }
    return "auto";
}

bool panelTypeFromName(const char* name, PanelType& out) {
    if (name == nullptr) return false;
    if (strcasecmp(name, "auto") == 0) { out = PanelType::Auto; return true; }
    if (strcasecmp(name, "co5300") == 0) { out = PanelType::CO5300; return true; }
    if (strcasecmp(name, "sh8601") == 0) { out = PanelType::SH8601; return true; }
    return false;
}

namespace config {

static bool unread = false;  // the user's file is there: never the standard settings over it

bool load(DeviceConfig& cfg) {
    cfg = DeviceConfig{};
    if (!storage::ready()) {
        // Your CAN settings are not known, nor what is on the bus: stay out of it.
        cfg.can.listenOnly = true;
        return false;
    }
    if (!LittleFS.exists(kConfigDir)) LittleFS.mkdir(kConfigDir);
    std::string text;
    const storage::Found found = storage::readOwnFile(kDevicePath, text);
    if (found == storage::Found::No) return true;  // first start: defaults
    unread = found == storage::Found::Unread;
    if (unread) {
        cfg.can.listenOnly = true;  // as above
        log_e("device.json cannot be read: the standard settings until the next start, and the file stays as it is");
        return false;
    }

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, text);
    if (err) {
        log_w("device.json unreadable (%s), using defaults", err.c_str());
        return false;
    }

    // Migrations from older schema versions:
    // - Phase-1 files may hold can.bitrate/autoBitrate: ignored, the profile has them now.
    // - Schema 1 stored guessed display settings (panel co5300, offset 6,0, enable pin 42)
    //   that schema 2 replaced by detection and the vendor's behaviour: those are dropped.
    JsonVariantConst root = doc.as<JsonVariantConst>();
    const unsigned schema = root["schema"] | 1u;
    const bool displayGuesses = schema < 2;

    JsonVariantConst can = root["can"];
    readPin(can, "txPin", cfg.can.txPin);
    readPin(can, "rxPin", cfg.can.rxPin);
    readField(can, "listenOnly", cfg.can.listenOnly);

    JsonVariantConst d = root["display"];
    const char* panel = d["panel"] | (const char*)nullptr;
    if (panel && !displayGuesses) panelTypeFromName(panel, cfg.display.panel);
    readPin(d, "pinCs", cfg.display.pinCs);
    readPin(d, "pinSclk", cfg.display.pinSclk);
    readPin(d, "pinIo0", cfg.display.pinIo0);
    readPin(d, "pinIo1", cfg.display.pinIo1);
    readPin(d, "pinIo2", cfg.display.pinIo2);
    readPin(d, "pinIo3", cfg.display.pinIo3);
    readPin(d, "pinRst", cfg.display.pinRst);
    if (!displayGuesses) readPin(d, "pinEnable", cfg.display.pinEnable);
    readField(d, "width", cfg.display.width);
    readField(d, "height", cfg.display.height);
    if (!displayGuesses) {
        readField(d, "offsetX", cfg.display.offsetX);
        readField(d, "offsetY", cfg.display.offsetY);
    }
    readField(d, "rotation", cfg.display.rotation);
    cfg.display.rotation &= 3;
    readField(d, "round", cfg.display.round);
    readField(d, "spiFreq", cfg.display.spiFreq);
    readField(d, "brightness", cfg.display.brightness);
    readField(d, "touch", cfg.display.touch);
    JsonVariantConst hot = d["hot"];
    cfg.display.hot.enabled = hot["dim"] | false;
    cfg.display.hot.limitC = constrain(hot["limitC"] | dash::HotConfig::kDefaultC, dash::HotConfig::kMinC, dash::HotConfig::kMaxC);

    JsonVariantConst clock = root["clock"];
    cfg.clock.tz = clock["tz"] | "";
    cfg.clock.zone = clock["zone"] | "";

    JsonVariantConst motion = root["motion"];
    dash::motionFilterFromName(motion["filter"].as<const char*>(), cfg.motion.filter);
    cfg.motion.turn = int16_t(constrain(motion["turn"] | 0, -dash::kMaxMotionTurn, dash::kMaxMotionTurn));
    JsonVariantConst rest = motion["rest"];
    cfg.motion.rest = {rest[0] | 0.0f, rest[1] | 0.0f, rest[2] | 0.0f};
    cfg.motion.levelled = dash::isGravity(cfg.motion.rest);

    return true;
}

bool save(const DeviceConfig& cfg) {
    if (!storage::ready() || unread) return false;

    JsonDocument doc;
    doc["schema"] = DeviceConfig::kSchema;

    JsonObject can = doc["can"].to<JsonObject>();
    can["txPin"] = cfg.can.txPin;
    can["rxPin"] = cfg.can.rxPin;
    can["listenOnly"] = cfg.can.listenOnly;

    JsonObject d = doc["display"].to<JsonObject>();
    d["panel"] = panelTypeName(cfg.display.panel);
    d["pinCs"] = cfg.display.pinCs;
    d["pinSclk"] = cfg.display.pinSclk;
    d["pinIo0"] = cfg.display.pinIo0;
    d["pinIo1"] = cfg.display.pinIo1;
    d["pinIo2"] = cfg.display.pinIo2;
    d["pinIo3"] = cfg.display.pinIo3;
    d["pinRst"] = cfg.display.pinRst;
    d["pinEnable"] = cfg.display.pinEnable;
    d["width"] = cfg.display.width;
    d["height"] = cfg.display.height;
    d["offsetX"] = cfg.display.offsetX;
    d["offsetY"] = cfg.display.offsetY;
    d["rotation"] = cfg.display.rotation;
    d["round"] = cfg.display.round;
    d["spiFreq"] = cfg.display.spiFreq;
    d["brightness"] = cfg.display.brightness;
    d["touch"] = cfg.display.touch;
    if (cfg.display.hot != dash::HotConfig{}) {
        JsonObject hot = d["hot"].to<JsonObject>();
        hot["dim"] = cfg.display.hot.enabled;
        hot["limitC"] = cfg.display.hot.limitC;
    }

    if (!cfg.clock.tz.empty() || !cfg.clock.zone.empty()) {
        JsonObject clock = doc["clock"].to<JsonObject>();
        clock["tz"] = cfg.clock.tz;
        clock["zone"] = cfg.clock.zone;
    }

    const MotionConfig& m = cfg.motion;
    if (m.levelled || m.turn != 0 || m.filter != MotionConfig{}.filter) {
        JsonObject motion = doc["motion"].to<JsonObject>();
        motion["filter"] = dash::motionFilterName(m.filter);
        motion["turn"] = m.turn;
        if (m.levelled) {
            JsonArray rest = motion["rest"].to<JsonArray>();
            for (const float g : {m.rest.x, m.rest.y, m.rest.z}) rest.add(g);
        }
    }

    // Through a string, so a full storage (a short write) never replaces a good file.
    std::string text;
    serializeJsonPretty(doc, text);
    return storage::writeFileAtomic(kDevicePath, text);
}

void print(const DeviceConfig& cfg, Print& out) {
    out.printf("CAN:     tx=%d rx=%d mode=%s (bitrate: see 'profile')\n", cfg.can.txPin,
               cfg.can.rxPin, cfg.can.listenOnly ? "listen-only" : "normal");
    const DisplayConfig& d = cfg.display;
    char offset[24];
    if (d.offsetX < 0 && d.offsetY < 0) strlcpy(offset, "auto", sizeof offset);
    else snprintf(offset, sizeof offset, "%d,%d", d.offsetX, d.offsetY);
    out.printf("Display: panel=%s %ux%u%s rotation=%u (%u deg) offset=%s spi=%luHz brightness=%u touch=%s\n",
               panelTypeName(d.panel), d.width, d.height, d.round ? " round" : "", d.rotation,
               d.rotation * 90u, offset, (unsigned long)d.spiFreq, d.brightness, d.touch ? "on" : "off");
    out.printf("         cs=%d sclk=%d io=%d,%d,%d,%d rst=%d en=%d\n", d.pinCs, d.pinSclk, d.pinIo0,
               d.pinIo1, d.pinIo2, d.pinIo3, d.pinRst, d.pinEnable);
    out.printf("Clock:   time zone %s\n", cfg.clock.zone.empty() ? "not set (UTC)" : cfg.clock.zone.c_str());
    out.printf("Motion:  %s, turned %d deg, filter %s\n", cfg.motion.levelled ? "levelled" : "not levelled", cfg.motion.turn,
               dash::motionFilterName(cfg.motion.filter));
}

}  // namespace config
