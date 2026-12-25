#pragma once

// When the dashboard may acknowledge frames, and when it must only listen, so that it never
// disturbs the ECU: with a wrong bitrate or a bad contact of its own, the controller in normal mode
// answers every frame it reads wrong with an error frame, which destroys that frame for everybody.
//
// The controller's own limit is no help. By the CAN standard a receiver adds 9 to its error counter
// for a frame that only it reads wrong and takes off 1 for a good one, so below 10 % it never gets to
// the 128 where its error frames stop, and above that one good frame brings it back below. The sender
// adds 8 for each frame that is destroyed: from about 11 % the ECU can go bus-off. Worked out from the
// standard, not measured. The highest rate seen on a bus that worked is 0.3 % (an unlucky bit timing,
// docs/simulator.md).
//
// Listening has a price too: with only the ECU and the dashboard on the bus nobody acknowledges, and
// the ECU keeps repeating the same frames. So one disturbance, such as a plug that bounces, is not
// enough, and the first time the dashboard is back within seconds. When it goes wrong again it waits
// longer each time: after about 16 frames without an acknowledge the ECU's error frames cannot be seen
// any more, so frames that look clean say nothing about the contact.
//
// How long depends on who else is there (dash::BusCompany). With another device on the bus the ECU's frames are acknowledged
// anyway and the values come in while the dashboard listens: it takes its time, up to five minutes. When nobody else
// acknowledges there are no values until it does, and nobody else to disturb: ten seconds at the most.

#include <cstdint>

#include "harm_limit.h"

namespace dash {

class BusGuard {
public:
    static constexpr uint32_t kWindowMs = 1000;

    // A second with this many errors and not one good frame: wrong bitrate or wiring.
    static constexpr uint32_t kNoFrameErrors = 20;
    // Or with a line that moves: seen low and high this many times each. At a wrong bitrate the controller can answer
    // everything with an overload frame. It does not report those, and with only the ECU on the bus they hold each other
    // there for good: no frames, no errors, and the ECU cannot send (measured on the bench, from 250 to 500 kbit/s).
    static constexpr uint32_t kLineLooks = 5;
    // A bad second: at least this share of the frames went wrong; too many bad ones of the last ten.
    static constexpr uint32_t kBadPermille = 20;
    static constexpr int kBadSeconds = 5;
    // The same for so many errors that the ECU can go bus-off.
    static constexpr uint32_t kSeverePermille = 100;
    static constexpr int kSevereSeconds = 3;
    // Neither of the two with fewer errors than this, as long as there are good frames: of an ECU that sends 36 a second one error is 2 % already.
    static constexpr uint32_t kFewErrors = 3;
    static constexpr int kLookBackSeconds = 10;
    // A quiet second has good frames and hardly an error: one is enough at the start (with only the two on the bus the repeated
    // frames fill it, so an error now and then is in nearly every second); this many in a row before acknowledging again.
    static constexpr uint32_t kQuietPermille = 5;
    static constexpr uint32_t kQuietSeconds = 2;
    // After tooMuch(): so long without an error, and with frames, before acknowledging again. More than kPauses of them within
    // kPausesMs is trouble, with its wait. A starter that gives noise in bursts stays below that. With an error now and then a
    // pause ends as trouble does, after kQuietSeconds.
    static constexpr uint32_t kPauseMs = 300;
    static constexpr uint32_t kPauses = 6;
    static constexpr uint32_t kPausesMs = 10000;
    // When the ECU's error counter can be near its end (HarmLimit::kHeavy): so many seconds in a row without any error first, or this
    // many quiet ones.
    static constexpr uint32_t kCleanSeconds = 10;
    static constexpr uint32_t kForgiveSeconds = 30;
    // The first frames that nobody acknowledges end in an error each, some 16 of them. In the first second of trouble so many
    // are no reason to wait for another one.
    static constexpr uint32_t kFirstErrors = 20;
    // This long without trouble: the next wait is the first one again.
    static constexpr uint32_t kForgetAfterMs = 600000;

    enum class Reason : uint8_t { None, NoFrames, ManyErrors };
    enum class Change : uint8_t {
        None,
        Trouble,  // listen only
        Pause,    // listen only for a moment
        Checked,  // the first quiet second, or the end of a pause: acknowledge
        Back,     // the trouble is over: acknowledge again
    };

    // `acknowledges` false: the user chose to only listen, so there is nothing to wait for.
    explicit BusGuard(bool acknowledges = true) : acknowledges_(acknowledges) {}

    // The controller starts: its counters begin at 0 again.
    void started(uint32_t nowMs);
    // How the bus's line is at a moment that no frame came.
    void line(bool low) { ++(low ? low_ : high_); }
    // Before each look(): what HarmLimit counts.
    void harm(uint32_t count) { heavy_ = count >= HarmLimit::kHeavy; }
    // As often as there is time for: the good frames and the errors since the start. It sees a second without a good
    // frame, counted from the last one.
    Change look(uint32_t nowMs, uint32_t frames, uint32_t errors);
    // Every kWindowMs: the good frames and the errors since the last call. It sees errors between the good frames, and
    // when they are over.
    Change window(uint32_t nowMs, uint32_t frames, uint32_t errors);
    // So many errors at once that the ECU can go bus-off (dash::HarmLimit): the dashboard has stopped acknowledging already.
    Change tooMuch(uint32_t nowMs);
    // The bitrate detection found clean frames, at another bitrate than the one in use or the same.
    void detected(uint32_t nowMs, bool otherBitrate);

    // The detection heard nothing and stopped at another bitrate than the one in use: whether it is right is not known, so
    // first a quiet second again.
    void unknown(uint32_t nowMs);

    // Do not acknowledge: before the first quiet second, in a pause, and in trouble.
    bool listening() const { return mode_ != Mode::Normal; }
    bool trouble() const { return mode_ == Mode::Trouble; }
    bool pausing() const { return mode_ == Mode::Pause; }
    Reason reason() const { return trouble() ? reason_ : Reason::None; }
    // How many times in a row it went wrong, without kForgetAfterMs in between.
    uint32_t troubles() const { return troubles_; }
    // In trouble: how long it listens at least from now on. 0 when only the bus has to be quiet.
    uint32_t waitLeftMs(uint32_t nowMs) const;

    // While in trouble: it is certain that only the ECU and the dashboard are on the bus. Forgotten when it goes wrong again.
    void setAlone(bool alone) { alone_ = alone; }
    bool alone() const { return trouble() && alone_; }

    // The shortest time to listen after trouble number `n` (1, 2, ...): 2, 10, 30, 60 s, then 5 minutes; with only the ECU and
    // the dashboard on the bus 2, 5, then 10 s.
    static uint32_t waitAfter(uint32_t n, bool alone);

private:
    enum class Mode : uint8_t { Checking, Normal, Pause, Trouble };

    void enter(Mode mode, uint32_t nowMs);
    bool harmless() const { return !heavy_ || clean_ >= kCleanSeconds || quiet_ >= kForgiveSeconds; }
    void lookFrom(uint32_t nowMs, uint32_t frames, uint32_t errors);
    Change trouble(Reason reason, uint32_t nowMs);

    bool acknowledges_;
    bool alone_ = false;
    Mode mode_ = Mode::Checking;
    Reason reason_ = Reason::None;
    uint32_t sinceMs_ = 0;  // when mode_ began
    uint32_t troubles_ = 0;
    bool heavy_ = false;
    bool first_ = false;    // the first second in trouble
    uint32_t quiet_ = 0;    // quiet seconds in a row
    uint32_t clean_ = 0;    // and those without any error
    uint32_t bad_ = 0;      // the last ten seconds, one bit each
    uint32_t severe_ = 0;
    uint32_t lookMs_ = 0, lookFrames_ = 0, lookErrors_ = 0;  // since the last good frame, or for a second
    uint32_t low_ = 0, high_ = 0;                            // how the line was in that time
    uint32_t cleanMs_ = 0, cleanFrames_ = 0, cleanErrors_ = 0;  // in a pause: since the last error
    uint32_t pauses_ = 0, pausesMs_ = 0;                        // since then
};

}  // namespace dash
