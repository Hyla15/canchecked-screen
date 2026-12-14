#pragma once

#include <LovyanGFX.hpp>
#include <esp_lcd_panel_io.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "config/device_config.h"
#include "viewport.h"

// Drives the QSPI AMOLED the way the vendor demo does (ESP-IDF esp_lcd panel IO and the
// vendor's init sequence per controller). Drawing is left to LovyanGFX sprites: a widget
// draws into its sprite in screen coordinates and pushes the sprite's buffer here.
//
// Supported: CO5300 and SH8601 controllers (the Waveshare ESP32-S3-Touch-AMOLED-1.43 ships
// with either; PanelType::Auto reads the ID). LovyanGFX's own Panel_CO5300 left this
// board's screen white, so its panel and bus classes are not used.
//
// Rotation is done without extra copies: sprites are created in the panel's orientation
// and draw with the screen's rotation (LovyanGFX setRotation), so their buffers go to the
// panel as they are, at dash::rotateToPanel(area).
//
// Only the display task uses this class.
class DisplayDriver {
public:
    bool begin(const DisplayConfig& cfg);
    bool ready() const { return ready_; }

    // The logical (rotated) screen that layouts work in.
    const Viewport& viewport() const { return viewport_; }
    PanelType panel() const { return panel_; }  // controller in use, never Auto after begin
    uint8_t chipId() const { return chipId_; }  // raw ID read at start-up (0x86 = SH8601)
    int16_t offsetX() const { return offX_; }
    int16_t offsetY() const { return offY_; }

    void setBrightness(uint8_t level);

    // Quarter turns clockwise. Changes the viewport: sprites made before must be made again.
    void setRotation(uint8_t rotation);
    uint8_t rotation() const { return rotation_; }

    // Sets `s` up for a w x h area of the logical screen (16-bit colour, panel orientation).
    bool createSprite(lgfx::LGFX_Sprite& s, int16_t w, int16_t h, bool psram);

    // Sends a sprite made by createSprite to `area` (logical coordinates, even-aligned).
    // Returns once the pixels are on their way out of the sprite, so it can be redrawn.
    void push(lgfx::LGFX_Sprite& s, const Rect& area);
    // Sends only `part` of it (relative to `area`, even-aligned): a gauge's moving needle.
    void push(lgfx::LGFX_Sprite& s, const Rect& area, const Rect& part);

    // Fills the whole screen with one RGB565 colour.
    void fill(uint16_t rgb565);

private:
    static bool IRAM_ATTR onColorDone(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t*,
                                      void* ctx);

    void command(uint8_t cmd, const uint8_t* params = nullptr, size_t n = 0, uint32_t waitMs = 0);
    void commandByte(uint8_t cmd, uint8_t param, uint32_t waitMs = 0) { command(cmd, &param, 1, waitMs); }
    bool sendBand(int16_t x, int16_t y, int16_t w, int16_t h);  // panel coordinates, from bounce_
    void initSequence();

    esp_lcd_panel_io_handle_t io_ = nullptr;
    SemaphoreHandle_t done_ = nullptr;
    uint8_t* bounce_ = nullptr;  // internal DMA buffer that every transfer goes through
    size_t bounceBytes_ = 0;
    Viewport viewport_;
    PanelType panel_ = PanelType::CO5300;
    uint8_t chipId_ = 0;
    uint8_t rotation_ = 0;
    int16_t panelW_ = 0;
    int16_t panelH_ = 0;
    int16_t offX_ = 0;
    int16_t offY_ = 0;
    bool round_ = false;
    bool ready_ = false;
    bool timeoutLogged_ = false;
};
