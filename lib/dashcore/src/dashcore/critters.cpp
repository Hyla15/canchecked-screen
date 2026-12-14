#include "critters.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <deque>
#include <initializer_list>
#include <string>

// A step-by-step port of web/js/model/critters.js: the same numbers (doubles, as JavaScript),
// the same random draws in the same order. Where JavaScript evaluates the arguments of a call
// from left to right, the random numbers are drawn into locals first (C++ does not promise an
// order).

namespace dash {
namespace {

// ---- frames (web/js/model/critter_frames.js FRAMES; test/js/critters.test.mjs compares) ----

const char* const kRaccoonFrames[] = {
    "walk0", "walk1", "walk2", "walk3", "walk4", "walk5", "sneak0", "sneak1", "sneak2", "sneak3", "sneak4",
    "sneak5", "run0", "run1", "run2", "run3", "sit", "look0", "look1", "sleep0", "sleep1", "startle",
    "hold0", "hold1", "dive0", "dive1", "peek0", "peek1", "bin", "can0", "can1", "can2", "can3", "bone",
    "zzz0", "zzz1", "zzz2", "bang",
};
const char* const kCatFrames[] = {
    "walk0", "walk1", "walk2", "walk3", "walk4", "walk5", "run0", "run1", "run2", "run3", "sit", "look0",
    "look1", "sleep0", "sleep1", "startle", "hold0", "hold1", "crouch0", "crouch1", "leap", "land", "roll0",
    "roll1", "roll2", "roll3", "wash0", "wash1", "fly0", "fly1", "dot", "zzz0", "zzz1", "zzz2", "bang",
};
const char* const kMonkeyFrames[] = {
    "hang0", "hang1", "hang2", "hang3", "hang4", "hang5", "hang6", "hang7", "hang8", "eat0", "eat1", "toss",
    "flip0", "flip1", "flip2", "flip3", "flip4", "flip5", "flip6", "flip7", "scratch0", "scratch1", "sleep0",
    "sleep1", "startle", "hold0", "hold1", "reach", "banana", "peel0", "peel1", "peel2", "peel3", "huh",
    "zzz0", "zzz1", "zzz2", "bang",
};

const char* const* framesOf(Animal a, size_t& n) {
    switch (a) {
        case Animal::Raccoon: n = sizeof kRaccoonFrames / sizeof kRaccoonFrames[0]; return kRaccoonFrames;
        case Animal::Cat: n = sizeof kCatFrames / sizeof kCatFrames[0]; return kCatFrames;
        case Animal::Monkey: n = sizeof kMonkeyFrames / sizeof kMonkeyFrames[0]; return kMonkeyFrames;
        case Animal::None: break;
    }
    n = 0;
    return nullptr;
}

constexpr double kPi = 3.14159265358979323846;
constexpr double kDeg = kPi / 180;
constexpr int kAnchorFeet[2] = {24, 45};
constexpr int kAnchorHand[2] = {24, 3};
constexpr int kAnchorMid[2] = {24, 24};
constexpr int kHangStep = 10;

constexpr int kJokeTicks[2] = {200, 600};       // a joke every 20 to 60 s
constexpr int kFirstJokeTicks[2] = {40, 90};    // the first one soon after the page appears
constexpr int kDozeTicks = 30;                  // engine off or idling this long: it dozes off
constexpr int kStartleTicks = 10;               // startled at least this long
constexpr size_t kMaxProps = 10;
constexpr double kBinDeg = 22;
constexpr double kHangDrop = (kAnchorMid[1] - kAnchorHand[1]) * kCritterScale;
constexpr double kBinTop = 54;
constexpr double kPeekRise = 32;
constexpr double kVineU[2] = {0.14, 0.86};

constexpr int16_t kHidden = -1;  // nothing shown (in the bin)
constexpr int16_t kHang = -2;    // hanging: the lean picks the frame

double groundDeg(Animal a) { return a == Animal::Raccoon ? 44 : 62; }

double clampd(double v, double lo, double hi) { return std::max(lo, std::min(hi, v)); }
double jsRound(double v) { return std::floor(v + 0.5); }
double sgn(double v) { return v > 0 ? 1 : (v < 0 ? -1 : 0); }

struct World {
    double w = 466, h = 466;
    bool round = true;
    double cx = 233, cy = 233, R = 233, ground = 227;
};

// The animal's world: the screen as it sees it, `k` times smaller for an animal `k` times
// larger than the default (critterScale / kCritterScale).
World worldOf(const CritterScreen& s, double k = 1) {
    World W;
    W.w = (s.w > 0 ? s.w : 466) / k;
    W.h = (s.h > 0 ? s.h : 466) / k;
    W.round = s.round;
    W.R = std::min(W.w, W.h) / 2;
    W.cx = W.w / 2;
    W.cy = W.h / 2;
    W.ground = W.R - 6;
    return W;
}

struct Ground {
    double x, y, angle, ux, uy;
};

// The ground at `p` pixels from the bottom middle (positive: to the right).
Ground groundAt(const World& W, double p) {
    if (W.round) {
        const double a = p / W.ground;
        const double s = std::sin(a);
        const double c = std::cos(a);
        return {W.cx + W.ground * s, W.cy + W.ground * c, -a / kDeg, -s, -c};
    }
    return {W.cx + p, W.h - 6, 0, 0, -1};
}

double groundParam(const World& W, double x, double y) {
    return W.round ? std::atan2(x - W.cx, y - W.cy) * W.ground : x - W.cx;
}

struct Vine {
    double x0 = 0, x1 = 0, y = 0, sag = 0;
};

Vine vineOf(const World& W, double top) {
    Vine V;
    V.x0 = 8;
    V.x1 = W.w - 8;
    if (W.round) {
        const double dy = W.cy - top;
        const double dx = std::sqrt(std::max(0.0, W.R * W.R - dy * dy)) - 4;
        V.x0 = W.cx - dx;
        V.x1 = W.cx + dx;
    }
    V.y = top;
    V.sag = clampd((V.x1 - V.x0) * 0.1, 14, 40);
    return V;
}

void vineAt(const Vine& V, double u, double& x, double& y) {
    x = V.x0 + (V.x1 - V.x0) * u;
    y = V.y + 4 * V.sag * u * (1 - u);
}

struct Box {
    double x, y, w, h;
};

double overlapArea(const Box& r, const std::vector<Box>& rects) {
    double sum = 0;
    for (const Box& o : rects) {
        const double w = std::min(r.x + r.w, o.x + o.w) - std::max(r.x, o.x);
        const double h = std::min(r.y + r.h, o.y + o.h) - std::max(r.y, o.y);
        if (w > 0 && h > 0) sum += w * h;
    }
    return sum;
}

Box groundBox(const World& W, double p) {
    const Ground g = groundAt(W, p);
    return {g.x + g.ux * 28 - 36, g.y + g.uy * 28 - 30, 72, 60};
}

Box hangBox(const Vine& V, double u) {
    double x, y;
    vineAt(V, u, x, y);
    return {x - 28, y - 4, 56, 92};
}

Vine chooseVine(const World& W, const std::vector<Box>& occupied) {
    Vine best;
    double bestScore = 0;
    bool have = false;
    for (double top = jsRound(W.R * 0.22); top <= jsRound(W.R * 0.5); top += 8) {
        const Vine V = vineOf(W, top);
        double score = 0;
        for (double u = kVineU[0]; u <= kVineU[1] + 1e-9; u += 0.08) score += overlapArea(hangBox(V, u), occupied);
        if (!have || score < bestScore - 1) {
            best = V;
            bestScore = score;
            have = true;
        }
    }
    return best;
}

enum class Op : uint8_t { Go, Hold, Jump, Leap, Face, Ev };
enum class Gait : uint8_t { Walk, Sneak, Run };
enum class EvName : uint8_t { Behind, Joke, Toss, Take, Eat, Butterfly, FlyOff, Dot };
enum class Kind : uint8_t { Can, Bone, Peel, Zzz, Fly, Dot };
enum class Want : uint8_t { Normal, Doze, Hold, Startle };
enum class FlyMode : uint8_t { Arrive, Hover, Escape };

double gaitSpeed(Gait g) { return g == Gait::Sneak ? 3 : (g == Gait::Run ? 9 : 4); }

struct Step {
    Op op = Op::Hold;
    // Go
    double to = 0;
    Gait gait = Gait::Walk;
    double speed = 4;
    // Hold, Jump (one frame), Leap
    int16_t frames[8] = {};
    uint8_t nframes = 0;
    int every = 1;
    int ticks = 0;
    double height = 0;
    bool hasSwing = false;
    double swing = 0;
    int zzz = 0;
    // every step
    bool lock = false;
    double lift = 0;
    int16_t over = -1;
    // Face
    int dir = 0;
    // Ev
    EvName ev = EvName::Joke;
    bool argBool = false;
    Kind argKind = Kind::Can;
    int argId = 0;
    bool argNull = false;
    double argNum = 0;
    int argDir = 0;
    // running
    int k = 0;
    double from = 0;
    bool done = false;
};

struct Prop {
    Kind kind = Kind::Can;
    int id = 0;
    int k = 0;
    double x = 0, y = 0, vx = 0, vy = 0, angle = 0, spin = 0;
    int16_t frames[4] = {};
    uint8_t nframes = 0;
    int16_t frame = 0;
    int16_t restFrame = -1;
    bool rest = false;
    int restLeft = 0;
    bool gone = false;
    double p = 0, to = 0;  // where along the ground (landed things, the laser dot)
    FlyMode mode = FlyMode::Arrive;
    double sx = 0, sy = 0, hx = 0, hy = 0;
    int dir = 1;
};

}  // namespace

struct Critter::State {
    double k = 1;  // the animal's size against the default: screen = world * k
    Animal animal = Animal::None;
    World W;
    std::vector<Box> occupied;
    uint32_t seed = 1;
    const CritterBox* boxes = nullptr;
    uint32_t t = 0;
    std::deque<Step> queue;
    bool hasCur = false;
    Step cur;
    std::vector<Prop> props;
    Want want = Want::Normal;
    int quiet = 0;
    double startleUntil = 0;
    double nextJoke = 0;
    std::string lastJoke;
    int propSeq = 0;
    bool hasVine = false;
    Vine vine;
    bool hasBin = false;
    double binP = 0;

    struct {
        double p = 0, u = 0.5, lift = 0;
        int face = 1;
        int16_t frame = 0;
        double lean = 0;
        bool behind = false, hidden = false;
        bool air = false;
        double airX = 0, airY = 0;
        int16_t over = -1;
        int16_t carry = -1;
        unsigned gait = 0;
    } a;

    int16_t idx(const char* name) const { return int16_t(critterFrameIndex(animal, name)); }

    uint32_t next() {
        uint32_t x = seed;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        seed = x ? x : 1;
        return seed;
    }
    int rand(int lo, int hi) { return lo + int(next() % uint32_t(hi - lo + 1)); }
    bool chance(uint32_t pct) { return next() % 100 < pct; }

    double groundRange() const {
        return W.round ? W.ground * groundDeg(animal) * kDeg : std::max(0.0, W.w / 2 - 56);
    }

    // ---- spots ----

    double pickSpot(double from, double away) {
        struct Cand {
            double at, area;
        };
        std::vector<Cand> cands;
        if (animal == Animal::Monkey) {
            for (double u = kVineU[0]; u <= kVineU[1] + 1e-9; u += 0.04) {
                if (std::fabs(u - from) * (vine.x1 - vine.x0) >= away) cands.push_back({u, overlapArea(hangBox(vine, u), occupied)});
            }
        } else {
            const double range = groundRange();
            for (double p = -range; p <= range + 1e-9; p += 10) {
                if (std::fabs(p - from) >= away) cands.push_back({p, overlapArea(groundBox(W, p), occupied)});
            }
        }
        if (cands.empty()) return from;
        double best = cands[0].area;
        for (const Cand& c : cands) best = std::min(best, c.area);
        std::vector<double> good;
        for (const Cand& c : cands) {
            if (c.area <= best + 600) good.push_back(c.at);
        }
        return good[next() % good.size()];
    }

    // ---- steps ----

    Step go(double to, Gait gait, double speed = -1) {
        Step s;
        s.op = Op::Go;
        s.to = to;
        s.gait = gait;
        s.speed = speed >= 0 ? speed : gaitSpeed(gait);
        return s;
    }
    Step hold(std::initializer_list<const char*> frames, int every, int ticks) {
        Step s;
        s.op = Op::Hold;
        for (const char* f : frames) {
            if (s.nframes < 8) s.frames[s.nframes++] = f == nullptr ? kHidden : (std::strcmp(f, "hang") == 0 ? kHang : idx(f));
        }
        s.every = every;
        s.ticks = ticks;
        return s;
    }
    Step holdSwing(std::initializer_list<const char*> frames, int every, int ticks, double swing) {
        Step s = hold(frames, every, ticks);
        s.hasSwing = true;
        s.swing = swing;
        return s;
    }
    Step holdZzz(std::initializer_list<const char*> frames, int every, int ticks, int zzz) {
        Step s = hold(frames, every, ticks);
        s.zzz = zzz;
        return s;
    }
    Step holdOver(std::initializer_list<const char*> frames, int every, int ticks, const char* over) {
        Step s = hold(frames, every, ticks);
        s.over = idx(over);
        return s;
    }
    Step locked(Step s, double lift = 0) {
        s.lock = true;
        s.lift = lift;
        return s;
    }
    Step jump(double to, double height, int ticks, const char* frame) {
        Step s;
        s.op = Op::Jump;
        s.to = to;
        s.height = height;
        s.ticks = ticks;
        s.frames[0] = idx(frame);
        s.nframes = 1;
        s.lock = true;
        return s;
    }
    Step leap(double to, double height, int ticks, std::initializer_list<const char*> frames) {
        Step s = hold(frames, 1, ticks);
        s.op = Op::Leap;
        s.to = to;
        s.height = height;
        s.lock = true;
        return s;
    }
    Step face(int dir) {
        Step s;
        s.op = Op::Face;
        s.dir = dir;
        return s;
    }
    Step ev(EvName name, bool lock = false) {
        Step s;
        s.op = Op::Ev;
        s.ev = name;
        s.lock = lock;
        return s;
    }
    Step evBehind(bool on) {
        Step s = ev(EvName::Behind, true);
        s.argBool = on;
        return s;
    }
    Step evToss(Kind kind, bool lock) {
        Step s = ev(EvName::Toss, lock);
        s.argKind = kind;
        return s;
    }
    Step evDot(bool none, double at) {
        Step s = ev(EvName::Dot);
        s.argNull = none;
        s.argNum = at;
        return s;
    }

    void push(const Step& s) { queue.push_back(s); }

    bool isLocked() const { return (hasCur && cur.lock) || (!hasCur && !queue.empty() && queue.front().lock); }

    // ---- the car ----

    Want wantOf(const CarMood* car) {
        if (car == nullptr) return Want::Normal;
        if (car->flash) startleUntil = double(t) + kStartleTicks;
        if (double(t) < startleUntil) return Want::Startle;
        if (car->high) return Want::Hold;
        if (car->engine == CarMood::Engine::Off || car->engine == CarMood::Engine::Idle) {
            quiet++;
            if (quiet >= kDozeTicks || want == Want::Doze) return Want::Doze;
        } else {
            quiet = 0;
        }
        return Want::Normal;
    }

    void changeWant(Want w) {
        const Want from = want;
        want = w;
        queue.clear();
        hasCur = false;
        a.over = -1;
        a.lift = 0;
        a.behind = false;
        a.hidden = false;
        a.carry = -1;
        for (Prop& p : props) {
            if (p.kind == Kind::Fly) p.mode = FlyMode::Escape;
            if (p.kind == Kind::Dot) p.gone = true;
        }
        removeGone();
        if (from == Want::Doze && w == Want::Normal) {
            if (animal == Animal::Monkey) {
                push(holdSwing({"hang"}, 1, 14, 8));
            } else {
                push(hold({"look1"}, 1, 3));
                push(hold({"look0"}, 1, 8));
                push(hold({"sit"}, 1, 6));
            }
        }
    }

    void removeGone() {
        props.erase(std::remove_if(props.begin(), props.end(), [](const Prop& p) { return p.gone; }), props.end());
    }

    void step(const CarMood* car) {
        t++;
        const Want w = wantOf(car);
        if (w != want && !isLocked()) changeWant(w);
        for (int guard = 0; guard < 24; ++guard) {
            if (!hasCur) {
                if (queue.empty()) plan();
                if (queue.empty()) break;
                cur = queue.front();
                queue.pop_front();
                hasCur = true;
                cur.k = 0;
                startStep(cur);
            }
            const bool used = runStep(cur);
            if (cur.done) hasCur = false;
            if (used) break;
        }
        stepProps();
    }

    void startStep(Step& s) {
        a.over = s.over;
        a.lift = s.lift;
        if (s.op == Op::Jump) s.from = a.p;
        if (s.op == Op::Leap) s.from = a.u;
    }

    bool runStep(Step& s) {
        switch (s.op) {
            case Op::Go: {
                const bool monkey = animal == Animal::Monkey;
                const double scale = monkey ? 1 / (vine.x1 - vine.x0) : 1;
                const double at = monkey ? a.u : a.p;
                const double d = s.to - at;
                const double stepLen = s.speed * scale;
                if (std::fabs(d) > 1e-9) a.face = d > 0 ? 1 : -1;
                const double nextAt = std::fabs(d) <= stepLen ? s.to : at + sgn(d) * stepLen;
                if (monkey) {
                    a.u = nextAt;
                    a.lean = -a.face * 12 + 14 * std::sin((2 * kPi * s.k) / 10);
                    a.frame = kHang;
                } else {
                    a.p = nextAt;
                    static const char* const kWalk[] = {"walk0", "walk1", "walk2", "walk3", "walk4", "walk5"};
                    static const char* const kSneak[] = {"sneak0", "sneak1", "sneak2", "sneak3", "sneak4", "sneak5"};
                    static const char* const kRun[] = {"run0", "run1", "run2", "run3"};
                    const char* const* frames = s.gait == Gait::Sneak ? kSneak : (s.gait == Gait::Run ? kRun : kWalk);
                    const unsigned n = s.gait == Gait::Run ? 4 : 6;
                    a.frame = idx(frames[a.gait++ % n]);
                }
                s.k++;
                if (nextAt == s.to) s.done = true;
                return true;
            }
            case Op::Hold: {
                a.frame = s.frames[(s.k / s.every) % s.nframes];
                a.hidden = a.frame == kHidden;
                if (s.hasSwing) {
                    a.lean = s.swing * std::cos((2 * kPi * s.k) / 14) * (1 - double(s.k) / std::max(1, s.ticks));
                } else if (a.frame == kHang) {
                    a.lean = 0;
                }
                if (s.zzz && s.k % s.zzz == 0) spawnZzz();
                s.k++;
                if (s.ticks >= 0 && s.k >= s.ticks) s.done = true;
                return true;
            }
            case Op::Jump: {
                s.k++;
                const double f = double(s.k) / s.ticks;
                a.p = s.from + (s.to - s.from) * f;
                if (s.to != s.from) a.face = s.to > s.from ? 1 : -1;
                a.lift = s.height * 4 * f * (1 - f);
                a.frame = s.frames[0];
                if (s.k >= s.ticks) {
                    a.lift = 0;
                    s.done = true;
                }
                return true;
            }
            case Op::Leap: {
                s.k++;
                const double f = double(s.k) / s.ticks;
                double x0, y0, x1, y1;
                vineAt(vine, s.from, x0, y0);
                vineAt(vine, s.to, x1, y1);
                if (s.to != s.from) a.face = s.to > s.from ? 1 : -1;
                a.air = true;
                a.airX = x0 + (x1 - x0) * f;
                a.airY = y0 + (y1 - y0) * f + kHangDrop - s.height * 4 * f * (1 - f);
                a.frame = s.frames[((s.k - 1) / s.every) % s.nframes];
                if (s.k >= s.ticks) {
                    a.air = false;
                    a.u = s.to;
                    a.frame = kHang;
                    s.done = true;
                }
                return true;
            }
            case Op::Face:
                if (s.dir) a.face = s.dir;
                s.done = true;
                return false;
            case Op::Ev:
                event(s);
                s.done = true;
                return false;
        }
        s.done = true;
        return false;
    }

    void event(const Step& s) {
        switch (s.ev) {
            case EvName::Behind: a.behind = s.argBool; break;
            case EvName::Joke: nextJoke = double(t) + rand(kJokeTicks[0], kJokeTicks[1]); break;
            case EvName::Toss: toss(s.argKind); break;
            case EvName::Take:
                for (size_t i = 0; i < props.size(); ++i) {
                    if (props[i].id != s.argId) continue;
                    a.carry = props[i].restFrame;
                    props.erase(props.begin() + long(i));
                    break;
                }
                break;
            case EvName::Eat: a.carry = -1; break;
            case EvName::Butterfly: spawnButterfly(s.argNum, s.argDir); break;
            case EvName::FlyOff:
                for (Prop& p : props) {
                    if (p.kind == Kind::Fly) {
                        p.mode = FlyMode::Escape;
                        p.k = 0;
                    }
                }
                break;
            case EvName::Dot:
                if (s.argNull) {
                    props.erase(std::remove_if(props.begin(), props.end(), [](const Prop& p) { return p.kind == Kind::Dot; }),
                                props.end());
                } else {
                    Prop* dot = nullptr;
                    for (Prop& p : props) {
                        if (p.kind == Kind::Dot) {
                            dot = &p;
                            break;
                        }
                    }
                    if (dot) {
                        dot->to = s.argNum;
                    } else {
                        Prop p;
                        p.kind = Kind::Dot;
                        p.p = s.argNum;
                        p.to = s.argNum;
                        p.frame = idx("dot");
                        addProp(p);
                    }
                }
                break;
        }
    }

    // ---- what the animal does ----

    void plan() {
        if (animal == Animal::Monkey) planMonkey();
        else planGround();
    }

    bool stealable(const Prop& p) const {
        return p.rest && (p.kind == Kind::Can || p.kind == Kind::Bone) && std::fabs(p.p) <= groundRange() - 24;
    }
    const Prop* firstStealable() const {
        for (const Prop& p : props) {
            if (stealable(p)) return &p;
        }
        return nullptr;
    }

    void planGround() {
        const double range = groundRange();
        switch (want) {
            case Want::Startle: push(holdOver({"startle"}, 1, kStartleTicks, "bang")); return;
            case Want::Hold:
                if (chance(40)) push(go(pickSpot(a.p, 60), Gait::Run));
                push(hold({"hold0", "hold1"}, 2, 20));
                return;
            case Want::Doze:
                if (overlapArea(groundBox(W, a.p), occupied) > 1500 && a.frame != idx("sleep0") && a.frame != idx("sleep1")) {
                    push(go(pickSpot(a.p, 0), Gait::Walk));
                }
                push(holdZzz({"sleep0", "sleep1"}, 10, 100, 14));
                return;
            case Want::Normal: break;
        }
        if (double(t) >= nextJoke) {
            nextJoke = INFINITY;
            std::vector<std::string> jokes;
            if (animal == Animal::Raccoon) jokes = {"bin", firstStealable() ? "steal" : "bin"};
            else jokes = {"butterfly", "laser", "roll", "sleep"};
            std::string pick = jokes[next() % jokes.size()];
            if (pick == lastJoke) {
                const size_t i = size_t(std::find(jokes.begin(), jokes.end(), pick) - jokes.begin());
                pick = jokes[(i + 1) % jokes.size()];
            }
            lastJoke = pick;
            groundJoke(pick, range);
            push(ev(EvName::Joke));
            return;
        }
        // Calm: on to a spot with room, then a while sitting, looking around or washing.
        const Gait gait = animal == Animal::Raccoon && chance(50) ? Gait::Sneak : Gait::Walk;
        push(go(pickSpot(a.p, 50), gait));
        const uint32_t r = next() % 100;
        if (animal == Animal::Cat && r < 30) {
            push(hold({"sit"}, 1, 6));
            push(hold({"wash0", "wash1"}, 3, rand(18, 36)));
            push(hold({"sit"}, 1, 8));
        } else if (r < 85) {
            const int t1 = rand(10, 25);
            const int t2 = rand(6, 12);
            const int t3 = rand(4, 8);
            const int t4 = rand(8, 20);
            push(hold({"sit"}, 1, t1));
            push(hold({"look0"}, 1, t2));
            push(hold({"look1"}, 1, 2));
            push(hold({"look0"}, 1, t3));
            push(hold({"sit"}, 1, t4));
        }
    }

    void groundJoke(const std::string& name, double range) {
        if (name == "bin") jokeBin(range);
        else if (name == "steal") jokeSteal(range);
        else if (name == "butterfly") jokeButterfly(range);
        else if (name == "laser") jokeLaser(range);
        else if (name == "roll") jokeRoll();
        else if (name == "sleep") jokeSleep();
    }

    // The raccoon dives into the rubbish bin, throws out a can and a fish bone, peeks over the
    // rim and climbs out.
    void jokeBin(double range) {
        const double b = binP;
        const int side = a.p < b ? -1 : 1;
        const double start = clampd(b + side * 44, -range, range);
        const double out = clampd(b + (chance(50) ? side : -side) * 48, -range, range);
        push(go(start, Gait::Sneak));
        push(face(-side));
        push(hold({"look0"}, 1, 6));
        push(hold({"look1"}, 1, 2));
        push(hold({"look0"}, 1, 4));
        push(hold({"sit"}, 1, 4));
        push(jump(b, 36, 5, "dive0"));
        push(evBehind(true));
        push(locked(hold({"dive1"}, 1, 6)));
        push(locked(hold({nullptr}, 1, 6)));
        push(evToss(Kind::Can, true));
        push(locked(hold({nullptr}, 1, 6)));
        push(evToss(Kind::Bone, true));
        push(locked(hold({nullptr}, 1, 7)));
        push(evToss(Kind::Can, true));
        push(locked(hold({nullptr}, 1, 8)));
        push(locked(hold({"peek0"}, 1, 10), kPeekRise));
        push(locked(hold({"peek1"}, 1, 6), kPeekRise));
        push(locked(hold({"peek0"}, 1, 6), kPeekRise));
        push(locked(hold({"peek1"}, 1, 4), kPeekRise));
        push(evBehind(false));
        push(jump(out, 34, 5, "run1"));
        push(hold({"sit"}, 1, 10));
    }

    // It sneaks up on something lying around, looks whether anyone sees it, takes it and runs off.
    void jokeSteal(double range) {
        const Prop* prop = firstStealable();
        if (prop == nullptr) return;
        const double pp = prop->p;
        const int id = prop->id;
        const int side = a.p < pp ? -1 : 1;
        const double away = clampd(pp + side * 130, -range, range);
        push(go(clampd(pp + side * 70, -range, range), Gait::Sneak));
        push(face(-side));
        push(hold({"look0"}, 1, 6));
        push(hold({"look1"}, 1, 2));
        push(hold({"look0"}, 1, 6));
        push(hold({"sit"}, 1, 3));
        push(go(clampd(pp + side * 22, -range, range), Gait::Sneak, 2));
        push(face(-side));
        push(hold({"sit"}, 1, 3));
        Step take = ev(EvName::Take);
        take.argId = id;
        push(take);
        push(face(side));
        push(go(away, Gait::Run));
        push(hold({"sit"}, 1, 8));
        push(ev(EvName::Eat));
        push(hold({"look0"}, 1, 8));
        push(hold({"sit"}, 1, 10));
    }

    // A butterfly comes by; the cat crouches, wiggles, leaps ... and misses.
    void jokeButterfly(double range) {
        int dir = a.face;
        if (std::fabs(a.p + dir * 60) > range) dir = -dir;
        const double hit = clampd(a.p + dir * 60, -range, range);
        push(face(dir));
        Step fly = ev(EvName::Butterfly);
        fly.argNum = hit;
        fly.argDir = dir;
        push(fly);
        push(hold({"sit"}, 1, 12));
        push(hold({"look0"}, 1, 10));
        push(hold({"sit"}, 1, 8));
        push(face(dir));
        push(hold({"crouch0", "crouch1"}, 2, 14));
        push(ev(EvName::FlyOff));
        push(jump(hit, 78, 7, "leap"));
        push(hold({"land"}, 1, 3));
        push(hold({"sit"}, 1, 6));
        push(hold({"look0"}, 1, 12));
        push(hold({"look1"}, 1, 2));
        push(hold({"look0"}, 1, 6));
        push(hold({"sit"}, 1, 6));
    }

    // A laser dot: three pounces, three misses.
    void jokeLaser(double range) {
        double at = a.p;
        int dir = a.face;
        double targets[4];
        for (int i = 0; i < 4; ++i) {
            double to = at + dir * rand(50, 85);
            if (std::fabs(to) > range - 10) {
                dir = -dir;
                to = at + dir * rand(50, 85);
            }
            to = clampd(to, -range, range);
            targets[i] = to;
            at = to;
            if (chance(40)) dir = -dir;
        }
        const auto dirTo = [](double d) { return d > 0 ? 1 : (d < 0 ? -1 : 1); };
        push(evDot(false, targets[0]));
        push(hold({"sit"}, 1, 4));
        push(hold({"look0"}, 1, 6));
        push(face(dirTo(targets[0] - a.p)));
        push(hold({"crouch0", "crouch1"}, 2, 8));
        for (int i = 0; i < 3; ++i) {
            push(evDot(false, targets[i + 1]));
            push(jump(targets[i], 40, 6, "leap"));
            push(hold({"land"}, 1, 2));
            push(face(dirTo(targets[i + 1] - targets[i])));
            push(hold({"crouch0", "crouch1"}, 2, 6));
        }
        push(evDot(true, 0));
        push(hold({"sit"}, 1, 6));
        push(hold({"look0"}, 1, 10));
        push(hold({"look1"}, 1, 2));
        push(hold({"look0"}, 1, 6));
        push(hold({"sit"}, 1, 6));
    }

    void jokeRoll() {
        push(hold({"crouch0"}, 1, 3));
        push(hold({"roll0", "roll1", "roll2", "roll3", "roll2", "roll1"}, 3, 6 * 3 * 2));
        push(hold({"roll0"}, 1, 4));
        push(hold({"land"}, 1, 3));
        push(hold({"sit"}, 1, 8));
        push(hold({"wash0", "wash1"}, 3, 12));
        push(hold({"sit"}, 1, 6));
    }

    // Curls up for a nap.
    void jokeSleep() {
        push(hold({"sit"}, 1, 6));
        push(holdZzz({"sleep0", "sleep1"}, 8, rand(80, 140), 14));
        push(hold({"look1"}, 1, 4));
        push(hold({"look0"}, 1, 6));
        push(hold({"sit"}, 1, 6));
    }

    void monkeyJoke(const std::string& name) {
        if (name == "banana") {
            // Eats a banana and throws the peel away (it lands on the bottom edge).
            push(hold({"hang"}, 1, 6));
            push(hold({"eat0", "eat1"}, 4, rand(28, 40)));
            push(hold({"toss"}, 1, 2));
            push(evToss(Kind::Peel, false));
            push(hold({"toss"}, 1, 4));
            push(holdSwing({"hang"}, 1, 14, 10));
        } else if (name == "flip") {
            // Swings up, lets go, a somersault, and catches the vine further on.
            const int dir = a.u < 0.5 ? 1 : -1;
            const double to = clampd(a.u + dir * 0.24, kVineU[0], kVineU[1]);
            push(face(dir));
            push(holdSwing({"hang"}, 1, 10, -dir * 22));
            push(leap(to, 46, 12, {"flip0", "flip1", "flip2", "flip3", "flip4", "flip5", "flip6", "flip7"}));
            push(holdSwing({"hang"}, 1, 26, dir * 34));
        } else if (name == "scratch") {
            // Scratches its head, puzzled.
            push(holdOver({"scratch0", "scratch1"}, 3, 30, "huh"));
            push(hold({"hang"}, 1, 10));
        }
    }

    void planMonkey() {
        switch (want) {
            case Want::Startle: push(holdOver({"startle"}, 1, kStartleTicks, "bang")); return;
            case Want::Hold: push(hold({"hold0", "hold1"}, 2, 20)); return;
            case Want::Doze: push(holdZzz({"sleep0", "sleep1"}, 10, 100, 14)); return;
            case Want::Normal: break;
        }
        if (double(t) >= nextJoke) {
            nextJoke = INFINITY;
            static const char* const kJokes[] = {"banana", "flip", "scratch"};
            size_t i = next() % 3;
            if (lastJoke == kJokes[i]) i = (i + 1) % 3;
            lastJoke = kJokes[i];
            monkeyJoke(lastJoke);
            push(ev(EvName::Joke));
            return;
        }
        // Calm: along the vine hand over hand, now and then a long jump, then hanging about.
        const double to = pickSpot(a.u, 70);
        if (std::fabs(to - a.u) > 0.2 && chance(30)) {
            const double mid = a.u + (to - a.u) * 0.4;
            push(go(mid, Gait::Walk, 3));
            push(leap(to, 24, 8, {"reach"}));
            push(holdSwing({"hang"}, 1, 20, sgn(to - a.u) * 26));
        } else {
            push(go(to, Gait::Walk, 3));
            push(holdSwing({"hang"}, 1, 16, 16));
        }
        const uint32_t r = next() % 100;
        if (r < 25) push(hold({"scratch0", "scratch1"}, 3, 12));
        push(holdSwing({"hang"}, 1, rand(20, 50), 5));
    }

    // ---- props ----

    void addProp(Prop p) {
        p.id = ++propSeq;
        p.k = 0;
        props.push_back(p);
        if (props.size() > kMaxProps) {
            size_t i = 0;
            for (size_t j = 0; j < props.size(); ++j) {
                if (props[j].rest) {
                    i = j;
                    break;
                }
            }
            props.erase(props.begin() + long(i));
        }
    }

    bool sitting(int16_t f) const {
        for (const char* n : {"sit", "look0", "look1", "startle", "wash0", "wash1", "peek0", "peek1"}) {
            if (f >= 0 && f == idx(n)) return true;
        }
        return false;
    }

    void headOf(double& x, double& y, double& ux, double& uy) const {
        if (animal == Animal::Monkey) {
            double vx, vy;
            if (a.air) {
                vx = a.airX;
                vy = a.airY - kHangDrop;
            } else {
                vineAt(vine, a.u, vx, vy);
            }
            x = vx + a.face * 12;
            y = vy + 22;
            ux = 0;
            uy = -1;
            return;
        }
        const Ground g = groundAt(W, a.p);
        const bool sit = sitting(a.frame);
        const double up = a.lift + (sit ? 64 : 46);
        const double fwd = sit ? 6 : 26;
        const double tx = -g.uy;
        const double ty = g.ux;
        x = g.x + g.ux * up + tx * fwd * a.face;
        y = g.y + g.uy * up + ty * fwd * a.face;
        ux = g.ux;
        uy = g.uy;
    }

    void spawnZzz() {
        double x, y, ux, uy;
        headOf(x, y, ux, uy);
        Prop p;
        p.kind = Kind::Zzz;
        p.x = x + ux * 14 + a.face * 8;
        p.y = y + uy * 14;
        p.frame = idx("zzz0");
        addProp(p);
    }

    // Something flies out of the bin (raccoon) or out of the monkey's hand.
    void toss(Kind kind) {
        Prop p;
        p.kind = kind;
        if (animal == Animal::Monkey) {
            double vx, vy;
            vineAt(vine, a.u, vx, vy);
            p.x = vx + a.face * 18;
            p.y = vy + 30;
            p.vx = a.face * rand(2, 4);
            p.vy = -rand(4, 6);
        } else {
            const Ground g = groundAt(W, binP);
            p.x = g.x + g.ux * kBinTop;
            p.y = g.y + g.uy * kBinTop;
            const int sign = chance(50) ? 1 : -1;
            p.vx = sign * rand(2, 4);
            p.vy = -rand(7, 10);
        }
        if (kind == Kind::Can) {
            for (const char* n : {"can0", "can1", "can2", "can3"}) p.frames[p.nframes++] = idx(n);
            p.restFrame = idx("can2");
        } else if (kind == Kind::Peel) {
            for (const char* n : {"peel0", "peel1", "peel2", "peel3"}) p.frames[p.nframes++] = idx(n);
            p.restFrame = idx("peel2");
        } else {
            p.frames[p.nframes++] = idx("bone");
            p.restFrame = idx("bone");
        }
        p.frame = p.frames[0];
        p.angle = 0;
        p.spin = kind == Kind::Bone ? 30 * sgn(p.vx) : 0;
        addProp(p);
    }

    void spawnButterfly(double at, int dir) {
        const Ground g = groundAt(W, at);
        Prop p;
        p.kind = Kind::Fly;
        p.mode = FlyMode::Arrive;
        p.hx = g.x + g.ux * 92;
        p.hy = g.y + g.uy * 92;
        p.sx = W.cx + dir * W.R * 0.72;
        p.sy = W.cy - W.R * 0.42;
        p.x = p.sx;
        p.y = p.sy;
        p.dir = dir;
        p.frame = idx("fly0");
        addProp(p);
    }

    static int restTicks(Kind k) { return k == Kind::Peel ? 300 : 600; }
    static double restInset(Kind k) { return k == Kind::Peel ? 12 : 6; }

    bool landed(Prop& p) const {
        const double inset = restInset(p.kind);
        if (W.round) {
            if (p.y < W.cy) return false;
            const double d = std::hypot(p.x - W.cx, p.y - W.cy);
            if (d < W.ground - inset) return false;
            const double k = (W.ground - inset) / d;
            p.x = W.cx + (p.x - W.cx) * k;
            p.y = W.cy + (p.y - W.cy) * k;
        } else {
            if (p.y < W.h - 6 - inset) return false;
            p.y = W.h - 6 - inset;
        }
        p.p = groundParam(W, p.x, p.y);
        return true;
    }

    void stepProps() {
        for (Prop& p : props) {
            p.k++;
            switch (p.kind) {
                case Kind::Can:
                case Kind::Bone:
                case Kind::Peel:
                    if (p.rest) {
                        if (--p.restLeft <= 0) p.gone = true;
                        break;
                    }
                    p.vy += 0.8;
                    p.x += p.vx;
                    p.y += p.vy;
                    p.angle += p.spin;
                    p.frame = p.frames[(p.k / 2) % p.nframes];
                    if (p.vy > 0 && landed(p)) {
                        p.rest = true;
                        p.restLeft = restTicks(p.kind);
                        p.frame = p.restFrame;
                        p.angle = groundAt(W, p.p).angle;
                    } else if (p.x < -60 || p.x > W.w + 60 || p.y > W.h + 60) {
                        p.gone = true;
                    }
                    break;
                case Kind::Zzz:
                    p.y -= 1.6;
                    p.x += std::sin(p.k * 0.5) * 1.2;
                    p.frame = idx(p.k < 7 ? "zzz0" : (p.k < 15 ? "zzz1" : "zzz2"));
                    if (p.k > 24) p.gone = true;
                    break;
                case Kind::Fly:
                    if (p.mode == FlyMode::Arrive) {
                        const double f = std::min(1.0, p.k / 30.0);
                        const double e = f * (2 - f);
                        p.x = p.sx + (p.hx - p.sx) * e + 10 * std::sin(p.k * 0.7) * (1 - f);
                        p.y = p.sy + (p.hy - p.sy) * e + 8 * std::sin(p.k * 0.9);
                        if (f >= 1) {
                            p.mode = FlyMode::Hover;
                            p.k = 0;
                        }
                    } else if (p.mode == FlyMode::Hover) {
                        p.x = p.hx + 6 * std::sin(p.k * 0.35);
                        p.y = p.hy + 5 * std::sin(p.k * 0.5);
                    } else {
                        p.x += p.dir * 2.5 + 2 * std::sin(p.k * 0.8);
                        p.y -= 5.5;
                        if (p.y < -40 || p.x < -40 || p.x > W.w + 40 || p.k > 90) p.gone = true;
                    }
                    p.frame = idx(((p.mode == FlyMode::Escape ? p.k : p.k / 2) % 2) ? "fly1" : "fly0");
                    break;
                case Kind::Dot:
                    p.p += (p.to - p.p) * 0.6;
                    if (std::fabs(p.to - p.p) < 1) p.p = p.to;
                    break;
            }
        }
        removeGone();
    }

    // ---- what to draw ----

    CritterSprite sprite(int16_t frame, double x, double y, const int anchor[2], bool flip = false,
                         double angle = 0) const {
        CritterSprite s;
        s.frame = frame;
        s.x = int16_t(jsRound(x * k));
        s.y = int16_t(jsRound(y * k));
        s.scale = float(kCritterScale * k);
        s.ax = uint8_t(anchor[0]);
        s.ay = uint8_t(anchor[1]);
        s.flip = flip;
        s.angle = int16_t(jsRound(angle));
        return s;
    }

    int16_t hangFrame(double deg) const {
        const int i = std::max(0, std::min(8, int(jsRound(deg / kHangStep)) + 4));
        const std::string name = "hang" + std::to_string(i);
        return idx(name.c_str());
    }

    void sprites(std::vector<CritterSprite>& out) const {
        out.clear();
        CritterSprite bin;
        if (hasBin) {
            const Ground g = groundAt(W, binP);
            bin = sprite(idx("bin"), g.x, g.y, kAnchorFeet, false, g.angle);
            if (!a.behind) out.push_back(bin);
        }
        if (!a.hidden && a.frame != kHidden) {
            if (animal == Animal::Monkey) {
                if (a.air) {
                    out.push_back(sprite(a.frame, a.airX, a.airY, kAnchorMid, a.face < 0));
                } else {
                    double vx, vy;
                    vineAt(vine, a.u, vx, vy);
                    const int16_t f = a.frame == kHang ? hangFrame(a.face * a.lean) : a.frame;
                    out.push_back(sprite(f, vx, vy, kAnchorHand, a.face < 0));
                }
            } else {
                const Ground g = groundAt(W, a.p);
                out.push_back(sprite(a.frame, g.x + g.ux * a.lift, g.y + g.uy * a.lift, kAnchorFeet, a.face < 0, g.angle));
                if (a.carry >= 0) {
                    const double up = 20;
                    out.push_back(sprite(a.carry, g.x + g.ux * up - g.uy * 34 * a.face, g.y + g.uy * up + g.ux * 34 * a.face,
                                         kAnchorMid, a.face < 0, g.angle));
                }
            }
        }
        if (hasBin && a.behind) out.push_back(bin);
        if (a.over >= 0) {
            double hx, hy, ux, uy;
            headOf(hx, hy, ux, uy);
            const double ox = animal == Animal::Monkey ? a.face * 26 : ux * 30;
            const double oy = animal == Animal::Monkey ? -10 : uy * 30;
            out.push_back(sprite(a.over, hx + ox, hy + oy, kAnchorMid));
        }
        for (const Prop& p : props) {
            if (p.kind == Kind::Dot) {
                const Ground g = groundAt(W, p.p);
                out.push_back(sprite(idx("dot"), g.x + g.ux * 7, g.y + g.uy * 7, kAnchorMid));
            } else {
                out.push_back(sprite(p.frame, p.x, p.y, kAnchorMid, p.kind == Kind::Fly ? p.dir < 0 : false, p.angle));
            }
        }
    }

    void decor(std::vector<CritterDot>& out) const {
        out.clear();
        if (!hasVine) return;
        const Vine& V = vine;
        const double len = V.x1 - V.x0;
        const int n = std::max(2, int(std::ceil(len / 2)));
        for (int i = 0; i <= n; ++i) {
            double x, y;
            vineAt(V, double(i) / n, x, y);
            out.push_back({float(x), float(y), 2.6f, 0x2AC3});
        }
        for (int i = 0; i <= n; ++i) {
            double x, y;
            vineAt(V, double(i) / n, x, y);
            out.push_back({float(x), float(y - 1), 0.9f, 0x4C45});
        }
        // A leaf every 34 pixels, alternately above and below.
        const int leaves = int(std::floor(len / 34));
        for (int i = 1; i < leaves; ++i) {
            double x, y;
            vineAt(V, double(i) / leaves, x, y);
            const int side = i % 2 ? 1 : -1;
            for (int k = 1; k <= 4; ++k) {
                out.push_back({float(x + side * k * 1.6), float(y + side * k * 2.2), float(3.2 - std::fabs(k - 2.2) * 0.8),
                               0x3BC4});
            }
            out.push_back({float(x + side * 3), float(y + side * 4.2), 1.0f, 0x5D47});
        }
    }
};

// ---- public ---------------------------------------------------------------------------------

size_t critterFrameCount(Animal a) {
    size_t n;
    framesOf(a, n);
    return n;
}

const char* critterFrameName(Animal a, size_t index) {
    size_t n;
    const char* const* f = framesOf(a, n);
    return index < n ? f[index] : nullptr;
}

int critterFrameIndex(Animal a, const char* name) {
    size_t n;
    const char* const* f = framesOf(a, n);
    if (name == nullptr) return -1;
    for (size_t i = 0; i < n; ++i) {
        if (std::strcmp(f[i], name) == 0) return int(i);
    }
    return -1;
}

CarMood carMood(bool haveRpm, float rpm, bool haveSpeed, float speed, bool flash, float idleRpm, float highRpm) {
    CarMood m;
    const bool on = haveRpm && rpm > 0;
    const bool idle = on && rpm < idleRpm && !(haveSpeed && speed >= 3);
    m.engine = !on ? CarMood::Engine::Off : (idle ? CarMood::Engine::Idle : CarMood::Engine::Run);
    m.high = on && rpm >= highRpm;
    m.flash = flash;
    return m;
}

Rect critterSpriteBox(const CritterSprite& s, const CritterBox* boxes) {
    CritterBox b;
    if (boxes != nullptr && s.frame >= 0) b = boxes[s.frame];
    const double sx = s.flip ? -double(s.scale) : double(s.scale);
    const double c = std::cos(s.angle * kDeg);
    const double n = std::sin(s.angle * kDeg);
    double minX = INFINITY, minY = INFINITY, maxX = -INFINITY, maxY = -INFINITY;
    for (int bx : {int(b.x0), int(b.x1)}) {
        for (int by : {int(b.y0), int(b.y1)}) {
            const double dx = (bx - s.ax) * sx;
            const double dy = (by - s.ay) * double(s.scale);
            const double x = s.x + dx * c - dy * n;
            const double y = s.y + dx * n + dy * c;
            minX = std::min(minX, x);
            maxX = std::max(maxX, x);
            minY = std::min(minY, y);
            maxY = std::max(maxY, y);
        }
    }
    const int x = int(std::floor(minX)) - 1;
    const int y = int(std::floor(minY)) - 1;
    return Rect{int16_t(x), int16_t(y), int16_t(int(std::ceil(maxX)) + 1 - x), int16_t(int(std::ceil(maxY)) + 1 - y)};
}

void mergeRects(std::vector<Rect>& out, int gap) {
    for (bool merged = true; merged;) {
        merged = false;
        for (size_t i = 0; i < out.size() && !merged; ++i) {
            for (size_t j = i + 1; j < out.size(); ++j) {
                const Rect& a = out[i];
                const Rect& b = out[j];
                if (a.x - gap < b.x + b.w && b.x - gap < a.x + a.w && a.y - gap < b.y + b.h && b.y - gap < a.y + a.h) {
                    const int x = std::min(a.x, b.x);
                    const int y = std::min(a.y, b.y);
                    out[i] = Rect{int16_t(x), int16_t(y), int16_t(std::max(a.x + a.w, b.x + b.w) - x),
                                  int16_t(std::max(a.y + a.h, b.y + b.h) - y)};
                    out.erase(out.begin() + long(j));
                    merged = true;
                    break;
                }
            }
        }
    }
}

void critterChangedAreas(const std::vector<CritterSprite>& before, const std::vector<CritterSprite>& after,
                         const CritterScreen& screen, const CritterBox* boxes, std::vector<Rect>& out) {
    out.clear();
    const World W = worldOf(screen);
    std::vector<CritterSprite> left = after;
    std::vector<Rect> rects;
    for (const CritterSprite& s : before) {
        const auto it = std::find(left.begin(), left.end(), s);
        if (it != left.end()) left.erase(it);
        else rects.push_back(critterSpriteBox(s, boxes));
    }
    for (const CritterSprite& s : after) {
        if (std::find(before.begin(), before.end(), s) == before.end()) rects.push_back(critterSpriteBox(s, boxes));
    }
    for (const Rect& r : rects) {
        const int x = std::max(0, int(r.x));
        const int y = std::max(0, int(r.y));
        const int w = std::min(int(W.w), r.x + r.w) - x;
        const int h = std::min(int(W.h), r.y + r.h) - y;
        if (w > 0 && h > 0) out.push_back(Rect{int16_t(x), int16_t(y), int16_t(w), int16_t(h)});
    }
    mergeRects(out);
}

Critter::Critter() : st_(new State) {}
Critter::~Critter() { delete st_; }

float critterScale(uint8_t size) {
    static const float kScales[kCritterSizes] = {1.0f, 1.5f, 2.0f, 2.5f, 3.0f};
    return size >= 1 && size <= kCritterSizes ? kScales[size - 1] : kScales[kCritterDefaultSize - 1];
}

void Critter::begin(Animal animal, const CritterScreen& screen, const std::vector<Rect>& occupied, uint32_t seed,
                    const CritterBox* boxes, uint8_t size) {
    *st_ = State{};
    State& st = *st_;
    if (critterFrameCount(animal) == 0) return;
    st.animal = animal;
    st.k = double(critterScale(size)) / kCritterScale;
    st.W = worldOf(screen, st.k);
    st.seed = seed ? seed : 1;
    st.boxes = boxes;
    setOccupied(occupied);
    st.a.frame = st.idx("sit");
    st.nextJoke = st.rand(kFirstJokeTicks[0], kFirstJokeTicks[1]);
    if (animal == Animal::Monkey) {
        st.vine = chooseVine(st.W, st.occupied);
        st.hasVine = true;
        st.a.frame = kHang;
        st.a.u = st.pickSpot(-1, 0);
    } else {
        st.a.p = st.pickSpot(1e9, 0);
        st.a.face = st.a.p > 0 ? -1 : 1;
        if (animal == Animal::Raccoon) {
            // The bin stands near the bottom, where the ground is nearly level.
            const double level = st.W.round ? std::min(st.groundRange() - 30, st.W.ground * kBinDeg * kDeg)
                                             : st.groundRange() - 30;
            st.binP = clampd(st.pickSpot(st.a.p, std::min(90.0, level)), -level, level);
            st.hasBin = true;
        }
    }
}

bool Critter::active() const { return st_->animal != Animal::None; }
Animal Critter::animal() const { return st_->animal; }

void Critter::setOccupied(const std::vector<Rect>& occupied) {
    st_->occupied.clear();
    for (const Rect& r : occupied) {
        const double k = st_->k;
        if (r.w > 0 && r.h > 0) st_->occupied.push_back({r.x / k, r.y / k, r.w / k, r.h / k});
    }
}

void Critter::step(const CarMood* car) {
    if (active()) st_->step(car);
}

void Critter::sprites(std::vector<CritterSprite>& out) const {
    out.clear();
    if (active()) st_->sprites(out);
}

void Critter::decor(std::vector<CritterDot>& out) const {
    out.clear();
    if (!active()) return;
    st_->decor(out);
    if (st_->k == 1) return;
    for (CritterDot& d : out) {
        d.x = float(d.x * st_->k);
        d.y = float(d.y * st_->k);
        d.r = float(d.r * st_->k);
    }
}

bool Critter::startJoke(const char* name) {
    State& st = *st_;
    if (!active() || name == nullptr) return false;
    const std::string n = name;
    const bool monkey = st.animal == Animal::Monkey;
    const bool ok = monkey ? (n == "banana" || n == "flip" || n == "scratch")
                           : (st.animal == Animal::Raccoon ? (n == "bin" || n == "steal")
                                                           : (n == "butterfly" || n == "laser" || n == "roll" || n == "sleep"));
    if (!ok) return false;
    st.queue.clear();
    st.hasCur = false;
    st.nextJoke = INFINITY;
    st.lastJoke = n;
    if (monkey) st.monkeyJoke(n);
    else if (n == "steal" && st.firstStealable() == nullptr) st.jokeBin(st.groundRange());
    else st.groundJoke(n, st.groundRange());
    st.push(st.ev(EvName::Joke));
    return true;
}

uint32_t Critter::ticks() const { return st_->t; }
bool Critter::busy() const { return st_->hasCur || !st_->queue.empty(); }
size_t Critter::props() const { return st_->props.size(); }

}  // namespace dash
