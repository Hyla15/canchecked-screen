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

- **Alerts** (built 2026-12-09, still to be seen on the real screen), configurable per
  value, with three strengths:
  1. the value's number changes colour;
  2. the value's background changes colour;
  3. the most severe: the **whole screen background flashes** in a configurable colour.
  No buzzer. Bit masks such as `EPS_Ev_Msk` with the bit text from the DBC.
- **Sniffer:** raw frames with the decoded values next to them.
- **Updates from GitHub**, only with internet on the Network tab: the dashboard shows that a
  new version exists, the user approves it, then a second dialog warns to keep the power on
  ("Keep the ignition on and don't disconnect power"), then it downloads and installs with
  a progress bar. A failed update falls back to the previous version. A GitHub Actions
  workflow publishes the `.bin` per release. While the repository is private this needs a
  read-only token (to be decided).

## Phase 4: profiles and DBC upload

- Profiles page (list, active, rename, delete, export/import), moved here from phase 3.
- DBC upload with automatic mapping, plausibility check, keeping the mapping on re-upload,
  advanced overrides.

## Later

- Switching pages by touch (swipe/tap).
- Rotary/push knob: check the part before ordering. Free pins: 1, 2, 5, 6, 7 (and 16 when no
  buzzer is used). A rotary encoder with push needs 3 pins, a 5-way switch 5; an I2C
  version shares the touch bus (GPIO47/48) and needs no extra pins.
- Simulation firmware for a second ESP32.
