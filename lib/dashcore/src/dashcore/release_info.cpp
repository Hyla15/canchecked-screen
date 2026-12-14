#include "release_info.h"

#include <ArduinoJson.h>

#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace dash {
namespace {

struct Version {
    std::vector<long> nums;
    std::string pre;
};

Version splitVersion(const std::string& text) {
    Version v;
    size_t i = (!text.empty() && (text[0] == 'v' || text[0] == 'V')) ? 1 : 0;
    const size_t dash = text.find('-', i);
    const std::string main = text.substr(i, dash == std::string::npos ? std::string::npos : dash - i);
    if (dash != std::string::npos) v.pre = text.substr(dash + 1);
    size_t start = 0;
    while (start <= main.size()) {
        size_t dot = main.find('.', start);
        if (dot == std::string::npos) dot = main.size();
        v.nums.push_back(std::strtol(main.substr(start, dot - start).c_str(), nullptr, 10));
        start = dot + 1;
    }
    return v;
}

bool endsWith(const std::string& s, const char* suffix) {
    const size_t n = std::strlen(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

bool hexByte(const char* p, uint8_t& out) {
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    const int hi = nib(p[0]), lo = nib(p[1]);
    if (hi < 0 || lo < 0) return false;
    out = uint8_t(hi * 16 + lo);
    return true;
}

}  // namespace

int compareVersions(const std::string& a, const std::string& b) {
    const Version x = splitVersion(a), y = splitVersion(b);
    const size_t n = x.nums.size() > y.nums.size() ? x.nums.size() : y.nums.size();
    for (size_t i = 0; i < n; ++i) {
        const long p = i < x.nums.size() ? x.nums[i] : 0;
        const long q = i < y.nums.size() ? y.nums[i] : 0;
        if (p != q) return p < q ? -1 : 1;
    }
    if (x.pre == y.pre) return 0;
    if (x.pre.empty()) return 1;
    if (y.pre.empty()) return -1;
    return x.pre < y.pre ? -1 : 1;
}

bool parseRelease(const char* json, size_t len, ReleaseInfo& out, std::string& error) {
    // Only the fields we use: the full answer has uploader details for every asset.
    JsonDocument filter;
    filter["tag_name"] = true;
    filter["name"] = true;
    filter["body"] = true;
    filter["published_at"] = true;
    filter["draft"] = true;
    filter["prerelease"] = true;
    JsonObject af = filter["assets"].add<JsonObject>();
    af["name"] = true;
    af["size"] = true;
    af["browser_download_url"] = true;
    af["digest"] = true;

    JsonDocument doc;
    const DeserializationError err = deserializeJson(doc, json, len, DeserializationOption::Filter(filter));
    if (err) {
        error = "GitHub sent an answer that could not be read.";
        return false;
    }
    out = ReleaseInfo{};
    std::string tag = doc["tag_name"] | "";
    if (!tag.empty() && (tag[0] == 'v' || tag[0] == 'V')) tag.erase(0, 1);
    bool plain = tag.size() <= 31;  // digits, letters, dots, dashes, plus: safe to show anywhere
    for (char c : tag) {
        plain = plain && ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                          c == '.' || c == '-' || c == '+');
    }
    if (tag.empty() || !(tag[0] >= '0' && tag[0] <= '9') || !plain) {
        error = "The latest release has no version number as its tag (such as v0.4.0).";
        return false;
    }
    out.version = tag;
    out.name = doc["name"] | "";
    out.notes = doc["body"] | "";
    if (out.notes.size() > kMaxReleaseNotes) {
        size_t cut = kMaxReleaseNotes;
        while (cut > 0 && (static_cast<unsigned char>(out.notes[cut]) & 0xC0) == 0x80) --cut;
        out.notes.resize(cut);
        out.notes += "…";
    }
    out.published = doc["published_at"] | "";

    JsonArrayConst assets = doc["assets"].as<JsonArrayConst>();
    JsonObjectConst pick;
    int bins = 0;
    for (JsonObjectConst a : assets) {
        const std::string name = a["name"] | "";
        if (name == "firmware.bin") {
            pick = a;
            bins = 1;
            break;
        }
        if (endsWith(name, ".bin")) {
            if (++bins == 1) pick = a;
        }
    }
    if (pick.isNull() || bins != 1) {
        error = bins > 1 ? "The latest release has several .bin files and none is called firmware.bin."
                         : "The latest release (" + out.version + ") has no firmware.bin to install.";
        return false;
    }
    out.assetName = pick["name"] | "";
    out.assetUrl = pick["browser_download_url"] | "";
    out.assetSize = pick["size"] | 0u;
    if (out.assetUrl.rfind("https://", 0) != 0 || out.assetSize == 0) {
        error = "The firmware file of the latest release has no download address.";
        return false;
    }
    const char* digest = pick["digest"] | "";
    if (std::strncmp(digest, "sha256:", 7) == 0 && std::strlen(digest) == 7 + 64) {
        bool ok = true;
        for (size_t i = 0; i < 32 && ok; ++i) ok = hexByte(digest + 7 + i * 2, out.sha256[i]);
        out.hasDigest = ok;
    }
    return true;
}

bool parseContentRange(const std::string& header, uint64_t& first, uint64_t& last, uint64_t& total) {
    const char* p = header.c_str();
    while (*p == ' ') ++p;
    const char* unit = "bytes";
    for (; *unit != '\0'; ++unit, ++p) {
        if (char(std::tolower(static_cast<unsigned char>(*p))) != *unit) return false;
    }
    if (*p != ' ') return false;
    while (*p == ' ') ++p;
    auto number = [&p](uint64_t& v) {
        if (*p < '0' || *p > '9') return false;
        v = 0;
        for (; *p >= '0' && *p <= '9'; ++p) {
            if (v > (UINT64_MAX - 9) / 10) return false;
            v = v * 10 + uint64_t(*p - '0');
        }
        return true;
    };
    if (!number(first) || *p != '-') return false;
    ++p;
    if (!number(last) || *p != '/') return false;
    ++p;
    if (!number(total)) return false;
    while (*p == ' ') ++p;
    return *p == '\0' && first <= last && last < total;
}

int64_t resumeSkip(int status, int64_t length, const std::string& contentRange, uint64_t offset,
                   uint64_t total) {
    if (offset >= total) return -1;
    if (status == 200) {
        if (length > 0 && uint64_t(length) != total) return -1;
        return int64_t(offset);
    }
    if (status != 206) return -1;
    uint64_t first = 0, last = 0, size = 0;
    if (!parseContentRange(contentRange, first, last, size)) return -1;
    if (first != offset || last + 1 != total || size != total) return -1;
    if (length > 0 && uint64_t(length) != total - offset) return -1;
    return 0;
}

}  // namespace dash
