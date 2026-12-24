// The board's memory, for native tests: all of it is the PC's.
#pragma once

#include <cstdint>
#include <cstdlib>

constexpr uint32_t MALLOC_CAP_SPIRAM = 1, MALLOC_CAP_INTERNAL = 2, MALLOC_CAP_8BIT = 4;
inline void* heap_caps_malloc(size_t size, uint32_t) { return std::malloc(size); }
inline void* heap_caps_malloc_prefer(size_t size, size_t, ...) { return std::malloc(size); }
inline void heap_caps_free(void* p) { std::free(p); }
