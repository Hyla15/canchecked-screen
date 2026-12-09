#include "nav_input.h"

#include <freertos/queue.h>

namespace input {
namespace {
QueueHandle_t queue = nullptr;
constexpr UBaseType_t kQueueLength = 16;
}  // namespace

void init() {
    if (queue == nullptr) queue = xQueueCreate(kQueueLength, sizeof(dash::NavAction));
}

bool post(dash::NavAction action) {
    return queue != nullptr && xQueueSend(queue, &action, 0) == pdTRUE;
}

bool postFromIsr(dash::NavAction action, BaseType_t* higherPriorityTaskWoken) {
    return queue != nullptr && xQueueSendFromISR(queue, &action, higherPriorityTaskWoken) == pdTRUE;
}

bool poll(dash::NavAction& out) {
    return queue != nullptr && xQueueReceive(queue, &out, 0) == pdTRUE;
}

}  // namespace input
