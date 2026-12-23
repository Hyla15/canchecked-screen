#include "sim_settings.h"

#include <Preferences.h>

#include <cstring>

namespace sim {
namespace {

constexpr const char* kNamespace = "sim";

// Writes a value only when it changed.
template <typename T>
void putChanged(Preferences& p, const char* key, T value, T (Preferences::*get)(const char*, T),
                size_t (Preferences::*put)(const char*, T)) {
    if (!p.isKey(key) || (p.*get)(key, T{}) != value) (p.*put)(key, value);
}

}  // namespace

Settings loadSettings() {
    Settings s;
    Preferences p;
    if (!p.begin(kNamespace, true)) return s;  // nothing saved yet
    s.ecu = p.getUChar("ecu", s.ecu);
    s.scenario = p.getUChar("scenario", s.scenario);
    s.bitrate = p.getULong("bitrate", s.bitrate);
    s.txPin = p.getChar("tx", s.txPin);
    s.rxPin = p.getChar("rx", s.rxPin);
    s.ledPin = p.getChar("led", s.ledPin);
    s.needAck = p.getBool("ack", s.needAck);
    s.resend = p.getBool("resend", s.resend);
    s.running = p.getBool("run", s.running);
    s.noise = p.getBool("noise", s.noise);
    const size_t len = p.isKey("skip") ? p.getBytesLength("skip") : 0;
    if (len > 0 && len % sizeof(PackedId) == 0 && len <= sizeof s.skip) {
        s.skipCount = uint8_t(p.getBytes("skip", s.skip, sizeof s.skip) / sizeof(PackedId));
    }
    p.end();
    return s;
}

// Only keys whose value changed are written.
void saveSettings(const Settings& s) {
    Preferences p;
    if (!p.begin(kNamespace, false)) {
        log_e("cannot open NVS namespace '%s'", kNamespace);
        return;
    }
    putChanged(p, "ecu", s.ecu, &Preferences::getUChar, &Preferences::putUChar);
    putChanged(p, "scenario", s.scenario, &Preferences::getUChar, &Preferences::putUChar);
    putChanged(p, "bitrate", s.bitrate, &Preferences::getULong, &Preferences::putULong);
    putChanged(p, "tx", s.txPin, &Preferences::getChar, &Preferences::putChar);
    putChanged(p, "rx", s.rxPin, &Preferences::getChar, &Preferences::putChar);
    putChanged(p, "led", s.ledPin, &Preferences::getChar, &Preferences::putChar);
    putChanged(p, "ack", s.needAck, &Preferences::getBool, &Preferences::putBool);
    putChanged(p, "resend", s.resend, &Preferences::getBool, &Preferences::putBool);
    putChanged(p, "run", s.running, &Preferences::getBool, &Preferences::putBool);
    putChanged(p, "noise", s.noise, &Preferences::getBool, &Preferences::putBool);
    const size_t bytes = s.skipCount * sizeof(PackedId);
    if (bytes == 0) {
        if (p.isKey("skip")) p.remove("skip");
    } else {
        PackedId old[Settings::kMaxSkip] = {};
        const bool same = p.isKey("skip") && p.getBytesLength("skip") == bytes &&
                          p.getBytes("skip", old, sizeof old) == bytes && std::memcmp(old, s.skip, bytes) == 0;
        if (!same) p.putBytes("skip", s.skip, bytes);
    }
    p.end();
}

}  // namespace sim
