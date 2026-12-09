#include "runtime.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <atomic>

#include "app/app_state.h"
#include "storage/fs_util.h"
#include "storage/profile_store.h"

namespace app {
namespace {

constexpr const char* kScreenPath = "/config/display.json";

SemaphoreHandle_t publishMutex() {
    static SemaphoreHandle_t m = xSemaphoreCreateMutex();
    return m;
}

// Serializes reloads (console now, web server in phase 3).
SemaphoreHandle_t reloadMutex() {
    static SemaphoreHandle_t m = xSemaphoreCreateMutex();
    return m;
}

std::shared_ptr<const Runtime> current;
std::atomic<uint32_t> generation{0};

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
    rt->screen = loadScreen(rt->screenWarnings);
    profiles::LoadResult lr;
    if (!profiles::loadActive(rt->screen.sources(), kSlotCount, rt->profile, lr, err)) {
        return false;
    }
    rt->profileFromSeed = lr.fromSeed;
    rt->profileProblem = lr.problem;

    if (lr.fromSeed) logf("[profile] %s; using the built-in copy", lr.problem.c_str());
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

}  // namespace

std::shared_ptr<const Runtime> runtime() {
    xSemaphoreTake(publishMutex(), portMAX_DELAY);
    std::shared_ptr<const Runtime> copy = current;
    xSemaphoreGive(publishMutex());
    return copy;
}

uint32_t runtimeGeneration() { return generation.load(); }

bool reloadRuntime(std::string& err) {
    xSemaphoreTake(reloadMutex(), portMAX_DELAY);
    bool ok = reloadLocked(err);
    if (!ok && !runtime()) {
        // Nothing usable at all: publish an empty runtime so the tasks still run (the
        // screen shows the CAN status, serial logging and the console keep working).
        auto empty = std::make_shared<Runtime>();
        empty->screen = dash::defaultScreenConfig();
        empty->profileProblem = err;
        publish(std::move(empty));
    }
    xSemaphoreGive(reloadMutex());
    return ok;
}

bool saveScreen(const dash::ScreenConfig& cfg, std::string& err) {
    xSemaphoreTake(reloadMutex(), portMAX_DELAY);
    bool ok = storage::writeFileAtomic(kScreenPath, dash::serializeScreenConfig(cfg));
    if (!ok) err = "cannot write /config/display.json";
    if (ok) ok = reloadLocked(err);
    xSemaphoreGive(reloadMutex());
    return ok;
}

}  // namespace app
