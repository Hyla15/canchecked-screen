// A router and a phone for the bench, told over the serial console (115200) what to do. Each command answers with lines that
// end with "ok" or "failed: ...". Nothing is stored: after a restart it does nothing.
//
//   ap <name> <password> <channel> [<n>]   be a router: 192.168.<n>.1 (50), DHCP, no internet
//   ap off
//   sta <name> <password> | sta off        be a phone on that network
//   get <path> [<name for Host>]           a GET to the router's address (as a phone does): status, bytes, time
//   loop <seconds> <path>                  the same over and over; how many, how slow at most, how many failed
//   post <path> <json>
//   power <dBm>                            how strong the router sends (2 to 19): a weak signal
//   status                                 who is here, where am I

#include <Arduino.h>
#include <WiFi.h>

#include <string>

namespace {

constexpr uint32_t kJoinMs = 20000, kAnswerMs = 15000;

struct Answer {
    int status = 0;
    uint32_t bytes = 0, ms = 0;
    String start;  // of the content
};

Answer request(const char* method, const String& path, const String& host, const String& body) {
    Answer a;
    const uint32_t t0 = millis();
    WiFiClient c;
    if (!c.connect(WiFi.gatewayIP(), 80, 5000)) {
        a.ms = millis() - t0;
        return a;
    }
    String head = String(method) + " " + path + " HTTP/1.1\r\nHost: " + (host.length() ? host : WiFi.gatewayIP().toString()) + "\r\nConnection: close\r\n";
    if (body.length() || strcmp(method, "GET") != 0) head += "Content-Type: application/json\r\nContent-Length: " + String(body.length()) + "\r\n";
    c.print(head + "\r\n" + body);
    String line;
    bool content = false;
    int32_t left = -1;
    uint8_t buf[1024];
    uint32_t last = millis();
    while (millis() - last < kAnswerMs) {
        const int n = c.available();
        if (n <= 0) {
            if (!c.connected()) break;
            delay(1);
            continue;
        }
        last = millis();
        if (!content) {
            const char ch = char(c.read());
            if (ch != '\n') {
                if (ch != '\r') line += ch;
                continue;
            }
            if (line.startsWith("HTTP/")) a.status = line.substring(9, 12).toInt();
            String low = line;
            low.toLowerCase();
            if (low.startsWith("content-length:")) left = low.substring(15).toInt();
            if (line.isEmpty()) content = true;
            line = "";
            if (content && left == 0) break;
            continue;
        }
        const int got = c.read(buf, sizeof buf);
        for (int i = 0; i < got && a.start.length() < 200; ++i) a.start += char(buf[i]);
        a.bytes += uint32_t(got);
        if (left > 0 && a.bytes >= uint32_t(left)) break;
    }
    a.ms = millis() - t0;
    if (left > 0 && a.bytes < uint32_t(left)) a.status = -a.status;  // it broke off
    return a;
}

void ap(const String& name, const String& password, int channel, int n) {
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_AP);
    const IPAddress me(192, 168, n, 1);
    WiFi.softAPConfig(me, me, IPAddress(255, 255, 255, 0));
    const bool ok = WiFi.softAP(name.c_str(), password.c_str(), channel);
    Serial.printf("router '%s' on channel %d as 192.168.%d.1\n%s\n", name.c_str(), channel, n, ok ? "ok" : "failed: the radio does not start");
}

void sta(const String& name, const String& password) {
    WiFi.softAPdisconnect(true);
    WiFi.disconnect(true, true);
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    const uint32_t t0 = millis();
    WiFi.begin(name.c_str(), password.c_str());
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < kJoinMs) delay(20);
    if (WiFi.status() == WL_CONNECTED) Serial.printf("joined in %lu ms as %s, channel %d, %d dBm\nok\n", (unsigned long)(millis() - t0), WiFi.localIP().toString().c_str(), int(WiFi.channel()), int(WiFi.RSSI()));
    else Serial.printf("failed: not joined (status %d)\n", int(WiFi.status()));
}

// The next word of `line`, which gets shorter.
String word(String& line) {
    line.trim();
    const int at = line.indexOf(' ');
    const String w = at < 0 ? line : line.substring(0, at);
    line = at < 0 ? String() : line.substring(at + 1);
    return w;
}

void run(String line) {
    const String what = word(line);
    if (what == "ap") {
        const String name = word(line);
        if (name == "off") {
            WiFi.softAPdisconnect(true);
            WiFi.mode(WIFI_OFF);
            Serial.println("ok");
            return;
        }
        const String password = word(line);
        const int channel = word(line).toInt(), n = word(line).toInt();
        ap(name, password, channel, n ? n : 50);
    } else if (what == "sta") {
        const String name = word(line);
        if (name == "off") {
            WiFi.disconnect(true, true);
            WiFi.mode(WIFI_OFF);
            Serial.println("ok");
            return;
        }
        sta(name, word(line));
    } else if (what == "get" || what == "post") {
        const String path = word(line);
        line.trim();
        const Answer a = what == "get" ? request("GET", path, line, "") : request("POST", path, "", line);
        a.start.length() ? Serial.printf("content %s\n", a.start.c_str()) : 0;
        Serial.printf("answer %d, %lu bytes, %lu ms\n%s\n", a.status, (unsigned long)a.bytes, (unsigned long)a.ms, a.status > 0 ? "ok" : "failed: no whole answer");
    } else if (what == "loop") {
        const uint32_t seconds = uint32_t(word(line).toInt());
        const String path = word(line);
        uint32_t n = 0, failed = 0, slowest = 0, bytes = 0;
        for (const uint32_t t0 = millis(); millis() - t0 < seconds * 1000;) {
            const Answer a = request("GET", path, "", "");
            ++n;
            failed += a.status != 200;
            slowest = std::max(slowest, a.ms);
            bytes += a.bytes;
        }
        Serial.printf("asked %lu times, %lu failed, slowest %lu ms, %lu KB\nok\n", (unsigned long)n, (unsigned long)failed, (unsigned long)slowest, (unsigned long)(bytes / 1024));
    } else if (what == "power") {
        const int dbm = word(line).toInt();
        Serial.println(WiFi.setTxPower(wifi_power_t(std::min(78, std::max(8, dbm * 4)))) ? "ok" : "failed: no power");
    } else if (what == "status") {
        Serial.printf("stations %d; station status %d, %s, channel %d, %d dBm\nok\n", int(WiFi.softAPgetStationNum()), int(WiFi.status()), WiFi.localIP().toString().c_str(), int(WiFi.channel()), int(WiFi.RSSI()));
    } else if (what.length()) {
        Serial.println("failed: ap, sta, get, loop, post, power or status");
    }
}

}  // namespace

void setup() {
    Serial.begin(115200);
    WiFi.persistent(false);
    WiFi.setAutoReconnect(true);
    Serial.println("bench network: ap, sta, get, loop, post, status");
}

void loop() {
    static String line;
    while (Serial.available()) {
        const char c = char(Serial.read());
        if (c == '\n' || c == '\r') {
            run(line);
            line = "";
        } else if (line.length() < 300) {
            line += c;
        }
    }
    delay(2);
}
