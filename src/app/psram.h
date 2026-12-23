#pragma once

#include <esp_heap_caps.h>

#include <cstddef>
#include <memory>
#include <new>

// Large buffers (pictures, uploads, the page background) live in PSRAM: internal RAM is kept
// for Wi-Fi, the web server and the tasks' stacks.
namespace psram {

struct Free {
    void operator()(void* p) const { heap_caps_free(p); }
};

// Freed when it goes out of scope.
template <class T>
using Ptr = std::unique_ptr<T, Free>;

// `count` elements in PSRAM (not initialised); empty when there is no room.
template <class T>
Ptr<T> alloc(size_t count) {
    return Ptr<T>(static_cast<T*>(heap_caps_malloc(count * sizeof(T), MALLOC_CAP_SPIRAM)));
}

// For what is used in every update of the screen: `struct Item : NotInPsram` is made in internal RAM, although malloc() takes
// something of its size from PSRAM (src/main.cpp), and only without room there in PSRAM after all.
struct NotInPsram {
    static void* operator new(size_t size) {
        void* p = heap_caps_malloc_prefer(size, 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (p == nullptr) throw std::bad_alloc();
        return p;
    }
    static void operator delete(void* p) { heap_caps_free(p); }
};

}  // namespace psram
