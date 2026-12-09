#include "fs_util.h"

#include <LittleFS.h>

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

bool writeFileAtomic(const char* path, const uint8_t* data, size_t len) {
    std::string tmp = std::string(path) + ".tmp";
    File f = LittleFS.open(tmp.c_str(), "w");
    if (!f) return false;
    size_t written = f.write(data, len);
    f.close();
    if (written != len) {
        LittleFS.remove(tmp.c_str());
        return false;
    }
    LittleFS.remove(path);
    return LittleFS.rename(tmp.c_str(), path);
}

bool removeFile(const char* path) {
    return !LittleFS.exists(path) || LittleFS.remove(path);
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
