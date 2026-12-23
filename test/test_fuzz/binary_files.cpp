// Broken files that are no text: animations, correction maps, logs (and the names of their files) and firmware. Where a
// file ends with a checksum, it is made right again after most of the damage: otherwise nothing behind it is reached.

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include <dashcore/boot_anim.h>
#include <dashcore/byte_code.h>
#include <dashcore/correction_map.h>
#include <dashcore/firmware_check.h>
#include <dashcore/log_format.h>
#include <dashcore/log_index.h>
#include <dashcore/map_file.h>
#include <dashcore/storage_start.h>

#include "../support/fuzz.h"
#include "../support/repo_file.h"

using namespace dash;
using namespace testsupport;

namespace {

using Bytes = std::vector<uint8_t>;

void put16(Bytes& b, uint32_t v) {
    for (int i = 0; i < 2; ++i) b.push_back(uint8_t(v >> (8 * i)));
}
void put32(Bytes& b, uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i)));
}

// A small animation: `frames` of w x h, in rows of one or two colours.
Bytes smallAnimation(uint16_t w, uint16_t h, uint16_t frames, bool seeThrough) {
    const uint16_t colors = 4;
    Bytes data;
    std::vector<uint32_t> starts;
    for (uint16_t f = 0; f < frames; ++f) {
        starts.push_back(uint32_t(data.size()));
        for (uint16_t y = 0; y < h; ++y) {  // runs of a length and a colour
            data.push_back(uint8_t(w / 2));
            data.push_back(uint8_t((y + f) % colors));
            data.push_back(uint8_t(w - w / 2));
            data.push_back(uint8_t(f % colors));
        }
    }
    starts.push_back(uint32_t(data.size()));
    Bytes out = {'D', 'B', 'A', '1'};
    put16(out, w);
    put16(out, h);
    put16(out, frames);
    put16(out, 100);
    put16(out, colors);
    put16(out, seeThrough ? kBootAnimSeeThrough : 0);
    for (uint16_t c = 0; c < colors; ++c) put16(out, uint32_t(c) * 0x1111);
    const size_t dataAt = out.size() + starts.size() * 4 + (seeThrough ? colors : 0);
    for (const uint32_t s : starts) put32(out, uint32_t(dataAt) + s);
    if (seeThrough) out.insert(out.end(), {0, 100, 200, 255});
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

void lookAtAnimation(Fuzz& f, const uint8_t* data, size_t size) {
    static BootAnim anim;  // large
    std::string err;
    if (!parseBootAnim(data, size, anim, err)) {
        f.check(!err.empty(), "refused without a word");
        BootAnim other;
        f.check(!checkUploadedAnim(data, size, 466, 466, other, err), "a file that cannot be read was taken");
        return;
    }
    // It may be larger than the screen; what is drawn is not.
    const bool fits = checkUploadedAnim(data, size, 466, 466, anim, err);
    f.check(fits || !err.empty(), "refused without a word");
    if (size_t(anim.width) * anim.height > 256 * 1024) return;
    static AtTheEdge edge(256 * 1024);
    const size_t pixels = size_t(anim.width) * anim.height;
    uint8_t* const px = reinterpret_cast<uint8_t*>(const_cast<char*>(edge.put(Bytes(pixels).data(), pixels)));
    std::vector<Rect> changed;
    for (uint16_t i = 0; i < std::min<uint16_t>(anim.frameCount, 6); ++i) {
        const uint16_t at = uint16_t(f.random.below(anim.frameCount));
        const bool whole = unpackBootAnimFrame(anim, at, uint8_t(f.random.below(4)), px, f.random.oneIn(2) ? &changed : nullptr);
        f.check(whole || !fits, "a frame that was checked cannot be unpacked");
        f.check(bootAnimFrameEnd(anim, at) <= size, "a frame that ends outside the file");
        for (const Rect& r : changed) f.check(r.x >= 0 && r.y >= 0 && r.right() <= anim.width && r.bottom() <= anim.height, "a change outside the picture");
        for (size_t p = 0; whole && p < pixels; p += 7) f.check(px[p] < anim.paletteCount, "a colour that is not there");
        nextBootAnimFrame(at, uint32_t(f.random.next()), anim.frameCount, uint16_t(f.random.below(size_t(anim.frameCount) + 1)));
    }
    size_t from = 0, to = 0;
    Bytes first = bootAnimFirstFrameHead(anim, from, to);
    f.check(from <= to && to <= size, "a first frame outside the file");
    first.insert(first.end(), data + from, data + to);
    BootAnim one;
    f.check(parseBootAnim(first.data(), first.size(), one, err) && one.frameCount == 1, "its first frame is no file");
}

// The checksum at the end made right.
void sealed(Bytes& b, size_t from = 0) {
    if (b.size() < from + 4) return;
    const uint32_t crc = crc32(b.data() + from, b.size() - from - 4);
    for (int i = 0; i < 4; ++i) b[b.size() - 4 + size_t(i)] = uint8_t(crc >> (8 * i));
}

}  // namespace

void test_animation() {
    const Bytes small[] = {smallAnimation(8, 6, 3, false), smallAnimation(12, 5, 2, true)};
    for (const Bytes& good : small) {
        BootAnim anim;
        std::string err;
        TEST_ASSERT_TRUE_MESSAGE(checkUploadedAnim(good.data(), good.size(), 466, 466, anim, err), err.c_str());
    }
    {
        // Cut off at every place.
        for (Fuzz f("an animation that is cut off", small[1].size()); f.next();) {
            if (f.round() >= small[1].size()) continue;
            const Bytes cut(small[1].begin(), small[1].begin() + ptrdiff_t(f.round()));
            lookAtAnimation(f, f.input(cut), cut.size());
        }
    }
    const Bytes icons = readRepoBytes("assets/icons/icons.anim");
    for (Fuzz f("animation", 6000); f.next();) {
        Bytes b = f.random.oneIn(60) ? icons : small[f.random.below(2)];
        if (f.random.oneIn(20)) b = noise<Bytes>(f.random, 200);
        else damage(f.random, b);
        lookAtAnimation(f, f.input(b), b.size());
        f.memory(20, 300000);  // with the pixels that are looked at here
    }
}

void test_map_file() {
    MapMeasures measures;
    measures.across.points = {1000, 2000, 3000, 4000};
    measures.up.points = {0, 25, 50, 100};
    CorrectionMap good;
    good.begin(measures);
    good.setUnits(MixtureUnit::Afr, MixtureUnit::Afr);
    MapRules rules;
    rules.warm = false;
    rules.stayMs = 0;
    CorrectionMap::Now now;
    for (uint32_t i = 0; i < 400; ++i) {
        now.across = 1000 + float(i % 40) * 80;
        now.up = float(i / 4);
        now.measured = 14;
        now.target = 14.7f;
        good.step(now, rules, i * 100);
    }
    const Bytes file = encodeMap(good);
    {
        CorrectionMap map;
        map.begin(measures);
        std::string err;
        TEST_ASSERT_TRUE_MESSAGE(decodeMap(file.data(), file.size(), map, err), err.c_str());
    }
    const size_t start = 4 + 1 + measures.key().size();  // of the cells
    for (Fuzz f("correction map", 8000); f.next();) {
        Bytes b = file;
        if (f.round() < file.size()) {
            b.resize(size_t(f.round()));
        } else if (f.random.oneIn(20)) {
            b = noise<Bytes>(f.random, 100);
        } else if (f.random.oneIn(2)) {
            damage(f.random, b);
        } else {  // only the cells
            Bytes cells(b.begin() + ptrdiff_t(start), b.end() - 4);
            damage(f.random, cells);
            b.resize(start);
            b.insert(b.end(), cells.begin(), cells.end());
            b.resize(b.size() + 4);
        }
        if (!f.random.oneIn(5)) sealed(b);
        CorrectionMap map;
        map.begin(measures);
        map.setUnits(MixtureUnit::Afr, MixtureUnit::Afr);
        std::string err;
        const uint8_t* const at = f.input(b);
        const bool ok = decodeMap(at, b.size(), map, err);
        f.check(ok || !err.empty(), "refused without a word");
        f.memory(8, 16384);
        if (!ok) continue;
        // It goes on with what the file had.
        for (uint32_t i = 0; i < 40; ++i) {
            now.across = 1000 + float(i % 40) * 80;
            now.up = float(i * 2);
            map.step(now, rules, i * 100);
        }
        for (const CorrectionMap::Cell& c : map.cells()) {
            c.measured();
            c.factor();
        }
        const Bytes again = encodeMap(map);
        f.check(again.size() <= kMaxMapFile, "larger than a map may be");
        CorrectionMap back;
        back.begin(measures);
        f.check(decodeMap(again.data(), again.size(), back, err), "it cannot read what it wrote");
    }
}

void test_log_segments() {
    LogEncoder e;
    LogHead head;
    head.profile = "ME442";
    head.values = {LogValue{"rpm", "RPM", "rpm", 0}, LogValue{"afr", "AFR", "", 2}, LogValue{"clt", "Water", "C", 1}};
    e.head(head);
    Bytes good;
    const auto take = [&] {
        const Bytes more = e.take();
        good.insert(good.end(), more.begin(), more.end());
    };
    for (uint32_t i = 0; i < 30; ++i) {
        const float v[3] = {float(i) * 100, i % 7 == 0 ? NAN : 14.7f, 90};
        e.sample(1000 + i * 100, v);
        if (i % 10 == 9) take();
    }
    LogMark mark;
    mark.ms = 2500;
    mark.text = "Oil pressure";
    e.mark(mark);
    e.gap(4000, 9000);
    e.head(head);
    take();
    for (Fuzz f("log blocks", 6000); f.next();) {
        Random& r = f.random;
        Bytes b = good;
        if (f.round() < good.size()) {
            b.resize(size_t(f.round()));
        } else if (r.oneIn(20)) {
            b = noise<Bytes>(r, 400);
        } else if (r.oneIn(2)) {
            damage(r, b);
        } else {  // blocks that are right, with anything in them
            b.clear();
            for (size_t n = r.below(12); n > 0; --n) {
                const Bytes payload = noise<Bytes>(r, 40);
                const size_t from = b.size();
                b.insert(b.end(), {'L', 'G', uint8_t(r.below(7))});
                put16(b, uint32_t(payload.size()));
                b.insert(b.end(), payload.begin(), payload.end());
                b.resize(b.size() + 4);
                sealed(b, from + 2);
            }
        }
        const uint8_t* const at = f.input(b);
        LogBlocks blocks(at, b.size());
        size_t all = 0;
        for (LogBlocks::View v; blocks.next(v);) {
            f.check(v.bytes >= at && v.bytes + v.size <= at + b.size() && v.size > v.length, "a block outside the file");
            uint32_t from = 0, to = 0;
            logBlockSpan(v, from, to);
            all += v.size;
        }
        f.check(all <= b.size(), "more blocks than there is file");
        const uint32_t from = r.oneIn(3) ? uint32_t(r.next()) : uint32_t(r.below(5000)), to = r.oneIn(3) ? UINT32_MAX : from + uint32_t(r.below(3000));
        size_t sent = 0;
        logPart(at, b.size(), from, to, [&](const uint8_t* bytes, size_t size) {
            f.check(bytes >= at && size > 0 && bytes + size <= at + b.size(), "sends what is not in the file");
            sent += size;
            return !r.oneIn(20);
        });
        f.check(sent <= all, "sends more than there is");
        f.memory(1, 4096);
    }
    // What is written with names and texts of any length can be read again.
    for (Fuzz f("texts in a log", 150); f.next();) {
        Random& r = f.random;
        const auto text = [&] { return r.oneIn(6) ? std::string(r.below(90000), 'x') : noise<std::string>(r, 30); };
        LogEncoder w;
        LogHead h;
        h.profile = text();
        for (size_t n = r.below(30); n > 0; --n) h.values.push_back(LogValue{text(), noise<std::string>(r, 20), text(), uint8_t(r.oneIn(4) ? r.next() : r.below(7))});
        f.input(std::to_string(h.values.size()) + " values, a name of " + std::to_string(h.profile.size()));
        w.head(h);
        std::vector<float> values(std::max<size_t>(1, h.values.size()));
        for (int i = 0; i < 20; ++i) {
            for (float& v : values) v = r.of(std::vector<float>{0, 1, -1, 3e38f, -3e38f, INFINITY, NAN, 1e-40f});
            w.sample(uint32_t(r.next()), values.data());
        }
        LogMark m;
        m.text = text();
        w.mark(m);
        const Bytes out = w.take();
        LogBlocks blocks(out.data(), out.size());
        size_t heads = 0;
        for (LogBlocks::View v; blocks.next(v);) heads += v.type == LogEncoder::Block::Head;
        f.check(heads == 1, "a log without its head");
        LogInfo info;
        info.firmware = noise<std::string>(r, 40);
        logFileStart(info);
    }
}

void test_log_names() {
    for (Fuzz f("names of log files", 1500); f.next();) {
        Random& r = f.random;
        LogIndex index;
        std::string all;
        for (size_t n = r.below(25); n > 0; --n) {
            const auto number = [&] { return r.oneIn(8) ? std::to_string(r.next()) : (r.oneIn(8) ? std::string("4294967295") : std::to_string(r.below(r.oneIn(2) ? 6 : 900000))); };
            std::string name = r.oneIn(2) ? number() + "-" + number() + ".seg"
                                          : (r.oneIn(8) ? number() + ".last" : number() + "-" + number() + "-" + "ars"[r.below(3)] + "-" + number() + "-" + number() + ".log");
            if (r.oneIn(4)) damage(r, name);
            all += name + " ";
            f.input(all);
            index.add(name, uint32_t(r.oneIn(8) ? r.next() : r.below(100000)));
        }
        index.sort();
        const uint32_t running = uint32_t(r.below(6)), window = r.oneIn(4) ? UINT32_MAX : 900000;
        for (const LogEntry& e : index.entries()) {
            uint32_t from = 0, to = 0;
            index.span(e, running, window, from, to);
            index.bytesOf(e, running, window);
            LogIndex again;
            f.check(again.add(logName(e), 1) && again.entries().size() == 1, "a name that it cannot read back");
        }
        index.keptBytes();
        index.unused(running, window);
        index.endOld(window);
        index.dropOld(running);
        index.oldestKept(1);
        index.oldestAutomatic(running);
        index.dropEmptyDrives(running);
        for (const LogEntry& e : index.entries()) f.check(index.findDrive(e.drive) != nullptr, "a log of a drive that is not there");
    }
}

void test_firmware_file() {
    const std::string prefix = "#CANDASH-FW#";
    Bytes good(256, 0);
    good[0] = 0xE9;
    good[12] = 9;
    const uint8_t magic[] = {0x32, 0x54, 0xCD, 0xAB};
    std::copy(magic, magic + 4, good.begin() + 32);
    const std::string marker = "x#CANDASH-" + prefix + "app=mx5dash;hw=esp32-s3;ver=1.2.3;";
    std::copy(marker.begin(), marker.end(), good.begin() + 100);
    {
        FirmwareChecker c(kChipIdEsp32S3, prefix, "mx5dash", "esp32-s3");
        TEST_ASSERT_TRUE_MESSAGE(c.feed(good.data(), good.size()) && c.finish(), c.error().c_str());
    }
    for (Fuzz f("firmware file", 8000); f.next();) {
        Bytes b = good;
        if (f.round() < good.size()) b.resize(size_t(f.round()));
        else if (f.random.oneIn(20)) b = noise<Bytes>(f.random, 400);
        else if (f.random.oneIn(3)) b.insert(b.begin() + 40 + ptrdiff_t(f.random.below(200)), f.random.below(600), uint8_t(f.random.oneIn(2) ? '#' : 'a'));
        else damage(f.random, b);
        const uint8_t* const at = f.input(b);
        // In pieces of any size it comes to the same.
        FirmwareChecker whole(kChipIdEsp32S3, prefix, "mx5dash", "esp32-s3"), pieces(kChipIdEsp32S3, prefix, "mx5dash", "esp32-s3");
        const bool ok = whole.feed(at, b.size()) && whole.finish();
        bool same = true;
        for (size_t i = 0; i < b.size() && same;) {
            const size_t n = std::min(b.size() - i, 1 + f.random.below(60));
            same = pieces.feed(at + i, n);
            i += n;
        }
        f.check((same && pieces.finish()) == ok && pieces.error() == whole.error(), "another answer in pieces");
        f.check(ok || !whole.error().empty(), "refused without a word");
        FirmwareId id;
        parseFirmwareId(std::string(b.begin(), b.end()), id);
        isLittleFsStart(at, b.size());
        f.memory(4, 8192);
    }
}

void test_byte_reader() {
    for (Fuzz f("numbers in few bytes", 20000); f.next();) {
        Bytes b = noise<Bytes>(f.random, 24);
        if (f.random.oneIn(3)) std::fill(b.begin(), b.end(), uint8_t(0xFF));
        const uint8_t* const at = f.input(b);
        ByteReader r(at, b.size());
        while (r.ok() && r.left() > 0) {
            const size_t left = r.left();
            switch (f.random.below(6)) {
                case 0: r.u8(); break;
                case 1: r.u16(); break;
                case 2: r.u32(); break;
                case 3: r.number(); break;
                case 4: r.difference(); break;
                default: f.check(r.text(16).size() <= 16, "a longer text than it may be"); break;
            }
            f.check(r.left() < left, "does not get on");
        }
        // Every number comes back.
        const int64_t v = int64_t(f.random.next()) >> f.random.below(64);
        Bytes out;
        ByteWriter w(out);
        w.difference(v);
        w.number(uint64_t(v));
        ByteReader back(out.data(), out.size());
        f.check(back.difference() == v && back.number() == uint64_t(v) && back.ok() && back.left() == 0, "another number than was written");
    }
}
