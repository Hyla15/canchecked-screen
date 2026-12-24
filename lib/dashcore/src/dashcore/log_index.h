#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// Which logs there are, and which files they need. A drive (from the start of the dashboard until it goes off) is
// written once, in files of a few minutes; a log is a part of a drive. So a recording costs nothing extra while the last
// minutes are kept too, and "Save" copies nothing. Everything is in the names of the files: nothing else has to be right
// after a power cut.
//
//   12-60000.seg                 what drive 12 had from 60000 ms after its start
//   13-12-r-60000-720000.log     log 13: recorded, of drive 12, from and until when; 0: until its end
//   13.last                      the highest number that was given; drives and logs share the numbers
//
// Docs: docs/profile-schema.md, "Logs on the dashboard".

namespace dash {

struct LogEntry {
    enum class Kind : uint8_t { Automatic, Recorded, Saved };
    uint32_t id = 0, drive = 0;
    Kind kind = Kind::Automatic;
    uint32_t fromMs = 0, toMs = 0;  // toMs 0: until the end of the drive

    bool kept() const { return kind != Kind::Automatic; }  // not replaced by a new drive
};

struct LogSegment {
    uint32_t drive = 0, fromMs = 0, bytes = 0;
};

std::string logName(const LogEntry& e);
std::string logName(const LogSegment& s);
std::string logLastName(uint32_t number);

// millis() begins at 0 again after 49.7 days. The files have their names and their order from it, so a drive that goes on over
// that moment ends there, and what follows is a new one. `lastMs`: of what was logged last (0: nothing yet).
inline bool logTimeBeganAgain(uint32_t lastMs, uint32_t ms) { return ms < lastMs; }

class LogIndex {
public:
    static constexpr size_t kDrives = 3;              // whose last minutes are kept
    static constexpr uint32_t kShortestMs = 60 * 1000;  // a shorter drive does not count
    static constexpr size_t kMostKept = 50;           // recorded and saved logs, however small they are

    struct Drive {
        uint32_t id = 0;
        uint32_t endMs = 0;  // of what was written last; of an older drive only while it is looked for
    };

    // A file of the folder. False for one that is not of the logs.
    bool add(const std::string& name, uint32_t bytes);
    void clear();

    std::vector<LogEntry>& entries() { return entries_; }
    const std::vector<LogEntry>& entries() const { return entries_; }
    std::vector<LogSegment>& segments() { return segments_; }  // by drive, then by time: see sort()
    const std::vector<LogSegment>& segments() const { return segments_; }
    void sort();
    Drive& drive(uint32_t id);
    const Drive* findDrive(uint32_t id) const;
    LogEntry* find(uint32_t id);

    // The number for a new drive or log.
    uint32_t nextNumber() { return ++last_; }
    uint32_t last() const { return last_; }
    uint32_t lastNoted = 0;  // which one has a .last file

    // From when until when a log is, and about how many bytes that part of the files has. `running`: the drive of now (0: none),
    // `windowMs`: how much of that one the automatic log keeps.
    void span(const LogEntry& e, uint32_t running, uint32_t windowMs, uint32_t& fromMs, uint32_t& toMs) const;
    size_t bytesOf(const LogEntry& e, uint32_t running, uint32_t windowMs) const;
    // Of all recorded and saved logs together: a file that two of them need counts once.
    size_t keptBytes() const;
    size_t keptCount() const;
    // Whether one of them has to go: they take more than `mostBytes`, or there are too many.
    bool tooMuchKept(size_t mostBytes) const { return keptCount() > kMostKept || keptBytes() > mostBytes; }
    size_t allBytes() const;
    // How many bytes come free at most when logs make way for what is written now: those of the automatic ones, and with
    // `keptToo` those of all. Never the last file of the drive of now.
    size_t bytesToGive(uint32_t running, bool keptToo) const;

    // After a start: gives the logs without an end that of their drive (Drive::endMs), and an automatic one the last `windowMs`
    // of it. Returns them as they were, and are now.
    std::vector<std::pair<LogEntry, LogEntry>> endOld(uint32_t windowMs);

    // Takes out the automatic logs that have to go: of drives that were too short, and of all but the last three. The one of
    // the drive that runs now is never one, and only counts once it is long enough. Returns them.
    std::vector<LogEntry> dropOld(uint32_t running);
    // The recorded or saved log that goes first when there is no room; nullptr without one. Never the one that is
    // recorded now (`recording`), nor `newest`.
    const LogEntry* oldestKept(uint32_t recording, uint32_t newest = 0) const;
    // The automatic log that goes first, not that of `running`.
    const LogEntry* oldestAutomatic(uint32_t running) const;
    void remove(uint32_t id);

    // Of every drive with a log that is still open, its last file: how far that goes is how far the drive went. Sorted before.
    std::vector<const LogSegment*> lastOfOpenDrives() const;

    // The files that no log needs, without the last one of the drive of now, which is being written.
    std::vector<LogSegment> unused(uint32_t running, uint32_t windowMs) const;
    // Takes out the drives of which nothing is left, and the logs of them; returns those.
    std::vector<LogEntry> dropEmptyDrives(uint32_t running);

private:
    bool needs(const LogEntry& e, size_t segment, uint32_t running, uint32_t windowMs) const;
    uint32_t endOf(size_t segment) const;  // where the next one starts, or the drive ends

    std::vector<LogEntry> entries_;
    std::vector<LogSegment> segments_;
    std::vector<Drive> drives_;
    uint32_t last_ = 0;
};

}  // namespace dash
