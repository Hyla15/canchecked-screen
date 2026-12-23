#include "storage_count.h"

#include <algorithm>

#include "ms_time.h"

namespace dash {

size_t littleFsBytes(size_t bytes, size_t block) {
    size_t blocks = 0;
    for (size_t left = bytes; left > 0; ++blocks) {
        // Block n points to n/1, n/2, n/4 ... of the ones before it, as long as that divides.
        size_t pointers = 0;
        for (size_t n = blocks; n > 0; n /= 2) {
            ++pointers;
            if (n % 2 != 0) break;
        }
        left -= std::min(left, block - 4 * pointers);
    }
    return blocks * block;
}

uint32_t OpenReads::opened(const std::string& path, size_t bytes) {
    open_.push_back({++next_, path, bytes, false});
    --busy_;
    return next_;
}

void OpenReads::closed(uint32_t number) {
    ++version_;
    const auto it = std::find_if(open_.begin(), open_.end(), [&](const One& o) { return o.number == number; });
    if (it == open_.end()) return;
    const std::string path = it->path;
    open_.erase(it);
    for (One& o : open_) o.twice |= o.path == path;
}

size_t OpenReads::countedTwice(size_t block) const {
    size_t sum = 0;
    for (const One& o : open_) {
        if (o.twice && o.bytes >= block) sum += littleFsBytes(o.bytes, block);  // a small one is kept with its name
    }
    return sum;
}

bool OpenReads::putRight(size_t& used, size_t total, size_t block) const {
    const size_t twice = countedTwice(block);
    if (twice > 0 && used >= total) return false;
    used -= std::min(used, twice);
    return true;
}

void KnownUse::found(uint32_t begun, size_t used, uint32_t nowMs) {
    if (any_ && int32_t(begun - at_) < 0) return;  // of before the one that is known
    any_ = true;
    at_ = begun;
    used_ = used;
    ms_ = nowMs;
}

bool KnownUse::known(uint32_t nowMs, uint32_t forMs, size_t& used) const {
    if (!any_ || at_ != changes_ || msElapsed(nowMs, ms_, forMs)) return false;
    return last(used);
}

bool KnownUse::last(size_t& used) const {
    if (any_) used = used_;
    return any_;
}

}  // namespace dash
