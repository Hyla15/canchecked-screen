#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// The dashboard's own binary files (map_file.h, log_file.h): numbers in as few bytes as they need, and a
// checksum that tells whether what is read is what was written.

namespace dash {

// CRC-32 as in zip and png; `crc`: of what came before.
uint32_t crc32(const uint8_t* data, size_t len, uint32_t crc = 0);

// Small numbers in one byte, larger ones in more: seven bits in each, the lowest first.
class ByteWriter {
public:
    explicit ByteWriter(std::vector<uint8_t>& out) : out_(out) {}

    void u8(uint8_t v) { out_.push_back(v); }
    void u16(uint16_t v) { bytes(v, 2); }
    void u32(uint32_t v) { bytes(v, 4); }
    void number(uint64_t v) {
        while (v >= 0x80) {
            out_.push_back(uint8_t(v) | 0x80);
            v >>= 7;
        }
        out_.push_back(uint8_t(v));
    }
    // One that can be below 0: 0, -1, 1, -2, ...
    void difference(int64_t v) { number((uint64_t(v) << 1) ^ uint64_t(v >> 63)); }
    void text(const std::string& s) {
        number(s.size());
        out_.insert(out_.end(), s.begin(), s.end());
    }

private:
    void bytes(uint32_t v, int n) {
        for (int i = 0; i < n; ++i) out_.push_back(uint8_t(v >> (8 * i)));
    }
    std::vector<uint8_t>& out_;
};

// Reads them back. After reading past the end, or something that no writer gives, everything is 0 and ok() false.
class ByteReader {
public:
    ByteReader(const uint8_t* data, size_t len) : at_(data), end_(data + len) {}

    bool ok() const { return ok_; }
    size_t left() const { return size_t(end_ - at_); }
    uint8_t u8() { return uint8_t(bytes(1)); }
    uint16_t u16() { return uint16_t(bytes(2)); }
    uint32_t u32() { return bytes(4); }
    uint64_t number();
    int64_t difference() {
        const uint64_t v = number();
        return int64_t(v >> 1) ^ -int64_t(v & 1);
    }
    // One of more than `most` bytes is refused.
    std::string text(size_t most);

private:
    uint32_t bytes(int n);
    bool fail() {
        ok_ = false;
        at_ = end_;
        return false;
    }
    const uint8_t* at_;
    const uint8_t* end_;
    bool ok_ = true;
};

}  // namespace dash
