#pragma once

#include <freertos/FreeRTOS.h>

#include "dashcore/nav.h"

// Queue of navigation actions (dash::NavAction) for the display task. Every input posts
// here: the web interface now, a rotary/push knob and touch later.
namespace input {

void init();

// From a task. Returns false when the queue is full (the action is dropped).
bool post(dash::NavAction action);

// From an interrupt handler (for a knob).
bool postFromIsr(dash::NavAction action, BaseType_t* higherPriorityTaskWoken);

// Takes the next action, without waiting. False when there is none.
bool poll(dash::NavAction& out);

}  // namespace input
