// Native tests for the correction map (correction_map.h, map_file.h, map_panel.h): it collects the same as the
// web page does from the same drives (test/fixtures/correction_map.json), what counts and what does not, its
// file, its settings in display.json, and that what is drawn piece by piece is what drawing all of it gives.

#include <ArduinoJson.h>
#include <unity.h>

#include <cmath>
#include <random>
#include <string>
#include <vector>

#include <dashcore/byte_code.h>
#include <dashcore/correction_map.h>
#include <dashcore/map_file.h>
#include <dashcore/map_panel.h>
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

JsonDocument& fixture() {
    static JsonDocument doc;
    if (doc.isNull()) {
        const std::string text = testsupport::readRepoFile("test/fixtures/correction_map.json");
        TEST_ASSERT_TRUE(deserializeJson(doc, text) == DeserializationError::Ok);
    }
    return doc;
}

// A screen with one page of your own that has these items.
ScreenConfig screenWith(const std::string& items, std::vector<std::string>& warnings) {
    const std::string json = R"({"schema":1,"pages":[{"layout":"custom","custom":{"mode":"free","w":466,"h":466,"items":[)" + items + "]}}]}";
    ScreenConfig cfg;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parseScreenConfig(json.data(), json.size(), cfg, warnings, err), err.c_str());
    return cfg;
}

std::shared_ptr<const MapOptions> optionsOf(JsonObjectConst o) {
    std::string text;
    serializeJson(o, text);
    text = R"({"type":"map","x":0,"y":0,"w":462,"h":462,)" + text.substr(1);
    std::vector<std::string> warnings;
    const ScreenConfig cfg = screenWith(text, warnings);
    TEST_ASSERT_EQUAL(0, warnings.size());
    return cfg.pages[0].custom.items.at(0).map;
}

MixtureUnit unitOf(const char* name) {
    const std::string s = name == nullptr ? "" : name;
    return s == "afr" ? MixtureUnit::Afr : (s == "lambda" ? MixtureUnit::Lambda : MixtureUnit::Unknown);
}

float orNan(JsonVariantConst v) { return v.is<float>() ? v.as<float>() : NAN; }

// 4 x 4 cells: the RPM and the throttle.
MapOptions small() {
    MapOptions o;
    o.measures.across.points = {1000, 2000, 3000, 4000};
    o.measures.up.points = {0, 25, 50, 100};
    o.rules.warm = false;
    return o;
}

CorrectionMap::Now at(float rpm, float tps, float afr, float target = 14.7f) {
    CorrectionMap::Now n;
    n.across = rpm;
    n.up = tps;
    n.measured = afr;
    n.target = target;
    return n;
}

uint32_t total(const CorrectionMap& m) {
    uint32_t n = 0;
    for (const auto& c : m.cells()) n += c.count;
    return n;
}

}  // namespace

// ---- the same as the web page ----------------------------------------------------------------------

void test_the_same_drives_give_the_same_map() {
    for (JsonObjectConst d : fixture()["drives"].as<JsonArrayConst>()) {
        const char* name = d["name"];
        const auto o = optionsOf(d["options"]);
        TEST_ASSERT_EQUAL_STRING_MESSAGE(d["key"], o->measures.key().c_str(), name);
        CorrectionMap map;
        map.begin(o->measures);
        map.setUnits(unitOf(d["units"]["measured"]), unitOf(d["units"]["target"]));
        int counted = 0;
        for (JsonArrayConst s : d["steps"].as<JsonArrayConst>()) {
            CorrectionMap::Now n;
            n.across = orNan(s[1]);
            n.up = orNan(s[2]);
            n.measured = orNan(s[3]);
            n.target = orNan(s[4]);
            n.trim = orNan(s[5]);
            n.warm = orNan(s[6]);
            counted += map.step(n, o->rules, s[0].as<uint32_t>());
        }
        TEST_ASSERT_EQUAL_MESSAGE(d["counted"].as<int>(), counted, name);
        TEST_ASSERT_EQUAL_MESSAGE(d["odd"].as<bool>(), map.oddCorrection(), name);
        size_t used = 0;
        for (JsonArrayConst c : d["cells"].as<JsonArrayConst>()) {
            const CorrectionMap::Cell& got = map.cells()[c[0].as<size_t>()];
            TEST_ASSERT_EQUAL_MESSAGE(c[1].as<uint32_t>(), got.count, name);
            TEST_ASSERT_TRUE_MESSAGE(c[2].as<int64_t>() == got.sum, name);
            TEST_ASSERT_EQUAL_MESSAGE(c[3].as<uint32_t>(), got.corrected, name);
            TEST_ASSERT_TRUE_MESSAGE(c[4].as<int64_t>() == got.correction, name);
            TEST_ASSERT_EQUAL_STRING_MESSAGE(c[5], mapCellText(got, MapShows::Factor, 1).c_str(), name);
            TEST_ASSERT_EQUAL_STRING_MESSAGE(c[6], mapCellText(got, MapShows::Percent, 1).c_str(), name);
            TEST_ASSERT_EQUAL_STRING_MESSAGE(c[7], mapCellText(got, MapShows::Measured, 1).c_str(), name);
        }
        for (const auto& c : map.cells()) used += c.count > 0;
        TEST_ASSERT_EQUAL_MESSAGE(d["cells"].size(), used, name);
    }
}

void test_places_and_windows_are_those_of_the_web_page() {
    JsonObjectConst p = fixture()["places"];
    std::vector<float> points;
    for (JsonVariantConst v : p["points"].as<JsonArrayConst>()) points.push_back(v);
    for (JsonArrayConst v : p["values"].as<JsonArrayConst>()) {
        bool within = false;
        TEST_ASSERT_FLOAT_WITHIN(0.001f, v[1].as<float>(), float(mapPlace(points, v[0].as<float>(), &within)));
        TEST_ASSERT_EQUAL(v[2].as<bool>(), within);
    }
    TEST_ASSERT_TRUE(std::isnan(mapPlace(points, NAN)));
    for (JsonObjectConst w : fixture()["windows"].as<JsonArrayConst>()) {
        MapWindow window;
        window.begin(w["points"], w["cells"]);
        for (JsonArrayConst step : w["way"].as<JsonArrayConst>()) {
            window.follow(step[0]);
            TEST_ASSERT_EQUAL(step[1].as<int>(), window.from());
        }
    }
    for (JsonArrayConst v : fixture()["points"].as<JsonArrayConst>()) TEST_ASSERT_EQUAL_STRING(v[1], mapPointText(v[0].as<float>()).c_str());
}

void test_a_window_does_not_go_to_and_fro() {
    std::mt19937 rnd(7);
    for (const size_t cells : {2, 4, 6, 8, 12}) {
        MapWindow w;
        w.begin(16, cells);
        for (int i = 0; i < 2000; ++i) {
            const int cell = int(rnd() % 16);
            w.follow(cell);
            const int from = w.from();
            TEST_ASSERT_TRUE(cell >= from && cell < from + w.size() && from >= 0 && from + w.size() <= 16);
            // One cell back and here again moves nothing the second time.
            for (const int next : {std::max(0, cell - 1), cell, std::min(15, cell + 1), cell}) w.follow(next);
            const int settled = w.from();
            for (int k = 0; k < 4; ++k) {
                w.follow(k % 2 ? cell : std::min(15, cell + 1));
                if (cells >= 4) TEST_ASSERT_EQUAL(settled, w.from());
            }
        }
    }
}

// ---- what counts -----------------------------------------------------------------------------------

void test_only_after_half_a_second_in_a_cell() {
    const MapOptions o = small();
    CorrectionMap m;
    m.begin(o.measures);
    uint32_t ms = 0xFFFFFF00u;  // the clock goes round
    for (int i = 0; i < 15; ++i, ms += 33) TEST_ASSERT_FALSE(m.step(at(2000, 25, 14.0f), o.rules, ms));
    ms += 33;
    TEST_ASSERT_TRUE(m.step(at(2000, 25, 14.0f), o.rules, ms));
    // Another cell and back: from the start.
    m.step(at(2600, 25, 14.0f), o.rules, ms += 33);
    for (int i = 0; i < 15; ++i) TEST_ASSERT_FALSE(m.step(at(2000, 25, 14.0f), o.rules, ms += 33));
    // A pause too.
    m.step(at(2000, 25, 14.0f), o.rules, ms += 33);
    const uint32_t before = total(m);
    TEST_ASSERT_FALSE(m.step(at(2000, 25, 14.0f), o.rules, ms += 1600));
    TEST_ASSERT_EQUAL(before, total(m));
}

void test_ten_readings_a_second() {
    const MapOptions o = small();
    for (const uint32_t every : {5u, 33u, 50u, 100u}) {
        CorrectionMap m;
        m.begin(o.measures);
        for (uint32_t ms = 0; ms < 10500; ms += every) m.step(at(2000, 25, 14.0f), o.rules, ms);
        TEST_ASSERT_UINT32_WITHIN(1, 100, m.cell(1, 1).count);
    }
}

void test_what_does_not_count() {
    MapOptions o = small();
    o.rules.stayMs = 0;
    CorrectionMap m;
    m.begin(o.measures);
    m.setUnits(MixtureUnit::Afr, MixtureUnit::Afr);
    uint32_t ms = 0;
    const auto counts = [&](const CorrectionMap::Now& n) { return m.step(n, o.rules, ms += 200); };
    TEST_ASSERT_TRUE(counts(at(1000, 0, 14.7f)));
    TEST_ASSERT_FALSE(counts(at(NAN, 0, 14.7f)));   // no fresh RPM
    TEST_ASSERT_FALSE(counts(at(1000, NAN, 14.7f)));
    TEST_ASSERT_FALSE(counts(at(1000, 0, NAN)));
    TEST_ASSERT_FALSE(counts(at(1000, 0, 20.9f)));  // no fuel
    TEST_ASSERT_FALSE(counts(at(1000, 0, 10)));     // the end of the sensor
    TEST_ASSERT_FALSE(counts(at(1000, 0, 18)));
    TEST_ASSERT_FALSE(counts(at(400, 0, 14.7f)));   // too far from any cell
    TEST_ASSERT_TRUE(counts(at(600, 0, 14.7f)));
    o.rules.low = 12;
    o.rules.high = 13;
    TEST_ASSERT_FALSE(counts(at(1000, 0, 14.7f)));
    TEST_ASSERT_TRUE(counts(at(1000, 0, 12.5f)));
    o = small();
    o.rules.stayMs = 0;
    o.rules.warm = true;
    CorrectionMap::Now n = at(1000, 0, 14.7f);
    TEST_ASSERT_TRUE(counts(n));  // it is not known how warm it is
    n.warm = 69;
    TEST_ASSERT_FALSE(counts(n));
    n.warm = 70;
    TEST_ASSERT_TRUE(counts(n));
    o.rules.warm = false;
    n.warm = 20;
    TEST_ASSERT_TRUE(counts(n));
}

void test_without_a_target_the_mixture_still_counts() {
    MapOptions o = small();
    o.rules.stayMs = 0;
    CorrectionMap m;
    m.begin(o.measures);
    m.step(at(1000, 0, 13.0f, NAN), o.rules, 0);
    TEST_ASSERT_EQUAL(1, m.cell(0, 0).count);
    TEST_ASSERT_EQUAL(0, m.cell(0, 0).corrected);
    TEST_ASSERT_EQUAL_STRING("--", mapCellText(m.cell(0, 0), MapShows::Factor, 1).c_str());
    TEST_ASSERT_EQUAL_STRING("13.0", mapCellText(m.cell(0, 0), MapShows::Measured, 1).c_str());
    // From then on the correction is of the readings that have one.
    m.step(at(1000, 0, 13.0f, 12.5f), o.rules, 100);
    TEST_ASSERT_EQUAL(2, m.cell(0, 0).count);
    TEST_ASSERT_EQUAL_STRING("1.04", mapCellText(m.cell(0, 0), MapShows::Factor, 1).c_str());
    TEST_ASSERT_EQUAL_STRING("+4", mapCellText(m.cell(0, 0), MapShows::Percent, 1).c_str());
}

void test_units_of_a_signal() {
    CatalogEntry e;
    e.source = ValueSource::ofChannel(Channel::AfrTarget);
    TEST_ASSERT_TRUE(mixtureUnit(e) == MixtureUnit::Afr);
    e.source = ValueSource::ofChannel(Channel::Lambda);
    TEST_ASSERT_TRUE(mixtureUnit(e) == MixtureUnit::Lambda);
    e.source = ValueSource::ofSignal(SignalRef{});
    for (const char* u : {"λ", "Lambda", "LAM"}) {
        e.unit = u;
        TEST_ASSERT_TRUE(mixtureUnit(e) == MixtureUnit::Lambda);
    }
    e.unit = "AFR";
    TEST_ASSERT_TRUE(mixtureUnit(e) == MixtureUnit::Afr);
    e.unit = "";
    TEST_ASSERT_TRUE(mixtureUnit(e) == MixtureUnit::Unknown);
}

// ---- its file --------------------------------------------------------------------------------------

CorrectionMap filled(const MapMeasures& measures, unsigned seed, size_t every = 3) {
    CorrectionMap m;
    m.begin(measures);
    std::mt19937 rnd(seed);
    std::vector<CorrectionMap::Cell> cells(m.cells().size());
    for (size_t i = 0; i < cells.size(); ++i) {
        if (rnd() % every != 0) continue;
        CorrectionMap::Cell& c = cells[i];
        c.count = 1 + rnd() % 200;
        c.sum = int64_t(c.count) * (11000 + rnd() % 6000);
        c.corrected = rnd() % 5 == 0 ? 0 : c.count;
        c.correction = int64_t(c.corrected) * (8000 + rnd() % 4000);
    }
    m.setCells(cells);
    return m;
}

void test_a_file_and_back() {
    const CorrectionMap m = filled(MapMeasures{}, 3, 1);
    const std::vector<uint8_t> file = encodeMap(m);
    TEST_ASSERT_LESS_THAN(kMaxMapFile, file.size());
    CorrectionMap back;
    back.begin(MapMeasures{});
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(decodeMap(file.data(), file.size(), back, err), err.c_str());
    for (size_t i = 0; i < m.cells().size(); ++i) {
        TEST_ASSERT_EQUAL(m.cells()[i].count, back.cells()[i].count);
        TEST_ASSERT_TRUE(m.cells()[i].sum == back.cells()[i].sum && m.cells()[i].correction == back.cells()[i].correction);
        TEST_ASSERT_EQUAL(m.cells()[i].corrected, back.cells()[i].corrected);
    }
}

void test_a_file_that_is_not_right_is_not_used() {
    const std::vector<uint8_t> file = encodeMap(filled(MapMeasures{}, 5));
    CorrectionMap map;
    map.begin(MapMeasures{});
    std::string err;
    for (size_t n = 0; n < file.size(); ++n) TEST_ASSERT_FALSE(decodeMap(file.data(), n, map, err));
    for (size_t i = 0; i < file.size(); ++i) {
        std::vector<uint8_t> bad = file;
        bad[i] ^= 0x10;
        TEST_ASSERT_FALSE(decodeMap(bad.data(), bad.size(), map, err));
    }
    // One with a right checksum, and nonsense in it.
    std::mt19937 rnd(11);
    for (int k = 0; k < 2000; ++k) {
        std::vector<uint8_t> bad(file.begin(), file.end() - 4);
        for (int n = 0; n < 3; ++n) bad[rnd() % bad.size()] = uint8_t(rnd());
        const uint32_t crc = crc32(bad.data(), bad.size());
        ByteWriter(bad).u32(crc);
        decodeMap(bad.data(), bad.size(), map, err);
    }
    // Sums that no more fits on.
    for (const int64_t sum : {INT64_MAX, INT64_MIN}) {
        for (const bool ofCorrection : {false, true}) {
            CorrectionMap full = filled(MapMeasures{}, 5);
            std::vector<CorrectionMap::Cell> cells = full.cells();
            cells[0].count = cells[0].corrected = 1;
            (ofCorrection ? cells[0].correction : cells[0].sum) = sum;
            full.setCells(cells);
            const std::vector<uint8_t> bad = encodeMap(full);
            TEST_ASSERT_FALSE(decodeMap(bad.data(), bad.size(), map, err));
            TEST_ASSERT_EQUAL_STRING("the file is damaged", err.c_str());
        }
    }
    map.begin(small().measures);
    TEST_ASSERT_FALSE(decodeMap(file.data(), file.size(), map, err));
    TEST_ASSERT_EQUAL_STRING("the file is of another map", err.c_str());
    TEST_ASSERT_EQUAL(0, total(map));
}

void test_numbers_in_few_bytes() {
    std::vector<uint8_t> out;
    ByteWriter w(out);
    const int64_t values[] = {0, 1, -1, 63, -64, 64, 1000000, -1000000, INT64_MAX, INT64_MIN};
    for (const int64_t v : values) w.difference(v);
    TEST_ASSERT_EQUAL(1, int(out[0] == 0));
    ByteReader r(out.data(), out.size());
    for (const int64_t v : values) TEST_ASSERT_TRUE(r.difference() == v);
    TEST_ASSERT_TRUE(r.ok() && r.left() == 0);
    r.u8();
    TEST_ASSERT_FALSE(r.ok());
    const uint8_t check[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    TEST_ASSERT_EQUAL_HEX32(0xCBF43926, crc32(check, 9));
    TEST_ASSERT_EQUAL_HEX32(0xCBF43926, crc32(check + 4, 5, crc32(check, 4)));
}

// ---- its settings ----------------------------------------------------------------------------------

void test_settings_and_back() {
    std::vector<std::string> warnings;
    const std::string item =
        R"({"type":"map","x":2,"y":4,"w":300,"h":200,"across":{"key":"rpm","points":[1000,2000,3000,4000.5]},"up":{"key":"map","points":[20,40,60,80,100]},)"
        R"("measured":"768:AFR","target":"","targetAt":14.7,"trim":"768:Lambda_Trim","trimForm":"percent100","stayMs":800,"low":9.5,"high":19,"warm":false,"warmKey":"oil_temp","warmFrom":60,)"
        R"("shows":"percent","cells":8,"numbers":"off","bigNumber":false,"span":15,"goodAt":13.2,"wide":true,"look":{"colors":{"low":"#112233"}}})";
    const ScreenConfig cfg = screenWith(item, warnings);
    TEST_ASSERT_EQUAL(0, warnings.size());
    const CustomItem& it = cfg.pages[0].custom.items.at(0);
    const MapOptions& o = *it.map;
    TEST_ASSERT_EQUAL_FLOAT(4000.5f, o.measures.across.points[3]);
    TEST_ASSERT_EQUAL_STRING("rpm@1000,2000,3000,4000.5|map@20,40,60,80,100|768:AFR|=14.7|percent100:768:Lambda_Trim", o.measures.key().c_str());
    TEST_ASSERT_EQUAL(800, o.rules.stayMs);
    TEST_ASSERT_FALSE(o.rules.warm);
    TEST_ASSERT_TRUE(o.view.shows == MapShows::Percent && o.view.numbers == MapNumbers::Off && o.view.wide && !o.view.bigNumber);
    TEST_ASSERT_EQUAL(8, o.view.cells);
    TEST_ASSERT_EQUAL_HEX32(0x112233, it.look.colors[size_t(LookRole::Low)]);
    const std::string text = serializeScreenConfig(cfg);
    ScreenConfig back;
    std::string err;
    TEST_ASSERT_TRUE(parseScreenConfig(text.data(), text.size(), back, warnings, err));
    TEST_ASSERT_TRUE(back.pages[0].custom.items.at(0) == it);
    // Every value that it needs is decoded.
    std::string keys;
    for (const ValueSource& s : cfg.sources()) keys += s.key() + " ";
    for (const char* key : {"rpm ", "map ", "768:AFR ", "768:Lambda_Trim "}) TEST_ASSERT_TRUE_MESSAGE(keys.find(key) != std::string::npos, key);
}

void test_what_makes_no_sense_gets_the_standard() {
    std::vector<std::string> warnings;
    const ScreenConfig cfg = screenWith(
        R"({"type":"map","w":200,"h":200,"across":{"key":"rpm","points":[1000,900,3000,4000]},"up":{"key":"map","points":[1,2,3]},"cells":7.2,"span":900,"low":14,"high":12,"trimForm":"guess","targetAt":-1,"stayMs":999999})", warnings);
    TEST_ASSERT_EQUAL(1, warnings.size());
    const MapOptions& o = *cfg.pages[0].custom.items.at(0).map;
    TEST_ASSERT_TRUE(o.measures.across.points == defaultMapPoints("rpm") && o.measures.up.points == defaultMapPoints("map"));
    TEST_ASSERT_EQUAL(8, o.view.cells);
    TEST_ASSERT_EQUAL_FLOAT(50, o.view.span);
    TEST_ASSERT_TRUE(std::isnan(o.rules.low) && std::isnan(o.measures.targetAt));
    TEST_ASSERT_TRUE(o.measures.trimForm == TrimForm::Off);
    TEST_ASSERT_EQUAL(5000, o.rules.stayMs);
    for (const char* key : {"rpm", "tps", "map", "clt"}) TEST_ASSERT_TRUE(validMapPoints(defaultMapPoints(key)));
}

void test_at_most_four_different_maps() {
    std::vector<std::string> warnings;
    std::string pages;
    for (int p = 0; p < 3; ++p) {
        pages += std::string(p ? "," : "") + R"({"layout":"custom","custom":{"mode":"free","w":466,"h":466,"items":[)";
        for (int i = 0; i < 2; ++i) {
            pages += std::string(i ? "," : "") + R"({"type":"map","w":200,"h":200,"shows":")" + (i ? "percent" : "factor") + R"(","targetAt":)" + std::to_string(p * 2 + i + 10) + "}";
        }
        pages += "]}}";
    }
    const std::string json = R"({"schema":1,"pages":[)" + pages + "]}";
    ScreenConfig cfg;
    std::string err;
    TEST_ASSERT_TRUE(parseScreenConfig(json.data(), json.size(), cfg, warnings, err));
    TEST_ASSERT_EQUAL(4, cfg.maps().size());
    TEST_ASSERT_EQUAL(2, warnings.size());
    TEST_ASSERT_EQUAL(0, cfg.pages[2].custom.items.size());
    // Two that measure the same are one, however they look.
    const std::string same = R"({"type":"map","w":200,"h":200},{"type":"map","w":200,"h":200,"shows":"measured","cells":16})";
    TEST_ASSERT_EQUAL(1, screenWith(same, warnings).maps().size());
}

void test_two_maps_have_their_own_name() {
    MapMeasures a, b;
    b.targetAt = 14.7f;
    TEST_ASSERT_EQUAL(8, mapId(a.key()).size());
    TEST_ASSERT_TRUE(mapId(a.key()) != mapId(b.key()));
    // A trim that is off makes no other map.
    b = a;
    b.trim = "768:Lambda_Trim";
    TEST_ASSERT_EQUAL_STRING(a.key().c_str(), b.key().c_str());
}

// ---- how it looks ----------------------------------------------------------------------------------

void test_everything_goes_where_the_web_page_puts_it() {
    const Theme theme;
    for (JsonObjectConst p : fixture()["panels"].as<JsonArrayConst>()) {
        MapView v;
        v.wide = p["wide"];
        v.cells = p["cells"];
        TEST_ASSERT_TRUE(mapNumbersFromName(p["numbers"], v.numbers));
        v.bigNumber = p["bigNumber"];
        const int16_t w = p["w"], h = p["h"];
        const std::string where = std::to_string(w) + "x" + std::to_string(h) + " " + std::to_string(v.cells) + (v.wide ? " wide" : "");
        const MapPlace got = mapPanelPlace(w, h, v, std::min<size_t>(v.cells, 16), std::min<size_t>(v.cells, 12));
        TEST_ASSERT_TRUE_MESSAGE(got.valid(), where.c_str());
        expectNear(p["grid"], "x", got.grid.x, where);
        expectNear(p["grid"], "y", got.grid.y, where);
        expectNear(p["grid"], "w", got.grid.w, where);
        expectNear(p["grid"], "h", got.grid.h, where);
        expectNear(p, "cellW", got.cellW, where);
        expectNear(p, "cellH", got.cellH, where);
        expectNear(p, "gap", got.gap, where);
        expectNear(p, "dot", got.dot, where);
        expectNear(p, "cellSize", got.cellSize, where);
        expectNear(p, "axisSize", got.axisSize, where);
        expectNear(p, "everyColumn", float(got.everyColumn), where);
        expectNear(p, "everyRow", float(got.everyRow), where);
        for (const char* name : {"number", "label"}) {
            const GaugeText& t = std::string(name) == "label" ? got.label : got.number;
            if (p[name].isNull()) {
                TEST_ASSERT_EQUAL_FLOAT(0, t.room);
                continue;
            }
            expectNear(p[name], "x", t.x, where + " " + name);
            expectNear(p[name], "baseline", t.baseline, where + " " + name);
            expectNear(p[name], "size", t.size, where + " " + name);
            expectNear(p[name], "room", t.room, where + " " + name);
        }
        std::vector<GaugeShape> shapes;
        graphDial(got.plate, lookColors(lookOf(p["look"], GaugeDesign::Map), theme), shapes);
        expectShapes(p["dial"], shapes, where);
    }
    TEST_ASSERT_FALSE(mapPanelPlace(60, 60, MapView{}, 6, 6).valid());
}

// As seen on the board on 2026-12-23: "1.04" and "0.97" beside each other read as one number. In the screen's font four of
// these characters are 2.26 times as wide as the letters are high.
void test_numbers_beside_each_other_do_not_touch() {
    for (const bool wide : {false, true}) {
        for (int size = 150; size <= 466; ++size) {
            for (const size_t cells : {2, 4, 6, 8, 10, 12, 14, 16}) {
                MapView v;
                v.wide = wide;
                const MapPlace p = mapPanelPlace(int16_t(size), int16_t(size), v, cells, cells);
                if (p.cellSize == 0) continue;
                TEST_ASSERT_TRUE(2.26f * p.cellSize + 4 <= float(p.cellW - p.gap));
            }
        }
    }
    // On a full screen 6 x 6 has its numbers.
    TEST_ASSERT_TRUE(mapPanelPlace(462, 462, MapView{}, 6, 6).cellSize >= 15);
}

void test_the_colours_are_those_of_the_web_page() {
    for (JsonObjectConst l : fixture()["tones"].as<JsonArrayConst>()) {
        const LookColors c = lookColors(lookOf(l["look"], GaugeDesign::Map), Theme{});
        for (JsonArrayConst t : l["tones"].as<JsonArrayConst>()) {
            const double factor = std::round(t[0].as<double>() * 10000) / 10000;
            const MapTone tone = mapTone(factor - 1, t[2], t[1]);
            TEST_ASSERT_EQUAL(t[3].as<int>(), tone.off);
            TEST_ASSERT_EQUAL(t[4].as<int>(), tone.sure);
            TEST_ASSERT_EQUAL_HEX32(hexOf(t[5]), mapColor(c, 0, tone));
        }
    }
}

// A map in a picture.
struct Drawn {
    Drawn(const Rect& area, uint8_t rotation, const MapOptions& o, const GaugeLook& look = defaultLook(GaugeDesign::Map)) : picture(area, rotation) {
        text.to = &picture;
        ValueDisplay rpm, tps, afr;
        rpm.label = "RPM";
        tps.label = "TPS";
        tps.unit = "%";
        afr.label = "AFR";
        afr.decimals = 1;
        TEST_ASSERT_TRUE(panel.configure(area.w, area.h, look, Theme{}, o, rpm, tps, afr));
        inks.nothing = 0x0001;
        inks.face = panel.face().color == kNoColor ? inks.nothing : (panel.face().share < kWholeShare ? 0x0842 : toRgb565(panel.face().color));
        inks.faceVeil = panel.face().share < kWholeShare;
        inks.trackVeil = panel.track().color != kNoColor;
        inks.track = 0x0843;
    }
    const std::vector<Rect>& draw(const CorrectionMap& map, double x, double y) {
        if (panel.update(map, x, y, Behind{}) || !begun) {
            std::vector<GaugeShape> shapes;
            panel.dial(shapes);
            if (!begun) scene.begin(picture.canvas, inks, &panel.grid());
            scene.setDial(shapes);
            begun = true;
        }
        std::vector<GaugeShape> shapes;
        panel.moving(shapes);
        std::vector<PlacedText> now;
        panel.texts(text, now);
        texts = now;
        return scene.draw(shapes, now, text);
    }
    bool has(const char* t) const {
        for (const PlacedText& p : texts) {
            if (p.text == t) return true;
        }
        return false;
    }

    Picture picture;
    Blocks text;
    MapPanel panel;
    PlateInks inks;
    PlateScene scene;
    std::vector<PlacedText> texts;
    bool begun = false;
};

GaugeLook seeThrough() {
    GaugeLook l = defaultLook(GaugeDesign::Map);
    l.setOpacity(LookRole::Face, 40);
    l.setOpacity(LookRole::Track, 50);
    return l;
}

// Letters as wide as those of the screen.
class WideBlocks : public Blocks {
public:
    int width(const std::string& text, const std::string& unit, float size) override { return int(float(text.size() + unit.size()) * size * 0.64f); }
};

void test_the_numbers_of_an_axis_have_one_size() {
    MapOptions o;
    Drawn drawn(Rect{2, 2, 462, 462}, 0, o);
    CorrectionMap map = filled(o.measures, 1);
    WideBlocks wide;
    std::vector<PlacedText> texts;
    drawn.panel.update(map, 1, 1, Behind{});
    drawn.panel.texts(wide, texts);
    const auto sizeOf = [&](const char* t) {
        for (const PlacedText& p : texts) {
            if (p.text == t) return p.size;
        }
        TEST_FAIL_MESSAGE(t);
        return 0.0f;
    };
    TEST_ASSERT_EQUAL_FLOAT(sizeOf("1000"), sizeOf("500"));
    TEST_ASSERT_TRUE(sizeOf("500") < sizeOf("0"));  // those of the other axis have the room
}

void test_pieces_give_the_same_as_all_of_it() {
    std::mt19937 rnd(21);
    const auto chance = [&](int of) { return int(rnd() % unsigned(of)); };
    for (int k = 0; k < 24; ++k) {
        MapOptions o;
        if (k % 3 == 1) o = small();
        o.view.cells = uint8_t(2 * (1 + chance(8)));
        o.view.numbers = MapNumbers(k % 3);
        o.view.bigNumber = k % 2 == 0;
        o.view.shows = MapShows(chance(3));
        o.view.wide = k % 4 == 3;
        const GaugeLook look = k % 5 == 4 ? seeThrough() : defaultLook(GaugeDesign::Map);
        const uint8_t rotation = uint8_t(k % 4);
        const Rect area = k % 2 ? Rect{2, 2, 462, 462} : Rect{40, 60, 260, 220};
        Drawn drawn(area, rotation, o, look);
        CorrectionMap map = filled(o.measures, unsigned(k));
        map.setUnits(MixtureUnit::Afr, MixtureUnit::Afr);
        double x = 1, y = 1;
        for (int i = 0; i < 25; ++i) {
            x = std::max(0.0, std::min(double(map.columns() - 1), x + (chance(200) - 100) / 60.0));
            y = std::max(0.0, std::min(double(map.rows() - 1), y + (chance(200) - 100) / 60.0));
            if (chance(5) == 0) {
                std::vector<CorrectionMap::Cell> cells = map.cells();
                CorrectionMap::Cell& c = cells[size_t(mapCell(y)) * map.columns() + size_t(mapCell(x))];
                ++c.count;
                c.sum += 12500;
                ++c.corrected;
                c.correction += 9000;
                map.setCells(cells);
            }
            const bool gone = chance(8) == 0;
            drawn.draw(map, gone ? NAN : x, gone ? NAN : y);
            if (i % 6 != 5) continue;
            // Another panel that comes to the same place by the same way, drawn once.
            Drawn whole(area, rotation, o, look);
            whole.panel = drawn.panel;
            whole.draw(map, gone ? NAN : x, gone ? NAN : y);
            for (size_t p = 0; p < whole.picture.px.size(); ++p) {
                if (whole.picture.px[p] != drawn.picture.px[p]) TEST_FAIL_MESSAGE(("another pixel in case " + std::to_string(k) + ", step " + std::to_string(i)).c_str());
            }
        }
    }
}

void test_a_still_map_is_not_drawn_again() {
    Drawn d(Rect{2, 2, 462, 462}, 0, MapOptions{});
    const CorrectionMap map = filled(MapMeasures{}, 1);
    d.draw(map, 5, 5);
    TEST_ASSERT_EQUAL(0, d.draw(map, 5, 5).size());
    size_t n = 0;
    for (const Rect& r : d.draw(map, 5.1, 5)) n += size_t(r.w) * r.h;
    TEST_ASSERT_TRUE(n > 0 && n < 3000);  // around the dot
}

void test_what_the_numbers_say() {
    MapOptions o;
    CorrectionMap map;
    map.begin(o.measures);
    std::vector<CorrectionMap::Cell> cells(map.cells().size());
    const auto put = [&](size_t column, size_t row, int64_t afr, int64_t factor) {
        CorrectionMap::Cell& c = cells[row * map.columns() + column];
        c.count = 200;
        c.sum = afr * 200;
        c.corrected = factor ? 200 : 0;
        c.correction = factor * 200;
    };
    put(3, 3, 15435, 10500);
    put(4, 3, 14700, 0);
    map.setCells(cells);
    Drawn d(Rect{2, 2, 462, 462}, 0, o);
    d.draw(map, 3, 3);
    TEST_ASSERT_TRUE(d.has("1.05") && d.has("--") && d.has("TPS % / RPM") && d.has("2000") && !d.has("8000"));
    d.draw(map, 2, 3);
    TEST_ASSERT_TRUE(d.has("1.05"));
    o.view.shows = MapShows::Percent;
    Drawn p(Rect{2, 2, 462, 462}, 0, o);
    p.draw(map, 3, 3);
    TEST_ASSERT_TRUE(p.has("+5") && p.has("%, TPS % / RPM"));
    // The mixture itself has a colour and a number in both.
    o.view.shows = MapShows::Measured;
    Drawn m(Rect{2, 2, 462, 462}, 0, o);
    m.draw(map, NAN, NAN);
    TEST_ASSERT_TRUE(m.has("15.4") && m.has("14.7") && m.has("--"));  // the large number has no cell
    // The window goes along: other numbers along the sides.
    d.draw(map, 15, 15);
    TEST_ASSERT_TRUE(d.has("8000") && d.has("100") && !d.has("2000"));
}

void test_no_colour_of_a_cell_is_an_ink() {
    Drawn d(Rect{2, 2, 462, 462}, 0, MapOptions{}, seeThrough());
    std::vector<uint32_t> used;
    d.panel.usedColors(used);
    const PlateInks inks = chooseInks(0x0001, d.panel.face(), d.panel.track(), 0, used);
    const CorrectionMap map = filled(MapMeasures{}, 9, 1);
    d.draw(map, 5, 5);
    const MapPlace p = mapPanelPlace(462, 462, MapView{}, 6, 6);
    for (int i = 0; i < 36; ++i) {
        const uint16_t c = d.picture.at(p.grid.x + i % 6 * p.cellW + 3, p.grid.y + i / 6 * p.cellH + 3);
        if (c == d.inks.track) continue;  // a cell without a correction
        TEST_ASSERT_TRUE(c != inks.face && c != inks.track && c != inks.nothing);
    }
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_the_same_drives_give_the_same_map);
    RUN_TEST(test_places_and_windows_are_those_of_the_web_page);
    RUN_TEST(test_a_window_does_not_go_to_and_fro);
    RUN_TEST(test_only_after_half_a_second_in_a_cell);
    RUN_TEST(test_ten_readings_a_second);
    RUN_TEST(test_what_does_not_count);
    RUN_TEST(test_without_a_target_the_mixture_still_counts);
    RUN_TEST(test_units_of_a_signal);
    RUN_TEST(test_a_file_and_back);
    RUN_TEST(test_a_file_that_is_not_right_is_not_used);
    RUN_TEST(test_numbers_in_few_bytes);
    RUN_TEST(test_settings_and_back);
    RUN_TEST(test_what_makes_no_sense_gets_the_standard);
    RUN_TEST(test_at_most_four_different_maps);
    RUN_TEST(test_two_maps_have_their_own_name);
    RUN_TEST(test_everything_goes_where_the_web_page_puts_it);
    RUN_TEST(test_numbers_beside_each_other_do_not_touch);
    RUN_TEST(test_the_colours_are_those_of_the_web_page);
    RUN_TEST(test_the_numbers_of_an_axis_have_one_size);
    RUN_TEST(test_pieces_give_the_same_as_all_of_it);
    RUN_TEST(test_a_still_map_is_not_drawn_again);
    RUN_TEST(test_what_the_numbers_say);
    RUN_TEST(test_no_colour_of_a_cell_is_an_ink);
    return UNITY_END();
}
