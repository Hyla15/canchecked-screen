#pragma once

// For one file of a native test program: every `new` is counted (HeapWatch) and has a border around it that nobody may
// write in, and what was given back is filled. So writing past the end shows, and how much memory a reader takes for a
// small file.

#include <cstdlib>
#include <cstring>
#include <new>

#include "fuzz.h"

namespace testsupport {
namespace heapwatch {

constexpr size_t kBorder = 32;  // a multiple of what `new` aligns to
constexpr unsigned char kEdge = 0xE7, kNew = 0xCD, kGone = 0xDD;

inline void* take(size_t size) noexcept {
    unsigned char* const p = static_cast<unsigned char*>(std::malloc(size + 2 * kBorder));
    if (p == nullptr) return nullptr;
    std::memset(p, kEdge, kBorder);
    std::memcpy(p, &size, sizeof size);
    std::memset(p + kBorder, kNew, size);  // not 0: what is read before it was written has to show
    std::memset(p + kBorder + size, kEdge, kBorder);
    const size_t now = HeapWatch::now += size;
    if (now > HeapWatch::most) HeapWatch::most = now;
    return p + kBorder;
}

inline void* takeOrThrow(size_t size) {
    void* const p = take(size);
    if (p == nullptr) throw std::bad_alloc();
    return p;
}

inline void giveBack(void* what) noexcept {
    if (what == nullptr) return;
    unsigned char* const p = static_cast<unsigned char*>(what) - kBorder;
    size_t size = 0;
    std::memcpy(&size, p, sizeof size);
    for (size_t i = 0; i < kBorder; ++i) {
        if ((i >= sizeof size && p[i] != kEdge) || p[kBorder + size + i] != kEdge) std::abort();  // written outside of it
    }
    HeapWatch::now -= size;
    std::memset(p, kGone, size + 2 * kBorder);
    std::free(p);
}

}  // namespace heapwatch
}  // namespace testsupport

void* operator new(size_t size) { return testsupport::heapwatch::takeOrThrow(size); }
void* operator new[](size_t size) { return testsupport::heapwatch::takeOrThrow(size); }
void* operator new(size_t size, const std::nothrow_t&) noexcept { return testsupport::heapwatch::take(size); }
void* operator new[](size_t size, const std::nothrow_t&) noexcept { return testsupport::heapwatch::take(size); }
void operator delete(void* p) noexcept { testsupport::heapwatch::giveBack(p); }
void operator delete[](void* p) noexcept { testsupport::heapwatch::giveBack(p); }
void operator delete(void* p, size_t) noexcept { testsupport::heapwatch::giveBack(p); }
void operator delete[](void* p, size_t) noexcept { testsupport::heapwatch::giveBack(p); }
