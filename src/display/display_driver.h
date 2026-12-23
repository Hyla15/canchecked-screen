#pragma once

#include <LovyanGFX.hpp>
#include <driver/spi_master.h>

#include "config/device_config.h"
#include "dashcore/compositor.h"
#include "viewport.h"

// Drives the QSPI AMOLED the way the vendor demo does (the same commands and the vendor's init
// sequence per controller). Drawing is left to LovyanGFX sprites: a widget draws into its
// sprite in screen coordinates, and the compositor (dashcore/compositor.h) puts the screen
// together from those, strip by strip.
//
// There are two strips, in internal RAM: one is on its way to the panel (DMA) while the next
// is filled. The SPI driver is used directly, without interrupts (polling, which still leaves
// the pixels to the DMA): ESP-IDF's esp_lcd took a quarter of the time of a full screen for
// the two commands that go before every strip.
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
class DisplayDriver : public dash::StripPanel {
public:
    // Starts the controller. When that fails it keeps nothing, so it can be tried again.
    bool begin(const DisplayConfig& cfg);
    // Gives back what begin() took: the strips, the SPI bus.
    void end();
    bool ready() const { return ready_; }

    // The logical (rotated) screen that layouts work in.
    const Viewport& viewport() const { return viewport_; }
    // The panel as it is, not rotated.
    Viewport panelShape() const { return Viewport(panelW_, panelH_, round_); }
    PanelType panel() const { return panel_; }  // controller in use, never Auto after begin
    uint8_t chipId() const { return chipId_; }  // raw ID read at start-up (0x86 = SH8601)
    // Whether the controller said which one it is. The CO5300 never does, so without an answer it is
    // taken for that one; a panel that is broken or not connected gives no answer either.
    bool answered() const;
    int16_t offsetX() const { return offX_; }
    int16_t offsetY() const { return offY_; }

    void setBrightness(uint8_t level);

    // Quarter turns clockwise. Changes the viewport: sprites made before must be made again.
    void setRotation(uint8_t rotation);
    uint8_t rotation() const { return rotation_; }

    // Where `area` of the screen is on the panel.
    Rect toPanel(const Rect& area) const { return dash::rotateToPanel(area, rotation_, panelW_, panelH_); }

    // Sets `s` up for a w x h area of the logical screen (16-bit colour, panel orientation).
    bool createSprite(lgfx::LGFX_Sprite& s, int16_t w, int16_t h, bool psram);
    // The pixels of such a sprite (px nullptr: it has none), which covers `area` of the screen.
    dash::PixelBlock pixelsOf(lgfx::LGFX_Sprite& s, const Rect& area) const {
        return dash::PixelBlock{static_cast<uint16_t*>(s.getBuffer()), toPanel(area)};
    }

    // The strip to fill next, and sending it (panel coordinates). sendStrip() returns while
    // the pixels are on their way; it has waited until the strip before it had gone.
    uint16_t* strip() override { return strips_[nextStrip_]; }
    size_t stripPixels() const override { return kStripPixels; }
    void sendStrip(const Rect& area) override;
    bool busy() const override { return sending_ && int32_t(micros() - sentAtUs_) < 0; }

    // Sends a sprite made by createSprite to `area` (logical coordinates, even-aligned): the
    // startup screen, which has nothing over or under it.
    void push(lgfx::LGFX_Sprite& s, const Rect& area);
    // Fills the whole screen with one RGB565 colour.
    void fill(uint16_t rgb565);

private:
    static constexpr size_t kStripPixels = 466 * 16;

    bool start(const DisplayConfig& cfg);
    void command(uint8_t cmd, const uint8_t* params = nullptr, size_t n = 0, uint32_t waitMs = 0);
    void commandByte(uint8_t cmd, uint8_t param, uint32_t waitMs = 0) { command(cmd, &param, 1, waitMs); }
    void initSequence();
    void setWindow(uint8_t cmd, int from, int size);
    void waitUntilSent();

    bool bus_ = false;       // the SPI bus is ours
    bool acquired_ = false;  // and spi_ keeps it
    bool sendError_ = false;  // the SPI driver refused something since begin()
    spi_device_handle_t spi_ = nullptr;
    uint16_t* strips_[2] = {};  // internal RAM the DMA can read; every transfer goes through it
    uint8_t nextStrip_ = 0;
    spi_transaction_t pixels_ = {};  // the strip that is on its way
    bool sending_ = false;
    uint32_t sentAtUs_ = 0;             // when it will have gone (micros())
    uint32_t pixelsPerMs_ = 0;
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
};
