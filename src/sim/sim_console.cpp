#include "sim_console.h"

#include <Arduino.h>

#include <cstdlib>
#include <cstring>
#include <string>

namespace sim {
namespace {

constexpr size_t kLineMax = 96;

bool parseInt(const char* text, long& out) {
    if (text == nullptr || *text == '\0') return false;
    char* end = nullptr;
    out = strtol(text, &end, 0);
    return end != nullptr && *end == '\0';
}

// "on"/"off" -> true/false; false when it is neither.
bool parseOnOff(const char* text, bool& on) {
    if (text == nullptr) return false;
    if (strcasecmp(text, "on") == 0) on = true;
    else if (strcasecmp(text, "off") == 0) on = false;
    else return false;
    return true;
}

void reply(bool ok, const std::string& why, const char* done) {
    if (ok) Serial.println(done);
    else Serial.printf("Not changed: %s.\n", why.c_str());
}

void handle(Engine& engine, char* line) {
    const char* cmd = strtok(line, " \t");
    if (cmd == nullptr) return;
    const char* a1 = strtok(nullptr, " \t");
    const char* a2 = strtok(nullptr, " \t");
    std::string why;
    bool on = false;

    if (strcasecmp(cmd, "help") == 0 || strcmp(cmd, "?") == 0) {
        printHelp();
    } else if (strcasecmp(cmd, "status") == 0) {
        Serial.print(engine.statusText().c_str());
    } else if (strcasecmp(cmd, "errors") == 0) {
        if (a1 != nullptr && strcasecmp(a1, "clear") == 0) {
            engine.clearErrors();
            Serial.println("Error codes cleared.");
        } else {
            Serial.print(engine.errorsText().c_str());
        }
    } else if (strcasecmp(cmd, "values") == 0) {
        Serial.print(engine.valuesText().c_str());
    } else if (strcasecmp(cmd, "ecu") == 0) {
        if (a1 == nullptr) {
            Serial.printf("ECUs: %s. 'ecu <name>' switches.\n", engine.ecuList().c_str());
            return;
        }
        reply(engine.setEcu(a1, why), why, "ECU changed.");
    } else if (strcasecmp(cmd, "scenario") == 0) {
        if (a1 == nullptr) {
            Serial.println("Scenarios: idle, sweep, drive, warmup, alerts, flags, limits, dropout, fixed.");
            return;
        }
        reply(engine.setScenario(a1, why), why, "Scenario changed.");
    } else if (strcasecmp(cmd, "set") == 0) {
        if (a1 == nullptr) {
            Serial.println("Usage: set <channel> <value>|off, or set off (all back to idle values)");
            return;
        }
        const bool all = strcasecmp(a1, "off") == 0 || strcasecmp(a1, "none") == 0;
        reply(engine.setFixed(a1, a2, why), why,
              all ? "Fixed values cleared: idle values." : "Set (scenario fixed).");
    } else if (strcasecmp(cmd, "rate") == 0) {
        if (a1 == nullptr) {
            Serial.print(engine.ratesText().c_str());
            return;
        }
        reply(engine.setRate(a1, a2, why), why, "Rate changed (until the next 'ecu' or restart).");
    } else if (strcasecmp(cmd, "skip") == 0) {
        if (a1 == nullptr) {
            Serial.print(engine.ratesText().c_str());
            return;
        }
        reply(engine.skip(a1, why), why, strcasecmp(a1, "none") == 0 ? "All messages are sent." : "Left out.");
    } else if (strcasecmp(cmd, "noise") == 0) {
        if (!parseOnOff(a1, on)) {
            Serial.println("Usage: noise on|off");
            return;
        }
        engine.setNoise(on);
        Serial.println(on ? "Also sending IDs that are not in the DBC." : "No extra IDs.");
    } else if (strcasecmp(cmd, "bitrate") == 0) {
        long kbps = 0;
        if (!parseInt(a1, kbps)) {
            Serial.println("Usage: bitrate 125|250|500|1000");
            return;
        }
        reply(engine.setBitrate(uint32_t(kbps) * 1000u, why), why, "Bitrate changed.");
    } else if (strcasecmp(cmd, "ack") == 0) {
        if (!parseOnOff(a1, on)) {
            Serial.println("Usage: ack on|off (off: frames need no ACK, the controller's self-test mode)");
            return;
        }
        engine.setNeedAck(on);
        Serial.println(on ? "Frames need an ACK (normal mode)." : "Frames need no ACK (self-test mode).");
    } else if (strcasecmp(cmd, "pins") == 0) {
        long tx = 0, rx = 0;
        if (!parseInt(a1, tx) || !parseInt(a2, rx)) {
            Serial.println("Usage: pins <tx> <rx>, for example: pins 21 22");
            return;
        }
        reply(engine.setPins(int(tx), int(rx), why), why, "Pins changed.");
    } else if (strcasecmp(cmd, "led") == 0) {
        long pin = -1;
        if (a1 == nullptr || (strcasecmp(a1, "off") != 0 && !parseInt(a1, pin))) {
            Serial.println("Usage: led <pin>|off");
            return;
        }
        reply(engine.setLedPin(int(pin), why), why, "LED changed.");
    } else if (strcasecmp(cmd, "start") == 0) {
        engine.setRunning(true);
        Serial.println("Sending.");
    } else if (strcasecmp(cmd, "stop") == 0) {
        engine.setRunning(false);
        Serial.println("Stopped: no frames until 'start'.");
    } else if (strcasecmp(cmd, "reboot") == 0) {
        Serial.println("Restarting.");
        Serial.flush();
        ESP.restart();
    } else {
        Serial.printf("Unknown command '%s'. Type 'help'.\n", cmd);
    }
}

}  // namespace

void printHelp() {
    Serial.println(
        "Commands:\n"
        "  help                      this list\n"
        "  status                    ECU, scenario, bus, frames sent, errors, bus load, faults\n"
        "  errors [clear]            every bus error by its code / clear the list\n"
        "  values                    the scenario's values now and the signals that carry them\n"
        "  ecu [me442|emu|haltech]   the ECU whose messages are sent\n"
        "  scenario [name]           idle, sweep, drive, warmup, alerts, flags, limits, dropout, fixed\n"
        "                            (the BOOT button goes to the next one)\n"
        "  set <channel> <value>|off a fixed value, scenario fixed (set off: all back)\n"
        "  rate [<id> <hz>|default]  list the messages / another rate for one (0 = off)\n"
        "  skip [<id>|none]          list / leave a message out / send all again\n"
        "  noise on|off              also send IDs that are not in the DBC\n"
        "  bitrate 125|250|500|1000  CAN bitrate in kbit/s\n"
        "  ack on|off                off: frames need no ACK (self-test mode)\n"
        "  pins <tx> <rx>            transceiver pins (default 21 22)\n"
        "  led <pin>|off             the LED (default 2)\n"
        "  stop | start              no frames at all / send again\n"
        "  reboot                    restart the simulator\n"
        "IDs as 0x305 or 773. Settings are kept after a restart; set values and rates are not.");
}

void consolePoll(Engine& engine) {
    static char line[kLineMax];
    static size_t len = 0;
    while (Serial.available() > 0) {
        const int ch = Serial.read();
        if (ch == '\r' || ch == '\n') {
            if (len > 0) {
                line[len] = '\0';
                Serial.printf("> %s\n", line);
                handle(engine, line);
                len = 0;
            }
        } else if (ch == 0x08 || ch == 0x7F) {
            if (len > 0) --len;
        } else if (len < kLineMax - 1 && ch >= 0x20) {
            line[len++] = char(ch);
        }
    }
}

}  // namespace sim
