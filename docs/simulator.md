# Simulator (plan)

Status: **plan**, written 2026-12-10. Nothing of this is built yet. Once it is, this file
becomes the simulator's manual.

The spec asks for a second firmware with which a second ESP32 sends fake frames, so the
dashboard can be developed at the kitchen table instead of in the car. The plan is to test
everything that needs a real CAN bus there first, and to go to the car only after that.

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

GPIO21/22 are on every ESP32 devkit and are not strapping pins. Avoid 0, 2, 5, 12 and 15
(strapping), 6–11 (flash) and 34–39 (input only, fine for RX but not for TX).

Bus between the two transceivers: **CANH to CANH, CANL to CANL, GND to GND**, a short
twisted pair. A CAN bus needs 120 Ω at both ends. With both boards unpowered, measure
between CANH and CANL:

- about **60 Ω**: right (both ends terminated);
- about 120 Ω: only one end is terminated, add 120 Ω at the other end;
- 40 Ω or less: too many resistors on the bus, remove one.

Both boards run from USB.

### Two boards on one laptop

The dashboard shows up as a native USB serial device, the simulator as a CH9102/CH343
serial port. `pio device list` shows both. Always name the port, so the wrong board is
never flashed:

    pio run -e sim -t upload --upload-port COM7
    pio device monitor -e sim -p COM7

If no COM port appears for the CH9102F, Windows needs the WCH CH343 driver.

On the first upload, the PlatformIO log says which chip it is ("Chip is ESP32-D0WD...").
If it turns out to be another ESP32 variant, only the `board` line of `env:sim` changes.

## How it works

### Frames from the DBC

The simulator sends the messages of one of the three ECUs in `test/fixtures/`: ME442
(`ME1_4.dbc`), ECUMaster EMU Black (`emu_black.dbc`) and Haltech (`Haltech_Broadcast_V2.dbc`).
These are the same DBCs the dashboard's profiles come from, so the automatic mapping can be
tested on a real bus too.

- A Node script, `tools/make_sim_ecus.mjs`, reads the DBCs with the web interface's own
  parser and automatic mapping, and writes `src/sim/generated/sim_ecus.h`: per ECU the
  messages (ID, standard/extended, DLC, period), their signals (bit layout, factor, offset)
  and which channel each signal carries, with the unit conversion. This is the same logic
  the mock server uses (`tools/mock_server.mjs`, `carFrames`). The generated file is
  committed; `--check` and a JS test fail when it is out of date, like the seed profile.
- **Message rates:** the DBC's `GenMsgCycleTime` where it has one (the Haltech DBC does).
  ME1_4 and the EMU DBC have none: 50 Hz, and 0x340 at 10 Hz, as in the mock server. The
  dashboard's sniffer shows the real rates once it is in the car; those go into the
  generator as the ME442's defaults.
- Signals that carry a channel get the scenario's value (converted to the signal's unit).
  Other signals get a slow wave inside their DBC range, as in the mock server. Signals
  named like a counter (`count`, `counter`, `alive`) count up by one per frame.
  Multiplexed signals: page 0 only (none of the three DBCs uses multiplexing).

### Encoder

The reverse of the decoder goes into `lib/dashcore` (`encoder.h`): writing a physical
value into a frame (raw = (value − offset) / factor, rounded and clamped to what the bits
hold; Intel and Motorola; signed; float32/float64). Native tests check that encoding and
then decoding gives the value back, using the vectors of `test/fixtures/decode_vectors.json`,
and that the C++ encoder writes the same bytes as `tools/can_encode.mjs`.

Scenario values and the message schedule are plain functions of time, also in
`lib/dashcore`, so they get native tests as well.

### Firmware (`env:sim`)

A separate PlatformIO environment for the classic ESP32 (`board = esp32dev`), code in
`src/sim/`; `env:dash` leaves `src/sim/` out. The dashboard firmware stays receive-only:
the transmit code exists only in the simulator build.

- **TWAI** with the ESP-IDF 5.5 node driver (`esp_twai_onchip.h`), like the dashboard.
  Normal mode by default: a frame needs an ACK, which the dashboard gives. `ack off`
  switches to the controller's self-test mode, in which frames need no ACK: like a car bus
  with other nodes that acknowledge, so the dashboard's bitrate detection can be tested.
- A **transmit task** sends every message when it is due. `status` shows frames sent, send
  errors, ACK errors, the bus state (active, warning, passive, bus-off) and the bus load at
  the chosen bitrate, with a warning above about 70 %. Bus-off recovers by itself.
- **Settings** (ECU, scenario, bitrate, pins, ACK mode, skipped messages) are kept in NVS,
  so after a reset or power loss the simulator carries on as before.
- **BOOT button:** next scenario. **LED** (if the board has one, often GPIO2): blinks while
  sending, stays on with bus errors.

### Scenarios

Values are in the dashboard's units; per ECU they go into whichever signal carries that
channel.

| Scenario | What it does | Tests on the dashboard |
|---|---|---|
| `idle` | warm engine at idle, small variation | basic values, units, decimals |
| `sweep` | RPM slowly from idle to above the shift RPM and back | shift lights (pairs one by one, flash at the shift RPM), RPM at ≥ 20 updates per second |
| `drive` | everything moving, like the mock server | layouts, custom layout, long runs |
| `warmup` | cold start: coolant and oil from 20 °C to working temperature | colours, plausibility while values climb |
| `alerts` | coolant too hot, oil pressure too low, battery too low, in turn | the three alert strengths, stopping the flashing |
| `flags` | each bit of the bit-mask signals (such as `EPS_Ev_Msk`) on in turn | bit alerts with the names from the DBC |
| `limits` | values outside their plausible range for a few seconds | the Live tab's plausibility marker |
| `dropout` | every 20 s one message stays away for 5 s, in turn | `--` for stale values, and back |
| `fixed` | values set with `set <channel> <value>` | anything by hand |

### Faults

Separate from the scenario, so they combine with every scenario:

- `skip <id>` / `skip none`: leave messages out (a profile that does not fit the car).
- `noise on|off`: also send a few IDs that are not in the DBC (the sniffer's unknown IDs).
- `bitrate 250|500|1000`: a bitrate that does not match the dashboard's profile.
- `ack off|on`: send without needing an ACK (see TWAI above).
- `stop` / `start`: no frames at all ("no data" on the dashboard).

### Console

On USB serial at 115200 baud: `help`, `status`, `ecu me442|emu|haltech`,
`scenario <name>`, `set <channel> <value>`, `rate <id> <hz>`, `skip`, `noise`, `bitrate`,
`ack`, `pins <tx> <rx>`, `stop`, `start`, `values` (the current value per channel, to
compare with the dashboard's Live tab).

## Build order

On a branch `simulator`, one commit per step, then a pull request.

1. **Encoder** in `lib/dashcore` with native tests, checked against the JS encoder.
2. **Generator** `tools/make_sim_ecus.mjs`, the generated table, and a JS test for it.
3. **Simulator firmware, basics:** `env:sim`, transmit driver, schedule, console (`status`,
   `ecu`, `bitrate`, `pins`, `start`, `stop`), settings in NVS. From here the first bench
   test is possible: frames on the dashboard's CAN tab.
4. **Scenarios, faults, BOOT button and LED.**
5. **CI** also builds `env:sim`; this file becomes the manual; `hardware.md` gets the
   simulator's wiring.
6. **Bench test round** with the list below; fixes in the dashboard as separate commits.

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

- Which chip is on the ESP32 Mini (see the first upload) and whether it has an LED.
- The ME442's real message rates (from the sniffer in the car).
- Later, if useful: a small web page on the simulator to control it from a phone, and the
  simulator firmware as a release file. Not in this plan.
