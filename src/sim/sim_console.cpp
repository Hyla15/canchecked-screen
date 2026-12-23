#include "sim_console.h"

#include <Arduino.h>

#include <cstdlib>
#include <cstring>
#include <string>

#include "dashcore/line_reader.h"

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

// One function per command: what it does with its arguments (nullptr: not given), and the
// answer on the serial port.
void cmdHelp(Engine&, const char*, const char*) { printHelp(); }

void cmdStatus(Engine& engine, const char*, const char*) { Serial.print(engine.statusText().c_str()); }

void cmdErrors(Engine& engine, const char* what, const char*) {
    if (what != nullptr && strcasecmp(what, "clear") == 0) {
        engine.clearErrors();
        Serial.println("Error codes cleared.");
    } else {
        Serial.print(engine.errorsText().c_str());
    }
}

void cmdValues(Engine& engine, const char*, const char*) { Serial.print(engine.valuesText().c_str()); }

void cmdEcu(Engine& engine, const char* id, const char*) {
    if (id == nullptr) {
        Serial.printf("ECUs: %s. 'ecu <name>' switches.\n", engine.ecuList().c_str());
        return;
    }
    std::string why;
    reply(engine.setEcu(id, why), why, "ECU changed.");
}

void cmdScenario(Engine& engine, const char* name, const char*) {
    if (name == nullptr) {
        Serial.printf("Scenarios: %s.\n", engine.scenarioList().c_str());
        return;
    }
    std::string why;
    reply(engine.setScenario(name, why), why, "Scenario changed.");
}

void cmdSet(Engine& engine, const char* channel, const char* value) {
    if (channel == nullptr) {
        Serial.println("Usage: set <channel> <value>|off, or set off (all back to idle values)");
        return;
    }
    const bool all = strcasecmp(channel, "off") == 0 || strcasecmp(channel, "none") == 0;
    std::string why;
    reply(engine.setFixed(channel, value, why), why, all ? "Fixed values cleared: idle values." : "Set (scenario fixed).");
}

void cmdRate(Engine& engine, const char* id, const char* hz) {
    if (id == nullptr) {
        Serial.print(engine.ratesText().c_str());
        return;
    }
    std::string why;
    reply(engine.setRate(id, hz, why), why, "Rate changed (until the next 'ecu' or restart).");
}

void cmdSkip(Engine& engine, const char* id, const char*) {
    if (id == nullptr) {
        Serial.print(engine.ratesText().c_str());
        return;
    }
    std::string why;
    reply(engine.skip(id, why), why, strcasecmp(id, "none") == 0 ? "All messages are sent." : "Left out.");
}

void cmdNoise(Engine& engine, const char* text, const char*) {
    bool on = false;
    if (!parseOnOff(text, on)) {
        Serial.println("Usage: noise on|off");
        return;
    }
    engine.setNoise(on);
    Serial.println(on ? "Also sending IDs that are not in the DBC." : "No extra IDs.");
}

void cmdBitrate(Engine& engine, const char* text, const char*) {
    long kbps = 0;
    if (!parseInt(text, kbps)) {
        Serial.println("Usage: bitrate 125|250|500|1000");
        return;
    }
    std::string why;
    reply(engine.setBitrate(uint32_t(kbps) * 1000u, why), why, "Bitrate changed.");
}

void cmdAck(Engine& engine, const char* text, const char*) {
    bool on = false;
    if (!parseOnOff(text, on)) {
        Serial.println("Usage: ack on|off (off: frames need no ACK, the controller's self-test mode)");
        return;
    }
    engine.setNeedAck(on);
    Serial.println(on ? "Frames need an ACK (normal mode)." : "Frames need no ACK (self-test mode).");
}

void cmdResend(Engine& engine, const char* text, const char*) {
    bool on = false;
    if (!parseOnOff(text, on)) {
        Serial.println("Usage: resend on|off (on: a frame that fails goes out again until it arrives, as an ECU does)");
        return;
    }
    engine.setResend(on);
    Serial.println(on ? "A frame that fails goes out again until it arrives." : "Each frame goes out once.");
}

void cmdJam(Engine& engine, const char* text, const char*) {
    long ms = 0;
    std::string why;
    if (!parseInt(text, ms)) {
        Serial.println("Usage: jam <ms>");
        return;
    }
    reply(engine.jam(ms < 0 ? 0 : uint32_t(ms), why), why, "The bus was disturbed; sending again.");
}

void cmdCrowd(Engine& engine, const char* idsText, const char* rateText) {
    long ids = 0, rate = 16000;
    std::string why;
    if (idsText != nullptr && strcasecmp(idsText, "off") == 0) {
        rate = 0;
    } else if (!parseInt(idsText, ids) || (rateText != nullptr && !parseInt(rateText, rate)) || ids < 0 || rate < 0) {
        Serial.println("Usage: crowd <ids> [<frames/s>]|off (no rate: as many as fit on the bus)");
        return;
    }
    reply(engine.setCrowd(uint32_t(ids), uint32_t(rate), why), why, ids > 0 ? "Other IDs are sent as well." : "No other IDs.");
}

void cmdPins(Engine& engine, const char* txText, const char* rxText) {
    long tx = 0, rx = 0;
    if (!parseInt(txText, tx) || !parseInt(rxText, rx)) {
        Serial.println("Usage: pins <tx> <rx>, for example: pins 21 22");
        return;
    }
    std::string why;
    reply(engine.setPins(int(tx), int(rx), why), why, "Pins changed.");
}

void cmdLed(Engine& engine, const char* text, const char*) {
    long pin = -1;
    if (text == nullptr || (strcasecmp(text, "off") != 0 && !parseInt(text, pin))) {
        Serial.println("Usage: led <pin>|off");
        return;
    }
    std::string why;
    reply(engine.setLedPin(int(pin), why), why, "LED changed.");
}

void cmdStart(Engine& engine, const char*, const char*) {
    engine.setRunning(true);
    Serial.println("Sending.");
}

void cmdStop(Engine& engine, const char*, const char*) {
    engine.setRunning(false);
    Serial.println("Stopped: no frames until 'start'.");
}

void cmdReboot(Engine&, const char*, const char*) {
    Serial.println("Restarting.");
    Serial.flush();
    ESP.restart();
}

const struct {
    const char* name;
    void (*run)(Engine& engine, const char* a1, const char* a2);
} kCommands[] = {
    {"help", cmdHelp},         {"?", cmdHelp},     {"status", cmdStatus}, {"errors", cmdErrors},
    {"values", cmdValues},     {"ecu", cmdEcu},    {"scenario", cmdScenario}, {"set", cmdSet},
    {"rate", cmdRate},         {"skip", cmdSkip},  {"noise", cmdNoise},   {"bitrate", cmdBitrate},
    {"ack", cmdAck},           {"resend", cmdResend}, {"jam", cmdJam},   {"crowd", cmdCrowd},
    {"pins", cmdPins},  {"led", cmdLed},       {"start", cmdStart},
    {"stop", cmdStop},         {"reboot", cmdReboot},
};

void handle(Engine& engine, char* line) {
    const char* name = strtok(line, " \t");
    if (name == nullptr) return;
    const char* a1 = strtok(nullptr, " \t");
    const char* a2 = strtok(nullptr, " \t");
    for (const auto& command : kCommands) {
        if (strcasecmp(name, command.name) == 0) {
            command.run(engine, a1, a2);
            return;
        }
    }
    Serial.printf("Unknown command '%s'. Type 'help'.\n", name);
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
        "  crowd <ids> [<frames/s>]  hundreds of other IDs, as many frames as fit on the bus / off\n"
        "  bitrate 125|250|500|1000  CAN bitrate in kbit/s\n"
        "  ack on|off                off: frames need no ACK (self-test mode)\n"
        "  resend on|off             on: a frame that fails goes out again until it arrives, as an ECU does\n"
        "  jam <ms>                  random pulses on the bus for so long, as of a bad contact\n"
        "  pins <tx> <rx>            transceiver pins (default 21 22)\n"
        "  led <pin>|off             the LED (default 2)\n"
        "  stop | start              no frames at all / send again\n"
        "  reboot                    restart the simulator\n"
        "IDs as 0x305 or 773. Settings are kept after a restart; set values and rates are not.");
}

void consolePoll(Engine& engine) {
    static dash::LineReader<kLineMax> reader;
    while (Serial.available() > 0) {
        char* line = reader.feed(Serial.read());
        if (line == nullptr) continue;
        Serial.printf("> %s\n", line);
        handle(engine, line);
    }
}

}  // namespace sim
