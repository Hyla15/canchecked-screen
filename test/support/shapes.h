#pragma once

// For the native tests: the looks and shapes in a fixture that the web page's code wrote
// (tools/gauge_trace.mjs, tools/panel_trace.mjs), and comparing them with what lib/dashcore gives.

#include <ArduinoJson.h>
#include <unity.h>

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <dashcore/gauge_design.h>

namespace testsupport {

using namespace dash;

inline uint32_t hexOf(const char* s) { return s == nullptr ? kNoColor : uint32_t(std::strtoul(s + 1, nullptr, 16)); }

inline GaugeDesign designOf(const char* name) {
    GaugeDesign d = GaugeDesign::Classic;
    TEST_ASSERT_TRUE(gaugeDesignFromName(name, d));
    return d;
}

inline GaugeArc arcOf(const char* name) {
    GaugeArc a = GaugeArc::Auto;
    TEST_ASSERT_TRUE(gaugeArcFromName(name, a));
    return a;
}

inline GaugeLook lookOf(JsonObjectConst o, GaugeDesign design) {
    GaugeLook l = defaultLook(design);
    l.arc = arcOf(o["arc"] | "auto");
    l.scaleNumbers = o["scaleNumbers"] | true;
    l.minorTicks = o["minorTicks"] | designMinorTicks(l.design);
    gaugeThicknessFromName(o["needle"] | "normal", l.needle);
    gaugeThicknessFromName(o["band"] | "normal", l.band);
    for (JsonPairConst kv : o["colors"].as<JsonObjectConst>()) {
        LookRole r;
        TEST_ASSERT_TRUE(lookRoleFromName(kv.key().c_str(), r));
        const char* c = kv.value().as<const char*>();
        l.setColor(r, std::strcmp(c, "none") == 0 ? kNoColor : hexOf(c));
    }
    for (JsonPairConst kv : o["opacity"].as<JsonObjectConst>()) {
        LookRole r;
        TEST_ASSERT_TRUE(lookRoleFromName(kv.key().c_str(), r));
        l.setOpacity(r, kv.value().as<int>());
    }
    return l;
}
inline GaugeLook lookOf(JsonObjectConst o) { return lookOf(o, designOf(o["design"] | "classic")); }

inline const char* kindName(GaugeShape::Kind k) {
    switch (k) {
        case GaugeShape::Kind::Arc: return "arc";
        case GaugeShape::Kind::Disc: return "disc";
        case GaugeShape::Kind::Line: return "line";
        case GaugeShape::Kind::Rect: return "rect";
        case GaugeShape::Kind::Num: return "num";
        case GaugeShape::Kind::Text: return "text";
    }
    return "";
}

inline const char* fontName(GaugeFont f) {
    return f == GaugeFont::SansBold ? "sansBold" : (f == GaugeFont::Serif ? "serif" : "sans");
}

inline void expectNear(JsonObjectConst o, const char* field, float got, const std::string& where) {
    if (o[field].isNull()) return;
    const float want = o[field].as<float>();
    if (std::fabs(want - got) > 0.02f) {
        const std::string msg = where + ": " + field + " is " + std::to_string(got) + ", the web has " + std::to_string(want);
        TEST_FAIL_MESSAGE(msg.c_str());
    }
}

inline void expectShapes(JsonArrayConst want, const std::vector<GaugeShape>& got, const std::string& where) {
    if (want.size() != got.size()) {
        const std::string msg = where + ": " + std::to_string(got.size()) + " shapes, the web has " + std::to_string(want.size());
        TEST_FAIL_MESSAGE(msg.c_str());
    }
    size_t i = 0;
    for (JsonObjectConst o : want) {
        const GaugeShape& s = got[i];
        const std::string at = where + " shape " + std::to_string(i++);
        TEST_ASSERT_EQUAL_STRING_MESSAGE(o["k"] | "", kindName(s.kind), at.c_str());
        const bool line = s.kind == GaugeShape::Kind::Line;
        expectNear(o, line ? "x0" : "x", s.x, at);
        expectNear(o, line ? "y0" : "y", s.y, at);
        expectNear(o, "x1", s.x1, at);
        expectNear(o, "y1", s.y1, at);
        expectNear(o, "t0", s.t0, at);
        expectNear(o, "t1", s.t1, at);
        expectNear(o, "r", s.r, at);
        expectNear(o, "w", s.w, at);
        expectNear(o, "h", s.h, at);
        expectNear(o, "r0", s.r0, at);
        expectNear(o, "r1", s.r1, at);
        expectNear(o, "r2", s.r2, at);
        if (s.cut) expectNear(o, "y0", s.y0, at);
        expectNear(o, "a0", s.a0, at);
        expectNear(o, "a1", s.a1, at);
        expectNear(o, "a", s.a, at);
        expectNear(o, "rIn", s.rIn, at);
        expectNear(o, "size", s.size, at);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(hexOf(o["color"] | static_cast<const char*>(nullptr)), s.color, at.c_str());
        if (!o["text"].isNull()) TEST_ASSERT_EQUAL_STRING_MESSAGE(o["text"] | "", s.text.c_str(), at.c_str());
        if (!o["font"].isNull()) TEST_ASSERT_EQUAL_STRING_MESSAGE(o["font"] | "", fontName(s.font), at.c_str());
        TEST_ASSERT_EQUAL_MESSAGE(o["cap0"] | 0, s.cap0 ? 1 : 0, at.c_str());
        TEST_ASSERT_EQUAL_MESSAGE(o["cap1"] | 0, s.cap1 ? 1 : 0, at.c_str());
        TEST_ASSERT_EQUAL_MESSAGE(o["hole"] | 0, s.hole ? 1 : 0, at.c_str());
        TEST_ASSERT_EQUAL_MESSAGE(o["block"] | -1, s.block, at.c_str());
        TEST_ASSERT_EQUAL_MESSAGE(o["flat"] | 0, s.flat ? 1 : 0, at.c_str());
        TEST_ASSERT_EQUAL_MESSAGE(o["cut"] | 0, s.cut ? 1 : 0, at.c_str());
        const char* const veil = s.veil == GaugeShape::Veil::Face ? "face" : (s.veil == GaugeShape::Veil::Track ? "track" : "");
        TEST_ASSERT_EQUAL_STRING_MESSAGE(o["veil"] | "", veil, at.c_str());
    }
}

}  // namespace testsupport
