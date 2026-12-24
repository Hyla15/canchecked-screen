#include "runtime.h"

#include <Arduino.h>

#include <atomic>

#include "app/app_state.h"
#include "app/lock.h"
#include "app/logs.h"
#include "app/safe_mode.h"
#include "dashcore/ms_time.h"
#include "dashcore/upload_room.h"
#include "storage/fs_start.h"
#include "storage/fs_util.h"
#include "storage/profile_store.h"

namespace app {
namespace {

constexpr const char* kScreenPath = "/config/display.json";
constexpr uint32_t kQuietBeforeSaveMs = 2000;

SemaphoreHandle_t publishMutex() {
    static SemaphoreHandle_t m = xSemaphoreCreateMutex();
    return m;
}

// Serializes reloads and screen saves (console, web server, display task).
SemaphoreHandle_t reloadMutex() {
    static SemaphoreHandle_t m = xSemaphoreCreateMutex();
    return m;
}

// Where the two numbers begin: another place at every start. To the web page the same number means that nothing changed, and one
// that stayed open while the dashboard restarted would otherwise meet the numbers that it had, with other pages or another
// profile behind them.
uint32_t firstNumber() { return esp_random() >> 8; }

std::shared_ptr<const Runtime> current;
std::atomic<uint32_t> generation{firstNumber()};
uint32_t profileGeneration = firstNumber();  // under reloadMutex

std::atomic<bool> pagePending{false};
std::atomic<uint32_t> pageChangedMs{0};
std::atomic<int> ruleShowing{-1};

void publish(std::shared_ptr<const Runtime> rt) {
    {
        const Lock lock(publishMutex());
        current = std::move(rt);
    }
    generation.fetch_add(1);
}

dash::FoundScreen loadScreen(std::vector<std::string>& warnings) {
    std::string text;
    const storage::Found found = storage::readOwnFile(kScreenPath, text);
    return dash::screenFromFile(found != storage::Found::No, found == storage::Found::Yes ? &text : nullptr, warnings);
}

void reloadLocked() {
    auto rt = std::make_shared<Runtime>();
    const dash::SafeStage safe = safeStage();
    if (safe >= dash::SafeStage::NoValues) {
        rt->screen = dash::defaultScreenConfig();
        rt->profileProblem = "Safe mode: the profile is not read, because the dashboard kept crashing.";
        rt->notice = "Safe mode: no values";
    } else {
        dash::FoundScreen found = loadScreen(rt->screenWarnings);
        rt->screen = std::move(found.config);
        rt->screenUnread = found.unread;
        if (found.unread) rt->notice = "Settings error: no alerts";
        if (safe != dash::SafeStage::Off) rt->screen = dash::safeScreenConfig(rt->screen);
        if (!profiles::loadActive(rt->screen.sources(), kSlotCount, rt->profile, rt->profileFromSeed, rt->profileProblem)) {
            rt->profile = dash::ProfileRuntime{};
            rt->notice = "Profile error: no values";
        }
    }
    dash::addOwnValues(rt->profile.catalog, rt->screen.differences, rt->profile.warnings);
    if (!storage::ready()) rt->notice = "Storage error: no values";
    // The values of it can be others than the user made them.
    if (rt->profileFromSeed && rt->notice.empty()) rt->notice = "Profile error: built-in copy";
    rt->profileGeneration = ++profileGeneration;
    if (const std::shared_ptr<const Runtime> cur = runtime()) rt->pageChoice = cur->pageChoice;

    for (const std::string& w : rt->screenWarnings) logf("[screen] %s", w.c_str());
    if (!rt->hasProfile()) {
        logf("[profile] %s NO VALUES are decoded.", rt->profileProblem.c_str());
        publish(std::move(rt));
        return;
    }
    if (rt->profileFromSeed) logf("[profile] %s Using its built-in copy.", rt->profileProblem.c_str());
    for (const std::string& w : rt->profile.warnings) logf("[profile] %s", w.c_str());
    logf("[profile] %s: %u values, %u signals in %u messages, CAN %lu kbit/s %s",
         rt->profile.meta.name.c_str(), unsigned(rt->profile.catalog.fromCan()),
         unsigned(rt->profile.table.entryCount()), unsigned(rt->profile.table.messageCount()),
         (unsigned long)(rt->profile.meta.bitrate / 1000),
         rt->profile.meta.autoBitrate ? "(auto)" : "(fixed)");
    publish(std::move(rt));
}

bool writeScreen(const dash::ScreenConfig& cfg) {
    return storage::writeFileAtomic(kScreenPath, dash::serializeScreenConfig(cfg));
}

}  // namespace

std::shared_ptr<const Runtime> runtime() {
    const Lock lock(publishMutex());
    return current;
}

uint32_t runtimeGeneration() { return generation.load(); }

bool readStoredScreen(std::string& text) { return storage::readFile(kScreenPath, text); }

bool reloadRuntime(std::string& err) {
    const Lock lock(reloadMutex());
    reloadLocked();
    const std::shared_ptr<const Runtime> rt = runtime();
    if (!rt->hasProfile()) err = rt->profileProblem;
    return rt->hasProfile();
}

bool changeProfiles(const std::function<bool(std::string& err)>& change, bool reload, std::string& err) {
    const Lock lock(reloadMutex());
    const bool ok = change(err);
    storage::contentsChanged();
    if (ok && reload) {
        leaveSafeMode();
        reloadLocked();
    }
    return ok;
}

bool saveScreen(const dash::ScreenConfig& cfg, std::string& err, std::vector<std::string>* warnings) {
    const Lock lock(reloadMutex());
    std::vector<uint32_t> gone;
    bool ok = writeScreen(cfg);
    if (!ok) {
        // Looking how much room there is takes long, so only now: a log makes way for it.
        const size_t needed = dash::serializeScreenConfig(cfg).size() + storage::kSpareBytes;
        const bool room = logs::makeRoom(needed, gone);
        ok = room && writeScreen(cfg);
        if (!ok) err = dash::joined(room ? "The screen settings could not be saved (/config/display.json)." : storage::noRoomMessage(), dash::logsGoneText(gone));
    }
    if (ok) {
        pagePending.store(false);  // the active page is in the file now
        const bool wasSafe = safeMode();
        leaveSafeMode();
        const std::shared_ptr<const Runtime> cur = runtime();
        if (!wasSafe && cur && !cur->screenUnread && cur->screen.sameSources(cfg)) {
            // Same values to decode: keep the profile and the value slots.
            auto rt = std::make_shared<Runtime>(*cur);
            rt->screen = cfg;
            rt->screenWarnings.clear();
            publish(std::move(rt));
        } else {
            reloadLocked();
        }
    }
    if (ok && warnings) {
        const std::shared_ptr<const Runtime> rt = runtime();
        *warnings = rt->screenWarnings;
        if (!gone.empty()) warnings->push_back(dash::logsGoneText(gone));
        if (!rt->hasProfile()) warnings->push_back(rt->profileProblem);
        warnings->insert(warnings->end(), rt->profile.warnings.begin(), rt->profile.warnings.end());
    }
    return ok;
}

bool showPage(uint8_t index, uint32_t waitMs) {
    const Lock lock(reloadMutex(), pdMS_TO_TICKS(waitMs));
    if (!lock) return false;
    bool ok = false;
    const std::shared_ptr<const Runtime> cur = runtime();
    if (cur && index < cur->screen.pages.size()) {
        ok = true;
        const bool other = cur->screen.activePage != index;
        if (other || !cur->screen.pageRules.empty()) {
            auto rt = std::make_shared<Runtime>(*cur);
            rt->screen.activePage = index;
            ++rt->pageChoice;
            ruleShowing.store(-1);
            publish(std::move(rt));
        }
        if (other) {
            pageChangedMs.store(millis());
            pagePending.store(true);
        }
    }
    return ok;
}

void ruleShows(int rule) { ruleShowing.store(rule); }

int showingRule(const Runtime& rt) {
    const int rule = ruleShowing.load();
    return rule >= 0 && size_t(rule) < rt.screen.pageRules.size() ? rule : -1;
}

uint8_t shownPage(const Runtime& rt) {
    const int rule = showingRule(rt);
    return rule < 0 ? rt.screen.activePage : rt.screen.pageRules[size_t(rule)].page;
}

void flushPendingSaves(uint32_t nowMs) {
    flushConfig(nowMs);
    if (safeMode()) {
        pagePending.store(false);  // the standard screen is shown: never write it over yours
        return;
    }
    if (!pagePending.load() || !dash::msElapsed(nowMs, pageChangedMs.load(), kQuietBeforeSaveMs)) return;
    const Lock lock(reloadMutex(), 0);
    if (!lock) return;  // busy: next time
    if (pagePending.exchange(false)) {
        const std::shared_ptr<const Runtime> rt = runtime();
        if (rt && !rt->screenUnread && !writeScreen(rt->screen)) {
            logf("[screen] could not save the active page; trying again later");
            pageChangedMs.store(nowMs + kSaveAgainMs);
            pagePending.store(true);
        }
    }
}

}  // namespace app
