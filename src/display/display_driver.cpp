#include "display_driver.h"

#include <cstring>

#include <Arduino.h>

#include <driver/gpio.h>
#include <driver/spi_master.h>
#include <esp_rom_sys.h>

#include "app/app_state.h"

namespace {

constexpr spi_host_device_t kHost = SPI2_HOST;
constexpr uint8_t kIdSh8601 = 0x86;
constexpr size_t kBounceBytes = 16 * 1024;

// QSPI framing used by both controllers: a 32-bit header 0x02 00 <cmd> 00 for commands
// (parameters on one line), 0x32 00 2C 00 for pixel data (four lines).
constexpr int lcdCommand(uint8_t cmd) { return int((0x02u << 24) | (uint32_t(cmd) << 8)); }
constexpr int kPixelWrite = int((0x32u << 24) | (0x2Cu << 8));

// --- Controller ID, bit-banged on D0 like the vendor's read_lcd_id() -----------------------

void outputPin(int pin) {
    gpio_config_t c = {};
    c.pin_bit_mask = 1ULL << pin;
    c.mode = GPIO_MODE_OUTPUT;
    c.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&c);
}

void gpioMode(int pin, gpio_mode_t mode) {
    gpio_config_t c = {};
    c.pin_bit_mask = 1ULL << pin;
    c.mode = mode;
    c.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&c);
}

void bbSend(const DisplayConfig& c, uint8_t v) {
    for (int i = 0; i < 8; ++i) {
        gpio_set_level(gpio_num_t(c.pinIo0), (v & 0x80) ? 1 : 0);
        v = uint8_t(v << 1);
        gpio_set_level(gpio_num_t(c.pinSclk), 0);
        gpio_set_level(gpio_num_t(c.pinSclk), 1);
    }
}

uint8_t bbRead(const DisplayConfig& c) {
    uint8_t v = 0;
    for (int i = 0; i < 8; ++i) {
        gpio_set_level(gpio_num_t(c.pinSclk), 0);
        gpioMode(c.pinIo0, GPIO_MODE_INPUT);
        esp_rom_delay_us(1);
        v = uint8_t((v << 1) | gpio_get_level(gpio_num_t(c.pinIo0)));
        gpioMode(c.pinIo0, GPIO_MODE_OUTPUT);
        gpio_set_level(gpio_num_t(c.pinSclk), 1);
        esp_rom_delay_us(1);
    }
    return v;
}

// Resets the controller and reads register 0xDA. The SH8601 answers 0x86; the CO5300 does
// not answer, so D0 stays high (0xFF).
uint8_t readChipId(const DisplayConfig& c) {
    for (int pin : {c.pinCs, c.pinSclk, c.pinIo0, c.pinIo1, c.pinIo2, c.pinIo3, c.pinRst}) {
        if (pin >= 0) outputPin(pin);
    }
    if (c.pinCs >= 0) gpio_set_level(gpio_num_t(c.pinCs), 0);
    if (c.pinRst >= 0) {
        gpio_set_level(gpio_num_t(c.pinRst), 1);
        delay(120);
        gpio_set_level(gpio_num_t(c.pinRst), 0);
        delay(120);
        gpio_set_level(gpio_num_t(c.pinRst), 1);
        delay(120);
    }
    bbSend(c, 0x03);  // read
    bbSend(c, 0x00);
    bbSend(c, 0xDA);  // ID1
    bbSend(c, 0x00);
    const uint8_t id = bbRead(c);
    if (c.pinCs >= 0) gpio_set_level(gpio_num_t(c.pinCs), 1);
    return id;
}

}  // namespace

bool IRAM_ATTR DisplayDriver::onColorDone(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t*,
                                          void* ctx) {
    auto* self = static_cast<DisplayDriver*>(ctx);
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(self->done_, &woken);
    return woken == pdTRUE;
}

bool DisplayDriver::begin(const DisplayConfig& cfg) {
    if (cfg.pinEnable >= 0) {
        outputPin(cfg.pinEnable);
        gpio_set_level(gpio_num_t(cfg.pinEnable), 1);
        delay(10);
    }

    chipId_ = readChipId(cfg);
    panel_ = cfg.panel != PanelType::Auto ? cfg.panel
                                          : (chipId_ == kIdSh8601 ? PanelType::SH8601 : PanelType::CO5300);
    const bool co5300 = panel_ == PanelType::CO5300;
    offX_ = cfg.offsetX >= 0 ? cfg.offsetX : (co5300 ? 6 : 0);
    offY_ = cfg.offsetY >= 0 ? cfg.offsetY : 0;
    panelW_ = int16_t(cfg.width);
    panelH_ = int16_t(cfg.height);
    round_ = cfg.round;
    setRotation(cfg.rotation);

    done_ = xSemaphoreCreateBinary();
    bounceBytes_ = kBounceBytes;
    bounce_ = static_cast<uint8_t*>(heap_caps_malloc(bounceBytes_, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    if (done_ == nullptr || bounce_ == nullptr) {
        app::logf("[display] out of memory");
        return false;
    }

    spi_bus_config_t bus = {};
    bus.data0_io_num = cfg.pinIo0;
    bus.data1_io_num = cfg.pinIo1;
    bus.sclk_io_num = cfg.pinSclk;
    bus.data2_io_num = cfg.pinIo2;
    bus.data3_io_num = cfg.pinIo3;
    bus.data4_io_num = -1;
    bus.data5_io_num = -1;
    bus.data6_io_num = -1;
    bus.data7_io_num = -1;
    bus.max_transfer_sz = int(bounceBytes_);
    esp_err_t err = spi_bus_initialize(kHost, &bus, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        app::logf("[display] SPI bus: %s", esp_err_to_name(err));
        return false;
    }

    esp_lcd_panel_io_spi_config_t io = {};
    io.cs_gpio_num = cfg.pinCs;
    io.dc_gpio_num = -1;
    io.spi_mode = 0;
    io.pclk_hz = cfg.spiFreq;
    io.trans_queue_depth = 4;
    io.on_color_trans_done = onColorDone;
    io.user_ctx = this;
    io.lcd_cmd_bits = 32;
    io.lcd_param_bits = 8;
    io.flags.quad_mode = 1;
    err = esp_lcd_new_panel_io_spi(esp_lcd_spi_bus_handle_t(kHost), &io, &io_);
    if (err != ESP_OK) {
        app::logf("[display] panel IO: %s", esp_err_to_name(err));
        return false;
    }

    // Hardware reset as in esp_lcd_sh8601: low 10 ms, then 150 ms to come up.
    if (cfg.pinRst >= 0) {
        outputPin(cfg.pinRst);
        gpio_set_level(gpio_num_t(cfg.pinRst), 0);
        delay(10);
        gpio_set_level(gpio_num_t(cfg.pinRst), 1);
        delay(150);
    }
    initSequence();
    ready_ = true;

    fill(0x0000);  // the controller RAM holds noise after reset
    setBrightness(cfg.brightness);
    return true;
}

// Vendor sequences (waveshareteam/ESP32-S3-Touch-AMOLED-1.43, lcd_bsp.c), with the screen
// kept dark until the first black fill.
void DisplayDriver::initSequence() {
    commandByte(0x36, 0x00);  // MADCTL: rotation is done in the sprites
    commandByte(0x3A, 0x55);  // 16 bits per pixel
    if (panel_ == PanelType::SH8601) {
        command(0x11, nullptr, 0, 120);  // sleep out
        const uint8_t scanLine[] = {0x01, 0xD1};
        command(0x44, scanLine, 2);
        commandByte(0x35, 0x00);  // tearing effect on
        commandByte(0x53, 0x20, 10);
        commandByte(0x51, 0x00, 10);
        command(0x29, nullptr, 0, 10);  // display on
    } else {
        command(0x11, nullptr, 0, 80);  // sleep out
        commandByte(0xC4, 0x80);        // SPI mode control
        commandByte(0x53, 0x20, 1);
        commandByte(0x63, 0xFF, 1);
        commandByte(0x51, 0x00, 1);
        command(0x29, nullptr, 0, 10);  // display on
    }
}

void DisplayDriver::command(uint8_t cmd, const uint8_t* params, size_t n, uint32_t waitMs) {
    if (io_ == nullptr) return;
    const esp_err_t err = esp_lcd_panel_io_tx_param(io_, lcdCommand(cmd), n ? params : nullptr, n);
    if (err != ESP_OK) app::logf("[display] command 0x%02X: %s", cmd, esp_err_to_name(err));
    if (waitMs) delay(waitMs);
}

void DisplayDriver::setRotation(uint8_t rotation) {
    rotation_ = uint8_t(rotation & 3);
    const bool swap = rotation_ & 1;
    viewport_ = Viewport(swap ? panelH_ : panelW_, swap ? panelW_ : panelH_, round_);
}

void DisplayDriver::setBrightness(uint8_t level) {
    if (ready_) commandByte(0x51, level);
}

bool DisplayDriver::sendBand(int16_t x, int16_t y, int16_t w, int16_t h) {
    const int x0 = x + offX_, x1 = x0 + w - 1;
    const int y0 = y + offY_, y1 = y0 + h - 1;
    const uint8_t caset[] = {uint8_t(x0 >> 8), uint8_t(x0), uint8_t(x1 >> 8), uint8_t(x1)};
    const uint8_t raset[] = {uint8_t(y0 >> 8), uint8_t(y0), uint8_t(y1 >> 8), uint8_t(y1)};
    command(0x2A, caset, 4);
    command(0x2B, raset, 4);
    xSemaphoreTake(done_, 0);  // clear a stale signal
    const esp_err_t err = esp_lcd_panel_io_tx_color(io_, kPixelWrite, bounce_, size_t(w) * h * 2);
    if (err != ESP_OK) {
        app::logf("[display] pixel write: %s", esp_err_to_name(err));
        return false;
    }
    // Wait until the DMA is done with bounce_ before it is refilled.
    if (xSemaphoreTake(done_, pdMS_TO_TICKS(500)) != pdTRUE) {
        if (!timeoutLogged_) app::logf("[display] pixel write timed out");
        timeoutLogged_ = true;
        return false;
    }
    return true;
}

bool DisplayDriver::createSprite(lgfx::LGFX_Sprite& s, int16_t w, int16_t h, bool psram) {
    s.deleteSprite();
    s.setColorDepth(16);
    const bool swap = rotation_ & 1;
    // Sprites never go to the panel by DMA (push() copies them through the bounce buffer),
    // so either memory works: if the preferred one is full, use the other.
    for (int attempt = 0; attempt < 2; ++attempt) {
        s.setPsram(attempt == 0 ? psram : !psram);
        if (s.createSprite(swap ? h : w, swap ? w : h) != nullptr) {
            s.setRotation(rotation_);
            return true;
        }
    }
    return false;
}

void DisplayDriver::push(lgfx::LGFX_Sprite& s, const Rect& area) {
    if (!ready_ || area.empty()) return;
    const Rect pr = dash::rotateToPanel(area, rotation_, panelW_, panelH_);
    const auto* src = static_cast<const uint8_t*>(s.getBuffer());
    if (src == nullptr || pr.x < 0 || pr.y < 0 || pr.x + pr.w > panelW_ || pr.y + pr.h > panelH_) return;

    // The sprite buffer is RGB565 in the panel's byte order (big-endian), row by row.
    const size_t rowBytes = size_t(pr.w) * 2;
    int16_t rowsPerBand = int16_t(bounceBytes_ / rowBytes);
    if (rowsPerBand > 1) rowsPerBand = int16_t(rowsPerBand & ~1);  // keep bands even
    if (rowsPerBand < 1) return;
    for (int16_t row = 0; row < pr.h; row = int16_t(row + rowsPerBand)) {
        const int16_t rows = int16_t(pr.h - row < rowsPerBand ? pr.h - row : rowsPerBand);
        std::memcpy(bounce_, src + size_t(row) * rowBytes, size_t(rows) * rowBytes);
        if (!sendBand(pr.x, int16_t(pr.y + row), pr.w, rows)) return;
    }
}

void DisplayDriver::push(lgfx::LGFX_Sprite& s, const Rect& area, const Rect& part) {
    if (!ready_ || area.empty() || part.empty()) return;
    const Rect pr = dash::rotateToPanel(area, rotation_, panelW_, panelH_);
    // The sprite's buffer is pr.w x pr.h in the panel's orientation; `part` maps into it
    // the way the area maps onto the panel.
    const Rect br = dash::rotateToPanel(part, rotation_, pr.w, pr.h);
    const auto* src = static_cast<const uint8_t*>(s.getBuffer());
    if (src == nullptr || br.x < 0 || br.y < 0 || br.x + br.w > pr.w || br.y + br.h > pr.h) return;
    const int16_t dx = int16_t(pr.x + br.x);
    const int16_t dy = int16_t(pr.y + br.y);
    if (dx < 0 || dy < 0 || dx + br.w > panelW_ || dy + br.h > panelH_) return;

    const size_t stride = size_t(pr.w) * 2;
    const size_t rowBytes = size_t(br.w) * 2;
    int16_t rowsPerBand = int16_t(bounceBytes_ / rowBytes);
    if (rowsPerBand > 1) rowsPerBand = int16_t(rowsPerBand & ~1);
    if (rowsPerBand < 1) return;
    for (int16_t row = 0; row < br.h; row = int16_t(row + rowsPerBand)) {
        const int16_t rows = int16_t(br.h - row < rowsPerBand ? br.h - row : rowsPerBand);
        for (int16_t r = 0; r < rows; ++r) {
            std::memcpy(bounce_ + size_t(r) * rowBytes, src + size_t(br.y + row + r) * stride + size_t(br.x) * 2,
                        rowBytes);
        }
        if (!sendBand(dx, int16_t(dy + row), br.w, rows)) return;
    }
}

void DisplayDriver::fill(uint16_t rgb565) {
    if (!ready_) return;
    const size_t rowBytes = size_t(panelW_) * 2;
    int16_t rowsPerBand = int16_t((bounceBytes_ / rowBytes) & ~size_t(1));
    if (rowsPerBand < 2) rowsPerBand = 2;
    const size_t pixels = size_t(rowsPerBand) * panelW_;
    for (size_t i = 0; i < pixels; ++i) {
        bounce_[i * 2] = uint8_t(rgb565 >> 8);
        bounce_[i * 2 + 1] = uint8_t(rgb565);
    }
    for (int16_t y = 0; y < panelH_; y = int16_t(y + rowsPerBand)) {
        const int16_t rows = int16_t(panelH_ - y < rowsPerBand ? panelH_ - y : rowsPerBand);
        if (!sendBand(0, y, panelW_, rows)) return;
    }
}
