#pragma once

// The files that come with the firmware and are not for a browser: the built-in profiles and the animals. They are packed
// (zlib, by tools/embed_assets.py), which makes the firmware some 360 KB smaller; the chip's ROM can unpack them.

#include <cstddef>
#include <cstdint>

#include "psram.h"

namespace app {

struct Packed {
    const uint8_t* data;
    size_t packedSize;
    size_t size;  // unpacked
};

// `size` bytes in PSRAM; empty when there is no memory for them.
psram::Ptr<uint8_t> unpack(const Packed& file);

}  // namespace app
