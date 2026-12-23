#include "map_file.h"

#include "byte_code.h"

namespace dash {
namespace {

constexpr uint32_t kMagic = 0x314D584D;  // "MXM1"
constexpr size_t kMaxKey = 1024;
constexpr int64_t kMostSum = int64_t(1) << 61;  // more than any map gets to, and there is room to go on from it

bool canBe(int64_t sum) { return sum > -kMostSum && sum < kMostSum; }

}  // namespace

std::vector<uint8_t> encodeMap(const CorrectionMap& map) {
    std::vector<uint8_t> out;
    ByteWriter w(out);
    w.u32(kMagic);
    w.text(map.measures().key());
    size_t used = 0;
    for (const CorrectionMap::Cell& c : map.cells()) used += c.count > 0;
    w.number(used);
    for (size_t i = 0; i < map.cells().size(); ++i) {
        const CorrectionMap::Cell& c = map.cells()[i];
        if (c.count == 0) continue;
        w.u8(uint8_t(i));
        w.number(c.count);
        w.difference(c.sum);
        w.number(c.corrected);
        w.difference(c.correction);
    }
    w.u32(crc32(out.data(), out.size()));
    return out;
}

bool decodeMap(const uint8_t* data, size_t len, CorrectionMap& map, std::string& err) {
    const auto damaged = [&] {
        err = "the file is damaged";
        return false;
    };
    if (len < 8 || ByteReader(data + len - 4, 4).u32() != crc32(data, len - 4)) return damaged();
    ByteReader r(data, len - 4);
    if (r.u32() != kMagic) return damaged();
    if (r.text(kMaxKey) != map.measures().key()) {
        err = "the file is of another map";
        return false;
    }
    std::vector<CorrectionMap::Cell> cells(map.cells().size());
    for (uint64_t n = r.number(); n > 0 && r.ok(); --n) {
        const size_t i = r.u8();
        if (i >= cells.size()) return damaged();
        CorrectionMap::Cell& c = cells[i];
        c.count = uint32_t(r.number());
        c.sum = r.difference();
        c.corrected = uint32_t(r.number());
        c.correction = r.difference();
        if (!canBe(c.sum) || !canBe(c.correction)) return damaged();
    }
    if (!r.ok() || r.left() > 0) return damaged();
    map.setCells(cells);
    return true;
}

}  // namespace dash
