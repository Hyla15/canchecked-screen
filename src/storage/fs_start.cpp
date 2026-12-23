#include "fs_start.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <esp_attr.h>
#include <esp_partition.h>

#include <atomic>

#include "dashcore/rtc_count.h"

namespace storage {
namespace {

constexpr const char* kPartitionLabel = "littlefs";
constexpr const char* kMountPoint = "/littlefs";
constexpr uint8_t kMaxOpenFiles = 10;

// The note that the storage has been opened, in NVS: outside LittleFS, so it is still there when that
// is damaged. An update leaves it alone; erasing the whole flash memory takes both.
constexpr const char* kSpace = "dash";
constexpr const char* kNote = "storageOpened";

dash::StorageStart found = dash::StorageStart::Damaged;

RTC_NOINIT_ATTR dash::RtcCount rtcFailStart;

bool open() { return LittleFS.begin(/*formatOnFail=*/false, kMountPoint, kMaxOpenFiles, kPartitionLabel); }

// Also true when the note cannot be read: then it is not known.
bool openedBefore() {
    Preferences p;
    const bool before = !p.begin(kSpace, false) || p.getBool(kNote, false);
    p.end();
    return before;
}

void noteOpened() {
    Preferences p;
    if (!p.begin(kSpace, false) || p.putBool(kNote, true) == 0) log_w("the note about the storage could not be saved");
    p.end();
}

// Also true when the partition cannot be read, or is not there.
bool hasFileSystem() {
    const esp_partition_t* p =
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, kPartitionLabel);
    if (p == nullptr) return true;
    for (size_t block = 0; block < 2; ++block) {
        uint8_t start[dash::kLittleFsStartBytes];
        if (esp_partition_read(p, block * dash::kLittleFsBlockBytes, start, sizeof start) != ESP_OK ||
            dash::isLittleFsStart(start, sizeof start)) {
            return true;
        }
    }
    return false;
}

bool testFails() {
    const bool fails = rtcFailStart.valid() && rtcFailStart.count > 0;
    rtcFailStart.set(0);
    return fails;
}

}  // namespace

dash::StorageStart begin(bool leaveClosed) {
    dash::StorageSigns signs;
    signs.openedBefore = openedBefore();
    if (testFails() || leaveClosed) {
        found = dash::StorageStart::Damaged;
        return found;
    }
    // Once more when it fails: the voltage is low while the engine is started.
    signs.opens = open();
    if (!signs.opens) {
        delay(100);
        signs.opens = open();
    }
    if (!signs.opens) signs.hasFileSystem = hasFileSystem();
    found = dash::storageStart(signs);
    if (found == dash::StorageStart::New && !(LittleFS.format() && open())) found = dash::StorageStart::Damaged;
    if (ready() && !signs.openedBefore) noteOpened();
    return found;
}

dash::StorageStart started() { return found; }

bool erase(std::string& err) {
    static std::atomic<bool> busy{false};
    if (ready()) {
        err = "The storage works, so there is no need to erase it.";
        return false;
    }
    if (busy.exchange(true)) {
        err = "The storage is being erased already.";
        return false;
    }
    const bool ok = LittleFS.format() && open();
    LittleFS.end();  // nothing of this start must be saved in it
    if (!ok) err = "The storage could not be erased: the flash memory of the board may be broken.";
    busy.store(false);
    return ok;
}

void failNextStart() { rtcFailStart.set(1); }

}  // namespace storage
