#pragma once

#include <FS.h>

#include <string>
#include <utility>
#include <vector>

#include "app/psram.h"
#include "dashcore/json_scan.h"

namespace storage {

// Reads a whole (small) file. Returns false if it does not exist or cannot be read.
bool readFile(const char* path, std::string& out);

// The same for a file without which something of the user's would be written over: it can fail for a moment (no memory, or too
// many files open), so it is tried three times.
enum class Found : uint8_t { No, Yes, Unread };  // Unread: it is there, but cannot be read
Found readOwnFile(const char* path, std::string& out);

// A file that is open for reading. For every file of more than a few KB that stays open for a while, or that can be open
// in two tasks at once: freeBytes() has to know of those (dash::OpenReads).
class OpenFile {
public:
    OpenFile() = default;
    ~OpenFile() { close(); }
    OpenFile(const OpenFile&) = delete;
    OpenFile& operator=(const OpenFile&) = delete;

    bool open(const char* path);  // false: there is no such file
    void close();
    explicit operator bool() const { return number_ != 0; }
    fs::File& file() { return file_; }

private:
    fs::File file_;
    uint32_t number_ = 0;  // of dash::OpenReads
};

// Reads a file of 1 to `maxBytes` bytes into PSRAM a piece at a time, for a task that has other
// things to do in between. It lets go of the file now and then, as a file that is open cannot be
// replaced (writeFileAtomic waits a second at most); whoever uses this has to notice when that
// happened, and begin again.
class PieceReader {
public:
    // False when it cannot be read: `why` then says so ("has not been uploaded", "has a bad size
    // (N bytes)", ...).
    bool begin(const std::string& path, size_t maxBytes, std::string& why);
    // The next `bytes` of it, or what is left; now and then nothing. False when that went wrong;
    // nothing is kept then.
    bool next(size_t bytes, std::string& why);

    bool active() const { return data_ != nullptr; }
    bool done() const { return active() && got_ == size_; }
    size_t size() const { return size_; }
    // What has been read so far: the first got() bytes of data(). take() leaves data() where it was.
    const uint8_t* data() const { return data_.get(); }
    size_t got() const { return got_; }
    psram::Ptr<uint8_t> take() { return std::move(data_); }
    void stop();

private:
    bool open();

    std::string path_;
    OpenFile file_;
    uint8_t pieces_ = 0;    // read since it was opened
    bool letGo_ = false;    // the next time nothing is read
    psram::Ptr<uint8_t> data_;
    size_t size_ = 0;
    size_t got_ = 0;
};

// How much a PieceReader of the display task reads next: what fits in the time until `untilUs` (micros()),
// a little at least, so that it goes on also when drawing takes all the time.
size_t pieceUntil(uint32_t untilUs);

// The whole file at once. Empty when it cannot be read, with `why` as above.
psram::Ptr<uint8_t> readFilePsram(const char* path, size_t maxBytes, size_t& size, std::string& why);

// Writes atomically: to "<path>.tmp" first, then renames over the old file, so a power
// loss never leaves a half-written file behind. False when it could not be saved (a full
// storage, or the old file was being read for longer than a second): the old file is still
// there then. Any task; one save per file at a time, and a large file in pieces, so that other
// tasks get their turn at the storage meanwhile.
bool writeFileAtomic(const char* path, const uint8_t* data, size_t len);
inline bool writeFileAtomic(const char* path, const std::string& s) {
    return writeFileAtomic(path, reinterpret_cast<const uint8_t*>(s.data()), s.size());
}

// Whether there is such a file, also when it cannot be opened or read: LittleFS.exists() says no then.
bool isThere(const char* path);

// The size of a file as it is stored, or -1 when there is none: a full storage can show only once a file is closed.
int32_t storedSize(const char* path);

// Deletes a file. True if it is gone (also when it did not exist). Waits up to a second for a task
// that reads it.
bool removeFile(const char* path);

// Deletes the "<path>.tmp" files of writeFileAtomic in `dir` (not in its subdirectories): what is
// left of a save that a restart or a power loss broke off. Only while nothing is being saved.
void removeTemporaryFiles(const char* dir);

// Creates a directory and its parents.
bool makeDirs(const char* path);

// Full paths of the entries of a directory (files and directories). Empty if it does not
// exist.
std::vector<std::string> listDir(const char* path);

// Deletes a directory with everything in it. True if it is gone.
bool removeDir(const char* path);

// The size of LittleFS.
size_t totalBytes();
// Bytes free on LittleFS, exactly: LittleFS looks at every file for that, 0.2 s in which the screen misses updates.
size_t freeBytes();
// The bytes in use and free to show to somebody, without that wait: as they were after the last change, but for what the
// logs wrote in the last minute.
size_t usedToShow(uint32_t knownForMs = 60 * 1000);
size_t freeToShow(uint32_t knownForMs = 60 * 1000);
// Something was stored or removed without the functions of this file: usedToShow() adds up again.
void contentsChanged();

// Kept free on LittleFS for settings and journals: an upload or a new built-in profile must
// leave this much room.
constexpr size_t kSpareBytes = 64 * 1024;

// The error for the user when there is no room for a file.
std::string noRoomMessage();

// Buffered byte source over an open file, for streaming JSON.
class FileSource : public dash::ByteSource {
public:
    explicit FileSource(fs::File& f) : file_(f) {}
    int read() override {
        if (pos_ >= len_) {
            len_ = file_.read(buf_, sizeof buf_);
            pos_ = 0;
            if (len_ == 0) return -1;
        }
        return buf_[pos_++];
    }

private:
    fs::File& file_;
    uint8_t buf_[512];
    size_t pos_ = 0;
    size_t len_ = 0;
};

}  // namespace storage
