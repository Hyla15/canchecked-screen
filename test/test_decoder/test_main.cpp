// Unit tests for the signal decoder (Intel/Motorola, signed, scaling, bounds).
// Signal definitions mirror test/fixtures/ME1_4.dbc where noted.

#include <unity.h>

#include "dashcore/decoder.h"

using dash::ByteOrder;
using dash::SignalLayout;

namespace {

SignalLayout intel(uint16_t start, uint8_t len, bool isSigned = false, double factor = 1.0,
                   double offset = 0.0) {
    SignalLayout l;
    l.startBit = start;
    l.length = len;
    l.order = ByteOrder::Intel;
    l.isSigned = isSigned;
    l.factor = factor;
    l.offset = offset;
    return l;
}

SignalLayout motorola(uint16_t start, uint8_t len, bool isSigned = false, double factor = 1.0,
                      double offset = 0.0) {
    SignalLayout l = intel(start, len, isSigned, factor, offset);
    l.order = ByteOrder::Motorola;
    return l;
}

double decode(const uint8_t* data, uint8_t dlc, const SignalLayout& l) {
    double v = -12345.0;
    TEST_ASSERT_TRUE_MESSAGE(dash::decodePhysical(data, dlc, l, v), "decode failed");
    return v;
}

}  // namespace

void setUp() {}
void tearDown() {}

// --- ME1_4.dbc signals --------------------------------------------------------------

// BO_ 768 ME1_1: SG_ RPM : 0|16@1+ (1,0)
void test_me442_rpm_intel_unsigned() {
    const uint8_t frame[8] = {0xD0, 0x07, 0, 0, 0, 0, 0, 0};  // 2000
    TEST_ASSERT_EQUAL_DOUBLE(2000.0, decode(frame, 8, intel(0, 16)));
}

// BO_ 772 ME1_5: SG_ CLT : 32|16@1- (0.1,0) "deg C"
void test_me442_clt_intel_signed_positive() {
    const uint8_t frame[8] = {0, 0, 0, 0, 0x55, 0x03, 0, 0};  // 853 -> 85.3
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 85.3, decode(frame, 8, intel(32, 16, true, 0.1)));
}

void test_me442_clt_intel_signed_negative() {
    const uint8_t frame[8] = {0, 0, 0, 0, 0x97, 0xFF, 0, 0};  // -105 -> -10.5
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, -10.5, decode(frame, 8, intel(32, 16, true, 0.1)));
}

// BO_ 769 ME1_2: SG_ AFR_Target : 48|8@1+ (0.05,7.5)
void test_me442_afr_target_offset() {
    const uint8_t frame[8] = {0, 0, 0, 0, 0, 0, 150, 0};  // 150*0.05+7.5 = 15.0
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 15.0, decode(frame, 8, intel(48, 8, false, 0.05, 7.5)));
}

// BO_ 769 ME1_2: SG_ Fuel_Eth_Perc : 56|8@1+ (0.5,0) -- last byte of the frame
void test_me442_last_byte() {
    const uint8_t frame[8] = {0, 0, 0, 0, 0, 0, 0, 170};
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 85.0, decode(frame, 8, intel(56, 8, false, 0.5)));
}

// --- Intel edge cases ---------------------------------------------------------------

void test_intel_not_byte_aligned() {
    // bits 4..15: low nibble from byte0 high nibble, then byte1
    const uint8_t frame[2] = {0xA0, 0xBC};
    TEST_ASSERT_EQUAL_DOUBLE(double(0xBCA), decode(frame, 2, intel(4, 12)));
}

void test_intel_single_bit() {
    const uint8_t frame[1] = {0x08};
    TEST_ASSERT_EQUAL_DOUBLE(1.0, decode(frame, 1, intel(3, 1)));
    TEST_ASSERT_EQUAL_DOUBLE(0.0, decode(frame, 1, intel(2, 1)));
}

void test_intel_signed_small() {
    // 4-bit signed value 0b1110 = -2
    const uint8_t frame[1] = {0x0E};
    TEST_ASSERT_EQUAL_DOUBLE(-2.0, decode(frame, 1, intel(0, 4, true)));
}

void test_intel_full_64_bits() {
    const uint8_t frame[8] = {1, 0, 0, 0, 0, 0, 0, 0x80};
    uint64_t bits = 0;
    TEST_ASSERT_TRUE(dash::extractBits(frame, 8, intel(0, 64), bits));
    TEST_ASSERT_EQUAL_UINT64(0x8000000000000001ULL, bits);
}

// --- Motorola (DBC convention: start bit = MSB, sawtooth numbering) -------------------

void test_motorola_16_aligned() {
    // start 7 = MSB of byte 0; 16 bits span byte0..byte1, big-endian
    const uint8_t frame[2] = {0x12, 0x34};
    TEST_ASSERT_EQUAL_DOUBLE(double(0x1234), decode(frame, 2, motorola(7, 16)));
}

void test_motorola_not_aligned() {
    // start 3: bits 3..0 of byte0, then bits 7..0 of byte1 -> 0xBCD
    const uint8_t frame[2] = {0xAB, 0xCD};
    TEST_ASSERT_EQUAL_DOUBLE(double(0xBCD), decode(frame, 2, motorola(3, 12)));
}

void test_motorola_signed() {
    // start 23 = MSB of byte 2; 16-bit signed 0xFF38 = -200, factor 0.5 -> -100
    const uint8_t frame[4] = {0, 0, 0xFF, 0x38};
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, -100.0, decode(frame, 4, motorola(23, 16, true, 0.5)));
}

void test_motorola_within_byte() {
    // start 5, 3 bits: bits 5,4,3 of byte 0. 0b00101000 -> 0b101 = 5
    const uint8_t frame[1] = {0x28};
    TEST_ASSERT_EQUAL_DOUBLE(5.0, decode(frame, 1, motorola(5, 3)));
}

// --- Bounds and invalid layouts -----------------------------------------------------

void test_frame_too_short_is_rejected() {
    const uint8_t frame[8] = {};
    double v = 0;
    // CLT needs bytes 4..5: a 4-byte frame does not contain it
    TEST_ASSERT_FALSE(dash::decodePhysical(frame, 4, intel(32, 16, true, 0.1), v));
    // Motorola 16 bits starting in the last byte runs past the frame
    TEST_ASSERT_FALSE(dash::decodePhysical(frame, 2, motorola(15, 16), v));
}

void test_invalid_layouts_are_rejected() {
    const uint8_t frame[8] = {};
    double v = 0;
    TEST_ASSERT_FALSE(dash::decodePhysical(frame, 8, intel(0, 0), v));
    TEST_ASSERT_FALSE(dash::decodePhysical(frame, 8, intel(60, 8), v));  // past bit 63
    TEST_ASSERT_FALSE(dash::decodePhysical(frame, 9, intel(0, 8), v));   // dlc > 8
    TEST_ASSERT_FALSE(dash::decodePhysical(nullptr, 8, intel(0, 8), v));
}

void test_required_bits() {
    TEST_ASSERT_EQUAL_UINT16(16, dash::requiredBits(intel(0, 16)));
    TEST_ASSERT_EQUAL_UINT16(48, dash::requiredBits(intel(32, 16)));
    TEST_ASSERT_EQUAL_UINT16(16, dash::requiredBits(motorola(7, 16)));   // bytes 0..1
    TEST_ASSERT_EQUAL_UINT16(32, dash::requiredBits(motorola(23, 16)));  // bytes 2..3
    TEST_ASSERT_EQUAL_UINT16(0, dash::requiredBits(intel(0, 0)));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_me442_rpm_intel_unsigned);
    RUN_TEST(test_me442_clt_intel_signed_positive);
    RUN_TEST(test_me442_clt_intel_signed_negative);
    RUN_TEST(test_me442_afr_target_offset);
    RUN_TEST(test_me442_last_byte);
    RUN_TEST(test_intel_not_byte_aligned);
    RUN_TEST(test_intel_single_bit);
    RUN_TEST(test_intel_signed_small);
    RUN_TEST(test_intel_full_64_bits);
    RUN_TEST(test_motorola_16_aligned);
    RUN_TEST(test_motorola_not_aligned);
    RUN_TEST(test_motorola_signed);
    RUN_TEST(test_motorola_within_byte);
    RUN_TEST(test_frame_too_short_is_rejected);
    RUN_TEST(test_invalid_layouts_are_rejected);
    RUN_TEST(test_required_bits);
    return UNITY_END();
}
