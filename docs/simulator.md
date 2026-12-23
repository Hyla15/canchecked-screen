# Simulator

A second firmware for a classic ESP32 with a CAN transceiver: it sends the messages of an
ECU from its DBC, with scenarios and faults, so the dashboard can be developed and tested at
the kitchen table instead of in the car. Everything that needs a real CAN bus is tested on
the bench first, and in the car after that.

Status: built 2026-12-11 (firmware `env:sim`, code in `src/sim/`, core in `lib/dashcore`
with native tests). The bench test round ran on 2026-12-14 and 15: see "Bench results".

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
| `status` | ECU, scenario, bitrate and pins, frames per second, bus load, frames sent, failed and not queued, bus errors of the last minute, TEC/REC and bus state (active, warning, passive, bus-off), bit timing, faults |
| `errors` / `errors clear` | every bus error by its code: kind (bit, stuff, form, CRC, ACK), direction and the place in the frame / clear the list |
| `values` | the scenario's value per channel now, in the dashboard's units, and the signal that carries it: compare with the dashboard's Live tab |
| `ecu me442\|emu\|haltech` | the ECU whose messages are sent (plus local ones, see "More ECUs for a bench test") |
| `scenario <name>` | see Scenarios; also the BOOT button |
| `set <channel> <value>` | a fixed value (channel as in the web interface: `rpm`, `clt`, `oil_press`, ...); switches to scenario `fixed`. `set <channel> off` or `set off` clears. Not kept after a restart. |
| `rate` | every message with its ID and rate |
| `rate <id> <hz>` / `rate <id> default` | another rate for one message (0 = not sent), until the next `ecu` or restart |
| `skip <id>` / `skip none` / `skip` | leave a message out (a profile that does not fit the car) / all back / list |
| `noise on\|off` | also send a few IDs that are not in the DBC (the sniffer's unknown IDs) |
| `bitrate 125\|250\|500\|1000` | CAN bitrate in kbit/s |
| `ack on\|off` | `off`: send without needing an ACK (the controller's self-test mode), like a car bus with other nodes that acknowledge, so the dashboard's bitrate detection can be tested |
| `resend on\|off` | `on`: a frame that fails goes out again until it arrives, as an ECU does (with `ack on` and only the two boards on the bus: what the car may be like). Out of the box each frame goes out once |
| `crowd <ids> [<frames/s>]` / `crowd off` | up to 600 other IDs, a third of them extended, as many frames a second as given or as fit on the bus: a busy bus for the sniffer. Until a restart |
| `jam <ms>` | random pulses on the bus instead of frames, for at most 5 s: a bad contact |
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
| `dropout` | `drive`, and in every 20 s one message stays away for the last 5 s, in turn | `--` for stale values, and back; the alarm for a lost signal |
| `fixed` | values set with `set <channel> <value>`, idle for the others | anything by hand |

The **BOOT button** goes to the next scenario. The **LED** blinks while frames go out,
stays on while there are bus errors (no ACK, wrong bitrate, bus-off), and is off when
stopped.

### Playing a log

A drive that the dashboard logged can be driven again on the bench: download the log on the Logs tab ("The log itself") and

    node tools/replay_log.mjs log-12.mxlog --port=COM5 --speed=4

with the simulator's port and no monitor open on it. It types `set <channel> <value>` on the console for you, 20 times a second, so any firmware of the
simulator does. `--loop` begins again at the end; Ctrl+C stops. The marks of the log are written as they pass. While the ECU was silent in the log, the simulator sends
nothing. Only channels can be played: no raw signals of a DBC, and no G-forces or differences, which the dashboard makes itself. A value that the
simulator's ECU has no signal for is refused there. Without `--port` it only says what is in the log.

Without hardware, the mock server plays one as well: `node tools/mock_server.mjs --replay=<file> --speed=4`.

### Faults

Separate from the scenario, so they combine with every scenario: `skip`, `noise`,
`bitrate`, `ack off`, `resend`, `jam` and `stop`/`start` (see the console). `status` lists the ones that are
on.

## How it works

### Frames from the DBC

The simulator sends the messages of one of the three ECUs in `test/fixtures/`: ME442
(`ME1_4.dbc`), ECUMaster EMU Black (`ECUMaster_EMU_Black_CAN_stream.dbc`, written from
ECUMaster's manual; see [profile-schema.md](profile-schema.md)) and Haltech
(`Haltech_Broadcast_V2.dbc`). These are the same DBCs the dashboard's built-in profiles come
from, so the automatic mapping can be tested on a real bus too.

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
  frame is sent once (no automatic retransmission, unless `resend on`), so without an ACK it counts as failed.
  A bus-off recovers by itself.
- A **transmit task** (core 0, every millisecond) sends every message when it is due; the
  console runs in `loop()` on core 1.
- **Settings** (ECU, scenario, bitrate, pins, ACK mode, skipped messages, noise, LED, stopped
  or not) are kept in NVS (namespace `sim`).

### More ECUs for a bench test

A DBC whose license does not allow it in this repository can still be tested on the bench:

    node tools/make_sim_ecus.mjs --local test/fixtures/local/rusEFI_CAN_verbose.dbc=rusefi ...

`<file.dbc>[=id[:periodMs]]` per ECU (period: for a DBC without `GenMsgCycleTime`, default
20 ms). It writes `src/sim/generated/sim_ecus_local.h`; git ignores that file and
`test/fixtures/local/`. Build and flash the simulator: `ecu` then lists those ECUs too.
`node tools/make_sim_ecus.mjs --local` with no files removes the file again; build and
flash once more.

## Bus errors

Both boards count every bus error by the controller's error code capture: the kind (bit,
stuff, form, CRC, ACK), the direction (receiving or sending) and the place in the frame.
`errors` lists them, `status` (simulator) and `stats` (dashboard) show the last minute as a
share of the frames, the error counters TEC and REC, and the bit timing as the registers
hold it. The Live tab shows the dashboard's errors of the last minute.

What the bench showed:

- **Bit timing.** With the ESP-IDF 5.5 default at 125k and 250k (sample point 85 %, SJW 1)
  about 0.3 % of the frames at 250k failed: the simulator saw bit errors while sending the
  data field, the dashboard stuff errors in the data field and the DLC. With SJW 1 a node
  can shift its sampling by only one time quantum per edge. Both
  boards now use 20 quanta per bit, sample point 80 % and SJW 3 at every bitrate
  (`dash::standardBitTiming` in `lib/dashcore`). After that: 0 errors in 5 minutes at 250k
  (124 570 frames), and in 60 s at 125k, 500k and 1M: 1, 1 and 0. With the old timing
  back (`timing 850 1` in the dashboard's console, until restart) the errors returned at
  once (342 in 45 s).
- **Error passive after the dashboard's boot text.** With the transceiver on GPIO43/44 the
  dashboard's boot text reaches the bus at every restart (see
  [hardware.md](hardware.md)). The simulator then counts receive errors, and as it only
  sends, no frame ever counts them down: `status` says "passive" with REC 128 or more while
  frames go out fine. `stop` and `start` clear it.
- **Bus-off that did not end.** The driver's recovery sometimes never finished; both boards
  now start the controller again when a recovery has not ended after a second
  (`dash::kBusOffRestartMs`).

## Bench test list

What is still open of it after the changes of 2026-12-22, step by step: [test-plan.md](test-plan.md).

1. **Wiring and basics:** about 60 Ω between CANH and CANL; the simulator's `status` shows
   frames sent and no ACK errors; the dashboard's CAN tab shows every ID at the right rate.
2. **Dashboard off the bus:** unplug its CANH/CANL; the simulator reports ACK errors; plug
   it back; both recover by themselves.
3. **Bitrate:** simulator at 250k while the profile says 500k: the dashboard drops to
   listen-only and says to set the bitrate. With `ack off`: bitrate auto-detection finds
   125k, 250k, 500k and 1M.
   - **Bad contact:** `timing <sample point> 1` in the dashboard's console, with other sample points
     until `stats` shows more than 2 % errors: after 5 to 10 seconds "CAN ... LO errors", and the
     simulator's bus errors stop (without ACK it counts ACK errors). `timing default`: normal at once. Then
     wiggle CANH at the dashboard: the waits in the log grow (2, 10, 30, 60, 300 s); one short pull
     must not start it.
4. **ME442 values:** the Live tab shows the simulator's `values`, in the right units.
5. **Profiles:** `ecu emu` while the dashboard uses the ME442 profile: missing messages are
   reported. Switch to the built-in EMU Black profile, or upload its DBC: values right. The
   same for Haltech (also a check of a busy bus).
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
    frames lost in the dashboard's receive queue. With `--load` a stress test at the same
    time: two browsers and two live pages reading, another page every few seconds, a profile
    stored and deleted every minute, and update checks; no value may go stale.
11. **Phone:** the web interface on a phone while the simulator sends.
12. **A signal that is lost**, ME442 `drive`, with a flashing alert on the oil pressure ("only if RPM
    is above 500"), on a page without it:
    - `skip <id>` of its message: within a second the screen flashes and the strip says "Oil P signal
      lost"; a click stops the flashing, the strip stays; `skip none`: gone after a second. The same for
      the RPM's message ("RPM signal lost", 30 s at most).
    - Both CAN wires out: "No CAN data" and a flashing screen for 30 s, then only `--`. Also with the
      dashboard's Wi-Fi password not used yet: the alarm goes before the password screen.
    - `stop`, as the ignition off: the same, and nothing after 30 s.
    - `rate <id> 0.3` for that message (one in 3.3 s) and a restart of the dashboard: no alarm in ten
      minutes. Without the restart one may come in the first ten seconds, until it knows the new rate.
    - No alarm at: another profile, demo on and off, `listen off` in the dashboard's console (CAN starts again), a GIF
      of 1.6 MB uploaded, a profile saved.
13. **Safe mode:** with a profile of your own and a flashing alert, `test crash` three times: the
    standard screen, "SAFE", your profile's values, and the alert flashes. Three times more: a red strip
    "Safe mode: no values", nothing decoded. `reboot`: everything as before.
14. **A storage that cannot be opened:** save a backup first. `test nostorage`: the screen shows a new Wi-Fi
    password under "Storage error: no values", and the red strip on every page after a click. The web page
    shows the banner; saving is refused; `stats` says listen-only. `reboot`: everything as before, also
    the Wi-Fi password.
    - On a board without anything to lose: `test nostorage`, then erase the storage on the web page. It
      starts as a new one, and the backup can be put back.
    - A new board, or one after `pio run -e dash -t erase` (this deletes everything): starts without
      any work, and the boot report says "a new board".
15. **A screen that does not start:** `test displayfail 4` while the simulator sends: the log tries again after
    1, 2, 4 and 10 s, the web page shows values meanwhile, then the screen shows the page at once, without
    the startup animation. `stats` says 4 failed starts, and as much free memory as after a normal start.

## Bench results

2026-12-14 and 15, dashboard on GPIO43/44, both boards on this branch. `tools/bench.py`
runs the checks (`python tools/bench.py all`, or one at a time: `errors`, `compare`,
`edges`, `flags`, `skip`, `noise`, `bitrate`, `boot`, `soak`, `stress`, `canlimit`); it
compares the simulator's `values` with the dashboard's live values and with the web page's
own decoder reading the raw frames from `/api/frames`. From a home network it needs the secret of a
browser that has logged in to the page (docs/web-api.md, Security): `localStorage['dash.device']` in the
browser's developer tools, in the environment variable `DASH_KEY`.

| ECU | Bitrate | Mapping | Values, edges, skip, noise | Bus errors |
|---|---|---|---|---|
| ME442 (`ME1_4.dbc`) | 250k fixed | 16 channels, checked by hand against the DBC; the same with and without live frames | all pass; bit flags 0–6 by name | 0 in 5 min (124 570 frames) |
| EMU Black | 500k fixed; built-in profile: auto, found 500k | 15 channels; uploaded on the Profiles tab, and the built-in profile | all pass (no channel for its bit masks) | 0 |
| Haltech | 1M; built-in profile: auto | 15 channels, 62 IDs on the bus; uploaded, and the built-in profile | all pass | 0 in 60 s (87 245 frames); 0 in 144 031 frames with the built-in profile |

Four more DBCs, tested from local files and **not in this repository** (rusEFI's GPL
would set conditions for this repository, the others give no license at all):

| DBC | Source | License | Bitrate | Mapping | Bench |
|---|---|---|---|---|---|
| rusEFI `rusEFI_CAN_verbose.dbc` | github.com/rusefi/rusefi, `firmware/controllers/can/` | GPL-3.0 with extra terms of rusEFI | 500k | 13 channels | all pass |
| MaxxECU `MaxxECU_Default_CAN_protocol_v1.3.dbc` | maxxecu.com, downloads (`MaxxECU_Default_CAN_protocol_v1.3.zip`) | none given ("Copyright MaxxECU") | 500k | 15 channels | all pass |
| Megasquirt `Megasquirt_simplified_dash_broadcast.dbc` | msextra.com/doc/pdf/ | none given (a disclaimer only) | 500k | 11 channels | all pass |
| Megasquirt `Megasquirt_CAN-2014-10-27.dbc` (64 messages) | msextra.com/doc/pdf/ | none given (a disclaimer only) | 500k | 13 channels (period 100 ms) | all pass |

They showed names and units the automatic mapping did not know yet (rusEFI `IntakeTemp`,
MaxxECU `Lambda_Average` and units like `pressure:kPa`, Megasquirt `VSS1` in m/s, and
more): added, with a test that uses its own small DBC fragment. The rusEFI DBC gives
`BattVolt` the unit "mV" with factor 0.001, so it holds volts: the mapping leaves it out
(a millivolt range cannot be a battery). That is a mistake in the DBC.

- **Busy bus:** Haltech's 62 messages (1400 frames/s) at 500k (38 % load) and 250k (76 %):
  no bus errors, values right. At 250k the simulator cannot queue all frames of a burst
  ("not queued" in `status`, about 0.5 %), as a real ECU on an overloaded bus would lose
  them; the dashboard shows the rest. The CAN tab lists all 65 IDs.
- **Bitrate:** a fixed wrong bitrate leaves the dashboard listening without disturbing the
  bus (0 errors at the simulator); with `ack off` the detection finds 125k, 250k, 500k and
  1M, and with ACK (only the two boards on the bus) it found 250k too (see
  [hardware.md](hardware.md), "CAN behaviour").
- **Dashboard restart while the simulator sends:** about 1300 frames go unacknowledged
  while the dashboard starts and listens first. Its boot text on GPIO43 put the simulator
  bus-off in one restart of three; it was back within a second. The dashboard counted no
  errors after its CAN start.
- **Dashboard off the bus** (`listen on` in its console): the simulator goes error passive
  without bus-off and is back as soon as the dashboard acknowledges again.
- **CAN wires pulled out** (2026-12-20, both at the dashboard for 20 s, ME442 `drive` at 410
  frames/s): the simulator went error passive (TEC 171) without bus-off, every frame without an
  ACK; the dashboard received nothing, its controller stayed active, and its screen showed `--`.
  Both were back within 2 s of the wires going in again, by themselves. Pulling and plugging made
  the dashboard count 605 errors (contacts that bounce), none after that.
- **Power loss** (2026-12-20, the dashboard's USB cable pulled): halfway through a `.bin` upload
  it started the firmware it had; while new firmware was tried out it went back to the one before
  by itself; while a picture was saved the old one stayed; while a profile was saved the start
  removed the half profile ("upload or delete that did not finish") and the others were all there,
  with the active one unchanged. See the improvement plan for the details.
- **Updates under traffic** (Haltech at 1M, 1400 frames/s): a `.bin` upload (17 s over
  Wi-Fi) and the online update from GitHub (v0.7.0, 29 s download) both installed and
  started fine, with 0 errors at the simulator. Meanwhile the dashboard received only half
  (upload) or three quarters (online) of the frames: while flash is written the TWAI
  interrupt cannot run (it is not in IRAM), the controller's small receive FIFO overflows,
  and the driver drops the rest without counting it. The values stand still for those
  seconds; the dashboard restarts after the update anyway. See "Open points".
- **Long run:** 90 minutes of ME442 `drive` at 250k (`bench.py soak`): 2 214 434 frames
  sent, all received, 0 bus errors on either side, no restart, free memory level (about
  105 KB).
- **Stress test** (`bench.py soak --load`, 20 minutes of Haltech at 1 Mbit/s: 1400 frames/s,
  about 6000 web requests, 140 page switches, 10 profiles stored and deleted, update checks).
  It found two faults, both fixed:
  - the board restarted once: an update check (TLS) next to two browsers that kept loading
    left the idle task of core 0 no time for 10 s, and the watchdog took that for a hang.
    Only the CAN and the display task are watched now;
  - Haltech's temperatures (5 messages a second) went `--` for a moment when two frames in a
    row were lost while a profile was written. The limit now follows the time between a
    value's messages.
  After that: no restart, no stale value, no bus errors, no failed web request, the free
  memory back to the same level. 0.3 to 0.7 % of the frames were lost, while flash was
  written (see "Open points"); the longest pause of the screen was 1.5 s, with page switches
  and profile writes at once. Some update checks did not reach GitHub in time under this load;
  the dashboard tries again later.
- **Long run under load:** 60 minutes of ME442 `drive` at 250k, 50 of them with `--load`:
  1 476 441 frames sent, 0 bus errors, no restart, no stale value; 39 804 web requests, 728
  page switches, 47 profiles stored and deleted and 20 update checks, all answered. 0.58 % of
  the frames were lost while flash was written, none in the calm minutes. The free memory
  ended 2.5 KB lower, the same as after 13 and 20 minutes, so nothing leaks.
- **Crashes on purpose** (`test crash`): back within 11 s, safe mode after three in a row, with
  every stored file unchanged. Meanwhile nobody acknowledges the simulator's frames: it
  counts 1000 to 3500 bus errors, goes bus-off once at most, and recovers by itself.
- **CAN started again 300 times** (`bench.py stress`: both boards, `listen on`/`off`, and 60
  starts that failed on purpose): frames came in again every time, after 4.5 s at most.
  With starts that keep failing (`bench.py canlimit`) the dashboard restarted itself after
  33 s, then not again for 10 minutes, and CAN worked as soon as a start did.
- **Wrong ECU:** `ecu emu` with the ME442 profile: every value `--`; "Map all channels
  again" says the bus carries messages of another DBC.

### Branch `safer-home-login`, 2026-12-22

ME442 at 250k. The simulator's values, edges, flags, `skip` and noise all pass; 0 bus errors in 39 732 frames;
125k to 1M found; 100 CAN starts, each with frames again within 4.5 s. The rest of what passed is ticked in
[test-plan.md](test-plan.md). Of the branch itself, over the home network with scripts:

- **Codes:** a request sent again, or changed in its content, path, query, method, type, number or session, does
  nothing; nor does an upload with one bit changed, or one that broke off. 40 requests in a random order, 17
  sessions, five wrong passwords and a login that was overheard: as in [web-api.md](web-api.md), Security. After a
  restart the page's own `api.js` goes on without the password.
- **`wifi.json` of before:** its `key` is refused and leaves the file; without a `mode` the own Wi-Fi stays on.
  With the firmware of before back on the board the page is closed on the home network.
- **The own Wi-Fi:** off after 60 s with 1 minute set. With an imitated phone (a temporary build) that came,
  left and came back, off exactly 10 minutes after it left for the last time.
- **Load** (`bench.py soak --load`, 30 and 18 minutes): no restart, no stale value. The free internal memory is
  4 KB less than with `main` (82 and 86 KB), and both lose 4 KB more once under load and then stay level.
- **Little memory at the worst moment:** with an update check every 12 s next to that load the lowest free internal
  memory was 1.7 KB, and 6.3 KB with `main`. Nothing failed for it, but there is little room for more.

## What only the car can show

- Whether the ME442 really sends what `ME1_4.dbc` says, and at which rates.
- Termination and wiring in the car, electrical noise, the 12 V → 5 V supply and its ground.
- Ignition on and off many times; the screen in sunlight.

## Open points

- The ESP32 Mini has an ESP32-D0WD-V3 (revision 3.1). Whether its LED is on GPIO2 is still
  to be seen.
- The ME442's real message rates (from the sniffer in the car).
- Not measured yet: how long the 100,000 rounds of the page's password take on a phone when logging in (on
  the dashboard, when it is set: 6.5 s).
- Shortly after a start the dashboard sometimes loses the home network again (reason 200) or needs 25 to 35 s
  to join it, with a good signal (-57 dBm). It did so in most of ten restarts in a row on 2026-12-22, with
  `safer-home-login` as well as with the firmware of before it. Connections that are open then break off. It
  comes back by itself; the cause is not known.
- Once, after many bitrate changes during bus-off, the simulator could not start its CAN
  controller again ("Controller not available": the driver had not released the old
  node). It never came back, also not in hundreds of restarts on purpose (`bench.py stress`);
  both boards now delete such a node again before the next start.
- The ESP32-S3's boot text on GPIO43 reaches the bus when the dashboard starts while the ECU
  sends. GPIO17 as TX pin avoids it (a wiring choice, see [hardware.md](hardware.md)).
- Frames that arrive while flash is written are lost: a quarter to half of them during a
  firmware update, a few while a profile is saved (see "Bench results"); saving the screen
  settings lost none that could be measured. Keeping them needs the TWAI
  interrupt in IRAM (`CONFIG_TWAI_ISR_CACHE_SAFE`, so a rebuilt Arduino framework) and the
  receive callbacks in IRAM. Not worth it for an update.
- Still to do by hand (bench test list): the screen checks (6), the CAN wire unplugged for
  real (2), power loss (9) and the phone (11).
- Later, if useful: a small web page on the simulator to control it from a phone, and the
  simulator firmware as a release file.
