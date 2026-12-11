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

    if (strcasecmp(cmd, "help") == 0 || strcmp(cmd, "?") == 0) {
        printHelp();
    } else if (strcasecmp(cmd, "status") == 0) {
        Serial.print(engine.statusText().c_str());
    } else if (strcasecmp(cmd, "ecu") == 0) {
        if (a1 == nullptr) {
            Serial.printf("ECUs: %s. 'ecu <name>' switches.\n", engine.ecuList().c_str());
            return;
        }
        reply(engine.setEcu(a1, why), why, "ECU changed.");
    } else if (strcasecmp(cmd, "bitrate") == 0) {
        long kbps = 0;
        if (!parseInt(a1, kbps)) {
            Serial.println("Usage: bitrate 125|250|500|1000");
            return;
        }
        reply(engine.setBitrate(uint32_t(kbps) * 1000u, why), why, "Bitrate changed.");
    } else if (strcasecmp(cmd, "pins") == 0) {
        long tx = 0, rx = 0;
        if (!parseInt(a1, tx) || !parseInt(a2, rx)) {
            Serial.println("Usage: pins <tx> <rx>, for example: pins 21 22");
            return;
        }
        reply(engine.setPins(int(tx), int(rx), why), why, "Pins changed.");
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
        "  status                    ECU, bus, frames sent, errors, bus load\n"
        "  ecu [me442|emu|haltech]   the ECU whose messages are sent\n"
        "  bitrate 125|250|500|1000  CAN bitrate in kbit/s\n"
        "  pins <tx> <rx>            transceiver pins (default 21 22)\n"
        "  stop | start              no frames at all / send again\n"
        "  reboot                    restart the simulator\n"
        "Settings are kept after a restart.");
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
