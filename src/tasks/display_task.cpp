// Display task: owns the panel. The layout engine redraws only widgets whose content
// changed, at ~30 fps.

#include <Arduino.h>

#include "app/app_state.h"
#include "display/display_driver.h"
#include "display/layout_engine.h"
#include "tasks.h"

namespace tasks {
namespace {

constexpr uint32_t kFramePeriodMs = 33;

void displayTask(void*) {
    static DisplayDriver display;
    const DisplayConfig cfg = app::getConfig().display;

    if (!display.begin(cfg)) {
        app::logf("[display] init failed (panel %s). Check the pins with 'config'.",
                  panelTypeName(cfg.panel));
        vTaskDelete(nullptr);
        return;
    }
    app::logf("[display] %s (ID 0x%02X%s) %ux%u%s, rotation %u deg, offset %d,%d ready",
              panelTypeName(display.panel()), display.chipId(),
              cfg.panel == PanelType::Auto ? ", detected" : ", set in config", cfg.width, cfg.height,
              cfg.round ? " round" : "", cfg.rotation * 90u, display.offsetX(), display.offsetY());

    static LayoutEngine screen;
    screen.begin(display);

    TickType_t last = xTaskGetTickCount();
    for (;;) {
        const int16_t b = app::requests.brightness.exchange(-1);
        if (b >= 0) display.setBrightness(uint8_t(b));
        screen.update(millis());
        vTaskDelayUntil(&last, pdMS_TO_TICKS(kFramePeriodMs));
    }
}

}  // namespace

void startDisplay() {
    xTaskCreatePinnedToCore(displayTask, "display", 8192, nullptr, kDisplayPriority, nullptr,
                            kDisplayCore);
}

}  // namespace tasks
