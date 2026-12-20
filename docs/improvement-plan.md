# Improvement plan

Written 2026-12-16, after reading all documentation and the code, and checked again the same day
against `main` with pull request 12 in it (the screen in layers). Nothing has been changed yet.
Every item has an ID, so work can be given out as "do SEC1 and SEC3". An item says what is
wrong, where, the smallest fix, and how to check it. What is not in here was fine, see
[Fine as it is](#fine-as-it-is).

**Priority:** P1 = do this first, P2 = worth doing, P3 = small or only when you are there anyway.

**Proof:** *ran* = reproduced with a script or a test, *read* = follows from the code, not seen
happening, *measure* = a suspicion; measure on the board before changing anything.

## Overview

| ID | What | Priority | Proof |
|---|---|---|---|
| [SEC8](#sec8) | The page is open to everyone on the home network or hotspot: ask for a password there | P1 | read |
| [NET1](#net1) | The page cannot be reached through a phone's hotspot | P1 | read, cause to confirm |
| [SEC1](#sec1) | A website can pretend to be the dashboard (`mx5dash.evil.com`) | P1 | read |
| [SEC2](#sec2) | The default Wi-Fi password is public and the only lock | P1 | read |
| [SEC9](#sec9) | Forgotten Wi-Fi password: the only way out is a laptop with a USB cable | P1 | read |
| [SEC3](#sec3) | Any website can press the knob and read live values through the WebSocket | P1 | read |
| [AL1](#al1) | An alert on another page does not say what is wrong | P1 | read |
| [AL2](#al2) | Alerts need a condition ("lean, but only under load") | P1 | read |
| [AL3](#al3) | A value that is off still shows, without its alerts | P1 | read |
| [WEB1](#web1) | A corrected unit loses its conversion: 194 °F shown as 194 °C | P1 | ran |
| [NEW1](#new1) | Backup and restore of everything in one file | P1 | read |
| [FW1](#fw1) | A new firmware with a dead screen is still approved | P2 | read |
| [ST1](#st1) | Two weak spots in saving files safely | P2 | read |
| [WEB2–WEB12](#web-page) | Bugs on the web page | P2 | mostly ran |
| [SC1](#sc1), [SC2](#sc2) | Long numbers are cut off; choose °C/°F, kPa/bar/psi and km/h/mph | P2 | read |
| [NET2](#net2) | Remember the home network and the hotspot both | P2 | read |
| [NEW2](#new2) | Knob in the car | Later, after the car test | – |
| [NEW3](#new3), [NEW4](#new4), [NEW5](#new5) | Previous version, crash report, peak values | P2–P3 | – |
| [LIC1](#lic1) | MIT licence | Last step | – |
| The rest | See each section | P3 | – |

## Security

The dashboard never transmits on the CAN bus, and a test guards that, so a break-in cannot
reach the car's ECUs through this code. What an attacker could do: change what the driver sees,
switch alerts off, or install other firmware. Other firmware could transmit, which is why this
section comes first.

There are three ways in, and each needs its own lock:

| Who | Stopped by |
|---|---|
| Any device on the home network or hotspot the dashboard joined | SEC8 |
| Someone near the car who knows the default Wi-Fi password | SEC2 |
| A website open on a phone that *is* on the dashboard's Wi-Fi | SEC1 and SEC3 |

<a id="sec8"></a>
### SEC8 – A password for the home network and hotspot (P1)

Asked for 2026-12-16: the page must work from the dashboard's own Wi-Fi, from the home network and
from a phone's hotspot, and be safe on all three.

- **Wrong:** once the dashboard has joined a home network or hotspot, every device on it can open
  the page and change everything, without a password.
- **How it will work:**

| The phone is on | What it needs |
|---|---|
| The dashboard's own Wi-Fi | Nothing more, as now. The Wi-Fi password is the lock. |
| The home network or hotspot | Off by default. After you turn it on: log in once per device. |

- **For the user:** on the Network tab a switch "Open the page from this network too", with a
  password you choose (at least 8 characters). A phone on that network sees a login page once, and
  is remembered after that. A new password logs every device out.
- **In the firmware**, all in the one place every request already passes (`guarded()`,
  `src/web/server.cpp:302`):
  1. Own Wi-Fi or not? Own means: the dashboard's side of the connection is `192.168.4.1` **and**
     the other side is `192.168.4.x`. Both are needed, because the network code also accepts a
     packet for `192.168.4.1` that comes in from the home network.
  2. Not own: every `/api/` request, also a `GET`, needs the key in a header (`X-Dash-Key`), else
     `401`. Only `POST /api/login` works without. The page files themselves hold no secrets and
     stay open, so the login page can load.
  3. `POST /api/login` gives the key for the right password. After five wrong ones it refuses for a
     minute. That counts for other networks only, so nobody can lock out the dashboard's own Wi-Fi.
  4. `PUT /api/wifi`, with this password in it, only from the dashboard's own Wi-Fi. Someone who
     gets in cannot change the locks. It also means there is always a way back in.
     **Changed 2026-12-16 at the user's request:** the network to join can be chosen from there too.
     The dashboard's own Wi-Fi as well, with the page's password once more. The switch and the
     password of the page stay with the dashboard's own Wi-Fi.
- **Live values:** this ESP-IDF build cannot check a WebSocket before accepting it. So a connection
  gets nothing until its first message contains the live key of SEC3, on every network. A page can
  only get that key after logging in.
- **Why a header and not a cookie:** a browser adds cookies by itself, also for a request another
  website starts. A header only comes from our own page. This also protects against the attacks of
  SEC1 and SEC3 on these networks.
- **Saving:** the password as a salted PBKDF2 hash (`mbedtls` is already in the firmware), the key
  as 32 random bytes from `esp_random()`, both in `wifi.json`. The API returns neither, except the
  key to someone who logs in.
- **Page:** the key goes along in `web/js/api.js` (`requestInit` and the upload) and in
  `pages/background_view.js:36`, which calls `fetch` itself. A `401` shows the login page.
- **Not allowed:** an open network without a Wi-Fi password. The switch is then unavailable.
- **Know this:** the page has no HTTPS, so on the home network someone who already has access to it
  could listen in while you log in. Fine for your own network and your own hotspot; do not use it on
  a shared one. HTTPS without a real certificate gives a warning on every phone, so that is no
  improvement.
- **After the update:** you use the home network now. That stops until you turn the switch on, once,
  from the dashboard's own Wi-Fi.
- **Take along:** `tools/bench.py:343` and `tools/bench_profile.mjs` get a `--key`; the mock server
  gets an option to act as "another network", so the login can be tested without the board;
  `docs/web-api.md`, `docs/profile-schema.md`, `docs/roadmap.md` and the README.
- **Check:**
  - Native tests: own Wi-Fi without a key accepted; home network without, with a wrong and with the
    right key; `192.168.4.1` reached from another network refused; the switch off; the fifth wrong
    password, and a minute later.
  - Page tests: login, remembered, logged out by a new password.
  - Board: the page from all three networks, and no live values before logging in.
- **Small gap left:** a home network that uses `192.168.4.x` itself (some routers do) overlaps with
  the dashboard's own. Refuse the switch on such a network and say why.

<a id="sec1"></a>
### SEC1 – Accept only the dashboard's real names (P1)

- **Wrong:** `isOwnHost()` accepts the hostname followed by a dot and *anything*. The default
  name `mx5dash` is public, so someone can register `mx5dash.evil.com`, point it at
  `192.168.4.1` after the page has loaded (DNS rebinding), and have the browser of a connected
  phone change settings or upload firmware. The content type check does not stop this, because
  to the browser it is the same site. The dashboard's own DNS makes it easier: it answers *every*
  name with `192.168.4.1`, so a page of that site that is still open reaches the dashboard as soon
  as the phone joins. SEC8 does not stop this: on the dashboard's own Wi-Fi no key is needed.
- **Where:** `lib/dashcore/src/dashcore/request_guard.cpp:48`, called from
  `src/web/server.cpp:287`.
- **Fix:** on the dashboard's own Wi-Fi accept only `192.168.4.1`, the bare hostname and
  `<hostname>.local`. On other networks the key of SEC8 is the lock, so there the names a home
  router gives (`mx5dash.fritz.box`) can keep working.
- **Also:** the check runs only for changes. Run the same Host check for `GET /api/*`, so a
  website cannot read settings and profiles either. The captive portal needs other names on the
  non-API paths; leave those alone.
- **Check:** `test/test_request_guard`: `mx5dash.evil.com` and `mx5dash.local.evil.com` refused.
  On the own Wi-Fi the existing cases `mx5dash.lan`, `mx5dash.fritz.box`, `10.0.0.37` and IPv6
  change from accepted to refused. The mock server has no Host check, so it proves nothing here; give it the same rule.

<a id="sec2"></a>
### SEC2 – No shared default Wi-Fi password (P1)

**Built 2026-12-17** (step 8), complete; decisions in [roadmap.md](roadmap.md). Native tests for the
password, the text of the code, when it shows and where it goes. On the board, with a test build that
saved no Wi-Fi settings: the board still had the default and made its own. The screen was read back
over USB and its QR code decoded (version 3, 6 pixels per dot, 4 dots of white around it). The
simulator's ESP32 acted as a phone: refused with the old default and with a wrong password, connected in
1.3 s with the one from the code, and the page came back on the screen. The same after `wifi reset`.
**Done 2026-12-20:** after SEC9 (below) an iPhone and an Android phone scanned the code and joined the
dashboard's Wi-Fi with it.

- **Wrong:** every dashboard starts with `MX5-Dash` / `mx5dashboard`, printed in the README.
  There is no other login. Anyone within Wi-Fi range while the ignition is on can change
  everything and upload firmware. The Network tab only shows a message about it. A `wifi.json`
  that cannot be read also falls back to this password.
- **Where:** `lib/dashcore/src/dashcore/wifi_config.h:17`, `src/net/wifi_manager.cpp`,
  README.md:28 and 127.
- **Fix, small (do this now):** refuse firmware uploads and online installs while the default
  password is in use, with a message that links to the Network tab.
- **Fix, complete:** on the first start, make a random password (10 characters, without
  look-alikes such as 0/O) with `esp_random()` and save it. Show the network name, the password
  and a Wi-Fi QR code on the screen until the first phone has connected. `wifi reset` makes a
  new one and shows it. A dashboard with a password of your own keeps it. One that still has the
  default gets a new one too, shown on the screen the same way; so does one whose `wifi.json` cannot
  be read.
- **Check:** native test for the generated password (length, characters, accepted by the Wi-Fi
  settings check); on the board: first start, scan the code with an iPhone and an Android phone.
- **Until then:** change the password on the Network tab yourself. That closes the hole today.
- **SEC8 does not replace this:** whoever is on the dashboard's own Wi-Fi needs no other password.

<a id="sec9"></a>
### SEC9 – A forgotten Wi-Fi password (P1)

**Built 2026-12-17** (step 8). Native tests for all cases under Check. On the board, with a test build
that counted a reset over USB as the power coming back: after five short starts the countdown, at its
end a new password, and an engine that starts stops it. **Done 2026-12-20 with the real power**: the
user pulled the USB cable five times, each time after the startup animation and within 10 s, and left
it in the sixth time. The screen counted down from 30 and showed a new password with its QR code. Read
over USB afterwards, without showing the password: it differs from the one before, a phone was on the
dashboard's Wi-Fi with it, the home network was joined as before with both networks on the list, the
three profiles were all there, and there was no crash report.
Asked for afterwards: the startup animation played first at that sixth start, and only then the
countdown. Now that start leaves it out (`bootscreen::play`), and the countdown comes at once. On the
board the same day, twice by the user with the USB cable: the log said "no startup animation" at the
sixth start, the user saw only a flash of about 0.1 s before the countdown (kept so, at the user's
wish), and pulling the cable at about 15 left the password as it was (compared by its SHA-256, never
shown). The next start played the animation again.

Chosen 2026-12-16: switch the power off and on five times, then leave it on.

- **Wrong:** whoever forgets the password of the dashboard's own Wi-Fi needs a laptop, a USB cable
  and `wifi reset`. The screen is built into the car, so for most people that is no way out.
- **For the user:**
  1. Ignition on, wait for the screen, ignition off. Five times, each time on for less than 10
     seconds.
  2. The sixth time leave it on. The screen says "New Wi-Fi password? Leave the ignition on" and
     counts down from 30. Ignition off cancels it.
  3. The screen shows a **new** random password with the QR code of SEC2. Never the old one, and
     never the default one.
- **Only the password changes.** The network's name, settings, profiles, pictures and the home
  network stay.
- **Why a new one:** showing the old password would let anyone who sits in the car for a minute copy
  it unnoticed. After a new one the owner's phone no longer connects, so it is noticed.
- **Safe from a distance:** count only a start after the power was really off
  (`ESP_RST_POWERON`; `src/app/safe_mode.cpp:24` tells the kinds apart already). A restart by
  software, a crash, the watchdog and a voltage dip do not count, because those could be caused
  through the network or by starting the engine.
- **Safe while driving:** the countdown stops, and nothing changes, as soon as the engine runs (rpm
  above 0). So an engine that starts badly cannot change the password by accident.
- **How:** a counter in NVS, because memory is lost without power. Add one at such a start, back to
  zero after 10 seconds. The rule goes in `lib/dashcore`, next to `crash_guard`.
- **Later, with the knob (NEW2):** holding it for 10 seconds starts the same countdown. Not the
  buttons on the board itself: they cannot be reached once it is built in.
- **Check:**
  - Native tests: five short starts; four; one longer start in between; a crash or a software
    restart in between; cancelled during the countdown; the engine running.
  - Board: the same with the USB cable, in and out five times. The old password no longer works, the
    new one does, and the profiles are still there. The user does the plugging and reads the screen.
  - Car: starting the engine normally never shows the countdown.

<a id="sec3"></a>
### SEC3 – No commands over the WebSocket, and no values without a key (P1)

- **Wrong:** `/ws` cannot check which website opens it (web-api.md says so), and it accepts
  `nav`. Any website open on a connected phone can switch pages and stop a flashing alert.
- **Where:** `src/web/server.cpp:107` (`handleWsMessage`), `web/js/pages/live.js:73`,
  `tools/mock_server.mjs:966`.
- **Fix, commands:** delete it. `POST /api/nav` does the same and is guarded; `live.js` already falls
  back to it. Remove the WebSocket branch from the page, the firmware, the mock server and
  `docs/web-api.md`, and adapt `live_connection.test.mjs` and `page_small.test.mjs`.
- **Fix, reading:** without this another website on your phone could still read the live values. At
  every start the dashboard makes a random live key and adds it to `GET /api/info`. The page sends it
  as the first message on `/ws`; until then that connection gets no values. Another website can open
  the connection, but a browser does not let it read `/api/info`, so it never has the key. After a
  restart the page asks for the new key when it connects again.
- **Check:** `npm test`; the arrows on the Live tab still work in the mock and on the board; a
  connection without a key, or with the wrong one, gets no values, also on the dashboard's own Wi-Fi.

### Smaller security items (P3)

| ID | Wrong | Where | Fix |
|---|---|---|---|
| SEC4 | **Done 2026-12-17** with step 10, with `firmware.elf` added to a release for NEW4. CI runs with the fixed version; the release job runs for the first time with the next tag. The release job has write access to the repository while it runs tests and tools from others, and installs the newest PlatformIO, whatever that is. | `.github/workflows/release.yml:14,24,49` | `persist-credentials: false` on the checkout; pin the PlatformIO version, also in `ci.yml`. |
| SEC5 | **Done 2026-12-17** with step 7. A DBC comment made for it freezes the browser tab (*ran*: 2000 spaces take 1.8 s, and it grows with the cube). | `web/js/dbc/parser.js:443` | Match `(.*)$` and use `trim()`. Test with a long line. |
| SEC6 | **Done 2026-12-17** with step 7. A damaged `.profile.json` imports without a message; Advanced then stays on "Loading the profile…" (*ran*). | `web/js/profile/mapping.js:38` | Drop channel entries without `msg` or `signal` in `normalizeMapping`. |
| SEC7 | Nothing stops another site from showing the page inside its own. | `handleStatic` in `src/web` | One header: `Content-Security-Policy: frame-ancestors 'none'`. |

## Alerts

The most important part for driving, and where the biggest functional gaps are.

<a id="al1"></a>
### AL1 – Say what is wrong, on every page (P1)

**Built 2026-12-16** with step 4, and on the board. The user chose the strip at the bottom,
as long as the alert lasts, and asked for two choices per alert: "Show on other pages too"
(`otherPages`, on by default; off: nothing shows on a page without the value, also no flash) and
"Show as long as it lasts" (`showMs`, on by default; off: gone after a number of seconds). The strip
(`AlertStripWidget`) lies above the status line. DEMO is not in it: the user wants nothing over the
values but an alert, so a layout of your own without a status line still shows invented values without
a sign of it.

`stats` on the board before and after, with no strip showing: page 1 (custom layout, 2 values, a GIF
with the cat), 40 s per scenario of the simulator. The screen keeps the same pace.

| | Before | After |
|---|---|---|
| Updates over 33 ms: `idle`, `sweep`, `alerts` | 23.5, 24.2, 19.5 % | 14.2, 19.2, 22.0 % |
| Longest update | 48, 48, 90 ms | 42, 45, 94 ms |
| GIF | 10 frames/s, none skipped | 10 frames/s |
| Internal RAM free | 105 KB | 102 KB |

The first build had the strip's sprite in internal RAM: 47 KB free instead of 105. It is in PSRAM now.
Not measured: the pace while the strip shows.

The user tried it the same day: the height and the text of the strip are right. Seven things were not,
all fixed since:

- A number that should turn black stayed red, also on a GIF: the dashboard compared the alert's colour
  with the page's, and went back to the number's own colour where they were the same. It does not look
  at the background any more (`valueColors` in `alerts.h`). A block of white behind such a number was
  built first; the user did not want it.
- The strip of that alert was black on black. Its two colours change places then (`stripColors`).
- While the screen flashed, the number of that value took the alert's colour between the flashes. An
  alert colours one thing now: the number, its background, or the screen.
- Of two alerts of one value only the strongest showed. They work together now: one lets the screen
  flash, another colours the number (`AlertState::colors`).
- "For at least 60 s" was read as "stay on for at least 60 s", while it meant "only after 60 s". The
  editor now says "Comes on after", and "Then stays at least" is a new field (`keepMs`).
- The whole screen could flash in a colour, but not keep it: the style `screen`.
- Only seen while building: the label and the unit can be lost on an alert's colour as well. They turn
  black or white then.

- **Wrong:**
  - A `flash` alert for a value that is not on the current page turns the screen red without
    saying which value.
  - After a click it becomes a coloured background of that value's tile, which is not on this
    page: the alert is still on, and nothing shows it. profile-schema.md:611 promises it stays
    visible.
  - `number` and `background` alerts on other pages never show at all.
- **Where:** `update` and `updateValues` in `src/display/layout_engine.cpp:247-299`,
  `lib/dashcore/src/dashcore/alerts.cpp`.
- **Fix:** a strip at the bottom of the screen, in the alert's colour, with the alert's text (or
  the label) and the value: `OIL PRESSURE 0.8 bar`. Only when the alerting value is not on the
  page. With more than one: the strongest style first, then the order of the value list. The
  choice belongs in `AlertEvaluator`, so it can be tested without the board.
- **How it is drawn:** as a `CanvasWidget`, the last one added to the compositor, so it lies over
  the values and under the shift lights. See-through while there is nothing to say. Nothing but the
  compositor writes to the panel while a page is shown.
- **Take along:** "DEMO" is only in the status line. A layout of your own without a status line
  shows invented values with no sign of it. Show DEMO in the same strip.
- **First ask** (noted 2026-12-16): NET1 had such a strip for the address of the page, and the user
  did not want it over the values. Let them choose how this one shows before building it.
- **Check:** native tests for the choice; the strip itself on the board. Compare `stats` before
  and after, as CLAUDE.md describes.

<a id="al2"></a>
### AL2 – An optional condition and duration (P1)

**Done 2026-12-16** with step 4. The field `if` holds `key`, `when` and `limit`, and that value is
decoded also when no page shows it. In the editor: "Only if RPM is above 500", and "Comes on after 2 s".
A condition that cannot be read is dropped with a warning and the alert works without it: rather an
alert too often than one that never comes. A condition on the RPM starts at 500, with the engine
running.

- **Wrong:** a rule has one limit. "Too lean under full throttle", an example in the original
  assignment, cannot be made. "Oil pressure below 1 bar" flashes at every ignition-on before the
  engine runs, which teaches you to ignore it.
- **Where:** `AlertRule` in `lib/dashcore/src/dashcore/screen_config.h:43`,
  `AlertEvaluator::update`, the editor in `web/js/pages/display_values.js`.
- **Fix:** two optional fields per rule: `if` (one other value, above or below a limit, for
  example `rpm > 1500`) and `forMs` (how long it must last). Missing means: as now, so saved
  settings keep working and the schema stays 1. When the other value has no data, the alert does
  not fire. One condition is enough; no and/or.
- **Check:** native tests: condition false, condition true, other value stale, shorter and longer
  than `forMs`. Page test for the editor. Document in `docs/profile-schema.md`.

<a id="al3"></a>
### AL3 – A value that is off must not show (P1)

**Done 2026-12-16** with step 3. The value is left out, as an empty place: in a fixed layout the
others get its room. The documentation said `--`, and is changed. The page marks such a value in your
own layout, and tells "off in the value list" from "not in the value list".

- **Wrong:** on a layout of your own, or with values assigned by hand, a value that is switched
  off is still shown live, but its alerts are off. The documentation says it shows `--`
  (profile-schema.md:344) and the page says it is never shown. So you can be looking at an oil
  pressure that will never warn.
- **Where:** `assignValues` and `assignCustom` in `lib/dashcore/src/dashcore/layout.cpp:91,156`.
- **Fix:** leave the slot at -1 when the value is off. Both functions, one helper.
- **Check:** two native tests; the preview on the Display tab must show the same.

### Smaller alert items (P3)

**Done 2026-12-16**, both, with step 4. The CAN tab still lists a float that is not a number, as
`--`. A bit alert that was already made on such a wide mask stays, with a warning in the editor.

| ID | Wrong | Fix |
|---|---|---|
| AL4 | NaN or infinity from a float signal counts as a good value in the value table. | Skip it in `DecodeTable::decode` and `web/js/dbc/decode.js`, with a shared test vector. |
| AL5 | A bit alert on a mask wider than 24 bits can read the wrong bit, because values are stored as float (0x02000001 becomes 0x02000000). Only Haltech `Generic_Output_States` has this now. | Let the page refuse bit alerts on such a signal. Do not change how values are stored. |

## The screen

<a id="sc1"></a>
### SC1 – A long number is cut off (P2)

**Done 2026-12-17.** On the board, with 12500 and 13100 rpm from the simulator, as numbers and in
gauges: every digit is there, and nothing is left of the longer number when it gets shorter. A
number of more than 15 characters is written shorter (`1.23e+09`).

- **Wrong:** the font size is chosen for a sample of the expected width. A value that turns out
  wider (a counter, or the wrong unit) loses its edges, so 12500 can read as 2500.
- **Where:** `makeSample` in `layout.cpp:170`; `placeDigits` and `useValueFont` in
  `src/display/widgets/value_widget.cpp:150-161`. A number and the digits in a gauge both go through
  those two.
- **Fix:** when the text is wider than its room, draw it scaled down, as the label already does. In
  `placeDigits`, so that it is right for both.
- **Take care:** `changedDigits` draws only from the first digit that differs, as long as the number
  keeps its place and width. Two long numbers can have the same width at a different size: when the
  size changes, draw the whole number again.
- **Check:** on the board, with the simulator sending a large value.

<a id="sc2"></a>
### SC2 – Choose the units, with real conversion (P2)

**Done 2026-12-17.** The card "Units" on the Display tab, and a list per value. The same examples are
tested in C++ and JavaScript (`test/fixtures/shown_units.json`). In a browser with the mock server:
the fields, the preview and the Live tab change along, and 230 °F is saved as 110 °C. On the board,
with the simulator: numbers, bars and gauges in °F, bar, psi and mph; an alert at 230 °F is off at
109 °C and on at 111 °C; the strip on another page says "Oil P 29 psi"; no number is cut off. Also
converted, not named below: the bar of the main value and the speed of "still while driving". Seen
on the way, and not changed: the label under the smallest gauges is hard to read.

Decided 2026-12-16: the dashboard is meant for use in other countries too, so the units can be set.

- **Wrong:** "Unit" is only a text. Typing `psi` at an oil pressure in kPa gives "350 psi". Nothing
  warns you.
- **The choices:**

| What | Units | Values it is for |
|---|---|---|
| Temperature | °C, °F | CLT, IAT, Oil T, EGT |
| Pressure | kPa, bar, psi | MAP, Oil P, Fuel P |
| Speed | km/h, mph | Speed |

- **Not needed for:** rpm, %, volts, degrees of ignition and gear are the same everywhere. AFR and
  lambda are two separate values already; you choose which one to show.
- **For the user:** three choices on the Display tab, for the whole dashboard. Each value can differ
  from that, because MAP in kPa next to an oil pressure in bar is common. For these values a list
  replaces the free text field. Without a choice everything stays as it is now.
- **How it stays right:** inside the dashboard everything stays in °C, kPa and km/h: decoding,
  alerts, the saved limits. Only what a person sees or types is converted: the number and the scale
  of the gauge on the screen, the Live tab, the previews, and the fields for the alert limits and the
  gauge's range. So changing a unit never changes when an alert goes off.
- **Details:**
  - Decimals follow the unit: bar gets one (MAP two), the others none. A choice of your own wins.
  - The ends of a gauge become round numbers in the new unit: 0 to 1200 kPa is 0 to 180 psi, not 174.
  - A limit typed as 230 °F must come back as 230, not 229.99.
  - The choice is a new, optional field in `display.json`. A unit text someone typed before stays just
    a text: they may have set a conversion under Advanced already, and then it would count twice. The
    page says so next to that value.
  - Other signals of the DBC keep the unit the DBC gives.
- **Where:** one small table in `lib/dashcore` (next to `units.h`) and its twin in
  `web/js/profile/units.js`, which has the factors. `web/js/pages/display_values.js:66` for the
  field. Document in `docs/profile-schema.md`.
- **Check:** the same list of examples tested in C++ and JavaScript: 100 °C is 212 °F, -40 is -40,
  100 kPa is 1 bar and 14.5 psi, 100 km/h is 62 mph. An alert at 230 °F goes off at 110 °C, also
  after switching to °C. On the board: a gauge in each unit. With SC1: no number is cut off.

### Smaller screen items (P3)

- **SC3:** an animal interrupted during a joke never jokes again (*ran*). `nextJoke` stays at
  infinity: `lib/dashcore/src/dashcore/critters.cpp:669,880` and the JavaScript twin. Set a new
  time when the joke is broken off. Change both and write the trace again.
  **Done 2026-12-17**, in both, with two longer walks in the trace: one joke broken off, and the next.
- **SC4 (*measure*):** loading a 2 MB GIF happens in the display task
  (`Backdrop::loadFile`, `src/display/backdrop.cpp:92`). Switching to such a page may freeze the
  numbers for a moment. Measure the gap with `stats`. Above 200 ms: load in pieces. The
  measurements of pull request 12 in `docs/roadmap.md` do not say how long switching takes.
  **Measured 2026-12-16:** 1.0 s to a page with a GIF (1962 KB in PSRAM), 0.1 s to one with only an
  animal. So it has to load in pieces.
  **Done 2026-12-17**, on the board, to the same page: the page is there after 0.15 to 0.19 s with its
  colour, the numbers go on (30 updates a second), and the GIF follows after 2.7 s. Any change of
  page takes 0.1 to 0.19 s. A file up to 192 KB is still read at once. Not tried: replacing the picture
  while it is being read, as that needs the page's password.
  **Tried 2026-12-20**, by the user behind the page's login on the home network, while the console
  switched between a page with a GIF of 1.3 MB (3 s) and one without (1 s), so the GIF was being read
  most of the time. The page never writes over a picture that a page uses, saved or not: an upload goes
  to a free place, so the file that is being read is never the one replaced. But **the board restarted**:
  `writeFileAtomic` wrote the upload in one call, LittleFS is closed to every other task while one
  writes, and the display task, reading its GIF, waited for longer than the watchdog's 10 s (crash
  report: "display (CPU 1)"). A page change waited as long ("Busy"): saving the page that is shown
  waited for the same write. Fixed: a large file is written in pieces of 4 KB with another task's turn
  after each, one save per file instead of one for all, and the start removes what such a broken-off
  save leaves behind in `/config` and `/bg`. Then, the same test: a GIF of 1.6 MB saved in 12.1 s and
  one of 1.3 MB in 9.9 s, no restart, the pages went on changing (one "Busy" of a second each time).
  The longest pause of the display task was 0.9 s during those uploads, and 0.23 s for a minute of the
  same changes without an upload. LittleFS looks through the whole storage for free blocks now and
  then, in one call; that is the likely cause, not measured on its own.
  **Later (asked 2026-12-20):** the GIF now comes with its page, see "A GIF with its page" in
  [roadmap.md](roadmap.md).

## Firmware, storage and Wi-Fi

<a id="fw1"></a>
### FW1 – Approve new firmware only when it shows something (P2)

**Done 2026-12-16**, with one thing more: a screen that does not start restarts nothing, so the
bootloader would have gone back only at the next ignition. The firmware now goes back by itself after
a minute, and the Update tab says what did not start. On the board: a test build without a display
task went back after 60 s; the real firmware was kept, with the simulator on the bus.

- **Wrong:** after an update the new version is final once the web server has run for 8 seconds.
  If the screen or the CAN task did not start, it is approved all the same, and the automatic way
  back is gone.
- **Where:** `src/ota/ota.cpp:110`, `src/tasks/net_task.cpp:34`.
- **Fix:** also require that `app::status.displayBeat` and `canBeat` have both beaten within the
  last second. They exist already.
- **Take care:** it must still approve without a car connected. The CAN task beats then too, but
  check it; otherwise every update on the bench is undone.
- **Check:** native test for the rule; on the board, a test build in which the display task stops
  must fall back to the old version.

<a id="st1"></a>
### ST1 – Saving files (P2)

**Done 2026-12-16.** On the board, with test files: on a full storage (30 and 200 KB that did not fit)
the save is refused and the old file is still there. Two tasks saving the same file at once showed a
third gap: LittleFS does not replace a file while another task has it open, so 3 of 120 saves were
lost. A save now waits up to a second for that; after it 400 of 400 went well. The last resort, which
deleted the old file first, is gone.

`writeFileAtomic` in `src/storage/fs_util.cpp:43` is sound in its design, with two gaps:

- **A full storage:** LittleFS may only report the error when the file is closed, and
  `close()` is not checked. A short file could then replace a good one. Fix: compare the size of
  the temporary file with `len` before renaming.
- **Two at once:** the web task and the network task both save the configuration to the same
  `.tmp`. If one renames it away, the other's rename fails and the last resort then *deletes* the
  good file. Fix: one `app::Lock` around the function, and delete the old file only when the
  temporary file is still there.
- **Check:** on the board: fill the storage, save settings, restart, the old settings are there.

<a id="net1"></a>
### NET1 – Reach the page through a phone's hotspot (P1)

- **Wrong:** with the dashboard on the hotspot of a phone, that phone cannot open the page. On the
  home network it works. The web server treats both the same, so the cause is before that: the
  dashboard does not join, or it does and you cannot find it.
- **What the code shows:**
  1. **The address is hidden.** A hotspot gives the dashboard an address you do not know. It is only
     on the Network tab (through the dashboard's own Wi-Fi, where a phone that gives a hotspot
     usually cannot be) and on the serial console. The screen never shows it. `mx5dash.local` often
     does not work on Android with mobile data on.
  2. **It may never join.** The ESP32-S3 has 2.4 GHz only. An iPhone 12 or newer uses 5 GHz unless
     "Maximize Compatibility" is on; many Android phones have the same choice.
  3. **It tries too seldom.** After a few failures it waits 2 minutes (`retryDelayMs` in
     `src/net/wifi_manager.cpp`). An iPhone shows its hotspot to new devices only for a short time,
     so they can keep missing each other.
  4. **The name must be exactly right.** The phone that gives the hotspot cannot search for it on the
     Network tab, so you type the name. An iPhone's name often has a curved apostrophe (’), not the
     straight one (').
- **Found 2026-12-16 (part 1 of the test, on the board):** cause 1, the address was hidden. The board
  was on the hotspot of an iPhone (2.4 GHz, channel 6), with "Maximize Compatibility" on as it always
  was. The page opened on that same phone, at the address and at `http://mx5dash.local/`, and from a
  computer on the hotspot. So 2 and 4 are ruled out here. 3 is not: the board had already joined when
  this was measured. Part 2, step 2 measures it.
- **First find out which one it is:** Claude does this with the board, before changing any code. See
  [the test](#net1-test) below.
- **Fix:**
  - Show the network's name and `http://<address>/` on the screen for 30 seconds after joining, or
    why it failed. Use the strip of AL1; make it here when this comes first.
  - Try again every 20 seconds while no phone is on the dashboard's own Wi-Fi; leave the radio alone
    while one is (this also settles WF1).
  - On the Network tab, next to the name: 2.4 GHz only, the iPhone setting, keep the hotspot screen
    open until it has joined, and copy the name exactly.
- **Changed 2026-12-16, after trying it:** no strip on the screen. It lay over the start animation
  and the values. The address is on the Network tab, and `http://mx5dash.local/` works on an iPhone.
- **Check:** part 2 of the test below.

<a id="net1-test"></a>
#### The hotspot test, done by Claude with the real board

Asked for 2026-12-16. This is part of NET1, not an extra: NET1 is finished only when part 2 has been
done on the board. When the board or the hotspot is not there, stop and ask; never guess the cause,
and never report this as tested from the mock server.

**The user prepares:**

1. The board is connected to the computer with USB.
2. The phone's hotspot is on. For part 1 with the settings it had when it did not work, or the cause
   disappears before it is found. For part 2 at 2.4 GHz (iPhone: "Maximize Compatibility" on).
3. The board is set to the hotspot. If it is not yet: the user types the name and password on the
   Network tab, through the dashboard's own Wi-Fi.
4. The computer is on the same hotspot for the parts that say so.
5. The user is there to look at the screen and to open the page on the phone. Claude can do neither.

**Passwords:** Claude does not need the hotspot's password. The board saves it and the user types it.
Never put a password, or the name of the hotspot, in this plan, the code, a commit, a pull request
or a test log. Note that `wifi` on the serial console prints the password of the dashboard's own
Wi-Fi: leave the line that starts with "Access point:" out of everything you show or save.

**Part 1 – find the cause (no code changes).** Read the serial console (`Console` in
`tools/bench.py` knows how) and send `wifi`:

| `Network:` says | Then | Cause |
|---|---|---|
| `connected` and an address | Ask for `http://<address>/api/info` from the computer, and let the user open `http://<address>/` on the phone. Both work: | 1: the address was hidden |
| the same | The computer gets an answer, the phone does not: | The phone blocks it. Not in the list above: write down the phone and its version, try with mobile data off, and discuss before building anything |
| the same | Neither gets an answer: | Not in the list either: look at the dashboard's side first |
| `Network not found` | Send `wifi scan` a few times, with the hotspot screen open on the phone. Never in the list: | 2: wrong band |
| the same | Only in the list while that screen is open: | 3: too few tries |
| the same | Always in the list: compare the name letter by letter | 4: the name |
| `refused the login` | The user types the password again | Wrong password |

Write the cause under "What the code shows", and leave out of the fix what turns out not to be
needed. The address on the screen stays in any case: without it nobody can find the page.

**Part 2 – after building NET1 and SEC8.** Ask before flashing. Then, with the board on the hotspot:

1. Restart the board: it joins by itself, and the user reads the right address on the screen.
2. Hotspot off and on again: it joins within about 30 seconds. Note the real time.
3. From the computer, without a key: the page files load, `/api/info` gives `401`, and `/ws` sends
   no values.
4. A wrong password five times: refused for a minute, while the page on the dashboard's own Wi-Fi
   keeps working.
5. The user logs in on the phone: live values, changing a setting, and still logged in after closing
   the browser.
6. Look for an update on the phone.
7. The same steps 3 to 5 on the home network, which works today and must keep working. Do this one
   after the required stop between steps 2 and 3 of [the order of work](#order-of-work).

**Done 2026-12-16, on the board:**

- 1: joined by itself 3 seconds after the start; the user read the right address on the screen.
- 2: joined 20 to 30 seconds after the hotspot was on again (seen by the user). The board itself needed
  2 seconds once it tried.
- 3: the page files load, `/api/info` and all other requests give `401`, `/ws` sends nothing.
- 4: the sixth wrong password was refused for a minute. Not yet looked at: the page on the
  dashboard's own Wi-Fi at that moment; that goes with the home network.
- 5: still logged in after closing the browser; another browser logs in itself. Another network was
  chosen from the phone, and the board was on it 2 seconds later.
- 6: the board looked for an update over the hotspot and found none. Not yet seen on the phone.

- 7, the home network, with the firmware after that (no strip, the keyboard): from a computer without
  a key the same answers as under 3 and 4, also for the new `/api/wifi/join`; a minute later a login
  is judged again. With two networks on the list the board joins 8 seconds after the start, as it
  searches first. The screen keeps its 33 ms. Still to be seen by the user: everything after logging
  in, on the phone.

For step 5 the user chooses the page's password and types it. A script that needs the key gets it
from an environment variable the user sets, not from the command line or a file.

Report for each step: done on the board or not, and what was seen.

<a id="net2"></a>
### NET2 – Remember more than one network (P2)

- **Wrong:** there is room for one network, so choosing the hotspot forgets the home network. Using
  both means typing the password again each time.
- **Where:** `WifiConfig` in `lib/dashcore/src/dashcore/wifi_config.h`, `src/net/wifi_manager.cpp`,
  `web/js/pages/network.js`.
- **Fix:** a list of at most three. Search, then join the strongest one that is on the list. A file
  with the old single `sta` is read as a list of one. The switch and password of SEC8 count for the
  whole list.
- **Check:** native tests for reading the old file and for the choice; on the board: drive off from
  the home network with the hotspot on.

### Smaller firmware items (P3)

| ID | Wrong | Fix |
|---|---|---|
| WF1 (*measure*) | With a home network that is out of range, as in a car, the dashboard tries again every 2 minutes. Each try scans other channels and may interrupt the phone. | NET1 solves this: no tries while a phone is connected. |
| ST2 | **Done 2026-12-17**, also for a list that is missing or has no profiles in it: with those every profile would have been cleared away as unknown at one of the next starts. Tried on the board: cut off, empty and gone. An unreadable `/profiles/index.json` makes the Profiles tab unusable, with no repair from the page. | Build the index again from the folders in `/profiles`. Unlikely; NEW1 covers most of it. |
| FW2 | **Done 2026-12-17** with step 8. `buzzerPin` is stored and printed, and nothing uses it. The decision was: no buzzer. | Delete it (`src/config/device_config.*`). That frees GPIO16. |

## Web page

All without new packages. Each has room for one test in `test/js`.

<a id="web1"></a>
### WEB1 – A corrected unit loses its conversion (P1)

**Done 2026-12-16** with step 3. The same went wrong when a new version of the DBC gave the signal
another unit; that is right now too. A profile that was saved without its conversion stays as it was
saved: open the channel under Advanced, and press "Convert from °F to °C" or choose the signal again.

- **Wrong:** you correct a signal's unit from nothing to °F and the page converts it. Then "Map
  all channels again", "Choose automatically" or choosing the signal again drops the conversion,
  while the correction stays. 194 °F is then shown as 194 °C, and the alerts use that number.
- **Where:** `setChannel` in `web/js/profile/mapping.js:124` uses the unit from the DBC.
- **Fix:** use the corrected unit there, from `effectiveSignal()`. Then every caller is right.
- **Check:** one test with a corrected unit, for all three actions.

### Other bugs on the page (P2)

| ID | Wrong | Where | Fix |
|---|---|---|---|
| WEB2 | **Done 2026-12-17** with step 7. The card is drawn again for every bit of upload progress. Of a 6.5 s upload, 5.7 s was drawing. | `pages/picture_upload.js:140` | Only change the button's text. |
| WEB3 | **Done 2026-12-17** with step 7. A noisy GIF takes about 1 GB while converting; a phone may close the page. | `model/boot_anim.js:38`, `model/startup_upload.js:199` | Stop encoding once the result is over the limit. Tried on a copy: 510 MB, and faster. |
| WEB4 | **Done 2026-12-16** with step 1. Network tab: the keyboard closes within 3 s after tapping a field, because the form is drawn again. | `pages/network.js:43,220` | Set `editing` as soon as a field gets the focus. |
| WEB5 | **Done 2026-12-17** with step 7. Update tab: "What is new" closes by itself within 5 s. | `pages/update.js:136` | Remember that it is open. |
| WEB6 | **Done 2026-12-17** with step 7. After an update that worked, the page can say "Not installed: the download stopped." | `pages/update.js:199` | When the version is the one we asked for, it is installed. |
| WEB7 | **Done 2026-12-17** with step 7. Live tab: after one failed request it stays empty, also when the connection is back. | `pages/live.js:198` | Ask again, with a pause, while there is no catalog. |
| WEB8 | **Done 2026-12-17** with step 7. A change made during "Saving…" is lost. And when reading back fails after a good save, the page says "Not saved". | `pages/display.js:187`, `pages/profile_advanced.js:542` | Lock the form while saving; report the two steps apart. |
| WEB9 | **Done 2026-12-17** with step 7. "New profile" throws away unsaved changes in Advanced without asking. | `pages/profiles.js:152,264` | Call `askToDiscard`, as "New version" does. |
| WEB10 | **Done 2026-12-17** with step 7. A request or WebSocket that stalls halfway hangs for good; the page looks alive but is not. | `api.js:49`, `live.js:112` | Keep the timer until the body is read; also replace a socket that stays in "connecting". |
| WEB11 | **Done 2026-12-17** with step 7. One CAN FD message makes the page refuse the whole DBC. | `dbc/parser.js:224` | Skip that signal with a warning. |
| WEB12 | **Done 2026-12-16** with step 3. **One test fails here:** `page_update.test.mjs:266`. It shows a real bug: "The dashboard did not come back. Reconnect…" is replaced by a vaguer message within 5 s. | `pages/update.js:74` | Keep the first message until the dashboard answers. |

### Small (P3)

All three done 2026-12-17 with step 7.

- WEB13: CAN tab: a mouse click is sometimes lost, because the list is built again 3 times a
  second (`pages/can.js:109`). Keep the rows and change the text.
- WEB14: the small buttons in the corrections are 28 px high (`css/app.css:362`); 40 px is easier
  in a car.
- WEB15: remove `aria-live` from `<main>` (`index.html:27`); a screen reader now reads every
  changing value.

## New features

<a id="new1"></a>
### NEW1 – Backup and restore (P1)

**Done 2026-12-16** with step 5, as described below. The file format is in
[profile-schema.md](profile-schema.md#backup-file). Putting a backup back also sets the brightness and
the rotation, and leaves a profile that is not in the backup alone. When the connection drops
halfway, the page says where it stopped, and the same file finishes it.

In the original assignment, and the only part of it that is really missing. A broken board or a
formatted storage now costs you every layout, alert and profile.

- **What:** on the Update tab "Save a backup" and "Put a backup back". One JSON file with the
  screen settings, the device settings and all profiles.
- **How:** in the page only, with the API that exists. The export of one profile is there already;
  this repeats it. Restoring sends everything through the normal checks of the dashboard.
- **Not in it:** Wi-Fi passwords. The dashboard never gives those away, and that must stay so.
  Pictures and GIFs: the page says they are not included.
- **Check:** page test: back up, change, restore, the same settings again; a damaged file is
  refused before anything has changed.

<a id="new2"></a>
### NEW2 – A knob in the car (later)

Decided 2026-12-16: not part of carrying out this plan. The part is ordered only when everything
else works in the car.

On the roadmap under "Later". Without it only a phone can change pages or stop a flashing screen,
and you do not want to take a phone while driving. `input::postFromIsr` is ready for it. A rotary
encoder with push needs 3 pins; free are GPIO 1, 2, 5 and 6. Needs a hardware choice from you
first. Until then, AL2 does the most against needless flashing.

<a id="new3"></a>
### NEW3 – Back to the previous version (P2)

**Done 2026-12-16**, in the card "Install a file", with the same two questions as an install. Reading
the version in the other slot was checked on the board (0.9 s, once after each start). Pressing the
button there was not: that needs the page's password.

**On the board 2026-12-20**, by the user, behind the page's login on the home network: back to the
other firmware and back again, each time kept 12 s after the restart. The second time a
blue message was hidden behind the toast "The dashboard runs …", which led to one progress card for
a file, a release and this button (`pages/firmware_progress.js`; page tests and the mock server in a
browser). On the board the same day, by the user: a file installed, back, and back again, the card
through every step to "Done" each time, and nothing over the result. Each firmware was kept 12 s
after the restart.

The old firmware is still in the other half of the memory, but nothing lets you choose it. A
button on the Update tab, with the version number, that checks the image and restarts into it.
Small; goes well with FW1.

<a id="new4"></a>
### NEW4 – Crash report as plain text (P2)

**Done 2026-12-17.** On the board, with a test build that crashes in nine ways (a wrong address read
and written, `assert`, `ESP_ERROR_CHECK`, a division by zero, an exception of C++, interrupts off, a
jump to nowhere, an endless recursion) and `test hang display`: the report names the right task and
reason, and the place is the right line. Also for a firmware in the other slot, as after an update
that failed: its own version, not that of the one that runs. After each start the partition is blank
but for ESP-IDF's empty header. The endless recursion leaves no copy of the memory behind: the report
then says "unknown". Everything in those reports was read through; there is nothing private in them.
The card on the Update tab: page tests, and looked at in a browser with the mock server (`--safe`).
On 2026-12-20 on the board, behind the page's login on the home network: `test crash`, the dashboard
started again 5 s later, and the user downloaded the report on the Update tab and read it through:
no password in it, nothing private. Delete removed it.

Asked for 2026-12-16: a report you can download from the dashboard, read without other files, and
that cannot hold a password. Less detail is accepted for that.

- **Now:** after a crash the Arduino libraries write a core dump, a copy of part of the memory, to
  its own partition of 64 KB (`partitions/dash_16mb.csv:12`). Nothing reads it, and nothing clears
  it. A password can be in it.
- **What will happen:** at the first start after a crash the firmware takes the few facts below out
  of the core dump, saves them as a small text, and **erases the core dump**. The page never offers
  the core dump itself, and no API call gives it.
- **In the report, and nothing else:**
  - the version that crashed, and the version that runs now;
  - the kind of restart, and how many crashes in a row (`src/app/safe_mode.cpp` knows both);
  - the name of the task, such as `display`;
  - the reason in words. For a failed check in the code that includes the file and the line;
  - the list of places in the program that led to the crash, as addresses. Only addresses that lie
    in the program itself; anything else is left out, because a damaged list can hold other data.
- **Never in it:** register values, stack or memory contents, settings, network names, log lines.
- **On the Update tab**, only when there is a report: the text itself, and the buttons "Download"
  (`crash-<version>.txt`) and "Delete". The same text with a console command. Only the last crash is
  kept.
- **The addresses:** for you they are just numbers. Claude turns them into file names and lines with
  the `firmware.elf` of that version. You do not have to download or keep it: `release.yml` adds it
  to each GitHub release (it comes from public code and holds no secrets), and Claude gets it there.
  Without it the report is still useful, only less exact.
- **How:**
  - `esp_core_dump_get_summary` and `esp_core_dump_get_panic_reason` to read, then
    `esp_core_dump_image_erase`. Erase also when reading fails.
  - The text is made in `lib/dashcore`, from a struct that has only the fields above. So a later
    change cannot let something else slip in unnoticed.
  - The version must be the one that *crashed*: after a failed update that is not the one that runs
    now. Compare the fingerprint in the core dump with the two firmware slots. No match: "unknown".
- **What you give up:** the values of variables, and what the other tasks were doing. A dashboard
  that hangs is therefore harder to explain than one that crashes. If that happens, a full core dump
  can still be read over USB with a special test build.
- **Check:**
  - Native tests: the text for a normal crash, a failed check, an address outside the program (left
    out), and an unknown version.
  - Board, with a test build that crashes on purpose: the report names the right task, reason and
    version; after that start the partition is empty; and the report does not contain the Wi-Fi
    passwords or network names. The user types those passwords beforehand, Claude searches without
    showing them.
  - Page test: no report, a report, deleted.

Do this before the long test in the car; that is when you need it.

<a id="new5"></a>
### NEW5 – Highest and lowest value (P3)

Per value the peak since the start, as a small number or a mark on the gauge, cleared with a click.
Handy on track. After AL1 and AL2, because it uses the same room on the screen.

**Done 2026-12-17.** Chosen per value on the Display tab ("Also show": the highest, or the lowest while
the engine runs). A number has it behind its label, a gauge has a mark on its scale: under a small
gauge another number cannot be read. On the board, with a test build: both kinds, the five designs, a
page drawn piece by piece against the same page drawn at once (no pixel differs), and a click that
first takes a flashing alert away and only then starts the peaks again. The screen keeps its 30
updates a second; a click on a gauge as large as the screen costs one update of 65 to 100 ms. The
settings and the preview: page tests, and looked at in a browser with the mock server.

**Found with it, and solved:** a gauge without digits did not show its unit, and its label stood aside
for it. Seen on the board before and after.

<a id="lic1"></a>
### LIC1 – MIT licence (last step)

Asked for 2026-12-16: everyone may use this as they like, without consequences for the maker. The
MIT licence does that: use, change, share and sell are allowed, the only condition is that the notice
stays with it, and it comes without any warranty. `lib/dashcore` and `lib/twai_diag` say MIT already;
the repository itself has no licence file, and without one nobody may use it.

- **Add:** `LICENSE` with the standard MIT text, unchanged; `"license": "MIT"` in `package.json`; a
  short "License" section in the README.
- **Ask the user which name goes in it.** It is public: a real name or the GitHub name. **Answered
  2026-12-17:** Hyla15, the GitHub name.
- **Only for your own work.** The licence cannot give away what others made. Sort this out first:
  - **Done 2026-12-17:** `test/fixtures/emu_black.dbc` comes from a forum, without a licence. Remove it. The tests that use
    it (`automap`, `emu_dbc`, `sim_ecus`) get a small piece written for the test, or use
    `ECUMaster_EMU_Black_CAN_stream.dbc`. `tools/mock_server.mjs:137` names it too.
  - `ME1_4.dbc` (also in `profiles/me442`, so in every firmware): nothing says where it comes from or
    whether it may be shared. Ask the user. Without permission: write an own one from the
    documentation, as was done for the EMU and Haltech. **Answered 2026-12-17:** anyone can download it
    from the website of Motorsport Electronics; it stays, named as theirs in `docs/THIRD-PARTY.md`.
  - The EMU and Haltech files were written for this project from public descriptions: fine.
- **Done 2026-12-17.** **Parts of others in the firmware:** a file `THIRD-PARTY.md` (in `docs/`) with their names and licences:
  LovyanGFX, ArduinoJson, the Arduino core for the ESP32 and ESP-IDF, and the fonts that are used.
  Look each one up in the version that is built in; do not write them from memory.
- **Done 2026-12-17.** **In the README, next to the licence:** this is an extra display, not a replacement for the car's
  own instruments and warnings.
- **Know this:** removing a file does not remove it from the git history. What is published under MIT
  stays under MIT; a later version may get another licence, this one keeps it.
- **Done 2026-12-17, after the user's answers:** `LICENSE` (the standard text, "Copyright (c) 2026
  Hyla15"), the line in `package.json` and the sentence about it in the README's "License" section.
- **Found on the way:** the Sport and Vintage gauges use FreeSans and FreeSerif. The library gives those bitmaps out under
  Adafruit's BSD licence, but GNU FreeFont, which they were made from, is GPL with an exception for documents
  only. To be rid of the question: draw the gauges' numbers with DejaVu, as everything else does; that
  changes how those designs look. **The user's choice, 2026-12-17:** they stay as they are.
- **Check:** `npm test` and `pio test -e native` pass without the removed file (done); GitHub shows
  "MIT license" on the repository's page. GitHub reads that from `main`: look once this branch is
  merged.

### Deliberately not

- **OBD or asking the ECU for values:** needs transmitting on the CAN bus.
- **Buzzer, touch:** decided against earlier.
- **A large refactor, a framework or a build step for the page:** the split works, and the tests
  cover it.
- **A login on the dashboard's own Wi-Fi:** the Wi-Fi password is the lock there. SEC1 and SEC2 make
  it a good one. Only other networks ask for a password (SEC8).
- **Logging to a file, dimming by itself:** only if you miss it.

## Fine as it is

- CAN: receiving, bitrate detection, listen-only start, recovery after bus-off, the no-transmit
  test.
- The decoder, the value table, ageing of values (`--`), the built-in profiles and their tables.
- Layouts, gauges, shift lights, startup screen. How the screen is put together and the display
  driver are new since pull request 12: measured on the board there (`docs/roadmap.md`), but only
  read for the items in this plan, not reviewed as a whole.
- Watchdog, safe mode after three crashes, the journal for saving a profile.
- Online update: HTTPS with certificate check, size, SHA-256, chip and hardware check, resuming a
  download.
- Web security: content type check, file names and paths, upload sizes, passwords never returned.
  Nothing from a file, the network or a DBC is put into the page as HTML.
- The layout editor, automatic mapping, GIF reading, the mock server and the simulator.
- The documentation. It matches the code, except for AL1, AL3 and the `nav` over the WebSocket.

## Order of work

Each package can be done on its own, except where noted. All of them go on one branch.

**Where it stands (2026-12-20):** steps 0 to 11 are built, pushed on the branch `improvement-plan`
and on the board, and so are SC3 and ST2. Step 13 is done too, with the user's answers about the
licence, and step 12 on 2026-12-20, with SEC9 on the real power and the QR code on an iPhone and an
Android phone. There is no pull request yet. What is left, all of it for the user or with the user:

- **LIC1:** only the look at GitHub's repository page once the branch is merged ("MIT license").
- **Only with a tag or the car:** the release workflow, which only runs for a tag, and the test in
  the car. What needed the board, a phone or the page's password was done on 2026-12-20: the crash
  report (NEW4), "Go back to …" with one progress card for every update, replacing a picture while
  one is read (SC4: it restarted the board, fixed), power loss during uploads, updates and a profile
  save, and an unplugged CAN wire.

The board at the end of 2026-12-20: the firmware of `a963fc9`, the user's own settings and profiles,
the simulator on the bench.
- **After that, only when the user asks:** a pull request to `main`, a tag, and the knob (NEW2).

The board at the end of 2026-12-17: the firmware of `9f94a72` (the commits after it change no
firmware), the user's own settings and profiles, page 2. Twenty-five minutes with the simulator's
`alerts` and a page change every 20 s: no crash, no CAN error, the least free memory the same at
the end as at the start, the longest update 205 ms at a page change with a GIF. The dashboard has
had its own Wi-Fi password since step 8: the screen shows it with a QR code only while the engine
does not run, so stop the simulator (`stop` on its console) or type `wifi` on the dashboard's
serial console. The simulator (COM5) sends `alerts`.

For whoever goes on, also on another computer: check out `improvement-plan` and make no new branch;
the rules below still hold (no pull request, merge, force-push or tag without asking).

**When the user says "carry out the plan"**, without more:

- Start with step 0, then one package at a time, in this order. After each package: run the tests,
  say what was tested where, and ask before starting the next.
- **One branch for the whole plan**, made from the newest `main`. Never commit on `main` itself.
- **Commit and push after every step**, once its tests pass. The user has approved pushing this
  branch; no need to ask each time. Within a large step, also commit after every item (SEC1, SEC3,
  ...).
- **Before each push**, check that no password or network name is in it: the repository is public,
  and what has been pushed stays findable.
- **After each push**, look at CI: it runs both test suites and builds the firmware for every push.
  Fix a failure before starting the next step.
- The plan itself is committed along, with the result of each step in it.
- **Not without asking:** a pull request, a merge, a force-push, or a tag (a tag publishes a release
  to the dashboards).
- **Which network:** the board and the laptop are on the user's hotspot for steps 0, 1 and 2, and on
  the home network from step 3. There is a required stop between 2 and 3, see below.
- Come to the user yourself, and wait, when: the board or the hotspot is needed and not there;
  something has to be read from the screen or done on the phone; firmware is about to be flashed; a
  password has to be typed; the plan leaves a choice open (the name and the DBC files in LIC1).
- Before step 0, ask whether the board is on USB and on the hotspot. The user prepares that.
- Work in a clone of the repository, not in a downloaded copy without git. Building and flashing need
  PlatformIO and gcc; say so at the start when they are missing.

0. **Find the hotspot's cause:** part 1 of [the hotspot test](#net1-test). Before any new firmware:
   after SEC8 the dashboard asks for a key on the hotspot, and this measurement no longer works.
   **Done 2026-12-16**, result under [NET1](#net1).
1. **Close the doors:** SEC8, SEC1 and SEC3 together, because they change the same check; with SEC7
   and the small version of SEC2. **Built 2026-12-16.** On the board, on the hotspot: with
   the switch off and on, nothing is answered and no live values are sent without logging in; the
   user logged in on the phone. On the home network: the same, see point 7 of
   [the test](#net1-test).
2. **Hotspot:** NET1 with part 2 of the test, then NET2. Needs the board on USB and the user's
   hotspot. **Built 2026-12-16**, both together, as they share the rules for joining
   (`lib/dashcore/src/dashcore/wifi_join.h`); with it WF1. Part 2 of the test was done on the board,
   results under [the test](#net1-test).

   **STOP – required.** When step 2 is done and pushed, tell the user: "Put the laptop and the
   board back on the home network, and tell me when that is done." Then **wait for the answer**. Do
   not start step 3, not even the parts that need no board, and do not take an earlier "go on" as the
   answer. After it, check with `wifi` on the serial console that the board really is on the other
   network. Then first do the tests of steps 1 and 2 that belong to the home network: no values and
   no changes without logging in, and everything works after it. Only when those pass: step 3.

3. **Wrong numbers:** WEB1, AL3, WEB12. After this all tests pass again. **Built 2026-12-16.** Both
   test suites pass, also with Node 24, and the firmware builds. WEB1 and AL3 were also looked at in
   a browser with the mock server. On the board with the simulator: it starts, receives all 9
   messages without a bus error, keeps the screen's pace, and is still closed on the home network
   without a key. Still to be seen there by the user: a value that is switched off goes from a page
   of your own, and from one with values chosen by hand.
4. **Alerts:** AL2, then AL1. AL4 and AL5 with them. **AL2, AL4 and AL5 built 2026-12-16**: both test
   suites pass, the firmware builds, and the editor was looked at in a browser with the mock server.
   AL1 built the same day, after the user's choice. On the board: the screen keeps its pace, and the
   new page is served. The user saw the strip there and asked for more (see AL1): that is on
   the board as well.
5. **Backup:** NEW1. Before anything that touches storage. **Built 2026-12-16.** Page tests against the
   mock server: back up, change everything, put it back, and every file is the same again; a damaged
   file changes nothing. Looked at in a browser with the mock server.
6. **Safe updates and storage:** FW1, ST1, NEW3. **Built 2026-12-16**, results with each item.
   On the board.
7. **Web page:** WEB2 to WEB11, SEC5, SEC6. **Built 2026-12-17**, with WEB13 to WEB15. Every item has
   a test that fails on the page from before it. Looked at in a browser with the mock server: the CAN
   list, saving on the Display tab, the Update tab. A DBC with CAN FD messages keeps what fits in 8
   bytes; the rest is named in the notes. A damaged profile file says how much of it was left out.
8. **Wi-Fi password per dashboard:** the complete SEC2, with the QR code, and SEC9. **Built
   2026-12-17**, results with each item; FW2 went along.
9. **Screen:** SC1, SC2. **Built 2026-12-17**, results with each item. On the board.
10. **Before the long test in the car:** NEW4, SEC4, and fix SC4 (measured: 1.0 s). **Built
    2026-12-17**, results with each item. On the board.
11. **Peak values:** NEW5. Clearing them goes with the middle button on the Live tab; the knob can do
    the same later. **Built 2026-12-17**, results with the item. On the board.
12. **Last check on the hotspot**, with the final firmware. Ask the user to turn on the hotspot and
    wait for the answer.
    - The board joins by itself and shows the right address.
    - Without logging in: no values, no changes. After it: live values, saving a setting, looking for
      an update.
    - Turn the hotspot off: the board goes back to the home network by itself (NET2), and the page
      works there too.

    **Done 2026-12-20**, on the board with the firmware of `9f94a72` (the commits after it change no
    firmware), the hotspot of an iPhone at 2.4 GHz and the home network both on the list:
    - After a restart the board saw the hotspot as the strongest network and was on it 8.7 s after
      the start, and the page opened on the phone at the address the console showed.
    - On the iPhone, in a private tab (so no login from before counted): the login and no values; after
      logging in live values (demo on), the refresh speed saved and put back, and the update check
      reached GitHub over the hotspot.
    - The hotspot off: 11 s after the board noticed it was gone, it was on the home network again. There,
      without a key, all 26 API routes tried (reading and changing) answer `401`, under the address and
      under `mx5dash.local`, and `/ws` sends nothing, also with a wrong key. With the login the page
      worked, and a backup was saved from it.
    - Seen before the test, and not a fault: a browser on the home network opened the page at
      `http://mx5dash.local/` without asking, and asked at the address. A browser keeps the key per
      address, and this one had logged in at that name before; a browser that never did gets the login
      there too. The user chose to keep it so (roadmap.md, "Locks on the web page").

13. **Licence:** LIC1. The last step. **Done 2026-12-17**, with the user's answers (see the item). After
    the merge: GitHub shows "MIT license" on the repository's page.

The plan is done after step 13. Then the user tests it in the car. **Only after that, and only when
the user asks:** the knob (NEW2). Do not start on it, and do not add code for it in advance.

SC3 and ST2 had no place of their own: done 2026-12-17, after step 11.

Still open from the other documents, and only possible with the board, a phone or the car: the
page on iOS and Android, power loss during an update and while saving a profile, alerts on the
real screen, an unplugged CAN wire, and the real message rates of the ME442.

**Power loss, 2026-12-20**, on the board: the user pulled its USB cable and put it back.
- While a large GIF was being saved (the page at "Uploading… 100 %"): the page's background
  stayed the old one, and the start removed the temporary file of the save (0 bytes: LittleFS does
  not count what was never closed). The page waited for an answer for its ten minutes, until it was
  reloaded. So an upload now gives up 3 minutes after it was sent, with a message to look whether
  the change is there. The second time Chrome found the connection dead after about 45 s and sent
  the picture again by itself, and it was saved; the page said "Uploaded".
- Halfway through sending a firmware file: the board started the firmware it had, as if nothing
  happened.
- While new firmware was being tried out: the board went back to the one before by itself ("did not
  start; back on …"), and the Update tab said so in red.
- While a profile was saved from a DBC of 35 KB: the start removed the half profile ("upload or
  delete that did not finish"), the other profiles were all there and the active one unchanged. The
  page then said that a file of it had not arrived, and to try again: the dashboard does not finish
  a profile whose files did not all arrive.

**An unplugged CAN wire, 2026-12-20**, with the simulator (ME442, `drive`): see `docs/simulator.md`,
"Bench results". Both boards were back by themselves within 2 s, and the screen showed `--` meanwhile.

## What this is based on

- `main` at c5c8aa1, the merge of pull request 12. Every file and line number in this plan was
  compared with it.
- `npm test` on Windows with Node 26: 347 of 348 pass, also on that `main`; the one that fails is
  WEB12.
- The native tests and the firmware build were **not** run: this computer has no gcc and no
  PlatformIO. Nothing was tested on the board or with a real phone.
- The plan was written in a downloaded copy without git. Do the work in a clone of the repository: the
  version number comes from the git tags, and CI runs on every push.
