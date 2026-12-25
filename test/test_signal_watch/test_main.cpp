// Native tests for a signal that is gone while the engine runs: whether the engine runs
// (dashcore/engine_run.h), which signals are lost (signal_watch.h) and the alarm for them
// (alerts.h, display.json "signalLostAlert").

#include <unity.h>

#include <cmath>
#include <string>
#include <vector>

#include <dashcore/alerts.h>
#include <dashcore/engine_run.h>
#include <dashcore/ms_time.h>
#include <dashcore/signal_watch.h>

#include "../support/screen.h"

using namespace dash;
using testsupport::Screen;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint32_t kStale = 500;
constexpr uint32_t kFrameMs = 33;  // an update of the screen

// What the ECU sends in a slot: `value` every `everyMs` (0: not at all).
struct Message {
    uint32_t everyMs = 20;
    float value = 0;
    uint32_t nextMs = 0;
};

// A dashboard with an ECU on the bus. Slot 0 is the RPM, 1 the oil pressure, 2 the coolant.
struct Bench {
    enum : size_t { kRpm, kOil, kClt };

    Screen screen;
    ValueTable values;
    SignalWatch watch;
    AlertEvaluator alerts;
    std::vector<Message> ecu;
    uint32_t now = 1000;
    bool on = true;  // the setting
    Excuse trouble = Excuse::None;  // on the bus (dash::HeldUp)
    uint32_t source = 1;

    explicit Bench(const std::string& list, const std::vector<const char*>& channels = {"rpm", "oil_press", "clt"})
        : screen("{\"values\":[" + list + "]}", channels), values(channels.size()), ecu(channels.size()) {
        ecu[kRpm].value = 3000;
        ecu[kOil].value = 300;
        if (ecu.size() > kClt) ecu[kClt].value = 90;
        configure();
    }
    void configure() {
        watch.configure(screen.catalog.size(), screen.catalog.findChannel(Channel::Rpm), source);
        alerts.configure(screen.cfg.values, screen.catalog);
    }
    void tick() {
        send();
        look();
    }
    void look() {
        watch.update(values, now, kStale, trouble);
        alerts.update(values, now, kStale, on ? &watch : nullptr);
    }
    void send() {
        now += kFrameMs;
        for (size_t i = 0; i < ecu.size(); ++i) {
            if (ecu[i].everyMs == 0 || !due(ecu[i])) continue;
            values.set(i, ecu[i].value, now);
            ecu[i].nextMs = now + ecu[i].everyMs;
        }
    }
    bool due(const Message& m) const { return m.nextMs == 0 || msReached(now, m.nextMs); }
    void run(uint32_t ms) {
        for (const uint32_t until = now + ms; int32_t(until - now) > 0;) tick();
    }
    // Runs for `ms` and says for how long of it (ms) something about a signal showed.
    uint32_t alarmed(uint32_t ms) {
        uint32_t shown = 0;
        for (const uint32_t until = now + ms; int32_t(until - now) > 0;) {
            tick();
            if (anything()) shown += kFrameMs;
        }
        return shown;
    }
    bool anything() const {
        for (size_t i = 0; i < screen.cfg.values.size(); ++i) {
            if (alerts.state(i).signalLost) return true;
        }
        return alerts.noData();
    }
    bool flashes() const {
        uint32_t color = 0;
        return alerts.flash(color);
    }
    void silence() {
        for (Message& m : ecu) m.everyMs = 0;
    }
};

const char* const kOilFlashes =
    R"({"key":"oil_press","alerts":[{"when":"below","limit":100,"style":"flash","color":"#FF0000","text":"OIL PRESSURE"}]})";
const char* const kOilAndClt =
    R"({"key":"oil_press","label":"Oil","alerts":[
         {"when":"below","limit":200,"style":"number","color":"#FFA500"},
         {"when":"below","limit":100,"style":"flash","color":"#FF0000"}]},
       {"key":"clt","alerts":[{"when":"above","limit":105,"style":"background","color":"#0000FF"}]})";

}  // namespace

// ---- whether the engine runs -------------------------------------------------------------

void test_the_engine_runs_after_a_moment() {
    ValueTable t(1);
    EngineRun e;
    TEST_ASSERT_TRUE(e.update(t, 0, kStale) == EngineState::Unknown);  // the profile has no RPM
    TEST_ASSERT_FALSE(e.hasRpm());
    e.configure(0);
    TEST_ASSERT_TRUE(e.hasRpm());
    TEST_ASSERT_TRUE(e.update(t, 0, kStale) == EngineState::Unknown);  // none came in yet
    const auto rpm = [&](float v, uint32_t at) {
        t.set(0, v, at);
        return e.update(t, at, kStale);
    };
    TEST_ASSERT_TRUE(rpm(0, 1000) == EngineState::Off);
    TEST_ASSERT_TRUE(rpm(kEngineRpm - 1, 1100) == EngineState::Off);
    TEST_ASSERT_TRUE(rpm(900, 1200) == EngineState::Off);
    TEST_ASSERT_TRUE(rpm(900, 1200 + kEngineAfterMs - 1) == EngineState::Off);
    TEST_ASSERT_TRUE(rpm(900, 1200 + kEngineAfterMs) == EngineState::Runs);

    // The RPM is gone: what it said last counts, but it is not sure.
    const uint32_t now = 1200 + kEngineAfterMs + ValueTable::kMaxStaleAfterMs + 1;
    TEST_ASSERT_TRUE(e.update(t, now, kStale) == EngineState::Unknown);
    TEST_ASSERT_TRUE(rpm(900, now + 60000) == EngineState::Runs);  // back: it does not start again
    TEST_ASSERT_TRUE(rpm(0, now + 60100) == EngineState::Off);
    TEST_ASSERT_TRUE(e.update(t, now + 70000, kStale) == EngineState::Off);  // gone after it stood still
    TEST_ASSERT_TRUE(rpm(NAN, now + 80000) == EngineState::Off);

    rpm(900, now + 90000);
    TEST_ASSERT_TRUE(rpm(900, now + 100000) == EngineState::Runs);
    t.clearAll();
    TEST_ASSERT_TRUE(e.update(t, now + 100010, kStale) == EngineState::Unknown);
    TEST_ASSERT_TRUE(rpm(900, now + 100020) == EngineState::Off);  // from the start again
}

// The Wi-Fi password makes room for the pages, also just after the RPM is gone.
void test_the_engine_may_still_turn() {
    ValueReading r;
    TEST_ASSERT_FALSE(mayStillTurn(r, true, 35000));
    r.state = ValueState::Fresh;
    TEST_ASSERT_FALSE(mayStillTurn(r, true, 35000));  // it stands still
    r.value = 200;                                    // the starter motor
    TEST_ASSERT_TRUE(mayStillTurn(r, true, 35000));
    r.state = ValueState::Stale;
    r.ageMs = 34999;
    TEST_ASSERT_TRUE(mayStillTurn(r, false, 35000));
    r.ageMs = 35000;
    TEST_ASSERT_FALSE(mayStillTurn(r, false, 35000));
    TEST_ASSERT_TRUE(mayStillTurn(r, true, 35000));  // only the RPM is gone
    r.value = NAN;
    TEST_ASSERT_FALSE(mayStillTurn(r, true, 35000));
}

// ---- one signal ----------------------------------------------------------------------------

void test_a_lost_signal_with_an_alert() {
    Bench b(kOilFlashes);
    TEST_ASSERT_EQUAL(0, b.alarmed(10000));

    // Its alert is on when the signal goes: that ends, and the alarm takes its place at once.
    b.ecu[Bench::kOil].value = 50;
    b.run(1000);
    TEST_ASSERT_EQUAL_STRING("OIL PRESSURE", b.alerts.state(0).text);
    b.ecu[Bench::kOil].everyMs = 0;
    for (uint32_t t = 0; t < 1000; t += kFrameMs) {
        b.tick();
        TEST_ASSERT_TRUE(b.flashes());
    }
    AlertState s = b.alerts.state(0);
    TEST_ASSERT_TRUE(s.signalLost);
    TEST_ASSERT_EQUAL_STRING("Oil P signal lost", s.text);
    TEST_ASSERT_TRUE(s.style == AlertStyle::Flash);
    TEST_ASSERT_FALSE(b.alerts.noData());

    // On a page with another value too, for as long as the engine runs.
    TEST_ASSERT_EQUAL(0, b.alerts.offPage());
    b.alerts.setPage({0});
    TEST_ASSERT_EQUAL(-1, b.alerts.offPage());
    b.run(120000);
    TEST_ASSERT_TRUE(b.flashes());

    // The knob takes it off the whole screen; it stays until the signal is back.
    TEST_ASSERT_EQUAL(1, b.alerts.acknowledge());
    TEST_ASSERT_FALSE(b.flashes());
    b.run(5000);
    s = b.alerts.state(0);
    TEST_ASSERT_TRUE(s.active && s.acknowledged && s.signalLost);
    TEST_ASSERT_TRUE(s.style == AlertStyle::Background);
    TEST_ASSERT_EQUAL(0, b.alerts.acknowledge());
    b.ecu[Bench::kOil].everyMs = 20;
    b.ecu[Bench::kOil].value = 300;
    b.run(kAlertHoldMs + 200);
    TEST_ASSERT_FALSE(b.alerts.state(0).active);
    b.ecu[Bench::kOil].everyMs = 0;  // and the next time it flashes again
    b.run(1500);
    TEST_ASSERT_TRUE(b.flashes());

    b.ecu[Bench::kRpm].value = 0;  // the engine stops
    b.run(kAlertHoldMs + 200);
    TEST_ASSERT_FALSE(b.anything());
}

void test_as_severe_as_the_alerts_of_the_value() {
    Bench b(kOilAndClt);
    b.run(10000);
    b.ecu[Bench::kClt].everyMs = 0;
    b.run(1500);
    AlertState s = b.alerts.state(1);
    TEST_ASSERT_TRUE(s.signalLost);
    TEST_ASSERT_TRUE(s.style == AlertStyle::Background);
    TEST_ASSERT_EQUAL_HEX32(0x0000FF, s.color);
    TEST_ASSERT_EQUAL_STRING("CLT signal lost", s.text);
    TEST_ASSERT_FALSE(b.flashes());
    TEST_ASSERT_EQUAL(0, b.alerts.acknowledge());  // nothing to take off the screen
    TEST_ASSERT_EQUAL(1, b.alerts.offPage());

    b.ecu[Bench::kOil].everyMs = 0;
    b.run(1500);
    TEST_ASSERT_EQUAL(0, b.alerts.offPage());  // the most severe one
    TEST_ASSERT_EQUAL_STRING("Oil signal lost", b.alerts.state(0).text);  // by the user's own name
    TEST_ASSERT_EQUAL_HEX32(0xFF0000, b.alerts.state(0).color);
}

// Without the RPM, "only if RPM is above 500" never comes true: that alert is blind.
void test_the_signal_of_a_condition() {
    Bench b(R"({"key":"oil_press","alerts":[
        {"when":"below","limit":100,"style":"flash","color":"#FF0000","text":"OIL","if":{"key":"rpm","when":"above","limit":500}},
        {"when":"below","limit":200,"style":"number","color":"#FFA500","text":"LOW"}]})");
    b.ecu[Bench::kOil].value = 150;
    b.run(10000);
    TEST_ASSERT_EQUAL_STRING("LOW", b.alerts.state(0).text);
    b.ecu[Bench::kRpm].everyMs = 0;
    b.run(1500);
    AlertState s = b.alerts.state(0);
    TEST_ASSERT_TRUE(s.signalLost);
    TEST_ASSERT_EQUAL_STRING("RPM signal lost", s.text);
    TEST_ASSERT_TRUE(b.flashes());
    TEST_ASSERT_EQUAL_HEX32(0xFFA500, s[AlertStyle::Number]);  // its other alert still works

    // The engine may have been switched off, with something else still on the bus.
    b.run(kSignalLostShowMs);
    TEST_ASSERT_FALSE(b.anything());
    TEST_ASSERT_EQUAL_STRING("LOW", b.alerts.state(0).text);

    // Another signal that goes then has its own time; the value's own signal is the one to name.
    b.ecu[Bench::kOil].everyMs = 0;
    b.run(1500);
    TEST_ASSERT_EQUAL_STRING("Oil P signal lost", b.alerts.state(0).text);
    b.run(kSignalLostShowMs);
    TEST_ASSERT_FALSE(b.anything());

    // The RPM is back, and the engine runs: the oil pressure is still gone.
    b.ecu[Bench::kRpm].everyMs = 20;
    b.run(200);
    TEST_ASSERT_EQUAL_STRING("Oil P signal lost", b.alerts.state(0).text);
    b.run(3 * kSignalLostShowMs);
    TEST_ASSERT_TRUE(b.flashes());
}

void test_what_is_not_watched() {
    Bench b(R"({"key":"oil_press"},
               {"key":"clt","enabled":false,"alerts":[{"when":"above","limit":105,"style":"flash","color":"#FF0000"}]})");
    b.run(10000);
    b.ecu[Bench::kOil].everyMs = b.ecu[Bench::kClt].everyMs = 0;  // no alerts, or off
    TEST_ASSERT_EQUAL(0, b.alarmed(20000));

    Bench off(kOilFlashes);
    off.on = false;
    off.run(10000);
    off.ecu[Bench::kOil].everyMs = 0;
    TEST_ASSERT_EQUAL(0, off.alarmed(20000));
    off.silence();
    TEST_ASSERT_EQUAL(0, off.alarmed(20000));
}

// A message that this ECU never sends, or only a few times at the start.
void test_what_never_came_in() {
    Bench b(kOilFlashes);
    b.ecu[Bench::kOil].everyMs = 0;
    TEST_ASSERT_EQUAL(0, b.alarmed(30000));
    for (int i = 0; i < SignalWatch::kKnownAfter - 1; ++i) {
        b.values.set(Bench::kOil, 300, b.now);
        TEST_ASSERT_EQUAL(0, b.alarmed(1000));
    }
    TEST_ASSERT_EQUAL(0, b.alarmed(60000));
}

void test_not_before_the_engine_runs() {
    Bench b(kOilFlashes);
    b.ecu[Bench::kRpm].value = 0;
    b.run(5000);
    b.ecu[Bench::kOil].everyMs = 0;
    TEST_ASSERT_EQUAL(0, b.alarmed(20000));
    b.ecu[Bench::kRpm].value = 250;  // the starter motor: the ECU loses its voltage for a moment
    b.run(500);
    b.silence();
    TEST_ASSERT_EQUAL(0, b.alarmed(2000));
    b.ecu[Bench::kRpm].everyMs = 20;
    b.ecu[Bench::kRpm].value = 900;
    TEST_ASSERT_EQUAL(0, b.alarmed(kEngineAfterMs - 100));
    b.run(300);
    TEST_ASSERT_TRUE(b.flashes());  // it runs, and the oil pressure has not come back
}

// However slow a message is, it does not come and go; when it is really gone the alarm comes.
void test_slow_messages_do_not_flicker() {
    for (const uint32_t every : {200u, 1000u, 2900u, 4000u, 10000u, 45000u}) {
        Bench b(kOilFlashes);
        b.ecu[Bench::kOil].everyMs = every;
        TEST_ASSERT_EQUAL_MESSAGE(0, b.alarmed(every * 12 + 10000), std::to_string(every).c_str());
        b.ecu[Bench::kOil].nextMs += every;  // one lost frame
        TEST_ASSERT_EQUAL_MESSAGE(0, b.alarmed(every * 6), std::to_string(every).c_str());
        b.ecu[Bench::kOil].everyMs = 0;
        b.run(every * 5 + kStale + 100);
        TEST_ASSERT_TRUE_MESSAGE(b.flashes(), std::to_string(every).c_str());
    }
    // Less than once a minute: no telling when it is late.
    Bench b(kOilFlashes);
    b.ecu[Bench::kOil].everyMs = 100000;
    TEST_ASSERT_EQUAL(0, b.alarmed(1500000));
}

// After a long time without it the signal is soon known again.
void test_a_signal_that_comes_and_goes() {
    Bench b(kOilFlashes);
    b.run(10000);
    for (int i = 0; i < 3; ++i) {
        b.ecu[Bench::kOil].everyMs = 0;
        b.run(90000);
        TEST_ASSERT_TRUE(b.flashes());
        b.ecu[Bench::kOil].everyMs = 20;
        b.run(2000);
        TEST_ASSERT_FALSE(b.anything());
        b.ecu[Bench::kOil].everyMs = 0;
        b.run(kStale + 300);
        TEST_ASSERT_TRUE(b.flashes());
    }
}

// ---- all of them -----------------------------------------------------------------------------

void test_no_can_data_at_all() {
    Bench b("");  // also without any alerts
    TEST_ASSERT_EQUAL(0, b.alarmed(10000));
    b.silence();
    b.run(kStale + 100);
    TEST_ASSERT_TRUE(b.alerts.noData());
    TEST_ASSERT_TRUE(b.alerts.any());
    uint32_t color = 0;
    TEST_ASSERT_TRUE(b.alerts.flash(color));
    TEST_ASSERT_EQUAL_HEX32(kNoDataColor, color);
    TEST_ASSERT_EQUAL(1, b.alerts.acknowledge());
    TEST_ASSERT_FALSE(b.flashes());
    TEST_ASSERT_TRUE(b.alerts.noData());  // the strip stays
    TEST_ASSERT_EQUAL(0, b.alerts.acknowledge());

    // The ignition can be off: it does not go on for ever.
    b.run(kSignalLostShowMs);
    TEST_ASSERT_FALSE(b.anything());
    TEST_ASSERT_EQUAL(0, b.alarmed(600000));

    // The data is back and gone again: at once, the engine was running.
    for (Message& m : b.ecu) m.everyMs = 20;
    b.run(1500);
    b.silence();
    b.run(kStale + 100);
    TEST_ASSERT_TRUE(b.flashes());
}

void test_all_data_gone_is_one_alarm() {
    Bench b(kOilAndClt);
    b.run(10000);
    b.silence();
    b.run(kStale + kAlertHoldMs + 200);
    TEST_ASSERT_TRUE(b.alerts.noData());
    TEST_ASSERT_FALSE(b.alerts.state(0).active);
    TEST_ASSERT_FALSE(b.alerts.state(1).active);
    // Together never longer than the one time, also with a slow value among them.
    b.run(kSignalLostShowMs);
    TEST_ASSERT_FALSE(b.anything());

    Bench slow(kOilAndClt);
    slow.ecu[Bench::kClt].everyMs = 1000;
    slow.run(20000);
    slow.silence();
    slow.run(kStale + 100);
    TEST_ASSERT_TRUE(slow.flashes());  // the oil pressure, before it is sure that all is gone
    slow.run(ValueTable::kMaxStaleAfterMs);
    TEST_ASSERT_TRUE(slow.alerts.noData());
    TEST_ASSERT_LESS_OR_EQUAL(kSignalLostShowMs, slow.alarmed(600000));
}

// Switching the ignition off: the ECU sends that the engine stands still, or stops at once.
// The messages do not all have their turn at the same moment: the one that came first of the last ones is half a second old
// before the others are. On the bench that gave "RPM signal lost" for a moment when everything was switched off at once.
void test_all_data_gone_names_no_signal() {
    uint32_t seed = 7;
    const auto random = [&seed](uint32_t below) { return (seed = seed * 1103515245u + 12345u) / 65536u % below; };
    for (int round = 0; round < 200; ++round) {
        Bench b(kOilAndClt);
        b.ecu[Bench::kRpm].everyMs = 20 + random(60);
        b.ecu[Bench::kOil].everyMs = 50 + random(200);
        b.ecu[Bench::kClt].everyMs = 100 + random(200);  // three times a second at the least
        b.run(12000 + random(700));
        b.silence();
        bool named = false;
        for (int i = 0; i < 70; ++i) {
            b.tick();
            named = named || b.alerts.state(0).signalLost || b.alerts.state(1).signalLost;
        }
        TEST_ASSERT_FALSE(named);
        TEST_ASSERT_TRUE(b.alerts.noData());
    }
}

void test_ignition_off() {
    Bench b(kOilFlashes);
    b.run(10000);
    b.ecu[Bench::kRpm].value = 0;
    b.run(100);
    b.silence();
    TEST_ASSERT_EQUAL(0, b.alarmed(600000));

    Bench cut(kOilFlashes);
    cut.run(10000);
    cut.silence();
    const uint32_t shown = cut.alarmed(3600000);
    TEST_ASSERT_GREATER_THAN(kSignalLostShowMs - 1000, shown);
    TEST_ASSERT_LESS_THAN(kSignalLostShowMs + 2000, shown);
}

// All messages fall away for a moment (a bad contact, the ECU that starts again) and come back, the fast ones first. The slow
// ones are not lost then: they have not had their turn yet.
void test_back_after_a_gap() {
    for (const uint32_t slow : {100u, 200u, 500u, 1000u}) {
        for (const uint32_t gap : {150u, 400u, 600u, 2000u, 45000u}) {
            Bench b(kOilAndClt);
            b.ecu[Bench::kOil].everyMs = slow;
            b.ecu[Bench::kClt].everyMs = 1000;
            b.run(20000);
            b.silence();
            b.run(gap);
            b.ecu[Bench::kRpm] = {20, 3000, b.now};
            b.ecu[Bench::kOil] = {slow, 300, b.now + slow};
            b.ecu[Bench::kClt] = {1000, 90, b.now + 1000};
            for (int i = 0; i < 100; ++i) {
                b.tick();
                char what[80];
                snprintf(what, sizeof what, "every %u ms, gone for %u ms, %d ms after it", unsigned(slow), unsigned(gap), int(i * kFrameMs));
                TEST_ASSERT_TRUE_MESSAGE(b.alerts.began().empty(), what);
            }
        }
    }
}

// The bus comes back in pieces: a message or two, and then nothing for a while again. On a bus with only the ECU and the dashboard
// that is what is seen while the dashboard only listens after trouble: one frame, which the ECU repeats until it is acknowledged.
void test_back_in_pieces() {
    for (const size_t first : {Bench::kRpm, Bench::kOil, Bench::kClt}) {
        for (const uint32_t gap : {700u, 3000u, 10000u, 45000u}) {
            for (const uint32_t again : {150u, 700u, 1500u, 2300u, 5000u, 10000u}) {
                for (const int frames : {1, 2, 6}) {
                    Bench b(kOilAndClt);
                    b.run(20000);
                    char what[100];
                    snprintf(what, sizeof what, "gone for %u ms, %d of slot %u, gone for %u ms", unsigned(gap), frames, unsigned(first), unsigned(again));
                    const auto quiet = [&](uint32_t ms) {
                        for (uint32_t t = 0; t < ms; t += kFrameMs) {
                            b.tick();
                            for (int slot = 0; slot < 3; ++slot) TEST_ASSERT_FALSE_MESSAGE(b.watch.lost(slot), what);
                        }
                    };
                    b.silence();
                    quiet(gap);
                    b.ecu[first] = {20, b.ecu[first].value, b.now};
                    quiet(uint32_t(frames) * kFrameMs);
                    b.silence();
                    quiet(again);
                    for (Message& m : b.ecu) m = {20, m.value, b.now};
                    quiet(3000);
                }
            }
        }
    }
}

// A bad contact: the bus is there for a moment and gone again, over and over, with quick and slow messages that go on at the ECU.
void test_a_bus_that_comes_and_goes() {
    uint32_t seed = 20261224;
    const auto random = [&](uint32_t from, uint32_t to) {
        seed = seed * 1664525u + 1013904223u;
        return from + (seed >> 8) % (to - from + 1);
    };
    for (int round = 0; round < 300; ++round) {
        Bench b(kOilAndClt);
        b.ecu[Bench::kOil].everyMs = random(20, 200);
        b.ecu[Bench::kClt].everyMs = random(20, 300);  // three times a second at the least, see above
        const std::vector<Message> all = b.ecu;
        b.run(20000);
        std::string story = "oil every " + std::to_string(all[Bench::kOil].everyMs) + ", clt every " + std::to_string(all[Bench::kClt].everyMs);
        // How long each had to wait for its turn while the bus was there.
        std::vector<uint32_t> waited(3, 0);
        for (int piece = 0; piece < 12; ++piece) {
            const std::vector<Message> before = b.ecu;
            const uint32_t gap = random(1, 3) == 1 ? random(100, 20000) : random(100, 1500);
            story += "; gone " + std::to_string(gap);
            b.silence();
            const auto look = [&] {
                b.tick();
                for (size_t slot = 0; slot < 3; ++slot) {
                    TEST_ASSERT_FALSE_MESSAGE(b.watch.lost(int(slot)), (story + ": slot " + std::to_string(slot) + ", waited " + std::to_string(waited[slot])).c_str());
                }
            };
            for (uint32_t ms = 0; ms < gap; ms += kFrameMs) look();
            b.ecu = before;
            for (size_t i = 0; i < b.ecu.size(); ++i) {
                while (int32_t(b.ecu[i].nextMs - b.now) < 0) b.ecu[i].nextMs += all[i].everyMs;
            }
            const uint32_t there = random(1, 1200);
            story += ", there " + std::to_string(there);
            for (uint32_t ms = 0; ms < there; ms += kFrameMs) {
                for (size_t slot = 0; slot < 3; ++slot) waited[slot] = int32_t(b.ecu[slot].nextMs - b.now) <= int32_t(kFrameMs) ? 0 : waited[slot] + kFrameMs;
                look();
            }
        }
    }
}

// One that does not come back after the gap is lost all the same, and so is one that was gone before it.
void test_not_back_after_a_gap() {
    Bench b(kOilFlashes);
    b.run(10000);
    b.silence();
    b.run(3000);
    b.ecu[Bench::kRpm].everyMs = b.ecu[Bench::kClt].everyMs = 20;
    b.run(kAlertHoldMs + 200);
    TEST_ASSERT_TRUE(b.anything());
    TEST_ASSERT_FALSE(b.alerts.noData());

    Bench before(kOilFlashes);
    before.run(10000);
    before.ecu[Bench::kOil].everyMs = 0;
    before.run(2000);
    TEST_ASSERT_TRUE(before.anything());
    before.ecu[Bench::kRpm].everyMs = before.ecu[Bench::kClt].everyMs = 0;
    before.run(3000);
    before.ecu[Bench::kRpm].everyMs = before.ecu[Bench::kClt].everyMs = 20;
    before.run(100);
    TEST_ASSERT_TRUE(before.watch.lost(Bench::kOil));
}

// The screen stands still for a moment (a page that is read) just while the ECU starts again: the last readings before the gap
// came in while nobody looked.
void test_back_after_a_gap_that_nobody_saw() {
    for (const uint32_t still : {200u, 400u, 700u, 1100u}) {
        for (const uint32_t gap : {600u, 900u}) {
            Bench b(kOilAndClt);
            b.ecu[Bench::kOil].everyMs = 100;
            b.ecu[Bench::kClt].everyMs = 500;
            b.run(20000);
            for (uint32_t ms = 0; ms < still; ms += kFrameMs) b.send();
            b.silence();
            for (uint32_t ms = 0; ms < gap; ms += kFrameMs) b.send();
            b.ecu[Bench::kRpm] = {20, 3000, b.now};
            b.ecu[Bench::kOil] = {100, 300, b.now + 100};
            b.ecu[Bench::kClt] = {500, 90, b.now + 500};
            for (int i = 0; i < 100; ++i) {
                b.tick();
                TEST_ASSERT_TRUE(b.alerts.began().empty());
            }
        }
    }
    // One that really went away in that time is still found.
    Bench b(kOilFlashes);
    b.run(10000);
    b.ecu[Bench::kOil].everyMs = 0;
    for (int i = 0; i < 30; ++i) b.send();
    b.run(kAlertHoldMs + 1500);
    TEST_ASSERT_TRUE(b.watch.lost(Bench::kOil));
}

// Only slow messages: they do not make all data come and go either.
void test_a_slow_bus() {
    Bench b(kOilFlashes);
    for (Message& m : b.ecu) m.everyMs = 5000;
    b.run(20000);
    TEST_ASSERT_EQUAL(0, b.alarmed(200000));
    b.silence();
    b.run(5000 * 4);
    TEST_ASSERT_TRUE(b.alerts.noData());
}

// Another profile, the demo and a CAN start that was asked for clear the values, or start again.
void test_no_alarm_when_the_values_are_cleared() {
    Bench b(kOilFlashes);
    b.run(10000);
    b.values.clearAll();
    b.silence();
    TEST_ASSERT_EQUAL(0, b.alarmed(20000));

    Bench other(kOilFlashes);
    other.run(10000);
    other.source = 2;  // the slots mean something else now
    other.configure();
    other.ecu[Bench::kOil].everyMs = 0;
    TEST_ASSERT_EQUAL(0, other.alarmed(20000));

    Bench same(kOilFlashes);  // another page, or the pixel shift
    same.run(10000);
    same.ecu[Bench::kOil].everyMs = 0;
    same.run(1500);
    same.alerts.acknowledge();
    same.configure();
    same.run(100);
    TEST_ASSERT_TRUE(same.alerts.state(0).signalLost);
    TEST_ASSERT_FALSE(same.flashes());

    Bench demo(kOilFlashes);
    demo.run(10000);
    demo.watch.reset();
    demo.silence();
    TEST_ASSERT_EQUAL(0, demo.alarmed(20000));
}

// Without an RPM there is no telling whether the engine runs: an alarm, with an end.
void test_trouble_on_the_bus_is_no_alarm() {
    Bench b(R"({"key":"oil_press","alerts":[{"when":"below","limit":100}]},{"key":"clt","alerts":[{"when":"above","limit":110}]})");
    b.ecu[Bench::kClt].everyMs = 300;
    const auto seconds = [&](float s, bool quiet) {
        for (int i = 0; i < int(s * 1000 / kFrameMs); ++i) {
            b.tick();
            if (quiet) {
                TEST_ASSERT_FALSE(b.alerts.noData());
                TEST_ASSERT_TRUE(b.alerts.began().empty());
            }
        }
    };
    const std::vector<Message> sends = b.ecu;
    seconds(5, true);
    // The dashboard only listens, for so long, and nothing new comes in; then all of it again.
    for (const float wait : {0.7f, 3.0f, 12.0f}) {
        b.trouble = Excuse::All;
        for (Message& m : b.ecu) m.everyMs = 0;
        seconds(wait, true);
        b.trouble = Excuse::None;
        b.ecu = sends;
        seconds(5, true);
    }
    // Only the message that the ECU keeps up to date while it repeats it.
    b.trouble = Excuse::All;
    b.ecu[Bench::kOil].everyMs = b.ecu[Bench::kClt].everyMs = 0;
    seconds(10, true);
    b.trouble = Excuse::None;
    b.ecu = sends;
    seconds(5, true);
    // Trouble that ends in a silent bus: the alarm for that, half a second later.
    b.trouble = Excuse::All;
    for (Message& m : b.ecu) m.everyMs = 0;
    seconds(4, true);
    b.trouble = Excuse::None;
    seconds(0.4f, true);
    seconds(1, false);
    TEST_ASSERT_TRUE(b.alerts.noData());
    // And the other way round: something happens on the bus again, but there are no values yet.
    b.trouble = Excuse::All;
    seconds(1.1f, false);  // an alarm that ends stays for a second
    TEST_ASSERT_FALSE(b.alerts.noData());
    seconds(5, true);
    // Back, but one of them does not come any more: that is an alarm as always.
    b.trouble = Excuse::None;
    b.ecu = sends;
    b.ecu[Bench::kOil].everyMs = 0;
    seconds(3, false);
    TEST_ASSERT_TRUE(b.watch.lost(Bench::kOil));
    TEST_ASSERT_FALSE(b.watch.lost(Bench::kClt));
    // Trouble does not take that one away.
    b.trouble = Excuse::All;
    for (Message& m : b.ecu) m.everyMs = 0;
    seconds(3, false);
    TEST_ASSERT_TRUE(b.watch.lost(Bench::kOil));
}

void test_a_signal_that_is_gone_while_much_goes_wrong() {
    // One frame in ten goes wrong, and somebody else acknowledges, so this can take minutes. The alarm comes later, but it comes.
    Bench b(R"({"key":"oil_press","alerts":[{"when":"below","limit":100}]})");
    b.trouble = Excuse::Part;
    for (int i = 0; i < 300; ++i) b.tick();
    TEST_ASSERT_FALSE(b.watch.lost(Bench::kOil));
    b.ecu[Bench::kOil].everyMs = 0;
    int ticks = 0;
    for (; !b.watch.lost(Bench::kOil) && ticks < 1000; ++ticks) b.tick();
    TEST_ASSERT_INT_WITHIN(200, 2000, ticks * int(kFrameMs));
    TEST_ASSERT_FALSE(b.watch.lost(Bench::kClt));
}

void test_without_an_rpm() {
    Bench b(R"({"key":"clt","alerts":[{"when":"above","limit":105,"style":"flash","color":"#FF0000"}]})", {"clt", "oil_press"});
    b.run(5000);
    b.ecu[0].everyMs = 0;
    b.run(1500);
    TEST_ASSERT_TRUE(b.flashes());
    b.run(kSignalLostShowMs);
    TEST_ASSERT_FALSE(b.anything());

    Bench never(kOilFlashes);  // the profile has one, but this ECU never sends it
    never.ecu[Bench::kRpm].everyMs = 0;
    never.run(5000);
    never.ecu[Bench::kOil].everyMs = 0;
    never.run(1500);
    TEST_ASSERT_TRUE(never.flashes());
}

// millis() starts again after 49.7 days.
void test_when_the_clock_wraps() {
    Bench b(kOilFlashes);
    b.now = 0xFFFFFFFFu - 12000;
    TEST_ASSERT_EQUAL(0, b.alarmed(20000));
    b.ecu[Bench::kOil].everyMs = 0;
    b.run(1500);
    TEST_ASSERT_TRUE(b.flashes());
}

void test_the_setting_in_the_file() {
    TEST_ASSERT_TRUE(ScreenConfig{}.signalLostAlert);
    const Screen without(R"({"values":[{"key":"clt"}]})", {});  // a file from before the setting
    TEST_ASSERT_TRUE(without.cfg.signalLostAlert);
    TEST_ASSERT_TRUE(serializeScreenConfig(without.cfg).find("signalLostAlert") == std::string::npos);
    const Screen off(R"({"values":[{"key":"clt"}],"signalLostAlert":false})", {});
    TEST_ASSERT_FALSE(off.cfg.signalLostAlert);
    TEST_ASSERT_FALSE(Screen(serializeScreenConfig(off.cfg), {}).cfg.signalLostAlert);
    TEST_ASSERT_TRUE(Screen(R"({"signalLostAlert":"no"})", {}).cfg.signalLostAlert);  // no choice at all
}

// Safe mode: the standard pages, with the user's own values and alerts.
void test_the_screen_of_safe_mode() {
    Screen yours(R"({"values":[{"key":"clt","label":"Water","showIn":"degF","alerts":[
        {"when":"above","limit":105,"style":"flash","color":"#FF0000","text":"HOT"}]},{"key":"rpm","enabled":false}],
        "pages":[{"layout":"custom","custom":{"items":[{"type":"clock","x":10,"y":10,"w":100,"h":50}]}}],
        "units":{"pressure":"psi"},"theme":{"background":"#FF0000"},"shiftLight":{"enabled":true,"rpm":6000},
        "signalLostAlert":false})", {});
    const ScreenConfig safe = safeScreenConfig(yours.cfg);
    TEST_ASSERT_EQUAL(2, safe.values.size());
    TEST_ASSERT_EQUAL_STRING("Water", safe.values[0].label.c_str());
    TEST_ASSERT_EQUAL(1, safe.values[0].alerts.size());
    TEST_ASSERT_TRUE(safe.values[0].alerts[0] == yours.cfg.values[0].alerts[0]);
    TEST_ASSERT_TRUE(safe.values[0].showIn == yours.cfg.values[0].showIn);
    TEST_ASSERT_FALSE(safe.values[1].enabled);

    // For the rest the standard screen, but for the units and the switch of the alarm.
    ScreenConfig rest = safe;
    const ScreenConfig standard = defaultScreenConfig();
    rest.values = standard.values;
    TEST_ASSERT_TRUE(serializeScreenConfig(rest).find("psi") != std::string::npos);
    TEST_ASSERT_FALSE(rest.signalLostAlert);
    rest.units = standard.units;
    rest.signalLostAlert = true;
    TEST_ASSERT_EQUAL_STRING(serializeScreenConfig(standard).c_str(), serializeScreenConfig(rest).c_str());

    // Nothing that is on, so nothing with an alert either: the standard values.
    yours.cfg.values[0].enabled = false;
    TEST_ASSERT_EQUAL(standard.values.size(), safeScreenConfig(yours.cfg).values.size());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_the_engine_runs_after_a_moment);
    RUN_TEST(test_the_engine_may_still_turn);
    RUN_TEST(test_a_lost_signal_with_an_alert);
    RUN_TEST(test_as_severe_as_the_alerts_of_the_value);
    RUN_TEST(test_the_signal_of_a_condition);
    RUN_TEST(test_what_is_not_watched);
    RUN_TEST(test_what_never_came_in);
    RUN_TEST(test_not_before_the_engine_runs);
    RUN_TEST(test_slow_messages_do_not_flicker);
    RUN_TEST(test_a_signal_that_comes_and_goes);
    RUN_TEST(test_no_can_data_at_all);
    RUN_TEST(test_all_data_gone_is_one_alarm);
    RUN_TEST(test_all_data_gone_names_no_signal);
    RUN_TEST(test_ignition_off);
    RUN_TEST(test_back_after_a_gap);
    RUN_TEST(test_back_in_pieces);
    RUN_TEST(test_a_bus_that_comes_and_goes);
    RUN_TEST(test_not_back_after_a_gap);
    RUN_TEST(test_back_after_a_gap_that_nobody_saw);
    RUN_TEST(test_a_slow_bus);
    RUN_TEST(test_no_alarm_when_the_values_are_cleared);
    RUN_TEST(test_trouble_on_the_bus_is_no_alarm);
    RUN_TEST(test_a_signal_that_is_gone_while_much_goes_wrong);
    RUN_TEST(test_without_an_rpm);
    RUN_TEST(test_when_the_clock_wraps);
    RUN_TEST(test_the_setting_in_the_file);
    RUN_TEST(test_the_screen_of_safe_mode);
    return UNITY_END();
}
