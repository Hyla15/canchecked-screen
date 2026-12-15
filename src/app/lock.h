#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace app {

// Holds a mutex until the end of the block. With a time to wait it may come out empty-handed:
//   if (const app::Lock lock{app::statsMutex, pdMS_TO_TICKS(5)}) { ... }
class Lock {
public:
    explicit Lock(SemaphoreHandle_t mutex, TickType_t wait = portMAX_DELAY)
        : mutex_(xSemaphoreTake(mutex, wait) == pdTRUE ? mutex : nullptr) {}
    ~Lock() {
        if (mutex_ != nullptr) xSemaphoreGive(mutex_);
    }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;

    explicit operator bool() const { return mutex_ != nullptr; }

private:
    SemaphoreHandle_t mutex_;
};

}  // namespace app
