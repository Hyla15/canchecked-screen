#include "fs_util.h"

#include <LittleFS.h>

#include "app/lock.h"

namespace storage {

bool readFile(const char* path, std::string& out) {
    File f = LittleFS.open(path, "r");
    if (!f || f.isDirectory()) return false;
    out.clear();
    out.reserve(f.size());
    char buf[512];
    for (;;) {
        size_t n = f.read(reinterpret_cast<uint8_t*>(buf), sizeof buf);
        if (n == 0) break;
        out.append(buf, n);
    }
    f.close();
    return true;
}

psram::Ptr<uint8_t> readFilePsram(const char* path, size_t maxBytes, size_t& size, std::string& why) {
    size = 0;
    File f = LittleFS.open(path, "r");
    if (!f || f.isDirectory()) {
        why = "has not been uploaded";
        return {};
    }
    const size_t len = f.size();
    if (len == 0 || len > maxBytes) {
        why = "has a bad size (" + std::to_string(len) + " bytes)";
        return {};
    }
    psram::Ptr<uint8_t> data = psram::alloc<uint8_t>(len);
    if (!data || f.read(data.get(), len) != len) {
        why = "could not be read";
        return {};
    }
    size = len;
    return data;
}

namespace {

// How long a save waits for a task that reads the old file: a second.
constexpr int kRenameAttempts = 50;
constexpr uint32_t kRenameWaitMs = 20;

// The size of a file as it is stored, or -1 when there is none.
int32_t storedSize(const char* path) {
    if (!LittleFS.exists(path)) return -1;
    File f = LittleFS.open(path, "r");
    return f ? int32_t(f.size()) : -1;
}

}  // namespace

bool writeFileAtomic(const char* path, const uint8_t* data, size_t len) {
    // One at a time: two tasks that save the same file share its temporary one.
    static const SemaphoreHandle_t mutex = xSemaphoreCreateMutex();
    const app::Lock lock(mutex);
    std::string tmp = std::string(path) + ".tmp";
    File f = LittleFS.open(tmp.c_str(), "w");
    if (!f) return false;
    size_t written = f.write(data, len);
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
        if (LittleFS.rename(tmp.c_str(), path)) return true;
    }
    LittleFS.remove(tmp.c_str());
    return false;
}

bool removeFile(const char* path) {
    return !LittleFS.exists(path) || LittleFS.remove(path);
}

std::vector<std::string> listDir(const char* path) {
    std::vector<std::string> out;
    File dir = LittleFS.open(path, "r");
    if (!dir || !dir.isDirectory()) return out;
    for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
        std::string p = f.path();
        if (p.empty() || p[0] != '/') p = std::string(path) + "/" + f.name();
        out.push_back(p);
        f.close();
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

size_t freeBytes() {
    const size_t total = LittleFS.totalBytes();
    const size_t used = LittleFS.usedBytes();
    return total > used ? total - used : 0;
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
