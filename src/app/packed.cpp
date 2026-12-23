#include "packed.h"

#include <miniz.h>  // in the ROM

namespace app {

psram::Ptr<uint8_t> unpack(const Packed& file) {
    psram::Ptr<uint8_t> out = psram::alloc<uint8_t>(file.size);
    const auto unpacker = psram::alloc<tinfl_decompressor>(1);  // 11 KB
    if (!out || !unpacker) return {};
    tinfl_init(unpacker.get());
    size_t from = file.packedSize, to = file.size;
    const tinfl_status done = tinfl_decompress(unpacker.get(), file.data, &from, out.get(), out.get(), &to,
                                               TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    if (done != TINFL_STATUS_DONE || to != file.size) return {};
    return out;
}

}  // namespace app
