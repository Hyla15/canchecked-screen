// Native tests for the firmware file check that runs before an update may boot.

#include <unity.h>

#include <cstring>
#include <string>
#include <vector>

#include <dashcore/firmware_check.h>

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

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_accepts_dashboard_firmware_in_any_chunk_size);
    RUN_TEST(test_rejects_wrong_chip_early);
    RUN_TEST(test_rejects_non_image_and_bootloader);
    RUN_TEST(test_rejects_firmware_without_marker);
    RUN_TEST(test_rejects_other_hardware);
    RUN_TEST(test_skips_lone_prefix_and_partial_matches);
    RUN_TEST(test_parse_firmware_id);
    return UNITY_END();
}
