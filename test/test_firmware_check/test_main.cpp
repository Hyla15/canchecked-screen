// Native tests for the firmware file check that runs before an update may boot.

#include <unity.h>

#include <cstring>
#include <string>
#include <vector>

#include <dashcore/firmware_check.h>
#include <dashcore/release_info.h>

using namespace dash;

namespace {

const char* const kPrefix = "#CANDASH-FW#";
const char* const kApp = "canchecked-screen";
const char* const kHw = "esp32s3-16mb";

// A minimal app image: ESP image header, first segment header, app description magic,
// filler, optional marker, more filler.
std::vector<uint8_t> image(uint16_t chip, bool appDesc, const std::string& marker,
                           size_t fillerBefore = 1000, size_t fillerAfter = 500) {
    std::vector<uint8_t> d(32, 0);
    d[0] = 0xE9;
    d[1] = 3;
    d[12] = uint8_t(chip & 0xFF);
    d[13] = uint8_t(chip >> 8);
    const uint32_t magic = appDesc ? 0xABCD5432u : 0x12345678u;
    for (int i = 0; i < 4; ++i) d.push_back(uint8_t(magic >> (8 * i)));
    for (size_t i = 0; i < fillerBefore; ++i) d.push_back(uint8_t('#' + (i % 7)));
    if (!marker.empty()) {
        d.insert(d.end(), marker.begin(), marker.end());
        d.push_back(0);
    }
    for (size_t i = 0; i < fillerAfter; ++i) d.push_back(uint8_t(i * 31));
    return d;
}

std::string goodMarker() { return std::string(kPrefix) + "app=canchecked-screen;hw=esp32s3-16mb;ver=0.3.1;"; }

bool run(const std::vector<uint8_t>& data, size_t chunk, FirmwareChecker& c) {
    for (size_t pos = 0; pos < data.size(); pos += chunk) {
        const size_t n = data.size() - pos < chunk ? data.size() - pos : chunk;
        if (!c.feed(data.data() + pos, n)) return false;
    }
    return c.finish();
}

}  // namespace

void setUp() {}
void tearDown() {}

void test_accepts_dashboard_firmware_in_any_chunk_size() {
    const auto d = image(kChipIdEsp32S3, true, goodMarker());
    for (size_t chunk : {size_t(1), size_t(3), size_t(7), size_t(36), size_t(4096)}) {
        FirmwareChecker c(kChipIdEsp32S3, kPrefix, kApp, kHw);
        TEST_ASSERT_TRUE_MESSAGE(run(d, chunk, c), c.error().c_str());
        TEST_ASSERT_EQUAL_STRING("0.3.1", c.id().version.c_str());
        TEST_ASSERT_EQUAL(d.size(), c.bytes());
    }
}

void test_rejects_wrong_chip_early() {
    const auto d = image(0, true, goodMarker());  // ESP32
    FirmwareChecker c(kChipIdEsp32S3, kPrefix, kApp, kHw);
    TEST_ASSERT_FALSE(c.feed(d.data(), 40));
    TEST_ASSERT_TRUE(c.error().find("ESP32;") != std::string::npos);
    TEST_ASSERT_FALSE(c.finish());
}

void test_rejects_non_image_and_bootloader() {
    std::vector<uint8_t> text(100, 'x');
    FirmwareChecker a(kChipIdEsp32S3, kPrefix, kApp, kHw);
    TEST_ASSERT_FALSE(a.feed(text.data(), text.size()));
    TEST_ASSERT_TRUE(a.error().find("not a firmware file") != std::string::npos);

    const auto boot = image(kChipIdEsp32S3, false, goodMarker());
    FirmwareChecker b(kChipIdEsp32S3, kPrefix, kApp, kHw);
    TEST_ASSERT_FALSE(run(boot, 512, b));
    TEST_ASSERT_TRUE(b.error().find("bootloader") != std::string::npos);

    FirmwareChecker tiny(kChipIdEsp32S3, kPrefix, kApp, kHw);
    TEST_ASSERT_TRUE(tiny.feed(boot.data(), 10));
    TEST_ASSERT_FALSE(tiny.finish());
    TEST_ASSERT_TRUE(tiny.error().find("too small") != std::string::npos);
}

void test_rejects_firmware_without_marker() {
    const auto d = image(kChipIdEsp32S3, true, "");
    FirmwareChecker c(kChipIdEsp32S3, kPrefix, kApp, kHw);
    TEST_ASSERT_FALSE(run(d, 100, c));
    TEST_ASSERT_TRUE(c.error().find("not CAN dashboard firmware") != std::string::npos);
}

void test_rejects_other_hardware() {
    const auto d = image(kChipIdEsp32S3, true,
                         std::string(kPrefix) + "app=canchecked-screen;hw=esp32s3-4mb;ver=1.0.0;");
    FirmwareChecker c(kChipIdEsp32S3, kPrefix, kApp, kHw);
    TEST_ASSERT_FALSE(run(d, 64, c));
    TEST_ASSERT_TRUE(c.error().find("esp32s3-4mb") != std::string::npos);
}

void test_skips_lone_prefix_and_partial_matches() {
    // The prefix on its own (as a separate string in the binary) and a near miss before the
    // real marker must not hide it.
    std::string marker = std::string(kPrefix);  // prefix + NUL: empty fields, ignored
    marker.push_back('\0');
    marker += "#CANDASH-F#CANDASH-FW";  // partial matches that overlap the real one
    marker += goodMarker().substr(std::strlen("#CANDASH-FW"));
    const auto d = image(kChipIdEsp32S3, true, marker);
    FirmwareChecker c(kChipIdEsp32S3, kPrefix, kApp, kHw);
    TEST_ASSERT_TRUE_MESSAGE(run(d, 5, c), c.error().c_str());
    TEST_ASSERT_EQUAL_STRING("0.3.1", c.id().version.c_str());
}

void test_parse_firmware_id() {
    FirmwareId id;
    TEST_ASSERT_TRUE(parseFirmwareId("app=a;hw=b;ver=1.2.3;", id));
    TEST_ASSERT_EQUAL_STRING("1.2.3", id.version.c_str());
    TEST_ASSERT_TRUE(parseFirmwareId("ver=2;extra=x;app=a;hw=b", id));
    TEST_ASSERT_FALSE(parseFirmwareId("app=a;hw=b;", id));
    TEST_ASSERT_FALSE(parseFirmwareId("", id));
    TEST_ASSERT_EQUAL_STRING("ESP32-S3", chipName(9).c_str());
    TEST_ASSERT_EQUAL_STRING("chip id 77", chipName(77).c_str());
}

void test_compare_versions() {
    TEST_ASSERT_EQUAL(0, dash::compareVersions("0.3.0", "v0.3.0"));
    TEST_ASSERT_EQUAL(1, dash::compareVersions("0.4.0", "0.3.9"));
    TEST_ASSERT_EQUAL(1, dash::compareVersions("0.10.0", "0.9.0"));  // numbers, not text
    TEST_ASSERT_EQUAL(-1, dash::compareVersions("0.3.0-dev", "0.3.0"));
    TEST_ASSERT_EQUAL(1, dash::compareVersions("0.3.1", "0.3.0-dev"));
    TEST_ASSERT_EQUAL(-1, dash::compareVersions("0.3.0-rc1", "0.3.0-rc2"));
    TEST_ASSERT_EQUAL(0, dash::compareVersions("1.2", "1.2.0"));
}

// A shortened answer of GET /repos/{owner}/{repo}/releases/latest.
static const char* kRelease = R"({
  "url": "https://api.github.com/repos/o/r/releases/1", "tag_name": "v0.4.0", "name": "Sniffer and online updates",
  "draft": false, "prerelease": false, "published_at": "2026-12-10T20:15:00Z",
  "author": {"login": "someone", "id": 1},
  "assets": [
    {"name": "firmware.elf", "size": 9000000, "browser_download_url": "https://github.com/o/r/releases/download/v0.4.0/firmware.elf",
     "uploader": {"login": "github-actions[bot]"}},
    {"name": "firmware.bin", "size": 1572864, "digest": "sha256:00112233445566778899aabbccddeeff00112233445566778899AABBCCDDEEFF",
     "browser_download_url": "https://github.com/o/r/releases/download/v0.4.0/firmware.bin", "uploader": {"login": "github-actions[bot]"}}
  ],
  "body": "## What is new\n- CAN sniffer\n- Updates from GitHub"
})";

void test_parse_release() {
    dash::ReleaseInfo r;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(dash::parseRelease(kRelease, strlen(kRelease), r, err), err.c_str());
    TEST_ASSERT_EQUAL_STRING("0.4.0", r.version.c_str());
    TEST_ASSERT_EQUAL_STRING("Sniffer and online updates", r.name.c_str());
    TEST_ASSERT_EQUAL_STRING("firmware.bin", r.assetName.c_str());
    TEST_ASSERT_EQUAL_UINT32(1572864, r.assetSize);
    TEST_ASSERT_EQUAL_STRING("https://github.com/o/r/releases/download/v0.4.0/firmware.bin", r.assetUrl.c_str());
    TEST_ASSERT_TRUE(r.hasDigest);
    TEST_ASSERT_EQUAL_HEX8(0x00, r.sha256[0]);
    TEST_ASSERT_EQUAL_HEX8(0x11, r.sha256[1]);
    TEST_ASSERT_EQUAL_HEX8(0xFF, r.sha256[31]);
    TEST_ASSERT_TRUE(r.notes.find("CAN sniffer") != std::string::npos);
    TEST_ASSERT_EQUAL_STRING("2026-12-10T20:15:00Z", r.published.c_str());
}

void test_parse_release_problems() {
    dash::ReleaseInfo r;
    std::string err;
    const char* noBin = R"({"tag_name":"v0.4.0","assets":[{"name":"notes.txt","size":3,"browser_download_url":"https://x/y"}]})";
    TEST_ASSERT_FALSE(dash::parseRelease(noBin, strlen(noBin), r, err));
    TEST_ASSERT_TRUE(err.find("no firmware.bin") != std::string::npos);
    const char* twoBins = R"({"tag_name":"v0.4.0","assets":[{"name":"a.bin","size":3,"browser_download_url":"https://x/a"},{"name":"b.bin","size":3,"browser_download_url":"https://x/b"}]})";
    TEST_ASSERT_FALSE(dash::parseRelease(twoBins, strlen(twoBins), r, err));
    const char* oneBin = R"({"tag_name":"0.4.1","assets":[{"name":"canchecked-screen.bin","size":3,"browser_download_url":"https://x/a","digest":"sha1:abc"}]})";
    TEST_ASSERT_TRUE(dash::parseRelease(oneBin, strlen(oneBin), r, err));
    TEST_ASSERT_EQUAL_STRING("0.4.1", r.version.c_str());
    TEST_ASSERT_FALSE(r.hasDigest);
    TEST_ASSERT_TRUE(dash::installProblem(r).find("no SHA-256 for the firmware of version 0.4.1") != std::string::npos);
    r.hasDigest = true;
    TEST_ASSERT_EQUAL_STRING("", dash::installProblem(r).c_str());
    const char* badTag = R"({"tag_name":"latest","assets":[]})";
    TEST_ASSERT_FALSE(dash::parseRelease(badTag, strlen(badTag), r, err));
    const char* quoteTag = R"({"tag_name":"v1.0"<b>","assets":[{"name":"firmware.bin","size":3,"browser_download_url":"https://x/a"}]})";
    TEST_ASSERT_FALSE(dash::parseRelease(quoteTag, strlen(quoteTag), r, err));
    const char* http = R"({"tag_name":"v1.0.0","assets":[{"name":"firmware.bin","size":3,"browser_download_url":"http://x/a"}]})";
    TEST_ASSERT_FALSE(dash::parseRelease(http, strlen(http), r, err));  // https only
    TEST_ASSERT_FALSE(dash::parseRelease("not json", 8, r, err));

    std::string longBody(3000, 'x');
    std::string json = std::string(R"({"tag_name":"v1.0.0","body":")") + longBody +
                       R"(","assets":[{"name":"firmware.bin","size":3,"browser_download_url":"https://x/a"}]})";
    TEST_ASSERT_TRUE(dash::parseRelease(json.data(), json.size(), r, err));
    TEST_ASSERT_TRUE(r.notes.size() <= dash::kMaxReleaseNotes + 3);
}

void test_parse_content_range() {
    uint64_t first = 0, last = 0, total = 0;
    TEST_ASSERT_TRUE(dash::parseContentRange("bytes 1000-1999/2000", first, last, total));
    TEST_ASSERT_EQUAL_UINT64(1000, first);
    TEST_ASSERT_EQUAL_UINT64(1999, last);
    TEST_ASSERT_EQUAL_UINT64(2000, total);
    TEST_ASSERT_TRUE(dash::parseContentRange("  Bytes 0-0/1 ", first, last, total));
    TEST_ASSERT_EQUAL_UINT64(0, first);
    TEST_ASSERT_EQUAL_UINT64(1, total);
    TEST_ASSERT_FALSE(dash::parseContentRange("", first, last, total));
    TEST_ASSERT_FALSE(dash::parseContentRange("bytes 0-99/*", first, last, total));     // no total
    TEST_ASSERT_FALSE(dash::parseContentRange("bytes */2000", first, last, total));     // a 416 answer
    TEST_ASSERT_FALSE(dash::parseContentRange("bytes 5-4/10", first, last, total));     // backwards
    TEST_ASSERT_FALSE(dash::parseContentRange("bytes 0-10/10", first, last, total));    // past the end
    TEST_ASSERT_FALSE(dash::parseContentRange("bytes 0-9/10x", first, last, total));
    TEST_ASSERT_FALSE(dash::parseContentRange("bytes0-9/10", first, last, total));
    TEST_ASSERT_FALSE(dash::parseContentRange("items 0-9/10", first, last, total));
    TEST_ASSERT_FALSE(dash::parseContentRange("bytes 0-9/99999999999999999999999", first, last, total));
}

void test_resume_skip() {
    const uint64_t total = 1988512;
    // The first request: the whole file.
    TEST_ASSERT_EQUAL_INT64(0, dash::resumeSkip(200, int64_t(total), "", 0, total));
    TEST_ASSERT_EQUAL_INT64(0, dash::resumeSkip(200, 0, "", 0, total));  // length unknown
    TEST_ASSERT_EQUAL_INT64(-1, dash::resumeSkip(200, 1000, "", 0, total));  // another file
    // The rest from 733184 on, as GitHub's download server answers.
    TEST_ASSERT_EQUAL_INT64(0, dash::resumeSkip(206, int64_t(total - 733184), "bytes 733184-1988511/1988512", 733184, total));
    TEST_ASSERT_EQUAL_INT64(0, dash::resumeSkip(206, 0, "bytes 733184-1988511/1988512", 733184, total));
    // A server that ignores Range sends everything again: skip what is already here.
    TEST_ASSERT_EQUAL_INT64(733184, dash::resumeSkip(200, int64_t(total), "", 733184, total));
    // Another part, another size or no Content-Range: unusable.
    TEST_ASSERT_EQUAL_INT64(-1, dash::resumeSkip(206, -1, "bytes 0-1988511/1988512", 733184, total));
    TEST_ASSERT_EQUAL_INT64(-1, dash::resumeSkip(206, -1, "bytes 733184-1000000/1988512", 733184, total));
    TEST_ASSERT_EQUAL_INT64(-1, dash::resumeSkip(206, -1, "bytes 733184-1988512/1988513", 733184, total));
    TEST_ASSERT_EQUAL_INT64(-1, dash::resumeSkip(206, 5, "bytes 733184-1988511/1988512", 733184, total));
    TEST_ASSERT_EQUAL_INT64(-1, dash::resumeSkip(206, -1, "", 733184, total));
    TEST_ASSERT_EQUAL_INT64(-1, dash::resumeSkip(416, -1, "bytes */1988512", 733184, total));
    TEST_ASSERT_EQUAL_INT64(-1, dash::resumeSkip(404, -1, "", 0, total));
    TEST_ASSERT_EQUAL_INT64(-1, dash::resumeSkip(200, int64_t(total), "", total, total));  // nothing left
}

namespace {
using Verdict = FirmwareTrial::Verdict;

Verdict judge(uint32_t now, uint32_t web, bool display = true, bool can = true) {
    FirmwareTrial t;
    t.webStartedMs = web;
    t.displayRuns = display;
    t.canRuns = can;
    return t.judge(now);
}
}  // namespace

void test_new_firmware_is_kept_only_after_the_wait() {
    TEST_ASSERT_TRUE(judge(5000, 0) == Verdict::Wait);           // web server not started
    TEST_ASSERT_TRUE(judge(1160, 1161) == Verdict::Wait);        // start rounded up past now (the bug)
    TEST_ASSERT_TRUE(judge(1161, 1161) == Verdict::Wait);
    TEST_ASSERT_TRUE(judge(1161 + 7999, 1161) == Verdict::Wait);
    TEST_ASSERT_TRUE(judge(1161 + 8000, 1161) == Verdict::Keep);
}

void test_new_firmware_needs_the_screen_and_the_can_task() {
    TEST_ASSERT_TRUE(judge(20000, 1161, false, true) == Verdict::Wait);
    TEST_ASSERT_TRUE(judge(20000, 1161, true, false) == Verdict::Wait);
    TEST_ASSERT_TRUE(judge(20000, 1161, false, false) == Verdict::Wait);
    // The startup animation, or a slow bitrate detection: still in time.
    TEST_ASSERT_TRUE(judge(59000, 1161, true, true) == Verdict::Keep);
}

void test_new_firmware_that_does_not_work_goes_back_by_itself() {
    const uint32_t end = FirmwareTrial::kGiveUpAfterMs;
    TEST_ASSERT_TRUE(judge(end - 1, 1161, false, true) == Verdict::Wait);
    TEST_ASSERT_TRUE(judge(end, 1161, false, true) == Verdict::GoBack);
    TEST_ASSERT_TRUE(judge(end, 1161, true, false) == Verdict::GoBack);
    TEST_ASSERT_TRUE(judge(end, 0) == Verdict::GoBack);          // no web page: no way to repair it
    TEST_ASSERT_TRUE(judge(end, end - 100) == Verdict::GoBack);
    TEST_ASSERT_TRUE(judge(end, 1161) == Verdict::Keep);
}

void test_what_did_not_work() {
    FirmwareTrial t;
    TEST_ASSERT_EQUAL_STRING("The screen did not start.", t.problem());
    t.displayRuns = true;
    TEST_ASSERT_EQUAL_STRING("The CAN part did not start.", t.problem());
    t.canRuns = true;
    TEST_ASSERT_EQUAL_STRING("The web page did not start.", t.problem());
}

void test_chip_names() {
    const struct {
        uint16_t id;
        const char* name;
    } chips[] = {{0, "ESP32"}, {2, "ESP32-S2"}, {5, "ESP32-C3"}, {9, "ESP32-S3"}, {12, "ESP32-C2"},
                 {13, "ESP32-C6"}, {16, "ESP32-H2"}, {18, "ESP32-P4"}, {77, "chip id 77"}};
    for (const auto& c : chips) TEST_ASSERT_EQUAL_STRING(c.name, chipName(c.id).c_str());
}

void test_marker_that_is_no_text_is_skipped() {
    // A prefix followed by binary data, or by more text than a marker can hold, is not the
    // marker: the one after it is still found.
    for (const std::string& junk : {std::string("app=x\x01;hw="), std::string(200, 'a'), std::string("\xFF")}) {
        const auto d = image(kChipIdEsp32S3, true, std::string(kPrefix) + junk + goodMarker());
        FirmwareChecker c(kChipIdEsp32S3, kPrefix, kApp, kHw);
        TEST_ASSERT_TRUE_MESSAGE(run(d, 64, c), c.error().c_str());
        TEST_ASSERT_EQUAL_STRING("0.3.1", c.id().version.c_str());
        TEST_ASSERT_EQUAL(d.size(), c.bytes());
    }
}

void test_checker_keeps_its_first_error() {
    FirmwareChecker c(kChipIdEsp32S3, kPrefix, kApp, kHw);
    TEST_ASSERT_FALSE(run(image(0, true, goodMarker()), 4096, c));
    const std::string first = c.error();
    TEST_ASSERT_EQUAL_STRING("This firmware is for an ESP32; the dashboard is an ESP32-S3.", first.c_str());
    const uint8_t more[4] = {};
    TEST_ASSERT_FALSE(c.feed(more, sizeof more));
    TEST_ASSERT_FALSE(c.finish());
    TEST_ASSERT_EQUAL_STRING(first.c_str(), c.error().c_str());
}

// A release with this tag, notes and digest, and one firmware.bin.
static std::string releaseJson(const std::string& tag, const std::string& body, const std::string& digest) {
    return R"({"tag_name":")" + tag + R"(","body":")" + body +
           R"(","assets":[{"name":"firmware.bin","size":3,"browser_download_url":"https://x/a","digest":")" + digest + "\"}]}";
}

void test_parse_release_digest_and_notes() {
    dash::ReleaseInfo r;
    std::string err;
    const auto parse = [&](const std::string& json) { return dash::parseRelease(json.data(), json.size(), r, err); };
    // Upper case hex is fine; a digest that is not hex, or too short, is as none at all.
    TEST_ASSERT_TRUE(parse(releaseJson("V1.2.0-rc1+b5", "", "sha256:" + std::string(64, 'A'))));
    TEST_ASSERT_EQUAL_STRING("1.2.0-rc1+b5", r.version.c_str());
    TEST_ASSERT_TRUE(r.hasDigest);
    TEST_ASSERT_EQUAL_HEX8(0xAA, r.sha256[31]);
    TEST_ASSERT_TRUE(parse(releaseJson("v1.2.0", "", "sha256:" + std::string(63, 'a') + "g")));
    TEST_ASSERT_FALSE(r.hasDigest);
    TEST_ASSERT_TRUE(parse(releaseJson("v1.2.0", "", "sha256:abc")));
    TEST_ASSERT_FALSE(r.hasDigest);
    TEST_ASSERT_FALSE(parse(releaseJson("v" + std::string(32, '1'), "", "")));  // too long to show

    // Notes that fit stay whole; longer ones are cut between characters.
    const std::string fits(dash::kMaxReleaseNotes, 'x');
    TEST_ASSERT_TRUE(parse(releaseJson("v1", fits, "")));
    TEST_ASSERT_EQUAL_STRING(fits.c_str(), r.notes.c_str());
    const std::string before(dash::kMaxReleaseNotes - 1, 'x');
    TEST_ASSERT_TRUE(parse(releaseJson("v1", before + "é and more", "")));
    TEST_ASSERT_EQUAL_STRING((before + "…").c_str(), r.notes.c_str());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_accepts_dashboard_firmware_in_any_chunk_size);
    RUN_TEST(test_rejects_wrong_chip_early);
    RUN_TEST(test_rejects_non_image_and_bootloader);
    RUN_TEST(test_rejects_firmware_without_marker);
    RUN_TEST(test_rejects_other_hardware);
    RUN_TEST(test_skips_lone_prefix_and_partial_matches);
    RUN_TEST(test_parse_firmware_id);
    RUN_TEST(test_compare_versions);
    RUN_TEST(test_parse_release);
    RUN_TEST(test_parse_release_problems);
    RUN_TEST(test_parse_content_range);
    RUN_TEST(test_resume_skip);
    RUN_TEST(test_new_firmware_is_kept_only_after_the_wait);
    RUN_TEST(test_new_firmware_needs_the_screen_and_the_can_task);
    RUN_TEST(test_new_firmware_that_does_not_work_goes_back_by_itself);
    RUN_TEST(test_what_did_not_work);
    RUN_TEST(test_chip_names);
    RUN_TEST(test_marker_that_is_no_text_is_skipped);
    RUN_TEST(test_checker_keeps_its_first_error);
    RUN_TEST(test_parse_release_digest_and_notes);
    return UNITY_END();
}
