#pragma once

#include <cstdint>

// The moment right after an update of the screen. Nothing runs on either core while the flash memory is being
// written: up to 20 ms for each 4 KB that is erased. A write that starts here is over before the next update
// is due, or nearly; at any other moment most of them made one update take twice as long (measured, docs/roadmap.md).
namespace app {

// Before the tasks start.
void initUpdateEnd();
// Display task: an update is over.
void updateEnded();
// Any other task that is about to write regularly: waits for that moment, but not longer than this (there may
// be no screen).
void waitForUpdateEnd(uint32_t mostMs = 100);

}  // namespace app
