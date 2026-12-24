#include "screen_config.h"

#include <ArduinoJson.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "gauge_design.h"
#include "json_doc.h"
#include "json_number.h"
#include "text_util.h"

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

std::string colorText(uint32_t rgb) {
    static const char kHex[] = "0123456789ABCDEF";
    std::string s = "#";
    for (int shift = 20; shift >= 0; shift -= 4) s.push_back(kHex[(rgb >> shift) & 0xF]);
    return s;
}

// The most that a scale, a line or a setting can be, as in tidyGradient(). Of far more nothing is left once it is written
// back or shown in another unit: a float does not hold it.
constexpr double kMostNumber = 1e9;

// A number that a person chose, or `fallback` for what is none.
float readFloat(JsonVariantConst v, float fallback) {
    const double d = jsonNumber(v, NAN);
    return std::fabs(d) <= kMostNumber ? float(d) : fallback;
}

// The whole number nearest to `v`, within `lo` to `hi`.
long clampRound(double v, double lo, double hi) { return std::lround(std::fmax(lo, std::fmin(hi, v))); }

// What a page keeps: more than any layout has slots or settings, and more layouts than there are.
constexpr size_t kMaxSlotChoices = 16;
constexpr size_t kMaxSettings = 32;
constexpr size_t kMaxSavedLayouts = 16;

// A label or a unit of a person's own.
std::string readLabel(JsonVariantConst v) {
    std::string text = v | "";
    cutUtf8(text, kMaxLabelText);
    return text;
}

// A list with a choice for each slot of a layout ("styles", "labelAligns"), by name. A choice
// this firmware does not know (a newer one's) is the default, the first of the enum; the defaults
// at the end are left out.
template <class E>
void readSlotChoices(JsonArrayConst names, bool (*fromName)(const char*, E&), std::vector<E>& out) {
    for (JsonVariantConst name : names) {
        if (out.size() >= kMaxSlotChoices) break;
        E choice{};
        fromName(name.as<const char*>(), choice);
        out.push_back(choice);
    }
    while (!out.empty() && out.back() == E{}) out.pop_back();
}

// Written only when a slot has another choice than the default.
template <class E>
void writeSlotChoices(JsonObject o, const char* key, const char* (*nameOf)(E), const std::vector<E>& choices) {
    size_t n = choices.size();
    while (n > 0 && choices[n - 1] == E{}) --n;
    if (n == 0) return;
    JsonArray a = o[key].to<JsonArray>();
    for (size_t i = 0; i < n; ++i) a.add(nameOf(choices[i]));
}

// "assign", "settings", "styles" and "labelAligns" of a page or of a saved layout, into an empty
// state.
void readLayoutState(JsonObjectConst o, LayoutState& out) {
    JsonVariantConst a = o["assign"];
    if (a.is<JsonArrayConst>()) {
        out.autoAssign = false;
        for (JsonVariantConst k : a.as<JsonArrayConst>()) {
            if (out.assign.size() >= kMaxSlotChoices) break;
            out.assign.push_back(k.is<const char*>() ? k.as<const char*>() : "");
        }
    }
    for (JsonPairConst kv : o["settings"].as<JsonObjectConst>()) {
        if (out.settings.items().size() >= kMaxSettings) break;
        JsonVariantConst v = kv.value();
        if (v.is<bool>()) {
            out.settings.set(kv.key().c_str(), v.as<bool>() ? 1.0 : 0.0);
        } else if (const double d = jsonNumber(v, NAN); std::fabs(d) <= kMostNumber) {
            out.settings.set(kv.key().c_str(), d);
        }
    }
    readSlotChoices(o["styles"], widgetStyleFromName, out.styles);
    readSlotChoices(o["labelAligns"], labelAlignFromName, out.labelAligns);
}

// true/false, or a number (0 is false), as the web UI reads it.
bool jsonFlag(JsonVariantConst v, bool fallback) {
    if (v.is<bool>()) return v.as<bool>();
    if (v.is<double>()) return v.as<double>() != 0;
    return fallback;
}

// One end of a gauge scale: a finite number, or unset.
void readGaugeEnd(JsonVariantConst v, bool& has, float& out) {
    const float f = readFloat(v, NAN);
    has = !std::isnan(f);
    if (has) out = f;
}

// A unit to show values of the kind `q` in; Own, with a warning, for what is not one.
ShownUnit readShownUnit(JsonVariantConst v, Quantity q, const std::string& where, std::vector<std::string>& warnings) {
    if (v.isNull()) return ShownUnit::Own;
    ShownUnit u = ShownUnit::Own;
    if (shownUnitFromName(v.as<const char*>(), u) && shownUnitInfo(u)->quantity == q) return u;
    addWarning(warnings, "display.json: " + where + " is not a unit for this");
    return ShownUnit::Own;
}

// The "differences": A minus B, of values from the CAN bus.
void readDifferences(JsonArrayConst a, std::vector<Difference>& out, std::vector<std::string>& warnings) {
    for (JsonObjectConst o : a) {
        Difference d;
        const int id = o["id"] | 0;
        d.a = o["a"] | "";
        d.b = o["b"] | "";
        const auto fromCan = [](const std::string& key) {
            ValueSource s;
            return ValueSource::fromKey(key, s) && s.fromCan();
        };
        const bool known = std::any_of(out.begin(), out.end(), [&](const Difference& had) { return had.id == id; });
        if (id < 1 || id > kMaxDifferences || known || !fromCan(d.a) || !fromCan(d.b)) {
            addWarning(warnings, "display.json: a difference needs an \"id\" of its own from 1 to " + std::to_string(kMaxDifferences) +
                               ", and an \"a\" and \"b\" from the CAN bus; ignored");
            continue;
        }
        d.id = uint8_t(id);
        out.push_back(d);
    }
}

// What a value measures, as far as its key says; Count for what has no choice of units.
Quantity quantityOf(const std::string& key, const std::vector<Difference>& differences) {
    ValueSource s;
    if (!ValueSource::fromKey(key, s)) return Quantity::Count;
    if (s.kind == ValueSource::Kind::Channel) return channelInfo(s.channel).quantity;
    for (const Difference& d : differences) {
        if (s == ValueSource::ofDifference(d.id)) return quantityOf(d.a, {});
    }
    return Quantity::Count;
}

// A time in milliseconds, cut to `most`; 0 for what is not one.
uint32_t readMs(JsonVariantConst v, uint32_t most) {
    const double ms = jsonNumber(v, 0);
    if (!(ms > 0)) return 0;
    return ms < most ? uint32_t(ms) : most;
}

// The condition of an alert ("if"); false when it is not complete.
bool readCondition(JsonVariantConst v, AlertCondition& out) {
    ValueSource probe;
    AlertCondition c;
    c.key = v["key"] | "";
    const char* when = v["when"] | "above";
    const bool below = std::strcmp(when, "below") == 0;
    if (!ValueSource::fromKey(c.key, probe) || (!below && std::strcmp(when, "above") != 0)) return false;
    if (!v["limit"].is<float>()) return false;
    c.when = below ? AlertWhen::Below : AlertWhen::Above;
    c.limit = v["limit"].as<float>();
    if (!std::isfinite(c.limit)) return false;
    out = c;
    return true;
}

// The colours of a theme, of the screen or of one page.
void readTheme(JsonObjectConst o, Theme& out, const std::string& where, std::vector<std::string>& warnings) {
    struct {
        const char* key;
        uint32_t* dst;
    } colors[] = {{"background", &out.background}, {"value", &out.value}, {"label", &out.label},
                  {"unit", &out.unit},             {"bar", &out.bar},     {"needle", &out.needle}};
    for (const auto& c : colors) {
        JsonVariantConst v = o[c.key];
        if (!v.isNull() && !parseHexColor(v.as<const char*>(), *c.dst)) addWarning(warnings, where + "." + c.key + " is not #RRGGBB");
    }
}

void writeTheme(JsonObject o, const Theme& t) {
    o["background"] = colorText(t.background);
    o["value"] = colorText(t.value);
    o["label"] = colorText(t.label);
    o["unit"] = colorText(t.unit);
    o["bar"] = colorText(t.bar);
    o["needle"] = colorText(t.needle);
}

// The pages that switch by themselves ("pageRules"). One that is not complete, or shows a page that is not
// there, is left out: showing another page would be a rule that nobody made.
void readPageRules(JsonArrayConst list, size_t pages, std::vector<PageRule>& out, std::vector<std::string>& warnings) {
    size_t n = 0;
    for (JsonObjectConst o : list) {
        const std::string where = "display.json: pageRules[" + std::to_string(n++) + "]";
        AlertCondition when;
        const double page = jsonNumber(o["page"], -1);
        if (out.size() == kMaxPageRules) {
            addWarning(warnings, "display.json: more than " + std::to_string(kMaxPageRules) + " pageRules; the rest is left out");
            return;
        }
        if (!readCondition(o, when)) {
            addWarning(warnings, where + " is not complete; it is left out");
        } else if (!(page >= 0 && page < double(pages)) || page != std::floor(page)) {
            addWarning(warnings, where + " shows a page that is not there; it is left out");
        } else {
            PageRule r;
            r.key = when.key;
            r.below = when.when == AlertWhen::Below;
            r.limit = when.limit;
            r.forMs = readMs(o["forMs"], kMaxPageRuleForMs);
            r.page = uint8_t(page);
            out.push_back(r);
        }
    }
}

// What the shift lights do while the engine is cold ("coldEngine"). A value or a limit that cannot be
// used turns it off: the lights then work as usual, rather than by a limit that nobody chose.
void readColdEngine(JsonObjectConst o, ColdEngineConfig& out, std::vector<std::string>& warnings) {
    if (o.isNull()) return;
    out.enabled = jsonFlag(o["enabled"], false);
    out.key = o["key"] | kColdKeyDefault;
    ValueSource probe;
    if (!out.key.empty() && !ValueSource::fromKey(out.key, probe)) {
        addWarning(warnings, "display.json: coldEngine.key '" + out.key + "' is no value; it is off");
        out.key.clear();
    }
    const double below = jsonNumber(o["below"], kColdBelowDefault);
    if (std::fabs(below) <= kColdMostBelow) {
        out.below = float(below);
    } else {
        addWarning(warnings, "display.json: coldEngine.below is no usable limit; it is off");
        out.enabled = false;
    }
    if (out.key.empty()) out.enabled = false;
    const double rpm = jsonNumber(o["rpm"], kColdRpmDefault);
    out.rpm = int(clampRound(rpm, kShiftRpmMin, kShiftRpmMax));
    if (!(rpm >= kShiftRpmMin && rpm <= kShiftRpmMax)) {
        addWarning(warnings, "display.json: coldEngine.rpm must be " + std::to_string(kShiftRpmMin) + " to " + std::to_string(kShiftRpmMax));
    }
    if (!o["color"].isNull() && !parseHexColor(o["color"].as<const char*>(), out.color)) {
        addWarning(warnings, "display.json: coldEngine.color is not #RRGGBB");
    }
}

// What is logged ("log").
void readLog(JsonObjectConst o, LogConfig& out, std::vector<std::string>& warnings) {
    if (o.isNull()) return;
    const LogConfig standard;
    out.automatic = jsonFlag(o["auto"], standard.automatic);
    out.touch = jsonFlag(o["touch"], standard.touch);
    const double minutes = jsonNumber(o["minutes"], standard.minutes);
    if (minutes == 5 || minutes == 15 || minutes == 30) out.minutes = uint8_t(minutes);
    else addWarning(warnings, "display.json: log.minutes must be 5, 15 or 30");
    const auto whole = [&](const char* name, uint8_t most, uint8_t& to) {
        const double v = jsonNumber(o[name], to);
        if (!(v >= 1 && v <= most)) addWarning(warnings, std::string("display.json: log.") + name + " must be 1 to " + std::to_string(most));
        to = uint8_t(clampRound(v, 1, most));
    };
    whole("rate", LogConfig::kMostRate, out.rate);
    whole("maxMB", LogConfig::kMostMB, out.maxMB);
    for (JsonVariantConst v : o["values"].as<JsonArrayConst>()) {
        const std::string key = v | "";
        ValueSource probe;
        if (!ValueSource::fromKey(key, probe)) {
            addWarning(warnings, "display.json: log.values has '" + key + "', which is no value; it is left out");
        } else if (out.values.size() >= kMaxLogValues) {
            addWarning(warnings, "display.json: a log has at most " + std::to_string(kMaxLogValues) + " values, the rest is left out");
            break;
        } else if (std::find(out.values.begin(), out.values.end(), key) == out.values.end()) {
            out.values.push_back(key);
        }
    }
}

// A value's "gradient". What is no point is left out; with fewer than two there is none.
void readGradient(JsonObjectConst o, const std::string& key, ValueGradient& out, std::vector<std::string>& warnings) {
    if (o.isNull()) return;
    gradientOnFromName(o["on"] | "both", out.on);
    for (JsonVariantConst v : o["points"].as<JsonArrayConst>()) {
        GradientPoint p;
        if (!v["at"].is<double>() || !parseHexColor(v["color"].as<const char*>(), p.color)) continue;
        p.at = readFloat(v["at"], NAN);
        out.points.push_back(p);
    }
    tidyGradient(out);
    if (out.empty()) addWarning(warnings, "display.json: the gradient of " + key + " needs two points or more, each with a colour; it has none now");
}

void writeGradient(JsonObject o, const ValueGradient& g) {
    if (g.on != GradientOn::Both) o["on"] = gradientOnName(g.on);
    JsonArray points = o["points"].to<JsonArray>();
    for (const GradientPoint& p : g.points) {
        JsonObject to = points.add<JsonObject>();
        to["at"] = p.at;
        to["color"] = colorText(p.color);
    }
}

// A gauge's look ("look" of an item, "gaugeLook" of the root). Unknown names fall back to the
// defaults, as the web page reads them. `design`: for an item that is no gauge, which has no choice.
void readLook(JsonObjectConst o, GaugeDesign design, GaugeLook& out);
void readLook(JsonObjectConst o, GaugeLook& out) {
    GaugeDesign design = GaugeDesign::Classic;
    gaugeDesignFromName(o["design"] | "classic", design);
    readLook(o, design, out);
}

void readLook(JsonObjectConst o, GaugeDesign design, GaugeLook& out) {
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
        } else if (parseHexColor(text, rgb)) {
            out.setColor(role, rgb);
        }
    }
    for (JsonPairConst kv : o["opacity"].as<JsonObjectConst>()) {
        LookRole role;
        if (lookRoleFromName(kv.key().c_str(), role) && kv.value().is<float>()) {
            out.setOpacity(role, clampRound(kv.value().as<double>(), 1, 100));
        }
    }
}

// The look of the gauges without one of their own. A design with more values is only for a gauge that says which.
void readDefaultLook(JsonObjectConst o, GaugeLook& out) {
    readLook(o, out);
    if (designValues(out.design) > 1) out = GaugeLook{};
}

// Only what differs from the design's defaults (the design of a gauge always).
void writeLook(JsonObject o, const GaugeLook& l) {
    if (size_t(l.design) < kGaugeDesigns) o["design"] = gaugeDesignName(l.design);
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
    for (const LookRole r : {LookRole::Face, LookRole::Track}) {
        if (l.opacity(r) != designOpacity(l.design, r)) o["opacity"][lookRoleName(r)] = l.opacity(r);
    }
}

// How many values the gauge of an item shows.
size_t valuesOf(const CustomItem& item) { return item.hasLook ? designValues(item.look.design) : 1; }

// "parts" of an item: the values of a gauge with more than one, by their places. Only for a design that
// has them, and without the empty ones at the end.
void readParts(JsonArrayConst a, CustomItem& item) {
    if (valuesOf(item) < 2) return;
    for (JsonVariantConst o : a) {
        if (item.parts.size() >= valuesOf(item)) break;
        const size_t i = item.parts.size();
        GaugePart part;
        if (i > 0) part.key = o["key"] | "";
        part.label = readLabel(o["label"]);
        uint32_t rgb;
        if (parseHexColor(o["color"].as<const char*>(), rgb) && rgb != designValueColor(item.look.design, i)) part.color = rgb;
        part.gaugeMin = readFloat(o["gaugeMin"], NAN);
        part.gaugeMax = readFloat(o["gaugeMax"], NAN);
        item.parts.push_back(part);
    }
    while (!item.parts.empty() && item.parts.back() == GaugePart{}) item.parts.pop_back();
}

void writeParts(JsonArray a, const std::vector<GaugePart>& parts) {
    for (const GaugePart& part : parts) {
        JsonObject o = a.add<JsonObject>();
        if (!part.key.empty()) o["key"] = part.key;
        if (!part.label.empty()) o["label"] = part.label;
        if (part.color != kNoColor) o["color"] = colorText(part.color);
        if (!std::isnan(part.gaugeMin)) o["gaugeMin"] = part.gaugeMin;
        if (!std::isnan(part.gaugeMax)) o["gaugeMax"] = part.gaugeMax;
    }
}

// The place of an uploaded picture ("12"); 0 when it is none.
uint8_t readFileId(JsonVariantConst file) {
    const int id = file.is<const char*>() ? std::atoi(file.as<const char*>()) : (file | 0);
    return id >= 1 && id <= kBackgroundFiles ? uint8_t(id) : 0;
}

// A page's "background"; what this firmware does not know is left at the default.
void readBackground(JsonObjectConst o, PageBackground& out, const std::string& where,
                    std::vector<std::string>& warnings) {
    out = PageBackground{};
    if (o.isNull()) return;
    const char* type = o["type"] | "theme";
    if (!backgroundTypeFromName(type, out.type)) {
        addWarning(warnings, "display.json: " + where + ": unknown background \"" + type + "\"");
    }
    out.file = readFileId(o["file"]);
    const double darken = jsonNumber(o["darken"], 0);
    out.darken = uint8_t(clampRound(darken, 0, kMaxDarken));
    const char* animal = o["animal"] | "";
    if (animal[0] && !animalFromName(animal, out.animal)) {
        addWarning(warnings, std::string("display.json: ") + where + ": unknown animal \"" + animal + "\"");
    }
    const double size = jsonNumber(o["animalSize"], kCritterDefaultSize);
    out.animalSize = uint8_t(clampRound(size, 1, kCritterSizes));
}

void writeBackground(JsonObject o, const PageBackground& b) {
    if (b.type != BackgroundType::Theme) o["type"] = backgroundTypeName(b.type);
    if (b.usesFile()) o["file"] = std::to_string(b.file);
    if (b.hasPicture() && b.darken > 0) o["darken"] = b.darken;
    if (b.animal != Animal::None) o["animal"] = animalName(b.animal);
    if (b.animal != Animal::None && b.animalSize != kCritterDefaultSize) o["animalSize"] = b.animalSize;
}

void readGMeter(JsonObjectConst o, GMeterOptions& out) {
    const GMeterOptions d;
    const double range = jsonNumber(o["range"], d.range), trail = jsonNumber(o["trail"], d.trail);
    out.range = float(std::fmax(d.kMinRange, std::fmin(d.kMaxRange, range)));
    out.trail = uint8_t(clampRound(trail, 0, d.kMaxTrail));
    out.flip = jsonFlag(o["flip"], d.flip);
    out.peaks = jsonFlag(o["peaks"], d.peaks);
}

void readGraph(JsonObjectConst o, GraphOptions& out) {
    const GraphOptions d;
    out.seconds = uint8_t(clampRound(jsonNumber(o["seconds"], d.seconds), d.kMinSeconds, d.kMaxSeconds));
    out.wide = jsonFlag(o["wide"], d.wide);
    out.min = readFloat(o["min"], NAN);
    out.max = readFloat(o["max"], NAN);
    if (out.min >= out.max) out.min = out.max = NAN;  // no scale
    out.helpAt = readFloat(o["helpAt"], NAN);
    out.helpKey = o["helpKey"] | "";
}

// One of the sides of a map. Points that make no sense are those to start with, which is said: what is
// collected in other cells is another map.
bool readMapAxis(JsonObjectConst o, MapAxis& out) {
    if (o["key"].is<const char*>()) out.key = o["key"].as<const char*>();
    std::vector<float> points;
    for (JsonVariantConst p : o["points"].as<JsonArrayConst>()) {
        if (points.size() > kMaxMapPoints) break;
        points.push_back(readFloat(p, NAN));
    }
    const bool valid = validMapPoints(points);
    out.points = valid ? points : defaultMapPoints(out.key);
    return valid || o["points"].isNull();
}

std::shared_ptr<const MapOptions> readMap(JsonObjectConst o, const std::string& where, std::vector<std::string>& warnings) {
    auto out = std::make_shared<MapOptions>();
    MapMeasures& m = out->measures;
    const bool across = readMapAxis(o["across"], m.across), up = readMapAxis(o["up"], m.up);
    if (!across || !up) addWarning(warnings, "display.json: " + where + ": the points of a map were not 4 to 16 rising numbers; the standard ones are used");
    m.measured = o["measured"] | m.measured.c_str();
    m.target = o["target"] | m.target.c_str();
    m.targetAt = readFloat(o["targetAt"], NAN);
    if (!(m.targetAt > 0)) m.targetAt = NAN;
    m.trim = o["trim"] | "";
    trimFormFromName(o["trimForm"].as<const char*>(), m.trimForm);

    MapRules& r = out->rules;
    r.stayMs = uint16_t(clampRound(jsonNumber(o["stayMs"], r.stayMs), 0, r.kMostStayMs));
    r.low = readFloat(o["low"], NAN);
    r.high = readFloat(o["high"], NAN);
    if (r.low >= r.high) r.low = r.high = NAN;
    r.warm = jsonFlag(o["warm"], r.warm);
    r.warmKey = o["warmKey"] | r.warmKey.c_str();
    r.warmFrom = readFloat(o["warmFrom"], r.warmFrom);

    MapView& v = out->view;
    mapShowsFromName(o["shows"].as<const char*>(), v.shows);
    v.cells = uint8_t(clampRound(jsonNumber(o["cells"], v.cells) / 2, v.kMinCells / 2, v.kMaxCells / 2) * 2);
    mapNumbersFromName(o["numbers"].as<const char*>(), v.numbers);
    v.bigNumber = jsonFlag(o["bigNumber"], v.bigNumber);
    v.span = float(std::fmax(v.kMinSpan, std::fmin(v.kMaxSpan, jsonNumber(o["span"], v.span))));
    v.goodAt = readFloat(o["goodAt"], NAN);
    if (!(v.goodAt > 0)) v.goodAt = NAN;
    v.wide = jsonFlag(o["wide"], v.wide);
    return out;
}

void writeMap(JsonObject o, const MapOptions& map) {
    const auto axis = [&](const char* name, const MapAxis& a) {
        JsonObject to = o[name].to<JsonObject>();
        to["key"] = a.key;
        JsonArray points = to["points"].to<JsonArray>();
        for (const float p : a.points) points.add(p);
    };
    const auto optional = [&](const char* name, float v) {
        if (std::isfinite(v)) o[name] = v;
    };
    const MapMeasures& m = map.measures;
    axis("across", m.across);
    axis("up", m.up);
    o["measured"] = m.measured;
    o["target"] = m.target;
    optional("targetAt", m.targetAt);
    if (!m.trim.empty()) o["trim"] = m.trim;
    o["trimForm"] = trimFormName(m.trimForm);
    const MapRules& r = map.rules;
    o["stayMs"] = r.stayMs;
    optional("low", r.low);
    optional("high", r.high);
    o["warm"] = r.warm;
    o["warmKey"] = r.warmKey;
    o["warmFrom"] = r.warmFrom;
    const MapView& v = map.view;
    o["shows"] = mapShowsName(v.shows);
    o["cells"] = v.cells;
    o["numbers"] = mapNumbersName(v.numbers);
    o["bigNumber"] = v.bigNumber;
    o["span"] = v.span;
    optional("goodAt", v.goodAt);
    o["wide"] = v.wide;
}

// A text, an icon or a picture.
void readArt(JsonObjectConst o, CustomItem& item) {
    item.opacity = uint8_t(clampRound(jsonNumber(o["opacity"], 100), 0, 100));
    item.color = item.type == CustomItemType::Picture ? kNoColor : kArtDefaultColor;
    parseHexColor(o["color"].as<const char*>(), item.color);
    if (item.type == CustomItemType::Text) {
        item.text = o["text"] | "";
        cutUtf8(item.text, kMaxTextBytes);
        labelAlignFromName(o["align"] | "center", item.labelAlign);
    } else if (item.type == CustomItemType::Icon) {
        itemIconFromName(o["icon"] | "", item.icon);  // unknown: the warning sign
    } else {
        item.file = readFileId(o["file"]);
    }
}

void writeArt(JsonObject o, const CustomItem& item) {
    if (item.type == CustomItemType::Text) {
        o["text"] = item.text;
        if (item.labelAlign != LabelAlign::Center) o["align"] = labelAlignName(item.labelAlign);
    } else if (item.type == CustomItemType::Icon) {
        o["icon"] = itemIconName(item.icon);
    } else {
        o["file"] = std::to_string(item.file);
    }
    if (item.color != kNoColor) o["color"] = colorText(item.color);
    if (item.opacity != 100) o["opacity"] = item.opacity;
}

// "custom" of a page. Items that make no sense are dropped with a warning; positions are
// not limited to the canvas (the firmware clips them to the screen).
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
    size_t count[kCustomItemTypes] = {};
    bool full = false;  // said once
    size_t dropped = 0;
    for (JsonObjectConst it : o["items"].as<JsonArrayConst>()) {
        CustomItem item;
        if (!customItemTypeFromName(it["type"] | "value", item.type)) {
            ++dropped;  // a kind of a newer firmware
            continue;
        }
        if (item.type == CustomItemType::Clock) {
            item.seconds = jsonFlag(it["seconds"], false);
            item.hour12 = jsonFlag(it["hour12"], false);
        } else if (item.type == CustomItemType::Value) {
            item.key = it["key"] | "";
            widgetStyleFromName(it["style"] | "number", item.style);  // unknown: a number
            labelAlignFromName(it["labelAlign"] | "center", item.labelAlign);
            if (it["look"].is<JsonObjectConst>()) {
                item.hasLook = true;
                readLook(it["look"].as<JsonObjectConst>(), item.look);
            }
            item.zoneLow = readFloat(it["zoneLow"], NAN);
            item.zoneHigh = readFloat(it["zoneHigh"], NAN);
            item.middle = readFloat(it["middle"], NAN);
            readParts(it["parts"].as<JsonArrayConst>(), item);
        } else if (item.type == CustomItemType::Line) {
            parseHexColor(it["color"].as<const char*>(), item.color);
        } else if (item.type == CustomItemType::GMeter) {
            readGMeter(it, item.meter);
        } else if (item.type == CustomItemType::Graph) {
            item.key = it["key"] | "";
            readGraph(it, item.graph);
        } else if (item.type == CustomItemType::Map) {
            item.map = readMap(it, where, warnings);
        } else if (isArt(item.type)) {
            readArt(it, item);
        }
        if (lookOfItem(item.type) != GaugeDesign::Classic) readLook(it["look"].as<JsonObjectConst>(), lookOfItem(item.type), item.look);
        const auto coord = [&](const char* k) {
            const double v = jsonNumber(it[k], 0);
            return int16_t(clampRound(v, -kCustomMaxCanvas, kCustomMaxCanvas));
        };
        item.rect = Rect{coord("x"), coord("y"), coord("w"), coord("h")};
        item.big = jsonFlag(it["big"], false);
        item.bar = jsonFlag(it["bar"], false);
        item.barMin = readFloat(it["barMin"], 0);
        item.barMax = readFloat(it["barMax"], 7500);
        const bool line = item.type == CustomItemType::Line;
        if (line) item.rect = lineRect(item.rect);
        const bool tooSmall = line ? std::max(item.rect.w, item.rect.h) < kCustomMinSide
                                   : item.rect.w < kCustomMinSide || item.rect.h < kCustomMinSide;
        const bool noValue = (hasValue(item.type) && item.key.empty()) || (item.type == CustomItemType::Text && item.text.empty()) ||
                             (item.type == CustomItemType::Picture && item.file == 0);
        const bool second = (item.type == CustomItemType::Status || item.type == CustomItemType::Clock || item.type == CustomItemType::GMeter) &&
                            count[size_t(item.type)] > 0;
        if (tooSmall || noValue || second) {
            ++dropped;
            continue;
        }
        size_t sofar = 0;
        for (size_t t = 0; t < kCustomItemTypes; ++t) {
            if (t == size_t(item.type) || (sharesItemLimit(CustomItemType(t)) && sharesItemLimit(item.type))) sofar += count[t];
        }
        if (sofar >= customItemLimit(item.type)) {
            if (!full) {
                addWarning(warnings, "display.json: " + where + " has more than " + std::to_string(customItemLimit(item.type)) + " " +
                                   (sharesItemLimit(item.type) ? "item" : customItemTypeName(item.type)) + "s, the rest is ignored");
            }
            full = true;
            continue;
        }
        ++count[size_t(item.type)];
        out.items.push_back(item);
    }
    if (dropped > 0) {
        addWarning(warnings, "display.json: " + where + ": " + std::to_string(dropped) +
                           " item(s) ignored (unknown, empty, too small, or a second status line, clock or G-meter)");
    }
}

void writeCustomLayout(JsonObject o, const CustomLayout& c) {
    o["mode"] = c.freeMode ? "free" : "easy";
    o["w"] = c.width;
    o["h"] = c.height;
    JsonArray items = o["items"].to<JsonArray>();
    for (const CustomItem& item : c.items) {
        JsonObject it = items.add<JsonObject>();
        it["type"] = customItemTypeName(item.type);
        if (hasValue(item.type)) it["key"] = item.key;
        it["x"] = item.rect.x;
        it["y"] = item.rect.y;
        it["w"] = item.rect.w;
        it["h"] = item.rect.h;
        if (item.type == CustomItemType::Value) {
            if (item.style != WidgetStyle::Number) it["style"] = widgetStyleName(item.style);
            if (item.labelAlign != LabelAlign::Center) it["labelAlign"] = labelAlignName(item.labelAlign);
            if (item.hasLook) writeLook(it["look"].to<JsonObject>(), item.look);
            if (!std::isnan(item.zoneLow)) it["zoneLow"] = item.zoneLow;
            if (!std::isnan(item.zoneHigh)) it["zoneHigh"] = item.zoneHigh;
            if (!std::isnan(item.middle)) it["middle"] = item.middle;
            if (!item.parts.empty()) writeParts(it["parts"].to<JsonArray>(), item.parts);
            it["big"] = item.big;
            it["bar"] = item.bar;
            it["barMin"] = item.barMin;
            it["barMax"] = item.barMax;
        } else if (item.type == CustomItemType::Clock) {
            it["seconds"] = item.seconds;
            it["hour12"] = item.hour12;
        } else if (item.type == CustomItemType::Line) {
            it["color"] = colorText(item.color);
        } else if (item.type == CustomItemType::GMeter) {
            it["range"] = item.meter.range;
            it["trail"] = item.meter.trail;
            it["flip"] = item.meter.flip;
            it["peaks"] = item.meter.peaks;
        } else if (item.type == CustomItemType::Graph) {
            const GraphOptions& g = item.graph;
            it["seconds"] = g.seconds;
            it["wide"] = g.wide;
            const auto optional = [&](const char* name, float v) {
                if (std::isfinite(v)) it[name] = v;
            };
            optional("min", g.min);
            optional("max", g.max);
            optional("helpAt", g.helpAt);
            if (!g.helpKey.empty()) it["helpKey"] = g.helpKey;
        } else if (item.type == CustomItemType::Map && item.map) {
            writeMap(it, *item.map);
        } else if (isArt(item.type)) {
            writeArt(it, item);
        }
        const GaugeDesign design = lookOfItem(item.type);
        if (design != GaugeDesign::Classic && item.look != defaultLook(design)) writeLook(it["look"].to<JsonObject>(), item.look);
    }
}

void writeLayoutState(JsonObject o, const LayoutState& state) {
    if (state.autoAssign) {
        o["assign"] = "auto";
    } else {
        JsonArray a = o["assign"].to<JsonArray>();
        for (const std::string& k : state.assign) a.add(k);
    }
    JsonObject s = o["settings"].to<JsonObject>();
    for (const auto& kv : state.settings.items()) s[kv.first] = kv.second;
    writeSlotChoices(o, "styles", widgetStyleName, state.styles);
    writeSlotChoices(o, "labelAligns", labelAlignName, state.labelAligns);
}

}  // namespace

uint32_t refreshIntervalMs(uint8_t level) {
    return kRefreshMs[level > kRefreshMax ? kRefreshMax : level];
}

bool PageConfig::usesFiles() const {
    if (background.usesFile()) return true;
    if (!isCustom()) return false;
    return std::any_of(custom.items.begin(), custom.items.end(), [](const CustomItem& it) { return it.type == CustomItemType::Picture; });
}

void PageConfig::switchLayout(const std::string& id) {
    if (id == layout) return;
    // Takes the state of a layout out of `saved`; a new one when it is not there.
    const auto takeSaved = [this](const std::string& name) {
        LayoutState state;
        state.layout = name;
        for (auto it = saved.begin(); it != saved.end(); ++it) {
            if (it->layout != name) continue;
            state = *it;
            saved.erase(it);
            break;
        }
        return state;
    };
    LayoutState& shown = *this;
    const LayoutState next = takeSaved(id);
    takeSaved(layout);  // replaced by how it is now
    saved.push_back(shown);
    shown = next;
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

uint16_t unusedNear(uint16_t c, const std::vector<uint32_t>& used) {
    const auto isUsed = [&](uint16_t color) {
        return std::any_of(used.begin(), used.end(), [&](uint32_t rgb) { return toRgb565(rgb) == color; });
    };
    for (uint16_t d = 1; d < 32; ++d) {  // the lowest bits of blue, green and red
        const uint16_t color = uint16_t(c ^ ((d & 1) | (d & 2) << 4 | (d & 4) << 9 | (d & 8) >> 2 | (d & 16) << 2));
        if (!isUsed(color)) return color;
    }
    return uint16_t(c ^ 1);
}

uint32_t textColorOn(uint32_t rgb) {
    // How light the colour looks, 0..255.
    const uint32_t light = (299 * ((rgb >> 16) & 0xFF) + 587 * ((rgb >> 8) & 0xFF) + 114 * (rgb & 0xFF)) / 1000;
    return light >= 140 ? 0x000000 : 0xFFFFFF;
}

bool standsOut(uint32_t rgb, uint32_t behind) {
    for (int shift : {0, 8, 16}) {
        if (std::abs(int((rgb >> shift) & 0xFF) - int((behind >> shift) & 0xFF)) >= 64) return true;
    }
    return false;
}

uint32_t readableOn(uint32_t rgb, uint32_t behind) {
    return standsOut(rgb, behind) ? rgb : textColorOn(behind);
}

std::vector<ValueSource> ScreenConfig::sources() const {
    std::vector<ValueSource> out;
    auto addKey = [&](const std::string& key) {
        ValueSource src;
        if (!ValueSource::fromKey(key, src) || !src.fromCan()) return;
        for (const ValueSource& s : out) {
            if (s == src) return;
        }
        out.push_back(src);
    };
    for (const ScreenValue& v : values) addKey(v.key);
    for (const PageConfig& p : pages) {
        if (p.isCustom()) {
            for (const CustomItem& item : p.custom.items) {
                if (item.map) {
                    const MapMeasures& m = item.map->measures;
                    for (const std::string& key : {m.across.key, m.up.key, m.measured, m.target, m.trim}) addKey(key);
                    if (item.map->rules.warm) addKey(item.map->rules.warmKey);
                }
                if (!hasValue(item.type)) continue;
                addKey(item.key);
                addKey(item.graph.helpKey);
                for (const GaugePart& part : item.parts) addKey(part.key);
            }
        } else {
            for (const std::string& key : p.assign) addKey(key);  // explicit keys not in the list
        }
    }
    for (const ScreenValue& v : values) {
        for (const AlertRule& r : v.alerts) addKey(r.onlyIf.key);
    }
    if (coldEngine.on()) addKey(coldEngine.key);
    for (const PageRule& r : pageRules) addKey(r.key);
    for (const Difference& d : differences) {
        addKey(d.a);
        addKey(d.b);
    }
    for (const std::string& key : log.values) addKey(key);
    return out;
}

std::vector<std::shared_ptr<const MapOptions>> ScreenConfig::maps() const {
    std::vector<std::shared_ptr<const MapOptions>> out;
    for (const PageConfig& p : pages) {
        if (!p.isCustom()) continue;
        for (const CustomItem& item : p.custom.items) {
            if (!item.map) continue;
            const bool known = std::any_of(out.begin(), out.end(), [&](const auto& m) { return m->measures == item.map->measures; });
            if (!known) out.push_back(item.map);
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

ScreenConfig safeScreenConfig(const ScreenConfig& yours) {
    ScreenConfig cfg = defaultScreenConfig();
    const bool any = std::any_of(yours.values.begin(), yours.values.end(), [](const ScreenValue& v) { return v.enabled; });
    if (any) cfg.values = yours.values;
    cfg.differences = yours.differences;
    cfg.units = yours.units;
    cfg.signalLostAlert = yours.signalLostAlert;
    return cfg;
}

bool parseScreenConfig(const char* json, size_t len, ScreenConfig& out,
                       std::vector<std::string>& warnings, std::string& err) {
    JsonDocument doc;
    if (!parseJsonFile(doc, json, len, "display.json", kScreenSchema, err)) return false;
    JsonObjectConst root = doc.as<JsonObjectConst>();

    ScreenConfig cfg = defaultScreenConfig();
    readDifferences(root["differences"].as<JsonArrayConst>(), cfg.differences, warnings);
    if (root["values"].is<JsonArrayConst>()) {
        cfg.values.clear();
        for (JsonObjectConst o : root["values"].as<JsonArrayConst>()) {
            if (cfg.values.size() >= kMaxScreenValues) {
                addWarning(warnings, "display.json: more than " + std::to_string(kMaxScreenValues) + " values, the rest is ignored");
                break;
            }
            ScreenValue v;
            v.key = o["key"] | "";
            ValueSource probe;
            if (!ValueSource::fromKey(v.key, probe)) {
                addWarning(warnings, "display.json: unknown value '" + v.key + "' ignored");
                continue;
            }
            v.enabled = o["enabled"] | true;
            v.autoPlace = o["auto"] | true;
            v.label = readLabel(o["label"]);
            v.unit = readLabel(o["unit"]);
            if (!o["showIn"].isNull()) {
                v.showIn = readShownUnit(o["showIn"], quantityOf(v.key, cfg.differences), "the unit of " + v.key, warnings);
            }
            int d = o["decimals"] | -1;
            v.decimals = int8_t(d < -1 ? -1 : (d > 6 ? 6 : d));
            if (!o["peak"].isNull() && !enumFromName(o["peak"].as<const char*>(), peakName, 1, size_t(PeakKind::Min) + 1, v.peak)) {
                addWarning(warnings, "display.json: the peak of " + v.key + " must be \"max\" or \"min\"");
            }
            readGaugeEnd(o["gaugeMin"], v.hasGaugeMin, v.gaugeMin);
            readGaugeEnd(o["gaugeMax"], v.hasGaugeMax, v.gaugeMax);
            if (v.hasGaugeMin && v.hasGaugeMax && !(v.gaugeMin < v.gaugeMax)) {
                addWarning(warnings, "display.json: the gauge scale of " + v.key + " must end above its start; the default applies");
                v.hasGaugeMin = v.hasGaugeMax = false;
            }
            readGradient(o["gradient"].as<JsonObjectConst>(), v.key, v.gradient, warnings);
            for (JsonObjectConst a : o["alerts"].as<JsonArrayConst>()) {
                if (v.alerts.size() >= kMaxAlertsPerValue) {
                    addWarning(warnings, "display.json: " + v.key + " has more than " +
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
                    addWarning(warnings, "display.json: an alert of " + v.key + " is incomplete and ignored");
                    continue;
                }
                if (r.when == AlertWhen::Bit) {
                    r.bit = uint8_t(a["bit"].as<int>());
                } else {
                    r.limit = a["limit"].as<float>();
                    if (!std::isfinite(r.limit)) continue;
                }
                r.text = a["text"] | "";
                cutUtf8(r.text, kMaxAlertText);
                if (!a["color"].isNull() && !parseHexColor(a["color"].as<const char*>(), r.color)) {
                    addWarning(warnings, "display.json: an alert colour of " + v.key + " is not #RRGGBB");
                }
                // Rather an alert too often than one that never comes.
                if (!a["if"].isNull() && !readCondition(a["if"], r.onlyIf)) {
                    addWarning(warnings, "display.json: the condition of an alert of " + v.key +
                                       " is not complete; the alert works without it");
                }
                r.forMs = readMs(a["forMs"], kMaxAlertForMs);
                r.keepMs = readMs(a["keepMs"], kMaxAlertShowMs);
                r.showMs = readMs(a["showMs"], kMaxAlertShowMs);
                r.otherPages = a["otherPages"] | true;
                v.alerts.push_back(r);
            }
            cfg.values.push_back(v);
        }
    }

    if (root["pages"].is<JsonArrayConst>() && root["pages"].size() > 0) {
        cfg.pages.clear();
        for (JsonObjectConst o : root["pages"].as<JsonArrayConst>()) {
            if (cfg.pages.size() >= kMaxPages) {
                addWarning(warnings, "display.json: more than " + std::to_string(kMaxPages) +
                                   " pages, the rest is ignored");
                break;
            }
            PageConfig p;
            p.layout = o["layout"] | "big1small4";
            if (p.layout.empty()) p.layout = "big1small4";
            readLayoutState(o, p);
            for (JsonPairConst kv : o["saved"].as<JsonObjectConst>()) {
                if (kv.key() == p.layout.c_str() || !kv.value().is<JsonObjectConst>()) continue;
                if (p.saved.size() >= kMaxSavedLayouts) break;
                LayoutState st;
                st.layout = kv.key().c_str();
                readLayoutState(kv.value().as<JsonObjectConst>(), st);
                p.saved.push_back(st);
            }
            const std::string where = "page " + std::to_string(cfg.pages.size() + 1);
            if (o["custom"].is<JsonObjectConst>()) {
                readCustomLayout(o["custom"].as<JsonObjectConst>(), p.custom, where, warnings);
            }
            if (o["background"].is<JsonObjectConst>()) {
                readBackground(o["background"].as<JsonObjectConst>(), p.background, where, warnings);
            }
            if (o["theme"].is<JsonObjectConst>()) {
                p.theme.emplace();
                readTheme(o["theme"].as<JsonObjectConst>(), *p.theme, where + ": theme", warnings);
            }
            if (o["gaugeLook"].is<JsonObjectConst>()) {
                p.gaugeLook.emplace();
                readDefaultLook(o["gaugeLook"].as<JsonObjectConst>(), *p.gaugeLook);
            }
            cfg.pages.push_back(p);
        }
    }

    // Every map takes memory and a file.
    std::vector<MapMeasures> maps;
    for (size_t i = 0; i < cfg.pages.size(); ++i) {
        std::vector<CustomItem>& items = cfg.pages[i].custom.items;
        items.erase(std::remove_if(items.begin(), items.end(), [&](const CustomItem& item) {
            if (!item.map || std::find(maps.begin(), maps.end(), item.map->measures) != maps.end()) return false;
            if (maps.size() < kMaxMaps) {
                maps.push_back(item.map->measures);
                return false;
            }
            addWarning(warnings, "display.json: page " + std::to_string(i + 1) + ": a map is ignored, there are already " + std::to_string(kMaxMaps) + " different ones");
            return true;
        }), items.end());
    }

    int active = root["activePage"] | 0;
    cfg.activePage = uint8_t(active >= 0 && size_t(active) < cfg.pages.size() ? active : 0);
    readPageRules(root["pageRules"].as<JsonArrayConst>(), cfg.pages.size(), cfg.pageRules, warnings);
    cfg.pixelShift = root["pixelShift"] | true;
    int refresh = root["refresh"] | int(kRefreshDefault);
    cfg.refresh = uint8_t(refresh < 0 ? 0 : (refresh > kRefreshMax ? kRefreshMax : refresh));

    JsonObjectConst shift = root["shiftLight"];
    if (!shift.isNull()) {
        cfg.shiftLight.enabled = jsonFlag(shift["enabled"], false);
        const double rpm = jsonNumber(shift["rpm"], kShiftRpmDefault);
        const double clamped = std::fmax(kShiftRpmMin, std::fmin(kShiftRpmMax, rpm));
        if (clamped != rpm) {
            addWarning(warnings, "display.json: shiftLight.rpm must be " + std::to_string(kShiftRpmMin) + " to " +
                               std::to_string(kShiftRpmMax));
        }
        cfg.shiftLight.rpm = int(std::lround(clamped));
        const char* shape = shift["shape"] | shiftShapeName(ShiftShape::Top);
        const char* style = shift["style"] | shiftStyleName(ShiftStyle::Dots);
        if (!shiftShapeFromName(shape, cfg.shiftLight.shape)) {
            addWarning(warnings, std::string("display.json: unknown shiftLight.shape \"") + shape + "\"");
        }
        if (!shiftStyleFromName(style, cfg.shiftLight.style)) {
            addWarning(warnings, std::string("display.json: unknown shiftLight.style \"") + style + "\"");
        }
    }

    readColdEngine(root["coldEngine"].as<JsonObjectConst>(), cfg.coldEngine, warnings);

    JsonObjectConst startup = root["startup"];
    if (!startup.isNull()) {
        const char* name = startup["animation"] | "raccoon";
        if (!startupAnimationFromName(name, cfg.startup.animation)) {
            addWarning(warnings, std::string("display.json: unknown startup animation \"") + name + "\"");
        }
        const double s = jsonNumber(startup["seconds"], kStartupSecondsDefault);
        const double clamped = std::fmax(kStartupSecondsMin, std::fmin(kStartupSecondsMax, s));
        if (clamped != s) {
            addWarning(warnings, "display.json: startup.seconds must be " + std::to_string(kStartupSecondsMin) + " to " +
                               std::to_string(kStartupSecondsMax));
        }
        cfg.startup.seconds = uint8_t(std::lround(clamped));
        cfg.startup.sweep = startup["sweep"] | false;
    }

    if (root["gaugeLook"].is<JsonObjectConst>()) readDefaultLook(root["gaugeLook"].as<JsonObjectConst>(), cfg.gaugeLook);

    JsonObjectConst still = root["stillWhileDriving"];
    if (!still.isNull()) {
        cfg.stillWhileDriving.enabled = jsonFlag(still["enabled"], StillWhileDriving{}.enabled);
        const double speed = jsonNumber(still["speed"], cfg.stillWhileDriving.speed);
        const double rpm = jsonNumber(still["rpm"], cfg.stillWhileDriving.rpm);
        cfg.stillWhileDriving.speed = uint16_t(clampRound(speed, 0, kStillSpeedMax));
        cfg.stillWhileDriving.rpm = uint16_t(clampRound(rpm, 0, kStillRpmMax));
    }

    cfg.signalLostAlert = jsonFlag(root["signalLostAlert"], true);
    readLog(root["log"].as<JsonObjectConst>(), cfg.log, warnings);

    JsonObjectConst units = root["units"];
    cfg.units.temperature = readShownUnit(units["temperature"], Quantity::Temperature, "units.temperature", warnings);
    cfg.units.pressure = readShownUnit(units["pressure"], Quantity::Pressure, "units.pressure", warnings);
    cfg.units.speed = readShownUnit(units["speed"], Quantity::VehicleSpeed, "units.speed", warnings);

    readTheme(root["theme"].as<JsonObjectConst>(), cfg.theme, "display.json: theme", warnings);
    out = cfg;
    return true;
}

const char* alertStyleName(AlertStyle s) {
    switch (s) {
        case AlertStyle::Number: return "number";
        case AlertStyle::Background: return "background";
        case AlertStyle::Screen: return "screen";
        case AlertStyle::Flash: return "flash";
    }
    return "number";
}

const char* peakName(PeakKind p) {
    switch (p) {
        case PeakKind::Max: return "max";
        case PeakKind::Min: return "min";
        case PeakKind::None: break;
    }
    return "";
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
    return enumFromName(name, alertStyleName, 0, size_t(AlertStyle::Flash) + 1, out);
}

std::string serializeScreenConfig(const ScreenConfig& cfg) {
    JsonDocument doc;
    doc["schema"] = kScreenSchema;
    JsonArray values = doc["values"].to<JsonArray>();
    for (const ScreenValue& v : cfg.values) {
        JsonObject o = values.add<JsonObject>();
        o["key"] = v.key;
        if (!v.enabled) o["enabled"] = false;
        if (!v.autoPlace) o["auto"] = false;
        if (!v.label.empty()) o["label"] = v.label;
        if (!v.unit.empty()) o["unit"] = v.unit;
        if (v.showIn != ShownUnit::Own) o["showIn"] = shownUnitName(v.showIn);
        if (v.decimals >= 0) o["decimals"] = v.decimals;
        if (v.peak != PeakKind::None) o["peak"] = peakName(v.peak);
        if (v.hasGaugeMin) o["gaugeMin"] = v.gaugeMin;
        if (v.hasGaugeMax) o["gaugeMax"] = v.gaugeMax;
        if (!v.gradient.empty()) writeGradient(o["gradient"].to<JsonObject>(), v.gradient);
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
                if (!r.onlyIf.key.empty()) {
                    JsonObject c = a["if"].to<JsonObject>();
                    c["key"] = r.onlyIf.key;
                    c["when"] = alertWhenName(r.onlyIf.when);
                    c["limit"] = r.onlyIf.limit;
                }
                if (r.forMs > 0) a["forMs"] = r.forMs;
                if (r.keepMs > 0) a["keepMs"] = r.keepMs;
                if (r.showMs > 0) a["showMs"] = r.showMs;
                if (!r.otherPages) a["otherPages"] = false;
            }
        }
    }
    JsonArray pages = doc["pages"].to<JsonArray>();
    for (const PageConfig& p : cfg.pages) {
        JsonObject o = pages.add<JsonObject>();
        o["layout"] = p.layout;
        writeLayoutState(o, p);
        if (!p.saved.empty()) {
            JsonObject saved = o["saved"].to<JsonObject>();
            for (const LayoutState& st : p.saved) {
                if (st.layout.empty() || st.layout == p.layout) continue;
                writeLayoutState(saved[st.layout].to<JsonObject>(), st);
            }
        }
        if (p.custom.isSet() || !p.custom.items.empty()) writeCustomLayout(o["custom"].to<JsonObject>(), p.custom);
        if (!p.background.isDefault()) writeBackground(o["background"].to<JsonObject>(), p.background);
        if (p.theme) writeTheme(o["theme"].to<JsonObject>(), *p.theme);
        if (p.gaugeLook) writeLook(o["gaugeLook"].to<JsonObject>(), *p.gaugeLook);
    }
    doc["activePage"] = cfg.activePage;
    doc["pixelShift"] = cfg.pixelShift;
    doc["refresh"] = cfg.refresh;
    writeTheme(doc["theme"].to<JsonObject>(), cfg.theme);
    JsonObject shift = doc["shiftLight"].to<JsonObject>();
    shift["enabled"] = cfg.shiftLight.enabled;
    shift["rpm"] = cfg.shiftLight.rpm;
    if (cfg.shiftLight.shape != ShiftShape::Top) shift["shape"] = shiftShapeName(cfg.shiftLight.shape);
    if (cfg.shiftLight.style != ShiftStyle::Dots) shift["style"] = shiftStyleName(cfg.shiftLight.style);
    JsonObject startup = doc["startup"].to<JsonObject>();
    startup["animation"] = startupAnimationName(cfg.startup.animation);
    startup["seconds"] = cfg.startup.seconds;
    if (cfg.startup.sweep) startup["sweep"] = true;
    // Newer fields only when they differ from the default, so the file stays as it was.
    if (!(cfg.units == UnitChoice{})) {
        JsonObject units = doc["units"].to<JsonObject>();
        const auto put = [&](const char* kind, ShownUnit u) {
            if (u != ShownUnit::Own) units[kind] = shownUnitName(u);
        };
        put("temperature", cfg.units.temperature);
        put("pressure", cfg.units.pressure);
        put("speed", cfg.units.speed);
    }
    if (!isDefaultLook(cfg.gaugeLook)) writeLook(doc["gaugeLook"].to<JsonObject>(), cfg.gaugeLook);
    if (!(cfg.stillWhileDriving == StillWhileDriving{})) {
        JsonObject still = doc["stillWhileDriving"].to<JsonObject>();
        still["enabled"] = cfg.stillWhileDriving.enabled;
        still["speed"] = cfg.stillWhileDriving.speed;
        still["rpm"] = cfg.stillWhileDriving.rpm;
    }
    if (!cfg.signalLostAlert) doc["signalLostAlert"] = false;
    if (cfg.log != LogConfig{}) {
        JsonObject log = doc["log"].to<JsonObject>();
        log["auto"] = cfg.log.automatic;
        log["minutes"] = cfg.log.minutes;
        log["rate"] = cfg.log.rate;
        log["maxMB"] = cfg.log.maxMB;
        log["touch"] = cfg.log.touch;
        if (!cfg.log.values.empty()) {
            JsonArray keys = log["values"].to<JsonArray>();
            for (const std::string& key : cfg.log.values) keys.add(key);
        }
    }
    if (cfg.coldEngine != ColdEngineConfig{}) {
        JsonObject cold = doc["coldEngine"].to<JsonObject>();
        cold["enabled"] = cfg.coldEngine.enabled;
        cold["key"] = cfg.coldEngine.key;
        cold["below"] = cfg.coldEngine.below;
        cold["rpm"] = cfg.coldEngine.rpm;
        cold["color"] = colorText(cfg.coldEngine.color);
    }
    if (!cfg.pageRules.empty()) {
        JsonArray rules = doc["pageRules"].to<JsonArray>();
        for (const PageRule& r : cfg.pageRules) {
            JsonObject o = rules.add<JsonObject>();
            o["key"] = r.key;
            o["when"] = r.below ? "below" : "above";
            o["limit"] = r.limit;
            if (r.forMs > 0) o["forMs"] = r.forMs;
            o["page"] = r.page;
        }
    }
    if (!cfg.differences.empty()) {
        JsonArray differences = doc["differences"].to<JsonArray>();
        for (const Difference& d : cfg.differences) {
            JsonObject o = differences.add<JsonObject>();
            o["id"] = d.id;
            o["a"] = d.a;
            o["b"] = d.b;
        }
    }
    std::string out;
    serializeJsonPretty(doc, out);
    out.push_back('\n');
    return out;
}

FoundScreen screenFromFile(bool there, const std::string* text, std::vector<std::string>& warnings) {
    FoundScreen found;
    std::string err = "The file cannot be read";
    if (there && text != nullptr && parseScreenConfig(text->data(), text->size(), found.config, warnings, err)) return found;
    found.config = defaultScreenConfig();
    found.unread = there;
    if (there) {
        // How much of the logs may stay is not known either: under the standard limits what somebody recorded would go.
        found.config.log.maxMB = LogConfig::kMostMB;
        found.config.log.minutes = LogConfig::kMostMinutes;
        warnings.push_back("Your screen settings cannot be used (/config/display.json: " + err +
                           "). The dashboard shows the standard pages, WITHOUT your alerts. The file stays as it is until you save: "
                           "restart the dashboard, or put a backup back.");
    }
    return found;
}

}  // namespace dash
