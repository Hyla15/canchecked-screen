#include "update_end.h"

#include <freertos/FreeRTOS.h>
#include <freertos/event_groups.h>

namespace app {
namespace {

constexpr EventBits_t kEnded = 1;
EventGroupHandle_t events = nullptr;

}  // namespace

void initUpdateEnd() { events = xEventGroupCreate(); }

void updateEnded() {
    if (events != nullptr) xEventGroupSetBits(events, kEnded);
}

void waitForUpdateEnd(uint32_t mostMs) {
    if (events == nullptr) return;
    xEventGroupClearBits(events, kEnded);
    xEventGroupWaitBits(events, kEnded, pdTRUE, pdTRUE, pdMS_TO_TICKS(mostMs));
}

}  // namespace app
