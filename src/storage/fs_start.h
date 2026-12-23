#pragma once

#include <string>

#include "dashcore/storage_start.h"

// Opening the storage (LittleFS) at the start, and erasing it when the user says so. When it does not
// open, nothing is erased or saved: the dashboard runs with the standard settings, without a profile
// (which one was in use is not known) and only listens on the CAN bus.
namespace storage {

// Once, before anything is read. A new board gets its storage formatted (dash::storageStart). `leaveClosed`: as if it does not
// open, because the dashboard kept crashing (dash::SafeStage::NoStorage).
dash::StorageStart begin(bool leaveClosed);

// What begin() found.
dash::StorageStart started();

// Whether there is a storage to read from and save to.
inline bool ready() { return started() != dash::StorageStart::Damaged; }

// For the user, when it is not ready().
constexpr const char* kNotOpen = "The storage with your settings, profiles and pictures cannot be opened.";

// Formats a storage that does not open: all that is in it is lost. The user has said yes to that. It
// is used from the next start. False, with why, when it could not.
bool erase(std::string& err);

// Test (`test nostorage`): the next start, after a restart, acts as if the storage does not open.
void failNextStart();

}  // namespace storage
