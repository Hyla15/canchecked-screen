# CAN dashboard

Read-only dashboard firmware for an ESP32-S3 with a small display, showing live data from an
aftermarket ECU over CAN. First target: an **ME442** in a Mazda MX-5 NB. Upload the DBC file
of another ECU and the dashboard maps its signals automatically.

The firmware **never transmits application frames** and controls nothing in the car.

Status: **all phases of the spec are built** (see [docs/roadmap.md](docs/roadmap.md)) and
tested on the bench, where a simulator board plays the ECU (see
[docs/simulator.md](docs/simulator.md)); the test in the car is next. Three profiles are built
in: ME442 (built from `ME1_4.dbc`, the default), ECUMaster EMU Black and Haltech (Elite,
Nexus); more profiles come from DBC files uploaded on the Profiles tab. Frames are decoded
through the active profile's decode table into logical channels. The screen shows one of up
to 8 pages, each in a layout ("One big + four small", "Grid" or your own). A phone sets it
all up over the dashboard's own Wi-Fi, and installs firmware updates the same way.

See also:
- [docs/spec.md](docs/spec.md): the full plan;
- [docs/hardware.md](docs/hardware.md): wiring, power in the car;
- [docs/profile-schema.md](docs/profile-schema.md): the file formats;
- [docs/web-api.md](docs/web-api.md): the web interface's API and the update procedure;
- [docs/roadmap.md](docs/roadmap.md): the phases as agreed;
- [docs/simulator.md](docs/simulator.md): the bench simulator, a second ESP32 that sends ECU frames;
- [docs/test-plan.md](docs/test-plan.md): what still has to be tried on the board and in the car.

## Web interface

1. At its first start the dashboard makes a Wi-Fi password of its own. The screen shows it with a QR
   code: scan that with the phone's camera to connect to **MX5-Dash**. It disappears once a phone is
   connected, and while the engine runs. The Network tab has room for a password you choose.
2. The page opens by itself on most phones. Otherwise go to `http://192.168.4.1/` or
   `http://mx5dash.local/`.

Nothing needs internet: the page is built into the firmware.

**No MX5-Dash in the list of networks?** On a new dashboard it turns off 10 minutes after the start, or
10 minutes after the last phone has left it. Switch the ignition off and on again to get it back. The
Network tab has the number of minutes, and "Always".

**Forgot the password?** Switch the ignition on, wait for the screen, and switch it off again: five
times, each time on for less than 10 seconds. The sixth time leave it on. The screen counts down from
30 at once, without the startup animation, and then shows a new password; switching the ignition off, or starting the engine, keeps the old
one. Only the password changes.

From your home network or a phone's hotspot the page is closed, because anybody on that network
could change the dashboard. Turn on "Open the page from these networks too" on the Network tab (on
the dashboard's own Wi-Fi) and choose a password; each device then logs in once, and is remembered.
The password is never sent over that network, and somebody who listens in there cannot send or repeat
anything with what they hear. They can read along: there is no encryption (see
[docs/web-api.md](docs/web-api.md), Security). Passwords, the dashboard's own Wi-Fi and installing a
firmware file only change on the dashboard's own Wi-Fi. Lost a phone? "Log out every device" on the
Network tab, there too, asks every device for the password again.

| Tab | What it does |
|---|---|
| **Live** | All values as the dashboard reads them, which page the screen shows, buttons that act like the knob and the touch screen, CAN status, demo values. A value that stays outside what its channel can plausibly be is marked: usually a wrong signal or unit in the profile. |
| **Display** | Pages (up to 8), each with its layout and which value goes where (automatic or by hand; each layout remembers its own choices). Each place shows its value as a number, an analog gauge with a needle, or a gauge with the number in it; mix them on one page. Up to eight rules show a page by themselves while a value is above or below a limit, for as long as you like, and then go back to the page you chose; changing the page yourself always wins. Save a page as a file for someone else, with its colours, pictures and the settings of its values, and open one from a file as a new page: nothing you have changes, and alerts stay off until you turn them on. The label of a number goes left, in the middle or right. Gauges come in twenty designs: Classic, Sport, Ring, Segments and Vintage; nine on a round plate (Zones, Peak, From the middle, On a picture, Swell, Rays, Level, Rolling scale and Limit mark); and six that show two to five values at once, each with its own colour, name and scale, on your own layout (Two rings, Half rings, Gear and blocks, Three small rings, Bars and Four quarters). Each has its own colours and options, chosen per gauge on your own layout; the dial and the empty part of an arc can be see-through or half see-through. One look is the default for the rest. A gallery shows all designs and puts one over the whole screen on a new page, with values that suit it. The gauge scale is set per value, and its alert limits colour the scale. Or your own layout: drag values, the CAN status, a clock, a G-meter (a ball with its trail, the G-forces together and the most in each direction, from the sensor on the board), graphs of a value over the last 10 to 60 seconds, a correction map (a table of RPM and throttle, or two other values, with in each cell how far the measured AFR was from the wanted one, and a dot where the engine runs now), texts, icons (oil, water, battery, fuel, turbo, temperature, warning), pictures from the phone with their see-through parts, and dividing lines (horizontal or vertical, in any colour and 2 to 20 pixels thick) onto the screen and off it, move them and resize them by a corner; Easy mode snaps to a grid and keeps them apart, Advanced places to the pixel and lets them overlap. The clock gets the time from the phone (or the internet) and keeps it in the board's RTC. Temperatures in °C or °F, pressures in kPa, bar or psi and the speed in km/h or mph: for the whole dashboard, and any value can differ; alert limits and gauge scales come along. Any value can also show the highest or the lowest it has been: a small number behind the label, or a mark on the scale of a gauge. The value list (on/off, label, unit, decimals, peak, gauge scale, a colour gradient for the number or the meter, order) with alerts per value: above or below a limit, or one bit of a bit mask (bit names from the DBC), if you want only while another value is above or below a limit too, and only when it lasts; number in colour, background in colour, or the whole screen flashing, with an optional text instead of the label. Shift lights: along the top edge, half a ring or a ring around the whole screen, as dots or as a solid band (green, orange, red, flashing at the shift RPM you set). While the engine is cold they can come on at a lower RPM, in a colour of their own; that is only a picture, nothing is sent to the ECU. A startup screen for 1–5 s while the dashboard starts: a pixel-art raccoon, cat or monkey spinning on a turntable, or your own picture or GIF from the phone (converted in the browser), or off; a knob click or a touch gesture skips it. After it the needles can swing once to the end of their scale and back. Background and colours: the colours, and per page a picture or GIF from the phone (darkened if you like) and a pixel-art raccoon, cat or monkey in five sizes that lives between the values and reacts to the car; the values always come first. Screen: brightness, rotation, touch on or off, refresh speed 0–10, pixel shift, and dimming when the display itself gets too hot (off unless you turn it on). Edits stay a draft until Save, also across a reload. |
| **Logs** | The last 15 minutes of each of the last three drives, kept by themselves, and what you record yourself: start and stop, set a mark, save one so that it stays, download it (as a file to open here again, or as CSV for a spreadsheet) or remove it. Look at one as a graph: up to eight values, zoom with two fingers, with the marks in it; and the correction map of just that log. Open a log file that somebody gave you. Choose which values are logged (up to 24), how often (1 to 20 times a second), how many minutes and how many MB. The whole correction map with every number and how often each cell was measured, to copy as a table, and to clear after you changed the VE table in the ECU. |
| **Profiles** | One profile per ECU. Upload a DBC: the page maps the signals to the channels (RPM, CLT, ...) by name, unit and range, and with the ignition on also by what is on the bus, then shows what it found ("14 channels mapped · 1 message not received") and switches to it. What is not certain it leaves out and asks, with the reason and the values of that moment, as a wrong oil pressure is worse than none. A new version of the DBC keeps the mapping and corrections, and lists what changed. Switch, rename, export and import (one file with the DBC), delete; a deleted built-in profile can be added again. **Advanced:** choose the signal per channel, correct a signal (factor, offset, signed, byte order, start bit, length, CAN ID, unit; the DBC value stays next to it, with Reset), add your own signals (an ECU without a DBC works too), CAN speed. |
| **CAN** | Sniffer: every CAN ID on the bus with its latest bytes (changes light up), rate and count; tap a row for its signals decoded with the DBC, bit masks by name. |
| **Network** | Optional: up to three home networks and phone hotspots, for updates from the internet, and whether the page opens there too. Settings of the dashboard's own Wi-Fi. |
| **Update** | With internet: the dashboard finds new releases on GitHub by itself and installs one after two confirmations. Without: install `firmware.bin` from the phone; the tab shows where it is (the [releases](https://github.com/Hyla15/canchecked-screen/releases) on GitHub), with a button to them. Both are checked first; a new firmware that does not start properly (the screen, the CAN part or the web page) is rolled back by itself, and "Go back to ..." returns to the previous firmware by hand. One bar follows each of them until the new firmware has proven itself. **Backup:** the screen settings, brightness, rotation and all profiles as one file, and back again; without the Wi-Fi settings, pictures and GIFs. After a crash: a [report](#crash-report) to download. |

An alert colours the number, its background or the whole screen, or lets the screen flash. One of a
value that is not on the page shows in a strip at the bottom of the screen, with the value. Each
alert has its own choices: how long the value must be wrong before it comes on, how long it then
stays at least, whether it shows on pages without its value (yes), and whether it stays as long as it
lasts (yes) or disappears after a number of seconds.

**A signal that is lost** has an alarm too, on every page: when a value with alerts, or one that an
alert depends on, stops coming in while the engine runs ("Oil P signal lost"), and when no CAN data
comes in at all ("No CAN data"). Switching the ignition off can look the same to the dashboard, so
without an RPM the alarm ends by itself after 30 seconds. One switch on the Display tab, under
Values and alerts, turns it off. It cannot see a broken sensor whose ECU goes on sending a value.

A click on the knob (a double tap on the screen, or the middle button on the Live tab) gives the
screen its own background back; the value (or the strip) keeps its alert colour until the alert is
over. When there is no such alert, the click starts the highest and lowest values again.

**Touch screen** (on unless it is turned off on the Display tab, under Screen):
- swipe left or right: the next or the previous page (the page follows the finger, as on a phone);
- swipe up or down: brighter or darker. Keep the finger on the screen after the swipe and it goes
  on, a step every quarter of a second, until the finger leaves;
- tap twice: what a click on the knob does;
- hold a finger still for a second: a mark in the log. Hold it for two seconds and a half: recording starts, or
  stops. The strip at the bottom says which, and a red dot shows while it records. A switch on the Logs tab turns this off.

One tap, and two fingers or more (a palm, a cloth) do nothing.

**Refresh speed** applies to the small values:
- 0 shows a new number every 2 s;
- 5 (default) averages over 200 ms;
- 10 shows every change, as before phase 3.

The big value always runs at full speed.

## Hardware

- Waveshare ESP32-S3-Touch-AMOLED-1.43 (ESP32-S3R8, 16 MB flash, 466×466 round AMOLED)
- SN65HVD230 CAN transceiver on GPIO17 (TX) / GPIO18 (RX)

## Build

Requires [PlatformIO Core](https://platformio.org/install/cli) (or the VS Code extension).
Versions are pinned in `platformio.ini`: Arduino-ESP32 3.3.13 / ESP-IDF 5.5.6 via
pioarduino 55.03.313, LovyanGFX 1.3.1, ArduinoJson 7.4.3.

```sh
pio run -e dash                 # build
pio run -e dash -t upload       # flash over USB-C
pio device monitor -e dash      # serial console (type "help")
pio run -e disptest -t upload   # display bring-up test (see docs/hardware.md), then flash dash again
pio run -e sim -t upload --upload-port COM7   # bench simulator (docs/simulator.md); always name its port
pio test -e native              # unit tests of lib/dashcore on the host (needs gcc)
npm test                        # JS tests: DBC parser, decoder, profile, web models (Node 20+, no packages)
node tools/fuzz.mjs             # broken files and messages for every reader, for longer than the two above do (--rounds, --seeds)
node tools/mock_server.mjs      # the web interface at http://localhost:8466/ without hardware
node tools/mock_server.mjs 8467 --ecu=emu   # ... with an ECUMaster EMU on the bus (also: haltech; --skip=<ids>)
node tools/mock_server.mjs 8470 --elsewhere # ... as a device on another network sees it (login)
node tools/mock_server.mjs 8472 --replay=drive.mxlog --speed=4 # ... playing a log that you downloaded (docs/simulator.md, for the simulator)
node tools/page_speed.mjs       # how long the page takes to open, in a real Chrome at the speed of the dashboard
node tools/page_update.mjs      # what an open page does when the dashboard gets other software, in a real Chrome
node tools/page_back.mjs        # a backup and a page as a file, there and back, in a real Chrome (--url: on a real dashboard)
node tools/make_profile.mjs     # regenerate the built-in profiles in profiles/ from their DBCs
node tools/make_sim_ecus.mjs    # regenerate the simulator's ECU tables (src/sim/generated/) from the DBCs
node tools/make_boot_animals.mjs   # regenerate the startup animations in assets/boot/
node tools/make_critters.mjs    # regenerate the background animals in assets/critters/
node tools/make_icons.mjs       # regenerate the icons for your own layout in assets/icons/
```

**Releases:** push a version tag, e.g. `git tag v0.4.0 && git push origin v0.4.0`. GitHub
Actions (`.github/workflows/release.yml`) runs the tests, builds the firmware with that
version and publishes `firmware.bin` as a release; dashboards with internet offer it on the
Update tab. Online updates need the repository to be public. A build of your own is named
after the latest tag in git (after `v0.6.0` it is `0.6.1-dev`), so a dashboard running it
only offers a release that is really newer.

The firmware build embeds `profiles/`, the gzipped `web/`, the startup animations in
`assets/boot/` the background animals in `assets/critters/` and the icons in `assets/icons/` via `tools/embed_assets.py`
(generated into `src/generated/`, not in git).

Some rules exist twice on purpose: in C++ for the screen and in JS for the web page's previews.
Tests keep each pair the same:
- the decoders, against the hand-computed vectors in `test/fixtures/decode_vectors.json`;
- the encoders (used by the simulator and the mock server), against
  `test/fixtures/encode_vectors.json`;
- the gauge designs, against `test/fixtures/gauge_designs.json` (`tools/gauge_trace.mjs`);
- the correction map, against `test/fixtures/correction_map.json` (`tools/map_trace.mjs`);
- the log files, against `test/fixtures/logs.json` (`tools/log_trace.mjs`);
- the shift lights, against `test/fixtures/shift_lights.json` (`tools/shift_light_trace.mjs`);
- which page a rule shows (the mock server has the copy), against `test/fixtures/page_rules.json`
  (`tools/page_rules_trace.mjs`);
- the animals, against a recorded run in `test/fixtures/critter_trace.json`
  (`tools/critter_trace.mjs`).

And once in Python and in JS: how `index.html` gets its addresses and lists, for the firmware (`tools/web_page.py`) and the
mock server (`tools/web_page.mjs`). `test/js/web_page.test.mjs` runs both.

A change to one side needs the same change on the other, and the trace written again.

**Windows:** the ESP32 libraries contain paths longer than 260 characters. Either enable
long paths in Windows, or point PlatformIO to a short folder, e.g. set the user environment
variable `PLATFORMIO_CORE_DIR=C:\pio`. Clone into a folder without a space in its path (not below
a user folder with one), e.g. `C:\dev\canchecked-screen`: elsewhere gcc cannot link the native
tests. When the upload output is redirected (scripts, CI), set `PYTHONIOENCODING=utf-8`, or
PlatformIO fails on esptool's output and the upload hangs.

## Serial console

| Command | Effect |
|---|---|
| `stats` | CAN counters, bus errors of the last minute, TEC/REC, bit timing, memory |
| `errors [clear]` | every CAN bus error by its code (kind, direction, place in the frame) / clear the list |
| `timing <sp permille> <sjw>\|default` | another CAN bit timing until restart, for diagnosis (default: sample point 80 %, SJW 3) |
| `log summary` / `log raw` / `log off` | per-ID summary every second (default), every frame, or quiet |
| `profile` | active profile: values, slots, warnings |
| `profile reload` / `profile list` / `profile use <id>` | re-read from LittleFS, list, switch |
| `values` | live values per slot |
| `bitrate 125\|250\|500\|1000\|auto` | CAN bitrate of the active profile; `auto` probes in listen-only mode at start |
| `listen on\|off` | listen-only or normal mode (normal ACKs frames, never transmits) |
| `pins <tx> <rx>` | transceiver pins |
| `demo on\|off` | moving fake values for every channel, for bench tests |
| `layouts`, `layout <id>`, `page <n>` | list layouts, set the layout of the current page (its previous setup is kept), switch page |
| `nav left\|right\|up\|down\|click\|mark\|record` | same as the knob and the touch screen: page back/forward, brighter/dimmer, a mark in the log, recording on or off |
| `touch [on\|off]` | the touch screen: whether its controller answers, the last gesture / its gestures on or off |
| `wifi` | Wi-Fi status, with the dashboard Wi-Fi password |
| `wifi reset` | dashboard Wi-Fi back to MX5-Dash with a new password (on the screen), home network off |
| `wifi scan` | the networks the dashboard can see (checks the radio and antenna) |
| `shift on\|off` | pixel shift against AMOLED burn-in |
| `bright 0-255` | display brightness |
| `rotate 0\|90\|180\|270` | turn the picture clockwise (reboots); 90 = USB-C at the bottom |
| `panel auto\|co5300\|sh8601`, `offset <x> <y>\|auto` | display controller and RAM offset (reboots; auto = detect) |
| `crash [clear]` | the [report](#crash-report) of the last crash / delete it |
| `storage`, `storage erase yes` | whether the storage works / format one that cannot be opened: all settings, profiles and pictures are lost |
| `config`, `reboot` | show configuration, restart |
| `test canfail <n>` | test: the next n CAN starts fail, to see the retries (status "CAN fault") |
| `test displayfail <n>` | test: restart, then the first n starts of the screen fail, to see the retries |
| `test hang can\|display` | test: that task stops; the task watchdog restarts the dashboard after 10 s |
| `test crash` | test: crash now; three in a row start safe mode, six start without values, nine leave the storage closed |
| `test readfail` | test: the next piece of a page background that is read fails, as when its file is gone; what it shows stays, still |
| `test heat <C>\|off` | test: as if the display itself were so warm, to see "Dim the screen when the display gets too hot" at work |
| `test nostorage` | test: restart as if the storage cannot be opened, once; your settings stay |

When the CAN controller does not start, the dashboard shows "CAN fault" and tries again
after 1, 2 and 4 s, then every 10 s. After 30 s it restarts itself once; if CAN still does not
start after that, the next restart for CAN waits 10 minutes, so it never restarts in a loop. A
silent bus (ignition off) is not a fault and never restarts anything. A screen that does not start is
tried again after the same times, without a restart: CAN and the web page go on. With too many bus errors (a bad
contact, a wrong bitrate) it only listens for a while, so as not to disturb the ECU. The screen says nothing about a short one;
after 3 s without values it shows "CAN trouble, trying again", and the Live tab why. See
[docs/hardware.md](docs/hardware.md), "CAN behaviour". The CAN and the display
task are watched by the task watchdog: a loop that does not come round for 10 s restarts the
dashboard (measured pauses stay below 1.5 s, in a stress test; `stats` shows them under
"Tasks"). A busy web server or update check alone never restarts it.

**Safe mode.** After three crashes in a row (a crash or a watchdog; a brownout such as starting
the engine does not count, five minutes without a crash start the count again) the dashboard
starts with the standard screen: your own profile, your values with their alerts, and nothing else
of your screen settings. It writes neither those nor your profiles (the console's `layout` and
`shift` refuse) and skips the automatic update check. The status line shows "SAFE" and the web page
a banner. When it crashes three more times like that, it can be the profile or an alert that does it:
then it starts without reading them, so without values and alerts, and says so in a red strip. After
another three it leaves the storage closed too ("Storage error: no values"; nothing is erased). It
never takes the profile of another ECU instead. Your settings are all kept: save a change on the web
page, or restart, to leave safe mode.

**A profile that cannot be read** (damaged files): the dashboard uses its built-in copy of that same
profile when it has one, and says "Profile error: built-in copy" on the screen: without your own
changes a value can be another one. Otherwise it shows no values, with "Profile error: no values" on
the screen and why on the web page, until you choose or upload one on the Profiles tab. A wrong value
looks as real as a right one.

**A storage that cannot be opened** (damaged flash memory, or power lost at a bad moment) is never
erased by the dashboard itself. It starts with the standard settings: no values and no alerts, only
listening on the CAN bus, and a new Wi-Fi password at every start, which the screen shows under "Storage
error: no values". Nothing can be saved then. Restart it first; if that does not help, erase the
storage with the button on the web page (on the dashboard's own Wi-Fi) or with `storage erase yes`, and
put your [backup](#web-interface) back. Only a new board, where a dashboard never saved anything, gets
its storage formatted by itself. Do not go back to version 0.9.1 or older meanwhile: those format it
without asking.

<a id="crash-report"></a>
**Crash report.** The first start after a crash makes a short text of it: the firmware, the task, the
reason and the places in the program. It is on the Update tab, or type `crash`. There are no
passwords, network names or settings in it; the copy of the memory it comes from is erased. To turn
the places into files and lines, take `firmware.elf` of the release that crashed (or
`.pio/build/dash/firmware.elf` of your own build) and, from the PlatformIO package
`toolchain-xtensa-esp-elf`:

```
xtensa-esp32s3-elf-addr2line -pfiaC -e firmware.elf 0x4205894a 0x42058909
```

Device settings are in `/config/device.json`, the screen setup in `/config/display.json`,
Wi-Fi in `/config/wifi.json`, profiles in `/profiles/` and the logs in `/logs/` on LittleFS. They all survive
firmware updates.

## Layout

```
lib/dashcore/   platform-independent core, unit-tested on the host: decoder, profile loading
                (streaming signals.json), decode table, value catalog and table, channels,
                alerts, screen config, layout registry and layouts (layouts/), your own
                layouts, gauges and their designs, shift lights, page backgrounds and their
                animals, startup animations, the compositor (puts the screen together in
                layers), request guard; for the simulator the encoder, ECU scenarios and
                message schedule
src/app/        shared state; runtime = active profile + screen config, swapped atomically
src/can/        TWAI driver wrapper (ESP-IDF 5.5 node API), bitrate detection
src/clock/      the time of day, kept in the board's RTC
src/display/    driver of the panel, layout engine, page background
                (backdrop), startup screen; widgets/: value (number or gauge), clock and
                status line on one canvas base
src/storage/    profiles on LittleFS, seed profiles, file helpers
src/tasks/      FreeRTOS tasks: CAN (high priority), display, serial log, console, net, touch (the one that
                writes the logs is in src/app/logs.cpp)
src/config/     device configuration on LittleFS
src/net/        Wi-Fi: access point with captive DNS, optional home networks, mDNS
src/web/        HTTP server, WebSocket live data, JSON API, uploads of pictures and animations
src/ota/        firmware upload with checks, rollback bookkeeping, updates from GitHub
src/input/      navigation actions (the web page, the touch screen, a knob later); the touch
                controller
src/hwtest/     display bring-up test (pio run -e disptest)
src/sim/        bench simulator firmware (pio run -e sim, a second ESP32); generated/: its
                ECU tables (tools/make_sim_ecus.mjs)
web/            the web interface: index.html, css/, js/ (pages/, model/, dbc/, profile/)
profiles/       seed profiles built into the firmware (generated by tools/make_profile.mjs)
assets/boot/    the startup animations (generated by tools/make_boot_animals.mjs)
assets/critters/ the background animals (generated by tools/make_critters.mjs)
assets/icons/   the icons for your own layout (generated by tools/make_icons.mjs)
tools/          profile, animation and simulator table generators, firmware asset embedding,
                mock server for the web interface, traces that tie the C++ and JS gauges and
                animals together
partitions/     16 MB layout: 2 × 3 MB OTA slots, ~9.9 MB LittleFS, coredump
test/           native C++ tests (support/: shared helpers), JS tests (test/js), DBC fixtures,
                shared decode and encode vectors and traces
docs/           the original assignment (spec), roadmap, hardware notes, file formats, web API,
                the simulator's manual
```

## License

MIT, see [LICENSE](LICENSE): use it, change it, share it and sell it as you like, as long as the notice
stays with it. The parts that others made keep their own licences.

This is an extra display. It does not replace the car's own instruments and warning lights, and it
comes without any warranty.

The parts that others made, and their licences: [docs/THIRD-PARTY.md](docs/THIRD-PARTY.md).
