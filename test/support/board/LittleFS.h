// A storage in memory, for native tests that build a source file of src/: files, directories, and at any change the power that
// goes (board::PowerCut) or a change that does not work. Only what those sources use.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <string>

namespace board {

struct PowerCut {};

struct Storage {
    std::map<std::string, std::string> files;
    std::set<std::string> dirs{"/"};
    size_t free = 5000000;
    long cutAfter = -1;     // the power goes at this change from now
    long refuseAfter = -1;  // this one does not work, once
    long blindAfter = -1;   // from this look on nothing can be read
    long blindFor = 0;      // for so many looks

    bool change() {
        if (cutAfter >= 0 && cutAfter-- == 0) throw PowerCut{};
        return !(refuseAfter >= 0 && refuseAfter-- == 0);
    }
    bool look() {
        if (blindAfter < 0) return true;
        if (blindAfter > 0) return --blindAfter, true;
        if (blindFor-- > 0) return false;
        blindAfter = -1;
        return true;
    }
};
inline Storage storage;

}  // namespace board

namespace fs {

class File {
public:
    File() = default;
    File(std::string path, bool dir) : path_(std::move(path)), there_(true), dir_(dir) {}
    explicit operator bool() const { return there_; }
    bool isDirectory() const { return dir_; }
    size_t size() const { return board::storage.files[path_].size(); }
    size_t read(uint8_t* to, size_t most) {
        const std::string& f = board::storage.files[path_];
        const size_t n = std::min(most, f.size() - std::min(at_, f.size()));
        std::memcpy(to, f.data() + at_, n);
        at_ += n;
        return n;
    }
    void close() { there_ = false; }

private:
    std::string path_;
    bool there_ = false, dir_ = false;
    size_t at_ = 0;
};

class LittleFSFS {
public:
    File open(const char* path, const char*) {
        if (!board::storage.look()) return File();
        if (board::storage.dirs.count(path)) return File(path, true);
        return board::storage.files.count(path) ? File(path, false) : File();
    }
    bool exists(const char* path) { return board::storage.look() && there(path); }
    bool there(const char* path) { return board::storage.files.count(path) > 0 || board::storage.dirs.count(path) > 0; }
    bool remove(const char* path) { return board::storage.files.count(path) && board::storage.change() && board::storage.files.erase(path); }
    bool rename(const char* from, const char* to) {
        auto& files = board::storage.files;
        if (!files.count(from) || !board::storage.change()) return false;
        files[to] = files[from];
        files.erase(from);
        return true;
    }
};

}  // namespace fs

using fs::File;
inline fs::LittleFSFS LittleFS;
