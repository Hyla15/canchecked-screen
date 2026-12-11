#include "boot_screen.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <esp_heap_caps.h>
#include <esp_system.h>

#include <algorithm>
#include <memory>
#include <string>

#include "app/app_state.h"
#include "dashcore/ms_time.h"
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

// Collects a row of the animation, enlarged, and sends it to the sprite when it is complete:
// one call per screen row instead of one per run, which matters for a photo at full size.
struct Painter {
    lgfx::LGFX_Sprite* sprite;
    int scale;
    uint16_t width;  // of the animation
    uint16_t* row;   // width * scale pixels
};

void paintRun(uint16_t x, uint16_t y, uint16_t len, uint16_t rgb565, void* ctx) {
    const Painter* p = static_cast<const Painter*>(ctx);
    std::fill(p->row + x * p->scale, p->row + (x + len) * p->scale, rgb565);
    if (x + len < p->width) return;
    const int w = p->width * p->scale;
    // RGB565 as the CPU stores it (a plain uint16_t* would be read byte-swapped).
    const auto* pixels = reinterpret_cast<const lgfx::rgb565_t*>(p->row);
    for (int k = 0; k < p->scale; ++k) p->sprite->pushImage(0, y * p->scale + k, w, 1, pixels);
}

struct PsramFree {
    void operator()(uint8_t* p) const { heap_caps_free(p); }
};
using PsramBytes = std::unique_ptr<uint8_t, PsramFree>;

// Reads the uploaded animation into PSRAM. Empty when there is none or it cannot be read.
PsramBytes loadCustom(size_t& size) {
    size = 0;
    File f = LittleFS.open(kCustomPath, "r");
    if (!f || f.isDirectory()) {
        app::logf("[display] no startup picture uploaded");
        return PsramBytes();
    }
    const size_t len = f.size();
    if (len == 0 || len > kCustomMaxBytes) {
        app::logf("[display] startup picture has a bad size (%u bytes)", unsigned(len));
        return PsramBytes();
    }
    PsramBytes data(static_cast<uint8_t*>(heap_caps_malloc(len, MALLOC_CAP_SPIRAM)));
    if (!data || f.read(data.get(), len) != len) {
        app::logf("[display] startup picture could not be read");
        return PsramBytes();
    }
    size = len;
    return data;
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
        case dash::StartupAnimation::Off:
        case dash::StartupAnimation::Custom: break;
    }
    size = 0;
    return nullptr;
}

bool checkCustom(const uint8_t* data, size_t size, int screenW, int screenH, dash::BootAnim& anim,
                 std::string& err) {
    if (size > kCustomMaxBytes) {
        err = "larger than 1 MB";
        return false;
    }
    if (!dash::parseBootAnim(data, size, anim, err) || !dash::checkBootAnimFrames(anim, err)) return false;
    if (anim.width > screenW || anim.height > screenH) {
        err = "larger than the screen (" + std::to_string(screenW) + " x " + std::to_string(screenH) + ")";
        return false;
    }
    return true;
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
    PsramBytes custom;
    const uint8_t* data = nullptr;
    if (cfg.animation == dash::StartupAnimation::Custom) {
        custom = loadCustom(size);
        data = custom.get();
    } else {
        data = animationData(cfg.animation, size);
    }
    if (data == nullptr) return;
    static dash::BootAnim anim;  // off the task stack (the palette is 512 bytes)
    std::string err;
    if (!dash::parseBootAnim(data, size, anim, err)) {
        app::logf("[display] startup animation unusable: %s", err.c_str());
        return;
    }

    // As large as whole pixels allow, centred; the panel wants even windows.
    const Viewport& vp = display.viewport();
    const int scale = std::min(vp.width() / anim.width, vp.height() / anim.height);
    if (scale < 1) {
        app::logf("[display] startup animation is larger than the screen");
        return;
    }
    Rect area;
    area.w = int16_t((anim.width * scale) & ~1);
    area.h = int16_t((anim.height * scale) & ~1);
    area.x = int16_t(((vp.width() - area.w) / 2) & ~1);
    area.y = int16_t(((vp.height() - area.h) / 2) & ~1);
    lgfx::LGFX_Sprite sprite;
    std::unique_ptr<uint16_t[]> row(new (std::nothrow) uint16_t[size_t(anim.width) * scale]);
    if (!row || !display.createSprite(sprite, area.w, area.h, true)) {
        app::logf("[display] no memory for the startup animation");
        return;
    }
    Painter painter{&sprite, scale, anim.width, row.get()};
    display.fill(0x0000);

    // A still picture is drawn once; the knob is checked every 10 ms either way.
    const uint32_t start = millis();
    const uint32_t durationMs = uint32_t(cfg.seconds) * 1000;
    uint32_t due = start;
    uint16_t frame = 0;
    bool drawn = false;
    while (!dash::msElapsed(millis(), start, durationMs)) {
        dash::NavAction action;
        if (input::poll(action)) break;  // skipped
        if ((!drawn || anim.frameCount > 1) && dash::msReached(millis(), due)) {
            if (!dash::decodeBootAnimFrame(anim, frame, paintRun, &painter)) {
                app::logf("[display] startup animation: frame %u is broken", unsigned(frame));
                break;
            }
            display.push(sprite, area);
            drawn = true;
            frame = uint16_t((frame + 1) % anim.frameCount);
            due += anim.frameMs;
            if (dash::msSince(millis(), due) > 0) due = millis();  // running late: do not rush to catch up
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    sprite.deleteSprite();
    display.fill(0x0000);  // the page fills its own background next
}

}  // namespace bootscreen
