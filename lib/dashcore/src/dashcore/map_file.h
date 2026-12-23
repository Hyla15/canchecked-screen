#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "correction_map.h"

// What a correction map has collected, as a file (/maps/<mapId>.map): the measures that it is of, and the
// cells with something in them. A file that is not whole, or of other measures, is not used.

namespace dash {

constexpr size_t kMaxMapFile = 8 * 1024;

std::vector<uint8_t> encodeMap(const CorrectionMap& map);
// Into `map`, which has begun with its measures. False, with why, when the file does not go with it; the map
// is as it was then.
bool decodeMap(const uint8_t* data, size_t len, CorrectionMap& map, std::string& err);

}  // namespace dash
