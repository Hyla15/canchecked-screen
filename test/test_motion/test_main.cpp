// Native tests for the G-forces of the dashboard's own sensor (dashcore/motion.h): levelling at any
// angle that the dashboard can have in a car, the filter, whether the car stands still, and what it did
// the most.

#include <unity.h>

#include <cmath>
#include <cstdio>
#include <string>

#include <dashcore/motion.h>

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

constexpr float kPi = 3.14159265f;
constexpr uint32_t kEveryMs = 10;  // as the motion task reads

float rad(float degrees) { return degrees * kPi / 180; }

// `v` turned by `degrees` around the axis `a` (of length 1), against the clock seen from its end.
Vec3 turned(const Vec3& v, const Vec3& a, float degrees) {
    const float c = std::cos(rad(degrees)), s = std::sin(rad(degrees));
    return v * c + cross(a, v) * s + a * (dot(a, v) * (1 - c));
}

// A car with a dashboard in it. Its directions: x to the right, y forwards, z up.
struct Car {
    // The sensor's own axes, as directions of the car. The picture's top and what comes out of the screen follow.
    Vec3 x{1, 0, 0}, y{0, 0, 1}, z{0, -1, 0};  // upright, looking straight back
    SensorOnBoard board{{0, 0, 1}, {0, 1, 0}};
    Vec3 offset{0.06f, -0.08f, 0.05f};  // what the sensor is beside the truth

    void turn(const Vec3& axis, float degrees) {
        for (Vec3* v : {&x, &y, &z}) *v = turned(*v, axis, degrees);
    }
    // Tilted back by so much: 90 lies flat, looking up.
    void tilt(float degrees) { turn(x, -degrees); }
    // Turned in its own plane, seen by who looks at it.
    void roll(float degrees) { turn(z, -degrees); }
    // What the sensor measures while the car accelerates so much, in g: that, and what holds it up.
    Vec3 measures(float right, float forward, float up = 0) const {
        const Vec3 a{right, forward, up + 1};
        return Vec3{dot(a, x), dot(a, y), dot(a, z)} + offset;
    }
    void check(const MotionFrame& f, const std::string& what) const {
        TEST_ASSERT_TRUE_MESSAGE(f.valid(), what.c_str());
        const struct {
            float right, forward, up;
        } moves[] = {{0, 0, 0}, {0.8f, 0, 0}, {-0.8f, 0, 0}, {0, 0.5f, 0}, {0, -1, 0}, {0.6f, -0.7f, 0}, {0, 0, 0.5f}, {0.3f, 0.2f, -0.4f}};
        for (const auto& m : moves) {
            const MotionReading r = f.forces(measures(m.right, m.forward, m.up), 123);
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.012f, m.right, r.g[size_t(Motion::Lateral)], what.c_str());
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.012f, m.forward, r.g[size_t(Motion::Longitudinal)], what.c_str());
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.012f, std::hypot(m.right, m.forward), r.g[size_t(Motion::Total)], what.c_str());
            TEST_ASSERT_EQUAL(123, r.atMs);
        }
    }
};

ValueReading reading(float v, ValueState state = ValueState::Fresh) {
    ValueReading r;
    r.state = state;
    r.value = v;
    return r;
}

// How much is left of a shake of `hz` after the filter, from its middle.
float leftOf(MotionFilter filter, float hz) {
    MotionSmoother s;
    s.setFilter(filter);
    float most = 0;
    for (uint32_t t = 0; t < 5000; t += kEveryMs) {
        const Vec3 v = s.update({std::sin(2 * kPi * hz * float(t) / 1000), 0, 0}, t);
        if (t > 3000) most = std::max(most, std::fabs(v.x));
    }
    return most;
}

}  // namespace

void test_upright_and_looking_straight_back() {
    Car car;
    car.offset = {};
    car.check(MotionFrame(car.measures(0, 0), 0, car.board), "upright");
}

// The error of the sensor itself turns "up" by a few degrees at most: hence the room in check().
void test_at_any_tilt_and_roll() {
    for (const float tilt : {-60.0f, -20.0f, 0.0f, 15.0f, 45.0f, 65.0f}) {
        for (const float roll : {0.0f, 37.0f, 90.0f, 180.0f, -110.0f}) {
            Car car;
            car.offset = {};
            car.tilt(tilt);
            car.roll(roll);
            char what[64];
            snprintf(what, sizeof what, "tilt %.0f, roll %.0f", tilt, roll);
            car.check(MotionFrame(car.measures(0, 0), 0, car.board), what);
        }
    }
}

void test_flat_with_the_lower_edge_to_the_driver() {
    for (const float tilt : {75.0f, 90.0f, 100.0f, -75.0f, -90.0f}) {  // on the tunnel, and against the roof
        Car car;
        car.offset = {};
        car.tilt(tilt);
        char what[32];
        snprintf(what, sizeof what, "tilt %.0f", tilt);
        car.check(MotionFrame(car.measures(0, 0), 0, car.board), what);
    }
}

// Turned on its base to the right, as the driver sees it, or to the left.
void test_a_screen_that_is_turned() {
    for (const float turn : {-90.0f, -25.0f, 10.0f, 25.0f, 90.0f, 180.0f}) {
        for (const float tilt : {0.0f, 20.0f, 60.0f, 90.0f}) {
            Car car;
            car.offset = {};
            car.tilt(tilt);
            car.turn({0, 0, 1}, turn);
            char what[48];
            snprintf(what, sizeof what, "turned %.0f, tilt %.0f", turn, tilt);
            car.check(MotionFrame(car.measures(0, 0), turn, car.board), what);
        }
    }
}

void test_which_way_a_turned_screen_looks() {
    Car car;
    car.offset = {};
    car.turn({0, 0, 1}, 30);
    TEST_ASSERT_TRUE(car.z.x > 0.4f && car.z.y < 0);  // back, and to the right side of the car
    // Without the correction, braking looks partly like a bend.
    const MotionReading r = MotionFrame(car.measures(0, 0), 0, car.board).forces(car.measures(0, -1), 0);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -std::cos(rad(30)), r.g[size_t(Motion::Longitudinal)]);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.5f, std::fabs(r.g[size_t(Motion::Lateral)]));
}

void test_what_the_sensor_is_beside_the_truth_is_taken_off() {
    Car car;
    car.tilt(20);
    const MotionFrame f(car.measures(0, 0), 0, car.board);
    const MotionReading still = f.forces(car.measures(0, 0), 0);
    for (const float g : still.g) TEST_ASSERT_FLOAT_WITHIN(1e-5f, 0, g);
    // Which way is up is a few degrees off by it (0.1 g is 6 degrees), and with that the other directions.
    const MotionReading bend = f.forces(car.measures(0.8f, 0), 0);
    TEST_ASSERT_FLOAT_WITHIN(0.02f, 0.8f, bend.g[size_t(Motion::Lateral)]);
    TEST_ASSERT_FLOAT_WITHIN(0.8f * 0.1f, 0, bend.g[size_t(Motion::Longitudinal)]);
}

void test_a_picture_that_is_turned_on_the_panel() {
    const Vec3 out{0, 0, 1}, top{0, 1, 0};
    const Vec3 want[] = {{0, 1, 0}, {1, 0, 0}, {0, -1, 0}, {-1, 0, 0}};
    for (uint8_t r = 0; r < 4; ++r) {
        const SensorOnBoard b = sensorOnBoard(out, top, r);
        TEST_ASSERT_FLOAT_WITHIN(1e-6f, want[r].x, b.top.x);
        TEST_ASSERT_FLOAT_WITHIN(1e-6f, want[r].y, b.top.y);
        TEST_ASSERT_FLOAT_WITHIN(1e-6f, 1, b.out.z);
    }
}

void test_without_gravity_there_is_no_up() {
    TEST_ASSERT_FALSE(MotionFrame().valid());
    TEST_ASSERT_FALSE(MotionFrame({0, 0, 0}, 0, {{0, 0, 1}, {0, 1, 0}}).valid());
    TEST_ASSERT_TRUE(isGravity({0.6f, -0.6f, 0.6f}));
    TEST_ASSERT_FALSE(isGravity({}));
    TEST_ASSERT_FALSE(isGravity({1, 1, 0}));
    TEST_ASSERT_FALSE(isGravity({NAN, 0, 1}));
}

void test_the_filter_follows_the_car_and_not_the_engine() {
    for (const MotionFilter f : {MotionFilter::Calm, MotionFilter::Quick}) {
        TEST_ASSERT_FLOAT_WITHIN(0.06f, 0.71f, leftOf(f, MotionSmoother::cutoffHz(f)));
        TEST_ASSERT_TRUE(leftOf(f, 0.25f) > 0.98f);
    }
    // An engine that idles at 850 rpm: once and twice per turn. Each of the two filters lets
    // 1 / sqrt(1 + (f / its own frequency)^2) through; the sensor's own filter comes on top of this.
    for (const MotionFilter f : {MotionFilter::Calm, MotionFilter::Quick}) {
        for (const float hz : {14.0f, 28.0f}) {
            const float times = hz * 0.6436f / MotionSmoother::cutoffHz(f);
            TEST_ASSERT_FLOAT_WITHIN(0.03f, 1 / (1 + times * times), leftOf(f, hz));
        }
    }
    TEST_ASSERT_TRUE(leftOf(MotionFilter::Calm, 28) < 0.02f);
    TEST_ASSERT_TRUE(leftOf(MotionFilter::Quick, 28) < 0.15f);
}

void test_the_filter_gets_there_and_never_past_it() {
    for (const MotionFilter f : {MotionFilter::Calm, MotionFilter::Quick}) {
        MotionSmoother s;
        s.setFilter(f);
        TEST_ASSERT_EQUAL_FLOAT(1, s.update({1, 0, 0}, 0).x);  // begins where it is
        float most = 0;
        uint32_t reached = 0;
        for (uint32_t t = kEveryMs; t <= 2000; t += kEveryMs) {
            const float x = s.update({0, 1, 0}, t).y;
            most = std::max(most, x);
            if (reached == 0 && x >= 0.9f) reached = t;
        }
        TEST_ASSERT_TRUE(most <= 1.0f);
        TEST_ASSERT_TRUE(reached > 0 && reached <= (f == MotionFilter::Calm ? 250u : 90u));
    }
    // Readings that came late count for as long as they took.
    MotionSmoother slow, fast;
    slow.update({}, 0);
    fast.update({}, 0);
    for (uint32_t t = 10; t <= 400; t += 10) fast.update({1, 0, 0}, t);
    for (uint32_t t = 40; t <= 400; t += 40) slow.update({1, 0, 0}, t);
    TEST_ASSERT_FLOAT_WITHIN(0.02f, fast.update({1, 0, 0}, 400).x, slow.update({1, 0, 0}, 400).x);
}

void test_still_with_a_running_engine_but_not_while_driving() {
    StillWatch w;
    uint32_t t = 1000;
    const auto feed = [&](uint32_t ms, float shake, float shakeHz, float sway, float swayHz) {
        for (const uint32_t until = t + ms; t < until; t += kEveryMs) {
            const float s = float(t) / 1000;
            w.add({0.1f + shake * std::sin(2 * kPi * shakeHz * s), 0.2f, 0.97f + sway * std::sin(2 * kPi * swayHz * s)}, t);
        }
    };
    feed(1500, 0, 1, 0, 1);
    TEST_ASSERT_FALSE(w.still());  // not long enough yet
    feed(1500, 0, 1, 0, 1);
    TEST_ASSERT_TRUE(w.still());
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.97f, w.mean().z);
    feed(4000, 0.15f, 28, 0, 1);  // the engine idles
    TEST_ASSERT_TRUE(w.still());
    TEST_ASSERT_FLOAT_WITHIN(0.002f, 0.1f, w.mean().x);
    feed(3000, 0.15f, 28, 0.04f, 0.6f);  // and now it drives
    TEST_ASSERT_FALSE(w.still());
    feed(1500, 0, 1, 0, 1);
    TEST_ASSERT_FALSE(w.still());
    feed(1500, 0, 1, 0, 1);
    TEST_ASSERT_TRUE(w.still());
    w.reset();
    TEST_ASSERT_FALSE(w.still());
}

void test_why_it_cannot_be_levelled() {
    const auto watch = [](const Vec3& v) {
        StillWatch w;
        for (uint32_t t = 0; t < 3000; t += kEveryMs) w.add(v, t);
        return w;
    };
    const StillWatch still = watch({0, 0, 1.08f});
    const ValueReading none;
    TEST_ASSERT_TRUE(levelProblem(true, still, none) == LevelProblem::None);
    TEST_ASSERT_TRUE(levelProblem(true, still, reading(0)) == LevelProblem::None);
    TEST_ASSERT_TRUE(levelProblem(true, still, reading(80, ValueState::Stale)) == LevelProblem::None);
    TEST_ASSERT_TRUE(levelProblem(false, still, none) == LevelProblem::NoSensor);
    TEST_ASSERT_TRUE(levelProblem(true, still, reading(50)) == LevelProblem::Driving);
    TEST_ASSERT_TRUE(levelProblem(true, StillWatch{}, none) == LevelProblem::Moves);
    TEST_ASSERT_TRUE(levelProblem(true, watch({0.9f, 0, 1}), none) == LevelProblem::NoGravity);
    TEST_ASSERT_TRUE(levelProblem(true, watch({}), none) == LevelProblem::NoGravity);
    for (const LevelProblem p : {LevelProblem::NoSensor, LevelProblem::Driving, LevelProblem::Moves, LevelProblem::NoGravity}) {
        TEST_ASSERT_TRUE(std::string(levelProblemText(p)).size() > 20);
    }
    TEST_ASSERT_EQUAL_STRING("", levelProblemText(LevelProblem::None));
}

void test_filter_names() {
    MotionFilter f = MotionFilter::Quick;
    TEST_ASSERT_TRUE(motionFilterFromName("calm", f) && f == MotionFilter::Calm);
    TEST_ASSERT_TRUE(motionFilterFromName("quick", f) && f == MotionFilter::Quick);
    TEST_ASSERT_FALSE(motionFilterFromName("slow", f));
    TEST_ASSERT_FALSE(motionFilterFromName(nullptr, f));
}

void test_the_most_in_each_direction() {
    MotionPeaks p;
    p.update(reading(0.4f), reading(-0.9f));
    p.update(reading(-0.7f), reading(0.3f));
    p.update(reading(0.2f), reading(0.1f));
    p.update(reading(3, ValueState::Stale), reading(3, ValueState::Missing));
    p.update(reading(NAN), reading(0));
    TEST_ASSERT_EQUAL_FLOAT(0.4f, p.of(MotionPeaks::Right));
    TEST_ASSERT_EQUAL_FLOAT(0.7f, p.of(MotionPeaks::Left));
    TEST_ASSERT_EQUAL_FLOAT(0.3f, p.of(MotionPeaks::Forward));
    TEST_ASSERT_EQUAL_FLOAT(0.9f, p.of(MotionPeaks::Back));
    TEST_ASSERT_EQUAL(4, p.clear());
    TEST_ASSERT_EQUAL(0, p.clear());
    TEST_ASSERT_EQUAL_FLOAT(0, p.of(MotionPeaks::Back));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_upright_and_looking_straight_back);
    RUN_TEST(test_at_any_tilt_and_roll);
    RUN_TEST(test_flat_with_the_lower_edge_to_the_driver);
    RUN_TEST(test_a_screen_that_is_turned);
    RUN_TEST(test_which_way_a_turned_screen_looks);
    RUN_TEST(test_what_the_sensor_is_beside_the_truth_is_taken_off);
    RUN_TEST(test_a_picture_that_is_turned_on_the_panel);
    RUN_TEST(test_without_gravity_there_is_no_up);
    RUN_TEST(test_the_filter_follows_the_car_and_not_the_engine);
    RUN_TEST(test_the_filter_gets_there_and_never_past_it);
    RUN_TEST(test_still_with_a_running_engine_but_not_while_driving);
    RUN_TEST(test_why_it_cannot_be_levelled);
    RUN_TEST(test_filter_names);
    RUN_TEST(test_the_most_in_each_direction);
    return UNITY_END();
}
