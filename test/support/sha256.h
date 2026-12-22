#pragma once

// For the native tests: SHA-256 and HMAC-SHA256 as the ESP32's crypto gives them in the firmware
// (net::hmacSha256, net::Sha256). test_page_session compares them with test/fixtures/page_session.json.

#include <cstddef>
#include <cstdint>
#include <string>

namespace testsupport {

// The digest's 32 bytes, as a string.
inline std::string sha256Bytes(std::string data) {
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
        0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
        0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
        0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
        0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
        0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    const auto turn = [](uint32_t x, int n) { return x >> n | x << (32 - n); };
    const uint64_t bits = uint64_t(data.size()) * 8;
    data.push_back(char(0x80));
    while (data.size() % 64 != 56) data.push_back('\0');
    for (int i = 7; i >= 0; --i) data.push_back(char(bits >> (8 * i)));
    for (size_t block = 0; block < data.size(); block += 64) {
        uint32_t w[64];
        for (size_t i = 0; i < 16; ++i) {
            w[i] = 0;
            for (size_t b = 0; b < 4; ++b) w[i] = w[i] << 8 | uint8_t(data[block + 4 * i + b]);
        }
        for (size_t i = 16; i < 64; ++i) {
            w[i] = w[i - 16] + w[i - 7] + (turn(w[i - 15], 7) ^ turn(w[i - 15], 18) ^ w[i - 15] >> 3) +
                   (turn(w[i - 2], 17) ^ turn(w[i - 2], 19) ^ w[i - 2] >> 10);
        }
        uint32_t s[8];
        for (int i = 0; i < 8; ++i) s[i] = h[i];
        for (size_t i = 0; i < 64; ++i) {
            const uint32_t a = s[7] + (turn(s[4], 6) ^ turn(s[4], 11) ^ turn(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + k[i] + w[i];
            const uint32_t b = (turn(s[0], 2) ^ turn(s[0], 13) ^ turn(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
            for (int j = 7; j > 0; --j) s[j] = s[j - 1];
            s[4] += a;
            s[0] = a + b;
        }
        for (int i = 0; i < 8; ++i) h[i] += s[i];
    }
    std::string out;
    for (const uint32_t v : h) {
        for (int i = 3; i >= 0; --i) out.push_back(char(v >> (8 * i)));
    }
    return out;
}

inline std::string toHex(const std::string& bytes) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (const char c : bytes) {
        out.push_back(digits[uint8_t(c) >> 4]);
        out.push_back(digits[uint8_t(c) & 15]);
    }
    return out;
}

inline std::string sha256Hex(const std::string& data) { return toHex(sha256Bytes(data)); }

// A dash::HmacHex, as net::hmacSha256: "" for a key that is not 32 bytes in hex.
inline std::string hmacHex(const std::string& keyHex, const std::string& text) {
    if (keyHex.size() != 64) return "";
    std::string inner(64, char(0x36));
    std::string outer(64, char(0x5c));
    for (size_t i = 0; i < 32; ++i) {
        int value = 0;
        for (const char c : keyHex.substr(2 * i, 2)) {
            const size_t digit = std::string("0123456789abcdef").find(c);
            if (digit == std::string::npos) return "";
            value = value * 16 + int(digit);
        }
        inner[i] = char(inner[i] ^ value);
        outer[i] = char(outer[i] ^ value);
    }
    return sha256Hex(outer + sha256Bytes(inner + text));
}

}  // namespace testsupport
