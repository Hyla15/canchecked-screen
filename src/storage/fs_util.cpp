#include "fs_util.h"

#include <LittleFS.h>
#include <sys/stat.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <utility>

#include "app/app_state.h"
#include "app/lock.h"
#include "dashcore/storage_count.h"

namespace storage {

namespace {

// How much is in use: the files that LittleFS counts too often now, and what was found last. Both under countMutex().
dash::OpenReads openReads;
dash::KnownUse knownUse;

SemaphoreHandle_t countMutex() {
    static const SemaphoreHandle_t m = xSemaphoreCreateMutex();
    return m;
}

// Around opening a file for reading, and after closing it.
void begun() {
    const app::Lock lock(countMutex());
    openReads.opening();
}
uint32_t ended(bool there, const std::string& path, size_t bytes) {
    const app::Lock lock(countMutex());
    if (there) return openReads.opened(path, bytes);
    openReads.notOpened();
    return 0;
}
void closed(uint32_t number) {
    const app::Lock lock(countMutex());
    openReads.closed(number);
}

// Looks at every file. Once more when it cannot tell what was counted twice, as another task opened or closed a file meanwhile
// or the storage is nearly full; when that goes on for long, it takes the last count that was good.
size_t countUsed() {
    constexpr int kTries = 8;
    constexpr size_t kBlockBytes = 4096;
    const size_t total = totalBytes();
    for (int i = 0;; ++i) {
        if (i > 0) delay(40);
        uint32_t version = 0, since = 0;
        bool steady = false;
        {
            const app::Lock lock(countMutex());
            version = openReads.version();
            since = knownUse.begin();
            steady = openReads.steady();
        }
        size_t used = LittleFS.usedBytes();
        const app::Lock lock(countMutex());
        steady = steady && openReads.steady() && openReads.version() == version;
        if (steady && openReads.putRight(used, total, kBlockBytes)) {
            knownUse.found(since, used, millis());
            return used;
        }
        if (i + 1 < kTries) continue;
        knownUse.last(used);
        return used;
    }
}

}  // namespace

bool OpenFile::open(const char* path) {
    close();
    begun();
    file_ = LittleFS.open(path, "r");
    const bool there = file_ && !file_.isDirectory();
    number_ = ended(there, path, there ? file_.size() : 0);
    if (!there) file_ = File();
    return there;
}

void OpenFile::close() {
    if (number_ == 0) return;
    file_ = File();
    closed(std::exchange(number_, 0));
}

bool readFile(const char* path, std::string& out) {
    File f = LittleFS.open(path, "r");
    if (!f || f.isDirectory()) return false;
    out.clear();
    const size_t size = f.size();
    out.reserve(size);
    char buf[512];
    for (;;) {
        size_t n = f.read(reinterpret_cast<uint8_t*>(buf), sizeof buf);
        if (n == 0) break;
        out.append(buf, n);
    }
    f.close();
    return out.size() == size;  // a part of it is not the file
}

Found readOwnFile(const char* path, std::string& out) {
    constexpr int kTries = 3;
    for (int i = 0; i < kTries; ++i) {
        if (i > 0) delay(50);
        if (readFile(path, out)) return Found::Yes;
        if (!isThere(path)) return Found::No;
    }
    out.clear();
    return Found::Unread;
}

size_t pieceUntil(uint32_t untilUs) {
    constexpr uint32_t kReadUsPerKb = 650;  // measured
    constexpr size_t kLeast = 8 * 1024, kMost = 48 * 1024;
    const int32_t leftUs = int32_t(untilUs - micros());
    const size_t fits = leftUs > 0 ? size_t(leftUs) * 1024 / kReadUsPerKb : 0;
    return std::clamp(fits, kLeast, kMost);
}

psram::Ptr<uint8_t> readFilePsram(const char* path, size_t maxBytes, size_t& size, std::string& why) {
    size = 0;
    PieceReader reader;
    if (!reader.begin(path, maxBytes, why) || !reader.next(reader.size(), why)) return {};
    size = reader.size();
    return reader.take();
}

void PieceReader::stop() {
    data_.reset();
    file_.close();
}

bool PieceReader::open() {
    pieces_ = 0;
    letGo_ = false;
    return file_.open(path_.c_str());
}

bool PieceReader::begin(const std::string& path, size_t maxBytes, std::string& why) {
    stop();
    path_ = path;
    got_ = 0;
    if (!open()) {
        why = "has not been uploaded";
        return false;
    }
    size_ = file_.file().size();
    if (size_ == 0 || size_ > maxBytes) {
        why = "has a bad size (" + std::to_string(size_) + " bytes)";
        stop();
        return false;
    }
    data_ = psram::alloc<uint8_t>(size_);
    if (!data_) {
        why = "could not be read";
        stop();
    }
    return active();
}

bool PieceReader::next(size_t bytes, std::string& why) {
    // Opening it takes as long as a piece (16 ms, and 7 ms to go on where it was), so not every time.
    constexpr uint8_t kPiecesOpen = 12;
    if (!active()) return false;
    if (letGo_) {  // a save that waits for the file gets its turn
        letGo_ = false;
        return true;
    }
    if (app::requests.failPieceRead.exchange(false)) {  // the console's `test readfail`
        why = "could not be read (test readfail)";
        stop();
        return false;
    }
    const size_t n = bytes < size_ - got_ ? bytes : size_ - got_;
    const bool there = file_ || (open() && file_.file().size() == size_ && file_.file().seek(got_));
    if (!there || file_.file().read(data_.get() + got_, n) != n) {
        why = "could not be read";
        stop();
        return false;
    }
    got_ += n;
    if (done() || ++pieces_ >= kPiecesOpen) {
        file_.close();
        letGo_ = true;
    }
    return true;
}

namespace {

// How long a save waits for a task that reads the old file: a second.
constexpr int kRenameAttempts = 50;
constexpr uint32_t kRenameWaitMs = 20;

// LittleFS is closed to every other task while one writes. A large file is written a piece at a
// time, with another task's turn after each piece: a task that reads waits for one piece at most.
// Written at once, a GIF of 1.3 MB kept the display task waiting for longer than the watchdog's
// 10 s, as it was reading a page's background in pieces (2026-12-20).
constexpr size_t kWritePieceBytes = 4096;

// One save per file at a time, as two saves of the same file share its temporary one. A save of
// another file does not wait: the page that is shown is saved while a GIF is.
class FileTurn {
public:
    explicit FileTurn(const char* path) : path_(path) {
        for (;;) {
            {
                const app::Lock lock(mutex());
                if (std::find(busy().begin(), busy().end(), path_) == busy().end()) {
                    busy().push_back(path_);
                    return;
                }
            }
            delay(5);
        }
    }
    ~FileTurn() {
        const app::Lock lock(mutex());
        busy().erase(std::find(busy().begin(), busy().end(), path_));
    }
    FileTurn(const FileTurn&) = delete;
    FileTurn& operator=(const FileTurn&) = delete;

private:
    static SemaphoreHandle_t mutex() {
        static const SemaphoreHandle_t m = xSemaphoreCreateMutex();
        return m;
    }
    static std::vector<std::string>& busy() {
        static std::vector<std::string> paths;  // being saved
        return paths;
    }
    std::string path_;
};

}  // namespace

bool isThere(const char* path) {
    struct stat info = {};
    return ::stat((std::string(LittleFS.mountpoint()) + path).c_str(), &info) == 0 || errno != ENOENT;
}

int32_t storedSize(const char* path) {
    if (!LittleFS.exists(path)) return -1;
    File f = LittleFS.open(path, "r");
    return f ? int32_t(f.size()) : -1;
}

bool writeFileAtomic(const char* path, const uint8_t* data, size_t len) {
    const FileTurn turn(path);
    std::string tmp = std::string(path) + ".tmp";
    File f = LittleFS.open(tmp.c_str(), "w");
    if (!f) return false;
    size_t written = 0;
    while (written < len) {
        const size_t n = std::min(kWritePieceBytes, len - written);
        if (f.write(data + written, n) != n) break;
        written += n;
        if (written < len) delay(1);  // another task's turn at the storage
    }
    f.close();
    // A full storage can show only at close(), which does not tell: look at what is there.
    if (written != len || storedSize(tmp.c_str()) != int32_t(len)) {
        LittleFS.remove(tmp.c_str());
        return false;
    }
    // LittleFS renames over an existing file in one step: after a power loss the file is
    // either the old one or the new one. Removing it first left a moment without either.
    // It refuses while another task has the old one open: that is read in a moment.
    for (int attempt = 0; attempt < kRenameAttempts; ++attempt) {
        if (attempt > 0) delay(kRenameWaitMs);
        if (LittleFS.rename(tmp.c_str(), path)) {
            contentsChanged();
            return true;
        }
    }
    LittleFS.remove(tmp.c_str());
    return false;
}

bool removeFile(const char* path) {
    // As a rename: refused while another task has it open, as the display task has the background
    // it reads in pieces; it lets go after a few of them.
    for (int attempt = 0; attempt < kRenameAttempts; ++attempt) {
        if (attempt > 0) delay(kRenameWaitMs);
        if (!LittleFS.exists(path) || LittleFS.remove(path)) {
            contentsChanged();
            return true;
        }
    }
    return false;
}

void removeTemporaryFiles(const char* dir) {
    for (const std::string& path : listDir(dir)) {
        if (path.size() < 4 || path.compare(path.size() - 4, 4, ".tmp") != 0) continue;
        File f = LittleFS.open(path.c_str(), "r");
        const size_t size = f ? f.size() : 0;
        f.close();
        if (LittleFS.remove(path.c_str())) {
            app::logf("[storage] removed %s (%u bytes), left by a save that a restart broke off", path.c_str(),
                      unsigned(size));
        }
    }
}

std::vector<std::string> listDir(const char* path) {
    std::vector<std::string> out;
    File dir = LittleFS.open(path, "r");
    if (!dir || !dir.isDirectory()) return out;
    for (;;) {
        begun();
        File f = dir.openNextFile();  // opens it, for reading
        std::string p = f ? f.path() : "";
        if (f && (p.empty() || p[0] != '/')) p = std::string(path) + "/" + f.name();
        const uint32_t number = ended(bool(f), p, f ? f.size() : 0);
        if (!f) break;
        out.push_back(p);
        f.close();
        closed(number);
    }
    dir.close();
    return out;
}

bool removeDir(const char* path) {
    if (!LittleFS.exists(path)) return true;
    for (const std::string& p : listDir(path)) {
        File f = LittleFS.open(p.c_str(), "r");
        const bool isDir = f && f.isDirectory();
        f.close();
        if (isDir) {
            if (!removeDir(p.c_str())) return false;
        } else if (!LittleFS.remove(p.c_str())) {
            return false;
        }
    }
    return LittleFS.rmdir(path);
}

size_t totalBytes() {
    static std::atomic<uint32_t> known{0};  // LittleFS.totalBytes() looks at every file as well
    if (known.load() == 0) known.store(uint32_t(LittleFS.totalBytes()));
    return known.load();
}

size_t freeBytes() {
    const size_t total = totalBytes(), used = countUsed();
    return total > used ? total - used : 0;
}

size_t usedToShow(uint32_t knownForMs) {
    {
        const app::Lock lock(countMutex());
        size_t used = 0;
        if (knownUse.known(millis(), knownForMs, used)) return used;
    }
    return countUsed();
}

size_t freeToShow(uint32_t knownForMs) {
    const size_t total = totalBytes();
    return total - std::min(total, usedToShow(knownForMs));
}

void contentsChanged() {
    const app::Lock lock(countMutex());
    knownUse.changed();
}

std::string noRoomMessage() {
    return "Not enough room on the dashboard (" + std::to_string(freeBytes() / 1024) +
           " KB free). Delete a background or a profile you no longer use.";
}

bool makeDirs(const char* path) {
    std::string p(path);
    for (size_t i = 1; i <= p.size(); ++i) {
        if (i == p.size() || p[i] == '/') {
            std::string part = p.substr(0, i);
            if (!LittleFS.exists(part.c_str()) && !LittleFS.mkdir(part.c_str())) return false;
        }
    }
    return true;
}

}  // namespace storage
