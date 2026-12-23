#include "second_core.h"

#include "app/app_state.h"
#include "tasks/tasks.h"

void SecondCore::begin() {
    if (task_ != nullptr) return;
    if (xTaskCreatePinnedToCore(run, "draw_help", 5120, this, tasks::kDrawHelpPriority, &task_, tasks::kDrawHelpCore) != pdPASS) {
        task_ = nullptr;
        app::logf("[display] no memory for help from the other core");
    }
}

void SecondCore::run(void* self) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        static_cast<SecondCore*>(self)->help();
    }
}
