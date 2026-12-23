#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// How much of the storage is in use, put right and remembered. Knows nothing of LittleFS or of tasks: storage/fs_util.cpp
// has the lock around it.
namespace dash {

// What a file of `bytes` takes on LittleFS: whole blocks, each but the first with a few pointers to earlier ones.
size_t littleFsBytes(size_t bytes, size_t block);

// The files that are open for reading. When a file is open twice and one of the two is closed, LittleFS 2.11 counts it as in
// use once more until the other one is closed too (measured on 2026-12-23: a picture that the screen reads while the web page
// asks for the list of pictures). Without this an upload was refused, or cost logs, with room enough.
class OpenReads {
public:
    // Around opening one. In between, a count is worth nothing: see steady().
    void opening() { ++busy_; ++version_; }
    uint32_t opened(const std::string& path, size_t bytes);  // the number for closed()
    void notOpened() { --busy_; }
    void closed(uint32_t number);

    // A count is good when this was true before and after it, with the same version().
    bool steady() const { return busy_ == 0; }
    uint32_t version() const { return version_; }
    // What LittleFS counts too much now.
    size_t countedTwice(size_t block) const;
    // Puts right what it counted. False: that cannot be done, as it never says more than all there is (`total`).
    bool putRight(size_t& used, size_t total, size_t block) const;

private:
    struct One {
        uint32_t number;
        std::string path;
        size_t bytes;
        bool twice;
    };
    std::vector<One> open_;
    uint32_t next_ = 0, version_ = 0;
    int busy_ = 0;
};

// What a count found, for as long as nothing was stored or removed. A count takes a while: one that began before a
// change says nothing about what is there after it.
class KnownUse {
public:
    void changed() { ++changes_; }
    uint32_t begin() const { return changes_; }  // of a count
    void found(uint32_t begun, size_t used, uint32_t nowMs);
    // False: it has to be counted (again).
    bool known(uint32_t nowMs, uint32_t forMs, size_t& used) const;
    // The last count, also when it is not up to date any more. False: there was none.
    bool last(size_t& used) const;

private:
    uint32_t changes_ = 0, at_ = 0, ms_ = 0;
    size_t used_ = 0;
    bool any_ = false;
};

}  // namespace dash
