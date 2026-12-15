#include "sim_settings.h"

#include <Preferences.h>

#include <cstring>

namespace sim {
namespace {

constexpr const char* kNamespace = "sim";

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
    s.running = p.getBool("run", s.running);
    s.noise = p.getBool("noise", s.noise);
    const size_t len = p.isKey("skip") ? p.getBytesLength("skip") : 0;
    if (len > 0 && len % sizeof(uint32_t) == 0 && len <= sizeof s.skip) {
        s.skipCount = uint8_t(p.getBytes("skip", s.skip, sizeof s.skip) / sizeof(uint32_t));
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
    if (!p.isKey("ecu") || p.getUChar("ecu") != s.ecu) p.putUChar("ecu", s.ecu);
    if (!p.isKey("scenario") || p.getUChar("scenario") != s.scenario) p.putUChar("scenario", s.scenario);
    if (!p.isKey("bitrate") || p.getULong("bitrate") != s.bitrate) p.putULong("bitrate", s.bitrate);
    if (!p.isKey("tx") || p.getChar("tx") != s.txPin) p.putChar("tx", s.txPin);
    if (!p.isKey("rx") || p.getChar("rx") != s.rxPin) p.putChar("rx", s.rxPin);
    if (!p.isKey("led") || p.getChar("led") != s.ledPin) p.putChar("led", s.ledPin);
    if (!p.isKey("ack") || p.getBool("ack") != s.needAck) p.putBool("ack", s.needAck);
    if (!p.isKey("run") || p.getBool("run") != s.running) p.putBool("run", s.running);
    if (!p.isKey("noise") || p.getBool("noise") != s.noise) p.putBool("noise", s.noise);
    const size_t bytes = s.skipCount * sizeof(uint32_t);
    if (bytes == 0) {
        if (p.isKey("skip")) p.remove("skip");
    } else {
        uint32_t old[Settings::kMaxSkip] = {};
        const bool same = p.isKey("skip") && p.getBytesLength("skip") == bytes &&
                          p.getBytes("skip", old, sizeof old) == bytes && std::memcmp(old, s.skip, bytes) == 0;
        if (!same) p.putBytes("skip", s.skip, bytes);
    }
    p.end();
}

}  // namespace sim
