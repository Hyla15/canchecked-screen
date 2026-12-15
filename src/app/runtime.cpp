#include "runtime.h"

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <atomic>

#include "app/app_state.h"
#include "app/safe_mode.h"
#include "dashcore/ms_time.h"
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

std::shared_ptr<const Runtime> current;
std::atomic<uint32_t> generation{0};
uint32_t profileGeneration = 0;  // under reloadMutex

std::atomic<bool> pagePending{false};
std::atomic<uint32_t> pageChangedMs{0};

void publish(std::shared_ptr<const Runtime> rt) {
    xSemaphoreTake(publishMutex(), portMAX_DELAY);
    current = std::move(rt);
    xSemaphoreGive(publishMutex());
    generation.fetch_add(1);
}

dash::ScreenConfig loadScreen(std::vector<std::string>& warnings) {
    std::string text;
    if (!storage::readFile(kScreenPath, text)) return dash::defaultScreenConfig();
    dash::ScreenConfig cfg;
    std::string err;
    if (!dash::parseScreenConfig(text.data(), text.size(), cfg, warnings, err)) {
        warnings.push_back(err + "; using the default screen");
        return dash::defaultScreenConfig();
    }
    return cfg;
}

bool reloadLocked(std::string& err) {
    auto rt = std::make_shared<Runtime>();
    const bool safe = safeMode();  // the standard screen and the built-in profile
    rt->screen = safe ? dash::defaultScreenConfig() : loadScreen(rt->screenWarnings);
    profiles::LoadResult lr;
    if (!profiles::loadActive(rt->screen.sources(), kSlotCount, rt->profile, lr, err, safe)) {
        return false;
    }
    rt->profileFromSeed = lr.fromSeed;
    rt->profileProblem = lr.problem;
    rt->profileGeneration = ++profileGeneration;

    if (lr.fromSeed) logf("[profile] %s Using the built-in copy.", lr.problem.c_str());
    for (const std::string& w : rt->screenWarnings) logf("[screen] %s", w.c_str());
    for (const std::string& w : rt->profile.warnings) logf("[profile] %s", w.c_str());
    logf("[profile] %s: %u values, %u signals in %u messages, CAN %lu kbit/s %s",
         rt->profile.meta.name.c_str(), unsigned(rt->profile.catalog.size()),
         unsigned(rt->profile.table.entryCount()), unsigned(rt->profile.table.messageCount()),
         (unsigned long)(rt->profile.meta.bitrate / 1000),
         rt->profile.meta.autoBitrate ? "(auto)" : "(fixed)");
    publish(std::move(rt));
    return true;
}

bool sameSources(const std::vector<dash::ValueSource>& a, const std::vector<dash::ValueSource>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (!(a[i] == b[i])) return false;
    }
    return true;
}

bool writeScreen(const dash::ScreenConfig& cfg) {
    return storage::writeFileAtomic(kScreenPath, dash::serializeScreenConfig(cfg));
}

}  // namespace

std::shared_ptr<const Runtime> runtime() {
    xSemaphoreTake(publishMutex(), portMAX_DELAY);
    std::shared_ptr<const Runtime> copy = current;
    xSemaphoreGive(publishMutex());
    return copy;
}

uint32_t runtimeGeneration() { return generation.load(); }

bool readStoredScreen(std::string& text) { return storage::readFile(kScreenPath, text); }

bool reloadRuntime(std::string& err) {
    xSemaphoreTake(reloadMutex(), portMAX_DELAY);
    bool ok = reloadLocked(err);
    if (!ok && !runtime()) {
        // Nothing usable at all: publish an empty runtime so the tasks still run (the
        // screen shows the CAN status, serial logging and the console keep working).
        auto empty = std::make_shared<Runtime>();
        empty->screen = dash::defaultScreenConfig();
        empty->profileProblem = err;
        empty->profileGeneration = ++profileGeneration;
        publish(std::move(empty));
    }
    xSemaphoreGive(reloadMutex());
    return ok;
}

bool changeProfiles(const std::function<bool(std::string& err)>& change, bool reload, std::string& err) {
    xSemaphoreTake(reloadMutex(), portMAX_DELAY);
    bool ok = change(err);
    if (ok && reload) {
        leaveSafeMode();
        ok = reloadLocked(err);
    }
    xSemaphoreGive(reloadMutex());
    return ok;
}

bool saveScreen(const dash::ScreenConfig& cfg, std::string& err, std::vector<std::string>* warnings) {
    xSemaphoreTake(reloadMutex(), portMAX_DELAY);
    bool ok = writeScreen(cfg);
    if (!ok) {
        err = "The screen settings could not be saved (/config/display.json).";
    } else {
        pagePending.store(false);  // the active page is in the file now
        const bool wasSafe = safeMode();
        leaveSafeMode();
        const std::shared_ptr<const Runtime> cur = runtime();
        if (!wasSafe && cur && sameSources(cur->screen.sources(), cfg.sources())) {
            // Same values to decode: keep the profile and the value slots.
            auto rt = std::make_shared<Runtime>(*cur);
            rt->screen = cfg;
            rt->screenWarnings.clear();
            publish(std::move(rt));
        } else {
            ok = reloadLocked(err);
        }
    }
    if (ok && warnings) {
        const std::shared_ptr<const Runtime> rt = runtime();
        *warnings = rt->screenWarnings;
        warnings->insert(warnings->end(), rt->profile.warnings.begin(), rt->profile.warnings.end());
    }
    xSemaphoreGive(reloadMutex());
    return ok;
}

bool showPage(uint8_t index) {
    // The display task calls this; do not let it wait long behind a profile reload.
    if (xSemaphoreTake(reloadMutex(), pdMS_TO_TICKS(100)) != pdTRUE) return false;
    bool ok = false;
    const std::shared_ptr<const Runtime> cur = runtime();
    if (cur && index < cur->screen.pages.size()) {
        ok = true;
        if (cur->screen.activePage != index) {
            auto rt = std::make_shared<Runtime>(*cur);
            rt->screen.activePage = index;
            publish(std::move(rt));
            pageChangedMs.store(millis());
            pagePending.store(true);
        }
    }
    xSemaphoreGive(reloadMutex());
    return ok;
}

void flushPendingSaves(uint32_t nowMs) {
    flushConfig(nowMs);
    if (safeMode()) {
        pagePending.store(false);  // the standard screen is shown: never write it over yours
        return;
    }
    if (!pagePending.load() || !dash::msElapsed(nowMs, pageChangedMs.load(), kQuietBeforeSaveMs)) return;
    if (xSemaphoreTake(reloadMutex(), 0) != pdTRUE) return;  // busy: next time
    if (pagePending.exchange(false)) {
        const std::shared_ptr<const Runtime> rt = runtime();
        if (rt && !writeScreen(rt->screen)) logf("[screen] could not save the active page");
    }
    xSemaphoreGive(reloadMutex());
}

}  // namespace app
