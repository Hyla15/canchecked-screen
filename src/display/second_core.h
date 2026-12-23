#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "dashcore/shared_work.h"

// Lets the core that has the network help the display task with its drawing. When the network keeps that
// core busy, the display task does it all itself.
class SecondCore : public dash::SharedWork {
public:
    // Starts the task that helps. Without memory for it nothing is shared, and all goes on.
    void begin();

private:
    static void run(void* self);
    void wake() override {
        if (task_ != nullptr) xTaskNotifyGive(task_);
    }

    TaskHandle_t task_ = nullptr;
};
