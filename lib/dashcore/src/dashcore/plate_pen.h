#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "gauge_design.h"

// What gauge_plate.cpp (the designs with one value) and gauge_parts.cpp (with more) draw a plate with.
// Every number is in the units of docs/gauge-designs.svg, where a plate has a radius of 78 and a rim of
// 2 around that. The web page has the same in web/js/model/plate_pen.js.

namespace dash {

constexpr float kPlateEdge = 79;  // the outside of the rim, which is the radius of the geometry

// The band of a design, from its outer to its inner radius.
struct Band {
    float outer, inner;
};

inline float bandScale(GaugeThickness t) {
    return t == GaugeThickness::Thin ? 0.65f : (t == GaugeThickness::Thick ? 1.4f : 1.0f);
}

// What is behind the meters: the plate, or what lies behind that.
inline uint32_t behindOf(const LookColors& c, uint32_t background) {
    return c[LookRole::Face] != kNoColor ? c[LookRole::Face] : background;
}

// Draws in units of the plate, around its middle or another one (moveTo()).
class Pen {
public:
    Pen(const GaugeGeometry& g, std::vector<GaugeShape>& out) : g_(g), unit_(g.r / kPlateEdge), out_(out) {}

    float px(float units) const { return units * unit_; }
    float x(float units) const { return g_.cx + (atX_ + units) * unit_; }
    float y(float units) const { return g_.cy + (atY_ + units) * unit_; }
    void moveTo(float unitsX, float unitsY) {
        atX_ = unitsX;
        atY_ = unitsY;
    }

    // A band whose inner radius goes from `inner` to `innerEnd`, between two fractions of the scale.
    void band(float outer, float inner, float innerEnd, float from, float to, uint32_t color, int block = -1) {
        arc(outer, inner, innerEnd, gaugeAngle(g_, from), gaugeAngle(g_, to), color);
        out_.back().block = int16_t(block);
    }
    void band(const Band& b, float from, float to, uint32_t color) { band(b.outer, b.inner, b.inner, from, to, color); }
    void arc(float outer, float inner, float innerEnd, float a0, float a1, uint32_t color) {
        GaugeShape s;
        s.kind = GaugeShape::Kind::Arc;
        s.x = x(0);
        s.y = y(0);
        s.r0 = px(outer);
        s.r1 = px(inner);
        s.r2 = px(innerEnd);
        s.a0 = a0;
        s.a1 = a1;
        s.color = color;
        out_.push_back(s);
    }
    void disc(float r, uint32_t color) {
        GaugeShape s;
        s.kind = GaugeShape::Kind::Disc;
        s.x = x(0);
        s.y = y(0);
        s.r = px(r);
        s.color = color;
        out_.push_back(s);
    }
    // The plate with its rim, as far as it has them.
    void plate(const LookColors& c) {
        const uint32_t rim = c[LookRole::Rim];
        if (c[LookRole::Face] != kNoColor) {
            disc(rim != kNoColor ? 78 : kPlateEdge, c[LookRole::Face]);
            veil(GaugeShape::Veil::Face);
        }
        if (rim != kNoColor) arc(kPlateEdge, 77, 77, 0, 360, rim);
    }
    // The last shape is the plate, or the empty part of a meter.
    void veil(GaugeShape::Veil v) { out_.back().veil = v; }
    // What of a disc lies between two heights.
    void slice(float r, float top, float bottom, uint32_t color) {
        disc(r, color);
        out_.back().cut = true;
        out_.back().y0 = y(top);
        out_.back().y1 = y(bottom);
    }
    // A line along the radius at angle `a`, from `from` to `to`, half as wide as `w0` and `w1`.
    void spoke(float a, float from, float to, float w0, float w1, uint32_t color) {
        float x0, y0, x1, y1;
        point(a, from, x0, y0);
        point(a, to, x1, y1);
        line(x0, y0, x1, y1, w0, w1, color);
    }
    // One from (x0, y0) to (x1, y1), in pixels of the widget; its widths in units.
    void line(float x0, float y0, float x1, float y1, float w0, float w1, uint32_t color) {
        GaugeShape s;
        s.kind = GaugeShape::Kind::Line;
        s.flat = true;
        s.x = x0;
        s.y = y0;
        s.x1 = x1;
        s.y1 = y1;
        s.t0 = px(w0);
        s.t1 = px(w1);
        s.color = color;
        out_.push_back(s);
    }
    // An upright bar, `half` as wide on both sides of `at`.
    void bar(float at, float top, float bottom, float half, uint32_t color) { line(x(at), y(bottom), x(at), y(top), half, half, color); }
    void number(float a, float r, float size, const std::string& text, uint32_t color) {
        GaugeShape s;
        s.kind = GaugeShape::Kind::Text;
        point(a, r, s.x, s.y);
        s.size = px(size);
        s.text = text;
        s.color = color;
        out_.push_back(s);
    }

private:
    void point(float a, float r, float& toX, float& toY) const {
        gaugePoint(g_, a, px(r), toX, toY);
        toX += atX_ * unit_;
        toY += atY_ * unit_;
    }

    const GaugeGeometry& g_;
    float unit_;
    float atX_ = 0, atY_ = 0;
    std::vector<GaugeShape>& out_;
};

}  // namespace dash
