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
| 7 | TP_INT | touch interrupt, through R38 (0 Ω); also on the header, but not free. The firmware reads the touch controller over I2C and leaves this pin alone |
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
| 47 / 48 | I2C SDA / SCL | touch (FT3168, 0x38), IMU, RTC (0x51), I2C connector |

Free on the 2×14 header: **1, 2, 3, 5, 6, 16, 17, 18, 45, 46** (and 38–41 if the SD card
is not used). GPIO 3, 45 and 46 are strapping pins: do not use them for the transceiver.
GPIO 7 is on the header too, but the touch controller drives it (schematic V1.2): leave it
alone.

## Clock (RTC)

The clock on a custom page uses the PCF85063 RTC at I2C address 0x51 (GPIO47/48, 300 kHz).
The firmware keeps it in UTC (registers 0x04–0x0A, BCD, 24-hour mode) and reads it at
start-up. The time zone comes from the phone and is stored in `/config/device.json`
(`"clock": {"tz": "CET-1CEST,M3.5.0,M10.5.0/3", "zone": "Europe/Amsterdam"}`).

- **Without a backup battery** the RTC loses the time when the ignition is switched off
  (its "oscillator stopped" flag is then set and the firmware ignores it). The clock shows
  `--:--` until the web page is opened on a phone (it sends its time each time it connects)
  or the dashboard gets internet time (SNTP, `pool.ntp.org`) through the Network tab.
- **With a cell on the board's RTC battery header** the time survives power-off (see
  below). `GET /api/time` reports `rtcKept: true` after a start with the time kept.
- Every time the phone or the internet sets the time, it is written to the RTC.

### RTC backup battery

**The cell: the official Raspberry Pi RTC Battery** (Panasonic ML-2020, 3 V rechargeable
lithium-manganese, pre-wired 2-pin JST SH 1.0 mm plug, adhesive pad). It plugs into the
board's SH1.0 RTC battery header; no soldering and no firmware change.

The board **charges** the cell whenever it has power (schematic V1.2, RTC block): 3V3 →
Schottky D3 → R32 4.7 kΩ → J2 pin 1, so it is trickle-charged to about 3 V at a fraction of
a milliampere. With the power off the cell feeds the PCF85063 through D4; D1 keeps it from
feeding the rest of the 3V3 rail. Waveshare's product page: "SH1.0 RTC battery header
(supports charging)".

- **Only ML-type cells** (ML1220, ML2020, ML2032): their charging voltage is 2.8–3.2 V.
- **Never a CR2032 / CR1220** or another non-rechargeable cell, also not in a "RTC battery
  holder": the board would charge it, and it can leak or swell, worse in a hot car.
  Waveshare's own "RTC Battery" for the Pi 5: only version **B** (ML2032) is suitable;
  A (LIR2025, Li-ion, full at 4.2 V) stays half charged, C is a CR2032.
- **Polarity:** on the schematic J2 pin 1 is plus, pin 2 is ground. The plug is keyed, but
  the battery is made for the Raspberry Pi 5, and the order of its wires on this board is
  not checked. Before plugging it in: board powered, no cell, measure which header pin
  has about 3 V. The red wire must end up there.
- **Fitting:** power off, plug in the cell, power on and open the web page on a phone once
  (this sets the time and writes it to the RTC). Power off and on again: the clock shows the
  time without a phone, and `GET /api/time` reports `rtcKept: true`.
- The cell is rated up to 60 °C; behind a windscreen in the sun it gets hotter, which
  shortens its life. A worn cell shows as `--:--` (or `rtcKept: false`) after the car stood
  still for a short while: unplug it and plug in a new one.

## Touch controller (FT3168)

At address 0x38 on the same bus. No data sheet says any of this; it was measured on the board on 2026-12-23:

- **300 kHz, not 400.** At 400 kHz an answer of 32 bytes had a byte that was sent twice in 234 of 300 readings. At
  300 kHz in none of 300. All of the bus goes at 300 kHz (`src/app/i2c_bus.cpp`).
- **It falls asleep** without a finger on it, after 13.75 s, and does not answer the first time that it is asked again.
  With nothing else on the bus that costs one reading in 14 s. With the motion sensor at work beside it, it is often
  deaf then: for 4 s as a rule, up to 30 s was seen; with that sensor quiet, never. Register 0x87 is the time that it waits, in steps of
  1.25 s, one more than its value: at most 320 s. Nothing starts that time again but a finger, or having slept: not reading
  it, not its test mode, and not writing 0x86, 0x87, 0x88 or 0xA5 = 0.
- **So it takes a nap** every minute that there is no finger on the screen: 1 in register 0xA5 puts it to sleep, the next
  question wakes it, and no other device uses the bus meanwhile (50 ms, of which the motion sensor misses five readings).
  Measured with the motion sensor at work: 120 readings without an answer in a minute without naps (0x87 = 4), 1 in ten
  minutes with 199 naps, of which one did not wake it for 3 s, and none in 15 minutes with a nap every minute.
- **It can forget its settings**, and does so in the first seconds after every start of the dashboard: then it falls asleep
  after 13.75 s again. So they are written every 5 s. It can also be deaf at the start: `src/tasks/touch_task.cpp` goes on
  trying every 2 s.

## Motion sensor (QMI8658)

The accelerometer for the G-forces is on the same I2C bus (GPIO47/48, 300 kHz), at address 0x6B, or 0x6A on a
board with its SA0 pin the other way. Register 0x00 reads 0x05. The registers are those of QST's data sheet of the QMI8658A;
`src/input/motion_sensor.cpp` is the only place that knows them.

| Register | Written | For |
|---|---|---|
| 0x60 RESET | 0xB0 | a known start; 15 ms at most |
| 0x02 CTRL1 | 0x40 | addresses count up by themselves, low byte first |
| 0x03 CTRL2 | 0x14 | 4 g, 500 readings a second |
| 0x06 CTRL5 | 0x01 | its own low-pass filter, about 13 Hz |
| 0x08 CTRL7 | 0x01 | accelerometer on; the gyroscope stays off |
| 0x35–0x3A | read | x, y and z, 8192 to the g |

- **Its own task on core 0** (`src/tasks/motion_task.cpp`) reads six bytes a hundred times a second: 0.4 ms of the bus
  each time. Every transfer has the bus for itself, so touch and clock wait for that at most.
- **No sensor, or one that stops:** the G-forces show `--` and everything else goes on. One that stops answering, or gives
  the same bytes for half a second, is set up again every two seconds.
- **Any angle will do.** Levelling (Display tab, "Motion sensor") measures gravity while the car stands still on level
  ground: that says which way is down. Which way is forwards it cannot say: that is taken from the screen, which looks
  at the driver, and set right with "Screen turned" when it does not. The same measurement takes off what the sensor
  itself is beside the truth (up to 0.1 g).
- **How the sensor's axes lie on the board** is in `kOut` and `kPanelTop` of `src/input/motion_sensor.h`. Waveshare does not
  document it. The console command `motion` shows what it measures: lying on its back the board has z at about -1 g, and
  standing upright y at about -1 g. Measured on 2026-12-22 leaning back with the picture upright: y -0.86, z -0.53 g.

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
- **GPIO43/44** (the UART connector, `pins 43 44`) work too, and the bench dashboard uses
  them. One catch: the chip's ROM prints its boot text on GPIO43 at every reset, so at
  every restart about 20 ms of serial data goes onto the bus as bit errors for the other
  node. On the bench the simulator went bus-off in one restart of three to ten, and recovered
  by itself within a second. GPIO17/18 do not have this. (An eFuse can silence the boot
  text, but burning it cannot be undone: not done.)
- **Termination:** a CAN bus needs 120 Ω at both ends (≈ 60 Ω measured between CANH and CANL
  with power off). Many SN65HVD230 breakouts have a 120 Ω resistor fitted. Check how the
  ME442 side is terminated before adding or removing one.

## Power in the car

The board runs from **5 V**, at least 1 A. The car gives 12 V to more than 14 V: never connect
that to the board, not through a cut USB cable either. There is always a converter in between.

| | Option | For | Work |
|---|---|---|---|
| **A** | Dashcam hardwire kit with a USB-C plug | permanent use (recommended) | two wires, nothing to cut |
| **B** | Own converter, 5 V through a USB-C cable | a test, or longer with the surge diode | cut a cable |
| **C** | Own converter, 5 V on the board's `VBUS` pin | no room for a USB-C plug | fine soldering; the easiest one to get wrong |

No room behind the screen? First try a 90° USB-C plug or adapter (the up/down kind, so that the
cable runs along the back of the board): A and B then still work.

These steps come from the schematic (V1.2) and the parts' data. None of the three has been
tried in a car yet.

### The 12 V side (all options)

1. Ignition off, and disconnect the battery's minus.
2. Put an add-a-fuse (fuse tap) of the right size in the place of a fuse that is only live with
   the ignition on, such as the cigarette lighter's. The original fuse goes back into one slot,
   a **2 or 3 A** fuse for the dashboard into the other.
3. The add-a-fuse's wire goes to the converter's plus (red wire or `IN+`). The converter's minus
   (black wire or `IN-`) goes to bare metal of the car: the same ground point as the ECU.
4. Connect the battery and measure, **without the board**:
   - Ignition on: about 12 V on the add-a-fuse's wire. Ignition off: 0 V. If it stays live, the
     dashboard drains the battery: choose another fuse.
   - Ignition on and the *original* fuse taken out: the wire must still have 12 V. If not, turn
     the add-a-fuse around.
   - The converter's output: **4.9–5.2 V**, plus and minus the right way round. Measure again
     with the engine running.
5. Only then connect the board, with the ignition off. Keep the cables away from the pedals, the
   steering column and the airbags.

While the engine is cranking the screen may go off and start again: that is normal.

### Option A: dashcam hardwire kit

A kit "12–24 V to 5 V" with a USB-C plug and at least 1 A. The box in the cable is the converter.

- Two wires: red to the add-a-fuse, black to ground. The USB-C plug goes into the board.
- Three wires (BATT, ACC, GND): put BATT and ACC both on the add-a-fuse, so that everything goes
  off with the ignition. The colours differ per brand: go by the labels.
- These kits switch off at a low battery voltage (often about 11.6 V). With the engine running
  the screen must stay on.
- Check the first time with something cheap, such as an old phone: it must charge.

### Option B: own converter and a USB-C cable

For a small buck module with a fixed 5 V output, such as the **MP1584EN** (7–28 V in, 3 A).

    add-a-fuse (2 A) ──┬── IN+  [converter]  OUT+ ── red   ──┐
                       │                                     ├── USB-C plug → board
                  1.5KE18A (stripe to plus)                  │
                       │                                     │
    car ground ────────┴── IN-               OUT- ── black ──┘

1. Take a short, thick USB-A to USB-C cable and cut off the **USB-A** plug.
2. Red goes to `OUT+`, black to `OUT-`. Cheap cables sometimes use other colours: measure. The
   data wires (green and white) are not used: insulate them from each other.
3. The cable carries both plus and minus, so the board needs no separate ground wire for its
   power. The CAN transceiver keeps its own GND wire to the board.

- **Surge diode:** the module has no protection against reversed wires and little margin above
  28 V, while a car can give higher peaks (load dump). If it fails, 12 V can reach the board. A
  TVS diode **1.5KE18A** between `IN+` and `IN-`, stripe to plus, limits peaks to about 25 V, and
  with reversed wires it lets the fuse blow. It only works together with the fuse. Not the
  1.5KE18**CA** (no help against reversed wires) and not a 1N400x (no help against peaks).
  Without the diode: for a short test only.
- The module is a bare board: heat-shrink around it, fixed in place, not against metal, and with
  some air, because it gets warm.
- `IN-` and `OUT-` must be connected inside the module (measure without power): the CAN signal
  needs the same ground as the ECU.

### Option C: own converter and the board's pins

The converter as in option B, with its diode. Its output goes to the pin header instead of the
USB-C plug. With the back of the board towards you and the USB-C port down, it is the **left**
header (J1 on the schematic), outer row, at the bottom:

| Pin | Connect |
|---|---|
| `GND` (J1 pin 6) | `OUT-` |
| `VBUS` (J1 pin 4) | `OUT+`, 5 V |
| `BAT` (J1 pin 2) | **nothing**: it is for a 3.7 V battery, and 5 V can destroy the board |

- `VBUS` is the same line as the 5 V of the USB-C port (`USB_5V`). From there it goes through D2
  to the 3.3 V regulator, which takes at most 5.5 V.
- **Never 5 V on `3V3`**, and none on the BAT or RTC battery connectors.
- **Never power the board from the car and from USB at the same time.** Nothing separates the
  pin from the USB port, so the two supplies push against each other and can damage the
  computer. Put a plug in the 5 V wire and pull it before connecting USB. Updating works over
  Wi-Fi (the Update tab), so USB is rarely needed in the car.
- The pins are very close together (about 1.27 mm, estimated from the photo): ordinary
  breadboard wires do not fit. Use a matching connector or a fine soldering tip.
- Before the first power: no connection between `VBUS` and `BAT`, nor between `VBUS` and `GND`.
- Insulate the wires and fix them in place, so that vibration does not pull on the pins.

## CAN behaviour

- The firmware never transmits application frames.
- Default is **normal mode**: the controller ACKs frames in hardware but sends nothing else.
  This is required when the dashboard and the ECU are the only two nodes; without an ACK
  the ECU reports CAN errors.
- **Listen first:** at every start the dashboard listens only, and switches to normal mode
  once it has received clean frames (about a second). A wrong bitrate so never disturbs the
  bus: the dashboard stays listen-only and says so (see below).
- While listening, the TX pin is not connected to the controller and is held recessive
  (high), also after the CAN driver stops: in listen-only mode at a wrong bitrate the
  ESP32-S3 otherwise still drove dominant bits (on the bench: about 220 bit errors per
  second at the other node).
- `listen on` switches to listen-only (no ACK, no error frames).
- **Too many bus errors:** in normal mode the controller answers a frame it reads wrong with an error
  frame, which destroys that frame for every node. So with a bad contact of its own, or a wrong bitrate,
  the dashboard stops acknowledging and only listens (`dash::BusGuard`): after a second without a good
  frame in which there were 20 errors or the line did move (an overload frame is no error, but it does destroy the frame), after 5 seconds of the last 10 with 2 % errors or more, or after 3 with 10 % or
  more (and at least 3 errors: of an ECU with few messages one is 2 % already). It acknowledges
  again after two quiet seconds (at most 0.5 % errors), but not before 2 s, and the next times 10, 30, 60 s
  and 5 minutes; ten minutes without trouble start that again.
  - With only the ECU and the dashboard on the bus the waits are 2, 5 and then 10 s: nobody else is disturbed, and there are no
    values until it acknowledges. It sees that by itself (`dash::BusCompany`): the ECU then fills the bus with one and the same frame,
    while with another device that acknowledges the messages go on. In doubt the waits are the long ones.
  - The screen shows nothing of a short one. After 3 s without values it says "CAN trouble, trying again", in the calm colour of a
    notice, until they are back (`dash::HeldUp`). That is no alarm, and no signal is called lost meanwhile. "No CAN data" is for a bus on
    which nothing happens. The Live tab has the state, the errors and the wait, the log of a drive a mark.
- **Many errors at once:** the interrupt that counts them takes the TX pin off the controller as soon as eight frames more went wrong
  than good ones made up for (`dash::HarmLimit`), so a bad contact of the dashboard cannot put the ECU off the bus. After 0.3 s without errors it
  acknowledges again; the seventh time within ten seconds is the trouble above.
  When it goes wrong again and again right after that, it waits for ten seconds without any error (or half a minute with few), as nothing else brings the ECU's error counter down.
  - The price of only listening, with only the ECU and the dashboard on the bus: nobody acknowledges, the ECU reports CAN
    errors and keeps repeating the same frame. A frame that is the same as the one right before it (while there are errors: as the
    last one within a second) is not taken for a new value then (`dash::RepeatFilter`), so no value stays on the screen as if it were of now:
    they show "--" until the dashboard acknowledges again.
- **Bit timing:** 20 time quanta per bit, sample point 80 %, SJW 3, at every bitrate
  (`dash::standardBitTiming`). The ESP-IDF 5.5 default at 125k/250k (sample point 85 %,
  SJW 1) gave bus errors in about 0.3 % of the frames on the bench; see
  [simulator.md](simulator.md), "Bus errors".
- **Bitrate auto-detection** (`bitrate auto`, default) tries 500k, 1M, 250k and 125k in listen-only
  mode and picks the first one with error-free frames. In a two-node setup nobody ACKs during
  that probe. The ECU's first frames then end in error frames, but after 16 of them the ECU
  is error passive: its error flags are recessive from then on, and a listener sees clean
  frames. On the bench (the simulator with ACK, only the two boards) the detection found
  250k that way. If it finds nothing, the profile's bitrate (500k for the ME442) is used, or the one
  it found before, listening first as above. If that gives only bus errors and no valid frames for a
  second, the dashboard stays listen-only and tells you to set the bitrate with
  `bitrate <125|250|500|1000>`. The bitrate is stored in the active profile
  (`profile.json`, see [profile-schema.md](profile-schema.md)), because it belongs to the ECU.

## Bench simulator

A second board sends an ECU's frames to the dashboard on the bench (see
[simulator.md](simulator.md)): an "ESP32 Mini" (classic ESP32, CH9102F USB-serial) with a
Waveshare SN65HVD230 CAN Board. **Never on the car's bus.**

| SN65HVD230 (simulator) | ESP32 Mini | Notes |
|---|---|---|
| 3V3 | 3V3 | not 5 V |
| GND | GND | |
| CTX / TX | **GPIO21** | default; `pins <tx> <rx>` in the simulator's console |
| CRX / RX | **GPIO22** | default |

Between the two transceivers: CANH to CANH, CANL to CANL, GND to GND, a short twisted pair.
With both boards unpowered, about 60 Ω between CANH and CANL (120 Ω at each end). The
simulator's BOOT button (GPIO0) picks the next scenario; its LED (GPIO2 by default, `led`)
blinks while it sends.

## Display notes (AMOLED)

- The panel is driven like the vendor demo (`waveshareteam/ESP32-S3-Touch-AMOLED-1.43`,
  `lcd_bsp.c`): QSPI (mode 0, 40 MHz, 32-bit command header; with the SPI driver itself, not
  ESP-IDF's slower `esp_lcd`), the vendor's init sequence per controller, controller ID from register 0xDA (0x86 =
  SH8601; the CO5300 does not answer, so it reads 0xFF). LovyanGFX only draws into sprites.
  Its own `Panel_CO5300` left this board's screen completely white, so it is not used.
- No answer is the only sign of a CO5300, so **a panel that is not connected, or broken, is taken for one
  too**: the start then seems to work and the screen stays dark. The log says it at every start ("no ID
  from the controller: taken for a CO5300"). `panel co5300|sh8601` sets it by hand.
- When the start does fail (no memory, the SPI driver refuses), the driver gives everything back and the
  display task tries again after 1, 2 and 4 s and then every 10 s; `stats` counts it. `test displayfail
  <n>` shows it.
- Black background and only small areas redrawn: AMOLED pixels age with use, and a static
  dashboard runs for hours. The picture moves 2 px every 3 minutes (`shift on|off`).
- Brightness is a panel command (`bright 0..255`), there is no backlight PWM.
- The controller ignores drawing windows with odd x/y/width/height; the compositor aligns
  what it sends to even pixels.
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
