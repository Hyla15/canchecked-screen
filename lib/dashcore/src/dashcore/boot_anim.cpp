#include "boot_anim.h"

#include <cstring>

namespace dash {
namespace {

uint16_t u16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
uint32_t u32(const uint8_t* p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }

size_t tableAt(const BootAnim& a) { return kBootAnimHeaderBytes + size_t(a.paletteCount) * 2; }

}  // namespace

const char* startupAnimationName(StartupAnimation a) {
    switch (a) {
        case StartupAnimation::Off: return "off";
        case StartupAnimation::Raccoon: return "raccoon";
        case StartupAnimation::Cat: return "cat";
        case StartupAnimation::Monkey: return "monkey";
        case StartupAnimation::Custom: return "custom";
    }
    return "raccoon";
}

bool startupAnimationFromName(const char* name, StartupAnimation& out) {
    if (!name) return false;
    if (std::strcmp(name, "off") == 0) {
        out = StartupAnimation::Off;
        return true;
    }
    for (StartupAnimation a : {StartupAnimation::Raccoon, StartupAnimation::Cat, StartupAnimation::Monkey,
                               StartupAnimation::Custom}) {
        if (std::strcmp(name, startupAnimationName(a)) == 0) {
            out = a;
            return true;
        }
    }
    return false;
}

bool parseBootAnim(const uint8_t* data, size_t size, BootAnim& out, std::string& err) {
    out = BootAnim{};
    if (!data || size < kBootAnimHeaderBytes || std::memcmp(data, "DBA1", 4) != 0) {
        err = "not a startup animation";
        return false;
    }
    BootAnim a;
    a.data = data;
    a.size = size;
    a.width = u16(data + 4);
    a.height = u16(data + 6);
    a.frameCount = u16(data + 8);
    a.frameMs = u16(data + 10);
    a.paletteCount = u16(data + 12);
    if (a.width == 0 || a.height == 0 || a.width > kBootAnimMaxSide || a.height > kBootAnimMaxSide) {
        err = "bad size";
        return false;
    }
    if (a.frameCount == 0 || a.frameCount > kBootAnimMaxFrames || a.frameMs == 0) {
        err = "bad frames";
        return false;
    }
    if (a.paletteCount == 0 || a.paletteCount > kBootAnimMaxPalette) {
        err = "bad palette";
        return false;
    }
    const size_t table = tableAt(a);
    const size_t dataAt = table + (size_t(a.frameCount) + 1) * 4;
    if (size < dataAt) {
        err = "file too short";
        return false;
    }
    for (uint16_t i = 0; i < a.paletteCount; ++i) a.palette[i] = u16(data + kBootAnimHeaderBytes + size_t(i) * 2);
    uint32_t prev = 0;
    for (size_t i = 0; i <= a.frameCount; ++i) {
        const uint32_t at = u32(data + table + i * 4);
        if (at < dataAt || at > size || at < prev) {
            err = "bad frame table";
            return false;
        }
        prev = at;
    }
    out = a;
    return true;
}

bool decodeBootAnimFrame(const BootAnim& anim, uint16_t index, BootAnimRun run, void* ctx) {
    if (!anim.data || index >= anim.frameCount || !run) return false;
    const size_t table = tableAt(anim);
    const uint32_t from = u32(anim.data + table + size_t(index) * 4);
    const uint32_t to = u32(anim.data + table + (size_t(index) + 1) * 4);
    if (from > to || to > anim.size) return false;
    const uint32_t total = uint32_t(anim.width) * anim.height;
    uint32_t n = 0;
    for (uint32_t at = from; at < to; at += 2) {
        if (at + 1 >= to) return false;  // half a run
        uint32_t count = anim.data[at];
        const uint8_t ix = anim.data[at + 1];
        if (count == 0 || ix >= anim.paletteCount || n + count > total) return false;
        const uint16_t color = anim.palette[ix];
        while (count) {  // split at the end of a row
            const uint16_t x = uint16_t(n % anim.width);
            const uint16_t y = uint16_t(n / anim.width);
            const uint32_t room = anim.width - x;
            const uint16_t len = uint16_t(count < room ? count : room);
            run(x, y, len, color, ctx);
            n += len;
            count -= len;
        }
    }
    return n == total;
}

bool checkBootAnimFrames(const BootAnim& anim, std::string& err) {
    for (uint16_t i = 0; i < anim.frameCount; ++i) {
        if (!decodeBootAnimFrame(anim, i, [](uint16_t, uint16_t, uint16_t, uint16_t, void*) {}, nullptr)) {
            err = "frame " + std::to_string(i + 1) + " of " + std::to_string(anim.frameCount) + " is broken";
            return false;
        }
    }
    return true;
}

bool checkUploadedAnim(const uint8_t* data, size_t size, int screenW, int screenH, BootAnim& anim,
                       std::string& err) {
    if (size > kMaxUploadedAnimBytes) {
        err = "larger than " + std::to_string(kMaxUploadedAnimBytes / (1024 * 1024)) + " MB";
        return false;
    }
    if (!parseBootAnim(data, size, anim, err) || !checkBootAnimFrames(anim, err)) return false;
    if (anim.width > screenW || anim.height > screenH) {
        err = "larger than the screen (" + std::to_string(screenW) + " x " + std::to_string(screenH) + ")";
        return false;
    }
    return true;
}

}  // namespace dash
