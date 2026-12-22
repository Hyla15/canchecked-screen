#include "short_starts.h"

#include <Preferences.h>

#include "app/app_state.h"
#include "app/safe_mode.h"
#include "dashcore/ms_time.h"
#include "dashcore/short_starts.h"
#include "storage/fs_start.h"

namespace app {
namespace {

constexpr const char* kSpace = "dash";
constexpr const char* kKey = "shortStarts";

uint32_t stored = 0;
bool offers = false;
bool cleared = false;

void store(uint32_t count) {
    if (count == stored) return;
    Preferences p;
    if (p.begin(kSpace, false) && p.putUChar(kKey, uint8_t(count)) != 0) stored = count;
    p.end();
}

}  // namespace

void beginShortStarts() {
    Preferences p;
    if (p.begin(kSpace, true)) stored = p.getUChar(kKey, 0);
    p.end();
    const uint32_t count = dash::ShortStarts::countAfterReset(resetCause(), stored);
    // Without a storage every start makes a new password anyway.
    offers = storage::ready() && dash::ShortStarts::asks(resetCause(), count);
    store(count);
    if (count > 1) logf("[wifi] short start %lu in a row", (unsigned long)count);
}

bool offersNewPassword() { return offers; }

void shortStartsTick(uint32_t nowMs) {
    if (cleared || !dash::msElapsed(nowMs, 0, dash::ShortStarts::kShortMs)) return;
    cleared = true;
    store(0);
}

}  // namespace app
