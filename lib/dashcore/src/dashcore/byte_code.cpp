#include "byte_code.h"

namespace dash {

uint32_t crc32(const uint8_t* data, size_t len, uint32_t crc) {
    // Four bits at a time: a table of 64 bytes.
    static const uint32_t kTable[16] = {
        0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
        0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C,
    };
    crc = ~crc;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        crc = (crc >> 4) ^ kTable[crc & 15];
        crc = (crc >> 4) ^ kTable[crc & 15];
    }
    return ~crc;
}

uint32_t ByteReader::bytes(int n) {
    if (left() < size_t(n)) return fail();
    uint32_t v = 0;
    for (int i = 0; i < n; ++i) v |= uint32_t(*at_++) << (8 * i);
    return v;
}

uint64_t ByteReader::number() {
    uint64_t v = 0;
    for (int shift = 0; shift < 64; shift += 7) {
        if (at_ == end_) return fail();
        const uint8_t b = *at_++;
        v |= uint64_t(b & 0x7F) << shift;
        if (!(b & 0x80)) return v;
    }
    return fail();
}

std::string ByteReader::text(size_t most) {
    const uint64_t n = number();
    if (!ok_ || n > most || n > left()) {
        fail();
        return std::string();
    }
    std::string s(reinterpret_cast<const char*>(at_), size_t(n));
    at_ += n;
    return s;
}

}  // namespace dash
