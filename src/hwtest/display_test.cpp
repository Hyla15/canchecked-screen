// Display bring-up test for the Waveshare ESP32-S3-Touch-AMOLED-1.43.
//
// Build and flash: pio run -e disptest -t upload   (the dashboard is env "dash")
//
// Follows the vendor demo (waveshareteam/ESP32-S3-Touch-AMOLED-1.43, 07_LVGL_Test):
//   - reads the controller ID from register 0xDA by bit-banging D0 (0x86 = SH8601, else CO5300);
//   - drives the panel through ESP-IDF esp_lcd QSPI panel IO (mode 0, 40 MHz, 32-bit commands);
//   - sends the vendor init sequence for that controller;
//   - adds a column offset of 6 on the CO5300.
// GPIO42 (AMOLED_EN) is left untouched, as in the vendor demo.
//
// It then loops over full-screen colours and a ring pattern, logging every step on USB serial.

#include <Arduino.h>
#include <driver/gpio.h>
#include <driver/spi_master.h>
#include <esp_lcd_panel_io.h>
#include <esp_rom_sys.h>
#include <freertos/semphr.h>

namespace {

constexpr int kCs = 9;
constexpr int kClk = 10;
constexpr int kD0 = 11;
constexpr int kD1 = 12;
constexpr int kD2 = 13;
constexpr int kD3 = 14;
constexpr int kRst = 21;

constexpr int kWidth = 466;
constexpr int kHeight = 466;
constexpr int kStripLines = 16;  // even, as the controller requires

constexpr uint8_t kIdSh8601 = 0x86;

esp_lcd_panel_io_handle_t io = nullptr;
SemaphoreHandle_t colorDone = nullptr;
uint8_t* strip = nullptr;
uint8_t chipId = 0;
int xGap = 0;

const char* chipName() { return chipId == kIdSh8601 ? "SH8601" : "CO5300"; }

// --- Controller ID, bit-banged exactly like the vendor's read_lcd_id() ----------------------

void outputPin(int pin) {
    gpio_config_t c = {};
    c.pin_bit_mask = 1ULL << pin;
    c.mode = GPIO_MODE_OUTPUT;
    c.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&c);
}

void d0Mode(gpio_mode_t mode) {
    gpio_config_t c = {};
    c.pin_bit_mask = 1ULL << kD0;
    c.mode = mode;
    c.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&c);
}

void bbSend(uint8_t v) {
    for (int i = 0; i < 8; ++i) {
        gpio_set_level(gpio_num_t(kD0), (v & 0x80) ? 1 : 0);
        v <<= 1;
        gpio_set_level(gpio_num_t(kClk), 0);
        gpio_set_level(gpio_num_t(kClk), 1);
    }
}

uint8_t bbRead() {
    uint8_t v = 0;
    for (int i = 0; i < 8; ++i) {
        gpio_set_level(gpio_num_t(kClk), 0);
        d0Mode(GPIO_MODE_INPUT);
        esp_rom_delay_us(1);
        v = uint8_t((v << 1) | gpio_get_level(gpio_num_t(kD0)));
        d0Mode(GPIO_MODE_OUTPUT);
        gpio_set_level(gpio_num_t(kClk), 1);
        esp_rom_delay_us(1);
    }
    return v;
}

uint8_t readChipId() {
    for (int pin : {kCs, kClk, kD0, kD1, kD2, kD3, kRst}) outputPin(pin);
    gpio_set_level(gpio_num_t(kRst), 1);
    delay(120);
    gpio_set_level(gpio_num_t(kRst), 0);
    delay(120);
    gpio_set_level(gpio_num_t(kRst), 1);
    delay(120);
    bbSend(0x03);  // read command
    bbSend(0x00);
    bbSend(0xDA);  // ID1
    bbSend(0x00);
    return bbRead();
}

// --- esp_lcd QSPI panel IO -----------------------------------------------------------------

bool IRAM_ATTR onColorDone(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t*, void*) {
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(colorDone, &woken);
    return woken == pdTRUE;
}

void cmd(uint8_t c, std::initializer_list<uint8_t> params = {}, uint32_t waitMs = 0) {
    uint8_t buf[8];
    size_t n = 0;
    for (uint8_t p : params) buf[n++] = p;
    const int lcdCmd = int((0x02u << 24) | (uint32_t(c) << 8));
    esp_err_t err = esp_lcd_panel_io_tx_param(io, lcdCmd, n ? buf : nullptr, n);
    if (err != ESP_OK) Serial.printf("[disptest] command 0x%02X failed: %s\n", c, esp_err_to_name(err));
    if (waitMs) delay(waitMs);
}

void setWindow(int x0, int y0, int x1, int y1) {  // inclusive
    x0 += xGap;
    x1 += xGap;
    cmd(0x2A, {uint8_t(x0 >> 8), uint8_t(x0), uint8_t(x1 >> 8), uint8_t(x1)});
    cmd(0x2B, {uint8_t(y0 >> 8), uint8_t(y0), uint8_t(y1 >> 8), uint8_t(y1)});
}

void sendStrip(int y, int lines) {
    setWindow(0, y, kWidth - 1, y + lines - 1);
    const int lcdCmd = int((0x32u << 24) | (0x2Cu << 8));
    esp_err_t err = esp_lcd_panel_io_tx_color(io, lcdCmd, strip, size_t(kWidth) * lines * 2);
    if (err != ESP_OK) {
        Serial.printf("[disptest] pixel write failed: %s\n", esp_err_to_name(err));
        return;
    }
    xSemaphoreTake(colorDone, pdMS_TO_TICKS(500));  // the buffer is reused for the next strip
}

void putPixel(int x, int lineInStrip, uint16_t c) {
    uint8_t* p = strip + (size_t(lineInStrip) * kWidth + x) * 2;
    p[0] = uint8_t(c >> 8);  // the controller takes RGB565 big-endian
    p[1] = uint8_t(c);
}

void fill(uint16_t c) {
    for (int l = 0; l < kStripLines; ++l)
        for (int x = 0; x < kWidth; ++x) putPixel(x, l, c);
    for (int y = 0; y < kHeight; y += kStripLines) sendStrip(y, min(kStripLines, kHeight - y));
}

// Black screen, white ring at the edge of the circle, white cross, red block at the top,
// green block on the right. Shows centring, orientation and colour order in one image.
void pattern() {
    const int cx = kWidth / 2, cy = kHeight / 2;
    for (int y = 0; y < kHeight; y += kStripLines) {
        const int lines = min(kStripLines, kHeight - y);
        for (int l = 0; l < lines; ++l) {
            const int py = y + l;
            for (int x = 0; x < kWidth; ++x) {
                const int dx = x - cx, dy = py - cy;
                const int d2 = dx * dx + dy * dy;
                uint16_t c = 0x0000;
                if (d2 >= 226 * 226 && d2 <= 232 * 232) c = 0xFFFF;
                else if (abs(dx) <= 1 || abs(dy) <= 1) c = 0xFFFF;
                if (py >= 30 && py < 70 && abs(dx) <= 20) c = 0xF800;      // red, top
                if (abs(dy) <= 20 && x >= kWidth - 70 && x < kWidth - 30) c = 0x07E0;  // green, right
                putPixel(x, l, c);
            }
        }
        sendStrip(y, lines);
    }
}

bool initPanel() {
    spi_bus_config_t bus = {};
    bus.data0_io_num = kD0;
    bus.data1_io_num = kD1;
    bus.sclk_io_num = kClk;
    bus.data2_io_num = kD2;
    bus.data3_io_num = kD3;
    bus.data4_io_num = -1;
    bus.data5_io_num = -1;
    bus.data6_io_num = -1;
    bus.data7_io_num = -1;
    bus.max_transfer_sz = kWidth * kStripLines * 2;
    esp_err_t err = spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        Serial.printf("[disptest] spi_bus_initialize failed: %s\n", esp_err_to_name(err));
        return false;
    }

    esp_lcd_panel_io_spi_config_t cfg = {};
    cfg.cs_gpio_num = kCs;
    cfg.dc_gpio_num = -1;
    cfg.spi_mode = 0;
    cfg.pclk_hz = 40 * 1000 * 1000;
    cfg.trans_queue_depth = 10;
    cfg.on_color_trans_done = onColorDone;
    cfg.lcd_cmd_bits = 32;
    cfg.lcd_param_bits = 8;
    cfg.flags.quad_mode = 1;
    err = esp_lcd_new_panel_io_spi(esp_lcd_spi_bus_handle_t(SPI2_HOST), &cfg, &io);
    if (err != ESP_OK) {
        Serial.printf("[disptest] esp_lcd_new_panel_io_spi failed: %s\n", esp_err_to_name(err));
        return false;
    }

    // Hardware reset as in esp_lcd_sh8601: low 10 ms, then 150 ms to come up.
    outputPin(kRst);
    gpio_set_level(gpio_num_t(kRst), 0);
    delay(10);
    gpio_set_level(gpio_num_t(kRst), 1);
    delay(150);

    cmd(0x36, {0x00});  // MADCTL
    cmd(0x3A, {0x55});  // 16 bits per pixel
    if (chipId == kIdSh8601) {
        cmd(0x11, {}, 120);
        cmd(0x44, {0x01, 0xD1});
        cmd(0x35, {0x00});
        cmd(0x53, {0x20}, 10);
        cmd(0x51, {0x00}, 10);
        cmd(0x29, {}, 10);
        cmd(0x51, {0xFF});
    } else {
        cmd(0x11, {}, 80);
        cmd(0xC4, {0x80});
        cmd(0x53, {0x20}, 1);
        cmd(0x63, {0xFF}, 1);
        cmd(0x51, {0x00}, 1);
        cmd(0x29, {}, 10);
        cmd(0x51, {0xFF});
    }
    return true;
}

void step(const char* name, uint32_t ms) {
    Serial.printf("[disptest] %-26s (%s, ID 0x%02X)\n", name, chipName(), chipId);
    delay(ms);
}

bool ok = false;

}  // namespace

void setup() {
    Serial.begin(115200);
    const uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 2000) delay(10);
    Serial.println("\n=== Display bring-up test ===");

    chipId = readChipId();
    xGap = (chipId == kIdSh8601) ? 0 : 6;
    Serial.printf("[disptest] controller ID 0x%02X -> %s, column offset %d\n", chipId, chipName(), xGap);

    colorDone = xSemaphoreCreateBinary();
    strip = static_cast<uint8_t*>(heap_caps_malloc(size_t(kWidth) * kStripLines * 2, MALLOC_CAP_DMA));
    ok = strip && colorDone && initPanel();
    Serial.println(ok ? "[disptest] panel initialised" : "[disptest] panel init FAILED");
}

void loop() {
    if (!ok) {
        Serial.println("[disptest] stopped: panel init failed");
        delay(3000);
        return;
    }
    fill(0xF800);
    step("RED", 2500);
    fill(0x07E0);
    step("GREEN", 2500);
    fill(0x001F);
    step("BLUE", 2500);
    fill(0xFFFF);
    step("WHITE, full brightness", 2500);
    cmd(0x51, {0x30});
    step("WHITE, dimmed", 2500);
    cmd(0x51, {0xFF});
    pattern();
    step("RING + CROSS PATTERN", 8000);
}
