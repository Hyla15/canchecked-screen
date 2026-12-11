# Roadmap

The phases follow [spec.md](spec.md), with the changes agreed while building. This file
records those decisions, so the spec stays the original assignment.

## General

- Everything the user sees is in **English**: the dashboard and the web interface.
- Internet is **optional**. The dashboard works fully on its own Wi-Fi access point. A home
  network or phone hotspot can be added on the Network tab; nothing depends on it.
- The dashboard's own access point stays available when it is connected to another network.

## Phase 3A: web interface

Status (2026-12-09):
- Built and tested with the mock server.
- On the board: boot, access point, web server and memory checked.
- Still to do: the test from a phone, and an update with rollback over Wi-Fi.

- Access point "MX5-Dash" with captive portal, `http://192.168.4.1` and `http://mx5dash.local`.
- Network tab: join a home network or phone hotspot (name and password), optional.
- Web interface built into the firmware (gzipped), mobile-first, dark, offline, reconnects
  by itself.
- **Live:** all values and the CAN status.
- **Display:** values on/off with label, unit and decimals; pages, each with a layout and
  its slot assignment; settings per layout are kept when switching layouts; which page the
  dashboard shows; refresh rate 0–10; brightness; rotation; colours.
- **Update:** upload a `.bin`; the file is checked (chip, image, dashboard firmware) before
  it can boot; a new version confirms itself once it runs, otherwise the board goes back to
  the previous one.
- **Input layer** for navigation: left, right, up, down, click. The web interface sends these
  now; a rotary/push knob (to be ordered) and touch will use the same actions later.

## Phase 3B: alerts, sniffer, GitHub updates

Built 2026-12-09/10 (firmware 0.4.0-dev). The update from GitHub works over a real
internet connection: on 2026-12-10 the board installed v0.5.0 from the release over the
home network. Still to see on the real screen: alerts and sniffer. Still to test: pulling
the power during and after an update (see [simulator.md](simulator.md), bench test list).

- **Alerts** per value, with three strengths:
  1. the value's number changes colour;
  2. the value's background changes colour;
  3. the most severe: the **whole screen background flashes** in a configurable colour.
  - Above or below a limit, or **one bit** of a bit mask such as `EPS_Ev_Msk`, with the bit
    names from the DBC and an optional text that replaces the label while the alert is on.
  - A knob click (or the Live tab) stops the flashing; the value keeps its colour until the
    alert is over.
  - No buzzer.
- **Sniffer** (CAN tab): every CAN ID with its latest bytes, rate and count; changed bytes
  light up; tap for the signals decoded with the DBC.
- **Updates from GitHub**, only with internet on the Network tab:
  - the dashboard looks for a new release by itself and marks the Update tab;
  - the user approves it, then a second dialog warns to keep the power on ("Keep the
    ignition on and don't disconnect power");
  - it downloads (SHA-256 checked when GitHub lists one) and installs with a progress bar;
  - a failed update falls back to the previous version.
  - A GitHub Actions workflow publishes `firmware.bin` for every version tag. The
    repository must be public for dashboards to download it.

## Phase 4: profiles and DBC upload

Built 2026-12-10; tested with the mock server (ME442, ECUMaster EMU Black and Haltech on
the bus), not yet on the board. The Haltech DBC was written from the protocol description
and is not checked against an ECU.

- **Profiles tab:** list with DBC file, size, date and CAN speed; use, rename, export,
  import, delete (not the active one). Every change is uploaded as staged files and
  committed in one step, so a power loss or a broken upload leaves the old profile.
- **DBC upload:** parsed in the browser; automatic mapping to the channels by name
  (aliases for ME442, ECUMaster EMU and Haltech among others), unit (with conversion:
  °F, K, bar, psi, mph, AFR/λ) and range; with CAN data the bus decides between
  candidates, and channels whose message is not received are reported. A short summary,
  and the channels go onto the screen's value list. A new profile becomes the active one.
- **New version of a DBC:** mapping, corrections and own signals are kept; changed, moved
  or missing signals are listed with what happened.
- **Advanced:** signal per channel with live value and conversion; corrections per signal
  (factor, offset, signed, byte order, start bit, length, CAN ID, unit) next to the DBC
  value, with Reset; own signals, so an ECU without a DBC works; CAN speed; map all
  channels again.
- **Live tab:** a value that stays outside its channel's plausible range for more than a
  second is marked.
- New channel `lambda_target` (Haltech and EMU send a lambda target).

## Your own layout (v0.5.0)

Asked for on 2026-12-10; built and tested with the mock server. On the board since v0.5.0,
not yet tested there.

- A page can have the layout **Your own**: the user drags values from a list onto the
  screen, moves them, resizes them by a corner and drags them off the screen to remove
  them. This is drag-and-drop after all (the spec chose buttons), because placing things
  freely needs it; adding a value also works with a tap.
- **Easy mode:** a grid, no overlap, everything on the screen (inside the circle).
- **Advanced mode:** free placement and overlap; the later item is drawn on top, with a
  see-through background. Forward and Backward change the order; X/Y/W/H can be typed.
- Per item: which value, big number, bar with its range. The CAN status line is an item
  too. At most 12 items per page; undo.
- **Clock** (asked for the same day): the time of day as an item, with or without seconds,
  24- or 12-hour. The time comes from the phone each time the web page connects (with its
  time zone, also for summer time), from the internet when there is one, and is kept in
  the board's RTC chip. Without a cell on the RTC battery header the RTC forgets the time
  when the power goes off; the clock then shows `--:--` until a phone connects.
- The first time, the page starts as a copy of the layout it had.
- The firmware draws items that overlap in one shared sprite, so they do not flicker.
- **Shift lights** (asked for the same day): eleven dots along the top edge of the round
  screen, on every page. As the RPM rises they come on from the outside in: three pairs of
  green, two pairs of orange, then the red one in the middle; at the shift RPM all of them
  flash. Only the shift RPM is set (Display tab); the first pair comes on at 80 % of it.
- **Startup screen** (asked 2026-12-10): a pixel-art raccoon, cat or monkey of our own
  spinning on a turntable while the dashboard starts, 1–5 s, or off (Display tab). A knob
  click skips it; after a crash or brownout it is left out. Built in (about 50 KB of flash
  each), so every update brings them along. Or your own picture or GIF: converted on the
  phone (placed on the round screen, 256 colours, as sharp as fits in 1 MB) and kept on the
  dashboard.

## Simulator

Planned 2026-12-10, built 2026-12-11, see [simulator.md](simulator.md). All five phases of
the spec are built; most of it has only run against the mock server. A second ESP32
(classic ESP32 "ESP32 Mini" with a Waveshare SN65HVD230) sends the frames of the ME442,
ECUMaster EMU or Haltech DBC, with scenarios and faults, so everything that needs a real
CAN bus is tested on the bench first and in the car after that.

Next: flash and wire the simulator, then the bench test round (simulator.md, bench test
list); fixes in the dashboard as separate commits.

## Later

- Switching pages by touch (swipe/tap).
- Rotary/push knob: check the part before ordering. Free pins: 1, 2, 5, 6, 7 (and 16 when no
  buzzer is used). A rotary encoder with push needs 3 pins, a 5-way switch 5; an I2C
  version shares the touch bus (GPIO47/48) and needs no extra pins.
