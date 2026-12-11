# Simulator

A second firmware for a classic ESP32 with a CAN transceiver: it sends the messages of an
ECU from its DBC, with scenarios and faults, so the dashboard can be developed and tested at
the kitchen table instead of in the car. Everything that needs a real CAN bus is tested on
the bench first, and in the car after that.

Status: built 2026-12-11 (firmware `env:sim`, code in `src/sim/`, core in `lib/dashcore`
with native tests). **Not yet run on the simulator board**: the bench test round below is
still to do.

> **Never connect the simulator to the car's CAN bus.** It sends the ECU's own message IDs
> and would fight the ECU. It is for a bench bus with the dashboard only.

## Hardware

| Part | What |
|---|---|
| Simulator board | "ESP32 Mini" with USB-C and a CH9102F USB-serial chip: a classic ESP32 (TWAI controller on board, 4 MB flash). |
| Transceiver | Waveshare SN65HVD230 CAN Board, 3.3 V: the same chip as on the dashboard. |
| Dashboard | The dashboard as it is, with its own SN65HVD230 (see [hardware.md](hardware.md)). |

### Wiring

| SN65HVD230 (simulator) | ESP32 Mini | Notes |
|---|---|---|
| 3V3 | 3V3 | not 5 V |
| GND | GND | |
| CTX / TX | **GPIO21** | default; `pins <tx> <rx>` changes it, no rebuild |
| CRX / RX | **GPIO22** | default |

GPIO21/22 are on every ESP32 devkit and are not strapping pins. `pins` refuses 0, 2, 5, 12
and 15 (strapping pins), 1 and 3 (the USB serial port), 6–11 (flash), and 34–39 for TX
(input only; fine for RX).

Bus between the two transceivers: **CANH to CANH, CANL to CANL, GND to GND**, a short
twisted pair. A CAN bus needs 120 Ω at both ends. With both boards unpowered, measure
between CANH and CANL:

- about **60 Ω**: right (both ends terminated);
- about 120 Ω: only one end is terminated, add 120 Ω at the other end;
- 40 Ω or less: too many resistors on the bus, remove one.

Both boards run from USB.

### Flashing, with two boards on one laptop

The dashboard shows up as a native USB serial device, the simulator as a CH9102/CH343
serial port. `pio device list` shows both. Always name the port, so the wrong board is
never flashed:

    pio run -e sim -t upload --upload-port COM7
    pio device monitor -e sim -p COM7

If no COM port appears for the CH9102F, Windows needs the WCH CH343 driver.

On the first upload, the PlatformIO log says which chip it is ("Chip is ESP32-D0WD...").
If it turns out to be another ESP32 variant, only the `board` line of `env:sim` changes.
The simulator keeps its settings in NVS; it has no file system, so there is nothing to
upload besides the firmware.

## Using it

After a start the simulator prints its status and starts sending at once. Out of the box:
ECU `me442`, scenario `drive`, **500 kbit/s**, TX GPIO21, RX GPIO22, normal mode (frames
need the dashboard's ACK). Everything you change is kept after a reset or power loss.

The dashboard's profile must have the same bitrate: the seed ME442 profile has 500 kbit/s
with auto-detection; a profile set to another fixed bitrate needs `bitrate 250` (or the
profile changed) first.

### Console

On USB serial at 115200 baud (a line ends with CR or LF):

| Command | What |
|---|---|
| `help` | the list of commands |
| `status` | ECU, scenario, bitrate and pins, frames per second, bus load, frames sent and failed, ACK and bus errors, bus state (active, warning, passive, bus-off), faults |
| `values` | the scenario's value per channel now, in the dashboard's units, and the signal that carries it: compare with the dashboard's Live tab |
| `ecu me442\|emu\|haltech` | the ECU whose messages are sent |
| `scenario <name>` | see Scenarios; also the BOOT button |
| `set <channel> <value>` | a fixed value (channel as in the web interface: `rpm`, `clt`, `oil_press`, ...); switches to scenario `fixed`. `set <channel> off` or `set off` clears. Not kept after a restart. |
| `rate` | every message with its ID and rate |
| `rate <id> <hz>` / `rate <id> default` | another rate for one message (0 = not sent), until the next `ecu` or restart |
| `skip <id>` / `skip none` / `skip` | leave a message out (a profile that does not fit the car) / all back / list |
| `noise on\|off` | also send a few IDs that are not in the DBC (the sniffer's unknown IDs) |
| `bitrate 125\|250\|500\|1000` | CAN bitrate in kbit/s |
| `ack on\|off` | `off`: send without needing an ACK (the controller's self-test mode), like a car bus with other nodes that acknowledge, so the dashboard's bitrate detection can be tested |
| `pins <tx> <rx>` | transceiver pins |
| `led <pin>\|off` | the board's LED (default GPIO2) |
| `stop` / `start` | no frames at all ("no data" on the dashboard) / send again |
| `reboot` | restart the simulator |

IDs are written as `0x305` or `773`.

### Scenarios

Values are in the dashboard's units; per ECU they go into whichever signal carries that
channel. Time counts from when the scenario was chosen.

| Scenario | What it does | Tests on the dashboard |
|---|---|---|
| `idle` | warm engine at idle (900 RPM, 88 °C, 14.1 V), small variation | basic values, units, decimals |
| `sweep` | RPM from 900 to 7800 and back in 20 s, at 50 frames per second | shift lights (pairs one by one, flash at the shift RPM), RPM at ≥ 20 updates per second |
| `drive` | everything moving, like the mock server | layouts, custom layout, long runs |
| `warmup` | cold start: coolant from 20 °C to 90 °C in about five minutes, oil to 100 °C in about eight, fast idle and rich while cold; then it stays warm | colours, plausibility while values climb |
| `alerts` | in turn, 10 s each: coolant up to 125 °C, oil pressure down to 0 kPa, battery down to 10.5 V; each gets there in 5 s, stays 2 s, then 3 s normal | the three alert strengths, stopping the flashing |
| `flags` | each named bit of the bit-mask signals (such as `EPS_Ev_Msk`) on in turn, 2 s each | bit alerts with the names from the DBC |
| `limits` | in turn, one channel 10 % above its plausible range for 4 s out of 8 | the Live tab's plausibility marker |
| `dropout` | `drive`, and in every 20 s one message stays away for the last 5 s, in turn | `--` for stale values, and back |
| `fixed` | values set with `set <channel> <value>`, idle for the others | anything by hand |

The **BOOT button** goes to the next scenario. The **LED** blinks while frames go out,
stays on while there are bus errors (no ACK, wrong bitrate, bus-off), and is off when
stopped.

### Faults

Separate from the scenario, so they combine with every scenario: `skip`, `noise`,
`bitrate`, `ack off` and `stop`/`start` (see the console). `status` lists the ones that are
on.

## How it works

### Frames from the DBC

The simulator sends the messages of one of the three ECUs in `test/fixtures/`: ME442
(`ME1_4.dbc`), ECUMaster EMU Black (`emu_black.dbc`) and Haltech (`Haltech_Broadcast_V2.dbc`).
These are the same DBCs the dashboard's profiles come from, so the automatic mapping can be
tested on a real bus too.

- `tools/make_sim_ecus.mjs` (`npm run sim:ecus`) reads the DBCs with the web interface's
  own parser and automatic mapping, and writes `src/sim/generated/sim_ecus.h`: per ECU the
  messages (ID, standard/extended, DLC, period), their signals (bit layout, factor, offset)
  and which channel each signal carries, with the unit conversion. This is the same logic
  the mock server uses (`tools/mock_server.mjs`, `carFrames`). The generated file is
  committed; a JS test fails when it is out of date.
- **Message rates:** the DBC's `GenMsgCycleTime` where it has one (the Haltech DBC has it
  for every message). ME1_4 and the EMU DBC have none: 50 Hz, and 0x340 at 10 Hz, as in the
  mock server. The dashboard's sniffer shows the real rates once it is in the car; those go
  into the generator (`periods` in `ECUS`) as the ME442's defaults.
- Signals that carry a channel get the scenario's value (converted to the signal's unit).
  Other signals get a slow wave of up to 10 units above their DBC minimum, as in the mock
  server; bit-mask signals stay 0 outside `flags`. Signals named like a counter (`count`,
  `counter`, `alive`) count up by one per frame. Multiplexed signals: page 0 only (none of
  the three DBCs uses multiplexing).

### Encoder, scenarios and schedule

`lib/dashcore` holds the parts that are plain functions, with native tests
(`pio test -e native`):

- `encoder.h`, the reverse of the decoder: raw = (value − offset) / factor, rounded (halves
  up) and clamped to what the bits hold; Intel and Motorola; signed; float32/float64.
  `test/fixtures/encode_vectors.json` holds the bytes `tools/can_encode.mjs` writes; the C++
  and the JS encoder are both checked against it.
- `sim_scenario.h`: every scenario's values as a function of time.
- `sim_schedule.h`: when each message is due (spread out, no catch-up burst after a stall,
  safe across the millis() wrap-around), and the bus load: the bits of every frame with the
  most stuff bits it can need, so `status` shows an upper bound. Above 70 % it warns.
- `sim_frames.h`: a message's frame from the scenario's values.

### Firmware (`env:sim`)

A separate PlatformIO environment for the classic ESP32 (`board = esp32dev`), code in
`src/sim/`; `env:dash` leaves `src/sim/` out. The dashboard firmware stays receive-only:
the transmit code exists only in the simulator build.

- **TWAI** with the ESP-IDF 5.5 node driver (`esp_twai_onchip.h`), like the dashboard. Each
  frame is sent once (no automatic retransmission), so without an ACK it counts as failed.
  A bus-off recovers by itself.
- A **transmit task** (core 0, every millisecond) sends every message when it is due; the
  console runs in `loop()` on core 1.
- **Settings** (ECU, scenario, bitrate, pins, ACK mode, skipped messages, noise, LED, stopped
  or not) are kept in NVS (namespace `sim`).

## Bench test list

1. **Wiring and basics:** about 60 Ω between CANH and CANL; the simulator's `status` shows
   frames sent and no ACK errors; the dashboard's CAN tab shows every ID at the right rate.
2. **Dashboard off the bus:** unplug its CANH/CANL; the simulator reports ACK errors; plug
   it back; both recover by themselves.
3. **Bitrate:** simulator at 250k while the profile says 500k: the dashboard drops to
   listen-only and says to set the bitrate. With `ack off`: bitrate auto-detection finds
   250k, 500k and 1M.
4. **ME442 values:** the Live tab shows the simulator's `values`, in the right units.
5. **Profiles:** `ecu emu` while the dashboard uses the ME442 profile: missing messages are
   reported. Upload `emu_black.dbc`: automatic mapping, values right. The same for Haltech
   (also a check of a busy bus).
6. **Screen:** `sweep` (shift lights), `alerts` (three strengths, knob click or Live tab
   stops the flashing), `flags` (bit alerts), `dropout` (`--` and back), `limits`
   (plausibility marker after a second), custom layout and clock with values moving.
7. **Sniffer:** all IDs, changed bytes light up, `noise on` shows unknown IDs.
8. **Updates under traffic:** the online update and a `.bin` upload while the simulator
   sends at full rate.
9. **Power loss** (still open from the v0.5.0 test):
   - power off **during** an update (from GitHub and during a `.bin` upload): after power
     on, the old version still runs;
   - power off **after** a successful update: the new version starts, with profile, layout,
     Wi-Fi and display settings kept (the clock shows `--:--` without an RTC cell until a
     phone connects);
   - power off while a profile is being saved: the old profile is still there.
10. **Long run:** one to two hours of `drive`: no restarts, free memory stays level, no
    frames lost in the dashboard's receive queue.
11. **Phone:** the web interface on a phone while the simulator sends.

## What only the car can show

- Whether the ME442 really sends what `ME1_4.dbc` says, and at which rates.
- Termination and wiring in the car, electrical noise, the 12 V → 5 V supply and its ground.
- Ignition on and off many times; the screen in sunlight.

## Open points

- Which chip is on the ESP32 Mini (see the first upload) and whether it has an LED on GPIO2.
- The ME442's real message rates (from the sniffer in the car).
- Later, if useful: a small web page on the simulator to control it from a phone, and the
  simulator firmware as a release file.
