# Roadmap

The phases follow [spec.md](spec.md), with the changes agreed while building. This file
records those decisions, so the spec stays the original assignment.

## General

- Everything the user sees is in **English**: the dashboard and the web interface.
- Internet is **optional**. The dashboard works fully on its own Wi-Fi access point. A home
  network or phone hotspot can be added on the Network tab; nothing depends on it.
- The dashboard's own access point stays available when it is connected to another network. Since
  2026-12-22 a new dashboard turns it off some time after the start, see "The dashboard's own Wi-Fi
  goes off by itself" below.
- **No touch** (decided 2026-12-10): the screen is built into the car's dashboard, out of
  reach. A rotary/push knob is the only physical input. Changed on 2026-12-21: touch after all,
  as a spare (see "Touch screen" below).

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
  now; a rotary/push knob (to be ordered) will use the same actions later.

## Phase 3B: alerts, sniffer, GitHub updates

Built 2026-12-09/10 (firmware 0.4.0-dev). The update from GitHub works over a real
internet connection: on 2026-12-10 the board installed v0.5.0 from the release over the
home network. Still to see on the real screen: alerts and sniffer. Still to test: pulling
the power during and after an update (see [simulator.md](simulator.md), bench test list).

- **Alerts** per value, with four strengths:
  1. the value's number changes colour;
  2. the value's background changes colour;
  3. the whole screen background changes colour (since 2026-12-16);
  4. the most severe: the **whole screen background flashes** in a configurable colour.
  - Above or below a limit, or **one bit** of a bit mask such as `EPS_Ev_Msk`, with the bit
    names from the DBC and an optional text that replaces the label while the alert is on.
  - A knob click (or the Live tab) stops the flashing; the value keeps its colour until the
    alert is over.
  - No buzzer.
  - Since 2026-12-16 an alert can ask for more: only if one other value is above or below a limit
    too, and only when it lasts (up to a minute). One condition, no and/or.
  - Since 2026-12-16 an alert of a value that is not on the page shows in a strip at the bottom, with
    its text and value, as long as it lasts. Chosen by the user over the value large across the whole
    screen, and over a jump to the page that has it. Two choices per alert, both as the user asked:
    whether it shows on other pages at all (yes), and whether it stays as long as it lasts (yes) or
    disappears after a number of seconds.
  - Since 2026-12-16 an alert can also stay on for a time at least, also when the value is back
    sooner. And an alert's colour is taken as it is, without a look at the background: the dashboard used
    to leave a black number out on a black page, and on a GIF. A block of white behind such a number
    was built and taken out again: the user did not want it.
  - Since 2026-12-16 the alerts of one value work together: one lets the screen flash, another colours
    the number. Before, only the strongest showed.
- **Sniffer** (CAN tab): every CAN ID with its latest bytes, rate and count; changed bytes
  light up; tap for the signals decoded with the DBC.
- **Updates from GitHub**, only with internet on the Network tab:
  - the dashboard looks for a new release by itself and marks the Update tab;
  - the user approves it, then a second dialog warns to keep the power on ("Keep the
    ignition on and don't disconnect power");
  - it downloads (SHA-256 checked; without one it is not installed, since 2026-12-22) and installs with
    a progress bar;
  - a failed update falls back to the previous version.
  - Since 2026-12-20 one card shows the progress of every way to change the firmware: a file, a
    release, and the other firmware that is still on the dashboard ("Go back to …", or "Switch to …"
    when that one is newer). One bar from the start, through the restart and the trial, until it is
    clear what came of it; the card says that itself, so no message lies over the result.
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
- Items that overlap do not flicker (since 2026-12-15 the screen is put together in layers,
  see below).
- **Shift lights** (asked for the same day): eleven dots along the top edge of the round
  screen, on every page. As the RPM rises they come on from the outside in: three pairs of
  green, two pairs of orange, then the red one in the middle; at the shift RPM all of them
  flash. Only the shift RPM is set (Display tab); the first pair comes on at 80 % of it.
- **Startup screen** (asked 2026-12-10): a pixel-art raccoon, cat or monkey of our own
  spinning on a turntable while the dashboard starts, 1–5 s, or off (Display tab). A knob
  click skips it; after a crash or brownout it is left out. Built in (about 50 KB of flash
  each), so every update brings them along. Or your own picture or GIF: converted on the
  phone (placed on the round screen, 256 colours, as sharp as fits in 2 MB) and kept on the
  dashboard.

## Gauge designs and page backgrounds (asked 2026-12-12)

- **Gauge designs:** Classic (the gauge as it was, pixel for pixel), Sport, Ring, Segments
  and Vintage, each with its own colours and options (arc, scale numbers, minor ticks,
  needle or band thickness). Adding a value to a "Your own" page asks how to show it
  (Number or one of the designs as small previews; the last choice is ready); tapping a
  gauge shows its design and colours, and "Make this the default look" sets the look of
  every gauge without one of its own, also on the fixed layouts. Alert zones keep the alert
  colours.
- **Page backgrounds** (Display tab, "Background and colours"): the theme colour, a picture
  or a GIF from the phone (converted in the browser, kept on the dashboard, up to 32 files
  of 2 MB, darken 0–90 %), and optionally a raccoon, cat or monkey in five sizes that lives
  between the values: jokes every 20–60 s, dozes when idling, holds on at high RPM, startled
  by the shift lights. "Try it" plays them in the preview. "Still while driving" stops the
  background above a speed (or RPM). A warning about burn-in comes with every picture.
- **How it was drawn** (one buffer for the background, bands sent in the time that was left,
  overlapping items in one sprite) made a GIF slow and was replaced three days later: see
  "Shift lights in front, smooth GIFs".
- **Code review** (2026-12-14): shared code in one place in the firmware, the web page and the
  tools (widgets on one canvas base, one picture upload, one dialog and save bar, the Display
  tab in one module per card), with the C++/JS pairs kept on purpose. Measured A/B on the board
  before and after, same script: no difference in how the screen keeps up.

## Simulator

Planned 2026-12-10, built 2026-12-11, see [simulator.md](simulator.md). All five phases of
the spec are built; the screen and the web interface run on the board. A second ESP32
(classic ESP32 "ESP32 Mini" with a Waveshare SN65HVD230) sends the frames of the ME442,
ECUMaster EMU or Haltech DBC, with scenarios and faults, so everything that needs a real
CAN bus is tested on the bench first and in the car after that.

Bench test round, 2026-12-14 and 15 (results in simulator.md, "Bench results"). Decided
along the way:

- **Bit timing:** 20 quanta, sample point 80 %, SJW 3 at every bitrate on both boards,
  instead of the ESP-IDF 5.5 default (85 %, SJW 1 at 125k/250k), which gave bus errors in
  about 0.3 % of the frames. `timing` in the console tries another one until restart.
- **Listen first:** the dashboard starts every bus in listen-only mode and acknowledges
  only after clean frames; at a wrong bitrate it stays listening and says so. While it
  listens the TX pin is off the controller and held recessive, also after a stop.
- **Bus-off:** a recovery that has not ended after a second restarts the controller (both
  boards). Warning and error passive come from TEC/REC, because the driver does not report
  the way back from warning.
- **Bus errors** are counted by error code on both boards (`errors`, `stats`, `status`, the
  Live tab), from the controller's error code capture (the driver drops it, so the HAL
  call is wrapped).
- **Profiles:** a profile keeps a supported CAN bitrate only (125k, 250k, 500k, 1M). The
  page computes the DBC's SHA-256 itself: browsers give `crypto.subtle` only to https and
  localhost, so a DBC upload on the dashboard failed. The automatic mapping knows the
  names of rusEFI, MaxxECU and Megasquirt DBCs, and units written as "pressure:kPa".
- **Bench tools:** `tools/bench.py` (with `tools/bench_profile.mjs`) runs the bench test
  list against both boards; ECUs from local DBCs that cannot be in the repository
  (`make_sim_ecus.mjs --local`).

## Built-in ECUs and safeguards (asked 2026-12-15)

Asked: the Haltech, EMU and ME442 ready to use on every dashboard, and everything fixed and
made safer that could be done without the user. Their choices: the built-in profiles appear
in the list by themselves, the project writes its own EMU DBC, and all four safeguards below.

- **Built-in profiles:** ME442 (default), ECUMaster EMU Black and Haltech. A dashboard gets
  each one once; a deleted one stays deleted until it is added again on the Profiles tab.
- **CAN controller that does not start:** tried again, and at most one board restart per 10
  minutes for it. The simulator once kept a controller the driver had not released (never
  seen again): a node that cannot be deleted is now kept and deleted again before the next
  start (`twai_diag::releaseNode`, both boards).
- **Watchdog** on the CAN and the display task (10 s), and only on those. Arduino's own check
  on the idle task of core 0 is off: in the stress test an update check next to two busy
  browsers kept core 0 occupied for more than 10 s, and it restarted a dashboard that worked
  fine (v0.7.0 and older have that check too, at 5 s). Measured and not chosen: the update
  task at the lowest priority or on core 1 (checks under load then fail), small TLS buffers in
  internal memory (no difference).
- **Safe mode** after three crashes in a row: built-in profile, standard screen, nothing
  written. Since 2026-12-22 with the user's own profile and alerts (see "Safe mode keeps the
  profile and the alerts" below).
- **TLS memory in PSRAM:** the lowest free internal memory during an update check went from
  33 to 77 KB (A/B on the board, three restarts each).
- **No transmit:** a test fails when dashboard code calls the driver's transmit function.
- **Slow messages:** a value shows `--` after 500 ms without its message, or after three and
  a half of its own periods when that is longer (at most 3 s). Haltech sends temperatures 5
  times a second: in the stress test two lost frames in a row blanked them for a moment.

Decided without the user, the most careful choice each time:

- The EMU profile starts its bitrate detection at 1 Mbit/s, ECUMaster's default, not 500k.
- The EMU DBC follows ECUMaster's manual where a file from a forum differs (frame 0x607). That
  file had no licence; it was a test fixture until 2026-12-17 and has left the repository.
- Only crashes and watchdogs count for safe mode, not a brownout (starting the engine), and
  the count starts again after five minutes without one: one minute would miss a setting that
  crashes the board a little later.
- In safe mode the console's `layout` and `shift` refuse, because they would save the
  standard screen over the user's; the web page edits the stored settings.
- A `builtins.json` that cannot be read counts as "all given", so a deleted profile does not
  come back by itself.
- A failed CAN start caused by the wrong bitrate restart shows "CAN fault", like any other.

## Larger GIFs (asked 2026-12-15)

- A GIF of 430 KB was refused: converted for the screen it was over 1 MB. That limit was a
  choice, not the hardware: the board had 9.2 MB of storage and 7.4 MB of PSRAM free. It is
  2 MB now, also for the startup screen. Not more, because while a background is replaced the
  old and the new one are both in PSRAM, next to the dials of the gauges.
- A GIF that does not fit at the lowest sharpness keeps one in 2, 4 or 8 frames instead of
  being refused; so does one that would take too much of the phone's memory to read. The
  Display tab says so.

## Shift lights in front, smooth GIFs (asked 2026-12-15)

- **Asked:** an orange shift light beside the red one sometimes disappeared behind a value, the
  flashing was irregular at times, and a GIF behind the values played at less than a frame a
  second; the aim was 30. Animals could be given up for it, which was not needed.
- **Causes:** items that overlapped shared a sprite as large as all of them together, and
  drawing it wiped a dot that only lay inside that rectangle. The flash followed a clock of its
  own and waited for slow updates. A GIF was unpacked pixel by pixel into a full-screen buffer
  in PSRAM, and every band of it drew all values over it again.
- **The screen in layers** (`dash::Compositor`): background, items, shift lights, each with its
  own pixels. Only changed areas are put together again, strip by strip in the memory that
  goes to the panel, while the strip before it is being sent. Nothing else writes to the
  panel while a page is shown, so a shift light cannot end up behind anything, and a GIF does
  not make a value draw again.
- **The flash** starts with all dots on when the shift RPM is reached.
- **A GIF keeps its speed:** when the dashboard cannot keep up it leaves frames out. Before,
  it slowed down.
- **The SPI driver directly** instead of ESP-IDF's `esp_lcd`: that took a quarter of the time
  of a full screen for the commands between the strips. What goes over the wire is the same
  to the bit (recorded on the board, old against new).
- **Not done:** the cache preload functions in the chip's ROM read PSRAM about 40 % faster, but
  Espressif advises against using them in applications.
- **Measured on the board**, A/B with the same script: the simulator's `sweep`, 15 s a page, the
  user's five pages and three heavy ones. Before → after:

  | Page | Updates/s | Over 33 ms | Longest | Animation/s |
  | --- | --- | --- | --- | --- |
  | GIF of 10 frames/s, cat, 2 values | 48 → 30 | 7 → 16 % | 96 → 42 ms | 1.5 → 10 frames, 10 steps |
  | Clock, 3 values | 30 → 30 | 4 → 0 % | 43 → 12 ms | |
  | 6 values, raccoon | 30 → 30 | 24 → 0 % | 85 → 14 ms | 1 → 10 steps |
  | 4 large values that overlap, a bar | 14 → 30 | 100 → 17 % | 149 → 48 ms | |
  | 3 values | 30 → 30 | 0 → 0 % | 36 → 13 ms | |
  | GIF of 30 frames/s all over the screen, cat, 2 values | 30 → 30 | 8 → 51 % | 151 → 45 ms | 0.9 → 30 frames, 10 steps |
  | One gauge as large as the screen | 19 → 26 | 100 → 98 % | 81 → 48 ms | |
  | That gauge over the GIF of 30 frames/s | 13 → 14 | 100 → 100 % | 155 → 80 ms | 0.1 → 14 frames |

  Before, GIF frames and animal steps were counted together. The heaviest page is limited by
  the needle and digits (20 ms to draw) and by reading a full-screen dial from PSRAM; a second
  run had one update of 283 ms there, as long as building the page again for the pixel shift.
- **A needle or band keeps its soft edges:** LovyanGFX draws those outside the clip rectangle
  too, so they got harder each time only the digits changed. Needle and digits are now drawn
  apart, each only when it has to be.
- **Checked on the board** by copying what was sent to the panel (a temporary build): in 208
  pictures of eight pages, with the values moving, no shift light was incomplete; and after
  moving, the gauge designs, numbers and labels were the same to the pixel as drawn at once.

## Locks on the web page (asked 2026-12-16)

- **Asked:** the page must work from the dashboard's own Wi-Fi, from the home network and from a
  phone's hotspot, and be safe on all three.
- **Another network needs a password of its own:** off by default, turned on from the dashboard's
  own Wi-Fi, asked once per device. A dashboard that was used over the home network before this
  update is closed there until that is done.
- **A device stays logged in** until the page gets a new password (kept so on 2026-12-20, after a
  browser opened `http://mx5dash.local/` without asking while the address asked). A browser keeps the
  key per address, so the name and the address each ask once. Not added: a button to log out, a
  choice not to be remembered, and logging every device out without a new password (that last one
  added on 2026-12-21, [below](#no-password-over-another-network-2026-12-21)).
- **Choosing the network also works from another network** (asked 2026-12-16, after trying it: at
  first all network settings needed the dashboard's own Wi-Fi). Changing the dashboard's own Wi-Fi
  from there took the page's password once more, until 2026-12-21 ([below](#no-password-over-another-network-2026-12-21));
  who may open the page stays with the own Wi-Fi.
- **The keyboard of a phone** only opens for a tap on a field (asked 2026-12-16): the page never
  puts the cursor in one by itself there, a tap on the text beside a field does nothing, and when
  the browser does it (Safari did, in the Dashboard Wi-Fi card while that was drawn again every few
  seconds) the field loses it again at once.
- **The dashboard's own Wi-Fi needs no login:** its password is the lock, so every
  dashboard has one of its own ([below](#the-dashboards-wi-fi-password-2026-12-17)).
- **Another website** open on the phone can no longer read or change anything: only the
  dashboard's exact names are accepted, the live values need a key, and the WebSocket takes no
  commands.
- **A network that uses `192.168.4.x` itself** is left again at once, with the reason on the
  Network tab. Refusing only the password there was not enough: its devices could pass for phones
  on the dashboard's own Wi-Fi.
- **No HTTPS:** without a real certificate every phone shows a warning.

## Home network and hotspot (asked 2026-12-16)

- **The page's address there is on the Network tab**, with the reason when joining does not work.
  Tried first and taken out again at the user's request: a strip on the screen with the address for
  30 seconds after joining. It lay over the start animation and the values.
- **One network, several boxes** (a repeater, a mesh; 2026-12-24): the dashboard listens on every channel before it joins and
  takes the strongest box, not the first one it hears. That takes about 7 s after a start.
- **When nothing came in from the network for 20 seconds, it asks the router whether it is still there** (2026-12-24). A router that starts again at once keeps sending
  its beacons, so the radio notices nothing while the router does not know the dashboard any more. Ten seconds without anything, and it joins again; when that brings
  nothing in either, the next time comes later and later, up to every 21 minutes.
- **Three networks** instead of one. The strongest is joined and kept until it is gone: no
  switching while it works. "Connect" on the Network tab goes to another one at once.
- **It tries again every 20 seconds**, as a phone shows its hotspot only for a short time, and
  not while a phone is on the dashboard's own Wi-Fi, as looking for networks can interrupt it.
- **The switch and the page's password count for all of them.** One network without a Wi-Fi
  password on the list keeps the page closed on every one.
- **"Password" beside a saved network** (asked 2026-12-21): after a wrong password it had to be
  removed and added again. Now it gets another one in its place, on the dashboard's own Wi-Fi only,
  and the dashboard tries it at once. An empty field makes it an open network, as for a new one, but
  only after a question. On a phone the buttons go onto a line below the name, which stays whole.

## Backup (asked 2026-12-16)

- **One file with everything you set up**, on the Update tab: the screen settings, brightness,
  rotation and all profiles. Put back on the same dashboard or on another one.
- **Not in it:** Wi-Fi settings, so the file holds no password or network name and can be kept
  anywhere; and pictures and GIFs, which would make it megabytes large. The page says which picture
  is missing after putting a backup back.
- **Made and put back by the page**, with the API that was there already, so a backup goes through
  the same checks as a change by hand.

## Safe updates (with the improvement plan, 2026-12-16)

- **New firmware is kept only when its screen and CAN task run too**, not just its web page. After
  a minute without one of them it goes back by itself, and the Update tab says what did not start.
  The last one is needed because a screen that does not start restarts nothing: waiting for the
  bootloader would have taken until the ignition went off.
- **Back to the previous firmware** by hand, on the Update tab. With the same two questions as an
  install, and the warning that an older version also lacks the newer locks on the page.

## Crash report (asked 2026-12-16)

- **A short text, without anything private**, so it can be sent to anyone. The chip's own copy of the
  memory can hold a password: it is erased at the first start after the crash, and nothing gives it.
- **Only what the firmware recognises** gets in: names of its own tasks, reasons that start as the
  code writes them, and addresses in the program. A damaged copy can hold other data in their place.
- **What that costs:** no values of variables and no other tasks. A dashboard that hangs is harder to
  explain than one that crashes.
- **In safe mode the report is in memory only**, as no file is written then.

## The dashboard's Wi-Fi password (2026-12-17)

- **Every dashboard makes its own** at the first start: 10 letters and digits that cannot be taken for
  one another. One that still had the shared default, or whose `wifi.json` cannot be read, gets one
  too. The old default cannot be chosen any more, so nothing asks about it either.
- **The screen shows it with a QR code** until a phone has connected with it, at every start again.
  Not while the engine runs (the gauges go first), not for longer than 10 minutes (a still
  picture burns into the screen), and a knob click takes it away. The access point stays on until then.
- **Forgotten** (chosen 2026-12-16): the ignition on and off five times, each time on for less than 10 s,
  and then left on. A countdown of 30 s, and a new password; never the old one, so it cannot be copied
  unnoticed. Only starts after the power was off count. The ignition off, a running engine or the knob
  stops it. A profile without an RPM cannot tell that the engine runs: there only the ignition stops it.
  Since 2026-12-20 that sixth start leaves the startup animation out, so the countdown comes at once.

## Units (asked 2026-12-16)

- **Three choices for the whole dashboard:** temperature, pressure and speed. One value can differ,
  because MAP in kPa next to an oil pressure in bar is common.
- **Only what a person sees or types is converted.** Readings, alerts and everything saved stay in
  °C, kPa and km/h, so another unit never changes when an alert goes off, and changing back gives
  exactly what was there.
- **A unit typed as a text in the past stays a text** and is never converted: the profile may have
  done that already. The page says so next to that value.
- **Gauges get round ends** in the new unit (0 to 180 psi for 0 to 1200 kPa), unless the end was typed
  in that unit.

## Highest and lowest value (2026-12-17)

- **Chosen per value:** the highest or the lowest, not both: there is room for one, and for each value
  one of them is the one to know (the highest temperature, the lowest oil pressure).
- **A small number behind the label, a mark on a gauge.** Under a small gauge another number could
  not be read.
- **The lowest only counts while the engine runs**, and not in its first 5 s. Otherwise it is the
  oil pressure before the start, and the voltage while the starter motor turns.
- **One button for two things:** a click takes an alert off the whole screen; only without one it
  starts the peaks again. So nobody loses them by silencing an alert.
- **Not saved:** it is about this drive.

## Licence (asked 2026-12-16, decided 2026-12-17)

- **MIT, in the name of Hyla15** (the GitHub name), for the code of this project.
- **`ME1_4.dbc` stays:** Motorsport Electronics offers it for anyone to download. It is theirs and
  named as such in [THIRD-PARTY.md](THIRD-PARTY.md), not covered by the MIT licence.
- **The FreeSans and FreeSerif bitmaps stay** on the Sport and Vintage gauges, as LovyanGFX gives them
  out (Adafruit's BSD licence).
- **The DBC from a forum is gone** from the repository (it had no licence); it stays in the git
  history.

## A GIF with its page (asked 2026-12-20)

- **Asked:** after a change of page its GIF came only when the whole file was read (up to 2 s), with
  the page's colour until then. Faster and smooth, at 30 updates a second or more; a smaller GIF
  was not wanted.
- **The first frame at once:** a frame of the file format uses its own bytes only. The page reads
  the head of the file and its first frame when it is built (as a file up to 192 KB already was
  read whole), so the GIF comes with the page.
- **Frames play as they come in.** One that is not read yet is waited for at the last one that is;
  `stats` counts those waits.
- **The rest is read after each update, in the time left of it** (8 to 48 KB), instead of 24 KB
  before drawing: an update that draws much reads less.
- **Not done:** keeping the GIF of the page before in PSRAM (up to 2 MB more, and the change back is
  as fast now).
- **Measured on the board,** v0.9.0 against this, the same switches 8 times each way between page 1
  (a GIF of 774 KB and the cat) and page 2 (a GIF of 1321 KB, 20 frames/s):

  | | v0.9.0 | now |
  |---|---|---|
  | Page 1: the page, its GIF | 0.10 s, 1.23 s | 0.15 s, 0.15 s |
  | Page 2: the page, its GIF | 0.10 s, 2.06 s | 0.10 s, 0.10 s |
  | Updates a second during the test | 30.3 | 30.3 |
  | The whole file read, page 1 / page 2 | 1.1 s / 2.0 s | 0.8 s / 2.3 s, while it plays |

  During the 2.3 s of page 2 its GIF played 20 frames a second and waited once, for one update.
  Page 1 has more updates of over 33 ms also when nothing is read (a third, up to 40 ms: its GIF and
  the cat), and those now begin with the page. Built again twice while its GIF was read, and left
  halfway: both went on as they should.
- **The other cases, on the board** with test files on a fourth page (put back afterwards): a picture
  of 4 KB is read at once and comes with the page, as before. A GIF of 4 frames of noise at full
  sharpness (about 420 KB a frame, 1690 KB) shows the page's colour first; after 0.45 s its first
  frame is in, the page is built once more, and it plays; all of it is read after 1.5 s. Such a GIF
  asks 2.1 MB a second, more than is read, so it waited 3 to 4 times while it was read. A read that
  goes wrong halfway (`test readfail`, new): the GIF stands still on its frame, the numbers go on, and
  the next time the page is shown its file is read again.
- **The previews on the Display tab** (asked the same evening): the small pictures under "Background
  and colours" took long, Picture and GIF were mixed up, and switching between them asked to save.
  Each small preview fetched its whole file (up to 1.7 MB, one file after the other from the
  dashboard) and turned every frame into a picture. Now `GET /api/background/<id>?first=1` sends
  only the first frame, as a file of one frame; the page asks for whole files (for the preview that
  moves) only after the small ones, and turns a frame into a picture when it is first drawn.
  Picture and GIF are lists to look at: looking changes nothing, choosing in one changes the page,
  with the kind of the file chosen; each list shows only its own kind. On the board, the GIF list of
  three files: shown after 0.11 to 0.27 s (17 to 37 KB each) instead of 1.5 to 6.9 s (0.8 to 1.7 MB
  each); the large preview shows its first frame at once and moves once its whole file is there.
  Found by the user the next day: after choosing another page, the small previews stayed black for
  seconds, because they took the whole file once one was asked for. Now they never wait for one,
  and a whole file is stopped when no preview shows its page any more, so the dashboard is free for
  the next. On the board: the small previews 25 ms after another page; whole files that were no
  longer needed stopped after about 20 ms.

## Still while driving, and CAN before the car test (2026-12-21)

- **Still while driving on by default** (asked 2026-12-21): a background or animal that moves while
  driving can draw the eyes from the road. It is on unless it was turned off; turned off, it is
  stored as such, so it stays off, also after an update. Before it goes off the Display tab asks,
  saying that whoever turns it off does so at their own risk and responsibility ("I accept" or
  "Keep it on"). A dashboard that never had the setting has it on after this update. On the board
  with `demo on` (speed 20 km/h or more): 11 GIF frames in 8 s instead of about 240.
- **CAN before the car test** (2026-12-21): since v0.9.0 nothing of the CAN driver, the decoder,
  the profiles or the check against the bus changed; the GIF reading shares no lock with the CAN
  task, which has the higher priority. On the board with the simulator on the bus (ME442, 250
  kbit/s, 9 IDs), switching GIF pages: 0 frames dropped, 0 bus errors, the CAN task's longest pause
  26 ms. The check of the active profile against the bus: 16 channels, all on the bus, all plausible.
- **Removing a picture or GIF** (asked 2026-12-21): Remove was only offered for a file that no page
  used, in the draft or as saved, and the page did not say so; with every file on a page nothing
  could be removed. Now every file has it. Pages that show it get their colour at once, also in the
  saved settings (only that change: other unsaved changes stay in the draft), so the dashboard
  never names a file that is gone and its place is free for the next upload. Removing waits up to
  a second when the screen is reading the file, as a save does.
- **32 places instead of 4** (asked 2026-12-21): the four places came from the first design (four
  files of 2 MB); the room on LittleFS already limits uploads (each must leave 64 KB). 32 is more
  than the 8 pages can show, to keep some to choose from. A new upload goes to an empty place, so
  the one it replaces on its page stays in the list until it is removed. The list of files is read
  from the folder, not by opening every place.

## Touch screen (asked 2026-12-21)

- **Asked:** touch after all, in case it is needed. Swipe left or right for another page, up or down
  for the brightness, and a finger kept on the screen after a swipe up or down goes on. A double tap
  does what the knob's click does (an alert off the whole screen, or else the highest and lowest
  values again).
- **The page follows the finger,** as on a phone: a swipe to the left shows the next page.
- **Held:** the first step half a second after the swipe, then one every quarter of a second, the
  knob's steps (32 of 255); from the darkest to the brightest in about 2 s.
- **What does nothing,** so a touch by accident does as little as possible: one tap, a press without
  moving, a move shorter than about 5 mm, and anything with two fingers or more (a palm, a cloth).
- **On by default, a switch on the Display tab** (Screen) and `touch on|off` on the console; it is in
  a backup. Whether it is on, and how the picture is turned, are read when a finger comes down.
- **Read 50 times a second by a task of its own** on core 0 over I2C (the FT3168 at 0x38, the bus of
  the RTC); its interrupt pin is left alone. The CAN and the display task on core 1 never wait for
  it; the actions go through the same queue as the web page's.
- **To check on the board:** the directions (the touch controller's axes are taken to be the
  panel's own, as the vendor demo does); the console logs each gesture with where it was.
- **Measured on the board** (2026-12-21), main against this, the same page (a GIF and the cat) and
  the same CAN traffic from the simulator, 2 minutes after 1 minute of settling: 30.77 updates a
  second each time, of 3692 updates 1220 longer than a frame on main and 1219 with touch (twice),
  the longest 137 ms and 139 to 140 ms; 0 frames dropped and 0 bus errors, the CAN task's longest
  pause 6 ms, each time. The touch task keeps 4 KB
  of its 6 KB stack free. The controller answers; about one reading in 600 gets no answer and is
  left out (it fell asleep: solved on 2026-12-23, see [hardware.md](hardware.md#touch-controller-ft3168)).

## No password over another network (2026-12-21)

- **Why:** on a home network or hotspot the page has no encryption of its own. Whoever listens in
  there could read the page's password when logging in, every Wi-Fi password typed there, and the
  key that every request carries; with that key a firmware file could be installed, one that does
  send on the CAN bus. HTTPS is no way out: a browser trusts no certificate for a local address, so
  every phone would warn, and a warning that people learn to wave away protects nothing.
- **Logging in answers a one-time challenge** instead of sending the password: HMAC-SHA256 of a
  random challenge, keyed with the PBKDF2 hash that the dashboard already kept, so the passwords
  set before still work. Each challenge counts once and for 30 s. The phone does the 10,000 rounds
  of PBKDF2 (100,000 for a password set since 2026-12-22, see "Three points of security" below) in plain
  JavaScript (a browser offers its own crypto only on HTTPS), about 10 ms on a PC. Whoever caught an answer can still try passwords against it at that cost: a long password
  stops that. The hash itself is now as good as the password for logging in; whoever can read it
  from the board can read the Wi-Fi passwords there too.
- **Only on the dashboard's own Wi-Fi:** a network with its password, the dashboard's own Wi-Fi
  and its name, who may open the page, and installing a firmware file. From another network a
  device can still choose, turn off and forget a saved network, change everything else, install a
  release from the internet (only this firmware's own repository, checked over HTTPS) and go back
  to the firmware that is on the dashboard already.
- **What is left:** the key still travels in plain text, so whoever overhears it can change the
  settings that are open there (pages, values, brightness, profiles) until the page gets a new
  password or every device is logged out. Solved on 2026-12-22, see "A code for every request" below.
- **Log out every device** (asked the same day), on the Network tab, only on the dashboard's own
  Wi-Fi: a new key, the same password. Chosen over keys that expire, one key per device and a list
  of devices, as a website with a login has: those need the date (the dashboard only knows it with
  internet, a phone or the RTC's battery) and keys kept in flash, as the dashboard starts again with
  every drive, and they still do not stop whoever listens while the page is used. Not done either:
  signing every request, a longer minimum for the page's password.

## Shift light rings, label places and dividing lines (asked 2026-12-21)

- **Asked:** more choice for the shift lights (a ring around the whole screen, one from halfway, as
  dots or filled), the label of a number left, in the middle or right, and more to drag onto a page
  of your own, such as a dividing line in a thickness and colour. What there was had to stay, and
  nothing may get slower.
- **Shift lights:** `top` with dots is what it was, to the pixel and the RPM. "From halfway" is taken
  as the upper half of the ring: from halfway up both sides over the top. All shapes start at 80 % of
  the shift RPM and have the same three colours in the same proportion; a larger one has more, smaller
  steps. There is no setting for the colours or where they start: one number to set, as before.
- **A ring costs no more while the RPM rises:** the screen only sends the pair that changes, about 3 %
  of a full screen for every shape. The flash sends all of them: about 13 % of a full screen for the
  top, 21 to 24 % for half a ring and 43 to 50 % for a full one (counted on the PC, in what goes to
  the panel), ten times a second.
- **The dots move with the pixel shift, a solid band does not:** it lies against the edge, and is
  only on for moments.
- **Labels:** per place, or for the whole page at once; default the middle. The number stays in the
  middle, so digits do not move when the label does.
- **Lines are items without a value:** drawn once, in an own sprite of their size, and counted apart
  (12 besides the 12 items), so that a line never takes the place of a value. The animals and the
  page's background take no notice of them.
- **In Easy mode a line finds the gap:** halfway between two items that are close together, also when
  those are not on the grid (a page copied from a fixed layout), and as long as there is room.
- **The web page works out the lights itself** (`web/js/model/shift_light.js`, a pair with
  `shift_light.h`, tied by `test/fixtures/shift_lights.json`); before, the preview asked the dashboard.
- **Measured on the board** (2026-12-21), `secure-login` against this, the simulator's `sweep` and
  the user's own pages, with the row of dots as it was: on the heaviest page (a GIF and five items)
  38.2 ms an update before and 37.6 ms after, the mean of four runs of 40 to 60 s each, in turns; two
  other pages the same within the noise (one run each). A first pair of runs came out at 26 and 31 ms
  and was left out: what the simulator sent then was not checked, in the last two pairs it was. 0
  frames dropped and 0 bus errors in every run.
- **The larger shapes on that heaviest page** (one run of 20 s each; the row of dots 37 to 39 ms):
  a ring of dots 38 ms, half a solid ring 40 ms, a full solid ring 42 ms. At the shift RPM, all
  flashing: 16 ms for the row, 18 ms for a ring of dots, 17 ms for half a solid ring, 25 ms for a full one.
- **Checked on the board** by copying what was sent to the panel (a temporary build): the rings, lines
  and labels are where they should be, and after the RPM went up, flashed and came down, the half and
  the full ring, as dots and solid, were the same to the pixel as drawn at once. Not seen by eye yet.
- **Colour is a tab to look at, as Picture and GIF** (asked the same day): opening it gave the page
  its colour at once, so it asked to save. Now it shows the background colour as something to tap, and
  only that changes the page. The tab that is looked at belongs to one page: another page, also one
  chosen in the list of pages, opens with its own background.

## Alarms you can trust, and a quiet bus (asked 2026-12-22)

Six points from a review of what can go wrong in the car. What decides in case of doubt: the driver
must be able to trust the alarms, and the dashboard never disturbs the ECU.

### A signal that is lost

- **Why:** when a sensor's message or the whole bus was gone, an alert that was on stopped and the
  number became `--`; on another page nothing showed.
- **One switch for the whole screen**, on unless it is turned off, also in a file from before it. It
  watches every value with alerts, and all CAN data together, also without any alerts. What exactly
  is in [profile-schema.md](profile-schema.md), "A signal that is lost".
- **Also the value in an alert's condition:** "oil pressure, only if the RPM is above 500" is blind
  without the RPM.
- **It looks like the value's own strongest alert**, so there is nothing more to set, with one text
  that says which signal. All data gone is one red alarm, not one per value.
- **Whether the engine runs** is the rule that the lowest values had already (`dash::EngineRun`), and
  what it was at the last RPM counts when that is gone too.
- **The ignition off can look exactly like a broken wire** when the ECU stops at once. So without an
  RPM an alarm shows 30 s at most; while the RPM still comes in it stays until the signal is back or
  you stop the engine. A click takes it off the whole screen as with any alarm.
- **No false alarms:** only a signal that did come in can be lost (four readings), a slow message gets
  three and a half of its own periods, and another profile, the demo or a restart of CAN that was
  asked for starts from nothing. A CAN controller that has to start again by itself is no reason to
  keep quiet.
- **The Wi-Fi password screen waits for it:** that screen thought the engine was off as soon as the
  RPM was gone, and would have covered the alarm.
- **Not seen by this:** a broken sensor whose ECU goes on sending a value. `ME1_4.dbc` has no bit for
  a sensor fault: `EPS_Ev_Msk` (0x305, bits 0 to 6: oil temperature, oil pressure, fuel pressure,
  lambda, EGT, knock, overboost) says which engine protection came into action.

### Safe mode keeps the profile and the alerts

- **Why:** after three crashes the standard screen had no alerts, and a profile of the user's own was
  replaced by the ME442's: on another ECU that shows wrong values as if they were right.
- **Now:** the standard pages and colours, with the user's own profile, values, units and alerts.
  Page layouts, pictures, gauges, animals and shift lights are left out: most of the code that draws.
- **The profile or an alert can be what crashes.** After three more crashes the dashboard reads
  neither: no values, "Safe mode: no values" in a red strip. Three, as for the first step, so a crash
  that has nothing to do with it gets the same chance. That count too is in RTC memory and starts
  again after a restart, a power-off or five minutes without a crash, so there is no endless loop.
- **Or opening the storage does (2026-12-23).** The crashes are counted before it is opened, and after another three it stays
  closed: the dashboard acts as with a storage that does not open, and erases nothing.
- **Never another profile, also outside safe mode:** a stored profile that cannot be read gives its own
  built-in copy (the screen says so too since 2026-12-24), and without one no values and a message on the screen and the web page. The same for
  a damaged profile list that no longer says which profile was in use: it used to become the ME442.
- **Safe mode still writes nothing.** So a profile whose upload was cut off halfway is not finished
  then; it is read from the files where they are.

### A bad contact does not disturb the bus

- **Why:** the dashboard only stopped acknowledging after a second without one good frame. With good
  frames in between it went on sending error frames, and each one destroys a frame of the ECU.
- **What the controller does by itself** (worked out from the CAN standard with a small model, not
  measured): a receiver's error counter gets 9 for a frame that only it reads wrong, minus 1 for a good
  one. Below 10 % errors it never reaches 128, so every wrong frame is destroyed. Above that it becomes
  error passive, but the next good frame makes it active again: at 20 to 50 % errors still 17 to 25 % of
  all frames are destroyed. The ECU's counter gets 8 per destroyed frame: from about 11 % it can go
  bus-off. So error passive protects the ECU at no rate, and the rule has no upper end.
- **The thresholds:** 2 % in 5 of the last 10 seconds, well above the 0.3 % of an unlucky bit timing on
  the bench; 10 % in 3 of them, because the ECU can go bus-off then. A plug that bounces for a second
  or two (605 errors on the bench) is below both, unless there is a whole second without a good frame:
  that rule stays, for a wrong bitrate.
- **Back again:** after 2, 10, 30, 60 s and then 5 minutes, and two quiet seconds. One clean second used
  to be enough, but without an acknowledge the ECU is error passive after 16 frames and everything
  looks clean, so a bad contact went back and forth. Quiet is at most 0.5 % errors, not zero: on a busy
  bus with an error now and then it would never come back.
- **The bitrate detection does not shorten the wait** when it finds the bitrate it had. It only runs
  while nothing valid comes in. After a detection the dashboard also stays at that bitrate; it used to
  go back to the one in the profile whenever CAN started again.

### Three points of security

- **No update from GitHub without a SHA-256.** It was installed without that check. Now the Update tab
  shows the release and why it is not installed, before anything is downloaded. Uploading a `.bin`
  stays possible: whoever does that chose the file.
- **100,000 rounds for the page's password**, instead of 10,000: whoever caught a login can try
  passwords ten times slower. A password that was set before keeps its own number until it is set again,
  as the dashboard cannot make another hash of it.
  - On a PC (Node) logging in takes 11 ms with 10,000 rounds and 68 ms with 100,000. On the dashboard, when a
    password is set, 100,000 rounds take 6.5 s (measured 2026-12-22; its log says so each time). **Still to
    measure:** the time on a phone (the button says "Logging in…").
  - The dashboard hashes on the web server's task, so the page gets no other answers meanwhile. It does so
    before it takes the lock of the Wi-Fi settings and below the other tasks of that core, so Wi-Fi goes
    on; CAN and the screen run on the other core. The page waits a minute for this one answer.
- **A strict Content-Security-Policy**: see [web-api.md](web-api.md), Security. The page had nothing that
  needed more, except the style of the drawings, which `svg()` now sets through the CSSOM. Not used:
  `require-trusted-types-for`, as the page never makes HTML out of text and not every browser knows it.

### A storage that does not open is not erased

- **Why:** LittleFS was mounted with "format when that fails". One failed start would have deleted every
  setting, profile and picture, without a word.
- **Only a new board is formatted** (`dash::storageStart`): LittleFS does not open, neither of its first
  two blocks has its superblock, and NVS has no note that it ever opened. So a board with factory
  software on that place starts without any work, and a dashboard from before the note is protected by
  the superblock. What cannot be read counts as "there was something". The console and the web page say
  that it was formatted.
- **Otherwise nothing is erased or written.** The dashboard tries twice (the voltage is low while the
  engine is started), then runs with the standard settings and says so: a red strip on every page and
  above the Wi-Fi code on the screen, a banner on the web page, and the console.
- **What that start may not open up:**
  - the dashboard's own Wi-Fi gets a new random password every start, never the old common one; it is
    only on the screen;
  - no home network is known, so it joins none, and the page is closed elsewhere;
  - which profile was in use is not known, so no values, rather than those of another ECU;
  - the bitrate and "listen only" are not known either, so it only listens on the CAN bus.
- **Erasing is up to the user:** a button with a question on the web page, only on the dashboard's own
  Wi-Fi, or `storage erase yes`. Both only work on a storage that does not open: this is no factory reset.
- **No way back to the previous firmware meanwhile:** 0.9.1 and older would format it. For the same reason a
  new firmware is not rolled back because the storage does not open.

### A screen that does not start is tried again

- **Why:** after one failed start the display task ended, and the screen stayed dark until the next
  restart. CAN did try again.
- **The same waits as for CAN** (`dash::Retry`, which `dash::CanRetry` now builds on): 1, 2, 4 and then
  every 10 seconds, for as long as it takes. No restart of the board as the last resort, as for CAN: that
  would stop the CAN bus and the web page too.
- **The driver gives everything back** when a start fails: the strips, the SPI device and the bus. A command
  or a black screen that the SPI driver refuses counts as a failed start too.
- **No heartbeat until the screen works**, so new firmware on trial whose screen does not start in a
  minute is still not kept.
- **A late start skips the startup animation**: the pages with their alerts go first.
- **Not solved, on purpose:** a panel that does not answer is taken for a CO5300 (see
  [hardware.md](hardware.md)). The log now says so. Another way of detecting needs both panels on the
  bench.

## The dashboard's own Wi-Fi goes off by itself (asked 2026-12-22)

- **Asked:** a network that is always on can be tried by anybody near the car, for as long as they like.
  "After start only" was a choice already; now a new dashboard has it, with 10 minutes. "Always" stays
  a choice.
- **A dashboard with settings keeps them.** A `wifi.json` without a `mode` counts as "always", what it
  was when the file was written. `wifi reset` and settings that cannot be read start as a new dashboard.
- **Ten minutes more after the last phone** (`dash::ApTimer`): once the first 10 minutes were over it
  went off at once when a phone fell asleep for a moment, and the phone could not come back. The ten are
  fixed, also when the time after the start is set to something else. The same counts after the first
  phone has used a new password.
- **How it comes back** is on the Network tab: the ignition off and on again. It said to type a command
  on the serial console, which also resets the Wi-Fi settings. The page that is closed on the home network
  says it too, as the own Wi-Fi is the only place to open it.
- **What goes on without it:** the home network or hotspot, with the page there when that is open.

## A code for every request from another network (asked 2026-12-22)

- **Asked:** on a home network or hotspot every request carried the same key, readable. Whoever caught it
  could operate the dashboard. Now nothing that crosses the network lets somebody else send a request or
  repeat one, and the page must stay as quick as it was. How it works is in [web-api.md](web-api.md),
  Security.
- **A secret that never crosses the network** (`dash::deviceSecret`): made on both sides of the hash of the
  password and `devices`, a random value in `wifi.json`. The browser keeps only that. It survives a restart
  of the dashboard, which happens with every drive; a new password and "Log out every device" change it for
  every device at once. No list of devices, as before.
- **`devices` is only given after a right password**, though it is no secret. If the challenge had it,
  starting a session would be a second way to try passwords, one without the pause after five wrong ones; and
  a pause there would let anybody keep out the devices that have logged in. This way wrong codes and proofs
  can be free.
- **The challenge for a session comes with the refusal**, not from a request of its own: one request less
  each time the dashboard has restarted.
- **The dashboard keeps no challenges that it gives out.** It kept four, so whoever asked for five in a row
  kept others from logging in. Now a challenge has its time and a code of the dashboard in it; only those
  that were answered right are remembered, for the half minute that they last.
- **A session per tab, in the memory of the page and not in `sessionStorage`**: a tab that is duplicated
  takes that along, and two tabs would then count with the same numbers.
- **256 numbers of room** for requests that overtake each other; the page has at most a few under way.
- **The content is compared before the last piece of it reaches a handler**, in the one place where all
  content comes in. So no handler can forget it. An uploaded profile file now has a name of its own until it
  is whole: before, a broken one stood where a commit looks for it until it was removed.
- **A second one of the same request is told what came of the first.** Chrome sends a `PUT` again by itself
  when the connection died. Without this the page would say that something went wrong with a picture that was
  saved. It is only for the last 8 changes, and gives nothing that was not on the network already.
- **Everybody logs in once more** after this update. The key in `wifi.json` was readable on the network, so
  nothing is made of it and it leaves the file. `devices` is a new field and not another use of `key`:
  firmware up to 0.9.1 takes `key` for a secret, and would have let everybody in who knows the value that is
  now public. Without a `key` it keeps the page closed on other networks.
- **What it costs** (Chromium on a PC with the mock server, 2026-12-22): 0.01 ms for the code of a request,
  20 ms for the content of a 4 MB file, 4 ms to start a session and ask again, 67 ms for logging in, as
  before. The firmware takes 2 KB more of internal RAM (63.3 KB in use) and 0.5 % more of its flash slot.
  On the dashboard itself, over the home network: 0.5 ms to check a code, 45 ms for the SHA-256 of 1 MB, and
  0.13 s for the new session when a tab opens (0.62 s for its first five requests, 0.49 s without). **Still to
  measure:** a phone.
- **Not solved:** reading along, and changing the page while it loads. That takes HTTPS, which every device
  would warn about.

## More gauge designs (asked 2026-12-22)

Seventeen designs were drawn first, in [gauge-designs.svg](gauge-designs.svg); fourteen of them are built. The
file formats are in [profile-schema.md](profile-schema.md), Designs on a plate.

- **The five older designs stay as they are**, to the pixel. The new ones have their own geometry
  (`gauge_plate.cpp`), painter (`gauge_paint.h`) and widget (`PlateWidget`), next to `ValueWidget`.
- **They paint their own pixels.** LovyanGFX rounds the middle, the radius and the ends of an arc to whole
  pixels, and does not draw a part of an arc the same way as all of it. With a painter that works out each
  pixel from its place, any part of a gauge can be drawn again on its own, which a native test checks for
  every design in all four rotations. LovyanGFX still draws the texts.
- **No second sprite with the dial.** A part that changed is painted from the plate up. That reads nothing from
  PSRAM, and leaves 430 KB of it free for a gauge as large as the screen. It is put together a row at a time in
  internal RAM, so PSRAM gets each pixel once.
- **No division, `sqrtf()`, `floorf()` or `ceilf()` per row or pixel.** The ESP32-S3 has no instruction for them, and
  each is a call of 100 cycles or more; `fast_math.h` has what takes their place. Nor `std::memcpy` for the bits of
  a number: ESP-IDF builds with `-fno-builtin-memcpy`, so that is a call too.
- **What changed is kept in a grid of cells of 16 by 8 pixels**, and not in a list of rectangles: on the
  rolling scale some sixty things move at once, and putting that many rectangles together two by two takes
  longer than painting them.
- **Two reserved colours per layer** (`dash::Veil`) for what is half see-through: the plate and the track. The
  compositor lays their colour over what is below for a fixed share. It keeps where a layer has only the
  plate, 16 pixels at a time, so most of a plate takes no reading at all. Such a part has no soft edges: a
  mix of its reserved colour with another one would stand for nothing.
- **An alert over the whole screen shows through the plate.** A plate as large as the screen would hide the
  flash. The older designs with a dial of their own (Sport, Vintage) still do.
- **More values: `parts` beside the item's own `key`.** So older firmware reads the same file and shows the
  first value, as a Classic gauge. The colours of the extra values are in there too, and not among the
  colours of the look, which has room for one of each kind.
- **A label and a scale for one gauge.** A small ring has less room for a name than a line in the list, and a
  scale that suits a large dial may not suit a bar. Units, decimals, alerts and peaks stay in one place, the
  value list.
- **A gradient belongs to the value, not to the gauge** (`values[].gradient`), as its alerts do: one place for
  each setting, and the temperature is blue or red on every page. Its points are in the channel's own unit.
- **Sixteen tints from one point to the next**, not a colour for every reading: each new colour means drawing the
  whole number or meter again.
- **A look with more values cannot be the default look**: a gauge on a fixed page has one value.
- **Small names were added** to Two rings, Half rings, Gear and blocks and Four quarters, which have none in the
  drawing for some of their values: with values that you choose yourself, a number alone says too little.
- **The gallery shows each design with a value that suits it** (`FITS` in `gauge_values.js`): the coolant for
  Zones, the AFR for From the middle. It takes only values that are on in the value list, and adds none.
- **A round dial may fill the round screen.** Easy mode used to look at the corners of an item's place, and a round
  dial has nothing there.
- **The needles swing from where they are** to the end of the scale and back to where they are, not from zero:
  so nothing jumps when it is over. Any alert ends it, also one of another page.
- **display.json may be 64 KB, was 32.** Worked out as the web page sends it: 24 KB for eight pages with three gauges
  of three values, 55 KB for eight pages with six gauges of five values, all colours changed, and 30 values with a
  gradient and two alerts. With everything at its limit (12 such gauges and 12 lines on each page, 64 values with four
  alerts) it would be 152 KB: that is refused, and no screen this size has room for it. The memory to read
  it comes from PSRAM (`ARDUINOJSON_POOL_CAPACITY` in `platformio.ini`).
- **Zones follow the limits of the alerts** unless the item has its own, so a gauge with sensible zones is there
  at once and the limits are in one place.
- **An open serial port slows the screen down.** While a program on the PC has the dashboard's port open, the PC asks
  for data some 150,000 times a second. Each time is an interrupt on the core that draws, and together they take half
  of its time (found with a loop that only counts: 50 % of core 1 gone, 2 % of core 0, the same with the CAN bus quiet).
  The Rolling scale made 21 updates a second with the port open and 30 with it closed. In the car there is no PC. So
  the script closes the port while it measures; the speeds further up on this page were probably measured with it open.
- **Measured on the board**, A/B against main (c92576b) with the port closed: one gauge over the whole screen, 10 s
  each, the simulator's `sweep` (`drive` for the designs with more values). The aim is 30 updates a second.

  | Gauge | Updates/s | Over 33 ms | Longest |
  | --- | --- | --- | --- |
  | Classic, Sport, Ring, Segments, Vintage: before | 30 | 0 % | 21 to 37 ms |
  | The same five: after | 30 | 0 % | 22 to 36 ms |
  | Zones, Peak, From the middle, On a picture | 30 | 0 % | 12 to 15 ms |
  | Swell, Rays, Level | 30 | 0 % | 20 to 23 ms |
  | Rolling scale | 30 | 2 % | 54 ms |
  | The six with more values | 30 | 0 % | 9 to 21 ms |
  | Ring, Swell, Rays, Level with a gradient | 30 | 4 to 8 % | 51 to 148 ms |

  Over a GIF of 20 frames a second as large as the screen, all of them show its 20 frames:

  | Gauge over the GIF | Updates/s | Over 33 ms | Longest |
  | --- | --- | --- | --- |
  | Ring: before | 30 | 10 % | 52 ms |
  | Ring: after | 30 | 9 % | 53 ms |
  | On a picture | 30 | 1 % | 46 ms |
  | Level | 30 | 3 % | 43 ms |
  | Zones, plate and track half see-through | 30 | 32 % | 74 ms |
  | Rolling scale | 30 | 65 % | 73 ms |

  So only the Rolling scale and a half see-through plate, over a fast GIF, are later than Ring there. An update that
  is late is made up for by the next ones.
- **Checked on the board** by copying what was sent to the panel (a temporary build): in 19 pictures, of all fourteen
  designs and Ring, with a picture behind them, half see-through, with an alert and with a gradient, what was drawn
  piece by piece while the values moved is the same to the pixel as drawn at once. The needles swing in 1.1 s in 34
  steps, with values and without any; the numbers stay what they are, or `--`. Settings of 130 KB, which is how the 55 KB
  above are stored, are read with 77 KB of internal RAM free. Sending them to the board over the network was not tried.

## G-meter, graph, texts, icons and pictures (asked 2026-12-22)

The G-meter and the graph are designs 1 and 3 of [gauge-designs.svg](gauge-designs.svg).

### Values of the dashboard's own

- **They are values like any other.** A difference ("AFR minus its target") and the G-forces are sources in the
  value catalog, so numbers, gauges, alerts, peaks and gradients needed no change for them.
- **The CAN task stays the only one that writes the value table.** The task that reads the sensor leaves its newest
  reading in a box with three copies (`latest.h`): neither task ever waits for the other. The CAN task takes it from
  there in each round, at most 5 ms later, also while it looks for the bitrate and while CAN does not work.
- **After the table is cleared** (demo, another profile, a CAN start) the next reading is there within 10 ms, so nothing
  has to be kept for that.
- **Eleven places on top of the 64**, not some of those: a full value list never pushes the G-forces out.
- **A difference is worked out in the CAN task** too, from what is in the table. It is written again while A and B are
  there and taken out when one is not, so it is never older than they are.
- **Label, unit and decimals of a difference are those of the value list**, not a second set in `differences`: one place
  for each setting.
- **Only values from the CAN bus can be A or B.** A difference of differences would need an order to work them out in,
  and one G-force minus another means nothing.
- **Removing one takes it off every page and out of every alert**, after a question: the next one gets its number.
- **"No CAN data" does not look at them:** otherwise the sensor would hide that the bus is silent.

### G-meter

- **It shows where you are pushed:** up when braking, left in a right-hand bend, as a ball in a bowl would. One switch
  turns it around. The value `g_lat` itself is positive to the right and `g_long` forwards, whatever the switch says.
- **Levelling takes one measurement**, not a drive: down comes from gravity, forwards from the screen looking at the driver,
  with a correction in degrees. Something that finds forwards by itself while driving would be wrong now and then without
  saying so.
- **Levelling is refused** when the car drives (1 km/h or more, from the CAN bus; not in the demo), when the last two seconds
  moved more than 0.03 g, and when it measures no gravity (0.8 to 1.2 g). An idling engine is no problem.
- **Not levelled is `--`**, not a guess: without it a screen that leans back shows 0.3 g all the time.
- **Two filters after each other**, 2 Hz (calm) or 6 Hz (quick), after the sensor's own of 13 Hz: an engine shakes at 14 Hz
  and more, a car turns and brakes below 2 Hz.
- **Colours and drawing are those of the gauges on a plate.** Their widget is split: `SceneWidget` draws anything with
  a plate, what is on it is a `PlateContent`. The trail has 24 pieces whatever its length: each step draws two.
- **Its number is the value `g_total`**, so an alert on that value works on the G-meter too.
- **The most in each direction** counts on every page and starts again with the highest and lowest values.

### Graph

- **The lowest and highest per column** are kept, not every reading: a peak of one update still shows, and a graph of a
  minute takes 1.6 KB. A column is never shorter than two updates of the screen, so nothing moves more often than that.
- **Nothing is shifted.** When a column is full, the edges of the line are worked out again for each column of pixels and
  only the areas where they differ are drawn. A line that is level costs nothing. Shifting the pixels would read and write
  all of them in PSRAM, thirty times a second at worst.
- **The line is drawn with a round pen** around the lowest and highest, so it has the same thickness when it is steep, and a
  peak is as high as it was.
- **The memory is for all pages**, in PSRAM, whatever page is up. Two graphs with the same value, time and size share one.
- **The automatic scale goes around the dashed line too**, keeps round ends, and does not go below 0 for a value that does not.
  It shrinks only when half of it would do: otherwise it would breathe.
- **The dashed line is level**, also with a second value: it is where that value is now. Its past would be a second graph.
- **Two plates**: round as in the drawing, and a rectangle for a wide place. It is a choice, not something that follows from
  the shape of the item.
- **At most four on a page**, besides the twelve other items.

### Texts, icons and pictures

- **One layer for all three** (`InkBlock` in `pixels.h`): a byte per pixel, the number of a colour with how much of it is
  seen. A sprite has two bytes per pixel and two see-through colours at most. It takes no reading where there is nothing
  to see, and is drawn once.
- **Soft edges:** the board's fonts have hard ones, so a text is drawn twice as large first; an icon comes from a mask of
  128 pixels.
- **What the fonts do not have is left out**, never a box, and the web page says which characters while they are
  typed. It turns the curly quotes and long dashes that phones type into plain ones. `°` works: it is a ring.
- **DBA1 got flags in a field that was always 0**, with the table before the first frame, where older firmware does not
  look. A new format would have needed other uploads, checks and backups. A file without see-through parts is the same as before,
  byte for byte.
- **A picture is made for the size of its item** on the phone, so the screen shows it pixel for pixel. When the item gets
  another size, its panel says that choosing it again makes it sharp.
- **Pictures are read after the page is up**, a piece after each update, before a large background: the numbers go on. They
  stay in memory for the pixel shift, and go with the page.
- **The 32 places are shared** with the backgrounds. A picture on any page is in use: an upload does not take its place, a
  backup has it, and removing it says which pages lose it.
- **Limits: 8 texts, 8 icons, 4 pictures**, besides the twelve other items. Memory (PSRAM), for each a byte per
  pixel of its place: 24 KB for a picture of 155 × 155, 217 KB for one over the whole screen, so 0.9 MB for four of those. A page with everything at
  its limit has 49 items.
- **display.json may be 96 KB, was 64.** The 55 KB of eight busy pages with gauges, and 32 KB for a G-meter and all graphs,
  texts, icons and pictures on each of them.

## Thirty updates a second, with both cores (asked 2026-12-23)

The Rolling scale and half see-through plates over a GIF, and the colours of a gradient, were late more often than not.

- **The other core helps with the drawing** (`SharedWork`, `src/display/second_core.h`). It has the network and little else to
  do. Work is cut in pieces that both take from; what the helper has not begun, the display task does itself, so a busy
  network makes it slower and never stops it. The display task does wait for a piece that the helper has begun, so the
  helper goes before the web server, and after touch and the motion sensor.
- **What is shared:** a GIF's next frame is unpacked while the values are drawn; plates are painted, layers are looked at and
  strips are put together in bands of rows; numbers and the older gauges are drawn at the same time, each in its own pixels.
- **Plates are drawn while the screen is on its way** (`LateDrawing`): the panel takes 20 ms for a full screen, and the strips
  without the plate can go already.
- **The loops per pixel run from internal RAM** (`DASH_IN_RAM`, 8 KB). Code in flash and pixels in PSRAM go through the same
  bus: with both cores at work the code waited for the pixels. It took a tenth off a full screen.
- **Nothing is written that was there already.** The compositor knows where a layer has nothing, or only its plate. Painting skips
  what stays that way, and a number is cleared only where it had digits.
- **A gradient draws the band again, not the square around it**, and each piece of an arc looks only at the rows it has.
- **After a long pause no more than three updates are made up for.** It used to be all of them, as fast as it could.
- **Internal RAM** paid for the loops and the helper's stack, and gets more back: the two log queues and the buffers of the update
  check went to PSRAM, and so did the clock and the status line, when larger than 4 KB. The least that was free, with pages with a
  GIF loaded during the update check: 28 to 31 KB before, 35 to 37 KB now.
- **Not done:** the panel's bus at 80 MHz is outside its specification.
- **Measured on the board**, A/B against main (ab0d7a4) with the port closed, 6 s each, the simulator's `sweep`, over a GIF of 20
  frames a second as large as the screen where it says so. An update of over 33 ms is late. After: two runs, where they differ.

  | Page | Late: before | Late: after | Longest: before | Longest: after |
  | --- | --- | --- | --- | --- |
  | Rolling scale over the GIF | 70 % | 4 to 7 % | 73 ms | 44 ms |
  | Zones, half see-through, over the GIF | 17 % | 1 % | 73 ms | 35 ms |
  | Level over the GIF | 10 % | 0 to 1 % | 54 ms | 34 ms |
  | Rays over the GIF | 1 % | 1 % | 51 ms | 35 ms |
  | Ring over the GIF | 11 % | 4 to 8 % | 41 ms | 36 ms |
  | Four numbers over a GIF of 10 frames a second | 28 % | 2 to 4 % | 61 ms | 41 ms |
  | Ring with a gradient | 9 % | 1 to 6 % | 72 ms | 54 ms |
  | Segments with a gradient | 6 % | 0 to 1 % | 255 ms | 34 ms |
  | Rolling scale | 2 % | 0 % | 47 ms | 31 ms |
  | Classic, Ring | 0 % | 0 % | 28 ms | 28 ms |
  | G-meter over the GIF | | 0 % | | 28 ms |
  | Graph of 10 s over the GIF | | 2 % | | 36 ms |
  | A picture, five icons, two texts and three numbers over the GIF | | 2 % | | 37 ms |

  Every page makes 30 updates a second on average. No CAN frames were lost and there were no bus errors.
- **Checked on the board** by copying what was sent to the panel: 16 pages, five of them the user's own with a picture behind them,
  are the same to the pixel as on main, and 19 the same drawn in pieces as at once. So are the clock and the status line, after
  a minute went by and the bus had been quiet.
- **The helper's stack** (`draw_help`) had 844 bytes left of 3072, with every design, a gradient, an alert and a GIF. It has 4096
  now and keeps 1876. `stats` shows it with the others.
- **After the cold engine, the page rules and the shared pages**, measured the same way against main (b1795de): every page still makes 30
  updates a second, with as many late ones as before (at most 3 %, the Rolling scale over a GIF). Limit mark over a GIF: 1 %. Eight
  rules make no difference. The least internal RAM that was free went from 32 to 30 KB, of which 1 KB is the helper's stack.

## A cold engine (asked 2026-12-23)

While the oil is cold the shift lights ask for a lower RPM, in blue. The format is in
[profile-schema.md](profile-schema.md), `coldEngine`; the rules in `cold_engine.h` and `model/cold_engine.js`.

- **Only a picture.** The dashboard sends nothing to the ECU and never changes its limiter. The web page says so next to the
  switch, also while it is off.
- **A switch of its own, off by default.** With it off nothing is different, and display.json has no new field.
- **It works with the usual lights off too**, for who only wants them until the engine is warm. Shape and style are the same
  for both: they are the same lights.
- **Never later than when warm.** With a lower usual RPM, that one counts, and the page says so.
- **To and fro:** warm at the limit, cold again only 5 degrees under it, and either only after a second. The first temperature
  after a start counts at once, or the lights would be wrong for a second.
- **Without a temperature the lights are the usual ones.** A sensor that is missing must not keep them blue for ever. What the
  engine was is remembered for when it comes back.
- **Only temperatures can be chosen**, also one from the DBC or a difference of two. The margin of 5 is of the value's own unit.
- **The design Limit mark** (number 4 of [gauge-designs.svg](gauge-designs.svg)) is a plain ring when warm. The mark and its
  lines come from `coldEngine`, so there is no second place to set an RPM. The text of an alert comes before "Cold, max 4000".
- **A difference that is removed takes the cold engine off**, without a value (`key` is empty), and the page asks for another
  one. Going on with the oil temperature by itself would be a choice that nobody made.

## Pages that switch by themselves (asked 2026-12-23)

At most eight rules: a value, above or below a limit, for how long, and which page. The format is in
[profile-schema.md](profile-schema.md), `pageRules`; the decision in `page_rules.h`, which the mock server has in
`tools/page_switcher.mjs`.

- **The chosen page and the page on the screen are two things.** `activePage` stays the chosen one, in memory and in the file;
  which rule has its page on the screen is only known to the display task and in `app::shownPage`. So no save can write it, whatever it
  is that saves, and a restart begins on the chosen page.
- **"The page before" is the chosen one**, not that of another rule. With two rules after each other nobody ends up on a page
  that neither they nor a rule asked for.
- **A choice by hand holds off every rule that applies then**, not only the one that has its page on the screen. Otherwise the next one
  in the list would take the page away at once. A rule that is still counting its seconds waits too.
- **Choosing the page that is under a rule's page counts as well:** "back to my page" is a choice, though the chosen page stays the same.
- **To and fro:** a margin around the limit, and 3 seconds on a page. The margin is a fortieth of the value's default scale, so nobody has to
  think of one; near the end of a scale it is smaller, or "above 5 km/h" would never be over.
- **A missing value is not "over".** The page of the rule goes, but a rule that waits for its end keeps waiting: a sensor with a
  bad contact would otherwise undo the choice.
- **Alerts go on.** They look at values and not at pages, and the switch leaves them as they are.
- **Rules follow their page** when it is moved, and go with it when it is deleted; the question says which. A difference that is
  removed takes its rules with it.
- **"Save and show this page" is a choice, "Save" is not.** The web page asks for the page after saving.

## Sharing a page (asked 2026-12-23)

A page as a file, for someone else's dashboard. The format and the rules for reading one are in [profile-schema.md](profile-schema.md#page-file).

- **The web page does all of it.** A page file is a few settings and pictures that the dashboard already knows how to store, so the firmware
  got no new request for it, only three optional fields.
- **Colours and the default look go on the page itself** (`theme`, `gaugeLook` of a page). Putting them in the settings of the screen would change every page that is
  there; leaving them out would make the page look different. The page says so, with a button to use the dashboard's own.
- **Values that come with a page are not placed automatically** (`"auto": false`). A page that chooses its values itself fills its places from the value list, so
  a longer list would have changed pages that nobody touched. The value list has a switch for it.
- **A value that someone has keeps its settings**, also when the page was made with another scale or label. The dialog names them.
- **Alerts are never on by themselves.** They are listed with their limits, and one that is chosen is added to what the value has.
- **A value the profile does not have** shows "--", or another value is chosen. Someone who gets the right profile later has the page as it was meant.
- **Differences go by what they are of**, not by their number. Without a free number the dialog says so, and the place stays empty or gets another value.
- **Pictures go to the dashboard when the page is opened, before Save**, as a picture that is chosen by hand does. Only empty places are used, so no picture
  is replaced, also not one that no page shows. Discard takes them off again. If one cannot be stored, those before it go too and nothing changes.
- **A page that has to go when all eight are in use** is chosen by the person, and the rules that show it are named.

## Writing to flash while the screen runs (measured 2026-12-23)

While flash is written, neither core can run code or read pictures from it, so the logs and the maps had to be measured first. On the
board, port closed, a page with a GIF as large as the screen, four gauges with gradients, digits and the shift lights, and 410 CAN frames a second. A write
every 1.5 s for 15 s; an update of over 33 ms is late.

| Write | Updates a second | Longest update around it, average (most) | Late updates | GIF frames left out | CAN frames a second |
| --- | --- | --- | --- | --- | --- |
| nothing | 30.3 | 25.8 (27.6) ms | 0 | 0 | 409.9 |
| 1 KB and sync, at any moment | 30.3 | 50.3 (79.1) ms | with 10 of 11 | 0 | 407.6 |
| **1 KB and sync, right after an update** | 30.3 | 30.6 (50.2) ms | with 1 of 11 | 0 | 408.5 |
| 2 KB and sync, at any moment | 30.3 | 43.1 (89.4) ms | with 11 of 11 | 1 | 407.7 |
| 2 KB and sync, right after an update | 30.3 | 34.5 (51.4) ms | with 4 of 11 | 0 | 408.2 |
| erasing 4 KB, nothing else | 30.3 | 37.4 (44.1) ms | with 13 | 0 | 408.5 |

- **How long a write takes:** 256 bytes and sync 39 ms, 1 KB 43 ms, 4 KB 56 ms; 4 KB without sync 29 ms; a file of 400 bytes written again 15 ms.
  Most of it is erasing a block, so fewer and not smaller writes are what helps.
- **Every regular write starts right after an update** (`app::waitForUpdateEnd()`), at most 1 KB at a time. That leaves the most time until the next
  one. About two CAN frames are lost per write.
- **The CAN controller begins its receive buffer again after such a moment** (2026-12-24). It has room for five frames, so an erase makes it run over. On the
  ESP32-S3 that sometimes leaves it at a wrong place, and then frames come in with an ID and values that nobody sent. How that was found and measured:
  [hardening.md](hardening.md#frames-that-nobody-sent).

## A correction map (asked 2026-12-23)

The format and the rules are in [profile-schema.md](profile-schema.md#correction-map).

- **It only reads.** Nothing goes to the ECU: the numbers are for a person to type into the VE table.
- **What was collected belongs to what is measured**, not to an item or a page: the values, the points and the form of the lambda correction as a text are its
  name. So two pages can show one map in two ways, another view never clears anything, and other points cannot mix with old readings.
- **Other points or values start again, and Save asks first**, with how many readings go. A map that is only taken off its page keeps its file, so putting it back brings
  the cells back.
- **Both the mixture and the correction are summed per cell**, so changing between them clears nothing. They are whole numbers: C++ and JavaScript give the
  same cells to the last reading, which the examples in `test/fixtures/correction_map.json` check.
- **The form of the lambda correction is never guessed.** Off, it does not count, and the page says so.
- **A unit that is not known is said.** Only AFR against lambda is converted, and only when the profile says which is which.
- **A missing coolant temperature does not stop it**, as was asked; the page says that a cold engine counts then.
- **A difference that is removed leaves its place empty**, and the page says what is missing. Another value would fill the map with something else.
- **The part that is shown moves at the last moment that keeps the dot in it with a cell to spare** (from six cells on). To move back the dot has to cross
  the whole part, so it never goes to and fro.
- **Four maps at most**, each 8 KB in memory and a few KB in flash. A copied number has three decimals, one more than the screen shows.
- **Texts that become cells of a spreadsheet** never start with `=`, `+`, `-` or `@` (`model/table_text.js`): a DBC can hold any name.

## Logs (asked 2026-12-23)

The format is in [profile-schema.md](profile-schema.md#log-file), the addresses are in [web-api.md](web-api.md#logs).

- **On by default**, as the measurement above allows: a write of at most 1 KB about every four seconds, right after an update, costs no visible frames. When the power goes, the
  last seconds are gone.
- **A drive is written once, and a log is only a part of it.** So recording during the automatic log writes nothing twice, and "Save" copies nothing and takes no time.
- **The CAN task only puts numbers in a ring in PSRAM** (50 seconds at 20 a second) that it never waits for. A task with the lowest priority, on the other core, makes blocks of
  them. A ring that is full loses samples; the gap is in the log and grey in the graph.
- **Only while a value from the bus is fresh**, whichever that is: an ECU need not send an RPM. Not with the demo values.
- **A drive counts after one minute.** A shorter one is dropped at the next start and never takes the place of another, so ignition on for the Wi-Fi costs nothing.
- **When there is no room:** recorded and saved logs together stay within the MB that were chosen, the oldest goes first, and of a single one its beginning. 1 MB always stays free, for the settings and the profiles;
  an upload that needs more makes logs go. The page names the log that goes first, and those that went.
- **An upload that goes wrong costs no log** (asked 2026-12-23): it used to make room before the content was there. Now the dashboard first only looks whether there can be room. A picture or GIF is whole and checked
  before a log goes. A file of a profile goes to the storage while it arrives, so there room is made for the next 64 KB each time; when it breaks off after that, the message names the logs that went.
- **Fifty recorded and saved logs at most**, next to the limit in MB: every press on "Save" makes one, and small ones never reach the MB. The oldest goes, with the same message.
- **A log file with more than 24 million numbers is not opened** (values × samples): that is a drive of almost 14 hours with 24 values, 20 times a second. The largest that 8 MB holds of a real drive is about 11 million.
  Only 24 values that all stand still, 20 times a second for over 14 hours, would be more.
  A value that stands still takes next to nothing in the file, but a place for every sample in the browser: a file of 400 KB could ask for hundreds of MB, and one of 32 MB for 6 GB.
- **The values are in the units of their channels**, not those of the screen: another unit later does not make an old log wrong. The page and the CSV show the unit that is chosen now.
- **No date, only a number, and "this drive" for those of now; times count from the start of the log** (asked 2026-12-23, after a first version with a date). The dashboard only knows the date after a phone or the internet gave it, and without a cell for the RTC
  only until the ignition goes off. Everything has to work without either, so nothing of a log depends on it: not the list, the name of the file, the CSV or the format.
- **CSV is made in the browser, in one form:** commas between the columns and a decimal point. There was a second one for Excel in Dutch, and a switch for copied numbers; both are gone, as everything is in one language.

### Measured with the logs

On the board, port closed, the simulator on `drive` (410 frames a second), 36 to 41 seconds each. The heavy page has a GIF as large as the screen, four gauges with gradients,
numbers and the shift lights. "Before" is the firmware without the map and the logs.

| Page | Updates a second | Longest | Late (over 33 ms) |
| --- | --- | --- | --- |
| heavy, before | 30.3 / 30.3 | 47 / 45 ms | 59 / 54 |
| heavy, logs off | 30.3 | 50 ms | 66 |
| heavy, logs on (10 values, 10 a second) | 30.3 | 54 ms | 56 |
| heavy, logs on (20 values, 20 a second) | 30.2 | 65 ms | 76 |
| heavy, logs on, downloading one after the other without a pause | 30.2 | 119 ms | 185 |
| a map of 6 × 6 of which the part moves | 30.3 | 30 ms | 0 |
| a map of 16 × 16 | 30.3 | 10 ms | 0 |
| a map over the GIF with gauges, logs on | 30.3 | 52 ms | 106 |
| a map, logs on, downloading without a pause | 30.3 | 40 ms | 3 |

- **A download reads 8 KB after each update.** Read at once, the same download left 29.1 updates a second with 614 late ones, and the task that writes fell 15 s behind.
- **The log file is open without Arduino's `File`**, which keeps 4 KB of internal memory for each open file.
- **Internal memory:** about 11 KB less is free than before (70 KB instead of 81 just after the start), of which 5 KB is the stack of the task, and 4 KB less again while it writes.
- **A block of ten values ten times a second** is about 7 KB a minute.

### Marks and recording on the screen

- **Hold a finger still on the screen:** 0.8 s is a mark, 2.5 s starts or stops recording. That needs no aim and no look at the screen, and a press without moving did nothing until now, so no other gesture
  changed. The mark has the time that the finger had been there for 0.8 s; it is dropped when the finger stays for the recording.
- **The strip says what happened** for a second and a half ("Mark 3", "Recording", "Recording stopped"), and "Hold on to record" in between. An alert goes before it.
- **A red dot below the status line** while it records, an open one while it waits for the ECU. Not blinking: that would ask for attention that the road needs.
- **A switch turns it off** (`log.touch`): it belongs to the logs, so it is with them on the Logs tab.
- **Every alert that begins sets a mark**, with what it is. The same one within five seconds sets one, so a value on its limit does not fill the list.
- **Not chosen:** a button on the screen (it takes room on every page, and has to be hit), two fingers (a cloth or a palm does that), and three taps (starts with the double tap that is there).

### The graph

- **One below the other, each with its own scale.** RPM and AFR in one graph need two scales, which reads wrong. "Together" is there to compare shapes, without a scale.
- **At most eight at once**, as there are no more colours that everybody can tell apart. A value keeps its colour when another one goes.
- **Of what falls in one pixel, the lowest and the highest are drawn**, so a short peak shows in a log of half an hour.

## The automatic mapping asks instead of guessing (2026-12-23)

The rules are in [profile-schema.md](profile-schema.md#automatic-mapping). Tried with the mock server in Chrome at 360 and 1280 pixels wide, not on the board.

- **A wrong mapping is worse than none:** somebody then drives with a wrong oil pressure on the screen. So with any doubt a channel stays without a signal, and the page says why and offers the
  candidates. On 66 DBC files with the faults that people's files have, 48 channels got a wrong signal and 106 none; now none is wrong and 39 are asked.
- **A new profile is in use at once, with what is certain.** The questions come after that and may stay open. A question before it would keep somebody who does not know the answer from the rest.
- **The buttons show the value of now** in each unit, as that is what a person can judge: 92 °C or 33 °C. Units that would give an impossible value are left out.
- **A choice is a change in Advanced**, with the Save that is there, and a unit that was chosen is a correction of the signal. So there is one place that keeps it, and it stays after a new version of the DBC.
- **A pressure without a unit is always asked**, also when another one in the file is in kPa. A temperature is not, when all others in the file are in °C and one has the same scale.
- **"0" on the bus is no reason to doubt:** with the ignition on and the engine off, half of the values are 0.
- **One damaged line of a DBC costs that line,** and the page names it. A file that stops halfway is refused, as nobody can tell what is missing.
- **Not found out:** a digit that is gone from an identifier or a factor, when the rest of the line is right. The value on the bus shows that, on the Live tab.

## The web page opens faster (asked 2026-12-23)

How the files are answered is in [web-api.md](web-api.md#the-pages-files).

- **A version in every address**, instead of asking for each file at every visit. 102 times "not modified" was most of the time of a
  second visit, as the dashboard answers one request at a time.
- **The first visit loads the Live tab, the rest comes after it.** 32 files instead of 104. To get there, what Live needs of
  `screen.js` has a file of its own (`value_display.js`): `screen.js` itself needs nine more, about gauges and rules.
- **The other tabs one file at a time**, half a second after the first tab is there. An answer of the API took 59 ms at most
  meanwhile, against 25 ms before and after.
- **A tab in steps, not by its own import.** Seen in WebKit 27 on 2026-12-23: a file that did not come for another module is never asked for
  again, so one lost request would keep the tab closed until a reload. That costs a tenth of a second when Display is opened in the first seconds.
- **No file that puts them all together.** It would save requests, but then whoever works on the page needs a build step. After an
  update every file is fetched once more, also those that did not change: an address for each file by itself would need that too.
- **Not from the page itself:** a service worker, which could do all this, needs HTTPS.

Measured with `tools/page_speed.mjs` in Chrome 159 with the mock server, at 600 KB/s, a round trip of 10 ms and a processor four times as slow
as the PC (the median of five). Not on the dashboard or a phone yet.

| Until the Live tab can be used | Before | Now |
|---|---|---|
| First visit, 12 ms per request | 2289 ms (109 requests, 374 KB) | 982 ms (37 requests, 103 KB) |
| Second visit | 1677 ms (109 requests, 49 KB) | 470 ms (6 requests, 8 KB) |
| Reload | 1443 ms | 168 ms |
| First visit, 20 ms per request | 3122 ms | 1163 ms |
| Second visit | 2480 ms | 393 ms |

Display opened at that very moment, the first time: 1.3 s more (12 ms per request), 1.7 s (20 ms). A few seconds later every tab opens within 0.1 s.

## Dimming when the display gets hot (asked 2026-12-23)

- **A switch, off by default,** "Dim the screen when the display gets too hot", with a limit of 50 to 100 °C. Off is exactly as before.
- **The sensor is the one in the chip,** right behind the panel; the board has no other. Measured on 2026-12-23 at room temperature, lying on a desk: 44 to 47 °C at rest
  (a quiet page, brightness 8), 45 to 48 °C at full use (the heaviest pages with logs, brightness 255, 12 minutes).
- **So the limit is 80 °C by default:** more than 30 °C above anything that normal use gives. A lower one would dim on an ordinary warm day, in the sun, just when the
  brightness is needed.
- **It does not cool much.** Full brightness makes at most 3 °C of difference to this sensor. What dimming saves is the panel, which wears faster when it is hot and bright.
- **Calm:** it dims to 30 % of the brightness that was chosen, in 40 to 45 s, never below what can be read (level 40 of 255, or what was chosen when that is darker), and gets brighter
  again once it is 5 °C under the limit. The brightness that was chosen is never changed. Without a reading nothing happens.
- **The notice is about the display:** "Display hot, screen dimmed", in the strip at the bottom, looks different from an alert, and never comes over one: 10 s at first, then 4 s of every minute.
- **No value.** This temperature is not in a log and cannot be chosen for a page, an alert or a rule: people would take it for their engine's. It is on the web page with the device's details,
  as "Temperature of the display itself", and on the console (`stats`). `test heat <°C>` there pretends that it is so warm.

## The wait after errors on the bus (asked 2026-12-25)

Others are going to use the dashboard too, with other ECUs and sometimes more devices on the bus.

- **Short waits when only the ECU and the dashboard are there:** 2, 5 and then 10 s, instead of up to 5 minutes. Without anybody who acknowledges
  there are no values until the dashboard does, and it can disturb nobody else. With another device on the bus the values come in
  while it listens, so there the waits stay 2, 10, 30, 60 and 300 s.
- **No setting:** the dashboard sees it by itself while it listens. An ECU that nobody acknowledges fills the bus with one repeated frame; when somebody does,
  its messages go on. Tried on the bench at 125, 250, 500 and 1000 kbit/s, with a full bus and as three ECUs: right every time. The third device was played by the simulator
  (frames that need no acknowledge); a real one was not there.
- **In doubt the long waits,** and once another device was seen, it counts as being there until the bitrate or the profile changes, or a restart: it can be the one with
  the bad contact.
- **A calm notice instead of an alarm:** "CAN trouble, trying again", a small label where the strip of an alert is, after 3 s without values. A short one shows nothing, and no signal is
  called lost while there is trouble. "No CAN data" stays for a bus on which nothing happens.
- **The ECU must not go bus-off by a bad contact of the dashboard.** It did, on the bench, long before any of these rules had their second: 12 to 17 times in
  five seconds. So what the ECU's error counter can have become is now counted in the interrupt, and the dashboard's TX pin goes off the controller well before
  that is too much. It then listens for 0.3 s: long enough to see whether the errors go on, and too short to be seen on the screen.
  Six times in ten seconds, so that noise while the engine starts does not cost a wait of seconds. In a model of the ECU's controller 4,800 bad contacts of all kinds, of one
  and of ten minutes, never put it off the bus.
- **An old value never passes for a new one.** While there are errors, the same frame again is taken for a repeated one, unless the messages take turns or another device was
  seen. The price: an ECU with one single message that never changes shows no values as long as the dashboard only listens and there are errors.
- **It takes three errors in a second to be trouble,** as one is 2 % already for an ECU that sends less than 50 frames a second.
- **While one in ten frames goes wrong and another device acknowledges** a signal that is lost still gives its alarm, but after 2 s instead of a half. An error now and then on a wire that hangs loose is a silent
  bus, so "No CAN data" comes.
- **Not covered:** while the flash is erased for a log, at most some 30 ms, no interrupt counts. And a contact that is bad in step with the ECU's frames only, between many of another device.

## Later

- Rotary/push knob: check the part before ordering. Free pins: 1, 2, 5, 6 and 16
  (not 7, the touch interrupt, see [hardware.md](hardware.md)). A rotary encoder with push needs 3 pins, a 5-way switch 5; an I2C
  version shares the touch bus (GPIO47/48) and needs no extra pins.
