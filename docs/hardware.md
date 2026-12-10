# Hardware

## Board: Waveshare ESP32-S3-Touch-AMOLED-1.43

Source: <https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.43>

- ESP32-S3R8: dual-core LX7 240 MHz, 8 MB octal PSRAM, 16 MB flash
- 1.43" round AMOLED, 466×466, QSPI. Controller is **CO5300 or SH8601** depending on the
  production batch. The firmware reads the controller ID at start-up (`panel auto`, the
  default); `panel co5300|sh8601` forces one.
- Capacitive touch FT3168 (I2C), IMU QMI8658, RTC PCF85063, TF card slot
- Headers for a 3.7 V LiPo battery and for an RTC backup battery
- USB-C on the native USB of the S3 (USB-CDC serial, no UART bridge)

### GPIO usage on the board

| GPIO | Function | Notes |
|---|---|---|
| 0 | BOOT button | strapping pin |
| 4 | BAT_ADC | battery voltage |
| 8 | IMU_INT | |
| 9 | QSPI_CS | display |
| 10 | QSPI_CLK | display |
| 11–14 | QSPI_D0–D3 | display |
| 15 | RTC_INT | |
| 19 / 20 | USB D− / D+ | native USB |
| 21 | AMOLED_RST | display reset |
| 38–41 | SD card (CS, MOSI, MISO, SCLK) | also on the header |
| 42 | AMOLED_EN | display power enable; left alone by the vendor demo and by this firmware |
| 43 / 44 | UART TXD / RXD | UART connector |
| 47 / 48 | I2C SDA / SCL | touch, IMU, RTC, I2C connector |

Free on the 2×14 header: **1, 2, 3, 5, 6, 7, 16, 17, 18, 45, 46** (and 38–41 if the SD card
is not used). GPIO 3, 45 and 46 are strapping pins: do not use them for the transceiver.

## Clock (RTC)

The clock on a custom page uses the PCF85063 RTC at I2C address 0x51 (GPIO47/48, 400 kHz).
The firmware keeps it in UTC (registers 0x04–0x0A, BCD, 24-hour mode) and reads it at
start-up. The time zone comes from the phone and is stored in `/config/device.json`
(`"clock": {"tz": "CET-1CEST,M3.5.0,M10.5.0/3", "zone": "Europe/Amsterdam"}`).

- **Without a backup battery** the RTC loses the time when the ignition is switched off
  (its "oscillator stopped" flag is then set and the firmware ignores it). The clock shows
  `--:--` until the web page is opened on a phone (it sends its time each time it connects)
  or the dashboard gets internet time (SNTP, `pool.ntp.org`) through the Network tab.
- **With a cell on the board's RTC battery header** the time survives power-off. Check the
  cell type on the board or its schematic before fitting one; the Waveshare page does not
  name it. `GET /api/time` reports `rtcKept: true` after a start with the time kept.
- Every time the phone or the internet sets the time, it is written to the RTC.

## CAN transceiver: SN65HVD230

| SN65HVD230 | Dashboard | Notes |
|---|---|---|
| VCC | 3V3 | 3.3 V part, do not use 5 V |
| GND | GND | common ground with the car |
| D (TXD) | **GPIO17** (CTX) | default `can.txPin` |
| R (RXD) | **GPIO18** (CRX) | default `can.rxPin` |
| Rs | GND | high-speed mode (most breakout boards already do this) |
| CANH / CANL | ECU CAN H / L | twisted pair |

- Pins are runtime configuration: `pins <tx> <rx>` in the serial console, no rebuild.
- **Termination:** a CAN bus needs 120 Ω at both ends (≈ 60 Ω measured between CANH and CANL
  with power off). Many SN65HVD230 breakouts have a 120 Ω resistor fitted. Check how the
  ME442 side is terminated before adding or removing one.
- Optional buzzer on **GPIO16**, through a transistor (do not drive a buzzer directly).

## Power in the car

The board runs from 5 V on USB-C. Use a 12 V → 5 V buck converter rated for automotive
use (load-dump and reverse-polarity protection, ≥ 1 A), fed from switched ignition power.
Connect its ground to the same ground as the ECU CAN ground.

## CAN behaviour

- The firmware never transmits application frames.
- Default is **normal mode**: the controller ACKs frames in hardware but sends nothing else.
  This is required when the dashboard and the ECU are the only two nodes; without an ACK
  the ECU reports CAN errors.
- `listen on` switches to listen-only (no ACK, no error frames).
- **Bitrate auto-detection** (`bitrate auto`, default) tries 500k, 1M and 250k in listen-only
  mode and picks the first one with error-free frames. In a two-node setup nobody ACKs during
  that probe, so detection cannot succeed. The profile's bitrate (500k for the ME442) is then used
  in normal mode. If that produces only bus errors and no valid frames for a second, the
  dashboard drops to listen-only to stop disturbing the bus and tells you to set the bitrate
  with `bitrate <250|500|1000>`. The bitrate is stored in the active profile
  (`profile.json`, see [profile-schema.md](profile-schema.md)), because it belongs to the ECU.

## Display notes (AMOLED)

- The panel is driven like the vendor demo (`waveshareteam/ESP32-S3-Touch-AMOLED-1.43`,
  `lcd_bsp.c`): ESP-IDF `esp_lcd` QSPI panel IO (mode 0, 40 MHz, 32-bit command header),
  the vendor's init sequence per controller, controller ID from register 0xDA (0x86 =
  SH8601; the CO5300 does not answer, so it reads 0xFF). LovyanGFX only draws into sprites.
  Its own `Panel_CO5300` left this board's screen completely white, so it is not used.
- Black background and only small areas redrawn: AMOLED pixels age with use, and a static
  dashboard runs for hours. The picture moves 2 px every 3 minutes (`shift on|off`).
- Brightness is a panel command (`bright 0..255`), there is no backlight PWM.
- The controller ignores drawing windows with odd x/y/width/height; widgets align their
  areas to even pixels.
- Orientation: `rotate 0|90|180|270` (clockwise, reboots). The panel itself does not rotate:
  sprites are drawn rotated and sent as they are. Default 90: upright with the USB-C
  connector at the bottom. With the connector at the top use `rotate 270`.
- RAM offset: `offset auto` (default) is 6,0 on the CO5300 and 0,0 on the SH8601. If the
  image is shifted horizontally: `offset <x> <y>`.
- Bring-up test: `pio run -e disptest -t upload` flashes `src/hwtest/display_test.cpp`,
  which logs the controller ID on USB serial and cycles red, green, blue, white, dimmed
  white and a test pattern (white ring at the edge, cross, red block at the top, green
  block on the right). It leaves the dashboard's LittleFS data alone; flash `dash` again
  afterwards.
