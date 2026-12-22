#pragma once

#include <cstddef>
#include <cstdint>

// What the dashboard does with its storage when it starts: the LittleFS partition with your settings,
// profiles and pictures. By itself it only formats one that never held anything of a dashboard. One
// that does not open any more may still hold it all, so erasing that is up to the user.

namespace dash {

enum class StorageStart : uint8_t {
    Ready,    // it opens
    New,      // a new board: format it
    Damaged,  // it does not open, and is left as it is: start with the standard settings and say so
};

// "ok", "new" or "error", as the web page gets it.
const char* storageStartName(StorageStart s);

// What tells a new board from a damaged storage. Whatever cannot be read counts as true.
struct StorageSigns {
    bool opens = false;
    bool openedBefore = false;   // the note that the dashboard keeps outside the storage
    bool hasFileSystem = false;  // isLittleFsStart() of one of its first two blocks
};

StorageStart storageStart(const StorageSigns& signs);

// LittleFS has its name in both of its first two blocks (the superblock), after a revision and a tag
// of four bytes each. Another firmware may have left anything in there, but not that.
constexpr size_t kLittleFsBlockBytes = 4096;
constexpr size_t kLittleFsStartBytes = 16;
bool isLittleFsStart(const uint8_t* block, size_t len);

}  // namespace dash
