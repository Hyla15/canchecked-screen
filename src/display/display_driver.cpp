#include "display_driver.h"

#include <Arduino.h>

#include <driver/gpio.h>
#include <driver/spi_master.h>
#include <esp_rom_sys.h>

#include <algorithm>

#include "app/app_state.h"

namespace {

constexpr spi_host_device_t kHost = SPI2_HOST;
constexpr uint8_t kIdSh8601 = 0x86;

// QSPI framing used by both controllers: a 32-bit header 0x02 00 <cmd> 00 for commands
// (parameters on one line), 0x32 00 2C 00 for pixel data (four lines). The SPI driver sends the
// first byte as its "command", the rest as its "address".
constexpr uint8_t kSetColumns = 0x2A, kSetRows = 0x2B, kWritePixels = 0x2C;

// --- Controller ID, bit-banged on D0 like the vendor's read_lcd_id() -----------------------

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
        if (pin >= 0) gpioMode(pin, GPIO_MODE_OUTPUT);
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

// Cuts `r` into strips of at most `pixels` pixels, from the top down: whole rows, an even number
// of them (the panel takes nothing else). `each` gets every strip.
template <class Each>
void inStrips(const Rect& r, size_t pixels, Each each) {
    if (r.empty()) return;
    const int rows = int(pixels / size_t(r.w)) & ~1;
    for (int y = r.y; rows > 0 && y < r.bottom(); y += rows) {
        each(Rect{r.x, int16_t(y), r.w, int16_t(std::min(rows, r.bottom() - y))});
    }
}

}  // namespace

bool DisplayDriver::answered() const { return chipId_ == kIdSh8601; }

bool DisplayDriver::begin(const DisplayConfig& cfg) {
    if (start(cfg)) return true;
    end();
    return false;
}

void DisplayDriver::end() {
    ready_ = false;
    if (spi_ != nullptr) {
        waitUntilSent();
        if (acquired_) spi_device_release_bus(spi_);
        acquired_ = false;
        // What cannot be given back stays ours: the next start fails on it, and this is tried again.
        const esp_err_t err = spi_bus_remove_device(spi_);
        if (err == ESP_OK) spi_ = nullptr;
        else app::logf("[display] SPI device not released: %s", esp_err_to_name(err));
    }
    if (bus_ && spi_ == nullptr) {
        const esp_err_t err = spi_bus_free(kHost);
        bus_ = err != ESP_OK;
        if (bus_) app::logf("[display] SPI bus not released: %s", esp_err_to_name(err));
    }
    for (uint16_t*& s : strips_) {
        heap_caps_free(s);
        s = nullptr;
    }
    nextStrip_ = 0;
}

bool DisplayDriver::start(const DisplayConfig& cfg) {
    if (cfg.pinEnable >= 0) {
        gpioMode(cfg.pinEnable, GPIO_MODE_OUTPUT);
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

    for (uint16_t*& s : strips_) {
        s = static_cast<uint16_t*>(heap_caps_malloc(kStripPixels * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
        if (s == nullptr) {
            app::logf("[display] out of memory");
            return false;
        }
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
    bus.max_transfer_sz = int(kStripPixels * 2);
    esp_err_t err = spi_bus_initialize(kHost, &bus, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        app::logf("[display] SPI bus: %s", esp_err_to_name(err));
        return false;
    }
    bus_ = true;

    spi_device_interface_config_t dev = {};
    dev.command_bits = 8;
    dev.address_bits = 24;
    dev.clock_speed_hz = int(cfg.spiFreq);
    pixelsPerMs_ = std::max<uint32_t>(1, cfg.spiFreq / 4 / 1000);  // over four lines
    dev.spics_io_num = cfg.pinCs;
    dev.flags = SPI_DEVICE_HALFDUPLEX;
    dev.queue_size = 1;
    err = spi_bus_add_device(kHost, &dev, &spi_);
    if (err == ESP_OK) err = spi_device_acquire_bus(spi_, portMAX_DELAY);  // for good: nothing else is on it
    acquired_ = err == ESP_OK;
    if (!acquired_) {
        app::logf("[display] SPI device: %s", esp_err_to_name(err));
        return false;
    }

    // Hardware reset as in esp_lcd_sh8601: low 10 ms, then 150 ms to come up.
    if (cfg.pinRst >= 0) {
        gpioMode(cfg.pinRst, GPIO_MODE_OUTPUT);
        gpio_set_level(gpio_num_t(cfg.pinRst), 0);
        delay(10);
        gpio_set_level(gpio_num_t(cfg.pinRst), 1);
        delay(150);
    }
    sendError_ = false;
    initSequence();
    ready_ = true;

    fill(0x0000);  // the controller RAM holds noise after reset
    setBrightness(cfg.brightness);
    return !sendError_;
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
    if (spi_ == nullptr) return;
    waitUntilSent();
    spi_transaction_t t = {};
    t.cmd = 0x02;
    t.addr = uint32_t(cmd) << 8;
    if (n > 0) {  // at most 4; the SPI driver refuses a place for data without any
        t.flags = SPI_TRANS_USE_TXDATA;
        t.length = n * 8;
        std::copy_n(params, n, t.tx_data);
    }
    const esp_err_t err = spi_device_polling_transmit(spi_, &t);
    if (err != ESP_OK) {
        sendError_ = true;
        app::logf("[display] command 0x%02X: %s", cmd, esp_err_to_name(err));
    }
    if (waitMs) delay(waitMs);
}

// The columns or rows that the next pixels are for.
void DisplayDriver::setWindow(uint8_t cmd, int from, int size) {
    const int to = from + size - 1;
    const uint8_t range[] = {uint8_t(from >> 8), uint8_t(from), uint8_t(to >> 8), uint8_t(to)};
    command(cmd, range, sizeof range);
}

void DisplayDriver::waitUntilSent() {
    if (sending_) spi_device_polling_end(spi_, portMAX_DELAY);
    sending_ = false;
}

void DisplayDriver::setRotation(uint8_t rotation) {
    rotation_ = uint8_t(rotation & 3);
    const bool swap = rotation_ & 1;
    viewport_ = Viewport(swap ? panelH_ : panelW_, swap ? panelW_ : panelH_, round_);
}

void DisplayDriver::setBrightness(uint8_t level) {
    if (ready_) commandByte(0x51, level);
}

void DisplayDriver::sendStrip(const Rect& area) {
    setWindow(kSetColumns, area.x + offX_, area.w);  // waits for the strip before this one
    setWindow(kSetRows, area.y + offY_, area.h);
    pixels_ = {};
    pixels_.flags = SPI_TRANS_MODE_QIO;
    pixels_.cmd = 0x32;
    pixels_.addr = uint32_t(kWritePixels) << 8;
    pixels_.length = size_t(area.w) * area.h * 16;
    pixels_.tx_buffer = strip();
    const esp_err_t err = spi_device_polling_start(spi_, &pixels_, portMAX_DELAY);
    sending_ = err == ESP_OK;
    sentAtUs_ = micros() + uint32_t(area.w) * area.h * 1000 / pixelsPerMs_;
    if (!sending_) {
        sendError_ = true;
        app::logf("[display] pixel write: %s", esp_err_to_name(err));
    }
    nextStrip_ ^= 1;
}

bool DisplayDriver::createSprite(lgfx::LGFX_Sprite& s, int16_t w, int16_t h, bool psram) {
    s.deleteSprite();
    s.setColorDepth(16);
    const bool swap = rotation_ & 1;
    // Sprites never go to the panel by DMA (their pixels are copied into a strip), so either
    // memory works: if the preferred one is full, use the other.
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
    const dash::PixelBlock pixels = pixelsOf(s, area);
    if (!ready_ || pixels.px == nullptr) return;
    inStrips(pixels.area, kStripPixels, [&](const Rect& r) {
        dash::copyPixels(dash::PixelBlock{strip(), r}, pixels, r);
        sendStrip(r);
    });
}

void DisplayDriver::fill(uint16_t rgb565) {
    if (!ready_) return;
    inStrips(Rect{0, 0, panelW_, panelH_}, kStripPixels, [&](const Rect& r) {
        dash::fillPixels(dash::PixelBlock{strip(), r}, dash::panelColor(rgb565));
        sendStrip(r);
    });
}
