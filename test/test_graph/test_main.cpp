// Native tests for the graphs (graph.h, graph_log.h, graph_line.h): what they remember, their scale, the
// same places and shapes as the web page (test/fixtures/panels.json), and that a graph that moved up looks
// the same as one that was drawn whole.

#include <ArduinoJson.h>
#include <unity.h>

#include <cmath>
#include <random>
#include <string>
#include <vector>

#include <dashcore/graph.h>
#include <dashcore/screen_config.h>

#include "../support/picture.h"
#include "../support/repo_file.h"
#include "../support/shapes.h"

using namespace dash;
using testsupport::Blocks;
using testsupport::Picture;
using testsupport::expectNear;
using testsupport::expectShapes;
using testsupport::hexOf;
using testsupport::lookOf;

void setUp() {}
void tearDown() {}

namespace {

ValueReading fresh(float v) {
    ValueReading r;
    r.state = ValueState::Fresh;
    r.value = v;
    return r;
}
const ValueReading kGone{};

struct Log {
    Log(size_t columns, uint32_t spanMs) : memory(columns) { log.begin(memory.data(), columns, spanMs); }
    std::vector<GraphColumn> memory;
    GraphLog log;
};

// A graph in a picture, with its log.
struct Drawn {
    Drawn(const Rect& area, uint8_t rotation, const GraphOptions& o, float from = 0, float to = 100) : picture(area, rotation), place(graphPlace(area.w, area.h, o, defaultLook(GaugeDesign::Graph))), log(place.columns, uint32_t(o.seconds) * 1000), options(o) {
        text.to = &picture;
        display.label = "AFR";
        display.decimals = 1;
        display.sample = "88.8";
        display.scale = GaugeScale{from, to};
        TEST_ASSERT_TRUE(place.valid());
        edges.resize(GraphLine::edges(place.plot));
        TEST_ASSERT_TRUE(graph.configure(place, defaultLook(GaugeDesign::Graph), Theme{}, o, display, ValueGradient{}, edges.data()));
        inks.nothing = 0x0001;
        inks.face = toRgb565(graph.face().color);
    }
    void add(const ValueReading& v, uint32_t ms) {
        now.value.number = v;
        log.log.add(v, ms);
    }
    const std::vector<Rect>& draw() {
        if (graph.update(now, log.log, Behind{}) || !begun) {
            std::vector<GaugeShape> shapes;
            graph.dial(shapes);
            if (!begun) scene.begin(picture.canvas, inks, &graph.line());
            scene.setDial(shapes);
            begun = true;
        }
        std::vector<GaugeShape> shapes;
        std::vector<PlacedText> texts;
        graph.moving(shapes);
        graph.texts(text, texts);
        return scene.draw(shapes, texts, text);
    }

    Picture picture;
    Blocks text;
    GraphPlace place;
    Log log;
    GraphOptions options;
    ValueDisplay display;
    std::vector<GraphLine::Edge> edges;
    Graph graph;
    Graph::Reading now;
    PlateInks inks;
    PlateScene scene;
    bool begun = false;
};

size_t pixelsIn(const std::vector<Rect>& parts) {
    size_t n = 0;
    for (const Rect& r : parts) n += size_t(r.w) * r.h;
    return n;
}

}  // namespace

// ---- what it remembers -----------------------------------------------------------------------------

void test_a_short_peak_stays() {
    Log l(10, 1000);  // 100 ms each
    uint32_t ms = 500;
    for (int i = 0; i <= 100; ++i, ms += 10) l.log.add(fresh(i == 57 ? 9.0f : (i == 58 ? -3.0f : 1.0f)), ms);
    TEST_ASSERT_EQUAL_FLOAT(1, l.log.column(0).low);
    TEST_ASSERT_EQUAL_FLOAT(-3, l.log.column(5).low);
    TEST_ASSERT_EQUAL_FLOAT(9, l.log.column(5).high);
    TEST_ASSERT_EQUAL_FLOAT(1, l.log.column(6).high);
    float low, high;
    TEST_ASSERT_TRUE(l.log.range(low, high));
    TEST_ASSERT_EQUAL_FLOAT(-3, low);
    TEST_ASSERT_EQUAL_FLOAT(9, high);
    // And goes when its time is over.
    for (int i = 0; i < 70; ++i, ms += 10) l.log.add(fresh(1), ms);
    TEST_ASSERT_TRUE(l.log.range(low, high));
    TEST_ASSERT_EQUAL_FLOAT(1, high);
}

void test_moves_up_once_per_column() {
    Log l(50, 10000);  // 200 ms each
    int moved = 0;
    uint32_t ms = UINT32_MAX - 5000;  // through the end of the clock
    l.log.add(fresh(1), ms);
    for (int i = 0; i < 600; ++i) moved += l.log.add(fresh(1), ms += 33);
    TEST_ASSERT_EQUAL(600 * 33 / 200, moved);
    for (size_t i = 0; i < 50; ++i) TEST_ASSERT_FALSE(l.log.column(i).empty());
}

void test_no_data_is_a_gap() {
    Log l(20, 2000);  // 100 ms each
    uint32_t ms = 0;
    const auto run = [&](const ValueReading& v, int times) {
        for (int i = 0; i < times; ++i) l.log.add(v, ms += 20);
    };
    run(fresh(5), 50);
    run(kGone, 26);
    run(fresh(NAN), 4);
    run(fresh(6), 25);
    size_t gap = 0;
    for (size_t i = 0; i < 20; ++i) gap += l.log.column(i).empty();
    TEST_ASSERT_INT_WITHIN(1, 5, int(gap));
    TEST_ASSERT_EQUAL_FLOAT(5, l.log.column(0).high);
    TEST_ASSERT_EQUAL_FLOAT(6, l.log.column(19).low);
    // Nobody looked for a while: that is a gap too, however long it was.
    l.log.add(fresh(7), ms += 1000);
    TEST_ASSERT_TRUE(l.log.column(18).empty());
    TEST_ASSERT_FALSE(l.log.column(8).empty());
    l.log.add(fresh(7), ms += 4000000);
    float low, high;
    TEST_ASSERT_FALSE(l.log.range(low, high));
    // A slow update skips columns, but not the line.
    run(fresh(7), 200);
    l.log.add(fresh(7), ms += 350);
    for (size_t i = 0; i < 20; ++i) TEST_ASSERT_FALSE(l.log.column(i).empty());
    l.log.clear();
    TEST_ASSERT_FALSE(l.log.range(low, high));
}

void test_the_scale_stays_while_it_fits() {
    GaugeScale s = graphScale(12, 15, 1);
    TEST_ASSERT_TRUE(s.min <= 12 && s.max >= 15);
    GaugeScale same = keepGraphScale(s, 12.5f, 14.5f, 1);
    TEST_ASSERT_EQUAL_FLOAT(s.min, same.min);
    TEST_ASSERT_EQUAL_FLOAT(s.max, same.max);
    const GaugeScale more = keepGraphScale(s, 12, 18, 1);
    TEST_ASSERT_TRUE(more.max >= 18);
    const GaugeScale less = keepGraphScale(more, 14.6f, 14.8f, 1);
    TEST_ASSERT_TRUE(less.max - less.min < (more.max - more.min) / 2);
    TEST_ASSERT_TRUE(less.max - less.min >= 1);
}

// ---- the same as the web page ------------------------------------------------------------------------

void test_matches_the_web() {
    JsonDocument doc;
    TEST_ASSERT_FALSE(deserializeJson(doc, testsupport::readRepoFile("test/fixtures/panels.json")));
    for (JsonObjectConst c : doc["scales"].as<JsonArrayConst>()) {
        const GaugeScale s = graphScale(c["low"], c["high"], c["least"]);
        TEST_ASSERT_FLOAT_WITHIN(std::fabs(s.min) * 1e-5f + 1e-3f, c["min"].as<float>(), s.min);
        TEST_ASSERT_FLOAT_WITHIN(std::fabs(s.max) * 1e-5f + 1e-3f, c["max"].as<float>(), s.max);
    }
    Theme theme;
    size_t n = 0;
    for (JsonObjectConst c : doc["graphs"].as<JsonArrayConst>()) {
        const GaugeLook look = lookOf(c["look"], GaugeDesign::Graph);
        GraphOptions o;
        o.seconds = c["seconds"];
        o.wide = c["wide"];
        const GraphPlace g = graphPlace(c["w"], c["h"], o, look);
        const LookColors colors = lookColors(look, theme);
        const std::string where = "graph " + std::to_string(n++);
        TEST_ASSERT_TRUE(g.valid());
        TEST_ASSERT_EQUAL_MESSAGE(c["columns"].as<int>(), g.columns, where.c_str());
        TEST_ASSERT_EQUAL_MESSAGE(c["columnPx"].as<int>(), g.columnPx, where.c_str());
        TEST_ASSERT_EQUAL_MESSAGE(c["plot"]["x"].as<int>(), g.plot.x, where.c_str());
        TEST_ASSERT_EQUAL_MESSAGE(c["plot"]["y"].as<int>(), g.plot.y, where.c_str());
        TEST_ASSERT_EQUAL_MESSAGE(c["plot"]["w"].as<int>(), g.plot.w, where.c_str());
        TEST_ASSERT_EQUAL_MESSAGE(c["plot"]["h"].as<int>(), g.plot.h, where.c_str());
        expectNear(c, "half", g.half, where);
        for (const auto& t : {std::pair<const char*, const GaugeText&>{"number", g.number}, {"label", g.label}}) {
            JsonObjectConst want = c[t.first];
            expectNear(want, "x", t.second.x, where + t.first);
            expectNear(want, "baseline", t.second.baseline, where + t.first);
            expectNear(want, "size", t.second.size, where + t.first);
            expectNear(want, "room", t.second.room, where + t.first);
            TEST_ASSERT_EQUAL_STRING(want["color"] | "", lookRoleName(t.second.color));
        }
        std::vector<GaugeShape> shapes;
        graphDial(g, colors, shapes);
        expectShapes(c["dial"], shapes, where + " plate");
        graphHelp(g, colors, 0.4f, shapes);
        expectShapes(c["help"], shapes, where + " dashes");
        graphHelp(g, colors, 1.2f, shapes);
        TEST_ASSERT_TRUE(shapes.empty());
    }
    TEST_ASSERT_EQUAL(18, n);
}

// ---- the picture ---------------------------------------------------------------------------------------

void test_moving_up_gives_the_whole_picture() {
    std::mt19937 rnd(5);
    const auto random = [&] { return float(rnd() % 1000) / 1000 - 0.5f; };
    for (const bool wide : {false, true}) {
        const Rect area = wide ? Rect{14, 150, 430, 140} : Rect{40, 60, 220, 240};
        for (uint8_t rotation = 0; rotation < 4; ++rotation) {
            GraphOptions o;
            o.seconds = 10;
            o.wide = wide;
            if (rotation == 2) o.helpAt = 55;
            Drawn d(area, rotation, o);
            float v = 50;
            uint32_t ms = 100;
            for (int step = 0; step < 240; ++step) {
                v += random() * (step % 40 == 39 ? 80 : 3);
                const bool gap = step % 60 > 52;
                d.add(gap ? kGone : fresh(v), ms += 47);
                if (rotation == 1) d.now.help = fresh(50 + float(step % 7));
                d.draw();
                if (step % 6 != 5) continue;
                Picture whole(area, rotation);
                Blocks text;
                text.to = &whole;
                std::vector<GaugeShape> shapes;
                std::vector<PlacedText> texts;
                PlateScene scene;
                GraphLine line;
                std::vector<GraphLine::Edge> edges(d.edges.size());
                line.configure(d.place.plot, d.place.columnPx, d.place.half, edges.data());
                line.setColor(toRgb565(0xF0997B));
                const float high = d.graph.scale().max - d.graph.scale().min;
                line.set(d.log.log, 1 / high, -d.graph.scale().min / high);
                d.graph.dial(shapes);
                scene.begin(whole.canvas, d.inks, &line);
                scene.setDial(shapes);
                d.graph.moving(shapes);
                d.graph.texts(text, texts);
                scene.draw(shapes, texts, text);
                TEST_ASSERT_TRUE_MESSAGE(whole.px == d.picture.px, ("step " + std::to_string(step) + " turned " + std::to_string(rotation)).c_str());
            }
        }
    }
}

// The same on a screen that is turned, to the pixel.
void test_turned_the_same() {
    GraphOptions o;
    o.seconds = 10;
    const auto fill = [](Drawn& d) {
        for (int i = 0; i < 400; ++i) d.add(fresh(50 + 30 * std::sin(float(i) * 0.09f) + (i == 300 ? 40 : 0)), uint32_t(i * 33));
        d.draw();
    };
    const Rect area{60, 40, 240, 240};
    Drawn up(area, 0, o);
    fill(up);
    for (uint8_t rotation = 1; rotation < 4; ++rotation) {
        Drawn d(area, rotation, o);
        fill(d);
        const Rect& plot = d.place.plot;
        for (int y = plot.y; y < plot.bottom(); ++y) {
            for (int x = plot.x; x < plot.right(); ++x) TEST_ASSERT_EQUAL_HEX16(up.picture.at(x, y), d.picture.at(x, y));
        }
    }
}

// The line is where the value is, as thick as it should be, and a peak reaches its height.
void test_the_line_is_in_its_place() {
    GraphOptions o;
    o.seconds = 10;
    o.min = 0;
    o.max = 100;
    Drawn d(Rect{0, 0, 300, 300}, 0, o);
    const Rect& plot = d.place.plot;
    uint32_t ms = 0;
    for (int i = 0; i < 500; ++i) d.add(fresh(i == 350 ? 90.0f : 25.0f), ms += 33);
    d.draw();
    const uint16_t line = toRgb565(0xF0997B);
    const float level = float(plot.y) + 0.75f * float(plot.h);
    const int x = plot.x + 5;
    TEST_ASSERT_EQUAL_HEX16(line, d.picture.at(x, int(level)));
    TEST_ASSERT_EQUAL_HEX16(line, d.picture.at(x, int(level - d.place.half + 1)));
    TEST_ASSERT_NOT_EQUAL(line, d.picture.at(x, int(level - d.place.half - 2)));
    TEST_ASSERT_NOT_EQUAL(line, d.picture.at(x, int(level + d.place.half + 2)));
    int highest = plot.bottom();
    for (int px = plot.x; px < plot.right(); ++px) {
        for (int y = plot.y; y < highest; ++y) {
            if (d.picture.at(px, y) == line) highest = y;
        }
    }
    TEST_ASSERT_INT_WITHIN(2, int(float(plot.y) + 0.10f * float(plot.h) - d.place.half), highest);
}

void test_a_gap_is_empty() {
    GraphOptions o;
    o.seconds = 10;
    o.min = 0;
    o.max = 100;
    Drawn d(Rect{0, 0, 300, 300}, 0, o);
    const Rect& plot = d.place.plot;
    uint32_t ms = 0;
    for (int i = 0; i < 400; ++i) d.add(i >= 330 && i < 345 ? kGone : fresh(50), ms += 33);
    d.draw();
    const int y = plot.y + plot.h / 2;
    int gap = 0;
    for (int x = plot.x; x < plot.right(); ++x) gap += d.picture.at(x, y) == toRgb565(d.graph.face().color);
    const float want = 15 * 33 / 10000.0f * float(plot.w);
    TEST_ASSERT_FLOAT_WITHIN(2.0f * float(d.place.columnPx) + 1, want, float(gap));
}

// Nothing is drawn until a column is full, and a line that is level stays as it is.
void test_only_what_changed() {
    GraphOptions o;
    o.seconds = 30;
    Drawn d(Rect{2, 2, 462, 462}, 0, o);
    uint32_t ms = 0;
    for (int i = 0; i < 1000; ++i) d.add(fresh(50), ms += 33);
    d.draw();
    size_t level = 0, waves = 0, times = 0;
    for (int i = 0; i < 300; ++i) {
        d.add(fresh(50), ms += 33);
        level += pixelsIn(d.draw());
    }
    TEST_ASSERT_EQUAL(0, level);
    size_t worst = 0;
    for (int i = 0; i < 1300; ++i) {
        const float t = float(i) * 0.033f;
        d.add(fresh(50 + 20 * std::sin(t) + 8 * std::sin(t * 3.7f)), ms += 33);
        const size_t n = pixelsIn(d.draw());
        if (i < 1000) continue;
        waves += n;
        worst = std::max(worst, n);
        times += n > 0;
    }
    TEST_MESSAGE((std::to_string(waves / 300) + " pixels for each update, at most " + std::to_string(worst)).c_str());
    TEST_ASSERT_LESS_THAN(30000, waves / 300);
}

void test_what_it_says() {
    GraphOptions o;
    o.seconds = 20;
    Drawn d(Rect{0, 0, 300, 300}, 0, o);
    d.add(fresh(12.84f), 10);
    d.draw();
    std::vector<PlacedText> t;
    d.graph.texts(d.text, t);
    TEST_ASSERT_EQUAL(2, t.size());
    TEST_ASSERT_EQUAL_STRING("12.8", t[0].text.c_str());
    TEST_ASSERT_EQUAL_STRING("AFR, 20 s", t[1].text.c_str());
    d.now.value.number = kGone;
    d.draw();
    d.graph.texts(d.text, t);
    TEST_ASSERT_EQUAL_STRING("--", t[0].text.c_str());
}

// ---- display.json --------------------------------------------------------------------------------------

void test_the_item() {
    std::string json = R"({"schema":1,"pages":[{"layout":"custom","custom":{"mode":"free","w":466,"h":466,"items":[
        {"type":"graph","key":"768:AFR","x":10,"y":12,"w":300,"h":100,"seconds":5,"wide":true,"min":10,"max":20,"helpKey":"768:Target","look":{"band":"thick"}},
        {"type":"graph","x":0,"y":0,"w":200,"h":200},
        {"type":"graph","key":"rpm","x":0,"y":0,"w":200,"h":200,"min":9,"max":3,"helpAt":4000})";
    for (int i = 0; i < 4; ++i) json += R"(,{"type":"graph","key":"clt","x":0,"y":0,"w":200,"h":200})";
    json += "]}}]}";
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string error;
    TEST_ASSERT_TRUE_MESSAGE(parseScreenConfig(json.data(), json.size(), cfg, warnings, error), error.c_str());
    TEST_ASSERT_EQUAL(kMaxCustomGraphs, cfg.pages[0].custom.items.size());
    const CustomItem& a = cfg.pages[0].custom.items[0];
    TEST_ASSERT_EQUAL(10, a.graph.seconds);
    TEST_ASSERT_TRUE(a.graph.wide);
    TEST_ASSERT_EQUAL_FLOAT(20, a.graph.max);
    TEST_ASSERT_TRUE(std::isnan(a.graph.helpAt));
    TEST_ASSERT_TRUE(a.look.band == GaugeThickness::Thick);
    const CustomItem& b = cfg.pages[0].custom.items[1];
    TEST_ASSERT_EQUAL_STRING("rpm", b.key.c_str());
    TEST_ASSERT_TRUE(std::isnan(b.graph.min));  // upside down: none
    TEST_ASSERT_EQUAL_FLOAT(4000, b.graph.helpAt);

    // Both values are read from the bus, also when neither is in the value list.
    bool value = false, help = false;
    for (const ValueSource& s : cfg.sources()) {
        value = value || s.key() == "768:AFR";
        help = help || s.key() == "768:Target";
    }
    TEST_ASSERT_TRUE(value && help);

    const std::string out = serializeScreenConfig(cfg);
    ScreenConfig again;
    warnings.clear();
    TEST_ASSERT_TRUE(parseScreenConfig(out.data(), out.size(), again, warnings, error));
    TEST_ASSERT_TRUE(again.pages[0].custom.items == cfg.pages[0].custom.items);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_a_short_peak_stays);
    RUN_TEST(test_moves_up_once_per_column);
    RUN_TEST(test_no_data_is_a_gap);
    RUN_TEST(test_the_scale_stays_while_it_fits);
    RUN_TEST(test_matches_the_web);
    RUN_TEST(test_moving_up_gives_the_whole_picture);
    RUN_TEST(test_turned_the_same);
    RUN_TEST(test_the_line_is_in_its_place);
    RUN_TEST(test_a_gap_is_empty);
    RUN_TEST(test_only_what_changed);
    RUN_TEST(test_what_it_says);
    RUN_TEST(test_the_item);
    return UNITY_END();
}
