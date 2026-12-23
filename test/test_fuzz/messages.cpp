// Broken messages: what the page, a browser on the network, GitHub and a cable send, and the texts the dashboard keeps
// about itself.

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include <dashcore/clock_util.h>
#include <dashcore/crash_report.h>
#include <dashcore/item_art.h>
#include <dashcore/line_reader.h>
#include <dashcore/page_session.h>
#include <dashcore/release_info.h>
#include <dashcore/request_guard.h>
#include <dashcore/shown_unit.h>
#include <dashcore/text_util.h>
#include <dashcore/units.h>
#include <dashcore/upload_room.h>
#include <dashcore/wifi_config.h>

#include "../support/fuzz.h"
#include "../support/sha256.h"

using namespace dash;
using namespace testsupport;

namespace {

const std::string kWifi = R"({"schema":1,"ap":{"ssid":"MX5-Dash","password":"abcdefgh12","passwordNew":true,"mode":"timeout","minutes":10},
"sta":{"enabled":true,"ssid":"Home","password":"12345678","others":[{"ssid":"Garage","password":"garage123"}]},
"page":{"open":true,"salt":"00ff","hash":"3279ccf9157536673f558f8bdb9414902e3d86c1c273dab915bcf743f9bdfbb0","rounds":1000,"devices":"ade15a1287dabe92"},"hostname":"mx5dash"})";
const std::string kWifiChange = R"({"ap":{"ssid":"Dash","password":"newpassword","mode":"always","minutes":20},
"sta":{"enabled":true,"networks":[{"ssid":"Home"},{"ssid":"New","password":"another12"}]},"page":{"open":true,"password":"pagepassword"},"hostname":"dash"})";
const std::string kRelease = R"({"tag_name":"v1.2.3","name":"1.2.3","body":"Notes\n- one\n- two é","published_at":"2026-12-10T20:15:00Z","draft":false,"prerelease":false,
"assets":[{"name":"firmware.bin","size":2000000,"browser_download_url":"https://github.com/a/b/firmware.bin","digest":"sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"},
{"name":"notes.txt","size":1,"browser_download_url":"https://github.com/a/b/notes.txt"}]})";

}  // namespace

void test_wifi_json() {
    WifiConfig start;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parseWifiConfig(kWifi.data(), kWifi.size(), start, err), err.c_str());
    const auto keep = [](const std::string& password, PageAccess& out) {
        out.hash = sha256Hex(password);
        return true;
    };
    {
        WifiConfig cfg = start;
        TEST_ASSERT_TRUE_MESSAGE(applyWifiChange(cfg, kWifiChange.data(), kWifiChange.size(), keep, err), err.c_str());
    }
    for (Fuzz f("wifi.json", 2000); f.next();) {
        std::string text = f.random.oneIn(20) ? noise<std::string>(f.random, 200) : damageJson(f.random, kWifi);
        WifiConfig cfg, again;
        err.clear();
        if (parseWifiConfig(f.input(text), text.size(), cfg, err)) {
            f.check(checkWifiConfig(cfg).empty(), "settings that cannot be used");
            const std::string written = serializeWifiConfig(cfg);
            f.check(parseWifiConfig(written.data(), written.size(), again, err) && serializeWifiConfig(again) == written, "other settings when they are written");
        } else {
            f.check(!err.empty(), "refused without a word");
        }
        f.memory(100, 8192);

        text = f.random.oneIn(20) ? noise<std::string>(f.random, 200) : damageJson(f.random, kWifiChange);
        const char* const at = f.input(text);
        cfg = start;
        err.clear();
        if (applyWifiChange(cfg, at, text.size(), keep, err)) {
            f.check(checkWifiConfig(cfg).empty(), "settings that cannot be used");
        } else {
            f.check(!err.empty() && serializeWifiConfig(cfg) == serializeWifiConfig(start), "refused, and changed all the same");
        }
        wifiChangeNeedsOwnWifi(at, text.size());
        f.memory(100, 16384);  // the dashboard takes 2 KB at most
    }
}

void test_release_json() {
    ReleaseInfo info;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parseRelease(kRelease.data(), kRelease.size(), info, err), err.c_str());
    const std::vector<std::string> ranges = {"bytes 100-199/200", "bytes 0-0/1", "bytes */200", "BYTES 5-1/2", "bytes 18446744073709551615-18446744073709551615/18446744073709551615"};
    for (Fuzz f("release information", 5000); f.next();) {
        const std::string text = f.random.oneIn(20) ? noise<std::string>(f.random, 200) : damageJson(f.random, kRelease);
        err.clear();
        if (parseRelease(f.input(text), text.size(), info, err)) {
            f.check(!info.version.empty() && info.version.size() <= 31 && info.assetSize > 0, "a release that cannot be used");
            f.check(info.notes.size() <= kMaxReleaseNotes + 3, "notes that are too long");
            compareVersions(info.version, "1.0.0");
            installProblem(info);
        } else {
            f.check(!err.empty(), "refused without a word");
        }
        f.memory(20, 16384);

        std::string range = f.random.of(ranges);
        if (!f.random.oneIn(5)) damage(f.random, range);
        f.input(range);
        uint64_t first = 0, last = 0, total = 0;
        if (parseContentRange(range, first, last, total)) f.check(first <= last && last < total, "a range outside the file");
        resumeSkip(f.random.oneIn(3) ? 200 : 206, int64_t(f.random.next()), range, f.random.below(300), 200);

        std::string a = "v1.2.3-rc1", b = "1.10.0";
        damage(f.random, a);
        damage(f.random, b);
        f.input(a + " " + b);
        f.check(compareVersions(a, b) == -compareVersions(b, a) && compareVersions(a, a) == 0, "versions without an order");
    }
}

void test_request_headers() {
    const std::vector<std::string> hosts = {"192.168.4.1", "192.168.4.1:80", "mx5dash.local", "MX5DASH.local.:80", " mx5dash ", "[::1]:80", "evil.com", "", ":", "."};
    const std::vector<std::string> types = {"application/json", "application/json; charset=utf-8", "Application/Octet-Stream", "text/plain", ";", ""};
    WifiConfig wifi;
    wifi.page.open = true;
    wifi.page.hash = "x";
    for (Fuzz f("request headers", 10000); f.next();) {
        ApiRequest req;
        req.host = f.random.of(hosts);
        req.contentType = f.random.of(types);
        req.route = f.random.oneIn(2) ? kFirmwareRoute : "/api/screen";
        if (!f.random.oneIn(4)) damage(f.random, req.host);
        if (!f.random.oneIn(4)) damage(f.random, req.contentType);
        if (f.random.oneIn(8)) damage(f.random, req.route);
        req.ownWifi = f.random.oneIn(2);
        req.change = f.random.oneIn(2);
        req.code = CodeState(f.random.below(4));
        f.input(req.host + " | " + req.contentType + " | " + req.route);
        const Verdict v = checkRequest(req, wifi);
        if (v == Verdict::Allow && req.change) f.check(isApiContentType(req.contentType), "a change that any website can send");
        const std::string policy = pagePolicy(req.host);
        f.check(std::count(policy.begin(), policy.end(), ';') == 7, "a header that adds to the policy");
        f.check(std::all_of(policy.begin(), policy.end(), [](char c) { return c >= 0x20 && c < 0x7F; }), "a policy that is no header");
    }
}

void test_request_codes() {
    const std::string key(64, 'a'), id = "3f3af1ecebbd1410";
    const RequestLine line{"POST", "/api/screen", "application/json"};
    for (Fuzz f("codes of requests", 1200); f.next();) {
        Random& r = f.random;
        Sessions sessions;
        for (size_t i = r.below(20); i > 0; --i) sessions.open(noise<std::string>(r, 20), key);
        sessions.open(id, key);
        const uint32_t counter = 1 + uint32_t(r.oneIn(3) ? r.next() % 0xFFFFFFFEu : r.below(400));
        const std::string content = sha256Hex("x");
        const std::string good = id + "." + std::to_string(counter) + "." + content + "." + requestCode(hmacHex, key, line, counter, content);
        std::string header = good;
        damage(r, header);
        f.input(header);
        RequestCode code;
        const CodeState state = sessions.check(hmacHex, header, line, code);
        f.check(header == good || state != CodeState::Right, "a code that was changed is right");
        f.check(header == good || sessions.check(hmacHex, good, line, code) == CodeState::Right, "a broken code used up its number");
        f.check(sessions.check(hmacHex, good, line, code) == CodeState::Repeated, "the same one counts twice");

        CounterWindow window;
        for (int i = 0; i < 40; ++i) {
            const uint32_t n = r.oneIn(4) ? uint32_t(r.next()) : uint32_t(r.below(600));
            window.use(n);
            f.check(window.used(n), "a number that can be used again");
        }

        Challenges challenges;
        challenges.begin(hmacHex, key);
        const uint32_t now = uint32_t(r.next());
        std::string challenge = challenges.make("0123456789abcdef01234567", now);
        f.check(challenges.open(challenge, now + 5), "its own challenge is not right");
        const std::string made = challenge;
        damage(r, challenge);
        f.input(challenge);
        f.check(challenge == made || !challenges.open(challenge, now + 5), "a challenge that was changed is right");
        for (int i = 0; i < 20; ++i) challenges.use(noise<std::string>(r, 80));

        LastAnswers answers;
        answers.keep(code, LastAnswers::Answer{true, "200 OK", noise<std::string>(r, 700)});
        answers.find(code);
    }
}

void test_serial_lines() {
    for (Fuzz f("lines on the cable", 5000); f.next();) {
        LineReader<16> reader;
        const std::string text = noise<std::string>(f.random, 200);
        f.input(text);
        for (const char c : text) {
            const char* const line = reader.feed(f.random.oneIn(8) ? '\n' : (f.random.oneIn(30) ? -1 : uint8_t(c)));
            if (line == nullptr) continue;
            const size_t n = std::strlen(line);
            f.check(n > 0 && n < 16, "a line that is too long");
        }
    }
}

void test_clock_and_texts() {
    for (Fuzz f("the clock and texts", 8000); f.next();) {
        Random& r = f.random;
        uint8_t regs[kRtcRegCount], back[kRtcRegCount];
        for (uint8_t& v : regs) v = uint8_t(r.oneIn(2) ? r.next() : r.below(0x30));
        f.input(std::string(reinterpret_cast<const char*>(regs), sizeof regs));
        int64_t s = 0, again = 0;
        if (rtcDecode(regs, s)) {
            rtcEncode(s, back);
            f.check(rtcDecode(back, again) && again == s, "another time than was written");
        }
        rtcEncode(int64_t(r.next()) >> r.below(64), back);  // what a phone could send
        char clock[12];
        formatClock(int(r.next()), int(r.next()), int(r.next()), r.oneIn(2), r.oneIn(2), clock, sizeof clock);
        f.check(std::memchr(clock, 0, sizeof clock) != nullptr, "a clock without an end");

        std::string text = r.of(std::vector<std::string>{"CET-1CEST,M3.5.0,M10.5.0/3", "deg C", "Oil °C é 🚗", "#12AB34", "1.2.3", "assert failed: x y.c:12", "km/h"});
        if (!r.oneIn(5)) damage(r, text);
        f.input(text);
        validTimeZone(text);
        displayUnit(text);
        shownText(text);
        std::string cut = text;
        cutUtf8(cut, r.below(12));
        f.check(cut.size() < 12 && text.compare(0, cut.size(), cut) == 0, "cut into something else");
        uint32_t rgb = 0;
        if (parseHexColor(text.c_str(), rgb)) f.check(rgb <= 0xFFFFFF, "a colour that does not exist");
        ShownUnit unit;
        shownUnitFromName(text.c_str(), unit);

        CrashFacts crash;
        crash.crashedVersion = crash.task = crash.reason = text;
        if (r.oneIn(2)) crash.reason = "assert failed: " + noise<std::string>(r, 400);
        crash.hasCause = r.oneIn(2);
        crash.cause = uint32_t(r.oneIn(2) ? r.next() : r.below(140));
        for (size_t i = r.below(40); i > 0; --i) crash.places.push_back(uint32_t(r.next()));
        const std::string report = crashReportText(crash, {{0x42000000, 0x43000000}});
        f.check(std::all_of(report.begin(), report.end(), [](char c) { return c == '\n' || (c >= 0x20 && c < 0x7F); }), "a report with what is no text");
        f.check(report.size() < 2000, "a report that is too long");
        brokenUploadText(text, {1, 2, 0xFFFFFFFFu});
    }
}
