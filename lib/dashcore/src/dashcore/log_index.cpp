#include "log_index.h"

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

namespace dash {
namespace {

constexpr char kKinds[] = {'a', 'r', 's'};

// "12-60000" in numbers, all of it; false for anything else. A letter stands for one of kKinds.
bool readNumbers(const std::string& s, uint64_t* out, size_t count, size_t letterAt = SIZE_MAX) {
    const char* p = s.c_str();
    for (size_t i = 0; i < count; ++i) {
        if (i > 0 && *p++ != '-') return false;
        if (i == letterAt) {
            const char* kind = *p ? std::find(std::begin(kKinds), std::end(kKinds), *p) : std::end(kKinds);
            if (kind == std::end(kKinds)) return false;
            out[i] = uint64_t(kind - std::begin(kKinds));
            ++p;
            continue;
        }
        if (*p < '0' || *p > '9' || std::strspn(p, "0123456789") > 15) return false;
        char* end = nullptr;
        out[i] = std::strtoull(p, &end, 10);
        p = end;
    }
    return *p == 0;
}

template <typename... Args>
std::string format(const char* how, Args... args) {
    char text[80];
    std::snprintf(text, sizeof text, how, args...);
    return text;
}

}  // namespace

std::string logName(const LogEntry& e) {
    return format("%" PRIu32 "-%" PRIu32 "-%c-%" PRIu32 "-%" PRIu32 ".log", e.id, e.drive, kKinds[size_t(e.kind)], e.fromMs, e.toMs);
}
std::string logName(const LogSegment& s) { return format("%" PRIu32 "-%" PRIu32 ".seg", s.drive, s.fromMs); }
std::string logLastName(uint32_t number) { return format("%" PRIu32 ".last", number); }

bool LogIndex::add(const std::string& name, uint32_t bytes) {
    const size_t dot = name.rfind('.');
    if (dot == std::string::npos) return false;
    const std::string stem = name.substr(0, dot), type = name.substr(dot + 1);
    uint64_t n[5];
    const auto small = [](uint64_t v) { return v <= UINT32_MAX; };
    if (type == "seg") {
        if (!readNumbers(stem, n, 2) || !small(n[0]) || !small(n[1]) || n[0] == 0) return false;
        segments_.push_back(LogSegment{uint32_t(n[0]), uint32_t(n[1]), bytes});
        drive(uint32_t(n[0]));
        last_ = std::max(last_, uint32_t(n[0]));
    } else if (type == "log") {
        if (!readNumbers(stem, n, 5, 2) || !small(n[0]) || !small(n[1]) || !small(n[3]) || !small(n[4]) || n[0] == 0 || n[1] == 0) return false;
        LogEntry e;
        e.id = uint32_t(n[0]);
        e.drive = uint32_t(n[1]);
        e.kind = LogEntry::Kind(n[2]);
        e.fromMs = uint32_t(n[3]);
        e.toMs = uint32_t(n[4]);
        entries_.push_back(e);
        drive(e.drive);
        last_ = std::max({last_, e.id, e.drive});
    } else if (type == "last") {
        if (!readNumbers(stem, n, 1) || !small(n[0])) return false;
        last_ = std::max(last_, uint32_t(n[0]));
        lastNoted = std::max(lastNoted, uint32_t(n[0]));
    } else {
        return false;
    }
    return true;
}

void LogIndex::clear() {
    entries_.clear();
    segments_.clear();
    drives_.clear();
    last_ = lastNoted = 0;
}

void LogIndex::sort() {
    std::sort(segments_.begin(), segments_.end(), [](const LogSegment& a, const LogSegment& b) { return a.drive != b.drive ? a.drive < b.drive : a.fromMs < b.fromMs; });
    std::sort(entries_.begin(), entries_.end(), [](const LogEntry& a, const LogEntry& b) { return a.id < b.id; });
    std::sort(drives_.begin(), drives_.end(), [](const Drive& a, const Drive& b) { return a.id < b.id; });
}

LogIndex::Drive& LogIndex::drive(uint32_t id) {
    const auto it = std::find_if(drives_.begin(), drives_.end(), [&](const Drive& d) { return d.id == id; });
    if (it != drives_.end()) return *it;
    drives_.push_back(Drive{});
    drives_.back().id = id;
    return drives_.back();
}

const LogIndex::Drive* LogIndex::findDrive(uint32_t id) const {
    const auto it = std::find_if(drives_.begin(), drives_.end(), [&](const Drive& d) { return d.id == id; });
    return it != drives_.end() ? &*it : nullptr;
}

LogEntry* LogIndex::find(uint32_t id) {
    const auto it = std::find_if(entries_.begin(), entries_.end(), [&](const LogEntry& e) { return e.id == id; });
    return it != entries_.end() ? &*it : nullptr;
}

uint32_t LogIndex::endOf(size_t i) const {
    if (i + 1 < segments_.size() && segments_[i + 1].drive == segments_[i].drive) return segments_[i + 1].fromMs;
    const Drive* d = findDrive(segments_[i].drive);
    uint32_t end = std::max(segments_[i].fromMs, d ? d->endMs : 0);
    // After a start nobody has looked how far a drive got of which every log has its end: at least so far.
    for (const LogEntry& e : entries_) {
        if (e.drive == segments_[i].drive) end = std::max(end, e.toMs);
    }
    return end;
}

void LogIndex::span(const LogEntry& e, uint32_t running, uint32_t windowMs, uint32_t& fromMs, uint32_t& toMs) const {
    const Drive* d = findDrive(e.drive);
    toMs = e.toMs > 0 ? e.toMs : (d ? std::max(e.fromMs, d->endMs) : e.fromMs);
    fromMs = e.fromMs;
    if (e.kind != LogEntry::Kind::Automatic) return;
    if (e.drive == running && toMs > windowMs) fromMs = std::max(fromMs, toMs - windowMs);
    // What is left of a drive that is over begins where its first file does.
    const auto first = std::find_if(segments_.begin(), segments_.end(), [&](const LogSegment& s) { return s.drive == e.drive; });
    if (first != segments_.end()) fromMs = std::min(toMs, std::max(fromMs, first->fromMs));
}

bool LogIndex::needs(const LogEntry& e, size_t i, uint32_t running, uint32_t windowMs) const {
    if (segments_[i].drive != e.drive) return false;
    uint32_t from, to;
    span(e, running, windowMs, from, to);
    // What is at the moment that the next file begins is in that one.
    const bool followed = i + 1 < segments_.size() && segments_[i + 1].drive == e.drive;
    if (followed ? endOf(i) <= from : endOf(i) < from) return false;
    return segments_[i].fromMs <= to || e.toMs == 0;  // an open end goes on: also with a file that has nothing yet
}

size_t LogIndex::bytesOf(const LogEntry& e, uint32_t running, uint32_t windowMs) const {
    uint32_t from = 0, to = 0;
    span(e, running, windowMs, from, to);
    float sum = 0;
    for (size_t i = 0; i < segments_.size(); ++i) {
        if (!needs(e, i, running, windowMs)) continue;
        const uint32_t begins = segments_[i].fromMs, ends = endOf(i);
        const uint32_t first = std::max(from, begins), last = std::min(to, ends);
        // As if every moment has as many.
        sum += ends > begins ? segments_[i].bytes * (last > first ? float(last - first) / float(ends - begins) : 0) : segments_[i].bytes;
    }
    return size_t(std::lround(sum));
}

size_t LogIndex::keptBytes() const {
    size_t sum = 0;
    for (size_t i = 0; i < segments_.size(); ++i) {
        if (std::any_of(entries_.begin(), entries_.end(), [&](const LogEntry& e) { return e.kept() && needs(e, i, 0, 0); })) sum += segments_[i].bytes;
    }
    return sum;
}

size_t LogIndex::keptCount() const {
    return size_t(std::count_if(entries_.begin(), entries_.end(), [](const LogEntry& e) { return e.kept(); }));
}

size_t LogIndex::allBytes() const {
    size_t sum = 0;
    for (const LogSegment& s : segments_) sum += s.bytes;
    return sum;
}

size_t LogIndex::bytesToGive(uint32_t running, bool keptToo) const {
    size_t sum = 0;
    for (size_t i = 0; i < segments_.size(); ++i) {
        const bool lastOfNow = segments_[i].drive == running && (i + 1 == segments_.size() || segments_[i + 1].drive != running);
        if (lastOfNow) continue;
        if (!keptToo && std::any_of(entries_.begin(), entries_.end(), [&](const LogEntry& e) { return e.kept() && needs(e, i, running, 0); })) continue;
        sum += segments_[i].bytes;
    }
    return sum;
}

std::vector<const LogSegment*> LogIndex::lastOfOpenDrives() const {
    std::vector<const LogSegment*> out;
    for (size_t i = 0; i < segments_.size(); ++i) {
        if (i + 1 < segments_.size() && segments_[i + 1].drive == segments_[i].drive) continue;
        const bool open = std::any_of(entries_.begin(), entries_.end(), [&](const LogEntry& e) { return e.drive == segments_[i].drive && e.toMs == 0; });
        if (open) out.push_back(&segments_[i]);
    }
    return out;
}

std::vector<std::pair<LogEntry, LogEntry>> LogIndex::endOld(uint32_t windowMs) {
    std::vector<std::pair<LogEntry, LogEntry>> out;
    for (LogEntry& e : entries_) {
        if (e.toMs > 0) continue;
        const LogEntry before = e;
        uint32_t from = 0, to = 0;
        span(e, e.drive, windowMs, from, to);
        e.fromMs = from;
        e.toMs = std::max<uint32_t>(1, to);
        out.emplace_back(before, e);
    }
    return out;
}

std::vector<LogEntry> LogIndex::dropOld(uint32_t running) {
    std::vector<LogEntry> out;
    size_t count = 0;
    for (size_t i = entries_.size(); i-- > 0;) {  // the newest first
        const LogEntry& e = entries_[i];
        if (e.kept()) continue;
        uint32_t from = 0, to = 0;
        span(e, running, UINT32_MAX, from, to);
        const bool counts = to - from >= kShortestMs;
        if (counts) ++count;
        if (e.drive == running || (counts && count <= kDrives)) continue;
        out.push_back(e);
        entries_.erase(entries_.begin() + ptrdiff_t(i));
    }
    return out;
}

const LogEntry* LogIndex::oldestKept(uint32_t recording, uint32_t newest) const {
    const auto it = std::find_if(entries_.begin(), entries_.end(), [&](const LogEntry& e) { return e.kept() && e.id != recording && e.id != newest; });
    return it != entries_.end() ? &*it : nullptr;
}

const LogEntry* LogIndex::oldestAutomatic(uint32_t running) const {
    const auto it = std::find_if(entries_.begin(), entries_.end(), [&](const LogEntry& e) { return !e.kept() && e.drive != running; });
    return it != entries_.end() ? &*it : nullptr;
}

void LogIndex::remove(uint32_t id) {
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [&](const LogEntry& e) { return e.id == id; }), entries_.end());
}

std::vector<LogSegment> LogIndex::unused(uint32_t running, uint32_t windowMs) const {
    std::vector<LogSegment> out;
    for (size_t i = 0; i < segments_.size(); ++i) {
        const LogSegment& s = segments_[i];
        const bool lastOfNow = s.drive == running && (i + 1 == segments_.size() || segments_[i + 1].drive != running);
        if (lastOfNow) continue;
        if (std::none_of(entries_.begin(), entries_.end(), [&](const LogEntry& e) { return needs(e, i, running, windowMs); })) out.push_back(s);
    }
    return out;
}

std::vector<LogEntry> LogIndex::dropEmptyDrives(uint32_t running) {
    std::vector<LogEntry> out;
    for (size_t i = drives_.size(); i-- > 0;) {
        const uint32_t id = drives_[i].id;
        const bool used = id == running || std::any_of(segments_.begin(), segments_.end(), [&](const LogSegment& s) { return s.drive == id; });
        if (used) continue;
        drives_.erase(drives_.begin() + ptrdiff_t(i));
        std::copy_if(entries_.begin(), entries_.end(), std::back_inserter(out), [&](const LogEntry& e) { return e.drive == id; });
        entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [&](const LogEntry& e) { return e.drive == id; }), entries_.end());
    }
    return out;
}

}  // namespace dash
