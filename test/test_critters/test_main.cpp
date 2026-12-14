// Native tests for the animals on a page's background (lib/dashcore critters.h): the runs the
// web recorded (test/fixtures/critter_trace.json, from web/js/model/critters.js by
// tools/critter_trace.mjs) step by step, so both do exactly the same; and what must always
// hold: the frames exist, every joke ends, the animal stays on the screen, the changed areas
// cover every sprite that moved, the car's reactions.

#include <ArduinoJson.h>
#include <unity.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <dashcore/boot_anim.h>
#include <dashcore/critters.h>

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

std::string dirOf(const std::string& path) {
    size_t p = path.find_last_of("/\\");
    return p == std::string::npos ? std::string(".") : path.substr(0, p);
}

// Reads a file relative to the repository root, whatever the working directory is.
std::string readRepoFile(const std::string& rel) {
    const std::string here = dirOf(__FILE__);
    const std::string candidates[] = {rel, "../" + rel, "../../" + rel, here + "/../../" + rel};
    for (const std::string& path : candidates) {
        FILE* f = std::fopen(path.c_str(), "rb");
        if (f == nullptr) continue;
        std::string out;
        char buf[4096];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
        std::fclose(f);
        return out;
    }
    const std::string msg = "cannot open " + rel;
    TEST_FAIL_MESSAGE(msg.c_str());
    return "";
}

Animal animalOf(const char* name) {
    Animal a = Animal::None;
    animalFromName(name, a);
    return a;
}

// The tight box of every frame of the animal's sprite file (as the screen computes them).
struct Sheet {
    std::string bytes;
    std::vector<CritterBox> boxes;
};

struct BoxCtx {
    CritterBox* box;
    int x0, y0, x1, y1;
};

Sheet loadSheet(Animal a) {
    Sheet s;
    s.bytes = readRepoFile(std::string("assets/critters/") + animalName(a) + ".anim");
    BootAnim anim;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parseBootAnim(reinterpret_cast<const uint8_t*>(s.bytes.data()), s.bytes.size(), anim, err),
                             err.c_str());
    TEST_ASSERT_EQUAL(kCritterSprite, anim.width);
    TEST_ASSERT_EQUAL(kCritterSprite, anim.height);
    TEST_ASSERT_EQUAL(critterFrameCount(a), anim.frameCount);
    s.boxes.resize(anim.frameCount);
    for (uint16_t i = 0; i < anim.frameCount; ++i) {
        BoxCtx ctx{&s.boxes[i], kCritterSprite, kCritterSprite, 0, 0};
        TEST_ASSERT_TRUE(decodeBootAnimFrame(
            anim, i,
            [](uint16_t x, uint16_t y, uint16_t len, uint16_t rgb, void* p) {
                if (rgb == 0) return;  // see-through
                auto* c = static_cast<BoxCtx*>(p);
                c->x0 = std::min<int>(c->x0, x);
                c->x1 = std::max<int>(c->x1, x + len);
                c->y0 = std::min<int>(c->y0, y);
                c->y1 = std::max<int>(c->y1, y + 1);
            },
            &ctx));
        if (ctx.x1 > ctx.x0) {
            *ctx.box = CritterBox{uint8_t(ctx.x0), uint8_t(ctx.y0), uint8_t(ctx.x1), uint8_t(ctx.y1)};
        } else {
            *ctx.box = CritterBox{0, 0, 0, 0};
        }
    }
    return s;
}

uint32_t fnv(const std::string& text) {
    uint32_t h = 0x811c9dc5u;
    for (unsigned char c : text) {
        h ^= c;
        h *= 0x01000193u;
    }
    return h;
}

std::string traceText(const std::vector<CritterSprite>& sprites, const std::vector<Rect>& areas) {
    std::string out;
    char buf[64];
    for (const CritterSprite& s : sprites) {
        std::snprintf(buf, sizeof buf, "%d,%d,%d,%d,%d;", s.frame, s.x, s.y, s.flip ? 1 : 0, s.angle);
        out += buf;
    }
    out += '|';
    for (const Rect& r : areas) {
        std::snprintf(buf, sizeof buf, "%d,%d,%d,%d;", r.x, r.y, r.w, r.h);
        out += buf;
    }
    return out;
}

bool carAt(JsonArrayConst car, uint32_t tick, CarMood& out) {
    JsonObjectConst seg;
    for (JsonObjectConst s : car) {
        if ((s["at"] | 0) <= int(tick)) seg = s;
    }
    if (seg.isNull()) return false;
    const bool haveSpeed = !seg["speed"].isNull();
    out = carMood(true, seg["rpm"] | 0.0f, haveSpeed, seg["speed"] | 0.0f, seg["flash"] | false);
    return true;
}

CritterScreen screenOf(JsonObjectConst o) {
    CritterScreen s;
    s.w = int16_t(o["w"] | 466);
    s.h = int16_t(o["h"] | 466);
    s.round = o["round"] | true;
    return s;
}

}  // namespace

void test_frame_names() {
    TEST_ASSERT_EQUAL(38, critterFrameCount(Animal::Raccoon));
    TEST_ASSERT_EQUAL(35, critterFrameCount(Animal::Cat));
    TEST_ASSERT_EQUAL(38, critterFrameCount(Animal::Monkey));
    TEST_ASSERT_EQUAL(0, critterFrameCount(Animal::None));
    TEST_ASSERT_EQUAL(28, critterFrameIndex(Animal::Raccoon, "bin"));
    TEST_ASSERT_EQUAL(-1, critterFrameIndex(Animal::Cat, "bin"));
    TEST_ASSERT_EQUAL_STRING("hang4", critterFrameName(Animal::Monkey, 4));
    TEST_ASSERT_NULL(critterFrameName(Animal::Monkey, 99));
}

// The web's runs, step by step.
void test_replays_the_web() {
    const std::string text = readRepoFile("test/fixtures/critter_trace.json");
    JsonDocument doc;
    TEST_ASSERT_FALSE(deserializeJson(doc, text));
    for (JsonObjectConst c : doc["cases"].as<JsonArrayConst>()) {
        const Animal animal = animalOf(c["animal"] | "");
        const Sheet sheet = loadSheet(animal);
        const CritterScreen screen = screenOf(c["screen"]);
        std::vector<Rect> occupied;
        for (JsonObjectConst r : c["occupied"].as<JsonArrayConst>()) {
            occupied.push_back(Rect{int16_t(r["x"] | 0), int16_t(r["y"] | 0), int16_t(r["w"] | 0), int16_t(r["h"] | 0)});
        }
        const uint8_t size = c["size"] | kCritterDefaultSize;
        Critter critter;
        critter.begin(animal, screen, occupied, c["seed"] | 1u, sheet.boxes.data(), size);

        std::vector<CritterDot> decor;
        critter.decor(decor);
        TEST_ASSERT_EQUAL(c["decorCount"] | 0, decor.size());
        size_t di = 0;
        for (JsonArrayConst d : c["decor"].as<JsonArrayConst>()) {
            const CritterDot& dot = decor[di];
            TEST_ASSERT_FLOAT_WITHIN(0.01f, d[0].as<float>(), dot.x);
            TEST_ASSERT_FLOAT_WITHIN(0.01f, d[1].as<float>(), dot.y);
            TEST_ASSERT_FLOAT_WITHIN(0.01f, d[2].as<float>(), dot.r);
            TEST_ASSERT_EQUAL(d[3].as<int>(), dot.color);
            di += 25;
        }

        const std::string steps = c["steps"] | "";
        const uint32_t ticks = c["ticks"] | 0u;
        TEST_ASSERT_EQUAL(ticks * 8, steps.size());
        std::vector<CritterSprite> before, after;
        std::vector<Rect> areas;
        critter.sprites(before);
        JsonArrayConst snapshots = c["snapshots"].as<JsonArrayConst>();
        for (uint32_t t = 0; t < ticks; ++t) {
            for (JsonArrayConst j : c["jokes"].as<JsonArrayConst>()) {
                if ((j[0] | -1) == int(t)) TEST_ASSERT_TRUE(critter.startJoke(j[1] | ""));
            }
            CarMood mood;
            const bool car = carAt(c["car"].as<JsonArrayConst>(), t, mood);
            critter.step(car ? &mood : nullptr);
            critter.sprites(after);
            for (const CritterSprite& s : after) TEST_ASSERT_EQUAL_FLOAT(critterScale(size), s.scale);
            critterChangedAreas(before, after, screen, sheet.boxes.data(), areas);
            const std::string got = traceText(after, areas);
            char hex[9];
            std::snprintf(hex, sizeof hex, "%08x", unsigned(fnv(got)));
            if (steps.compare(t * 8, 8, hex) != 0) {
                std::string want = "(no snapshot)";
                for (JsonArrayConst s : snapshots) {
                    if ((s[0] | -1) <= int(t)) want = std::string("step ") + std::to_string(s[0].as<int>()) + ": " + (s[1] | "");
                }
                const std::string msg = std::string(c["animal"] | "") + " seed " + std::to_string(c["seed"] | 0) +
                                        ": differs at step " + std::to_string(t) + "\n  firmware: " + got +
                                        "\n  last web snapshot " + want;
                TEST_FAIL_MESSAGE(msg.c_str());
            }
            before = after;
        }
    }
}

// Every joke of every animal ends, the animal stays on the screen, and the changed areas
// hold every sprite that moved.
void test_jokes_end_and_areas_cover() {
    const char* const jokes[3][4] = {{"bin", "steal", nullptr, nullptr},
                                     {"butterfly", "laser", "roll", "sleep"},
                                     {"banana", "flip", "scratch", nullptr}};
    const Animal animals[3] = {Animal::Raccoon, Animal::Cat, Animal::Monkey};
    const CritterScreen screen;
    for (int ai = 0; ai < 3; ++ai) {
        const Sheet sheet = loadSheet(animals[ai]);
        for (int ji = 0; ji < 4 && jokes[ai][ji]; ++ji) {
            Critter c;
            c.begin(animals[ai], screen, {}, uint32_t(17 + ji), sheet.boxes.data());
            if (std::strcmp(jokes[ai][ji], "steal") == 0) {
                TEST_ASSERT_TRUE(c.startJoke("bin"));  // something to steal first
                for (int t = 0; t < 400; ++t) c.step(nullptr);
            }
            TEST_ASSERT_TRUE(c.startJoke(jokes[ai][ji]));
            std::vector<CritterSprite> before, after;
            std::vector<Rect> areas;
            c.sprites(before);
            int t = 0;
            for (; t < 600 && c.busy(); ++t) {
                c.step(nullptr);
                c.sprites(after);
                critterChangedAreas(before, after, screen, sheet.boxes.data(), areas);
                for (const CritterSprite& s : after) {
                    TEST_ASSERT_TRUE(s.frame >= 0 && size_t(s.frame) < critterFrameCount(animals[ai]));
                    if (std::find(before.begin(), before.end(), s) != before.end()) continue;
                    // A sprite that moved lies inside the changed areas (as far as it is on screen).
                    const Rect b = critterSpriteBox(s, sheet.boxes.data());
                    const int x0 = std::max<int>(0, b.x), y0 = std::max<int>(0, b.y);
                    const int x1 = std::min<int>(screen.w, b.right()), y1 = std::min<int>(screen.h, b.bottom());
                    if (x1 <= x0 || y1 <= y0) continue;
                    bool inside = false;
                    for (const Rect& r : areas) {
                        inside = inside || (x0 >= r.x && y0 >= r.y && x1 <= r.right() && y1 <= r.bottom());
                    }
                    TEST_ASSERT_TRUE_MESSAGE(inside, jokes[ai][ji]);
                }
                TEST_ASSERT_TRUE(areas.size() <= 6);
                before = after;
            }
            TEST_ASSERT_TRUE_MESSAGE(t < 600, jokes[ai][ji]);  // it ended
        }
        // Another animal's joke is refused.
        Critter c;
        c.begin(animals[ai], screen, {}, 1, sheet.boxes.data());
        TEST_ASSERT_FALSE(c.startJoke(ai == 2 ? "bin" : "banana"));
    }
}

// The animal keeps to the screen and to the free room, whatever happens.
void test_stays_on_screen() {
    const Animal animals[3] = {Animal::Raccoon, Animal::Cat, Animal::Monkey};
    const CritterScreen screen;
    for (Animal a : animals) {
        const Sheet sheet = loadSheet(a);
        Critter c;
        c.begin(a, screen, {Rect{100, 100, 266, 266}}, 5, sheet.boxes.data());
        std::vector<CritterSprite> sprites;
        for (int t = 0; t < 3000; ++t) {
            CarMood mood = carMood(true, float((t / 300) % 4 == 0 ? 900 : ((t / 300) % 4 == 2 ? 7000 : 3000)), true, 40,
                                   t % 500 < 10);
            c.step(&mood);
            c.sprites(sprites);
            TEST_ASSERT_TRUE(c.props() <= 10);
            // Everything stays near the screen (a thrown can or a butterfly flies off a little
            // before it is gone).
            for (const CritterSprite& s : sprites) {
                TEST_ASSERT_TRUE(s.frame >= 0);
                TEST_ASSERT_TRUE(s.x > -100 && s.x < 566 && s.y > -100 && s.y < 566);
            }
            // The animal itself (the first sprite, or the second behind the bin) stays inside
            // the circle.
            const CritterSprite& body = sprites.size() > 1 && a == Animal::Raccoon && sprites[0].frame == 28 ? sprites[1] : sprites[0];
            if (!sprites.empty()) {
                const float dx = body.x - 233, dy = body.y - 233;
                TEST_ASSERT_TRUE(std::sqrt(dx * dx + dy * dy) < 240);
            }
        }
    }
}

void test_car_mood() {
    CarMood m = carMood(false, 0, false, 0, false);
    TEST_ASSERT_TRUE(m.engine == CarMood::Engine::Off);
    m = carMood(true, 900, true, 0, false);
    TEST_ASSERT_TRUE(m.engine == CarMood::Engine::Idle);
    m = carMood(true, 900, true, 20, false);  // rolling in a high gear
    TEST_ASSERT_TRUE(m.engine == CarMood::Engine::Run);
    m = carMood(true, 6500, false, 0, true);
    TEST_ASSERT_TRUE(m.high && m.flash);
}

void test_merge_rects() {
    std::vector<Rect> r = {Rect{0, 0, 10, 10}, Rect{12, 0, 10, 10}, Rect{100, 100, 5, 5}};
    mergeRects(r);
    TEST_ASSERT_EQUAL(2, r.size());
    TEST_ASSERT_EQUAL(22, r[0].w);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_frame_names);
    RUN_TEST(test_replays_the_web);
    RUN_TEST(test_jokes_end_and_areas_cover);
    RUN_TEST(test_stays_on_screen);
    RUN_TEST(test_car_mood);
    RUN_TEST(test_merge_rects);
    return UNITY_END();
}
