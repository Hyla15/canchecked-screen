// Unit tests for the signal encoder (the reverse of the decoder): the shared vectors in
// test/fixtures/encode_vectors.json (the bytes tools/can_encode.mjs writes), round trips
// through the decoder, and invalid input.

#include <ArduinoJson.h>
#include <unity.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "dashcore/decoder.h"
#include "dashcore/encoder.h"
#include "dashcore/json_number.h"

using namespace dash;

namespace {

std::string dirOf(const std::string& path) {
    size_t p = path.find_last_of("/\\");
    return p == std::string::npos ? std::string(".") : path.substr(0, p);
}

// Reads a file relative to the repository root, whatever the working directory is.
std::string readRepoFile(const char* rel) {
    const std::string here = dirOf(__FILE__);
    const std::string candidates[] = {rel, std::string("../") + rel, std::string("../../") + rel,
                                      here + "/../../" + rel};
    for (const std::string& path : candidates) {
        FILE* f = std::fopen(path.c_str(), "rb");
        if (f == nullptr) continue;
        std::string out;
        char buf[4096];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
        std::fclose(f);
        return out;
    }
    std::string msg = std::string("cannot open ") + rel;
    TEST_FAIL_MESSAGE(msg.c_str());
    return {};
}

std::vector<uint8_t> hexToBytes(const char* hex) {
    std::vector<uint8_t> out;
    int hi = -1;
    for (const char* p = hex; *p; ++p) {
        int v;
        if (*p >= '0' && *p <= '9') v = *p - '0';
        else if (*p >= 'a' && *p <= 'f') v = *p - 'a' + 10;
        else if (*p >= 'A' && *p <= 'F') v = *p - 'A' + 10;
        else continue;
        if (hi < 0) {
            hi = v;
        } else {
            out.push_back(uint8_t(hi * 16 + v));
            hi = -1;
        }
    }
    return out;
}

std::string bytesToHex(const uint8_t* data, size_t n) {
    std::string out;
    char buf[4];
    for (size_t i = 0; i < n; ++i) {
        std::snprintf(buf, sizeof buf, i ? " %02X" : "%02X", data[i]);
        out += buf;
    }
    return out;
}

SignalLayout layoutOf(JsonObjectConst sig) {
    SignalLayout l;
    l.startBit = sig["start"].as<uint16_t>();
    l.length = sig["len"].as<uint8_t>();
    l.order = std::strcmp(sig["order"] | "intel", "motorola") == 0 ? ByteOrder::Motorola : ByteOrder::Intel;
    l.isSigned = sig["signed"] | false;
    const char* type = sig["type"] | "int";
    l.type = std::strcmp(type, "float32") == 0   ? ValueType::Float32
             : std::strcmp(type, "float64") == 0 ? ValueType::Float64
                                                  : ValueType::Integer;
    l.factor = jsonNumber(sig["factor"], 1);
    l.offset = jsonNumber(sig["offset"], 0);
    return l;
}

SignalLayout intel(uint16_t start, uint8_t len, bool isSigned = false) {
    SignalLayout l;
    l.startBit = start;
    l.length = len;
    l.isSigned = isSigned;
    return l;
}

SignalLayout motorola(uint16_t start, uint8_t len, bool isSigned = false) {
    SignalLayout l = intel(start, len, isSigned);
    l.order = ByteOrder::Motorola;
    return l;
}

uint64_t lowMask(uint8_t len) { return len >= 64 ? ~uint64_t(0) : (uint64_t(1) << len) - 1; }

}  // namespace

void setUp() {}
void tearDown() {}

// The C++ encoder writes the same bytes as tools/can_encode.mjs (test/js/encode.test.mjs
// checks the JS side of the same file).
void test_shared_encode_vectors() {
    std::string text = readRepoFile("test/fixtures/encode_vectors.json");
    JsonDocument doc;
    TEST_ASSERT_FALSE(deserializeJson(doc, text));
    JsonArrayConst cases = doc["cases"];
    TEST_ASSERT_TRUE(cases.size() >= 60);

    for (JsonObjectConst c : cases) {
        const char* name = c["name"].as<const char*>();
        const SignalLayout l = layoutOf(c["sig"]);
        const uint8_t dlc = c["dlc"].as<uint8_t>();
        std::vector<uint8_t> data = hexToBytes(c["before"].as<const char*>());
        TEST_ASSERT_EQUAL_MESSAGE(dlc, data.size(), name);
        const std::string before = bytesToHex(data.data(), data.size());
        const bool ok = encodePhysical(data.data(), dlc, l, jsonNumber(c["value"], 0));
        const std::string after = bytesToHex(data.data(), data.size());
        if (c["after"].isNull()) {
            TEST_ASSERT_FALSE_MESSAGE(ok, name);
            TEST_ASSERT_EQUAL_STRING_MESSAGE(before.c_str(), after.c_str(), name);
        } else {
            TEST_ASSERT_TRUE_MESSAGE(ok, name);
            TEST_ASSERT_EQUAL_STRING_MESSAGE(c["after"].as<const char*>(), after.c_str(), name);
        }
    }
}

// Encoding the expected value of every decode vector and decoding it again gives it back.
void test_round_trip_decode_vectors() {
    std::string text = readRepoFile("test/fixtures/decode_vectors.json");
    JsonDocument doc;
    TEST_ASSERT_FALSE(deserializeJson(doc, text));
    int checked = 0;
    for (JsonObjectConst v : doc["signals"].as<JsonArrayConst>()) {
        if (v["expect"].isNull()) continue;
        const char* name = v["name"].as<const char*>();
        const SignalLayout l = layoutOf(v["sig"]);
        const uint8_t dlc = v["dlc"].as<uint8_t>();
        const double expect = jsonNumber(v["expect"], 0);
        uint8_t data[8] = {};
        TEST_ASSERT_TRUE_MESSAGE(encodePhysical(data, dlc, l, expect), name);
        double back = 0;
        TEST_ASSERT_TRUE_MESSAGE(decodePhysical(data, dlc, l, back), name);
        TEST_ASSERT_DOUBLE_WITHIN_MESSAGE(1e-9 * std::fmax(1.0, std::fabs(expect)), expect, back, name);
        ++checked;
    }
    TEST_ASSERT_TRUE(checked >= 20);
}

// Every layout that fits in 8 bytes: the bits written are the bits read back, and no other
// bit of the frame changes.
void test_insert_then_extract_every_layout() {
    uint64_t seed = 0x9E3779B97F4A7C15ull;
    auto next = [&seed]() {
        seed = seed * 6364136223846793005ull + 1442695040888963407ull;
        return seed;
    };
    int layouts = 0;
    for (int order = 0; order < 2; ++order) {
        for (uint16_t start = 0; start < 64; ++start) {
            for (uint8_t len = 1; len <= 64; ++len) {
                const SignalLayout l = order ? motorola(start, len) : intel(start, len);
                if (requiredBits(l) == 0) continue;  // does not fit in 8 bytes
                ++layouts;
                const uint64_t bits = next() & lowMask(len);
                for (uint8_t fill : {uint8_t(0x00), uint8_t(0xFF)}) {
                    uint8_t data[8];
                    std::memset(data, fill, sizeof data);
                    TEST_ASSERT_TRUE(insertBits(data, 8, l, bits));
                    uint64_t back = 0;
                    TEST_ASSERT_TRUE(extractBits(data, 8, l, back));
                    TEST_ASSERT_TRUE(back == bits);
                    // Writing the old fill over the signal again restores the whole frame.
                    TEST_ASSERT_TRUE(insertBits(data, 8, l, fill ? lowMask(len) : 0));
                    for (uint8_t b : data) TEST_ASSERT_EQUAL_HEX8(fill, b);
                }
            }
        }
    }
    TEST_ASSERT_TRUE(layouts > 2000);
}

void test_signed_values_round_trip() {
    const SignalLayout l = motorola(13, 10, true);  // -512 .. 511
    for (int v = -512; v <= 511; ++v) {
        uint8_t data[3] = {};
        TEST_ASSERT_TRUE(encodePhysical(data, 3, l, v));
        double back = 0;
        TEST_ASSERT_TRUE(decodePhysical(data, 3, l, back));
        TEST_ASSERT_EQUAL_DOUBLE(double(v), back);
    }
}

void test_clamps_to_the_bits() {
    uint64_t bits = 0;
    TEST_ASSERT_TRUE(rawFromPhysical(intel(0, 4), 99, bits));
    TEST_ASSERT_EQUAL_UINT64(15, bits);
    TEST_ASSERT_TRUE(rawFromPhysical(intel(0, 4), -3, bits));
    TEST_ASSERT_EQUAL_UINT64(0, bits);
    TEST_ASSERT_TRUE(rawFromPhysical(intel(0, 4, true), 99, bits));
    TEST_ASSERT_EQUAL_UINT64(7, bits);
    TEST_ASSERT_TRUE(rawFromPhysical(intel(0, 4, true), -99, bits));
    TEST_ASSERT_EQUAL_UINT64(8, bits);  // -8 in four bits
    TEST_ASSERT_TRUE(rawFromPhysical(intel(0, 64, true), 1e30, bits));
    TEST_ASSERT_EQUAL_UINT64(0x7FFFFFFFFFFFFFFFull, bits);
    TEST_ASSERT_TRUE(rawFromPhysical(intel(0, 64, true), -1e30, bits));
    TEST_ASSERT_EQUAL_UINT64(0x8000000000000000ull, bits);
    TEST_ASSERT_TRUE(rawFromPhysical(intel(0, 64), 1e30, bits));
    TEST_ASSERT_EQUAL_UINT64(~uint64_t(0), bits);
}

void test_rounds_halves_up() {
    uint64_t bits = 0;
    TEST_ASSERT_TRUE(rawFromPhysical(intel(0, 8), 2.5, bits));
    TEST_ASSERT_EQUAL_UINT64(3, bits);
    TEST_ASSERT_TRUE(rawFromPhysical(intel(0, 8, true), -2.5, bits));
    TEST_ASSERT_EQUAL_UINT64(0xFE, bits);  // -2, as Math.round(-2.5)
    TEST_ASSERT_TRUE(rawFromPhysical(intel(0, 8, true), -2.51, bits));
    TEST_ASSERT_EQUAL_UINT64(0xFD, bits);
    TEST_ASSERT_TRUE(rawFromPhysical(intel(0, 8), 0.49999999999999994, bits));
    TEST_ASSERT_EQUAL_UINT64(0, bits);
}

void test_refuses_what_it_cannot_write() {
    uint8_t data[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    const uint8_t copy[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    SignalLayout l = intel(0, 16);
    TEST_ASSERT_FALSE(encodePhysical(data, 8, l, NAN));
    TEST_ASSERT_FALSE(encodePhysical(data, 8, l, INFINITY));
    l.factor = 0;
    TEST_ASSERT_FALSE(encodePhysical(data, 8, l, 5));
    TEST_ASSERT_FALSE(encodePhysical(data, 8, intel(0, 0), 1));
    TEST_ASSERT_FALSE(encodePhysical(data, 8, intel(0, 65), 1));
    TEST_ASSERT_FALSE(encodePhysical(data, 8, intel(64, 1), 1));
    TEST_ASSERT_FALSE(encodePhysical(data, 8, intel(60, 8), 1));
    TEST_ASSERT_FALSE(encodePhysical(data, 1, intel(4, 8), 1));
    TEST_ASSERT_FALSE(encodePhysical(data, 9, intel(0, 8), 1));
    TEST_ASSERT_FALSE(encodePhysical(nullptr, 8, intel(0, 8), 1));
    TEST_ASSERT_FALSE(insertBits(data, 1, motorola(7, 16), 1));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(copy, data, 8);
}

void test_floats() {
    SignalLayout f32 = intel(0, 32);
    f32.type = ValueType::Float32;
    uint8_t data[8] = {};
    TEST_ASSERT_TRUE(encodePhysical(data, 4, f32, 13.25));
    const uint8_t want32[4] = {0x00, 0x00, 0x54, 0x41};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want32, data, 4);

    SignalLayout f64 = intel(0, 64);
    f64.type = ValueType::Float64;
    f64.factor = 2;
    f64.offset = 1;
    TEST_ASSERT_TRUE(encodePhysical(data, 8, f64, 4));  // (4 - 1) / 2 = 1.5
    const uint8_t want64[8] = {0, 0, 0, 0, 0, 0, 0xF8, 0x3F};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want64, data, 8);

    // A float type on a signal of another length is an integer, as in the decoder.
    SignalLayout odd = intel(0, 16);
    odd.type = ValueType::Float32;
    TEST_ASSERT_TRUE(encodePhysical(data, 2, odd, 1000.4));
    TEST_ASSERT_EQUAL_HEX8(0xE8, data[0]);
    TEST_ASSERT_EQUAL_HEX8(0x03, data[1]);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_shared_encode_vectors);
    RUN_TEST(test_round_trip_decode_vectors);
    RUN_TEST(test_insert_then_extract_every_layout);
    RUN_TEST(test_signed_values_round_trip);
    RUN_TEST(test_clamps_to_the_bits);
    RUN_TEST(test_rounds_halves_up);
    RUN_TEST(test_refuses_what_it_cannot_write);
    RUN_TEST(test_floats);
    return UNITY_END();
}
