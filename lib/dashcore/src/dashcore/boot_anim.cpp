#include "boot_anim.h"

#include <algorithm>
#include <cstring>

#include "text_util.h"
#include "fast_code.h"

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
    return enumFromName(name, startupAnimationName, 0, size_t(StartupAnimation::Custom) + 1, out);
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
    const size_t seenAt = table + (size_t(a.frameCount) + 1) * 4;
    const bool seeThrough = (u16(data + 14) & kBootAnimSeeThrough) != 0;
    const size_t dataAt = seenAt + (seeThrough ? a.paletteCount : 0);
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
    if (seeThrough) a.seen = data + seenAt;
    out = a;
    return true;
}

size_t bootAnimFrameEnd(const BootAnim& anim, uint16_t index) {
    if (!anim.data || index >= anim.frameCount) return 0;
    return u32(anim.data + tableAt(anim) + (size_t(index) + 1) * 4);
}

std::vector<uint8_t> bootAnimFirstFrameHead(const BootAnim& anim, size_t& from, size_t& to) {
    from = to = 0;
    if (!anim.data || anim.frameCount == 0) return {};
    const size_t table = tableAt(anim);
    from = u32(anim.data + table);
    to = u32(anim.data + table + 4);
    std::vector<uint8_t> head(anim.data, anim.data + table + 2 * 4);  // header, palette, and room for the table
    head[8] = 1;  // frames
    head[9] = 0;
    if (anim.seen) head.insert(head.end(), anim.seen, anim.seen + anim.paletteCount);
    const uint32_t at = uint32_t(head.size()), end = uint32_t(at + (to - from));
    for (int i = 0; i < 4; ++i) {
        head[table + i] = uint8_t(at >> (8 * i));
        head[table + 4 + i] = uint8_t(end >> (8 * i));
    }
    return head;
}

uint16_t nextBootAnimFrame(uint16_t frame, uint32_t steps, uint16_t count, uint16_t ready) {
    if (count == 0) return 0;
    if (ready >= count) return uint16_t((uint32_t(frame) + steps % count) % count);
    if (ready == 0) return frame;
    return uint16_t(std::min<uint32_t>(uint32_t(frame) + std::min<uint32_t>(steps, count), ready - 1u));
}

namespace {

// The runs of a frame, one after the other.
class FrameRuns {
public:
    FrameRuns(const BootAnim& anim, uint16_t index) : colors_(anim.paletteCount) {
        if (!anim.data || index >= anim.frameCount) return;
        const uint8_t* const table = anim.data + tableAt(anim) + size_t(index) * 4;
        const uint32_t from = u32(table), to = u32(table + 4);
        if (from > to || to > anim.size || (to - from) % 2 != 0) return;
        at_ = anim.data + from;
        end_ = anim.data + to;
    }

    // The next piece of one colour, at most `room` pixels: the rest of the row. False when
    // there is none, or a broken one.
    bool next(int room) {
        if (left_ == 0) {
            if (at_ == end_) return false;
            left_ = at_[0];
            color = at_[1];
            at_ += 2;
            if (left_ == 0 || color >= colors_) return false;
        }
        length = std::min(left_, room);
        left_ -= length;
        return true;
    }
    int length = 0;
    uint8_t color = 0;  // in the palette

    // All of it was read: a frame has no pixels too many.
    bool done() const { return left_ == 0 && at_ == end_; }

private:
    const uint8_t* at_ = nullptr;
    const uint8_t* end_ = nullptr;
    int left_ = 0;  // of the run at_ is behind
    int colors_;
};

}  // namespace

bool decodeBootAnimFrame(const BootAnim& anim, uint16_t index, BootAnimRun run, void* ctx) {
    if (!run) return false;
    FrameRuns runs(anim, index);
    for (int y = 0; y < anim.height; ++y) {
        for (int x = 0; x < anim.width; x += runs.length) {
            if (!runs.next(anim.width - x)) return false;
            run(uint16_t(x), uint16_t(y), uint16_t(runs.length), anim.palette[runs.color], ctx);
        }
    }
    return runs.done();
}

bool unpackBootAnimFrame(const BootAnim& anim, uint16_t index, uint8_t rotation, uint8_t* px,
                         std::vector<Rect>* changed) {
    constexpr int kPartRows = 8;  // the changes are told per so many rows
    const int width = anim.width, height = anim.height;
    // Where the first pixel goes, and how far it is to the next one and to the next row.
    const bool turned = rotation & 1;
    const int16_t w = int16_t(turned ? height : width), h = int16_t(turned ? width : height);
    const auto at = [&](int16_t x, int16_t y) {
        int16_t px, py;
        rotatePointToPanel(x, y, rotation, w, h, px, py);
        return ptrdiff_t(py) * w + px;
    };
    const ptrdiff_t first = at(0, 0), right = at(1, 0) - first, down = at(0, 1) - first;

    FrameRuns runs(anim, index);
    Rect part;
    for (int y = 0; y < height; ++y) {
        uint8_t* p = px + first + y * down;
        int from = width, to = 0;  // what changed in this row
        for (int x = 0; x < width;) {
            if (!runs.next(width - x)) return false;
            const uint8_t color = runs.color;
            for (int n = runs.length; n > 0; --n, ++x, p += right) {
                if (*p == color) continue;
                *p = color;
                from = std::min(from, x);
                to = x + 1;
            }
        }
        if (changed == nullptr) continue;
        if (to > from) part = unite(part, Rect{int16_t(from), int16_t(y), int16_t(to - from), 1});
        if (((y + 1) % kPartRows == 0 || y + 1 == height) && !part.empty()) {
            changed->push_back(part);
            part = Rect{};
        }
    }
    return runs.done();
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
