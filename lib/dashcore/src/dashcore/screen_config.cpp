#include "screen_config.h"

#include <ArduinoJson.h>

#include "json_number.h"

namespace dash {
namespace {

// Default order of importance: auto-assign fills layout slots from the front of this list.
const char* const kDefaultValueKeys[] = {
    "rpm",  "clt",     "afr",    "batt",      "oil_temp", "oil_press",  "iat",  "map",
    "tps",  "speed",   "gear",   "ign_adv",   "afr_target", "fuel_press", "egt1", "lambda",
};

}  // namespace

double LayoutSettings::get(const std::string& key, double fallback) const {
    for (const auto& kv : items_) {
        if (kv.first == key) return kv.second;
    }
    return fallback;
}

bool LayoutSettings::has(const std::string& key) const {
    for (const auto& kv : items_) {
        if (kv.first == key) return true;
    }
    return false;
}

void LayoutSettings::set(const std::string& key, double value) {
    for (auto& kv : items_) {
        if (kv.first == key) {
            kv.second = value;
            return;
        }
    }
    items_.emplace_back(key, value);
}

std::vector<ValueSource> ScreenConfig::sources() const {
    std::vector<ValueSource> out;
    auto addKey = [&](const std::string& key) {
        ValueSource src;
        if (!ValueSource::fromKey(key, src)) return;
        for (const ValueSource& s : out) {
            if (s == src) return;
        }
        out.push_back(src);
    };
    for (const ScreenValue& v : values) addKey(v.key);
    for (const PageConfig& p : pages) {
        for (const std::string& key : p.assign) addKey(key);  // explicit keys not in the list
    }
    return out;
}

ScreenConfig defaultScreenConfig() {
    ScreenConfig cfg;
    for (const char* key : kDefaultValueKeys) {
        ScreenValue v;
        v.key = key;
        cfg.values.push_back(v);
    }
    PageConfig big;
    big.layout = "big1small4";
    PageConfig grid;
    grid.layout = "grid6";
    cfg.pages = {big, grid};
    return cfg;
}

bool parseScreenConfig(const char* json, size_t len, ScreenConfig& out,
                       std::vector<std::string>& warnings, std::string& err) {
    JsonDocument doc;
    DeserializationError e = deserializeJson(doc, json, len);
    if (e) {
        err = std::string("display.json: ") + e.c_str();
        return false;
    }
    JsonObjectConst root = doc.as<JsonObjectConst>();
    if (root.isNull()) {
        err = "display.json: not a JSON object";
        return false;
    }
    int schema = root["schema"] | kScreenSchema;
    if (schema > kScreenSchema) {
        err = "display.json was written by newer firmware (schema " + std::to_string(schema) + ")";
        return false;
    }

    ScreenConfig cfg = defaultScreenConfig();
    if (root["values"].is<JsonArrayConst>()) {
        cfg.values.clear();
        for (JsonObjectConst o : root["values"].as<JsonArrayConst>()) {
            ScreenValue v;
            v.key = o["key"] | "";
            ValueSource probe;
            if (!ValueSource::fromKey(v.key, probe)) {
                warnings.push_back("display.json: unknown value '" + v.key + "' ignored");
                continue;
            }
            v.enabled = o["enabled"] | true;
            v.label = o["label"] | "";
            v.unit = o["unit"] | "";
            int d = o["decimals"] | -1;
            v.decimals = int8_t(d < -1 ? -1 : (d > 6 ? 6 : d));
            cfg.values.push_back(v);
        }
    }

    if (root["pages"].is<JsonArrayConst>() && root["pages"].size() > 0) {
        cfg.pages.clear();
        for (JsonObjectConst o : root["pages"].as<JsonArrayConst>()) {
            PageConfig p;
            p.layout = o["layout"] | "big1small4";
            JsonVariantConst assign = o["assign"];
            if (assign.is<JsonArrayConst>()) {
                p.autoAssign = false;
                for (JsonVariantConst k : assign.as<JsonArrayConst>()) {
                    p.assign.push_back(k.is<const char*>() ? k.as<const char*>() : "");
                }
            }
            for (JsonPairConst kv : o["settings"].as<JsonObjectConst>()) {
                JsonVariantConst v = kv.value();
                if (v.is<bool>()) {
                    p.settings.set(kv.key().c_str(), v.as<bool>() ? 1.0 : 0.0);
                } else if (v.is<double>()) {
                    p.settings.set(kv.key().c_str(), jsonNumber(v, 0));
                }
            }
            cfg.pages.push_back(p);
        }
    }

    int active = root["activePage"] | 0;
    cfg.activePage = uint8_t(active >= 0 && size_t(active) < cfg.pages.size() ? active : 0);
    cfg.pixelShift = root["pixelShift"] | true;
    out = cfg;
    return true;
}

std::string serializeScreenConfig(const ScreenConfig& cfg) {
    JsonDocument doc;
    doc["schema"] = kScreenSchema;
    JsonArray values = doc["values"].to<JsonArray>();
    for (const ScreenValue& v : cfg.values) {
        JsonObject o = values.add<JsonObject>();
        o["key"] = v.key;
        if (!v.enabled) o["enabled"] = false;
        if (!v.label.empty()) o["label"] = v.label;
        if (!v.unit.empty()) o["unit"] = v.unit;
        if (v.decimals >= 0) o["decimals"] = v.decimals;
    }
    JsonArray pages = doc["pages"].to<JsonArray>();
    for (const PageConfig& p : cfg.pages) {
        JsonObject o = pages.add<JsonObject>();
        o["layout"] = p.layout;
        if (p.autoAssign) {
            o["assign"] = "auto";
        } else {
            JsonArray a = o["assign"].to<JsonArray>();
            for (const std::string& k : p.assign) a.add(k);
        }
        JsonObject s = o["settings"].to<JsonObject>();
        for (const auto& kv : p.settings.items()) s[kv.first] = kv.second;
    }
    doc["activePage"] = cfg.activePage;
    doc["pixelShift"] = cfg.pixelShift;
    std::string out;
    serializeJsonPretty(doc, out);
    out.push_back('\n');
    return out;
}

}  // namespace dash
