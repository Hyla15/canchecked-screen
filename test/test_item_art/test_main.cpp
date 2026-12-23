// Native tests for texts, icons and pictures on a page of your own (item_art.h), the layer that shows them
// (pixels.h InkBlock), see-through files (boot_anim.h) and the items in display.json. What the web page does
// the same is compared with test/fixtures/panels.json.

#include <ArduinoJson.h>
#include <unity.h>

#include <random>
#include <string>
#include <vector>

#include <dashcore/boot_anim.h>
#include <dashcore/compositor.h>
#include <dashcore/item_art.h>
#include <dashcore/pixels.h>
#include <dashcore/screen_config.h>

#include "../support/repo_file.h"

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

JsonDocument trace() {
    JsonDocument doc;
    TEST_ASSERT_FALSE(deserializeJson(doc, testsupport::readRepoFile("test/fixtures/panels.json")));
    return doc;
}

std::vector<uint8_t> bytesOf(JsonArrayConst a) {
    std::vector<uint8_t> out;
    for (JsonVariantConst v : a) out.push_back(uint8_t(v.as<int>()));
    return out;
}

constexpr uint16_t kUnder = 0x1234, kRed = 0xF800, kBlue = 0x001F;

}  // namespace

void test_texts_and_places_as_the_web() {
    const JsonDocument doc = trace();
    size_t n = 0;
    for (JsonObjectConst c : doc["texts"].as<JsonArrayConst>()) {
        TEST_ASSERT_EQUAL_STRING(c["shown"].as<const char*>(), shownText(c["text"].as<const char*>()).c_str());
        ++n;
    }
    for (JsonObjectConst c : doc["fits"].as<JsonArrayConst>()) {
        const auto rect = [](JsonObjectConst o) { return Rect{o["x"].as<int16_t>(), o["y"].as<int16_t>(), o["w"].as<int16_t>(), o["h"].as<int16_t>()}; };
        const Rect want = rect(c["place"]), got = fitInside(rect(c["area"]), c["w"], c["h"]);
        TEST_ASSERT_TRUE(want.x == got.x && want.y == got.y && want.w == got.w && want.h == got.h);
        ++n;
    }
    TEST_ASSERT_EQUAL(13, n);
}

// Broken UTF-8 gives no box and reads nothing past the end.
void test_broken_text() {
    TEST_ASSERT_EQUAL_STRING("ab", shownText("a\xC3"  "b").c_str());
    TEST_ASSERT_EQUAL_STRING("a", shownText("a\xF0\x9F").c_str());
    TEST_ASSERT_EQUAL_STRING("a", shownText("\x80\xFF" "a").c_str());
    TEST_ASSERT_EQUAL_STRING("", shownText("").c_str());
}

// ---- see-through files ---------------------------------------------------------------------------------

void test_a_see_through_file() {
    const JsonDocument doc = trace();
    std::vector<uint8_t> file = bytesOf(doc["seeThrough"]["file"]);
    BootAnim a;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(checkUploadedAnim(file.data(), file.size(), 466, 466, a, err), err.c_str());
    TEST_ASSERT_NOT_NULL(a.seen);
    TEST_ASSERT_EQUAL(3, a.paletteCount);
    TEST_ASSERT_EQUAL(0, a.seen[0]);
    TEST_ASSERT_EQUAL(255, a.seen[1]);
    TEST_ASSERT_EQUAL(128, a.seen[2]);
    TEST_ASSERT_EQUAL_HEX16(kRed, a.palette[1]);

    size_t from, to;
    std::vector<uint8_t> first = bootAnimFirstFrameHead(a, from, to);
    first.insert(first.end(), file.begin() + ptrdiff_t(from), file.begin() + ptrdiff_t(to));
    const std::vector<uint8_t> want = bytesOf(doc["seeThrough"]["first"]);
    TEST_ASSERT_EQUAL(want.size(), first.size());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want.data(), first.data(), want.size());

    // As firmware without the flag reads it: a file as any other.
    file[14] = 0;
    TEST_ASSERT_TRUE_MESSAGE(checkUploadedAnim(file.data(), file.size(), 466, 466, a, err), err.c_str());
    TEST_ASSERT_NULL(a.seen);
}

// A flag without its table is a broken file, not a read past it.
void test_a_see_through_file_without_its_table() {
    const std::vector<uint8_t> whole = {'D', 'B', 'A', '1', 1, 0, 1, 0, 1, 0, 50, 0, 1, 0, 1, 0, 0x00, 0xF8, 26, 0, 0, 0, 28, 0, 0, 0, 1, 0};
    BootAnim a;
    std::string err;
    TEST_ASSERT_FALSE(parseBootAnim(whole.data(), whole.size(), a, err));
    TEST_ASSERT_EQUAL_STRING("bad frame table", err.c_str());
    TEST_ASSERT_FALSE(parseBootAnim(whole.data(), 26, a, err));
}

void test_the_icons() {
    const std::string file = testsupport::readRepoFile("assets/icons/icons.anim");
    BootAnim a;
    std::string err;
    TEST_ASSERT_TRUE(parseBootAnim(reinterpret_cast<const uint8_t*>(file.data()), file.size(), a, err));
    TEST_ASSERT_TRUE(checkBootAnimFrames(a, err));
    TEST_ASSERT_EQUAL(kItemIcons, a.frameCount);
    TEST_ASSERT_EQUAL_HEX16(0, a.palette[0]);
    std::vector<uint8_t> px(size_t(a.width) * a.height);
    for (uint16_t i = 0; i < a.frameCount; ++i) {
        TEST_ASSERT_TRUE(unpackBootAnimFrame(a, i, 0, px.data(), nullptr));
        size_t filled = 0;
        for (const uint8_t p : px) filled += p != 0;
        TEST_ASSERT_GREATER_THAN(px.size() / 10, filled);
        TEST_ASSERT_LESS_THAN(px.size() / 2, filled);
        ItemIcon icon;
        TEST_ASSERT_TRUE(itemIconFromName(itemIconName(ItemIcon(i)), icon));
        TEST_ASSERT_EQUAL(i, size_t(icon));
    }
}

// ---- masks ---------------------------------------------------------------------------------------------

void test_a_mask_in_another_size() {
    const uint8_t half[] = {1, 0, 1, 0};  // the left column
    uint8_t out[16];
    coverMask(half, 2, 2, out, 1, 1, 4);
    TEST_ASSERT_EQUAL(16, out[0]);
    coverMask(half, 2, 2, out, 2, 2, 4);
    TEST_ASSERT_EQUAL(32, out[0]);
    TEST_ASSERT_EQUAL(0, out[1]);
    coverMask(half, 2, 2, out, 4, 4, 2);
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) TEST_ASSERT_EQUAL(x < 2 ? 32 : 0, out[y * 4 + x]);
    }
    // A full one is full in every size.
    const std::vector<uint8_t> full(35, 1);
    for (int n = 1; n <= 8; ++n) {
        coverMask(full.data(), 7, 5, out, 3, 4, n);
        for (int i = 0; i < 12; ++i) TEST_ASSERT_EQUAL(32, out[i]);
    }
}

// ---- the layer -----------------------------------------------------------------------------------------

void test_a_picture_lets_through() {
    const Ink inks[] = {{}, {panelColor(kRed), 32}, {panelColor(kBlue), 16}};
    const uint8_t px[] = {0, 1, 2, 0, 0, 0};
    InkPicture p;
    p.px = px;
    p.inks = inks;
    p.w = 3;
    p.h = 2;
    p.area = Rect{2, 1, 6, 4};  // twice as large
    std::vector<uint16_t> screen(10 * 6, panelColor(kUnder));
    const PixelBlock dst{screen.data(), Rect{0, 0, 10, 6}};
    InkBlock(p).layOver(dst);
    for (int y = 0; y < 6; ++y) {
        for (int x = 0; x < 10; ++x) {
            const bool top = y == 1 || y == 2;
            const uint16_t want = top && (x == 4 || x == 5) ? kRed : (top && (x == 6 || x == 7) ? blendColor(kUnder, kBlue, 16) : kUnder);
            TEST_ASSERT_EQUAL_HEX16(want, panelColor(*dst.at(x, y)));
        }
    }
    InkBlock().layOver(dst);  // nothing, and no harm
}

// In strips the same as at once, wherever it is and however it is stretched.
void test_strips_give_the_whole_picture() {
    std::mt19937 rnd(3);
    for (int round = 0; round < 60; ++round) {
        std::vector<Ink> inks(8);
        for (size_t i = 1; i < inks.size(); ++i) inks[i] = Ink{uint16_t(rnd()), uint8_t(rnd() % 33)};
        InkPicture p;
        p.w = int16_t(1 + rnd() % 40);
        p.h = int16_t(1 + rnd() % 40);
        std::vector<uint8_t> px(size_t(p.w) * p.h);
        for (uint8_t& v : px) v = uint8_t(rnd() % 3 ? 0 : rnd() % 8);
        p.px = px.data();
        p.inks = inks.data();
        p.area = Rect{int16_t(int(rnd() % 80) - 20), int16_t(int(rnd() % 80) - 20), int16_t(1 + rnd() % 70), int16_t(1 + rnd() % 70)};
        const InkBlock block(p);
        std::vector<uint16_t> whole(64 * 64, 0x5555), parts = whole;
        block.layOver(PixelBlock{whole.data(), Rect{0, 0, 64, 64}});
        for (int y = 0; y < 64; y += 5) {
            const Rect strip{0, int16_t(y), 64, int16_t(std::min(5, 64 - y))};
            block.layOver(PixelBlock{parts.data() + y * 64, strip});
        }
        TEST_ASSERT_TRUE(whole == parts);
        // And pixel by pixel as it is meant.
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 64; ++x) {
                uint16_t want = 0x5555;
                if (x >= p.area.x && x < p.area.right() && y >= p.area.y && y < p.area.bottom()) {
                    const int col = (2 * (x - p.area.x) + 1) * p.w / (2 * p.area.w), row = (2 * (y - p.area.y) + 1) * p.h / (2 * p.area.h);
                    const Ink& ink = inks[px[size_t(row * p.w + col)]];
                    if (ink.share) want = panelColor(blendColor(panelColor(want), panelColor(ink.color), ink.share));
                }
                TEST_ASSERT_EQUAL_HEX16(want, whole[size_t(y * 64 + x)]);
            }
        }
    }
}

namespace {

// A panel of 32 x 32 that keeps what it is sent.
struct Panel : StripPanel {
    std::vector<uint16_t> px = std::vector<uint16_t>(32 * 32, 0xDEAD);
    std::vector<uint16_t> buffer = std::vector<uint16_t>(32 * 32);
    size_t sent = 0;
    uint16_t* strip() override { return buffer.data(); }
    size_t stripPixels() const override { return buffer.size(); }
    void sendStrip(const Rect& r) override {
        copyPixels(PixelBlock{px.data(), Rect{0, 0, 32, 32}}, PixelBlock{buffer.data(), r}, r);
        sent += size_t(r.w) * r.h;
    }
    bool busy() const override { return false; }
    uint16_t at(int x, int y) const { return panelColor(px[size_t(y * 32 + x)]); }
};
struct Plain : PixelSource {
    void paint(const PixelBlock& dst) const override { fillPixels(dst, panelColor(kUnder)); }
};

}  // namespace

// Between the other layers, and in place of nothing once its file has been read.
void test_a_picture_among_the_layers() {
    Panel panel;
    Plain background;
    Compositor screen;
    screen.begin(panel, Viewport(32, 32, false), 0, background, 0x0001);
    std::vector<uint16_t> below(16 * 16, panelColor(kBlue)), above(4 * 4, panelColor(0xFFFF));
    const size_t first = screen.addLayer(PixelBlock{below.data(), Rect{0, 0, 16, 16}});
    const size_t picture = screen.addPicture(InkPicture{});
    const size_t last = screen.addLayer(PixelBlock{above.data(), Rect{4, 4, 4, 4}});
    screen.changedLayer(first, Rect{0, 0, 16, 16});
    screen.changedLayer(last, Rect{4, 4, 4, 4});
    screen.flush();
    TEST_ASSERT_EQUAL_HEX16(kBlue, panel.at(10, 10));

    const Ink inks[] = {{}, {panelColor(kRed), 32}};
    const uint8_t px[] = {1};
    InkPicture p;
    p.px = px;
    p.inks = inks;
    p.w = p.h = 1;
    p.area = Rect{2, 2, 20, 20};
    panel.sent = 0;
    screen.setPicture(picture, p);
    screen.flush();
    TEST_ASSERT_EQUAL(400, panel.sent);
    TEST_ASSERT_EQUAL_HEX16(kRed, panel.at(10, 10));
    TEST_ASSERT_EQUAL_HEX16(kRed, panel.at(20, 20));
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, panel.at(5, 5));
    TEST_ASSERT_EQUAL_HEX16(kBlue, panel.at(1, 1));
    screen.setPicture(picture, InkPicture{});
    screen.flush();
    TEST_ASSERT_EQUAL_HEX16(kUnder, panel.at(20, 20));
    TEST_ASSERT_EQUAL_HEX16(kBlue, panel.at(10, 10));
}

// ---- display.json --------------------------------------------------------------------------------------

namespace {

ScreenConfig parsed(const std::string& items, std::vector<std::string>& warnings) {
    const std::string json = R"({"schema":1,"pages":[{"layout":"custom","custom":{"mode":"free","w":466,"h":466,"items":[)" + items + "]}}]}";
    ScreenConfig cfg;
    std::string error;
    TEST_ASSERT_TRUE_MESSAGE(parseScreenConfig(json.data(), json.size(), cfg, warnings, error), error.c_str());
    return cfg;
}

}  // namespace

void test_the_items() {
    std::vector<std::string> warnings;
    ScreenConfig cfg = parsed(R"(
        {"type":"text","text":"OIL °C","x":10,"y":12,"w":100,"h":30,"color":"#ff8000","opacity":40,"align":"left"},
        {"type":"text","x":10,"y":12,"w":100,"h":30},
        {"type":"icon","icon":"turbo","x":10,"y":50,"w":40,"h":40,"opacity":-3},
        {"type":"icon","icon":"rocket","x":10,"y":50,"w":40,"h":40},
        {"type":"picture","file":"12","x":60,"y":50,"w":90,"h":40},
        {"type":"picture","file":"33","x":60,"y":50,"w":90,"h":40},
        {"type":"hologram","x":60,"y":50,"w":90,"h":40})", warnings);
    const std::vector<CustomItem>& items = cfg.pages[0].custom.items;
    TEST_ASSERT_EQUAL(4, items.size());
    TEST_ASSERT_EQUAL(1, warnings.size());
    TEST_ASSERT_EQUAL_STRING("OIL °C", items[0].text.c_str());
    TEST_ASSERT_EQUAL_HEX32(0xFF8000, items[0].color);
    TEST_ASSERT_EQUAL(40, items[0].opacity);
    TEST_ASSERT_TRUE(items[0].labelAlign == LabelAlign::Left);
    TEST_ASSERT_TRUE(items[1].icon == ItemIcon::Turbo);
    TEST_ASSERT_EQUAL(0, items[1].opacity);
    TEST_ASSERT_EQUAL_HEX32(kArtDefaultColor, items[1].color);
    TEST_ASSERT_TRUE(items[2].icon == ItemIcon::Warning);
    TEST_ASSERT_EQUAL(12, items[3].file);
    TEST_ASSERT_EQUAL_HEX32(kNoColor, items[3].color);
    TEST_ASSERT_TRUE(cfg.pages[0].usesFiles());

    const std::string out = serializeScreenConfig(cfg);
    ScreenConfig again;
    std::string error;
    warnings.clear();
    TEST_ASSERT_TRUE(parseScreenConfig(out.data(), out.size(), again, warnings, error));
    TEST_ASSERT_TRUE(warnings.empty());
    TEST_ASSERT_TRUE(again.pages[0].custom.items == items);
    TEST_ASSERT_TRUE(out.find("#FFFFFF") != std::string::npos);  // said, as the default may change
}

// Each kind has its own limit, and leaves the twelve values alone.
void test_the_limits() {
    std::string items;
    const auto add = [&](const std::string& item, int times) {
        for (int i = 0; i < times; ++i) items += (items.empty() ? "" : ",") + ("{" + item + R"(,"x":0,"y":0,"w":40,"h":40})");
    };
    add(R"("type":"text","text":"a")", 9);
    add(R"("type":"icon","icon":"oil")", 9);
    add(R"("type":"picture","file":"1")", 5);
    add(R"("type":"value","key":"rpm")", 13);
    std::vector<std::string> warnings;
    const ScreenConfig cfg = parsed(items, warnings);
    TEST_ASSERT_EQUAL(kMaxCustomTexts + kMaxCustomIcons + kMaxCustomPictures + kMaxCustomItems, cfg.pages[0].custom.items.size());
    TEST_ASSERT_EQUAL(1, warnings.size());
    TEST_ASSERT_TRUE(warnings[0].find("more than 8 texts") != std::string::npos);
    TEST_MESSAGE(("one item takes " + std::to_string(sizeof(CustomItem)) + " bytes").c_str());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_texts_and_places_as_the_web);
    RUN_TEST(test_broken_text);
    RUN_TEST(test_a_see_through_file);
    RUN_TEST(test_a_see_through_file_without_its_table);
    RUN_TEST(test_the_icons);
    RUN_TEST(test_a_mask_in_another_size);
    RUN_TEST(test_a_picture_lets_through);
    RUN_TEST(test_strips_give_the_whole_picture);
    RUN_TEST(test_a_picture_among_the_layers);
    RUN_TEST(test_the_items);
    RUN_TEST(test_the_limits);
    return UNITY_END();
}
