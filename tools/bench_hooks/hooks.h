// For the bench only, and never part of the firmware: tools/bench_hooks/apply.py copies this into a worktree
// of its own and hooks it in there.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

namespace bench {

// `btrial on`: the screen settings come from memory, and saving them does nothing.
extern std::atomic<bool> trialOn;
extern std::string trial;
extern std::atomic<size_t> taken;  // `btake`: as if this much more of the storage was in use

bool openFor(uint32_t peer);  // `bopen`: this address gets the web page as on the own Wi-Fi
bool simProfile();  // a trial is on, or `bboot me442` was asked for: the ECU that the simulator plays is the active profile

size_t extmem(size_t built);  // `bext`: what malloc() takes from PSRAM is larger than this
void started();                                                   // first thing in setup()
void strip(const uint16_t* px, int x, int y, int w, int h);       // what goes to the panel
bool drawAgain();                                                 // `bshadow`: everything on the page once more, for the copy
void flushed();                                                   // a whole update of the page did
void updated(uint32_t startUs, uint32_t tookUs);                  // the display task's round
void alarm(const std::string& text, uint32_t nowMs);              // one that begins, `bsay on`
extern std::atomic<uint32_t> writes;                              // pieces of a log that were written
bool command(const char* name, char* a1, char* a2);

}  // namespace bench
