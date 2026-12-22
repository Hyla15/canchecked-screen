// Native tests for the startup screen: the animation format (dashcore/boot_anim) with a file
// made by the web page's encoder (web/js/model/boot_anim.js), broken files, the built-in
// animals, and the "startup" setting in display.json. test/js/boot_anim.test.mjs checks the
// same file and setting from the JS side.

#include <unity.h>

#include <cstdio>
#include <string>
#include <vector>

#include <dashcore/boot_anim.h>
#include <dashcore/screen_config.h>

#include "../support/repo_file.h"

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

// 3 x 2 pixels, 50 ms per frame. Frame 0: red red red / red green green; frame 1: blue x5,
// red. Made with encodeAnimation() in web/js/model/boot_anim.js.
const std::vector<uint8_t> kTiny = {
    0x44, 0x42, 0x41, 0x31, 0x03, 0x00, 0x02, 0x00, 0x02, 0x00, 0x32, 0x00, 0x03, 0x00, 0x00, 0x00,
    0x00, 0xf8, 0xe0, 0x07, 0x1f, 0x00, 0x22, 0x00, 0x00, 0x00, 0x26, 0x00, 0x00, 0x00, 0x2a, 0x00,
    0x00, 0x00, 0x04, 0x00, 0x02, 0x01, 0x05, 0x02, 0x01, 0x00,
};
constexpr uint16_t kRed = 0xF800;
constexpr uint16_t kGreen = 0x07E0;
constexpr uint16_t kBlue = 0x001F;

struct Run {
    uint16_t x, y, len, color;
};

void collect(uint16_t x, uint16_t y, uint16_t len, uint16_t color, void* ctx) {
    static_cast<std::vector<Run>*>(ctx)->push_back({x, y, len, color});
}

// Every pixel of a frame, from its runs.
std::vector<uint16_t> pixels(const BootAnim& a, uint16_t frame, bool* ok = nullptr) {
    std::vector<Run> runs;
    const bool good = decodeBootAnimFrame(a, frame, collect, &runs);
    if (ok) *ok = good;
    std::vector<uint16_t> px(size_t(a.width) * a.height, 0xFFFF);
    for (const Run& r : runs) {
        TEST_ASSERT_TRUE(r.len > 0);
        TEST_ASSERT_TRUE(r.x + r.len <= a.width);  // never past the end of a row
        for (uint16_t i = 0; i < r.len; ++i) px[size_t(r.y) * a.width + r.x + i] = r.color;
    }
    return px;
}

using testsupport::readRepoBytes;

bool parses(const std::vector<uint8_t>& data, std::string* errOut = nullptr) {
    BootAnim a;
    std::string err;
    const bool ok = parseBootAnim(data.data(), data.size(), a, err);
    if (errOut) *errOut = err;
    return ok;
}

}  // namespace

void test_reads_the_web_encoder_file() {
    BootAnim a;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parseBootAnim(kTiny.data(), kTiny.size(), a, err), err.c_str());
    TEST_ASSERT_EQUAL_UINT16(3, a.width);
    TEST_ASSERT_EQUAL_UINT16(2, a.height);
    TEST_ASSERT_EQUAL_UINT16(2, a.frameCount);
    TEST_ASSERT_EQUAL_UINT16(50, a.frameMs);
    TEST_ASSERT_EQUAL_UINT16(3, a.paletteCount);

    bool ok = false;
    const std::vector<uint16_t> f0 = pixels(a, 0, &ok);
    TEST_ASSERT_TRUE(ok);
    const std::vector<uint16_t> want0 = {kRed, kRed, kRed, kRed, kGreen, kGreen};
    TEST_ASSERT_EQUAL_UINT16_ARRAY(want0.data(), f0.data(), 6);
    const std::vector<uint16_t> f1 = pixels(a, 1, &ok);
    TEST_ASSERT_TRUE(ok);
    const std::vector<uint16_t> want1 = {kBlue, kBlue, kBlue, kBlue, kBlue, kRed};
    TEST_ASSERT_EQUAL_UINT16_ARRAY(want1.data(), f1.data(), 6);

    // A run of 4 in a row of 3 is split at the end of the row.
    std::vector<Run> runs;
    TEST_ASSERT_TRUE(decodeBootAnimFrame(a, 0, collect, &runs));
    TEST_ASSERT_EQUAL_UINT(3, runs.size());
    TEST_ASSERT_EQUAL_UINT16(3, runs[0].len);
    TEST_ASSERT_EQUAL_UINT16(0, runs[1].x);
    TEST_ASSERT_EQUAL_UINT16(1, runs[1].y);
    TEST_ASSERT_EQUAL_UINT16(1, runs[1].len);

    TEST_ASSERT_FALSE(decodeBootAnimFrame(a, 2, collect, &runs));  // no such frame
}

void test_refuses_broken_files() {
    std::string err;
    TEST_ASSERT_FALSE(parses({}, &err));
    TEST_ASSERT_EQUAL_STRING("not a startup animation", err.c_str());

    std::vector<uint8_t> bad = kTiny;
    bad[0] = 'X';
    TEST_ASSERT_FALSE(parses(bad));

    bad = kTiny;
    bad[4] = 0;  // width 0
    TEST_ASSERT_FALSE(parses(bad, &err));
    TEST_ASSERT_EQUAL_STRING("bad size", err.c_str());

    bad = kTiny;
    bad[8] = 0;  // no frames
    TEST_ASSERT_FALSE(parses(bad));

    bad = kTiny;
    bad[12] = 0;  // no palette
    TEST_ASSERT_FALSE(parses(bad));

    // Cut off anywhere before the end of the last frame.
    for (size_t n = 0; n < kTiny.size(); ++n) {
        std::vector<uint8_t> cut(kTiny.begin(), kTiny.begin() + n);
        TEST_ASSERT_FALSE(parses(cut));
    }

    bad = kTiny;
    bad[26] = 0x40;  // frame 1 starts past the end of the file
    TEST_ASSERT_FALSE(parses(bad, &err));
    TEST_ASSERT_EQUAL_STRING("bad frame table", err.c_str());

    // Frame data that does not add up: the header is fine, the frame is not.
    BootAnim a;
    bad = kTiny;
    bad[35] = 7;  // palette index 7 of 3
    TEST_ASSERT_TRUE(parseBootAnim(bad.data(), bad.size(), a, err));
    std::vector<Run> runs;
    TEST_ASSERT_FALSE(decodeBootAnimFrame(a, 0, collect, &runs));

    bad = kTiny;
    bad[34] = 5;  // 5 + 2 pixels in a frame of 6
    TEST_ASSERT_TRUE(parseBootAnim(bad.data(), bad.size(), a, err));
    TEST_ASSERT_FALSE(decodeBootAnimFrame(a, 0, collect, &runs));

    bad = kTiny;
    bad[34] = 3;  // 3 + 2 pixels: one short
    TEST_ASSERT_TRUE(parseBootAnim(bad.data(), bad.size(), a, err));
    TEST_ASSERT_FALSE(decodeBootAnimFrame(a, 0, collect, &runs));

    bad = kTiny;
    bad[34] = 0;  // a run of nothing
    TEST_ASSERT_TRUE(parseBootAnim(bad.data(), bad.size(), a, err));
    TEST_ASSERT_FALSE(decodeBootAnimFrame(a, 0, collect, &runs));

    // Every frame at once, as an upload is checked.
    TEST_ASSERT_TRUE(parseBootAnim(kTiny.data(), kTiny.size(), a, err));
    TEST_ASSERT_TRUE(checkBootAnimFrames(a, err));
    bad = kTiny;
    bad[41] = 9;  // the last run of frame 2: palette index 9 of 3
    TEST_ASSERT_TRUE(parseBootAnim(bad.data(), bad.size(), a, err));
    TEST_ASSERT_FALSE(checkBootAnimFrames(a, err));
    TEST_ASSERT_EQUAL_STRING("frame 2 of 2 is broken", err.c_str());

    // An upload: all of that, and it must fit the screen.
    TEST_ASSERT_TRUE(checkUploadedAnim(kTiny.data(), kTiny.size(), 466, 466, a, err));
    TEST_ASSERT_FALSE(checkUploadedAnim(bad.data(), bad.size(), 466, 466, a, err));
    TEST_ASSERT_EQUAL_STRING("frame 2 of 2 is broken", err.c_str());
    TEST_ASSERT_FALSE(checkUploadedAnim(kTiny.data(), kTiny.size(), a.width - 1, 466, a, err));
    TEST_ASSERT_EQUAL_STRING(("larger than the screen (" + std::to_string(a.width - 1) + " x 466)").c_str(), err.c_str());
    TEST_ASSERT_FALSE(checkUploadedAnim(kTiny.data(), kMaxUploadedAnimBytes + 1, 466, 466, a, err));
    TEST_ASSERT_EQUAL_STRING("larger than 2 MB", err.c_str());
}

// A built-in animal: 24 frames of 120 x 120, every frame complete.
void checkAnimal(const std::vector<uint8_t>& data) {
    BootAnim a;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parseBootAnim(data.data(), data.size(), a, err), err.c_str());
    TEST_ASSERT_EQUAL_UINT16(120, a.width);
    TEST_ASSERT_EQUAL_UINT16(120, a.height);
    TEST_ASSERT_EQUAL_UINT16(24, a.frameCount);
    for (uint16_t f = 0; f < a.frameCount; ++f) {
        bool ok = false;
        const std::vector<uint16_t> px = pixels(a, f, &ok);
        TEST_ASSERT_TRUE(ok);
        TEST_ASSERT_EQUAL_UINT16(0x0000, px[0]);  // black around the animal, like the screen
        size_t drawn = 0;
        for (uint16_t c : px) drawn += c != 0;
        TEST_ASSERT_TRUE(drawn > px.size() / 5);  // and an animal in the middle
    }
}

void test_the_animals() {
    for (const char* name : {"raccoon", "cat", "monkey"}) {
        StartupAnimation which = StartupAnimation::Off;
        TEST_ASSERT_TRUE(startupAnimationFromName(name, which));
        TEST_ASSERT_EQUAL_STRING(name, startupAnimationName(which));
        const std::string path = std::string("assets/boot/") + name + ".anim";
        const std::vector<uint8_t> data = readRepoBytes(path);
        checkAnimal(data);
    }
    StartupAnimation which = StartupAnimation::Raccoon;
    TEST_ASSERT_TRUE(startupAnimationFromName("off", which));
    TEST_ASSERT_TRUE(which == StartupAnimation::Off);
    TEST_ASSERT_TRUE(startupAnimationFromName("custom", which));
    TEST_ASSERT_TRUE(which == StartupAnimation::Custom);
    TEST_ASSERT_EQUAL_STRING("custom", startupAnimationName(which));
    TEST_ASSERT_FALSE(startupAnimationFromName("dog", which));
    TEST_ASSERT_FALSE(startupAnimationFromName(nullptr, which));
}

void test_display_json() {
    ScreenConfig cfg;
    std::vector<std::string> warnings;
    std::string err;
    const std::string old = R"({"schema":1,"pages":[{"layout":"grid6"}]})";
    TEST_ASSERT_TRUE(parseScreenConfig(old.data(), old.size(), cfg, warnings, err));
    TEST_ASSERT_TRUE(cfg.startup.animation == StartupAnimation::Raccoon);  // on unless turned off
    TEST_ASSERT_EQUAL_UINT8(kStartupSecondsDefault, cfg.startup.seconds);

    const std::string cat = R"({"schema":1,"startup":{"animation":"cat"}})";
    TEST_ASSERT_TRUE(parseScreenConfig(cat.data(), cat.size(), cfg, warnings, err));
    TEST_ASSERT_TRUE(cfg.startup.animation == StartupAnimation::Cat);
    TEST_ASSERT_EQUAL_UINT8(kStartupSecondsDefault, cfg.startup.seconds);

    const std::string off = R"({"schema":1,"startup":{"animation":"off","seconds":2}})";
    TEST_ASSERT_TRUE(parseScreenConfig(off.data(), off.size(), cfg, warnings, err));
    TEST_ASSERT_TRUE(cfg.startup.animation == StartupAnimation::Off);
    TEST_ASSERT_EQUAL_UINT8(2, cfg.startup.seconds);
    TEST_ASSERT_TRUE(warnings.empty());

    const std::string text = serializeScreenConfig(cfg);
    ScreenConfig back;
    TEST_ASSERT_TRUE(parseScreenConfig(text.data(), text.size(), back, warnings, err));
    TEST_ASSERT_TRUE(back.startup == cfg.startup);
    TEST_ASSERT_TRUE(text.find("\"animation\": \"off\"") != std::string::npos);

    const std::string odd = R"({"schema":1,"startup":{"animation":"pedro","seconds":60}})";
    TEST_ASSERT_TRUE(parseScreenConfig(odd.data(), odd.size(), cfg, warnings, err));
    TEST_ASSERT_TRUE(cfg.startup.animation == StartupAnimation::Raccoon);
    TEST_ASSERT_EQUAL_UINT8(kStartupSecondsMax, cfg.startup.seconds);
    TEST_ASSERT_EQUAL_UINT(2, warnings.size());

    warnings.clear();
    // The needles that swing after it: off, and only in the file when on.
    TEST_ASSERT_FALSE(cfg.startup.sweep);
    TEST_ASSERT_EQUAL(std::string::npos, serializeScreenConfig(cfg).find("sweep"));
    const std::string swing = R"({"schema":1,"startup":{"animation":"off","sweep":true}})";
    TEST_ASSERT_TRUE(parseScreenConfig(swing.data(), swing.size(), cfg, warnings, err));
    TEST_ASSERT_TRUE(cfg.startup.sweep);
    TEST_ASSERT_NOT_EQUAL(std::string::npos, serializeScreenConfig(cfg).find("\"sweep\": true"));

    const std::string low = R"({"schema":1,"startup":{"seconds":0.2}})";
    TEST_ASSERT_TRUE(parseScreenConfig(low.data(), low.size(), cfg, warnings, err));
    TEST_ASSERT_EQUAL_UINT8(kStartupSecondsMin, cfg.startup.seconds);
    TEST_ASSERT_EQUAL_UINT(1, warnings.size());
}

// A page's background: every frame of an animal after the one before, turned as the panel
// is. The pixels are those of the runs, and all that differ lie in the areas it tells.
void test_unpacks_turned_and_tells_what_changed() {
    const std::vector<uint8_t> file = readRepoBytes("assets/boot/cat.anim");
    BootAnim a;
    std::string err;
    TEST_ASSERT_TRUE(parseBootAnim(file.data(), file.size(), a, err));
    for (uint8_t rotation = 0; rotation < 4; ++rotation) {
        const int16_t w = int16_t((rotation & 1) ? a.height : a.width), h = int16_t((rotation & 1) ? a.width : a.height);
        std::vector<uint8_t> px(size_t(w) * h, 0), before;
        for (uint16_t f = 0; f < a.frameCount; ++f) {
            before = px;
            std::vector<Rect> changed;
            TEST_ASSERT_TRUE(unpackBootAnimFrame(a, f, rotation, px.data(), &changed));
            const std::vector<uint16_t> want = pixels(a, f);
            for (int16_t y = 0; y < int16_t(a.height); ++y) {
                for (int16_t x = 0; x < int16_t(a.width); ++x) {
                    int16_t tx, ty;
                    rotatePointToPanel(x, y, rotation, w, h, tx, ty);
                    const size_t at = size_t(ty) * w + tx;
                    TEST_ASSERT_EQUAL_HEX16(want[size_t(y) * a.width + x], a.palette[px[at]]);
                    if (px[at] == before[at]) continue;
                    bool told = false;
                    for (const Rect& r : changed) told = told || intersects(r, Rect{x, y, 1, 1});
                    TEST_ASSERT_TRUE(told);
                }
            }
        }
        std::vector<Rect> changed;  // the same frame again: nothing
        TEST_ASSERT_TRUE(unpackBootAnimFrame(a, uint16_t(a.frameCount - 1), rotation, px.data(), &changed));
        TEST_ASSERT_TRUE(changed.empty());
    }
    uint8_t none = 0;
    TEST_ASSERT_FALSE(unpackBootAnimFrame(a, a.frameCount, 0, &none, nullptr));  // no such frame
}

// A large background is shown while it is read (src/display/backdrop.cpp): the head is enough to
// parse it, and a frame can be unpacked once its own bytes are there.
void test_a_file_that_is_still_being_read() {
    std::vector<uint8_t> part(kTiny.size(), 0xEE);  // what has not been read yet
    const size_t head = 34;                          // header, 3 colours, the table of 2 frames
    std::copy_n(kTiny.begin(), head, part.begin());
    BootAnim a;
    std::string err;
    TEST_ASSERT_TRUE(parseBootAnim(part.data(), part.size(), a, err));
    TEST_ASSERT_EQUAL(38, bootAnimFrameEnd(a, 0));
    TEST_ASSERT_EQUAL(42, bootAnimFrameEnd(a, 1));
    TEST_ASSERT_EQUAL(kTiny.size(), bootAnimFrameEnd(a, 1));  // the last one ends with the file
    TEST_ASSERT_EQUAL(0, bootAnimFrameEnd(a, 2));             // no such frame

    std::copy_n(kTiny.begin(), bootAnimFrameEnd(a, 0), part.begin());  // the first frame is in
    bool ok = false;
    const std::vector<uint16_t> first = pixels(a, 0, &ok);
    TEST_ASSERT_TRUE(ok);
    const std::vector<uint16_t> want = {kRed, kRed, kRed, kRed, kGreen, kGreen};
    TEST_ASSERT_EQUAL_HEX16_ARRAY(want.data(), first.data(), want.size());
    pixels(a, 1, &ok);  // the second is not
    TEST_ASSERT_FALSE(ok);
    BootAnim none;
    TEST_ASSERT_EQUAL(0, bootAnimFrameEnd(none, 0));
}

void test_the_next_frame_while_the_file_is_read() {
    // All 5 are there: on, and round.
    TEST_ASSERT_EQUAL(1, nextBootAnimFrame(0, 1, 5, 5));
    TEST_ASSERT_EQUAL(0, nextBootAnimFrame(4, 1, 5, 5));
    TEST_ASSERT_EQUAL(0, nextBootAnimFrame(3, 7, 5, 5));
    TEST_ASSERT_EQUAL(0, nextBootAnimFrame(0, 0xFFFFFFFFu, 5, 5));  // 2^32 - 1 is 5 x 858993459
    TEST_ASSERT_EQUAL(2, nextBootAnimFrame(2, 0xFFFFFFFFu, 5, 5));
    TEST_ASSERT_EQUAL(3, nextBootAnimFrame(2, 6, 5, 5));
    // Only the first 3: it waits at the last of those, and never goes round.
    TEST_ASSERT_EQUAL(1, nextBootAnimFrame(0, 1, 5, 3));
    TEST_ASSERT_EQUAL(2, nextBootAnimFrame(1, 4, 5, 3));
    TEST_ASSERT_EQUAL(2, nextBootAnimFrame(2, 1, 5, 3));
    TEST_ASSERT_EQUAL(2, nextBootAnimFrame(2, 0xFFFFFFFFu, 5, 3));
    TEST_ASSERT_EQUAL(0, nextBootAnimFrame(0, 1, 5, 1));  // only the first: it stands still
    TEST_ASSERT_EQUAL(0, nextBootAnimFrame(0, 1, 5, 0));
    TEST_ASSERT_EQUAL(0, nextBootAnimFrame(0, 1, 0, 0));
}

// GET /api/background/<id>?first=1 for the web page's small previews: a file of the first frame,
// as test/js/boot_anim.test.mjs checks firstFrameFile() in JS.
void test_a_file_of_the_first_frame() {
    for (const std::vector<uint8_t>& file : {kTiny, readRepoBytes("assets/boot/cat.anim")}) {
        BootAnim a;
        std::string err;
        TEST_ASSERT_TRUE(parseBootAnim(file.data(), file.size(), a, err));
        size_t from = 0, to = 0;
        std::vector<uint8_t> first = bootAnimFirstFrameHead(a, from, to);
        TEST_ASSERT_EQUAL(bootAnimFrameEnd(a, 0), to);
        first.insert(first.end(), file.begin() + long(from), file.begin() + long(to));
        BootAnim b;
        TEST_ASSERT_TRUE_MESSAGE(parseBootAnim(first.data(), first.size(), b, err), err.c_str());
        TEST_ASSERT_EQUAL(1, b.frameCount);
        TEST_ASSERT_EQUAL(a.width, b.width);
        TEST_ASSERT_EQUAL(a.height, b.height);
        TEST_ASSERT_EQUAL(a.frameMs, b.frameMs);
        TEST_ASSERT_EQUAL(a.paletteCount, b.paletteCount);
        TEST_ASSERT_EQUAL_HEX16_ARRAY(a.palette, b.palette, a.paletteCount);
        bool ok = false;
        const std::vector<uint16_t> want = pixels(a, 0);
        const std::vector<uint16_t> got = pixels(b, 0, &ok);
        TEST_ASSERT_TRUE(ok);
        TEST_ASSERT_EQUAL_HEX16_ARRAY(want.data(), got.data(), want.size());
    }
    // kTiny: 16 bytes of header, 3 colours, then a table of 2: the frame at 30, 4 bytes long.
    BootAnim a;
    std::string err;
    TEST_ASSERT_TRUE(parseBootAnim(kTiny.data(), kTiny.size(), a, err));
    size_t from = 0, to = 0;
    const std::vector<uint8_t> head = bootAnimFirstFrameHead(a, from, to);
    TEST_ASSERT_EQUAL(30, head.size());
    TEST_ASSERT_EQUAL(34, from);
    TEST_ASSERT_EQUAL(38, to);
    const std::vector<uint8_t> want = {0x44, 0x42, 0x41, 0x31, 0x03, 0x00, 0x02, 0x00, 0x01, 0x00, 0x32, 0x00, 0x03, 0x00, 0x00,
                                       0x00, 0x00, 0xf8, 0xe0, 0x07, 0x1f, 0x00, 0x1e, 0x00, 0x00, 0x00, 0x22, 0x00, 0x00, 0x00};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want.data(), head.data(), want.size());
    TEST_ASSERT_TRUE(bootAnimFirstFrameHead(BootAnim{}, from, to).empty());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_reads_the_web_encoder_file);
    RUN_TEST(test_refuses_broken_files);
    RUN_TEST(test_the_animals);
    RUN_TEST(test_unpacks_turned_and_tells_what_changed);
    RUN_TEST(test_a_file_that_is_still_being_read);
    RUN_TEST(test_the_next_frame_while_the_file_is_read);
    RUN_TEST(test_a_file_of_the_first_frame);
    RUN_TEST(test_display_json);
    return UNITY_END();
}
