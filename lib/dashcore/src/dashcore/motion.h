#pragma once

#include <cstdint>

#include "own_value.h"
#include "own_value_feed.h"
#include "value_table.h"

// From what an acceleration sensor measures, in its own directions, to the G-forces of the car
// (own_value.h Motion). The sensor can sit in the car at any angle. It is levelled once, while the
// car stands still on a flat place: what it measures then is gravity, and says which way is up. Which
// way is forwards it cannot measure, so that comes from the screen, which looks at the driver.
//
// Everything that is measured while standing still is taken off, not only gravity: the sensor is up to
// 0.1 g beside the truth, which is as much as a gentle bend.

namespace dash {

struct Vec3 {
    float x = 0, y = 0, z = 0;
};

inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(const Vec3& a, float f) { return {a.x * f, a.y * f, a.z * f}; }
inline float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross(const Vec3& a, const Vec3& b);
float length(const Vec3& a);
// Whether a sensor that is a bit beside the truth can measure this while it does not move.
bool isGravity(const Vec3& g);

// How the sensor sits on the board: directions of the screen in those of the sensor.
struct SensorOnBoard {
    Vec3 out;  // out of the screen, to who looks at it
    Vec3 top;  // to the top of the picture, as it is turned now
};
// `top` for a picture that is turned by `rotation` quarter turns clockwise on the panel, whose own top
// lies in the direction `panelTop`.
SensorOnBoard sensorOnBoard(const Vec3& out, const Vec3& panelTop, uint8_t rotation);

constexpr int kMaxMotionTurn = 180;  // degrees, to both sides

// The directions of the car in those of the sensor.
class MotionFrame {
public:
    MotionFrame() = default;
    // `rest`: what the sensor measures while the car stands still on a flat place, in g. `turn`: how far the
    // screen is turned away from looking straight back, in degrees seen from the driver's seat: to the
    // right is positive. A screen that lies almost flat looks up instead of back: then its lower edge
    // is taken to be towards the driver.
    MotionFrame(const Vec3& rest, float turn, const SensorOnBoard& board);

    bool valid() const { return valid_; }
    MotionReading forces(const Vec3& measured, uint32_t atMs) const;

private:
    bool valid_ = false;
    Vec3 rest_, right_, forward_;
};

// How much of the shaking is taken out (device.json "motion.filter").
enum class MotionFilter : uint8_t {
    Calm,   // follows the car: a number that can be read
    Quick,  // and also what is over in a moment
};
const char* motionFilterName(MotionFilter f);
bool motionFilterFromName(const char* name, MotionFilter& out);

// Takes the vibrations of the engine and the road out of what the sensor measures: twice a low-pass
// filter, so what comes twice as often is four times as weak. It never goes past what was measured.
class MotionSmoother {
public:
    // Another filter goes on from where it is.
    void setFilter(MotionFilter f) { filter_ = f; }
    void reset() { started_ = false; }
    Vec3 update(const Vec3& measured, uint32_t atMs);

    static float cutoffHz(MotionFilter f) { return f == MotionFilter::Calm ? 2.0f : 6.0f; }

private:
    MotionFilter filter_ = MotionFilter::Calm;
    bool started_ = false;
    uint32_t lastMs_ = 0;
    Vec3 first_, second_;
};

// Whether the car stands still, and what the sensor measures then: on average over the last two
// seconds, without the vibrations of the engine.
class StillWatch {
public:
    void add(const Vec3& measured, uint32_t atMs);
    void reset();
    // For two seconds nothing has moved.
    bool still() const;
    // Of those two seconds; only when they are full.
    bool full() const { return filled_ == kBlocks; }
    Vec3 mean() const;

    static constexpr uint32_t kWindowMs = 2000;
    // From side to side, in any direction. A car that is driven, and a hand that holds the dashboard, move more.
    static constexpr float kMaxMove = 0.03f;

private:
    static constexpr int kBlocks = 4;
    struct Block {
        Vec3 low, high, sum;
        uint32_t count = 0;
    };

    MotionSmoother smoother_;
    Block blocks_[kBlocks];
    Block now_;
    int next_ = 0, filled_ = 0;
    uint32_t blockSinceMs_ = 0;
};

// Whether levelling can be done now, and if not why.
enum class LevelProblem : uint8_t { None, NoSensor, Driving, Moves, NoGravity };
// `speed`: of the car in km/h when it comes in.
LevelProblem levelProblem(bool sensorWorks, const StillWatch& watch, const ValueReading& speed);
const char* levelProblemText(LevelProblem p);  // a whole sentence

// What the car did the most since the start or the last clear(), in each direction, in g.
class MotionPeaks {
public:
    enum Side : uint8_t { Right, Left, Forward, Back, Sides };  // where the car was pushed to: as Motion has it

    void update(const ValueReading& lateral, const ValueReading& longitudinal);
    float of(Side s) const { return most_[s]; }
    // Returns how many there were.
    size_t clear();

private:
    float most_[Sides] = {};
};

}  // namespace dash
