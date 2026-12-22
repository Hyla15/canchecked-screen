#include "storage_start.h"

#include <cstring>

namespace dash {

const char* storageStartName(StorageStart s) {
    switch (s) {
        case StorageStart::Ready: return "ok";
        case StorageStart::New: return "new";
        case StorageStart::Damaged: break;
    }
    return "error";
}

StorageStart storageStart(const StorageSigns& signs) {
    if (signs.opens) return StorageStart::Ready;
    return signs.openedBefore || signs.hasFileSystem ? StorageStart::Damaged : StorageStart::New;
}

bool isLittleFsStart(const uint8_t* block, size_t len) {
    static const char name[] = {'l', 'i', 't', 't', 'l', 'e', 'f', 's'};
    return len >= 8 + sizeof name && std::memcmp(block + 8, name, sizeof name) == 0;
}

}  // namespace dash
