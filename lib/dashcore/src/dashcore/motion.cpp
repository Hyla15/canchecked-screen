#include "motion.h"

#include <algorithm>
#include <cmath>

#include "ms_time.h"
#include "text_util.h"

namespace dash {
namespace {

constexpr float kPi = 3.14159265f;

// Of the length of a direction: what is left of it on the ground when the screen looks up or down at more
// than about 70 degrees. The rest of the way it says too little about where the driver is.
constexpr float kLiesFlat = 0.34f;

Vec3 unit(const Vec3& a) {
    const float l = length(a);
    return l > 0 ? a * (1 / l) : Vec3{};
}

// What of `a` is level, with `up` of length 1.
Vec3 onTheGround(const Vec3& a, const Vec3& up) { return a - up * dot(a, up); }

Vec3 lowest(const Vec3& a, const Vec3& b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
Vec3 highest(const Vec3& a, const Vec3& b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }

}  // namespace

Vec3 cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float length(const Vec3& a) { return std::sqrt(dot(a, a)); }

bool isGravity(const Vec3& g) {
    const float l = length(g);
    return l >= 0.8f && l <= 1.2f;  // false for a NAN
}

SensorOnBoard sensorOnBoard(const Vec3& out, const Vec3& panelTop, uint8_t rotation) {
    const Vec3 panelRight = cross(panelTop, out);
    switch (rotation & 3) {
        case 1: return {out, panelRight};
        case 2: return {out, panelTop * -1};
        case 3: return {out, panelRight * -1};
        default: return {out, panelTop};
    }
}

MotionFrame::MotionFrame(const Vec3& rest, float turn, const SensorOnBoard& board) : rest_(rest) {
    const Vec3 up = unit(rest);
    if (length(up) == 0) return;
    Vec3 back = onTheGround(board.out, up);
    // Looking up from below, the top of the picture is the side of the driver.
    if (length(back) < kLiesFlat) back = onTheGround(board.top, up) * (dot(board.out, up) >= 0 ? -1.0f : 1.0f);
    back = unit(back);
    if (length(back) == 0) return;
    const float a = turn * kPi / 180;
    back = back * std::cos(a) - cross(up, back) * std::sin(a);
    forward_ = back * -1;
    right_ = cross(forward_, up);
    valid_ = true;
}

MotionReading MotionFrame::forces(const Vec3& measured, uint32_t atMs) const {
    const Vec3 a = measured - rest_;
    MotionReading out;
    out.atMs = atMs;
    const float lateral = dot(a, right_), longitudinal = dot(a, forward_);
    out.g[size_t(Motion::Lateral)] = lateral;
    out.g[size_t(Motion::Longitudinal)] = longitudinal;
    out.g[size_t(Motion::Total)] = std::hypot(lateral, longitudinal);  // no bumps, which go up and down
    return out;
}

const char* motionFilterName(MotionFilter f) { return f == MotionFilter::Quick ? "quick" : "calm"; }

bool motionFilterFromName(const char* name, MotionFilter& out) { return enumFromName(name, motionFilterName, 0, 2, out); }

Vec3 MotionSmoother::update(const Vec3& measured, uint32_t atMs) {
    if (!started_) {
        started_ = true;
        first_ = second_ = measured;
    } else {
        // Two filters after each other let half through at 0.64 of the frequency of each.
        const float seconds = float(std::min<uint32_t>(msAge(atMs, lastMs_), 1000)) / 1000;
        const float share = 1 - std::exp(-2 * kPi * cutoffHz(filter_) / 0.6436f * seconds);
        first_ = first_ + (measured - first_) * share;
        second_ = second_ + (first_ - second_) * share;
    }
    lastMs_ = atMs;
    return second_;
}

void StillWatch::reset() {
    smoother_.reset();
    now_ = Block{};
    next_ = filled_ = 0;
}

void StillWatch::add(const Vec3& measured, uint32_t atMs) {
    const Vec3 v = smoother_.update(measured, atMs);
    if (now_.count > 0 && msElapsed(atMs, blockSinceMs_, kWindowMs / kBlocks)) {
        blocks_[next_] = now_;
        next_ = (next_ + 1) % kBlocks;
        filled_ = std::min(filled_ + 1, kBlocks);
        now_ = Block{};
    }
    if (now_.count == 0) {
        blockSinceMs_ = atMs;
        now_.low = now_.high = v;
    }
    now_.low = lowest(now_.low, v);
    now_.high = highest(now_.high, v);
    now_.sum = now_.sum + v;
    ++now_.count;
}

bool StillWatch::still() const {
    if (!full()) return false;
    Vec3 low = blocks_[0].low, high = blocks_[0].high;
    const auto with = [&](const Block& b) {
        low = lowest(low, b.low);
        high = highest(high, b.high);
    };
    for (const Block& b : blocks_) with(b);
    if (now_.count > 0) with(now_);
    const Vec3 move = high - low;
    return std::max(move.x, std::max(move.y, move.z)) <= kMaxMove;
}

Vec3 StillWatch::mean() const {
    Vec3 sum;
    uint32_t count = 0;
    for (const Block& b : blocks_) {
        sum = sum + b.sum;
        count += b.count;
    }
    return count > 0 ? sum * (1 / float(count)) : sum;
}

LevelProblem levelProblem(bool sensorWorks, const StillWatch& watch, const ValueReading& speed) {
    if (!sensorWorks) return LevelProblem::NoSensor;
    if (speed.state == ValueState::Fresh && speed.value >= 1) return LevelProblem::Driving;
    if (!watch.still()) return LevelProblem::Moves;
    // Otherwise the car brakes or takes a bend very evenly, or the sensor is broken.
    return isGravity(watch.mean()) ? LevelProblem::None : LevelProblem::NoGravity;
}

const char* levelProblemText(LevelProblem p) {
    switch (p) {
        case LevelProblem::NoSensor: return "The motion sensor of the dashboard does not answer.";
        case LevelProblem::Driving: return "The car is driving. Stop on a flat place, and try again.";
        case LevelProblem::Moves:
            return "The dashboard moves. Let the car stand still for a few seconds on a flat place, without anyone getting in or out, and try again.";
        case LevelProblem::NoGravity:
            return "The sensor does not measure 1 g, as it should while the car stands still. Stop on a flat place, and try again.";
        case LevelProblem::None: break;
    }
    return "";
}

void MotionPeaks::update(const ValueReading& lateral, const ValueReading& longitudinal) {
    const auto keep = [&](const ValueReading& r, Side plus, Side minus) {
        if (r.state != ValueState::Fresh || !std::isfinite(r.value)) return;
        most_[plus] = std::max(most_[plus], r.value);
        most_[minus] = std::max(most_[minus], -r.value);
    };
    keep(lateral, Right, Left);
    keep(longitudinal, Forward, Back);
}

size_t MotionPeaks::clear() {
    const size_t n = size_t(std::count_if(most_, most_ + Sides, [](float g) { return g > 0; }));
    std::fill(most_, most_ + Sides, 0.0f);
    return n;
}

}  // namespace dash
