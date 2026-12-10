#include "boot_screen.h"

#include <Arduino.h>
#include <esp_system.h>

#include <algorithm>
#include <string>

#include "app/app_state.h"
#include "generated/boot_anims.h"
#include "input/nav_input.h"

namespace bootscreen {
namespace {

const char* resetName(esp_reset_reason_t r) {
    switch (r) {
        case ESP_RST_PANIC: return "crash";
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT: return "watchdog reset";
        case ESP_RST_BROWNOUT: return "brownout (low supply voltage)";
        default: return "reset";
    }
}

struct Painter {
    lgfx::LGFX_Sprite* sprite;
    int scale;
};

void paintRun(uint16_t x, uint16_t y, uint16_t len, uint16_t rgb565, void* ctx) {
    const Painter* p = static_cast<const Painter*>(ctx);
    p->sprite->fillRect(x * p->scale, y * p->scale, len * p->scale, p->scale, rgb565);
}

}  // namespace

const uint8_t* animationData(dash::StartupAnimation a, size_t& size) {
    switch (a) {
        case dash::StartupAnimation::Raccoon:
            size = bootanims::k_raccoon_size;
            return bootanims::k_raccoon;
        case dash::StartupAnimation::Cat:
            size = bootanims::k_cat_size;
            return bootanims::k_cat;
        case dash::StartupAnimation::Monkey:
            size = bootanims::k_monkey_size;
            return bootanims::k_monkey;
        case dash::StartupAnimation::Off: break;
    }
    size = 0;
    return nullptr;
}

bool resetAllowsAnimation() {
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON:
        case ESP_RST_SW:
        case ESP_RST_EXT:
        case ESP_RST_USB:
        case ESP_RST_UNKNOWN: return true;
        default: return false;
    }
}

void play(DisplayDriver& display, const dash::StartupConfig& cfg) {
    if (cfg.animation == dash::StartupAnimation::Off || !display.ready()) return;
    if (!resetAllowsAnimation()) {
        app::logf("[display] no startup animation after a %s", resetName(esp_reset_reason()));
        return;
    }
    size_t size = 0;
    const uint8_t* data = animationData(cfg.animation, size);
    static dash::BootAnim anim;  // off the task stack (the palette is 512 bytes)
    std::string err;
    if (data == nullptr || !dash::parseBootAnim(data, size, anim, err)) {
        app::logf("[display] startup animation unusable: %s", err.c_str());
        return;
    }

    // As large as whole pixels allow, centred; the panel wants even windows.
    const Viewport& vp = display.viewport();
    const int scale = std::min(vp.width() / anim.width, vp.height() / anim.height);
    if (scale < 1) return;
    Rect area;
    area.w = int16_t((anim.width * scale) & ~1);
    area.h = int16_t((anim.height * scale) & ~1);
    area.x = int16_t(((vp.width() - area.w) / 2) & ~1);
    area.y = int16_t(((vp.height() - area.h) / 2) & ~1);
    lgfx::LGFX_Sprite sprite;
    if (!display.createSprite(sprite, area.w, area.h, true)) {
        app::logf("[display] no memory for the startup animation");
        return;
    }
    Painter painter{&sprite, scale};
    display.fill(0x0000);

    const uint32_t start = millis();
    const uint32_t durationMs = uint32_t(cfg.seconds) * 1000;
    TickType_t last = xTaskGetTickCount();
    uint16_t frame = 0;
    while (millis() - start < durationMs) {
        dash::NavAction action;
        if (input::poll(action)) break;  // skipped
        if (!dash::decodeBootAnimFrame(anim, frame, paintRun, &painter)) {
            app::logf("[display] startup animation: frame %u is broken", unsigned(frame));
            break;
        }
        display.push(sprite, area);
        frame = uint16_t((frame + 1) % anim.frameCount);
        vTaskDelayUntil(&last, pdMS_TO_TICKS(anim.frameMs));
    }
    sprite.deleteSprite();
    display.fill(0x0000);  // the page fills its own background next
}

}  // namespace bootscreen
