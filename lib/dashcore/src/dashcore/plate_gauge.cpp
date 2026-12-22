#include "plate_gauge.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>
#include <utility>

#include "text_util.h"

namespace dash {
namespace {

constexpr uint32_t kStale = 0x424242;

uint32_t readable(uint32_t color, uint32_t behind) { return behind == kNoColor ? color : readableOn(color, behind); }

bool sameLetters(const std::string& a, const std::string& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

// The label with a unit behind it that has no place beside the number.
std::string withUnit(const ValueDisplay& d) {
    if (d.unit.empty() || sameLetters(d.label, d.unit)) return d.label;
    return d.label.empty() ? d.unit : d.label + " " + d.unit;
}

}  // namespace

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
    shown_.assign(values_.size(), Shown{});
    if (!designHasPlate(look.design) || !geo_.valid() || values_.empty()) return false;
    places_ = plateTexts(geo_, look, style == WidgetStyle::Both);
    lookVeils(look_, shownColors_, shareOf(look_.faceOpacity), face_, track_);
    return true;
}

void PlateGauge::usedColors(std::vector<uint32_t>& out) const {
    for (const uint32_t c : colors_.c) {
        if (c != kNoColor) out.push_back(c);
    }
    out.push_back(kStale);
}

bool PlateGauge::update(const std::vector<PlateReading>& now, const Behind& behind) {
    const LookColors before = shownColors_;
    const PlateVeil faceBefore = face_;

    uint32_t alertFace = kNoColor;  // the plate in the colour of an alert
    for (size_t i = 0; i < values_.size(); ++i) {
        const PlateReading& r = now[i];
        const uint32_t fill = r.alert.active ? r.alert[AlertStyle::Background] : kNoColor;
        if (fill != kNoColor) alertFace = fill;
        const bool onFace = colors_[LookRole::Face] != kNoColor && !behind.covered && fill == kNoColor;
        const ValueColors c = valueColors(r.alert, colors_[LookRole::Digits], behind, onFace);
        Shown& s = shown_[i];
        s.fresh = r.number.state == ValueState::Fresh;
        s.number = valueText(r.number, values_[i].display.decimals);
        s.behind = c.alertBehind;
        s.alertColor = c.number;
        s.numberColor = s.fresh ? c.number : readable(kStale, s.behind);
        s.alertText = r.alert.active && r.alert.text != nullptr ? r.alert.text : "";
        s.peak.clear();
        if (values_[i].peakWord[0] != '\0' && r.peak.state == ValueState::Fresh) {
            s.peak = std::string(values_[i].peakWord) + " " + valueText(r.peak, values_[i].display.decimals);
        }
        // The meter, in whole steps of about a pixel.
        GaugeValue& g = values_[i].gauge;
        const float steps = std::max(32.0f, meterTravel(geo_, look_, g));
        const auto place = [&](const ValueReading& v) { return std::round(gaugeFraction(v.value, g.scale) * steps) / steps; };
        g.fresh = r.meter.state == ValueState::Fresh && std::isfinite(r.meter.value);
        g.fraction = g.fresh ? place(r.meter) : 0;
        g.peak = s.peak.empty() ? -1.0f : place(r.peak);
        g.color = r.alert.active ? r.alert[AlertStyle::Number] : kNoColor;
    }

    // What an alert's colour behind the gauge would hide.
    shownColors_ = colors_;
    const uint32_t hides = behind.covered ? behind.color : alertFace;
    if (hides != kNoColor) {
        for (size_t i = 0; i < kLookRoles; ++i) {
            const LookRole r = LookRole(i);
            if (r != LookRole::Face && r != LookRole::Track && shownColors_.c[i] != kNoColor) shownColors_.c[i] = readableOn(shownColors_.c[i], hides);
        }
    }
    // Nothing is seen of the plate while an alert has the whole screen.
    GaugeLook look = look_;
    if (alertFace != kNoColor) {
        shownColors_.c[size_t(LookRole::Face)] = alertFace;
        look.faceOpacity = 100;
    }
    lookVeils(look, shownColors_, behind.covered ? uint8_t(0) : shareOf(look.faceOpacity), face_, track_);
    return face_.color != faceBefore.color || !std::equal(std::begin(before.c), std::end(before.c), std::begin(shownColors_.c));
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
    vc.stale = readable(kStale, shown_[0].behind);
    valueShapes(geo_, look_, shownColors_, gauges(), vc, out);
}

void PlateGauge::texts(TextPainter& painter, std::vector<PlacedText>& out) const {
    out.clear();
    for (const GaugeText& at : places_) {
        const PlateValue& v = values_[at.value];
        const Shown& s = shown_[at.value];
        const ValueDisplay& d = v.display;
        uint32_t color = readable(colors_[at.color], s.behind);
        uint32_t unitColor = color;
        std::string text, unit, widest;
        const bool beside = unitBesideNumber(d.unit);
        switch (at.what) {
            case GaugeText::What::Number:
                text = s.number;
                widest = d.sample;
                if (beside) unit = d.unit;
                color = s.numberColor;
                unitColor = !s.fresh || v.gauge.color != kNoColor ? color : readable(colors_[LookRole::Unit], s.behind);
                break;
            case GaugeText::What::Label:
            case GaugeText::What::LabelUnit:
                text = beside && at.what == GaugeText::What::Label ? d.label : withUnit(d);
                if (!s.alertText.empty()) {
                    text = s.alertText;
                    color = s.alertColor;
                }
                break;
            case GaugeText::What::Peak: text = s.peak; break;
        }
        // An empty one keeps its place in the list: only what is different is drawn again.
        out.push_back(placeText(painter, at, text, unit, widest));
        out.back().color = toRgb565(color);
        out.back().unitColor = toRgb565(unitColor);
    }
}

}  // namespace dash
