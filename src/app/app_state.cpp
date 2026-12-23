#include "app_state.h"

#include <cstdarg>

#include "dashcore/ms_time.h"

namespace app {

dash::ValueTable values(kSlotCount + dash::kMaxOwnValues);
dash::Latest<dash::MotionReading> motion;
dash::FrameStats frameStats(512, 1000);  // room for 384 IDs
SemaphoreHandle_t statsMutex = nullptr;
QueueHandle_t rawLogQueue = nullptr;
Status status;
Requests requests;

namespace {
DeviceConfig sharedConfig;
SemaphoreHandle_t configMutex = nullptr;
std::atomic<bool> configDirty{false};
std::atomic<uint32_t> configChangedMs{0};
constexpr uint32_t kConfigQuietMs = 2000;
QueueHandle_t logLineQueue = nullptr;
constexpr UBaseType_t kRawLogQueueLength = 512;
constexpr UBaseType_t kLogLineQueueLength = 32;

struct LogLine {
    char text[kLogLineLen];
};
}  // namespace

bool framesComeIn(uint32_t nowMs) {
    return status.anyFrame.load() && dash::msAge(nowMs, status.lastFrameMs.load()) <= kStaleAfterMs;
}

bool readFresh(int slot, uint32_t nowMs, float& value) {
    if (slot < 0) return false;
    const dash::ValueReading r = values.read(size_t(slot), nowMs, kStaleAfterMs);
    value = r.value;
    return r.state == dash::ValueState::Fresh;
}

void init(const DeviceConfig& initial) {
    sharedConfig = initial;
    configMutex = xSemaphoreCreateMutex();
    statsMutex = xSemaphoreCreateMutex();
    // Of 5 KB each, and only for tasks: in PSRAM. Internal RAM is what Wi-Fi and the stacks need.
    rawLogQueue = xQueueCreateWithCaps(kRawLogQueueLength, sizeof(dash::CanFrame), MALLOC_CAP_SPIRAM);
    logLineQueue = xQueueCreateWithCaps(kLogLineQueueLength, sizeof(LogLine), MALLOC_CAP_SPIRAM);
    configASSERT(configMutex && statsMutex && rawLogQueue && logLineQueue);
}

void logf(const char* fmt, ...) {
    LogLine line;
    va_list args;
    va_start(args, fmt);
    vsnprintf(line.text, sizeof line.text, fmt, args);
    va_end(args);
    if (logLineQueue == nullptr || xQueueSend(logLineQueue, &line, 0) != pdTRUE) {
        status.logDrops.fetch_add(1);
    }
}

bool popLogLine(char* buf, size_t len) {
    LogLine line;
    if (logLineQueue == nullptr || xQueueReceive(logLineQueue, &line, 0) != pdTRUE) return false;
    strlcpy(buf, line.text, len);
    return true;
}

DeviceConfig getConfig() {
    const Lock lock(configMutex);
    return sharedConfig;
}

bool updateConfig(const std::function<void(DeviceConfig&)>& change) {
    DeviceConfig copy;
    {
        const Lock lock(configMutex);
        change(sharedConfig);
        copy = sharedConfig;
        configDirty.store(false);  // the copy includes earlier changes that waited
    }
    return config::save(copy);
}

void updateConfigLater(const std::function<void(DeviceConfig&)>& change) {
    {
        const Lock lock(configMutex);
        change(sharedConfig);
    }
    configChangedMs.store(millis());
    configDirty.store(true);
}

void flushConfig(uint32_t nowMs) {
    if (!configDirty.load() || !dash::msElapsed(nowMs, configChangedMs.load(), kConfigQuietMs)) return;
    configDirty.store(false);
    if (!config::save(getConfig())) logf("[config] could not save device.json");
}

void requestRestart(uint32_t delayMs) {
    requests.restartAtMs.store((millis() + delayMs) | 1u);  // 0 means none
}

const char* canStateName(CanState s) {
    switch (s) {
        case CanState::Stopped: return "stopped";
        case CanState::Detecting: return "detecting";
        case CanState::Running: return "running";
        case CanState::ListenOnly: return "listen-only";
        case CanState::Errors: return "errors";
        case CanState::BusOff: return "bus-off";
        case CanState::Failed: return "failed";
    }
    return "?";
}

}  // namespace app
