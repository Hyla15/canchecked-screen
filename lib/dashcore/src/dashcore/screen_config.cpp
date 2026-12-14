#include "screen_config.h"

#include <ArduinoJson.h>

#include <cmath>
#include <cstdlib>
#include <cstring>

#include "gauge_design.h"
#include "json_number.h"

namespace dash {
namespace {

// Default order of importance: auto-assign fills layout slots from the front of this list.
const char* const kDefaultValueKeys[] = {
    "rpm",  "clt",     "afr",    "batt",      "oil_temp", "oil_press",  "iat",  "map",
    "tps",  "speed",   "gear",   "ign_adv",   "afr_target", "fuel_press", "egt1", "lambda",
    "lambda_target",
};

// Redraw interval per refresh level (ms), see refreshIntervalMs().
const uint16_t kRefreshMs[kRefreshMax + 1] = {2000, 1000, 700, 500, 300, 200, 150, 100, 70, 50, 0};

bool parseColor(JsonVariantConst v, uint32_t& out) {
    const char* s = v.as<const char*>();
    if (s == nullptr || s[0] != '#') return false;
    uint32_t rgb = 0;
    int digits = 0;
    for (const char* c = s + 1; *c; ++c, ++digits) {
        int d;
        if (*c >= '0' && *c <= '9') d = *c - '0';
        else if (*c >= 'a' && *c <= 'f') d = *c - 'a' + 10;
        else if (*c >= 'A' && *c <= 'F') d = *c - 'A' + 10;
        else return false;
        rgb = (rgb << 4) | uint32_t(d);
    }
    if (digits != 6) return false;
    out = rgb;
    return true;
}

std::string colorText(uint32_t rgb) {
    static const char kHex[] = "0123456789ABCDEF";
    std::string s = "#";
    for (int shift = 20; shift >= 0; shift -= 4) s.push_back(kHex[(rgb >> shift) & 0xF]);
    return s;
}

constexpr size_t kMaxSlotStyles = 16;

// "assign", "settings" and "styles" of a page or of a saved layout.
void readLayoutState(JsonObjectConst o, bool& autoAssign, std::vector<std::string>& assign,
                     LayoutSettings& settings, std::vector<WidgetStyle>& styles) {
    JsonVariantConst a = o["assign"];
    autoAssign = true;
    assign.clear();
    if (a.is<JsonArrayConst>()) {
        autoAssign = false;
        for (JsonVariantConst k : a.as<JsonArrayConst>()) {
            assign.push_back(k.is<const char*>() ? k.as<const char*>() : "");
        }
    }
    for (JsonPairConst kv : o["settings"].as<JsonObjectConst>()) {
        JsonVariantConst v = kv.value();
        if (v.is<bool>()) {
            settings.set(kv.key().c_str(), v.as<bool>() ? 1.0 : 0.0);
        } else if (v.is<double>()) {
            settings.set(kv.key().c_str(), jsonNumber(v, 0));
        }
    }
    // A style this firmware does not know (a newer one's) draws as a number.
    styles.clear();
    for (JsonVariantConst st : o["styles"].as<JsonArrayConst>()) {
        if (styles.size() >= kMaxSlotStyles) break;
        WidgetStyle style = WidgetStyle::Number;
        widgetStyleFromName(st.as<const char*>(), style);
        styles.push_back(style);
    }
    while (!styles.empty() && styles.back() == WidgetStyle::Number) styles.pop_back();
}

// "custom" of a page. Items that make no sense are dropped with a warning; positions are
// not limited to the canvas (the firmware clips them to the screen).
// true/false, or a number (0 is false), as the web UI reads it.
bool jsonFlag(JsonVariantConst v, bool fallback) {
    if (v.is<bool>()) return v.as<bool>();
    if (v.is<double>()) return v.as<double>() != 0;
    return fallback;
}

// One end of a gauge scale: a finite number, or unset.
void readGaugeEnd(JsonVariantConst v, bool& has, float& out) {
    has = false;
    if (!v.is<double>()) return;
    const double d = jsonNumber(v, 0);
    if (!std::isfinite(d) || std::fabs(d) > 1e9) return;
    out = float(d);
    has = true;
}

// A gauge's look ("look" of an item, "gaugeLook" of the root). Unknown names fall back to the
// defaults, as the web page reads them.
void readLook(JsonObjectConst o, GaugeLook& out) {
    GaugeDesign design = GaugeDesign::Classic;
    gaugeDesignFromName(o["design"] | "classic", design);
    out = defaultLook(design);
    JsonVariantConst arc = o["arc"];
    if (arc.is<int>()) {
        const std::string text = std::to_string(arc.as<int>());
        gaugeArcFromName(text.c_str(), out.arc);
    } else {
        gaugeArcFromName(arc.as<const char*>(), out.arc);
    }
    if (o["scaleNumbers"].is<bool>()) out.scaleNumbers = o["scaleNumbers"].as<bool>();
    if (o["minorTicks"].is<bool>()) out.minorTicks = o["minorTicks"].as<bool>();
    gaugeThicknessFromName(o["needle"].as<const char*>(), out.needle);
    gaugeThicknessFromName(o["band"].as<const char*>(), out.band);
    for (JsonPairConst kv : o["colors"].as<JsonObjectConst>()) {
        LookRole role;
        if (!lookRoleFromName(kv.key().c_str(), role)) continue;
        const char* text = kv.value().as<const char*>();
        uint32_t rgb;
        if (text != nullptr && std::strcmp(text, "none") == 0) {
            out.setColor(role, kNoColor);
        } else if (parseColor(kv.value(), rgb)) {
            out.setColor(role, rgb);
        }
    }
}

// Only what differs from the design's defaults (the design always).
void writeLook(JsonObject o, const GaugeLook& l) {
    o["design"] = gaugeDesignName(l.design);
    if (l.arc != GaugeArc::Auto) o["arc"] = gaugeArcName(l.arc);
    if (!l.scaleNumbers) o["scaleNumbers"] = false;
    if (l.minorTicks != designMinorTicks(l.design)) o["minorTicks"] = l.minorTicks;
    if (l.needle != GaugeThickness::Normal && designHasNeedle(l.design)) o["needle"] = gaugeThicknessName(l.needle);
    if (l.band != GaugeThickness::Normal && designHasBand(l.design)) o["band"] = gaugeThicknessName(l.band);
    if (l.own != 0) {
        JsonObject colors = o["colors"].to<JsonObject>();
        for (size_t i = 0; i < kLookRoles; ++i) {
            const LookRole r = LookRole(i);
            if (!l.hasOwn(r)) continue;
            colors[lookRoleName(r)] = l.colors[i] == kNoColor ? std::string("none") : colorText(l.colors[i]);
        }
    }
}

// A page's "background"; what this firmware does not know is left at the default.
void readBackground(JsonObjectConst o, PageBackground& out, const std::string& where,
                    std::vector<std::string>& warnings) {
    out = PageBackground{};
    if (o.isNull()) return;
    const char* type = o["type"] | "theme";
    if (!backgroundTypeFromName(type, out.type)) {
        warnings.push_back("display.json: " + where + ": unknown background \"" + type + "\"");
    }
    JsonVariantConst file = o["file"];
    const int id = file.is<const char*>() ? std::atoi(file.as<const char*>()) : (file | 0);
    if (id >= 1 && id <= kBackgroundFiles) out.file = uint8_t(id);
    const double darken = jsonNumber(o["darken"], 0);
    out.darken = uint8_t(std::lround(std::fmax(0, std::fmin(kMaxDarken, darken))));
    const char* animal = o["animal"] | "";
    if (animal[0] && !animalFromName(animal, out.animal)) {
        warnings.push_back(std::string("display.json: ") + where + ": unknown animal \"" + animal + "\"");
    }
    const double size = jsonNumber(o["animalSize"], kCritterDefaultSize);
    out.animalSize = uint8_t(std::lround(std::fmax(1, std::fmin(kCritterSizes, size))));
}

void writeBackground(JsonObject o, const PageBackground& b) {
    if (b.type != BackgroundType::Theme) o["type"] = backgroundTypeName(b.type);
    const bool file = b.type == BackgroundType::Picture || b.type == BackgroundType::Gif;
    if (file && b.file > 0) o["file"] = std::to_string(b.file);
    if (file && b.darken > 0) o["darken"] = b.darken;
    if (b.animal != Animal::None) o["animal"] = animalName(b.animal);
    if (b.animal != Animal::None && b.animalSize != kCritterDefaultSize) o["animalSize"] = b.animalSize;
}

void readCustomLayout(JsonObjectConst o, CustomLayout& out, const std::string& where,
                      std::vector<std::string>& warnings) {
    out = CustomLayout{};
    const char* mode = o["mode"] | "easy";
    out.freeMode = std::strcmp(mode, "free") == 0;
    const int w = o["w"] | 0;
    const int h = o["h"] | 0;
    if (w > 0 && h > 0 && w <= kCustomMaxCanvas && h <= kCustomMaxCanvas) {
        out.width = int16_t(w);
        out.height = int16_t(h);
    }
    bool status = false;
    bool clock = false;
    size_t dropped = 0;
    for (JsonObjectConst it : o["items"].as<JsonArrayConst>()) {
        CustomItem item;
        const char* type = it["type"] | "value";
        if (std::strcmp(type, "status") == 0) {
            item.type = CustomItemType::Status;
        } else if (std::strcmp(type, "clock") == 0) {
            item.type = CustomItemType::Clock;
            item.seconds = jsonFlag(it["seconds"], false);
            item.hour12 = jsonFlag(it["hour12"], false);
        } else if (std::strcmp(type, "value") == 0) {
            item.key = it["key"] | "";
            widgetStyleFromName(it["style"] | "number", item.style);  // unknown: a number
            if (it["look"].is<JsonObjectConst>()) {
                item.hasLook = true;
                readLook(it["look"].as<JsonObjectConst>(), item.look);
            }
        } else {
            ++dropped;  // a kind of a newer firmware
            continue;
        }
        const auto coord = [&](const char* k) {
            const double v = jsonNumber(it[k], 0);
            return int16_t(std::lround(std::fmax(-kCustomMaxCanvas, std::fmin(kCustomMaxCanvas, v))));
        };
        item.rect = Rect{coord("x"), coord("y"), coord("w"), coord("h")};
        item.big = jsonFlag(it["big"], false);
        item.bar = jsonFlag(it["bar"], false);
        item.barMin = float(jsonNumber(it["barMin"], 0));
        item.barMax = float(jsonNumber(it["barMax"], 7500));
        const bool tooSmall = item.rect.w < kCustomMinSide || item.rect.h < kCustomMinSide;
        const bool noValue = item.type == CustomItemType::Value && item.key.empty();
        const bool second = (item.type == CustomItemType::Status && status) ||
                            (item.type == CustomItemType::Clock && clock);
        if (tooSmall || noValue || second) {
            ++dropped;
            continue;
        }
        if (out.items.size() >= kMaxCustomItems) {
            warnings.push_back("display.json: " + where + " has more than " + std::to_string(kMaxCustomItems) +
                               " items, the rest is ignored");
            break;
        }
        status = status || item.type == CustomItemType::Status;
        clock = clock || item.type == CustomItemType::Clock;
        out.items.push_back(item);
    }
    if (dropped > 0) {
        warnings.push_back("display.json: " + where + ": " + std::to_string(dropped) +
                           " item(s) ignored (unknown, without a value, too small, or a second status line or clock)");
    }
}

void writeCustomLayout(JsonObject o, const CustomLayout& c) {
    o["mode"] = c.freeMode ? "free" : "easy";
    o["w"] = c.width;
    o["h"] = c.height;
    JsonArray items = o["items"].to<JsonArray>();
    for (const CustomItem& item : c.items) {
        JsonObject it = items.add<JsonObject>();
        it["type"] = item.type == CustomItemType::Status ? "status"
                     : item.type == CustomItemType::Clock ? "clock" : "value";
        if (item.type == CustomItemType::Value) it["key"] = item.key;
        it["x"] = item.rect.x;
        it["y"] = item.rect.y;
        it["w"] = item.rect.w;
        it["h"] = item.rect.h;
        if (item.type == CustomItemType::Value) {
            if (item.style != WidgetStyle::Number) it["style"] = widgetStyleName(item.style);
            if (item.hasLook) writeLook(it["look"].to<JsonObject>(), item.look);
            it["big"] = item.big;
            it["bar"] = item.bar;
            it["barMin"] = item.barMin;
            it["barMax"] = item.barMax;
        } else if (item.type == CustomItemType::Clock) {
            it["seconds"] = item.seconds;
            it["hour12"] = item.hour12;
        }
    }
}

void writeLayoutState(JsonObject o, bool autoAssign, const std::vector<std::string>& assign,
                      const LayoutSettings& settings, const std::vector<WidgetStyle>& styles) {
    if (autoAssign) {
        o["assign"] = "auto";
    } else {
        JsonArray a = o["assign"].to<JsonArray>();
        for (const std::string& k : assign) a.add(k);
    }
    JsonObject s = o["settings"].to<JsonObject>();
    for (const auto& kv : settings.items()) s[kv.first] = kv.second;
    size_t n = styles.size();
    while (n > 0 && styles[n - 1] == WidgetStyle::Number) --n;
    if (n > 0) {
        JsonArray a = o["styles"].to<JsonArray>();
        for (size_t i = 0; i < n; ++i) a.add(widgetStyleName(styles[i]));
    }
}

}  // namespace

uint32_t refreshIntervalMs(uint8_t level) {
    return kRefreshMs[level > kRefreshMax ? kRefreshMax : level];
}

void PageConfig::switchLayout(const std::string& id) {
    if (id == layout) return;
    LayoutState current;
    current.layout = layout;
    current.autoAssign = autoAssign;
    current.assign = assign;
    current.settings = settings;
    current.styles = styles;

    LayoutState next;
    next.layout = id;
    for (auto it = saved.begin(); it != saved.end(); ++it) {
        if (it->layout == id) {
            next = *it;
            saved.erase(it);
            break;
        }
    }
    for (auto it = saved.begin(); it != saved.end(); ++it) {
        if (it->layout == current.layout) {
            saved.erase(it);
            break;
        }
    }
    saved.push_back(current);

    layout = next.layout;
    autoAssign = next.autoAssign;
    assign = next.assign;
    settings = next.settings;
    styles = next.styles;
}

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
        if (p.isCustom()) {
            for (const CustomItem& item : p.custom.items) {
                if (item.type == CustomItemType::Value) addKey(item.key);
            }
        } else {
            for (const std::string& key : p.assign) addKey(key);  // explicit keys not in the list
        }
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
            readGaugeEnd(o["gaugeMin"], v.hasGaugeMin, v.gaugeMin);
            readGaugeEnd(o["gaugeMax"], v.hasGaugeMax, v.gaugeMax);
            if (v.hasGaugeMin && v.hasGaugeMax && !(v.gaugeMin < v.gaugeMax)) {
                warnings.push_back("display.json: the gauge scale of " + v.key + " must end above its start; the default applies");
                v.hasGaugeMin = v.hasGaugeMax = false;
            }
            for (JsonObjectConst a : o["alerts"].as<JsonArrayConst>()) {
                if (v.alerts.size() >= kMaxAlertsPerValue) {
                    warnings.push_back("display.json: " + v.key + " has more than " +
                                       std::to_string(kMaxAlertsPerValue) + " alerts, the rest is ignored");
                    break;
                }
                AlertRule r;
                const char* when = a["when"] | "above";
                r.when = std::strcmp(when, "below") == 0 ? AlertWhen::Below
                         : std::strcmp(when, "bit") == 0 ? AlertWhen::Bit
                                                          : AlertWhen::Above;
                const bool hasTarget = r.when == AlertWhen::Bit
                                           ? (a["bit"].is<int>() && a["bit"].as<int>() >= 0 && a["bit"].as<int>() <= 31)
                                           : a["limit"].is<float>();
                if (!hasTarget || !alertStyleFromName(a["style"] | "", r.style)) {
                    warnings.push_back("display.json: an alert of " + v.key + " is incomplete and ignored");
                    continue;
                }
                if (r.when == AlertWhen::Bit) {
                    r.bit = uint8_t(a["bit"].as<int>());
                } else {
                    r.limit = a["limit"].as<float>();
                    if (!std::isfinite(r.limit)) continue;
                }
                r.text = a["text"] | "";
                if (r.text.size() > kMaxAlertText) {
                    size_t cut = kMaxAlertText;
                    while (cut > 0 && (static_cast<unsigned char>(r.text[cut]) & 0xC0) == 0x80) --cut;  // whole UTF-8 characters
                    r.text.resize(cut);
                }
                if (!a["color"].isNull() && !parseColor(a["color"], r.color)) {
                    warnings.push_back("display.json: an alert colour of " + v.key + " is not #RRGGBB");
                }
                v.alerts.push_back(r);
            }
            cfg.values.push_back(v);
        }
    }

    if (root["pages"].is<JsonArrayConst>() && root["pages"].size() > 0) {
        cfg.pages.clear();
        for (JsonObjectConst o : root["pages"].as<JsonArrayConst>()) {
            if (cfg.pages.size() >= kMaxPages) {
                warnings.push_back("display.json: more than " + std::to_string(kMaxPages) +
                                   " pages, the rest is ignored");
                break;
            }
            PageConfig p;
            p.layout = o["layout"] | "big1small4";
            if (p.layout.empty()) p.layout = "big1small4";
            readLayoutState(o, p.autoAssign, p.assign, p.settings, p.styles);
            for (JsonPairConst kv : o["saved"].as<JsonObjectConst>()) {
                if (kv.key() == p.layout.c_str() || !kv.value().is<JsonObjectConst>()) continue;
                LayoutState st;
                st.layout = kv.key().c_str();
                readLayoutState(kv.value().as<JsonObjectConst>(), st.autoAssign, st.assign, st.settings, st.styles);
                p.saved.push_back(st);
            }
            if (o["custom"].is<JsonObjectConst>()) {
                readCustomLayout(o["custom"].as<JsonObjectConst>(), p.custom,
                                 "page " + std::to_string(cfg.pages.size() + 1), warnings);
            }
            if (o["background"].is<JsonObjectConst>()) {
                readBackground(o["background"].as<JsonObjectConst>(), p.background,
                               "page " + std::to_string(cfg.pages.size() + 1), warnings);
            }
            cfg.pages.push_back(p);
        }
    }

    int active = root["activePage"] | 0;
    cfg.activePage = uint8_t(active >= 0 && size_t(active) < cfg.pages.size() ? active : 0);
    cfg.pixelShift = root["pixelShift"] | true;
    int refresh = root["refresh"] | int(kRefreshDefault);
    cfg.refresh = uint8_t(refresh < 0 ? 0 : (refresh > kRefreshMax ? kRefreshMax : refresh));

    JsonObjectConst shift = root["shiftLight"];
    if (!shift.isNull()) {
        cfg.shiftLight.enabled = jsonFlag(shift["enabled"], false);
        const double rpm = jsonNumber(shift["rpm"], kShiftRpmDefault);
        const double clamped = std::fmax(kShiftRpmMin, std::fmin(kShiftRpmMax, rpm));
        if (clamped != rpm) {
            warnings.push_back("display.json: shiftLight.rpm must be " + std::to_string(kShiftRpmMin) + " to " +
                               std::to_string(kShiftRpmMax));
        }
        cfg.shiftLight.rpm = int(std::lround(clamped));
    }

    JsonObjectConst startup = root["startup"];
    if (!startup.isNull()) {
        const char* name = startup["animation"] | "raccoon";
        if (!startupAnimationFromName(name, cfg.startup.animation)) {
            warnings.push_back(std::string("display.json: unknown startup animation \"") + name + "\"");
        }
        const double s = jsonNumber(startup["seconds"], kStartupSecondsDefault);
        const double clamped = std::fmax(kStartupSecondsMin, std::fmin(kStartupSecondsMax, s));
        if (clamped != s) {
            warnings.push_back("display.json: startup.seconds must be " + std::to_string(kStartupSecondsMin) + " to " +
                               std::to_string(kStartupSecondsMax));
        }
        cfg.startup.seconds = uint8_t(std::lround(clamped));
    }

    if (root["gaugeLook"].is<JsonObjectConst>()) readLook(root["gaugeLook"].as<JsonObjectConst>(), cfg.gaugeLook);

    JsonObjectConst still = root["stillWhileDriving"];
    if (!still.isNull()) {
        cfg.stillWhileDriving.enabled = jsonFlag(still["enabled"], false);
        const double speed = jsonNumber(still["speed"], cfg.stillWhileDriving.speed);
        const double rpm = jsonNumber(still["rpm"], cfg.stillWhileDriving.rpm);
        cfg.stillWhileDriving.speed = uint16_t(std::lround(std::fmax(0, std::fmin(kStillSpeedMax, speed))));
        cfg.stillWhileDriving.rpm = uint16_t(std::lround(std::fmax(0, std::fmin(kStillRpmMax, rpm))));
    }

    JsonObjectConst theme = root["theme"];
    struct {
        const char* key;
        uint32_t* dst;
    } colors[] = {{"background", &cfg.theme.background}, {"value", &cfg.theme.value},
                  {"label", &cfg.theme.label},           {"unit", &cfg.theme.unit},
                  {"bar", &cfg.theme.bar},               {"needle", &cfg.theme.needle}};
    for (const auto& c : colors) {
        JsonVariantConst v = theme[c.key];
        if (v.isNull()) continue;
        if (!parseColor(v, *c.dst)) {
            warnings.push_back(std::string("display.json: theme.") + c.key + " is not #RRGGBB");
        }
    }
    out = cfg;
    return true;
}

const char* alertStyleName(AlertStyle s) {
    switch (s) {
        case AlertStyle::Number: return "number";
        case AlertStyle::Background: return "background";
        case AlertStyle::Flash: return "flash";
    }
    return "number";
}

const char* alertWhenName(AlertWhen w) {
    switch (w) {
        case AlertWhen::Above: return "above";
        case AlertWhen::Below: return "below";
        case AlertWhen::Bit: return "bit";
    }
    return "above";
}

bool alertStyleFromName(const char* name, AlertStyle& out) {
    if (name == nullptr) return false;
    for (AlertStyle s : {AlertStyle::Number, AlertStyle::Background, AlertStyle::Flash}) {
        if (std::strcmp(name, alertStyleName(s)) == 0) {
            out = s;
            return true;
        }
    }
    return false;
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
        if (v.hasGaugeMin) o["gaugeMin"] = v.gaugeMin;
        if (v.hasGaugeMax) o["gaugeMax"] = v.gaugeMax;
        if (!v.alerts.empty()) {
            JsonArray alerts = o["alerts"].to<JsonArray>();
            for (const AlertRule& r : v.alerts) {
                JsonObject a = alerts.add<JsonObject>();
                a["when"] = alertWhenName(r.when);
                if (r.when == AlertWhen::Bit) a["bit"] = r.bit;
                else a["limit"] = r.limit;
                a["style"] = alertStyleName(r.style);
                a["color"] = colorText(r.color);
                if (!r.text.empty()) a["text"] = r.text;
            }
        }
    }
    JsonArray pages = doc["pages"].to<JsonArray>();
    for (const PageConfig& p : cfg.pages) {
        JsonObject o = pages.add<JsonObject>();
        o["layout"] = p.layout;
        writeLayoutState(o, p.autoAssign, p.assign, p.settings, p.styles);
        if (!p.saved.empty()) {
            JsonObject saved = o["saved"].to<JsonObject>();
            for (const LayoutState& st : p.saved) {
                if (st.layout.empty() || st.layout == p.layout) continue;
                writeLayoutState(saved[st.layout].to<JsonObject>(), st.autoAssign, st.assign,
                                 st.settings, st.styles);
            }
        }
        if (p.custom.isSet() || !p.custom.items.empty()) writeCustomLayout(o["custom"].to<JsonObject>(), p.custom);
        if (!p.background.isDefault()) writeBackground(o["background"].to<JsonObject>(), p.background);
    }
    doc["activePage"] = cfg.activePage;
    doc["pixelShift"] = cfg.pixelShift;
    doc["refresh"] = cfg.refresh;
    JsonObject theme = doc["theme"].to<JsonObject>();
    theme["background"] = colorText(cfg.theme.background);
    theme["value"] = colorText(cfg.theme.value);
    theme["label"] = colorText(cfg.theme.label);
    theme["unit"] = colorText(cfg.theme.unit);
    theme["bar"] = colorText(cfg.theme.bar);
    theme["needle"] = colorText(cfg.theme.needle);
    JsonObject shift = doc["shiftLight"].to<JsonObject>();
    shift["enabled"] = cfg.shiftLight.enabled;
    shift["rpm"] = cfg.shiftLight.rpm;
    JsonObject startup = doc["startup"].to<JsonObject>();
    startup["animation"] = startupAnimationName(cfg.startup.animation);
    startup["seconds"] = cfg.startup.seconds;
    // Newer fields only when they differ from the default, so the file stays as it was.
    if (!isDefaultLook(cfg.gaugeLook)) writeLook(doc["gaugeLook"].to<JsonObject>(), cfg.gaugeLook);
    if (!(cfg.stillWhileDriving == StillWhileDriving{})) {
        JsonObject still = doc["stillWhileDriving"].to<JsonObject>();
        still["enabled"] = cfg.stillWhileDriving.enabled;
        still["speed"] = cfg.stillWhileDriving.speed;
        still["rpm"] = cfg.stillWhileDriving.rpm;
    }
    std::string out;
    serializeJsonPretty(doc, out);
    out.push_back('\n');
    return out;
}

}  // namespace dash
