#include "logs.h"

#include <LittleFS.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <memory>
#include <utility>

#include "app/app_state.h"
#include "app/firmware_info.h"
#include "app/lock.h"
#include "app/psram.h"
#include "app/safe_mode.h"
#include "app/update_end.h"
#include "dashcore/log_plan.h"
#include "dashcore/ms_time.h"
#include "dashcore/text_util.h"
#include "storage/fs_start.h"
#include "storage/fs_util.h"
#include "tasks/tasks.h"

namespace logs {
namespace {

constexpr uint32_t kRingSamples = 1024;        // 100 KB: 50 s at 20 a second
constexpr uint32_t kWriteEveryMs = 4000;       // so much is lost at most when the power goes
constexpr size_t kPieceBytes = 1024;           // that are written at once at most (docs/roadmap.md)
constexpr size_t kReadBytes = 8 * 1024;        // for a download, after each update: 240 KB a second, and the screen goes on
constexpr size_t kEnoughBytes = 800;           // to write before that time: with what comes with it still one piece
constexpr size_t kSegmentBytes = 64 * 1024;    // of a file: what goes when the last minutes move on
constexpr size_t kReserveBytes = 1024 * 1024;  // that the logs leave free
constexpr uint32_t kFirstLookMs = 8000;        // after the start: the pages with their pictures go first
constexpr uint32_t kSameAlarmMs = 5000;        // one that comes and goes is marked once

// ---- What goes from the other tasks to the one here ------------------------------------------------------------------------

struct Mark {
    uint32_t ms;
    uint8_t kind;
    char text[63];
};

psram::Ptr<dash::LogSample> samples;
std::unique_ptr<dash::LogRing> ring;
QueueHandle_t marks = nullptr;
SemaphoreHandle_t planMutex = nullptr;
std::vector<std::pair<uint32_t, std::shared_ptr<const dash::LogPlan>>> plans;  // guarded by it; the numbers of LogSample::plan
std::atomic<int8_t> recordWish{-1};    // 1: start, 0: stop
std::atomic<uint32_t> recordWishMs{0};
std::atomic<bool> recordOn{false};
std::atomic<bool> isRunning{false};
std::atomic<uint32_t> lastSampleMs{0};
std::atomic<bool> wanted{false};       // somebody asked what there is
std::atomic<bool> finishing{false};    // write all of it now
std::atomic<bool> startAgain{false};   // everything was thrown away (makeRoom)
std::atomic<bool> off{false};

// ---- What is stored ------------------------------------------------------------------------------------------------------------

SemaphoreHandle_t fileMutex = nullptr;   // of the files and `out`; taken before the other one
SemaphoreHandle_t stateMutex = nullptr;  // of what follows
dash::LogIndex index;
bool loaded = false;
uint32_t drive = 0;       // of now; 0: nothing was written yet
bool driveIsLog = false;  // a log has had the number of the drive
uint32_t recordingId = 0;
uint32_t recordFrom = 0;  // of a recording that waits for the first piece of the drive; 0: none
std::vector<std::pair<uint32_t, uint32_t>> early;  // and of those that were stopped before that came: from and until when
dash::LogConfig config;
bool full = false;
std::vector<uint32_t> removedForRoom;
uint32_t lostMs = 0;
Work done;
size_t freeNow = 0;       // of the storage, when it was looked at last

// The file that is being written. It stays open for a whole drive, and Arduino's File would keep 4 KB of the internal memory for that.
class OutFile {
public:
    bool open(const std::string& path) {
        close();
        fd_ = ::open((std::string(LittleFS.mountpoint()) + path).c_str(), O_WRONLY | O_CREAT | O_APPEND, 0666);
        return isOpen();
    }
    bool isOpen() const { return fd_ >= 0; }
    size_t size() const {
        const off_t end = ::lseek(fd_, 0, SEEK_END);
        return end > 0 ? size_t(end) : 0;
    }
    // All of it, and for good.
    bool write(const uint8_t* data, size_t n) { return ::write(fd_, data, n) == ssize_t(n) && ::fsync(fd_) == 0; }
    void close() {
        if (isOpen()) ::close(fd_);
        fd_ = -1;
    }

private:
    int fd_ = -1;
};
OutFile out;
std::string outPath;
size_t outBytes = 0;
int64_t roomLeft = 0;     // that may still be written before the free room is looked at again
std::atomic<bool> lookAtRoom{true};

std::string pathOf(const std::string& name) { return std::string(kDir) + "/" + name; }

// Each changes the folder: a write like any other.
bool create(const std::string& name) {
    app::waitForUpdateEnd();
    File f = LittleFS.open(pathOf(name).c_str(), "w");
    return bool(f);
}
void erase(const std::string& name) {
    app::waitForUpdateEnd();
    storage::removeFile(pathOf(name).c_str());
}
void rename(const std::string& from, const std::string& to) {
    if (from == to) return;
    app::waitForUpdateEnd();
    LittleFS.rename(pathOf(from).c_str(), pathOf(to).c_str());
}

void closeOut() {
    out.close();
    outPath.clear();
    outBytes = 0;
}

// The last moment that a file has something of. False when it cannot be read.
bool endOf(const dash::LogSegment& s, uint32_t& end) {
    constexpr size_t kTail = 8 * 1024;  // several blocks
    File f = LittleFS.open(pathOf(dash::logName(s)).c_str(), "r");
    end = s.fromMs;
    if (!f) return false;
    const size_t size = f.size();
    for (size_t part = std::min(size, kTail);; part = size) {
        const auto data = psram::alloc<uint8_t>(std::max<size_t>(1, part));
        if (!data || !f.seek(size - part) || f.read(data.get(), part) != part) return false;
        dash::LogBlocks blocks(data.get(), part);
        dash::LogBlocks::View b;
        bool any = false;
        for (uint32_t from = 0, to = 0; blocks.next(b);) {
            if (b.type != dash::LogEncoder::Block::Samples || !dash::logBlockSpan(b, from, to)) continue;
            end = std::max(end, to);
            any = true;
        }
        if (any || part == size) return true;
    }
}

// Reads what is in the folder. Files are looked up by the C library: Arduino's own way opens every one, at 16 ms.
// Both mutexes. What cannot be read for a moment is no log that is gone: then nothing is `loaded`, nothing is tidied up, and it
// is tried again at the next write. A file that cannot be read ten times never can; without the folder there are no logs at all.
void load() {
    static uint8_t tries = 0;
    if (loaded) return;
    if (tries < 10) ++tries;
    const bool any = tries == 10;
    index = dash::LogIndex{};
    storage::makeDirs(kDir);
    const std::string dir = std::string(LittleFS.mountpoint()) + kDir;
    DIR* const d = opendir(dir.c_str());
    bool all = d != nullptr;
    while (d != nullptr) {
        errno = 0;
        const dirent* const e = readdir(d);
        if (e == nullptr) {
            all = all && errno == 0;
            break;
        }
        const std::string name = e->d_name;
        struct stat info = {};
        const bool sized = name.size() > 4 && name.compare(name.size() - 4, 4, ".seg") == 0;
        const bool known = !sized || stat((dir + "/" + name).c_str(), &info) == 0;
        all = all && known;
        index.add(name, known ? uint32_t(info.st_size) : 1);  // not 0, that is one to remove
    }
    if (d != nullptr) closedir(d);
    index.sort();
    std::vector<uint32_t> ends;
    for (const dash::LogSegment* const s : index.lastOfOpenDrives()) {
        ends.push_back(0);
        all = endOf(*s, ends.back()) && all;
    }
    if (d == nullptr || (!all && !any)) {
        index = dash::LogIndex{};
        if (!any) app::logf("[log] the logs cannot be read now; trying again");
        return;
    }
    loaded = true;
    size_t n = 0;
    for (const dash::LogSegment* const s : index.lastOfOpenDrives()) index.drive(s->drive).endMs = ends[n++];
    // One that the power took away right after it was made.
    auto& stored = index.segments();
    for (const dash::LogSegment& s : stored) {
        if (s.bytes == 0) erase(dash::logName(s));
    }
    stored.erase(std::remove_if(stored.begin(), stored.end(), [](const dash::LogSegment& s) { return s.bytes == 0; }), stored.end());
    index.sort();
    for (const auto& change : index.endOld(config.windowMs())) rename(dash::logName(change.first), dash::logName(change.second));
    freeNow = storage::freeBytes();
}

// Deletes the files that no log needs any more; at most `most` of them.
void tidy(size_t most) {
    for (const dash::LogSegment& s : index.unused(drive, config.windowMs())) {
        if (most-- == 0) return;
        erase(dash::logName(s));
        auto& all = index.segments();
        all.erase(std::remove_if(all.begin(), all.end(), [&](const dash::LogSegment& o) { return o.drive == s.drive && o.fromMs == s.fromMs; }), all.end());
        freeNow += s.bytes;
        roomLeft += s.bytes;
    }
    const uint32_t last = index.last();
    for (const dash::LogEntry& e : index.dropEmptyDrives(drive)) erase(dash::logName(e));
    // The numbers go on, also when the log with the highest one is gone.
    if (last == index.lastNoted) return;
    const uint32_t before = std::exchange(index.lastNoted, last);
    if (create(dash::logLastName(last)) && before != 0) erase(dash::logLastName(before));
}

void forget(const dash::LogEntry& e) {
    const dash::LogEntry gone = e;  // a copy: it may be the one in the list
    index.remove(gone.id);
    erase(dash::logName(gone));
}

// Takes the beginning off a log: a file of it. False when it has only one.
bool shorten(uint32_t id) {
    dash::LogEntry* const e = index.find(id);
    if (e == nullptr) return false;
    const auto& all = index.segments();
    const auto second = std::find_if(all.begin(), all.end(), [&](const dash::LogSegment& s) { return s.drive == e->drive && s.fromMs > e->fromMs; });
    if (second == all.end() || (e->toMs != 0 && second->fromMs >= e->toMs)) return false;
    const dash::LogEntry before = *e;
    e->fromMs = second->fromMs;
    rename(dash::logName(before), dash::logName(*e));
    return true;
}

constexpr size_t kMostNoted = 20;  // of those that went: somebody can press "Save" a thousand times

// Takes a log away for lack of room, and remembers that when somebody wanted to have it.
void giveUp(const dash::LogEntry& e, std::vector<uint32_t>* gone = nullptr) {
    if (gone != nullptr) gone->push_back(e.id);
    if (e.kept()) {
        removedForRoom.push_back(e.id);
        if (removedForRoom.size() > kMostNoted) removedForRoom.erase(removedForRoom.begin());
    }
    forget(e);
}

// Takes away the log that is missed least; `keptToo`: also one that was recorded or saved. False when there is nothing left to take.
bool giveWay(bool keptToo, std::vector<uint32_t>* gone = nullptr) {
    if (const dash::LogEntry* const old = index.oldestAutomatic(drive)) {
        app::logf("[log] log %lu makes way", (unsigned long)old->id);
        giveUp(*old, gone);
        return true;
    }
    if (!keptToo) return false;
    if (const dash::LogEntry* const old = index.oldestKept(recordingId)) {
        app::logf("[log] log %lu makes way, the oldest that was kept", (unsigned long)old->id);
        giveUp(*old, gone);
        return true;
    }
    return false;
}

// What was recorded and saved stays under the limits, in bytes and in number: the oldest goes, and when only `newest` is left the
// beginning of that.
void keepLimit(uint32_t newest) {
    while (index.tooMuchKept(config.maxBytes())) {
        const dash::LogEntry* const old = index.oldestKept(recordingId, newest);
        if (old == nullptr) {
            if (!shorten(newest)) return;
            continue;
        }
        app::logf("[log] log %lu goes: more than %u logs or %u MB", (unsigned long)old->id, unsigned(dash::LogIndex::kMostKept), unsigned(config.maxMB));
        giveUp(*old);
    }
}

// Room for the next piece, with the reserve still free after it. False: there is none. The last minutes never cost a log
// that somebody recorded or saved; then they are fewer minutes.
bool roomToWrite() {
    constexpr size_t kWanted = kReserveBytes + kSegmentBytes;
    constexpr uint32_t kFullForMs = 10 * 60 * 1000;
    if (!lookAtRoom.exchange(false) && roomLeft > int64_t(kPieceBytes)) return true;
    // Counting is a pause of the screen. This comes every few seconds while it is full: then only after something was stored
    // or removed.
    freeNow = full ? storage::freeToShow(kFullForMs) : storage::freeBytes();
    const auto less = [] {
        const auto& all = index.entries();
        const auto mine = std::find_if(all.begin(), all.end(), [](const dash::LogEntry& e) { return e.drive == drive && !e.kept() && e.toMs == 0; });
        return giveWay(recordingId != 0) || (mine != all.end() && shorten(mine->id)) || shorten(recordingId);
    };
    // When it is something else that takes the room, no log has to go for nothing.
    if (freeNow + index.bytesToGive(drive, recordingId != 0) >= kWanted) {
        while (freeNow < kWanted && less()) tidy(SIZE_MAX);
    }
    roomLeft = int64_t(freeNow) - int64_t(kReserveBytes);
    full = roomLeft <= int64_t(kPieceBytes);
    if (full) lookAtRoom.store(true);
    return !full;
}

// ---- Writing -------------------------------------------------------------------------------------------------------------------

dash::LogEncoder encoder;
uint32_t encodedPlan = 0;       // whose head the encoder has
std::shared_ptr<const dash::LogPlan> plan;
bool newFile = true;            // the next thing goes in a new file
uint32_t firstMs = 0, lastMs = 0;  // of the samples in the encoder
bool anySample = false;
uint32_t wroteMs = 0;

std::shared_ptr<const dash::LogPlan> planOf(uint32_t number) {
    const app::Lock lock(planMutex);
    std::shared_ptr<const dash::LogPlan> found;
    // Those before it are never asked for again.
    while (!plans.empty() && plans.front().first <= number) {
        if (plans.front().first == number) found = plans.front().second;
        if (plans.size() == 1 && found) break;
        plans.erase(plans.begin());
    }
    return found;
}

void encode(const dash::LogSample& s) {
    if (s.plan == 0) {
        if (!dash::logTimeBeganAgain(s.ms, s.toMs)) encoder.gap(s.ms, s.toMs);  // otherwise the drive ends with it
        const app::Lock lock(stateMutex);
        lostMs += s.toMs - s.ms;
        return;
    }
    if (s.plan != encodedPlan || newFile) {
        if (s.plan != encodedPlan) plan = planOf(s.plan);
        if (!plan) return;
        encodedPlan = s.plan;
        encoder.head(plan->head);
        newFile = false;
    }
    encoder.sample(s.ms, s.values);
    if (!anySample) firstMs = s.ms;
    anySample = true;
    lastMs = s.ms;
}

void takeMarks() {
    Mark m;
    while (xQueueReceive(marks, &m, 0) == pdTRUE) {
        if (encoder.size() > 4 * kEnoughBytes) continue;  // nothing can be written now
        if (newFile) {
            if (!plan) continue;  // nothing was ever written
            encoder.head(plan->head);
            newFile = false;
        }
        encoder.mark(dash::LogMark{m.ms, dash::LogMark::Kind(m.kind), m.text});
    }
}

// The logs that the drive of now has: the automatic one, and the one that is recorded.
void openLogs(uint32_t fromMs) {
    if (drive == 0) {
        drive = index.nextNumber();
        driveIsLog = false;
        index.drive(drive).endMs = fromMs;
        index.sort();
    }
    const auto add = [&](dash::LogEntry::Kind kind, uint32_t from, uint32_t to = 0) {
        dash::LogEntry e;
        e.id = driveIsLog ? index.nextNumber() : drive;  // the first one has the number of the drive
        e.drive = drive;
        e.kind = kind;
        e.fromMs = from;
        e.toMs = to;
        // Without its file the next start would take the whole drive for one that nobody wants: tried again at the next write.
        if (!create(dash::logName(e))) return uint32_t(0);
        driveIsLog = true;
        index.entries().push_back(e);
        index.sort();
        return e.id;
    };
    const auto& entries = index.entries();
    const bool automatic = std::any_of(entries.begin(), entries.end(), [](const dash::LogEntry& e) { return e.drive == drive && !e.kept() && e.toMs == 0; });
    if (config.automatic && !automatic) add(dash::LogEntry::Kind::Automatic, fromMs);
    for (const auto& r : std::exchange(early, {})) {
        if (r.second > fromMs && add(dash::LogEntry::Kind::Recorded, std::max(fromMs, r.first), r.second) == 0) early.push_back(r);
    }
    if (recordOn.load() && recordingId == 0) recordingId = add(dash::LogEntry::Kind::Recorded, std::max(fromMs, recordWishMs.load()));
}

void endLog(uint32_t id, uint32_t toMs) {
    dash::LogEntry* const e = index.find(id);
    if (e == nullptr || e->toMs != 0) return;
    const dash::LogEntry before = *e;
    e->toMs = std::max(toMs, e->fromMs + 1);
    rename(dash::logName(before), dash::logName(*e));
}

// Writes what the encoder has. False when that did not work: it is kept, and tried again.
bool write() {
    static std::vector<uint8_t> bytes;  // what could not be written
    static uint32_t bytesFrom = 0, bytesTo = 0;
    const app::Lock files(fileMutex);
    if (startAgain.exchange(false)) {
        encoder.take();
        bytes.clear();
        anySample = false;
        newFile = true;
        return true;
    }
    if (encoder.size() > 0) {
        if (bytes.empty()) bytesFrom = anySample ? firstMs : lastMs;
        const std::vector<uint8_t> more = encoder.take();
        bytes.insert(bytes.end(), more.begin(), more.end());
        bytesTo = lastMs;
        anySample = false;
    }
    if (bytes.empty()) return true;
    {
        const app::Lock lock(stateMutex);
        load();
        if (!loaded) return false;
        openLogs(bytesFrom);
        if (!roomToWrite()) return false;
        if (outPath.empty()) {
            const dash::LogSegment s{drive, bytesFrom, 0};
            outPath = pathOf(dash::logName(s));
            index.segments().push_back(s);
            index.sort();
        }
    }
    if (!out.isOpen()) outBytes = out.open(outPath) ? out.size() : 0;
    size_t at = 0;
    while (out.isOpen() && at < bytes.size()) {
        const size_t n = std::min(kPieceBytes, bytes.size() - at);
        app::waitForUpdateEnd();
        const uint32_t t0 = millis();
        if (!out.write(bytes.data() + at, n)) break;
        at += n;
        const app::Lock lock(stateMutex);
        ++done.writes;
        done.bytes += n;
        done.longestMs = std::max(done.longestMs, millis() - t0);
    }
    const app::Lock lock(stateMutex);
    // The file as it is, also when it is not what was meant.
    const size_t size = at == bytes.size() ? outBytes + at : (out.isOpen() ? out.size() : outBytes);
    for (dash::LogSegment& s : index.segments()) {
        if (pathOf(dash::logName(s)) == outPath) s.bytes = uint32_t(size);
    }
    roomLeft -= int64_t(size) - int64_t(outBytes);
    freeNow -= std::min(freeNow, size - std::min(size, outBytes));
    outBytes = size;
    if (at < bytes.size()) {
        app::logf("[log] writing did not work; trying again");
        bytes.erase(bytes.begin(), bytes.begin() + ptrdiff_t(at));
        // It goes on in the same file: what follows a half block is found again (dash::LogBlocks).
        out.close();
        lookAtRoom.store(true);
        return false;
    }
    bytes.clear();
    index.drive(drive).endMs = std::max(index.drive(drive).endMs, bytesTo);
    if (outBytes >= kSegmentBytes) {
        closeOut();
        newFile = true;
    }
    return true;
}

void housekeeping() {
    const app::Lock files(fileMutex);
    const app::Lock lock(stateMutex);
    for (const dash::LogEntry& e : index.dropOld(drive)) erase(dash::logName(e));
    keepLimit(recordingId);
    tidy(2);
}

// The switch on the web page, and what somebody asked for with a button or a finger.
void takeWishes() {
    if (const int8_t wish = recordWish.exchange(-1); wish >= 0) {
        const app::Lock files(fileMutex);
        const app::Lock lock(stateMutex);
        const uint32_t ms = recordWishMs.load();
        if (wish == 1 && drive != 0) openLogs(ms);
        if (wish == 1) recordFrom = ms;
        if (wish == 0 && recordingId != 0) {
            const dash::LogEntry* const e = index.find(recordingId);
            // Without anything from the ECU since it began there is nothing in it.
            if (e != nullptr && int32_t(lastSampleMs.load() - e->fromMs) < 0) forget(*e);
            else endLog(recordingId, ms);
            recordingId = 0;
        } else if (wish == 0 && drive == 0 && recordFrom != 0 && early.size() < kMostNoted) {
            early.emplace_back(recordFrom, std::max(ms, recordFrom + 1));
        }
        if (wish == 0) recordFrom = 0;
        app::logf("[log] recording %s", wish == 1 ? "starts" : "stops");
    }
    const auto rt = app::runtime();
    if (!rt) return;
    const app::Lock files(fileMutex);
    const app::Lock lock(stateMutex);
    if (rt->screen.log == config) return;
    const bool wasAutomatic = config.automatic;
    config = rt->screen.log;
    if (!wasAutomatic || config.automatic || drive == 0) return;
    // Switched off: what there is of this drive stays.
    for (const dash::LogEntry& e : std::vector<dash::LogEntry>(index.entries())) {
        if (e.drive != drive || e.kept() || e.toMs != 0) continue;
        dash::LogEntry* const mine = index.find(e.id);
        uint32_t from = 0, to = 0;
        index.span(e, drive, config.windowMs(), from, to);
        mine->fromMs = from;
        mine->toMs = std::max<uint32_t>(1, to);
        rename(dash::logName(e), dash::logName(*mine));
    }
}

// The time began again: what is there of this drive is a drive that is over, and what comes now is another one. A recording goes
// on in a log of its own.
void endDrive() {
    const app::Lock files(fileMutex);
    const app::Lock lock(stateMutex);
    closeOut();
    newFile = true;
    lastMs = 0;
    if (!loaded || drive == 0) return;
    for (const auto& change : index.endOld(config.windowMs())) rename(dash::logName(change.first), dash::logName(change.second));
    drive = 0;
    driveIsLog = false;
    recordingId = 0;
    recordWishMs.store(0);
    recordFrom = recordOn.load() ? 1 : 0;
    early.clear();
    app::logf("[log] the clock of the dashboard began again: a new drive");
}

bool stuck = false;  // the last write did not work

void step(uint32_t nowMs) {
    takeWishes();
    for (int i = 0; i < 64 && !stuck; ++i) {
        const dash::LogSample* const s = ring->front();
        if (s == nullptr) break;
        if (dash::logTimeBeganAgain(lastMs, s->ms)) {
            if (encoder.size() > 0 && !write()) {
                stuck = true;
                break;
            }
            endDrive();
        }
        encode(*s);
        ring->pop();
        if (encoder.size() >= kEnoughBytes) break;
    }
    takeMarks();
    isRunning.store(anySample || (drive != 0 && dash::msAge(nowMs, lastSampleMs.load()) < kWriteEveryMs));
    const bool last = finishing.load();
    if (nowMs < kFirstLookMs && !last && !wanted.load()) return;
    const bool due = last || dash::msElapsed(nowMs, wroteMs, kWriteEveryMs);
    if (!due && (stuck || encoder.size() < kEnoughBytes)) return;
    wroteMs = nowMs;
    if (stuck || encoder.size() > 0) {
        stuck = !write();
    } else if (config.automatic || recordOn.load() || wanted.load()) {
        const app::Lock files(fileMutex);
        const app::Lock lock(stateMutex);
        load();
    }
    if (loaded && !last) housekeeping();
    if (last && (stuck || ring->size() == 0)) finishing.store(false);
}

void logTask(void*) {
    for (;;) {
        // Quicker while there is much to do: 20 samples a second are 64 in 3 s.
        vTaskDelay(pdMS_TO_TICKS(ring->size() > 40 ? 10 : 200));
        {
            const app::Lock lock(stateMutex);
            done.mostWaiting = std::max(done.mostWaiting, ring->size());
        }
        step(millis());
    }
}

bool findItem(uint32_t id, dash::LogEntry& e, std::vector<dash::LogSegment>& segments) {
    const app::Lock lock(stateMutex);
    const dash::LogEntry* const found = index.find(id);
    if (found == nullptr) return false;
    e = *found;
    index.span(*found, drive, config.windowMs(), e.fromMs, e.toMs);
    for (const dash::LogSegment& s : index.segments()) {
        if (s.drive == e.drive && s.fromMs <= e.toMs) segments.push_back(s);
    }
    // Of those that begin before it, only the last has something of it.
    while (segments.size() > 1 && segments[1].fromMs <= e.fromMs) segments.erase(segments.begin());
    return true;
}

}  // namespace

void init() {
    planMutex = xSemaphoreCreateMutex();
    fileMutex = xSemaphoreCreateMutex();
    stateMutex = xSemaphoreCreateMutex();
    marks = xQueueCreate(16, sizeof(Mark));
    off.store(!storage::ready());
}

void start() {
    if (app::safeMode()) off.store(true);
    samples = psram::alloc<dash::LogSample>(kRingSamples);
    if (!samples || !marks) off.store(true);
    if (off.load()) return;
    ring.reset(new dash::LogRing(samples.get(), kRingSamples));
    if (const auto rt = app::runtime()) config = rt->screen.log;
    // A write goes through LittleFS and the flash driver: 5 KB leaves room (`stats`).
    xTaskCreatePinnedToCore(logTask, "log", 5120, nullptr, tasks::kLogPriority, nullptr, tasks::kLogCore);
}

void sample(const app::Runtime& rt, uint32_t runtimeGeneration, bool demo, uint32_t nowMs) {
    static uint32_t generation = 0, profile = 0, number = 0;
    static uint32_t dueMs = 0;
    static std::shared_ptr<const dash::LogPlan> now;
    static dash::LogConfig planned;
    if (off.load() || !ring) return;
    if (!rt.screen.log.automatic && !recordOn.load()) {
        now.reset();
        return;
    }
    if (!now || generation != runtimeGeneration) {
        generation = runtimeGeneration;
        dash::LogPlan next = dash::planLog(rt.screen, rt.profile);
        if (!now || !(next.head == now->head) || profile != rt.profileGeneration || planned != rt.screen.log) {
            now = std::make_shared<const dash::LogPlan>(std::move(next));
            const app::Lock lock(planMutex);
            plans.emplace_back(++number, now);
        }
        profile = rt.profileGeneration;
        planned = rt.screen.log;
    }
    if (demo || now->slots.empty() || !dash::msDue(nowMs, dueMs, now->head.everyMs)) return;
    dueMs += now->head.everyMs;
    if (dash::msDue(nowMs, dueMs, now->head.everyMs)) dueMs = nowMs + now->head.everyMs;  // it was late, or this is the first
    // Something of the ECU, whether or not it is in the log: without that the car is off.
    const size_t fromCan = rt.profile.catalog.fromCan();
    const auto fresh = [&](size_t slot, float& v) { return app::readFresh(int(slot), nowMs, v); };
    float v = NAN;
    bool any = false;
    for (size_t slot = 0; slot < fromCan && !any; ++slot) any = fresh(slot, v);
    if (!any) return;
    dash::LogSample s;
    s.ms = nowMs;
    s.plan = number;
    for (size_t i = 0; i < now->slots.size(); ++i) s.values[i] = fresh(size_t(now->slots[i]), v) ? v : NAN;
    ring->put(s);
    lastSampleMs.store(nowMs);
}

void record(bool on) {
    if (off.load() || recordOn.exchange(on) == on) return;
    recordWishMs.store(millis());
    recordWish.store(on ? 1 : 0);
}

bool recording() { return recordOn.load(); }

bool running() { return isRunning.load(); }

void mark(dash::LogMark::Kind kind, const std::string& text, uint32_t atMs) {
    static std::atomic<uint32_t> lastAlarmMs{0};
    static std::atomic<uint32_t> lastAlarm{0};
    if (off.load() || !isRunning.load()) return;
    if (kind == dash::LogMark::Kind::Alarm) {
        const uint32_t which = std::hash<std::string>()(text) | 1;
        const bool same = lastAlarm.exchange(which) == which;
        if (dash::msAge(atMs, lastAlarmMs.exchange(atMs)) < kSameAlarmMs && same) return;
    }
    Mark m = {};
    m.ms = atMs;
    m.kind = uint8_t(kind);
    std::string cut = text;
    dash::cutUtf8(cut, sizeof m.text - 1);
    strlcpy(m.text, cut.c_str(), sizeof m.text);
    xQueueSend(marks, &m, 0);
}

Status status() {
    wanted.store(true);
    Status s;
    s.off = off.load();
    s.running = running();
    s.recording = recording();
    const app::Lock lock(stateMutex);
    s.drive = drive;
    s.ready = loaded;
    s.full = full;
    s.kept = index.keptBytes();
    s.all = index.allBytes();
    s.free = freeNow + s.all;
    const size_t others = s.all - s.kept;
    const size_t room = freeNow + s.kept + others > kReserveBytes ? freeNow + s.kept + others - kReserveBytes : 0;
    s.most = std::min(config.maxBytes(), room);
    s.removed = removedForRoom;
    s.lostMs = lostMs;
    if (const dash::LogEntry* const next = index.oldestKept(recordingId)) s.next = next->id;
    for (const dash::LogEntry& e : index.entries()) {
        Item i;
        i.log = e;
        index.span(e, drive, config.windowMs(), i.log.fromMs, i.log.toMs);
        i.bytes = index.bytesOf(e, drive, config.windowMs());
        i.running = e.drive == drive && e.toMs == 0;
        i.recording = e.id == recordingId;
        s.items.insert(s.items.begin(), i);
    }
    return s;
}

Work work() {
    const app::Lock lock(stateMutex);
    return done;
}

bool read(uint32_t id, const std::function<bool(const uint8_t*, size_t)>& send) {
    dash::LogEntry e;
    std::vector<dash::LogSegment> segments;
    if (!findItem(id, e, segments)) return false;
    dash::LogInfo info;
    info.id = e.id;
    info.kind = uint8_t(e.kind);
    info.fromMs = e.fromMs;
    info.toMs = e.toMs;
    info.firmware = fwinfo::version();
    const std::vector<uint8_t> head = dash::logFileStart(info);
    if (!send(head.data(), head.size())) return true;
    for (const dash::LogSegment& s : segments) {
        std::string why;
        // One that has gone meanwhile is left out: the file then has a hole.
        storage::PieceReader file;
        bool good = file.begin(pathOf(dash::logName(s)), 4 * kSegmentBytes, why);
        while (good && !file.done()) {
            app::waitForUpdateEnd();
            good = file.next(kReadBytes, why);
        }
        if (!good) continue;
        if (!dash::logPart(file.data(), file.size(), e.fromMs, e.toMs, send)) return true;
    }
    return true;
}

bool save(uint32_t id) {
    const app::Lock files(fileMutex);
    const app::Lock lock(stateMutex);
    dash::LogEntry* const e = index.find(id);
    if (e == nullptr || e->kept()) return false;
    if (e->toMs != 0) {
        const dash::LogEntry before = *e;
        e->kind = dash::LogEntry::Kind::Saved;
        rename(dash::logName(before), dash::logName(*e));
        keepLimit(id);
        return true;
    }
    dash::LogEntry copy = *e;
    index.span(*e, drive, config.windowMs(), copy.fromMs, copy.toMs);
    copy.id = index.nextNumber();
    copy.kind = dash::LogEntry::Kind::Saved;
    if (!create(dash::logName(copy))) return false;
    index.entries().push_back(copy);
    index.sort();
    keepLimit(copy.id);
    return true;
}

bool remove(uint32_t id) {
    const app::Lock files(fileMutex);
    const app::Lock lock(stateMutex);
    const dash::LogEntry* const e = index.find(id);
    if (e == nullptr) return false;
    if (id == recordingId) {
        recordingId = 0;
        recordOn.store(false);
    }
    forget(*e);
    tidy(SIZE_MAX);
    return true;
}

bool canMakeRoom(size_t bytes) {
    if (storage::freeBytes() >= bytes) return true;
    if (off.load()) return false;
    const app::Lock files(fileMutex);
    const app::Lock lock(stateMutex);
    load();
    return storage::freeBytes() + index.allBytes() >= bytes;
}

bool makeRoom(size_t bytes, std::vector<uint32_t>& gone) {
    if (off.load() || storage::freeBytes() >= bytes) {
        lookAtRoom.store(true);  // what is stored now, the logs did not know of
        return storage::freeBytes() >= bytes;
    }
    const app::Lock files(fileMutex);
    const app::Lock lock(stateMutex);
    load();
    freeNow = storage::freeBytes();
    if (freeNow + index.allBytes() < bytes) return false;  // not even without any log: then they stay
    while (freeNow < bytes && giveWay(true, &gone)) {
        tidy(SIZE_MAX);
        freeNow = storage::freeBytes();
    }
    lookAtRoom.store(true);
    if (freeNow >= bytes) return true;
    // Even what is being written now.
    closeOut();
    startAgain.store(true);
    recordingId = 0;
    recordOn.store(false);
    drive = 0;
    while (!index.entries().empty()) giveUp(dash::LogEntry(index.entries().front()), &gone);
    tidy(SIZE_MAX);
    return storage::freeBytes() >= bytes;
}

RoomChanges::~RoomChanges() { lookAtRoom.store(true); }

size_t bytesToGive() {
    if (off.load()) return 0;
    const app::Lock files(fileMutex);
    const app::Lock lock(stateMutex);
    load();
    return index.allBytes();
}

void finish() {
    if (off.load() || (!isRunning.load() && !recordOn.load())) return;
    finishing.store(true);
    for (int i = 0; i < 100 && finishing.load(); ++i) vTaskDelay(pdMS_TO_TICKS(20));
}

}  // namespace logs
