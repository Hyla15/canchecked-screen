// Native tests for the logs: the file is byte for byte what the web page writes (test/fixtures/logs.json) and what is damaged
// is skipped, which logs stay and which files they need (log_index.h), the buffer between two tasks, what is logged
// (log_plan.h) and its settings in display.json, and the marks of alerts.

#include <ArduinoJson.h>
#include <unity.h>

#include <algorithm>
#include <cmath>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <dashcore/alerts.h>
#include <dashcore/byte_code.h>
#include <dashcore/layout.h>
#include <dashcore/log_format.h>
#include <dashcore/log_index.h>
#include <dashcore/log_plan.h>
#include <dashcore/profile.h>
#include <dashcore/screen_config.h>

#include "../support/repo_file.h"

using namespace dash;
using Kind = LogEntry::Kind;

namespace {

std::string hexOfBytes(const std::vector<uint8_t>& bytes) {
    static const char* const kDigits = "0123456789abcdef";
    std::string out;
    for (const uint8_t b : bytes) {
        out += kDigits[b >> 4];
        out += kDigits[b & 15];
    }
    return out;
}

LogHead headOf(JsonObjectConst o) {
    LogHead h;
    h.everyMs = o["everyMs"];
    h.profile = o["profile"].as<std::string>();
    for (JsonObjectConst v : o["values"].as<JsonArrayConst>()) {
        h.values.push_back(LogValue{v["key"].as<std::string>(), v["label"].as<std::string>(), v["unit"].as<std::string>(), v["decimals"].as<uint8_t>()});
    }
    return h;
}

void add(std::vector<uint8_t>& to, const std::vector<uint8_t>& more) { to.insert(to.end(), more.begin(), more.end()); }

// A log of one value that counts up, in blocks of ten samples.
std::vector<uint8_t> simpleLog(int blocks) {
    LogEncoder e;
    LogHead h;
    h.values = {LogValue{"rpm", "RPM", "rpm", 0}};
    e.head(h);
    std::vector<uint8_t> out;
    for (int i = 0; i < blocks * 10; ++i) {
        const float v = float(i);
        e.sample(1000 + uint32_t(i) * 100, &v);
        if (i % 10 == 9) add(out, e.take());
    }
    return out;
}

std::vector<uint32_t> idsOf(const std::vector<LogEntry>& entries) {
    std::vector<uint32_t> out;
    for (const LogEntry& e : entries) out.push_back(e.id);
    return out;
}

void expectIds(std::vector<uint32_t> expected, const std::vector<LogEntry>& entries, int line) {
    const std::vector<uint32_t> got = idsOf(entries);
    std::string text;
    for (const uint32_t id : got) text += std::to_string(id) + " ";
    UNITY_TEST_ASSERT(expected == got, line, ("got " + text).c_str());
}
#define EXPECT_IDS(entries, ...) expectIds({__VA_ARGS__}, entries, __LINE__)

LogIndex indexOf(const std::vector<std::pair<std::string, uint32_t>>& files) {
    LogIndex index;
    for (const auto& f : files) TEST_ASSERT_TRUE_MESSAGE(index.add(f.first, f.second), f.first.c_str());
    index.sort();
    return index;
}

constexpr uint32_t kMinute = 60 * 1000;

}  // namespace

void setUp() {}
void tearDown() {}

// ---- The file ------------------------------------------------------------------------------------------------------------------

void test_the_file_is_what_the_web_page_writes() {
    const std::string text = testsupport::readRepoFile("test/fixtures/logs.json");
    JsonDocument doc;
    TEST_ASSERT_FALSE(deserializeJson(doc, text));
    int files = 0;
    for (JsonObjectConst f : doc["files"].as<JsonArrayConst>()) {
        const char* const name = f["name"];
        LogEncoder e;
        std::vector<uint8_t> out;
        for (JsonObjectConst s : f["steps"].as<JsonArrayConst>()) {
            if (!s["head"].isNull()) {
                e.head(headOf(s["head"]));
            } else if (!s["mark"].isNull()) {
                LogMark m;
                m.ms = s["mark"]["ms"];
                m.kind = s["mark"]["kind"] == "alarm" ? LogMark::Kind::Alarm : s["mark"]["kind"] == "note" ? LogMark::Kind::Note : LogMark::Kind::Hand;
                m.text = s["mark"]["text"].as<std::string>();
                e.mark(m);
            } else if (!s["gap"].isNull()) {
                e.gap(s["gap"][0], s["gap"][1]);
            } else if (!s["take"].isNull()) {
                add(out, e.take());
            } else {
                std::vector<float> values;
                for (JsonVariantConst v : s["values"].as<JsonArrayConst>()) values.push_back(v.isNull() ? NAN : v.as<float>());
                e.sample(s["ms"].as<uint32_t>(), values.data());
            }
        }
        add(out, e.take());
        TEST_ASSERT_EQUAL_STRING_MESSAGE(f["blocks"].as<const char*>(), hexOfBytes(out).c_str(), name);
        JsonObjectConst i = f["info"];
        LogInfo info;
        info.id = i["id"];
        info.kind = i["kind"] == "saved" ? uint8_t(Kind::Saved) : uint8_t(Kind::Automatic);
        info.fromMs = i["from"];
        info.toMs = i["to"];
        info.firmware = i["firmware"].as<std::string>();
        TEST_ASSERT_EQUAL_STRING_MESSAGE(f["start"].as<const char*>(), hexOfBytes(logFileStart(info)).c_str(), name);
        ++files;
    }
    TEST_ASSERT_EQUAL(2, files);
}

// As on the board on 2026-12-23: the automatic log of the drive has made way, and a later start only knows the names.
void test_a_recorded_log_keeps_its_file_after_a_restart() {
    LogIndex index = indexOf({{"1-1-s-29237-64839.log", 0}, {"4-1-r-508885-523570.log", 0}, {"1-29237.seg", 60000}, {"5-5-a-1000-90000.log", 0}, {"5-1000.seg", 500}});
    TEST_ASSERT_TRUE(index.endOld(15 * kMinute).empty());
    TEST_ASSERT_EQUAL(60000, index.keptBytes());
    const size_t bytes = index.bytesOf(*index.find(4), 0, 15 * kMinute);
    TEST_ASSERT_TRUE(bytes > 1000 && bytes < 3000);
    index.remove(1);
    TEST_ASSERT_TRUE(index.unused(0, 15 * kMinute).empty());
    TEST_ASSERT_EQUAL(60000, index.keptBytes());
    index.remove(4);
    TEST_ASSERT_EQUAL(1, index.unused(0, 15 * kMinute).size());
}

// However small they are: every press on "Save" makes one.
void test_there_are_fifty_kept_logs_at_most() {
    LogIndex index = indexOf({{"1-0.seg", 1000}, {"1-1-a-0-90000.log", 0}});
    const auto save = [&] {
        LogEntry e;
        e.id = index.nextNumber();
        e.drive = 1;
        e.kind = e.id % 2 ? Kind::Saved : Kind::Recorded;
        e.toMs = 90000;
        index.entries().push_back(e);
        return e.id;
    };
    for (size_t i = 0; i < LogIndex::kMostKept; ++i) save();
    TEST_ASSERT_EQUAL(50, index.keptCount());
    TEST_ASSERT_FALSE(index.tooMuchKept(1000));
    TEST_ASSERT_TRUE(index.tooMuchKept(999));
    const uint32_t newest = save();
    TEST_ASSERT_TRUE(index.tooMuchKept(1000));
    // The oldest goes; not the automatic one, the one that is recorded now or the newest.
    TEST_ASSERT_EQUAL(2, index.oldestKept(0, newest)->id);
    TEST_ASSERT_EQUAL(3, index.oldestKept(2, newest)->id);
    TEST_ASSERT_EQUAL(4, index.oldestKept(2, 3)->id);
    index.remove(2);
    TEST_ASSERT_FALSE(index.tooMuchKept(1000));
    TEST_ASSERT_NOT_NULL(index.find(1));
}

void test_a_part_of_a_file_has_the_heads_that_belong_to_it() {
    LogEncoder e;
    LogHead h;
    std::vector<uint8_t> file;
    const float v[2] = {1, 2};
    const auto write = [&] {
        const std::vector<uint8_t> more = e.take();
        file.insert(file.end(), more.begin(), more.end());
    };
    for (const char* key : {"rpm", "clt", "afr"}) {
        h.values = {LogValue{key, key, "", 0}};
        e.head(h);
        const uint32_t from = key[0] == 'r' ? 0 : (key[0] == 'c' ? 10000 : 20000);
        for (int part = 0; part < 3; ++part) {
            e.sample(from + part * 1000, v);
            e.sample(from + part * 1000 + 100, v);
            write();
        }
    }
    const auto cut = [&](uint32_t from, uint32_t to, int& pieces) {
        std::vector<uint8_t> out;
        pieces = 0;
        TEST_ASSERT_TRUE(logPart(file.data(), file.size(), from, to, [&](const uint8_t* data, size_t size) {
            ++pieces;
            out.insert(out.end(), data, data + size);
            return true;
        }));
        std::string kinds;
        LogBlocks blocks(out.data(), out.size());
        for (LogBlocks::View b; blocks.next(b);) kinds += b.type == LogEncoder::Block::Head ? 'H' : 's';
        return kinds;
    };
    int pieces = 0;
    TEST_ASSERT_EQUAL_STRING("HsssHsssHsss", cut(0, 100000, pieces).c_str());
    TEST_ASSERT_EQUAL(1, pieces);
    TEST_ASSERT_EQUAL_STRING("Hsss", cut(0, 5000, pieces).c_str());         // no names of what came after it
    TEST_ASSERT_EQUAL_STRING("Hs", cut(12000, 15000, pieces).c_str());      // the head is from before
    TEST_ASSERT_EQUAL(2, pieces);
    TEST_ASSERT_EQUAL_STRING("HsHs", cut(12000, 20050, pieces).c_str());
    TEST_ASSERT_EQUAL_STRING("", cut(5000, 9000, pieces).c_str());
    TEST_ASSERT_EQUAL(0, pieces);
    TEST_ASSERT_FALSE(logPart(file.data(), file.size(), 0, 100000, [](const uint8_t*, size_t) { return false; }));
}

// The web page reads no text of more than 256 bytes, and a block holds 64 KB: names that are too long are cut, and the log stays whole.
void test_a_long_name_does_not_cost_the_log() {
    const std::string longest = std::string(255, 'x') + "é";
    for (const size_t more : {size_t(0), size_t(300), size_t(70000)}) {
        LogEncoder e;
        LogHead h;
        h.profile = longest + std::string(more, 'p');
        for (size_t i = 0; i < kMaxLogValues; ++i) h.values.push_back(LogValue{longest + std::string(more, 'k'), longest, longest + std::string(more, 'u'), 0});
        e.head(h);
        const std::vector<float> values(kMaxLogValues, 1.0f);
        e.sample(1000, values.data());
        LogMark m;
        m.text = longest + std::string(more, 'm');
        e.mark(m);
        LogInfo info;
        info.firmware = longest + std::string(more, 'f');
        std::vector<uint8_t> out = logFileStart(info);
        add(out, e.take());
        LogBlocks blocks(out.data() + 8, out.size() - 8);
        std::string kinds;
        for (LogBlocks::View b; blocks.next(b);) {
            kinds += std::to_string(int(b.type));
            if (b.type != LogEncoder::Block::Head) continue;
            ByteReader r(b.payload, b.length);
            r.u8();
            r.u16();
            TEST_ASSERT_EQUAL_STRING(std::string(255, 'x').c_str(), r.text(b.length).c_str());
        }
        TEST_ASSERT_EQUAL_STRING("0132", kinds.c_str());
    }
}

void test_blocks_after_a_damaged_part_are_found_again() {
    const std::vector<uint8_t> whole = simpleLog(6);
    const auto spans = [](const std::vector<uint8_t>& bytes) {
        std::vector<uint32_t> out;
        LogBlocks blocks(bytes.data(), bytes.size());
        LogBlocks::View b;
        for (uint32_t from = 0, to = 0; blocks.next(b);) {
            if (logBlockSpan(b, from, to)) out.push_back(from);
        }
        return out;
    };
    TEST_ASSERT_EQUAL(6, spans(whole).size());
    std::mt19937 random(7);
    for (int i = 0; i < 300; ++i) {
        std::vector<uint8_t> bytes = whole;
        const size_t at = random() % bytes.size();
        bytes[at] ^= uint8_t(1 + random() % 255);
        // One byte is in one block, and that may be the head.
        TEST_ASSERT_TRUE(spans(bytes).size() >= 5);
        bytes.resize(random() % bytes.size());  // and the end was never written
        const std::vector<uint32_t> left = spans(bytes);
        TEST_ASSERT_TRUE(std::is_sorted(left.begin(), left.end()));
    }
    // Rubbish has no blocks, and nothing is read past its end.
    for (int i = 0; i < 300; ++i) {
        std::vector<uint8_t> bytes(random() % 400);
        for (uint8_t& b : bytes) b = random() % 3 == 0 ? (random() % 2 ? 'L' : 'G') : uint8_t(random());
        spans(bytes);
    }
}

void test_a_block_says_what_time_it_is_about() {
    LogEncoder e;
    LogHead h;
    h.values = {LogValue{"rpm", "RPM", "rpm", 0}};
    e.head(h);
    const float v = 1;
    e.sample(5000, &v);
    e.sample(5100, &v);
    e.sample(5450, &v);
    e.mark(LogMark{5200, LogMark::Kind::Hand, ""});
    e.gap(6000, 9000);
    const std::vector<uint8_t> bytes = e.take();
    LogBlocks blocks(bytes.data(), bytes.size());
    LogBlocks::View b;
    uint32_t from = 0, to = 0;
    TEST_ASSERT_TRUE(blocks.next(b));
    TEST_ASSERT_TRUE(b.type == LogEncoder::Block::Head);
    TEST_ASSERT_FALSE(logBlockSpan(b, from, to));
    TEST_ASSERT_TRUE(blocks.next(b) && logBlockSpan(b, from, to));
    TEST_ASSERT_EQUAL(5200, from);
    TEST_ASSERT_EQUAL(5200, to);
    TEST_ASSERT_TRUE(blocks.next(b) && logBlockSpan(b, from, to));
    TEST_ASSERT_EQUAL(6000, from);
    TEST_ASSERT_EQUAL(9000, to);
    TEST_ASSERT_TRUE(blocks.next(b) && logBlockSpan(b, from, to));
    TEST_ASSERT_EQUAL(5000, from);
    TEST_ASSERT_EQUAL(5450, to);
    TEST_ASSERT_FALSE(blocks.next(b));
}

void test_a_log_is_small() {
    // 16 values, 10 a second, for a minute: engine values that move, and some that hardly do.
    LogEncoder e;
    LogHead h;
    for (int i = 0; i < 16; ++i) h.values.push_back(LogValue{"768:S" + std::to_string(i), "Value " + std::to_string(i), "kPa", uint8_t(i % 3)});
    e.head(h);
    std::mt19937 random(3);
    size_t bytes = 0;
    float v[16];
    for (int t = 0; t < 600; ++t) {
        for (int i = 0; i < 16; ++i) v[i] = float(100 * (i + 1) + (i < 8 ? 40 * std::sin(t * 0.05 + i) + double(random() % 100) / 50 : t / 200));
        e.sample(uint32_t(t) * 100, v);
        if (t % 40 == 39) bytes += e.take().size();
    }
    TEST_ASSERT_TRUE_MESSAGE(bytes < 60 * 250, std::to_string(bytes / 60).c_str());
}

void test_as_many_decimals_as_the_signal_has() {
    TEST_ASSERT_EQUAL(0, logDecimals(0, 1));
    TEST_ASSERT_EQUAL(1, logDecimals(0, 0.1));
    TEST_ASSERT_EQUAL(1, logDecimals(0, 0.25));
    TEST_ASSERT_EQUAL(2, logDecimals(0, 0.01));
    TEST_ASSERT_EQUAL(2, logDecimals(0, 0.0001));  // at most two more than show
    TEST_ASSERT_EQUAL(1, logDecimals(1, 0));
    TEST_ASSERT_EQUAL(2, logDecimals(2, 5));
}

// ---- Which logs there are ----------------------------------------------------------------------------------------------------

void test_names_and_back() {
    LogEntry e;
    e.id = 13;
    e.drive = 12;
    e.kind = Kind::Recorded;
    e.fromMs = 60000;
    e.toMs = 720000;
    TEST_ASSERT_EQUAL_STRING("13-12-r-60000-720000.log", logName(e).c_str());
    TEST_ASSERT_EQUAL_STRING("12-60000.seg", logName(LogSegment{12, 60000, 5}).c_str());
    TEST_ASSERT_EQUAL_STRING("4294967295.last", logLastName(UINT32_MAX).c_str());
    LogIndex index = indexOf({{"13-12-r-60000-720000.log", 0}, {"12-60000.seg", 500}, {"12-0.seg", 400}, {"20.last", 0}});
    TEST_ASSERT_EQUAL(1, index.entries().size());
    TEST_ASSERT_EQUAL_STRING("13-12-r-60000-720000.log", logName(index.entries()[0]).c_str());
    TEST_ASSERT_EQUAL(0, index.segments()[0].fromMs);
    TEST_ASSERT_EQUAL(400, index.segments()[0].bytes);
    TEST_ASSERT_NOT_NULL(index.findDrive(12));
    TEST_ASSERT_EQUAL(20, index.last());
    TEST_ASSERT_EQUAL(21, index.nextNumber());
    LogIndex none;
    for (const char* name : {"", ".seg", "12.seg", "a-1.seg", "12-.seg", "12-1-2.seg", "0-1.seg", "4294967296-1.seg", "-12-1.seg", "13-12-x-0-0.log",
                             "13-12-r-0.log", "13-12-r-0-0-0.log", "13-0-r-0-0.log", "12-60000.seg.tmp", "1.txt", "12- 5.seg", "99999999999999999999-1.seg"}) {
        TEST_ASSERT_FALSE_MESSAGE(none.add(name, 0), name);
    }
    TEST_ASSERT_EQUAL(0, none.last());
}

void test_the_last_three_drives_stay() {
    LogIndex index = indexOf({{"1-1-a-0-600000.log", 0}, {"1-0.seg", 100}, {"2-2-a-0-600000.log", 0}, {"2-0.seg", 100}, {"3-3-a-0-600000.log", 0}, {"3-0.seg", 100}});
    TEST_ASSERT_EQUAL(0, index.dropOld(0).size());
    // A fourth one begins. It costs nothing before it has lasted a minute.
    const uint32_t now = index.nextNumber();
    index.entries().push_back(LogEntry{now, now, Kind::Automatic, 0, 0});
    index.segments().push_back(LogSegment{now, 0, 10});
    index.sort();
    index.drive(now).endMs = kMinute - 1;
    TEST_ASSERT_EQUAL(0, index.dropOld(now).size());
    TEST_ASSERT_EQUAL(0, index.unused(now, 15 * kMinute).size());
    index.drive(now).endMs = kMinute;
    EXPECT_IDS(index.dropOld(now), 1);
    EXPECT_IDS(index.entries(), 2, 3, 4);
    TEST_ASSERT_EQUAL(1, index.unused(now, 15 * kMinute).size());
    TEST_ASSERT_EQUAL(1, index.unused(now, 15 * kMinute)[0].drive);
}

void test_a_short_drive_goes_and_costs_no_other() {
    // The ignition off and on again for the Wi-Fi, three times.
    LogIndex index = indexOf({{"1-1-a-0-600000.log", 0}, {"1-0.seg", 100}, {"2-2-a-0-600000.log", 0}, {"2-0.seg", 100}, {"3-3-a-0-600000.log", 0}, {"3-0.seg", 100},
                              {"4-4-a-2000-61999.log", 0}, {"4-2000.seg", 9}, {"5-5-a-2000-2001.log", 0}, {"5-2000.seg", 9}, {"6-6-a-0-1.log", 0}});
    std::vector<LogEntry> gone = index.dropOld(0);
    std::reverse(gone.begin(), gone.end());
    EXPECT_IDS(gone, 4, 5, 6);
    EXPECT_IDS(index.entries(), 1, 2, 3);
    TEST_ASSERT_EQUAL(2, index.unused(0, 15 * kMinute).size());
    TEST_ASSERT_EQUAL(7, index.nextNumber());  // a number is never given twice
}

void test_a_log_without_an_end_gets_that_of_its_drive() {
    LogIndex index = indexOf({{"4-4-a-3000-0.log", 0}, {"5-4-r-1200000-0.log", 0}, {"4-240000.seg", 1}, {"4-600000.seg", 1}, {"4-1200000.seg", 1}});
    index.drive(4).endMs = 1500000;
    const auto changes = index.endOld(15 * kMinute);
    TEST_ASSERT_EQUAL(2, changes.size());
    TEST_ASSERT_EQUAL_STRING("4-4-a-3000-0.log", logName(changes[0].first).c_str());
    TEST_ASSERT_EQUAL_STRING("4-4-a-600000-1500000.log", logName(changes[0].second).c_str());
    TEST_ASSERT_EQUAL_STRING("5-4-r-1200000-1500000.log", logName(index.entries()[1]).c_str());
    TEST_ASSERT_EQUAL(1, index.unused(0, 15 * kMinute).size());
    TEST_ASSERT_EQUAL(240000, index.unused(0, 15 * kMinute)[0].fromMs);
    TEST_ASSERT_EQUAL(0, index.endOld(15 * kMinute).size());
    // Nothing of it was ever written.
    LogIndex empty = indexOf({{"9-9-a-3000-0.log", 0}});
    empty.endOld(15 * kMinute);
    EXPECT_IDS(empty.dropOld(0), 9);
}

void test_the_last_minutes_move_along() {
    LogIndex index;
    index.entries().push_back(LogEntry{1, 1, Kind::Automatic, 0, 0});
    index.drive(1);
    std::set<uint32_t> files;
    for (uint32_t ms = 0; ms <= 60 * kMinute; ms += kMinute) {
        if (ms % (3 * kMinute) == 0) index.segments().push_back(LogSegment{1, ms, 1000});
        index.drive(1).endMs = ms;
        for (const LogSegment& s : index.unused(1, 15 * kMinute)) {
            auto& all = index.segments();
            all.erase(std::remove_if(all.begin(), all.end(), [&](const LogSegment& o) { return o.fromMs == s.fromMs; }), all.end());
        }
        uint32_t from = 0, to = 0;
        index.span(index.entries()[0], 1, 15 * kMinute, from, to);
        TEST_ASSERT_EQUAL(ms, to);
        TEST_ASSERT_EQUAL(ms > 15 * kMinute ? ms - 15 * kMinute : 0, from);
        TEST_ASSERT_TRUE(index.segments().front().fromMs <= from);   // all of it is there
        TEST_ASSERT_TRUE(index.segments().size() <= 7);              // and little more
    }
}

// The dashboard has power for 49.7 days without a stop, and millis() begins at 0 again. src/app/logs.cpp ends the drive there
// (logTimeBeganAgain) and begins another; without that the file that is written counts as one that nobody needs, and is taken
// away while it is open.
void test_the_clock_begins_again_in_the_middle_of_a_drive() {
    LogIndex index;
    uint32_t now = 0xFFFFFFFFu - 60 * kMinute, last = 0, drive = 0, writes = 0;
    const auto begin = [&](uint32_t from) {
        drive = index.nextNumber();
        index.drive(drive).endMs = from;
        index.entries().push_back(LogEntry{drive, drive, Kind::Automatic, from, 0});
        index.sort();
    };
    begin(now);
    for (int minute = 0; minute < 120; ++minute, now += kMinute) {
        if (logTimeBeganAgain(last, now)) {
            for (const auto& change : index.endOld(15 * kMinute)) {
                TEST_ASSERT_TRUE(change.second.toMs == last && change.second.fromMs == last - 15 * kMinute);
            }
            begin(now);
        }
        last = now;
        index.segments().push_back(LogSegment{drive, now, 1000});
        index.sort();
        ++writes;
        index.drive(drive).endMs = std::max(index.drive(drive).endMs, now);
        for (const LogSegment& s : index.unused(drive, 15 * kMinute)) {
            TEST_ASSERT_FALSE_MESSAGE(s.drive == drive && s.fromMs == now, "the file that is being written");
            auto& all = index.segments();
            all.erase(std::remove_if(all.begin(), all.end(), [&](const LogSegment& o) { return o.drive == s.drive && o.fromMs == s.fromMs; }), all.end());
        }
    }
    TEST_ASSERT_EQUAL(120, writes);
    TEST_ASSERT_EQUAL(2, index.entries().size());
    for (const LogEntry& e : index.entries()) {
        uint32_t from = 0, to = 0;
        index.span(e, drive, 15 * kMinute, from, to);
        TEST_ASSERT_EQUAL(15 * kMinute, to - from);
        const auto files = std::count_if(index.segments().begin(), index.segments().end(), [&](const LogSegment& s) { return s.drive == e.drive; });
        TEST_ASSERT_TRUE(files >= 15 && files <= 18);
    }
}

void test_the_last_file_of_every_open_drive() {
    LogIndex index;
    index.entries().push_back(LogEntry{1, 1, Kind::Saved, 0, 5000});
    index.entries().push_back(LogEntry{2, 2, Kind::Automatic, 0, 0});
    index.entries().push_back(LogEntry{3, 3, Kind::Recorded, 0, 0});
    for (const auto& s : {LogSegment{1, 0, 9}, LogSegment{2, 0, 9}, LogSegment{2, 700, 9}, LogSegment{3, 100, 9}}) index.segments().push_back(s);
    index.sort();
    const auto last = index.lastOfOpenDrives();
    TEST_ASSERT_EQUAL(2, last.size());
    TEST_ASSERT_TRUE(last[0]->drive == 2 && last[0]->fromMs == 700 && last[1]->drive == 3 && last[1]->fromMs == 100);
}

void test_files_are_shared_and_count_once() {
    LogIndex index = indexOf({{"1-1-a-0-0.log", 0}, {"2-1-r-0-250000.log", 0}, {"3-1-s-150000-300000.log", 0},
                              {"1-0.seg", 1000}, {"1-100000.seg", 1000}, {"1-200000.seg", 1000}, {"1-300000.seg", 1000}, {"1-400000.seg", 50}});
    index.drive(1).endMs = 420000;
    TEST_ASSERT_EQUAL(4050, index.allBytes());
    // Its own part of them: from 0 to 250 s, and from 150 to 300 s.
    TEST_ASSERT_EQUAL(2500, index.bytesOf(*index.find(2), 1, 15 * kMinute));
    TEST_ASSERT_EQUAL(1500, index.bytesOf(*index.find(3), 1, 15 * kMinute));
    TEST_ASSERT_EQUAL(4000, index.keptBytes());
    // The oldest one goes: what the other one needs stays.
    TEST_ASSERT_EQUAL(2, index.oldestKept(0)->id);
    TEST_ASSERT_EQUAL(3, index.oldestKept(2)->id);
    index.remove(2);
    index.remove(1);
    const std::vector<LogSegment> unused = index.unused(1, 15 * kMinute);
    TEST_ASSERT_EQUAL(1, unused.size());  // the last one of the drive of now is still written
    TEST_ASSERT_EQUAL(0, unused[0].fromMs);
    TEST_ASSERT_EQUAL(2, index.unused(0, 15 * kMinute).size());
}

// What making way can give at most: when that is not enough, no log has to go for nothing.
void test_how_much_the_logs_can_give() {
    LogIndex index = indexOf({{"1-1-a-0-90000.log", 0}, {"1-0.seg", 1000},                                    // automatic, of an older drive
                              {"2-2-r-0-90000.log", 0}, {"2-0.seg", 200},                                     // recorded
                              {"3-3-a-0-0.log", 0}, {"4-3-s-0-50000.log", 0}, {"3-0.seg", 30}, {"3-60000.seg", 4}, {"3-120000.seg", 5}});  // of now
    index.drive(3).endMs = 150000;
    TEST_ASSERT_EQUAL(1004, index.bytesToGive(3, false));  // not what was recorded or saved, nor the file that is written now
    TEST_ASSERT_EQUAL(1234, index.bytesToGive(3, true));
    TEST_ASSERT_EQUAL(1239, index.bytesToGive(0, true));   // nothing is written now: all of it
    TEST_ASSERT_EQUAL(0, LogIndex().bytesToGive(1, true));
}

void test_a_recording_that_goes_on_keeps_its_files() {
    LogIndex index = indexOf({{"2-1-r-150000-0.log", 0}, {"1-0.seg", 1}, {"1-100000.seg", 1}, {"1-200000.seg", 1}, {"1-9000000.seg", 1}});
    index.drive(1).endMs = 9000000;
    const std::vector<LogSegment> unused = index.unused(1, 5 * kMinute);
    TEST_ASSERT_EQUAL(1, unused.size());
    TEST_ASSERT_EQUAL(0, unused[0].fromMs);
    TEST_ASSERT_TRUE(index.oldestKept(2) == nullptr);
    TEST_ASSERT_TRUE(index.oldestAutomatic(1) == nullptr);
}

void test_what_is_left_of_a_drive_without_files_goes() {
    LogIndex index = indexOf({{"1-1-a-0-90000.log", 0}, {"1-0.seg", 1}, {"2-2-a-0-90000.log", 0}});
    index.drive(3);
    // Their files are still in the folder: whoever asks has to remove those.
    const std::vector<LogEntry> gone = index.dropEmptyDrives(3);
    EXPECT_IDS(gone, 2);
    EXPECT_IDS(index.entries(), 1);
    TEST_ASSERT_NOT_NULL(index.findDrive(1));
    TEST_ASSERT_TRUE(index.findDrive(2) == nullptr);
    TEST_ASSERT_NOT_NULL(index.findDrive(3));
}

// ---- The buffer ----------------------------------------------------------------------------------------------------------------

void test_a_full_buffer_says_what_it_missed() {
    LogSample store[4];
    LogRing ring(store, 4);
    LogSample s;
    s.plan = 1;
    const auto put = [&](uint32_t ms) {
        s.ms = ms;
        return ring.put(s);
    };
    TEST_ASSERT_NULL(ring.front());
    for (uint32_t ms = 100; ms <= 400; ms += 100) TEST_ASSERT_TRUE(put(ms));
    TEST_ASSERT_FALSE(put(500));
    TEST_ASSERT_FALSE(put(600));
    ring.pop();
    TEST_ASSERT_FALSE(put(700));  // the gap needs a place too
    ring.pop();
    TEST_ASSERT_TRUE(put(800));
    ring.pop();
    ring.pop();
    TEST_ASSERT_EQUAL(0, ring.front()->plan);
    TEST_ASSERT_EQUAL(400, ring.front()->ms);
    TEST_ASSERT_EQUAL(800, ring.front()->toMs);
    ring.pop();
    TEST_ASSERT_EQUAL(1, ring.front()->plan);
    TEST_ASSERT_EQUAL(800, ring.front()->ms);
    ring.pop();
    TEST_ASSERT_NULL(ring.front());
    TEST_ASSERT_EQUAL(0, ring.size());
}

void test_two_threads_lose_nothing_unsaid() {
    std::vector<LogSample> store(16);
    LogRing ring(store.data(), 16);
    constexpr uint32_t kLast = 200000;
    std::thread writer([&] {
        LogSample s;
        s.plan = 1;
        for (uint32_t ms = 1; ms <= kLast; ++ms) {
            s.ms = ms;
            for (float& v : s.values) v = float(ms);
            // The last one always gets there.
            while (!ring.put(s) && ms == kLast) std::this_thread::yield();
        }
    });
    uint32_t last = 0;
    bool right = true;
    while (last < kLast) {
        const LogSample* const s = ring.front();
        if (s == nullptr) {
            std::this_thread::yield();
            continue;
        }
        if (s->plan == 0) {
            // The last one is offered again, so between it and the one before nothing has to be missing.
            right = right && s->ms == last && (s->toMs > s->ms + 1 || s->toMs == kLast);
            last = s->toMs - 1;
        } else {
            right = right && s->ms == last + 1 && s->values[0] == float(s->ms) && s->values[kMaxLogValues - 1] == float(s->ms);
            last = s->ms;
        }
        ring.pop();
    }
    writer.join();
    TEST_ASSERT_TRUE(right);
}

// ---- What is logged ------------------------------------------------------------------------------------------------------------

namespace {

ScreenConfig parsed(const std::string& json, std::vector<std::string>& warnings) {
    ScreenConfig cfg;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parseScreenConfig(json.data(), json.size(), cfg, warnings, err), err.c_str());
    return cfg;
}

// The built-in ME442 profile with what the screen asks for.
ProfileRuntime runtimeOf(const ScreenConfig& screen) {
    ProfileRuntime out;
    std::string err;
    std::vector<std::string> warnings;
    ProfileMapping mapping;
    const std::string mappingText = testsupport::readRepoFile("profiles/me442/mapping.json");
    TEST_ASSERT_TRUE(parseMapping(mappingText.data(), mappingText.size(), mapping, warnings, err));
    const std::string signals = testsupport::readRepoFile("profiles/me442/signals.json");
    MemorySource source(signals.data(), signals.size());
    TEST_ASSERT_TRUE_MESSAGE(buildRuntime(mapping, source, screen.sources(), 64, out, err), err.c_str());
    addOwnValues(out.catalog, screen.differences, warnings);
    out.meta.name = "ME442";
    return out;
}

std::string keysOf(const LogPlan& p) {
    std::string out;
    for (const LogValue& v : p.head.values) out += v.key + " ";
    return out;
}

}  // namespace

void test_the_settings_and_what_they_are_without() {
    std::vector<std::string> warnings;
    const ScreenConfig standard = parsed("{\"schema\":1}", warnings);
    TEST_ASSERT_TRUE(standard.log == LogConfig{});
    TEST_ASSERT_TRUE(standard.log.automatic);
    TEST_ASSERT_EQUAL(15, standard.log.minutes);
    TEST_ASSERT_EQUAL(10, standard.log.rate);
    TEST_ASSERT_TRUE(standard.log.maxBytes() == 4u * 1024 * 1024);
    TEST_ASSERT_TRUE(serializeScreenConfig(standard).find("\"log\"") == std::string::npos);  // a file of before stays as it was
    const ScreenConfig other = parsed("{\"schema\":1,\"differences\":[{\"id\":1,\"a\":\"clt\",\"b\":\"oil_temp\"}],\"log\":{\"auto\":false,\"minutes\":30,\"rate\":20,\"maxMB\":2,"
                                      "\"touch\":false,\"values\":[\"rpm\",\"g_lat\",\"diff1\",\"768:RPM\",\"rpm\"]}}", warnings);
    TEST_ASSERT_EQUAL(0, warnings.size());
    TEST_ASSERT_FALSE(other.log.automatic || other.log.touch);
    TEST_ASSERT_EQUAL(4, other.log.values.size());
    const std::string text = serializeScreenConfig(other);
    TEST_ASSERT_TRUE(parsed(text, warnings).log == other.log);
    // A signal that is only logged gets a place in the value table too.
    const std::vector<ValueSource> sources = other.sources();
    TEST_ASSERT_TRUE(std::any_of(sources.begin(), sources.end(), [](const ValueSource& s) { return s.key() == "768:RPM"; }));
}

void test_settings_that_make_no_sense() {
    std::vector<std::string> warnings;
    std::string many;
    for (int i = 0; i < 30; ++i) many += (i ? ",\"768:S" : "\"768:S") + std::to_string(i) + "\"";
    const LogConfig log = parsed("{\"schema\":1,\"log\":{\"minutes\":7,\"rate\":0,\"maxMB\":99,\"values\":[\"nonsense\",5," + many + "]}}", warnings).log;
    TEST_ASSERT_EQUAL(15, log.minutes);
    TEST_ASSERT_EQUAL(1, log.rate);
    TEST_ASSERT_EQUAL(LogConfig::kMostMB, log.maxMB);
    TEST_ASSERT_EQUAL(kMaxLogValues, log.values.size());
    TEST_ASSERT_EQUAL(6, warnings.size());
    for (const char* wrong : {"5", "[]", "null", "{\"rate\":\"x\",\"minutes\":{},\"values\":{}}"}) {
        const LogConfig c = parsed(std::string("{\"schema\":1,\"log\":") + wrong + "}", warnings).log;
        TEST_ASSERT_TRUE_MESSAGE(c == LogConfig{}, wrong);
    }
}

void test_the_plan_has_the_value_list_or_what_was_chosen() {
    std::vector<std::string> warnings;
    ScreenConfig screen = parsed("{\"schema\":1,\"values\":[{\"key\":\"rpm\",\"label\":\"Revs\"},{\"key\":\"clt\",\"enabled\":false},{\"key\":\"afr\"},{\"key\":\"diff3\"}]}", warnings);
    ProfileRuntime rt = runtimeOf(screen);
    LogPlan plan = planLog(screen, rt);
    TEST_ASSERT_EQUAL_STRING("rpm afr ", keysOf(plan).c_str());  // not what is off, nor a difference that is not there
    TEST_ASSERT_EQUAL_STRING("Revs", plan.head.values[0].label.c_str());
    TEST_ASSERT_EQUAL_STRING("ME442", plan.head.profile.c_str());
    TEST_ASSERT_EQUAL(100, plan.head.everyMs);
    TEST_ASSERT_EQUAL(rt.catalog.findKey("afr"), plan.slots[1]);
    screen = parsed("{\"schema\":1,\"differences\":[{\"id\":1,\"a\":\"clt\",\"b\":\"iat\"}],\"units\":{\"temperature\":\"f\"},"
                    "\"log\":{\"rate\":20,\"values\":[\"diff1\",\"g_total\",\"clt\",\"999:None\"]}}", warnings);
    rt = runtimeOf(screen);
    plan = planLog(screen, rt);
    TEST_ASSERT_EQUAL_STRING("diff1 g_total clt ", keysOf(plan).c_str());
    TEST_ASSERT_EQUAL_STRING("\xC2\xB0""C", plan.head.values[2].unit.c_str());  // its own unit, whatever it shows in
    TEST_ASSERT_EQUAL(50, plan.head.everyMs);
    TEST_ASSERT_EQUAL(2, plan.head.values[1].decimals);
}

// ---- Marks of alerts -----------------------------------------------------------------------------------------------------------

void test_an_alert_that_begins_is_noted_once() {
    ScreenConfig screen = defaultScreenConfig();
    screen.values.resize(1);
    screen.values[0].key = "clt";
    AlertRule rule;
    rule.limit = 105;
    AlertRule text = rule;
    text.limit = 110;
    text.text = "TOO HOT";
    text.otherPages = false;  // it does not show here, but it does begin
    screen.values[0].alerts = {rule, text};
    ProfileRuntime rt = runtimeOf(screen);
    ValueTable table(64);
    AlertEvaluator alerts;
    alerts.configure(screen.values, rt.catalog);
    const int slot = rt.catalog.findKey("clt");
    const auto at = [&](float v, uint32_t ms) {
        table.set(size_t(slot), v, ms);
        alerts.update(table, ms, 500);
        return alerts.began().size();
    };
    AssignedValue a;
    a.slot = slot;
    a.screenValue = 0;
    screen.units.temperature = ShownUnit::DegF;
    const ValueDisplay d = displayFor(a, screen, rt.catalog);
    TEST_ASSERT_EQUAL(0, at(90, 1000));
    TEST_ASSERT_EQUAL(1, at(106, 1100));
    TEST_ASSERT_EQUAL(0, alerts.began()[0].index);
    TEST_ASSERT_EQUAL_STRING("CLT > 221 \xC2\xB0""F", alertName(*alerts.began()[0].rule, d).c_str());
    TEST_ASSERT_EQUAL(0, at(107, 1200));
    TEST_ASSERT_EQUAL(1, at(111, 1300));
    TEST_ASSERT_EQUAL_STRING("CLT: TOO HOT", alertName(*alerts.began()[0].rule, d).c_str());
    TEST_ASSERT_EQUAL(0, at(90, 1400));
    TEST_ASSERT_EQUAL(0, at(112, 1500));  // it was still held
    TEST_ASSERT_EQUAL(0, at(90, 3000));
    TEST_ASSERT_EQUAL(2, at(112, 5000));
    AlertRule bit;
    bit.when = AlertWhen::Bit;
    bit.bit = 3;
    TEST_ASSERT_EQUAL_STRING("CLT bit 3", alertName(bit, d).c_str());
    alerts.configure(screen.values, rt.catalog);
    TEST_ASSERT_EQUAL(0, alerts.began().size());
}

void test_the_sign_lies_inside_the_screen_below_the_status_line() {
    const Viewport vp(466, 466, true);
    const Rect r = recordSignRect(vp);
    const Rect strip = alertStripRect(vp);
    TEST_ASSERT_TRUE(r.w == r.h && r.w >= 16 && r.w <= 24);
    TEST_ASSERT_TRUE(r.y > strip.y + strip.h);
    // Its corners are on the round screen, with room for a ring of shift lights.
    const double dx = std::fabs(r.x + r.w / 2.0 - 233) + r.w / 2.0, dy = r.y + r.h - 233;
    TEST_ASSERT_TRUE(std::sqrt(dx * dx + dy * dy) < 233 - 12);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_the_file_is_what_the_web_page_writes);
    RUN_TEST(test_a_long_name_does_not_cost_the_log);
    RUN_TEST(test_blocks_after_a_damaged_part_are_found_again);
    RUN_TEST(test_a_block_says_what_time_it_is_about);
    RUN_TEST(test_a_log_is_small);
    RUN_TEST(test_as_many_decimals_as_the_signal_has);
    RUN_TEST(test_names_and_back);
    RUN_TEST(test_the_last_three_drives_stay);
    RUN_TEST(test_a_short_drive_goes_and_costs_no_other);
    RUN_TEST(test_a_log_without_an_end_gets_that_of_its_drive);
    RUN_TEST(test_the_last_minutes_move_along);
    RUN_TEST(test_the_clock_begins_again_in_the_middle_of_a_drive);
    RUN_TEST(test_the_last_file_of_every_open_drive);
    RUN_TEST(test_files_are_shared_and_count_once);
    RUN_TEST(test_how_much_the_logs_can_give);
    RUN_TEST(test_a_recording_that_goes_on_keeps_its_files);
    RUN_TEST(test_what_is_left_of_a_drive_without_files_goes);
    RUN_TEST(test_a_full_buffer_says_what_it_missed);
    RUN_TEST(test_two_threads_lose_nothing_unsaid);
    RUN_TEST(test_a_recorded_log_keeps_its_file_after_a_restart);
    RUN_TEST(test_there_are_fifty_kept_logs_at_most);
    RUN_TEST(test_a_part_of_a_file_has_the_heads_that_belong_to_it);
    RUN_TEST(test_the_settings_and_what_they_are_without);
    RUN_TEST(test_settings_that_make_no_sense);
    RUN_TEST(test_the_plan_has_the_value_list_or_what_was_chosen);
    RUN_TEST(test_an_alert_that_begins_is_noted_once);
    RUN_TEST(test_the_sign_lies_inside_the_screen_below_the_status_line);
    return UNITY_END();
}
