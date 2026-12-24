// What src/storage/fs_util.cpp and fs_start.cpp do on the board, on the storage in memory. Include it once.
#pragma once

#include "app/packed.h"
#include "dashcore/storage_start.h"
#include "storage/fs_util.h"

namespace storage {

dash::StorageStart started() { return dash::StorageStart{}; }

bool readFile(const char* path, std::string& out) {
    if (!board::storage.look()) return false;
    const auto it = board::storage.files.find(path);
    if (it == board::storage.files.end()) return false;
    out = it->second;
    return true;
}

bool writeFileAtomic(const char* path, const uint8_t* data, size_t len) {
    auto& files = board::storage.files;
    const std::string part = std::string(path) + ".tmp";
    if (!board::storage.change()) return false;
    files[part] = "";  // it can stop here, and halfway
    for (const size_t n : {len / 2, len}) {
        if (!board::storage.change()) return files.erase(part), false;
        files[part].assign(reinterpret_cast<const char*>(data), n);
    }
    return LittleFS.rename(part.c_str(), path);
}

bool isThere(const char* path) { return !board::storage.look() || LittleFS.there(path); }  // when in doubt it is there

Found readOwnFile(const char* path, std::string& out) {
    for (int i = 0; i < 3; ++i) {
        if (readFile(path, out)) return Found::Yes;
        if (!isThere(path)) return Found::No;
    }
    out.clear();
    return Found::Unread;
}
int32_t storedSize(const char* path) { return board::storage.files.count(path) ? int32_t(board::storage.files[path].size()) : -1; }
bool removeFile(const char* path) { return !board::storage.files.count(path) || LittleFS.remove(path); }

bool makeDirs(const char* path) {
    const std::string whole = path;
    for (size_t i = 1; i <= whole.size(); ++i) {
        if (i < whole.size() && whole[i] != '/') continue;
        const std::string dir = whole.substr(0, i);
        if (board::storage.dirs.count(dir)) continue;
        if (!board::storage.change()) return false;
        board::storage.dirs.insert(dir);
    }
    return true;
}

std::vector<std::string> listDir(const char* path) {
    std::vector<std::string> out;
    if (!board::storage.look()) return out;
    const std::string prefix = std::string(path) + "/";
    const auto add = [&](const std::string& p) {
        if (p.size() > prefix.size() && p.compare(0, prefix.size(), prefix) == 0 && p.find('/', prefix.size()) == std::string::npos) out.push_back(p);
    };
    for (const auto& f : board::storage.files) add(f.first);
    for (const std::string& d : board::storage.dirs) add(d);
    return out;
}

bool removeDir(const char* path) {
    if (!board::storage.dirs.count(path)) return true;
    for (const std::string& file : listDir(path)) {
        if (!LittleFS.remove(file.c_str())) return false;
    }
    return board::storage.change() && board::storage.dirs.erase(path);
}

size_t freeBytes() { return board::storage.free; }
void contentsChanged() {}
std::string noRoomMessage() { return "No room."; }

}  // namespace storage

namespace app {
psram::Ptr<uint8_t> unpack(const Packed& f) {
    psram::Ptr<uint8_t> out = psram::alloc<uint8_t>(f.size + 1);
    std::memcpy(out.get(), f.data, f.size);
    return out;
}
}  // namespace app
