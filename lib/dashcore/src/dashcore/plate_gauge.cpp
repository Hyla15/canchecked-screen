#include "plate_gauge.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <iterator>
#include <utility>

#include "text_util.h"

namespace dash {
namespace {

constexpr const char* kDegree = "\xC2\xB0";  // UTF-8

uint32_t readable(uint32_t color, uint32_t behind) { return behind == kNoColor ? color : readableOn(color, behind); }

bool sameLetters(const std::string& a, const std::string& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

}  // namespace

std::string labelWithUnit(const ValueDisplay& d) {
    if (d.unit.empty() || sameLetters(d.label, d.unit)) return d.label;
    return d.label.empty() ? d.unit : d.label + " " + d.unit;
}

std::string valueLine(const ValueDisplay& d, const ValueReading& now) {
    std::string out = d.label;
    if (!out.empty()) out += " ";
    out += valueText(now, d.decimals);
    return d.unit.empty() ? out : out + " " + d.unit;
}

uint8_t shareOf(uint8_t percent) { return uint8_t((percent * kWholeShare + 50) / 100); }

void lookVeils(const GaugeLook& look, LookColors& c, uint8_t faceShare, PlateVeil& face, PlateVeil& track) {
    face = PlateVeil{c[LookRole::Face], c[LookRole::Face] == kNoColor ? uint8_t(0) : faceShare};
    track = PlateVeil{};
    const uint32_t color = c[LookRole::Track];
    if (color == kNoColor || look.trackOpacity >= 100) return;
    const float share = float(look.trackOpacity) / 100;
    if (face.color != kNoColor && look.faceOpacity >= 100) {
        c.c[size_t(LookRole::Track)] = mixColor(face.color, color, share);
        return;
    }
    const float under = float(face.share) / float(kWholeShare);
    const float all = 1 - (1 - under) * (1 - share);
    track.color = under > 0 ? mixColor(face.color, color, share / all) : color;
    track.share = uint8_t(std::lround(all * float(kWholeShare)));
}

void lookOver(const GaugeLook& look, const LookColors& set, const Behind& behind, uint32_t alertFace, LookColors& shown, PlateVeil& face,
              PlateVeil& track) {
    shown = set;
    const uint32_t hides = behind.covered ? behind.color : alertFace;
    if (hides != kNoColor) {
        for (size_t i = 0; i < kLookRoles; ++i) {
            const LookRole r = LookRole(i);
            if (r != LookRole::Face && r != LookRole::Track && shown.c[i] != kNoColor) shown.c[i] = readableOn(shown.c[i], hides);
        }
    }
    // Nothing is seen of the plate while an alert has the whole screen.
    GaugeLook now = look;
    if (alertFace != kNoColor) {
        shown.c[size_t(LookRole::Face)] = alertFace;
        now.faceOpacity = 100;
    }
    lookVeils(now, shown, behind.covered ? uint8_t(0) : shareOf(now.faceOpacity), face, track);
}

PlateInks chooseInks(uint16_t nothing, const PlateVeil& face, const PlateVeil& track, uint32_t behind, std::vector<uint32_t> used) {
    PlateInks inks;
    inks.nothing = inks.face = inks.track = nothing;
    used.push_back(toRgb888(nothing));
    const auto choose = [&](const PlateVeil& v, uint16_t& ink) {
        if (v.color == kNoColor) return;
        ink = unusedNear(toRgb565(mixColor(behind, v.color, float(v.share) / float(kWholeShare))), used);
        used.push_back(toRgb888(ink));
    };
    choose(face, inks.face);
    choose(track, inks.track);
    inks.faceVeil = face.share < kWholeShare;
    inks.trackVeil = track.color != kNoColor;
    return inks;
}

Veil layerVeil(uint16_t nothing, uint16_t ink, const PlateVeil& v) {
    return v.color == kNoColor ? Veil{nothing, 0, 0} : Veil{ink, toRgb565(v.color), v.share};
}

bool unitBesideNumber(const std::string& unit) {
    size_t letters = 0;
    for (const char c : unit) letters += (static_cast<unsigned char>(c) & 0xC0) != 0x80;  // UTF-8
    return letters <= 2;
}

GaugeValue placeOnScale(const ValueDisplay& d, const std::vector<GaugeZone>& zones, float low, float high, float middle) {
    GaugeValue v;
    v.scale = d.scale;
    v.zones = zones;
    const auto place = [&](float own) { return gaugeFraction(d.number(own), d.scale); };
    float from = 0, to = 1;  // what no alert is for
    for (const GaugeZone& z : zones) {
        if (z.from <= 0 && z.to < 1) from = std::max(from, z.to);
        if (z.to >= 1 && z.from > 0) to = std::min(to, z.from);
    }
    v.low = std::isfinite(low) ? place(low) : (from > 0 ? from : GaugeValue::kZoneLow);
    v.high = std::isfinite(high) ? place(high) : (to < 1 ? to : GaugeValue::kZoneHigh);
    if (v.high < v.low) {  // the one that was chosen, or else the upper limit, counts
        if (std::isfinite(low) && !std::isfinite(high)) v.high = v.low;
        else v.low = v.high;
    }
    if (std::isfinite(middle)) v.middle = place(middle);
    return v;
}

bool PlateGauge::configure(int16_t w, int16_t h, WidgetStyle style, const GaugeLook& look, const Theme& theme, std::vector<PlateValue> values) {
    look_ = look;
    colors_ = shownColors_ = lookColors(look, theme);
    geo_ = gaugeGeometry(w, h, style, look.design, look.arc);
    values_ = std::move(values);
    const size_t places = designValues(look.design);
    const size_t given = std::min(values_.size(), places);
    values_.resize(places);
    for (size_t i = given; i < places; ++i) values_[i].gauge.used = false;
    fills_.clear();
    for (const PlateValue& v : values_) fills_.push_back(v.gauge.fill);
    shown_.assign(values_.size(), Shown{});
    if (!designHasPlate(look.design) || !geo_.valid() || given == 0) return false;
    places_ = plateTexts(geo_, look, style == WidgetStyle::Both);
    lookVeils(look_, shownColors_, shareOf(look_.faceOpacity), face_, track_);
    return true;
}

void PlateGauge::usedColors(std::vector<uint32_t>& out) const {
    for (const uint32_t c : colors_.c) {
        if (c != kNoColor) out.push_back(c);
    }
    if (values_.size() > 1) out.insert(out.end(), fills_.begin(), fills_.end());
    out.push_back(kStaleColor);
}

bool PlateGauge::update(const std::vector<PlateReading>& now, const Behind& behind) {
    const LookColors before = shownColors_;
    const PlateVeil faceBefore = face_;

    behind_ = behind;
    bool patches = false;           // one of them came or went
    uint32_t alertFace = kNoColor;  // the plate in the colour of an alert
    for (size_t i = 0; i < values_.size(); ++i) {
        GaugeValue& g = values_[i].gauge;
        if (!g.used) continue;
        const PlateReading& r = now[i];
        const uint32_t fill = r.alert.active ? r.alert[AlertStyle::Background] : kNoColor;
        if (values_.size() == 1) {
            alertFace = fill;
        } else {
            patches = patches || g.patch != fill;
            g.patch = fill;
        }
        Shown& s = shown_[i];
        s.alert = r.alert;
        s.onFace = colors_[LookRole::Face] != kNoColor && !behind.covered && fill == kNoColor;
        s.fresh = r.number.state == ValueState::Fresh;
        s.number = valueText(r.number, values_[i].display.decimals);
        s.behind = valueColors(r.alert, digitsColor(), behind, s.onFace).alertBehind;
        const auto seen = [&](uint32_t tint) { return visibleTint(tint, s.behind, colors_[LookRole::Face], look_.faceOpacity); };
        s.tint = s.fresh ? seen(values_[i].gradient.forNumber(r.number.value)) : kNoColor;
        s.alertText = r.alert.active && r.alert.text != nullptr ? r.alert.text : "";
        s.peak.clear();
        if (values_[i].peakWord[0] != '\0' && r.peak.state == ValueState::Fresh) {
            s.peak = std::string(values_[i].peakWord) + " " + valueText(r.peak, values_[i].display.decimals);
        }
        // The meter, in whole steps of about a pixel.
        const float steps = std::max(32.0f, meterTravel(geo_, look_, g, i));
        const auto place = [&](const ValueReading& v) { return std::round(gaugeFraction(v.value, g.scale) * steps) / steps; };
        g.fresh = r.meter.state == ValueState::Fresh && std::isfinite(r.meter.value);
        g.fraction = g.fresh ? place(r.meter) : 0;
        g.peak = s.peak.empty() ? -1.0f : place(r.peak);
        g.mark = r.cold != nullptr ? gaugeFraction(float(r.cold->rpm), g.scale) : -1.0f;
        s.coldMax = r.cold != nullptr ? "Cold, max " + std::to_string(r.cold->rpm) : "";
        s.coldValue = r.cold != nullptr ? r.cold->line : "";
        // An alert's colour, or the one in its gradient.
        g.color = r.alert.active ? r.alert[AlertStyle::Number] : kNoColor;
        if (g.color == kNoColor && g.fresh) g.color = seen(values_[i].gradient.forMeter(r.meter.value));
        g.fill = behind.covered ? readableOn(fills_[i], behind.color) : fills_[i];
    }

    lookOver(look_, colors_, behind, alertFace, shownColors_, face_, track_);
    return patches || face_.color != faceBefore.color || !std::equal(std::begin(before.c), std::end(before.c), std::begin(shownColors_.c));
}

std::vector<GaugeValue> PlateGauge::gauges() const {
    std::vector<GaugeValue> out;
    out.reserve(values_.size());
    for (const PlateValue& v : values_) out.push_back(v.gauge);
    return out;
}

void PlateGauge::dial(std::vector<GaugeShape>& out) const { dialShapes(geo_, look_, shownColors_, gauges(), out); }

void PlateGauge::moving(std::vector<GaugeShape>& out) const {
    ValueShapeColors vc;
    vc.stale = readable(kStaleColor, shown_[0].behind);
    valueShapes(geo_, look_, shownColors_, gauges(), vc, out);
}

void PlateGauge::texts(TextPainter& painter, std::vector<PlacedText>& out) const {
    using What = GaugeText::What;
    out.clear();
    for (const GaugeText& at : places_) {
        const PlateValue& v = values_[at.value];
        const Shown& s = shown_[at.value];
        const ValueDisplay& d = v.display;
        if (!v.gauge.used) {
            out.push_back(placeText(painter, at, "", "", ""));
            continue;
        }
        const uint32_t behind = at.onPatch ? s.behind : (behind_.covered ? behind_.color : kNoColor);
        const uint32_t base = at.own ? fills_[at.value] : colors_[at.color];
        const auto numberIn = [&](uint32_t color) { return valueColors(s.alert, color, behind_, s.onFace).number; };
        const uint32_t plain = readable(base, behind);
        const bool coloured = s.tint != kNoColor || (s.alert.active && s.alert[AlertStyle::Number] != kNoColor);  // the unit with it
        const uint32_t number = s.fresh ? numberIn(s.tint != kNoColor ? s.tint : base) : readable(kStaleColor, behind);
        // An alert's text beside its colour has that colour itself.
        const uint32_t alertColor = at.onPatch || v.gauge.patch == kNoColor ? numberIn(digitsColor()) : readable(v.gauge.patch, colors_[LookRole::Face]);

        // The text, and what is behind it: in most of them the unit.
        std::string text, unit, widest, widestUnit;
        uint32_t color = plain, unitColor = plain;
        const bool beside = unitBesideNumber(d.unit);
        const bool hasAlert = !s.alertText.empty();
        switch (at.what) {
            case What::Number:
                text = s.number;
                widest = d.sample;
                if (beside) unit = d.unit;
                color = unitColor = number;
                if (s.fresh && !coloured && colors_[LookRole::Unit] != kNoColor) unitColor = readable(colors_[LookRole::Unit], behind);
                break;
            case What::Plain:
            case What::Degrees:
                text = s.number;
                widest = d.sample;
                if (at.what == What::Degrees && d.unit.compare(0, std::strlen(kDegree), kDegree) == 0) unit = kDegree;
                color = unitColor = number;
                break;
            case What::NumberUnit:
                text = s.number;
                widest = d.sample;
                unit = hasAlert ? s.alertText : (d.unit.empty() ? d.label : d.unit);
                color = number;
                if (hasAlert) unitColor = alertColor;
                break;
            case What::Line: {
                const std::string behindNumber = d.unit.empty() ? "" : " " + d.unit;
                text = widest = hasAlert ? s.alertText : d.label;
                unit = s.number + behindNumber;
                widestUnit = d.sample + behindNumber;
                if (hasAlert) color = alertColor;
                unitColor = number;
                break;
            }
            case What::ColdValue: text = s.coldValue; break;
            case What::ColdMax:
                if (!hasAlert && !s.coldMax.empty()) {
                    text = s.coldMax;
                    color = readable(colors_[LookRole::Low], behind);
                    break;
                }
                [[fallthrough]];
            case What::Name:
            case What::Label:
            case What::LabelUnit:
            case What::LabelPeak:
                text = at.what == What::Name || (beside && at.what != What::LabelUnit) ? d.label : labelWithUnit(d);
                if (hasAlert) {
                    text = s.alertText;
                    color = alertColor;
                } else if (at.what == What::LabelPeak) {
                    unit = s.peak;
                }
                break;
            case What::Peak: text = s.peak; break;
        }
        // An empty one keeps its place in the list: only what is different is drawn again.
        out.push_back(placeText(painter, at, text, unit, widest, widestUnit));
        out.back().color = toRgb565(color);
        out.back().unitColor = toRgb565(unitColor);
    }
}

}  // namespace dash
