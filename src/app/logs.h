#pragma once

#include <Arduino.h>

#include <functional>
#include <string>
#include <vector>

#include "app/runtime.h"
#include "dashcore/log_format.h"
#include "dashcore/log_index.h"

// The logs: the last minutes of every drive by themselves, and what somebody records (display.json "log";
// what is where: dash::LogIndex; the file: dash::LogEncoder). The CAN task puts samples in a buffer in PSRAM and never waits;
// a task of its own with a low priority writes them to /logs, about every four seconds and right after an update of the
// screen. When that cannot keep up, the log says from when until when it misses something.
//
// Whatever is stored for the user goes first: a log makes way for it (makeRoom()).
namespace logs {

constexpr const char* kDir = "/logs";

void init();   // before the tasks start
void start();  // the task

// CAN task, as often as it likes, with the runtime it uses: takes a sample when it is time for one and the ECU sends something.
// Never of the demo.
void sample(const app::Runtime& rt, uint32_t runtimeGeneration, bool demo, uint32_t nowMs);

// ---- Any task, without waiting -----------------------------------------------------------------------------------------

// Starts or stops recording: from now, or as soon as the ECU sends something.
void record(bool on);
bool recording();
// Something is written now: a mark would be kept.
bool running();
// `text`: what it is about, "" for one by hand.
void mark(dash::LogMark::Kind kind, const std::string& text, uint32_t atMs);

// ---- The web server and the storage -----------------------------------------------------------------------------------------

struct Item {
    dash::LogEntry log;       // with the times that it has now
    size_t bytes = 0;
    bool running = false;     // it is still written
    bool recording = false;
};
struct Status {
    bool ready = false;       // the folder has been read
    bool off = false;         // safe mode, or a storage that does not open
    bool running = false;
    bool recording = false;
    bool full = false;        // no room to write at all
    std::vector<Item> items;  // the newest first
    uint32_t next = 0;        // the one that goes first when there is no room for a recorded one; 0: none
    uint32_t drive = 0;       // the one of now; 0: nothing was logged since the start
    size_t kept = 0;          // bytes of what was recorded or saved
    size_t most = 0;          // and may be, as there is room now
    size_t all = 0;           // with the automatic ones
    size_t free = 0;          // of the storage, with what the logs use
    std::vector<uint32_t> removed;  // recorded or saved, and gone as there was no room or there were too many: the last ones since the start
    uint32_t lostMs = 0;      // that writing could not keep up with, since the start
};
Status status();
// For the console's `stats`.
struct Work {
    uint32_t writes = 0, bytes = 0, longestMs = 0, mostWaiting = 0;
};
Work work();

// A log as a file, in pieces to `send` (false: stop). False when there is no such log.
bool read(uint32_t id, const std::function<bool(const uint8_t*, size_t)>& send);
// Keeps an automatic log: of the drive of now, what it has so far. False when there is no such log, or it is kept already.
bool save(uint32_t id);
bool remove(uint32_t id);

// Whether so many bytes can be free, if it has to be without any log. Takes nothing away: for an upload that has yet to come.
bool canMakeRoom(size_t bytes);
// Right before something of the user is stored, and once it is known to be good: whether so many bytes are free, once the logs
// that have to have made way. When it would not fit without any log either, they all stay. `gone` gets the numbers of those
// that went: whoever says that nothing was changed has to name them.
bool makeRoom(size_t bytes, std::vector<uint32_t>& gone);
// While something large is stored: the logs count the free room again once it is there, or is gone again. makeRoom() lets them
// count as well, but that can come halfway, and then the rest of the file still looks like room for a log.
struct RoomChanges {
    RoomChanges() = default;
    ~RoomChanges();
    RoomChanges(const RoomChanges&) = delete;
    RoomChanges& operator=(const RoomChanges&) = delete;
};
// So much more can be stored than is free now.
size_t bytesToGive();

// Before a restart: writes what is waiting.
void finish();

}  // namespace logs
