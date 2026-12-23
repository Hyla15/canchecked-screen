// Native tests for how the screen is put together: the pixel loops (pixels.h), the order of
// the layers and what is sent when something changes (compositor.h), and the pace of an
// animation (anim_clock.h).

#include <unity.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#include <thread>
#include <vector>

#include <dashcore/anim_clock.h>
#include <dashcore/compositor.h>
#include <dashcore/pixels.h>
#include <dashcore/shift_light.h>

#include "../support/helper_thread.h"

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint16_t kSeeThrough = 0x0001;
constexpr uint16_t kWhite = 0xFFFF;

// A panel in memory. It has two strips, as the real one, and forgets what was in the one it
// has sent.
class FakePanel : public StripPanel {
public:
    FakePanel(int16_t w, int16_t h, size_t stripPixels = 480 * 8) : w(w), h(h), shown(size_t(w) * h, 0x1234) {
        for (auto& s : strips_) s.resize(stripPixels);
    }

    uint16_t* strip() override { return strips_[next_].data(); }
    size_t stripPixels() const override { return strips_[0].size(); }
    void sendStrip(const Rect& r) override {
        TEST_ASSERT_TRUE_MESSAGE(r.x % 2 == 0 && r.y % 2 == 0 && r.w % 2 == 0 && r.h % 2 == 0, "odd window");
        TEST_ASSERT_TRUE(!r.empty() && r.x >= 0 && r.y >= 0 && r.right() <= w && r.bottom() <= h);
        TEST_ASSERT_TRUE(size_t(r.w) * r.h <= stripPixels());
        copyPixels(PixelBlock{shown.data(), Rect{0, 0, w, h}}, PixelBlock{strip(), r}, r);
        sent += size_t(r.w) * r.h;
        ++strips;
        std::fill(strips_[next_].begin(), strips_[next_].end(), 0xDEAD);
        next_ ^= 1;
    }

    // Not always, or the compositor would never have to go on with something else.
    bool busy() const override { return ++asked_ % 3 == 0; }

    // The colour on a pixel of the screen turned by `rotation`.
    uint16_t colorAt(int x, int y, uint8_t rotation) const {
        int16_t px, py;
        rotatePointToPanel(int16_t(x), int16_t(y), rotation, w, h, px, py);
        return panelColor(shown[size_t(py) * w + px]);
    }

    int16_t w, h;
    std::vector<uint16_t> shown;
    size_t sent = 0;  // pixels
    int strips = 0;

private:
    std::vector<uint16_t> strips_[2];
    size_t next_ = 0;
    mutable unsigned asked_ = 0;
};

// A background with another colour on every pixel (never white or see-through).
class Pattern : public PixelSource {
public:
    static uint16_t colorAt(int x, int y, int step) { return uint16_t(((x * 7 + y * 131 + step * 977) & 0x7FFF) | 0x0020); }
    void paint(const PixelBlock& dst) const override {
        for (int y = dst.area.y; y < dst.area.bottom(); ++y) {
            for (int x = dst.area.x; x < dst.area.right(); ++x) *dst.at(x, y) = panelColor(colorAt(x, y, step));
        }
    }
    int step = 0;
};

// A widget's pixels: `area` of a screen turned by `rotation`, see-through except where drawn.
struct Widget {
    Widget(const Rect& area, uint8_t rotation, const FakePanel& panel) : area(area) {
        block.area = rotateToPanel(area, rotation, panel.w, panel.h);
        px.assign(size_t(area.w) * area.h, panelColor(kSeeThrough));
        block.px = px.data();
    }
    void fill(uint16_t color) { fillPixels(block, panelColor(color)); }

    Rect area;
    std::vector<uint16_t> px;
    PixelBlock block;
};

}  // namespace

// Reported 2026-12-15: an orange shift light next to the red one went away behind a value.
// The dots that touched the value shared a canvas with it; the two in the middle did not
// touch it, but lay inside the rectangle of that canvas, and were wiped whenever it was sent.
void test_lights_stay_on_top() {
    const Viewport vp(466, 466, true);
    const std::vector<ShiftLamp> dots = shiftLamps(ShiftLightConfig{}, vp);
    const int count = int(dots.size()), steps = shiftSteps(ShiftShape::Top);
    const auto colorOf = [&](int i) { return uint16_t(uint16_t(shiftStepColor(shiftLightStep(i, count), steps)) | 0x0800); };
    const Rect places[] = {{98, 58, 252, 156}, {0, 0, 380, 248}, {156, 44, 156, 58}, {0, 0, 466, 466}};
    for (uint8_t rotation = 0; rotation < 4; ++rotation) {
        for (const Rect& place : places) {
            FakePanel panel(466, 466);
            const Pattern background;
            Widget value(place, rotation, panel);
            Compositor c;
            c.begin(panel, vp, rotation, background, kSeeThrough);
            for (int i = 0; i < count; ++i) c.addLight(dots[size_t(i)].shape, colorOf(i));
            c.addLayer(value.block);  // also when it comes later
            c.flush();
            const auto checkLights = [&](int level) {
                for (int i = 0; i < count; ++i) {
                    const Rect& d = dots[size_t(i)].shape.box;
                    const bool on = shiftLightStep(i, count) <= level;
                    for (const int dx : {1, d.w / 2, d.w - 2}) {
                        TEST_ASSERT_EQUAL(on, panel.colorAt(d.x + dx, d.y + d.h / 2, rotation) == colorOf(i));
                    }
                }
            };
            for (int level = 0; level <= steps; ++level) {
                // A value and the next pair of dots change in the same update, then only the value.
                value.fill(uint16_t(0x8000 + level));
                c.changedLayer(0, value.area);
                for (int i = 0; i < count; ++i) c.setLight(size_t(i), shiftLightStep(i, count) <= level);
                c.flush();
                checkLights(level);
                value.fill(uint16_t(0x9000 + level));
                c.changedLayer(0, value.area);
                c.flush();
                checkLights(level);
            }
        }
    }
}

// A piece of a ring, pixel by pixel: the same as asking each pixel, whatever strip it is in, and
// within its area. Pieces that meet leave no gap and share no pixel.
void test_ring_pieces() {
    const auto direction = [](float degrees, float& x, float& y) {
        const float a = degrees * 3.14159265f / 180.0f;
        x = std::sin(a);
        y = -std::cos(a);
    };
    const int16_t size = 120;
    for (const float middle : {60.0f, 60.5f}) {
        for (const int pieces : {3, 5, 16, 45}) {
            std::vector<int> times(size_t(size) * size, 0);
            for (int i = 0; i < pieces; ++i) {
                RingPiece p;
                p.cx = p.cy = middle;
                p.outer = 58;
                p.inner = 41;
                direction(-180.0f + 360.0f * float(i) / float(pieces), p.fromX, p.fromY);
                direction(-180.0f + 360.0f * float(i + 1) / float(pieces), p.toX, p.toY);
                std::vector<uint16_t> whole(size_t(size) * size, 0), strips = whole;
                ringPixels(PixelBlock{whole.data(), Rect{0, 0, size, size}}, p, 7);
                for (int16_t y = 0; y < size; y = int16_t(y + 10)) {
                    // Halves of a strip, as the compositor only asks for what changed.
                    std::vector<uint16_t> left(size_t(50) * 10, 0), right(size_t(70) * 10, 0);
                    const PixelBlock l{left.data(), Rect{0, y, 50, 10}}, r{right.data(), Rect{50, y, 70, 10}};
                    ringPixels(l, p, 7);
                    ringPixels(r, p, 7);
                    const PixelBlock to{strips.data(), Rect{0, 0, size, size}};
                    copyPixels(to, l, l.area);
                    copyPixels(to, r, r.area);
                }
                TEST_ASSERT_TRUE(whole == strips);
                const Rect area = p.area();
                for (int y = 0; y < size; ++y) {
                    for (int x = 0; x < size; ++x) {
                        const bool on = whole[size_t(y) * size + size_t(x)] == 7;
                        times[size_t(y) * size + size_t(x)] += on;
                        if (on) TEST_ASSERT_TRUE(x >= area.x && y >= area.y && x < area.right() && y < area.bottom());
                    }
                }
            }
            for (int y = 0; y < size; ++y) {
                for (int x = 0; x < size; ++x) {
                    const float r = std::hypot(x + 0.5f - middle, y + 0.5f - middle);
                    if (std::fabs(r - 58) < 0.01f || std::fabs(r - 41) < 0.01f) continue;  // on the edge itself
                    if (middle != 60.0f && x == 60 && y > 60) continue;  // on the line where the first and the last meet
                    TEST_ASSERT_EQUAL(r < 58 && r > 41, times[size_t(y) * size + size_t(x)]);
                }
            }
        }
    }
}

// The solid ring on the screen, however it is turned: whole, in its colours, over what lies there,
// and gone without a trace.
void test_solid_ring() {
    const Viewport vp(466, 466, true);
    ShiftLightConfig cfg;
    cfg.shape = ShiftShape::Ring;
    cfg.style = ShiftStyle::Solid;
    const std::vector<ShiftLamp> lamps = shiftLamps(cfg, vp);
    const float inner = lamps[0].shape.inner;
    for (uint8_t rotation = 0; rotation < 4; ++rotation) {
        FakePanel panel(466, 466);
        const Pattern background;
        Widget value(Rect{0, 100, 466, 200}, rotation, panel);
        value.fill(0x8123);
        Compositor c;
        c.begin(panel, vp, rotation, background, kSeeThrough);
        c.addLayer(value.block);
        for (const ShiftLamp& l : lamps) c.addLight(l.shape, uint16_t(0xC000 + l.light));
        c.changedLayer(0, value.area);
        c.flush();
        const std::vector<uint16_t> before = panel.shown;
        for (size_t i = 0; i < lamps.size(); ++i) {
            c.setLight(i, true);
            c.flush();
        }
        for (int y = 0; y < 466; ++y) {
            for (int x = 0; x < 466; ++x) {
                const double dx = x + 0.5 - 233, dy = y + 0.5 - 233, r = std::hypot(dx, dy);
                if (r > 232.9 || std::fabs(r - inner) < 0.1) continue;
                const uint16_t color = panel.colorAt(x, y, rotation);
                TEST_ASSERT_EQUAL(r > inner, color >= 0xC000 && color < 0xC000 + 45);
                if (r < inner) continue;
                const double turn = std::atan2(dx, -dy) * 180 / 3.14159265358979;  // 0 at the top, clockwise
                const double place = turn / 8 + 22.5;                              // in lights
                if (std::fabs(place - std::round(place)) > 0.01) TEST_ASSERT_EQUAL(int(std::floor(place)), color - 0xC000);
            }
        }
        panel.sent = panel.strips = 0;
        for (size_t i = 0; i < lamps.size(); ++i) c.setLight(i, false);
        c.flush();
        for (int y = 0; y < 466; ++y) {
            for (int x = 0; x < 466; ++x) {
                if (std::hypot(x + 0.5 - 233, y + 0.5 - 233) > 233) continue;  // not there; depends on the strips
                TEST_ASSERT_EQUAL_HEX16(before[size_t(y) * 466 + size_t(x)], panel.shown[size_t(y) * 466 + size_t(x)]);
            }
        }
        // A flash of all of it takes a part of the time of a whole screen (a strip as 2500 pixels).
        TEST_ASSERT_LESS_THAN(466u * 466 * 3 / 4, panel.sent + size_t(panel.strips) * 2500);
        std::printf("ring off: %u pixels in %d strips\n", unsigned(panel.sent), panel.strips);
    }
}

// A light that is on takes another colour at once; one that is off has it when it comes on.
void test_a_light_changes_colour() {
    FakePanel panel(466, 466);
    const Pattern background;
    Compositor c;
    c.begin(panel, Viewport(466, 466, true), 0, background, kSeeThrough);
    c.addLight(LightShape::disc(200, 100, 12), 0xF800);
    c.addLight(LightShape::disc(260, 100, 12), 0xF800);
    c.setLight(0, true);
    c.flush();
    panel.sent = 0;
    c.setLightColor(0, 0x001F);
    c.setLightColor(1, 0x001F);
    c.flush();
    TEST_ASSERT_EQUAL_HEX16(0x001F, panel.colorAt(200, 100, 0));
    TEST_ASSERT_TRUE(panel.colorAt(260, 100, 0) != 0x001F && panel.colorAt(260, 100, 0) != 0xF800);
    TEST_ASSERT_LESS_THAN(2000u, panel.sent);
    panel.sent = 0;
    c.setLightColor(0, 0x001F);  // as it is
    c.flush();
    TEST_ASSERT_EQUAL(0, panel.sent);
    c.setLight(1, true);
    c.flush();
    TEST_ASSERT_EQUAL_HEX16(0x001F, panel.colorAt(260, 100, 0));
}

// A light that is a box (a rectangular screen), with odd sides.
void test_box_light() {
    FakePanel panel(480, 320);
    const Pattern background;
    for (uint8_t rotation = 0; rotation < 4; ++rotation) {
        Compositor c;
        c.begin(panel, Viewport(480, 320, false), rotation, background, kSeeThrough);
        const Rect box{41, 7, 33, 13};
        c.addLight(LightShape::filledBox(box), kWhite);
        c.setLight(0, true);
        c.flush();
        for (int y = 0; y < 40; ++y) {
            for (int x = 30; x < 90; ++x) {
                const bool in = x >= box.x && x < box.right() && y >= box.y && y < box.bottom();
                TEST_ASSERT_EQUAL(in, panel.colorAt(x, y, rotation) == kWhite);
            }
        }
    }
}

// A piece of a band along the right edge of a screen of `w` x `h`.
LightShape ringPiece(int16_t w, int16_t h) {
    LightShape s;
    s.kind = LightShape::Kind::Arc;
    s.cx = w / 2.0f;
    s.cy = h / 2.0f;
    s.outer = float(std::min(w, h)) / 2;
    s.inner = s.outer - 18;
    s.from = 52;
    s.to = 107;
    return s;
}

// Whatever changes in whatever order: the panel shows the same as when all of it is sent.
void test_parts_give_the_same_as_the_whole() {
    HelperThread thread;
    std::mt19937 rnd(7);
    const auto pick = [&](int n) { return int(rnd() % unsigned(n)); };
    for (uint8_t rotation = 0; rotation < 4; ++rotation) {
        for (const bool round : {true, false}) {
            const int16_t w = round ? 466 : 480, h = round ? 466 : 320;
            const Viewport shape(w, h, round);
            const int16_t sw = (rotation & 1) ? h : w, sh = (rotation & 1) ? w : h;
            FakePanel panel(w, h), reference(w, h);
            Pattern background;
            Widget a(Rect{20, 30, 200, 120}, rotation, panel), b(Rect{150, 100, 160, 90}, rotation, panel);
            const auto setUp = [&](Compositor& c, FakePanel& out) {
                c.begin(out, shape, rotation, background, kSeeThrough);
                c.addLayer(a.block);
                c.addLayer(b.block);
                c.addLight(LightShape::disc(int16_t(sw / 2), 20, 12), 0xF800);
                c.addLight(LightShape::disc(160, 110, 9), 0x07E0);
                c.addLight(ringPiece(sw, sh), 0x001F);
                c.addLight(LightShape::filledBox(Rect{33, 170, 51, 9}), 0xFFE0);
            };
            Compositor c;
            c.shareWith(&thread);  // two cores give what one gives
            setUp(c, panel);
            c.flush();
            bool lit[4] = {};
            for (int turn = 0; turn < 12; ++turn) {
                for (Widget* widget : {&a, &b}) {
                    if (pick(2)) continue;
                    // Some of its pixels, as a needle or a digit would.
                    const Rect part{int16_t(widget->area.x + pick(60)), int16_t(widget->area.y + pick(40)), int16_t(1 + pick(90)),
                                    int16_t(1 + pick(45))};
                    const Rect on = intersection(rotateToPanel(part, rotation, w, h), widget->block.area);
                    const uint16_t color = pick(3) ? uint16_t(0x8000 | pick(0x7FFF)) : kSeeThrough;
                    for (int y = on.y; y < on.bottom(); ++y) {
                        for (int x = on.x; x < on.right(); ++x) *widget->block.at(x, y) = panelColor(color);
                    }
                    c.changedLayer(widget == &a ? 0 : 1, part);
                }
                for (size_t i = 0; i < 4; ++i) {
                    if (pick(2)) lit[i] = !lit[i];
                    c.setLight(i, lit[i]);
                }
                const int color = pick(4);
                if (color == 0) c.showColor(0xA000);
                else c.showBackground();
                c.flush();

                Compositor all;
                setUp(all, reference);
                all.changedLayer(0, a.area);
                all.changedLayer(1, b.area);
                for (size_t i = 0; i < 4; ++i) all.setLight(i, lit[i]);
                if (color == 0) all.showColor(0xA000);
                all.flush();
                for (int y = 0; y < sh; ++y) {
                    for (int x = 0; x < sw; ++x) {
                        // What is sent beyond the edge of a round screen depends on the strips.
                        if (round && std::hypot(x + 0.5 - 233, y + 0.5 - 233) > 233) continue;
                        if (panel.colorAt(x, y, rotation) != reference.colorAt(x, y, rotation)) TEST_FAIL_MESSAGE("differs");
                    }
                }
            }
        }
    }
}

// What is drawn while the strips are on their way is on the screen as if it was drawn before them, and
// nothing is sent twice.
class Later : public LateDrawing {
public:
    Later(const Widget& w, Compositor& c, size_t layer) : block_(w.block), screen_(c), layer_(layer) {}
    // New colours for its bands, and for the places over them.
    void next(std::mt19937& rnd) {
        rows_.assign(1, 0);
        while (rows_.back() < block_.area.h) rows_.push_back(std::min<int>(block_.area.h, rows_.back() + 1 + int(rnd() % 40)));
        over_.clear();
        for (int i = int(rnd() % 4); i > 0; --i) {
            over_.push_back(intersection(block_.area, Rect{int16_t(block_.area.x + int(rnd() % 80)), int16_t(block_.area.y + int(rnd() % 80)), 50, 20}));
        }
        color_ = uint16_t(0x8000 | (rnd() & 0x7FFE));
        screen_.drawLater(*this);
    }
    // All of it at once.
    void drawIn(const PixelBlock& block) { block_ = block; }
    void now() {
        for (size_t i = 0; i < pieces(); ++i) fill(pieceArea(i), pieceColor(i));
        for (size_t i = 0; i < overPieces(); ++i) fill(overArea(i), overColor(i));
    }

    size_t pieces() const override { return rows_.size() - 1; }
    size_t overPieces() const override { return over_.size(); }
    Rect pieceArea(size_t i) const override {
        return Rect{block_.area.x, int16_t(block_.area.y + rows_[i]), block_.area.w, int16_t(rows_[i + 1] - rows_[i])};
    }
    Rect overArea(size_t i) const override { return over_[i]; }
    void drawPiece(size_t i, int) override {
        std::this_thread::sleep_for(std::chrono::microseconds(i % 3 * 20));
        fill(pieceArea(i), pieceColor(i));
        screen_.pixels(layer_).look(pieceArea(i));
    }
    void drawOver(size_t i) override {
        fill(overArea(i), overColor(i));
        screen_.pixels(layer_).look(overArea(i));
    }

private:
    uint16_t pieceColor(size_t i) const { return i % 4 == 3 ? kSeeThrough : uint16_t(color_ + 2 * i); }
    uint16_t overColor(size_t i) const { return uint16_t(color_ ^ (0x20 << i)); }
    void fill(const Rect& r, uint16_t color) const {
        for (int y = r.y; y < r.bottom(); ++y) std::fill_n(block_.at(r.x, y), r.w, panelColor(color));
    }

    PixelBlock block_;
    Compositor& screen_;
    size_t layer_;
    std::vector<int> rows_{0};
    std::vector<Rect> over_;
    uint16_t color_ = 0;
};

void test_drawn_while_it_is_sent() {
    HelperThread thread;
    std::mt19937 rnd(5);
    const Viewport shape(466, 466, true);
    for (const bool helped : {false, true}) {
        for (uint8_t rotation = 0; rotation < 4; ++rotation) {
            FakePanel panel(466, 466), reference(466, 466);
            Pattern background;
            Widget a(Rect{20, 30, 200, 300}, rotation, panel), b(Rect{150, 100, 260, 190}, rotation, panel);
            Widget a2 = a, b2 = b;
            a2.block.px = a2.px.data();
            b2.block.px = b2.px.data();
            const auto setUp = [&](Compositor& c, FakePanel& out, Widget& one, Widget& two) {
                c.begin(out, shape, rotation, background, kSeeThrough);
                c.addLayer(one.block);
                c.addLayer(two.block);
                c.addLight(LightShape::disc(233, 20, 12), 0xF800);
                c.setLight(0, true);
            };
            Compositor c;
            if (helped) c.shareWith(&thread);
            setUp(c, panel, a, b);
            c.flush();
            Later one(a, c, 0), two(b, c, 1);
            for (int turn = 0; turn < 25; ++turn) {
                const bool all = turn % 3 == 0;
                if (all) {
                    ++background.step;  // as a GIF's frame
                    c.changedAll();
                }
                Compositor whole;
                setUp(whole, reference, a2, b2);
                for (int i = 0; i < 2; ++i) {
                    if (rnd() % 3 == 0) continue;
                    Widget& w = i == 0 ? a : b;
                    Later& later = i == 0 ? one : two;
                    later.next(rnd);
                    c.changed(w.area);
                    Later twin = later;
                    twin.drawIn(i == 0 ? a2.block : b2.block);
                    twin.now();
                }
                panel.sent = 0;
                c.flush();
                if (all) TEST_ASSERT_LESS_OR_EQUAL(466u * 466, panel.sent);
                whole.changedLayer(0, a2.area);
                whole.changedLayer(1, b2.area);
                whole.flush();
                for (int y = 0; y < 466; ++y) {
                    for (int x = 0; x < 466; ++x) {
                        if (std::hypot(x + 0.5 - 233, y + 0.5 - 233) > 233) continue;
                        if (panel.colorAt(x, y, rotation) != reference.colorAt(x, y, rotation)) TEST_FAIL_MESSAGE("differs");
                    }
                }
            }
        }
    }
}

void test_sends_only_what_changed() {
    const Viewport vp(466, 466, true);
    FakePanel panel(466, 466);
    const Pattern background;
    Widget value(Rect{100, 200, 60, 40}, 3, panel);
    Compositor c;
    c.begin(panel, vp, 3, background, kSeeThrough);
    c.addLayer(value.block);
    c.flush();
    TEST_ASSERT_LESS_THAN(466u * 466 * 84 / 100, panel.sent);  // the corners are not there
    TEST_ASSERT_GREATER_THAN(466u * 466 * 78 / 100, panel.sent);
    TEST_ASSERT_EQUAL_HEX16(0x1234, panelColor(panelColor(panel.shown[0])));

    panel.sent = 0;
    c.flush();
    TEST_ASSERT_EQUAL(0, panel.sent);
    c.changed(Rect{});
    c.changed(Rect{480, 10, 20, 20});  // off the screen
    c.flush();
    TEST_ASSERT_EQUAL(0, panel.sent);
    value.fill(kWhite);
    c.changedLayer(0, Rect{101, 201, 9, 9});  // odd: sent with even edges
    c.flush();
    TEST_ASSERT_EQUAL(100, panel.sent);
    TEST_ASSERT_EQUAL_HEX16(kWhite, panel.colorAt(101, 201, 3));
    TEST_ASSERT_TRUE(kWhite != panel.colorAt(130, 220, 3));  // nobody said so
    c.showBackground();  // as it was
    c.flush();
    TEST_ASSERT_EQUAL(100, panel.sent);
}

// Every strip costs time of its own: areas share one when that is cheaper, and the screen
// takes as few as fit.
void test_shares_strips() {
    const Viewport vp(466, 466, true);
    FakePanel panel(466, 466, 466 * 16);
    const Pattern background;
    Compositor c;
    const auto send = [&](const std::vector<Rect>& areas) {
        panel.sent = panel.strips = 0;
        for (const Rect& r : areas) c.changed(r);
        c.flush();
    };
    c.begin(panel, vp, 0, background, kSeeThrough);
    send({});
    TEST_ASSERT_LESS_OR_EQUAL(28, panel.strips);
    send({Rect{200, 100, 40, 180}});  // narrow and high: one strip of 180 rows
    TEST_ASSERT_EQUAL(1, panel.strips);
    TEST_ASSERT_EQUAL(40u * 180, panel.sent);
    send({Rect{200, 104, 20, 20}, Rect{226, 110, 20, 20}});  // neighbours
    TEST_ASSERT_EQUAL(1, panel.strips);
    send({Rect{60, 200, 20, 60}, Rect{380, 200, 20, 60}});  // at both sides
    TEST_ASSERT_EQUAL(2, panel.strips);
    TEST_ASSERT_EQUAL(2u * 20 * 60, panel.sent);
    send({Rect{100, 200, 80, 40}, Rect{100, 200, 80, 40}, Rect{110, 210, 20, 20}});  // twice the same
    TEST_ASSERT_EQUAL(80u * 40, panel.sent);
    // Along a slanted line: little more than the squares on it.
    std::vector<Rect> line;
    for (int16_t i = 0; i < 12; ++i) line.push_back(Rect{int16_t(100 + i * 20), int16_t(100 + i * 20), 24, 24});
    send(line);
    TEST_ASSERT_LESS_THAN(264u * 264 / 2, panel.sent);
    TEST_ASSERT_LESS_OR_EQUAL(6, panel.strips);
}

// What a SparseBlock skips is nothing that can be seen: the same as laying all of it.
void test_sparse_block() {
    std::mt19937 rnd(11);
    const auto pick = [&](int n) { return int(rnd() % unsigned(n)); };
    for (const int16_t w : {1, 16, 17, 160, 512, 513, 1100}) {
        const Rect area{7, 3, w, 12};
        std::vector<uint16_t> px(size_t(w) * area.h, kSeeThrough);
        const PixelBlock block{px.data(), area};
        SparseBlock sparse(block, kSeeThrough);
        for (int turn = 0; turn < 60; ++turn) {
            const Rect part = intersection(Rect{int16_t(area.x + pick(w)), int16_t(area.y + pick(12)), int16_t(1 + pick(60)),
                                                int16_t(1 + pick(5))},
                                           area);
            const uint16_t color = pick(2) ? uint16_t(0x100 + turn) : kSeeThrough;  // drawn, or cleared again
            if (turn % 5 == 4) {
                sparse.clear(part);
                for (int y = part.y; y < part.bottom(); ++y) TEST_ASSERT_TRUE(std::all_of(block.at(part.x, y), block.at(part.x, y) + part.w, [](uint16_t c) { return c == kSeeThrough; }));
            } else if (turn % 2) {
                for (int y = part.y; y < part.bottom(); ++y) std::fill_n(block.at(part.x, y), part.w, color);
                sparse.look(part);
            } else {
                std::vector<uint16_t> row(size_t(part.w), color);
                for (int y = part.y; y < part.bottom(); ++y) {
                    sparse.putRow(y, part.x, part.right(), row.data() - part.x, false);
                    TEST_ASSERT_TRUE(std::equal(row.begin(), row.end(), block.at(part.x, y)));
                }
            }
            const Rect strip{int16_t(pick(20)), int16_t(pick(8)), int16_t(1 + pick(1200)), 6};
            std::vector<uint16_t> want(size_t(strip.w) * strip.h, 0x5A5A), got = want;
            layPixels(PixelBlock{want.data(), strip}, block, kSeeThrough);
            sparse.layOver(PixelBlock{got.data(), strip});
            TEST_ASSERT_TRUE(want == got);
        }
    }
}

void test_enlarged_picture() {
    std::vector<uint8_t> picture(7 * 5);
    for (size_t i = 0; i < picture.size(); ++i) picture[i] = uint8_t(i);
    std::vector<uint16_t> palette(picture.size());
    for (size_t i = 0; i < palette.size(); ++i) palette[i] = uint16_t(100 + i);
    for (const int16_t scale : {1, 2, 3, 4}) {
        for (const int16_t x : {-5, 0, 3}) {
            const EnlargedPicture p{picture.data(), palette.data(), 7, 5, x, int16_t(x + 1), scale};
            for (const Rect& area : {Rect{0, 0, 30, 30}, Rect{4, 2, 6, 9}, Rect{1, 7, 13, 1}}) {
                std::vector<uint16_t> out(size_t(area.w) * area.h, 1);
                const PixelBlock dst{out.data(), area};
                enlargePixels(dst, p);
                for (int py = area.y; py < area.bottom(); ++py) {
                    for (int px = area.x; px < area.right(); ++px) {
                        const bool in = px >= p.x && py >= p.y && px < p.x + 7 * scale && py < p.y + 5 * scale;
                        const int want = in ? 100 + (py - p.y) / scale * 7 + (px - p.x) / scale : 1;
                        TEST_ASSERT_EQUAL(want, *dst.at(px, py));
                    }
                }
            }
        }
    }
}

void test_mapped_picture() {
    const uint16_t picture[] = {1, 2, 3, 4, 0, 6};  // 3 x 2; 0 is see-through
    std::vector<uint16_t> out(10 * 10, 9);
    const PixelBlock dst{out.data(), Rect{0, 0, 10, 10}};
    // Twice as large and mirrored, its right edge at x = 2 and its top at y = 4.
    PixelMap map;
    map.u = 3 - (0.5f - 2) / 2;
    map.uRight = -0.5f;
    map.v = (0.5f - 4) / 2;
    map.vDown = 0.5f;
    layMappedPixels(dst, dst.area, picture, 3, 2, map, 0);
    const int rows[2][6] = {{3, 3, 2, 2, 1, 1}, {6, 6, 9, 9, 4, 4}};
    for (int y = 0; y < 10; ++y) {
        for (int x = 0; x < 10; ++x) {
            const bool in = y >= 4 && y < 8 && x >= 2 && x < 8;
            TEST_ASSERT_EQUAL(in ? rows[(y - 4) / 2][x - 2] : 9, *dst.at(x, y));
        }
    }
}

void test_disc() {
    std::vector<uint16_t> out(40 * 40, 0);
    const PixelBlock all{out.data(), Rect{0, 0, 40, 40}};
    discPixels(all, 20.5f, 18.5f, 12.5f, 5);
    for (int y = 0; y < 40; ++y) {
        for (int x = 0; x < 40; ++x) TEST_ASSERT_EQUAL(std::hypot(x - 20, y - 18) <= 12.5, *all.at(x, y) == 5);
    }
    // Strip by strip: the same.
    std::vector<uint16_t> strips(40 * 40, 0);
    for (int16_t y = 0; y < 40; y = int16_t(y + 6)) {
        discPixels(PixelBlock{strips.data() + y * 40, Rect{0, y, 40, int16_t(std::min(6, 40 - y))}}, 20.5f, 18.5f, 12.5f, 5);
    }
    TEST_ASSERT_TRUE(out == strips);
}

void test_animation_keeps_its_pace() {
    constexpr uint32_t kLoopMs = 33;
    for (const uint32_t start : {0u, 4294960000u}) {  // the second one wraps around
        for (const uint16_t frameMs : {20, 33, 40, 100, 1000}) {
            AnimClock clock;
            clock.start(start, frameMs);
            uint32_t frames = 0, most = 0;
            for (uint32_t i = 1; i <= 600; ++i) {
                const uint32_t jitter = i % 5;  // the loop is up to 4 ms late now and then
                const uint32_t n = clock.advance(start + i * kLoopMs + jitter, kLoopMs / 2);
                frames += n;
                most = std::max(most, n);
            }
            TEST_ASSERT_INT_WITHIN(1, 600 * kLoopMs / frameMs, frames);
            TEST_ASSERT_LESS_OR_EQUAL(frameMs < kLoopMs ? 2 : 1, most);  // none skipped without need
        }
    }
    AnimClock clock;
    clock.start(0, 100);
    TEST_ASSERT_EQUAL(0, clock.advance(80, 16));
    TEST_ASSERT_EQUAL(1, clock.advance(90, 16));   // the update nearest to 100
    TEST_ASSERT_EQUAL(0, clock.advance(120, 16));
    TEST_ASSERT_EQUAL(4, clock.advance(520, 16));  // held up: the frames in between are skipped
    TEST_ASSERT_EQUAL(0, clock.advance(560, 16));
    clock.hold(5000);                              // stood still: no catching up
    TEST_ASSERT_EQUAL(0, clock.advance(5050, 16));
    TEST_ASSERT_EQUAL(1, clock.advance(5100, 16));
}

// The veils of a layer: each pixel in their ink shows their colour over what lies there, for their
// share, in whatever parts it is sent; also after another share or colour.
void test_veils() {
    constexpr uint16_t kPlate = 0x0841, kTrack = 0x0861, kBlue = 0x001F;
    std::mt19937 rnd(5);
    const auto pick = [&](int n) { return int(rnd() % unsigned(n)); };
    const Viewport vp(466, 466, true);
    for (uint8_t rotation = 0; rotation < 4; ++rotation) {
        FakePanel panel(466, 466);
        const Pattern background;
        Widget a(Rect{34, 60, 391, 240}, rotation, panel);
        Compositor c;
        c.begin(panel, vp, rotation, background, kSeeThrough);
        Veil veils[kVeils] = {{kPlate, kBlue, 32}, {kTrack, 0xF800, 14}};
        c.addLayer(a.block, veils);
        const auto draw = [&](const Rect& part, uint16_t color) {
            const Rect on = intersection(rotateToPanel(part, rotation, 466, 466), a.block.area);
            for (int y = on.y; y < on.bottom(); ++y) std::fill_n(a.block.at(on.x, y), on.w, panelColor(color));
            c.changedLayer(0, part);
        };
        draw(a.area, kPlate);
        for (int turn = 0; turn < 25; ++turn) {
            const uint16_t inks[] = {veils[0].ink, veils[1].ink, kSeeThrough, 0x8123};
            for (int i = 0; i < 4; ++i) {
                draw(Rect{int16_t(34 + pick(360)), int16_t(60 + pick(220)), int16_t(1 + pick(120)), int16_t(1 + pick(40))}, inks[pick(4)]);
            }
            if (turn % 4 == 3) {
                Veil& v = veils[pick(2)];
                v.share = uint8_t(pick(5) * 8);
                v.color = uint16_t(rnd());
                if (pick(3) == 0) {  // another ink: the pixels in it are drawn again
                    const uint16_t ink = uint16_t(v.ink ^ 0x0800);
                    for (uint16_t& px : a.px) px = px == panelColor(v.ink) ? panelColor(ink) : px;
                    v.ink = ink;
                }
                c.setVeil(0, size_t(&v - veils), v);
                c.changedLayer(0, a.area);
            }
            c.flush();
            for (int y = a.area.y; y < a.area.bottom(); ++y) {
                for (int x = a.area.x; x < a.area.right(); ++x) {
                    if (std::hypot(x + 0.5 - 233, y + 0.5 - 233) > 231) continue;
                    int16_t px, py;
                    rotatePointToPanel(int16_t(x), int16_t(y), rotation, 466, 466, px, py);
                    const uint16_t ink = panelColor(*a.block.at(px, py)), under = Pattern::colorAt(px, py, 0);
                    uint16_t want = ink == kSeeThrough ? under : ink;
                    for (const Veil& v : veils) {
                        if (ink == v.ink) want = blendColor(under, v.color, v.share);
                    }
                    if (want != panel.colorAt(x, y, rotation)) TEST_ASSERT_EQUAL_HEX16(want, panel.colorAt(x, y, rotation));
                }
            }
        }
        panel.sent = 0;
        c.setVeil(0, 0, veils[0]);  // as it is
        c.flush();
        TEST_ASSERT_EQUAL(0, panel.sent);
    }
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, blendColor(0x0000, 0xFFFF, 32));
    TEST_ASSERT_EQUAL_HEX16(0x1234, blendColor(0x1234, 0xFFFF, 0));
    TEST_ASSERT_EQUAL_HEX16(0x8410, blendColor(0x0000, 0xFFFF, 16));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_lights_stay_on_top);
    RUN_TEST(test_ring_pieces);
    RUN_TEST(test_solid_ring);
    RUN_TEST(test_a_light_changes_colour);
    RUN_TEST(test_box_light);
    RUN_TEST(test_parts_give_the_same_as_the_whole);
    RUN_TEST(test_drawn_while_it_is_sent);
    RUN_TEST(test_sends_only_what_changed);
    RUN_TEST(test_shares_strips);
    RUN_TEST(test_sparse_block);
    RUN_TEST(test_veils);
    RUN_TEST(test_enlarged_picture);
    RUN_TEST(test_mapped_picture);
    RUN_TEST(test_disc);
    RUN_TEST(test_animation_keeps_its_pace);
    return UNITY_END();
}
