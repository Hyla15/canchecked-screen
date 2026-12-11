#include "sim_settings.h"

#include <Preferences.h>

namespace sim {
namespace {

constexpr const char* kNamespace = "sim";

}  // namespace

Settings loadSettings() {
    Settings s;
    Preferences p;
    if (!p.begin(kNamespace, true)) return s;  // nothing saved yet
    s.ecu = p.getUChar("ecu", s.ecu);
    s.bitrate = p.getULong("bitrate", s.bitrate);
    s.txPin = p.getChar("tx", s.txPin);
    s.rxPin = p.getChar("rx", s.rxPin);
    s.running = p.getBool("run", s.running);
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
    if (!p.isKey("bitrate") || p.getULong("bitrate") != s.bitrate) p.putULong("bitrate", s.bitrate);
    if (!p.isKey("tx") || p.getChar("tx") != s.txPin) p.putChar("tx", s.txPin);
    if (!p.isKey("rx") || p.getChar("rx") != s.rxPin) p.putChar("rx", s.rxPin);
    if (!p.isKey("run") || p.getBool("run") != s.running) p.putBool("run", s.running);
    p.end();
}

}  // namespace sim
