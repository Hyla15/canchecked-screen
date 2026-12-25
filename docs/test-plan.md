# Test plan: alarms and bus safety

What still has to be tried on the board, a phone and in the car after the six safety points of
2026-12-22 (pull request 19; why they are as they are: [roadmap.md](roadmap.md#alarms-you-can-trust-and-a-quiet-bus-asked-2026-12-22)).
The unit tests, the mock server in a browser and CI cover the logic. What is ticked passed on the bench on
2026-12-22, with branch `safer-home-login` on the board; the screen was read back over USB with a temporary
build (results: [simulator.md](simulator.md#bench-results)). What is open needs a hand on the wires, a phone, a
real browser or the car.

Tick what passes (`[x]`, or ☑ in the tables). When something is wrong, write down the step, the log around it (`stats` and
`errors` too) and what the screen showed. Do parts 1 to 7 on the bench before part 9 in the car.

## 1. Preparation

- [ ] **Backup:** Update tab, "Save a backup". It has no pictures and no Wi-Fi passwords: keep the
      pictures you want to have again.
- [ ] **Wiring:** dashboard and simulator on the bench as in [simulator.md](simulator.md), about 60 Ω
      between CANH and CANL without power. Both on USB: `pio device list` shows the ports.
- [ ] **Flash the dashboard** from the newest `main`. Never `uploadfs`: that erases your settings. The
      simulator needs no new firmware.

      ```
      pio run -e dash -t upload --upload-port <dashboard port>
      pio device monitor -e dash --port <dashboard port>
      ```

- [ ] **First start:** `reboot` in the console. The boot report says "LittleFS: mounted"; your pages,
      profile, pictures and Wi-Fi are all there. "no ID from the controller: taken for a CO5300" in the
      log is normal on a board with that panel.
- [ ] **Simulator** (second console): `ecu me442`, `scenario drive`, `skip none`, `noise off`, `ack on`,
      `start`, and `bitrate` as in your profile. The Live tab shows moving values.
- [ ] **An alert to test with:** Display tab, Oil P: too low, flashing screen, only if the RPM is above
      500. Below it "Alarm when a signal is lost" is on by itself. Show a page **without** Oil P.

## 2. A signal that is lost

ID 772 (0x304) carries Oil P, Oil T, CLT and the battery; 768 (0x300) carries RPM, TPS, MAP and IAT. With
alerts on several of these the strip can name another one of them. Let the RPM run for 5 seconds
first: before that the dashboard does not count the engine as running.

| ✓ | Do | Expect |
|---|---|---|
| ☑ | Simulator: `skip 772` | Within a second the screen flashes and the strip says "Oil P signal lost", also on the page without Oil P |
| ☑ | A click (knob, double tap or Live tab) | The flashing stops, the strip stays |
| ☑ | `skip none` | Gone after about a second |
| ☑ | `skip 768` | "RPM signal lost", for 30 s at most |
| ☐ | `skip none`, wait 10 s, pull both CAN wires from the dashboard | "No CAN data" and a red flashing screen for 30 s, then only `--` |
| ☐ | Wires back | Values within a few seconds, no alarm |
| ☑ | `stop`, as an ignition that is switched off | "No CAN data" for 30 s at most, and nothing after that |
| ☑ | `start`, `rate 772 0.3` (one in 3.3 s), restart the dashboard, ten minutes | No alarm and no flicker in the strip. The values do go to `--` in between. (Without the restart an alarm in the first ten seconds is right: the dashboard still expects the old rate) |
| ☑ | `rate 772 default`, then one by one: another profile and back, demo on and off, `listen off` in the dashboard's console, upload a large GIF, save a profile | No alarm at any of them |
| ☑ | Switch "Alarm when a signal is lost" off, `skip 772` | No alarm. **Switch it on again** |

## 3. Safe mode

With a profile of your own (from a DBC you uploaded, not a built-in one). Simulator on `alerts`, which
takes the oil pressure to 0 now and then.

| ✓ | Do | Expect |
|---|---|---|
| ☑ | Dashboard: `test crash`, three times, each after it has started again | The standard screen with "SAFE", the values of **your** profile, and the oil pressure alert flashes |
| ☐ | Open the web page | A banner says why, and that your settings are kept |
| ☑ | `test crash` three times more | A red strip "Safe mode: no values", nothing is decoded, no restart loop |
| ☑ | `reboot` | Your own pages, profile and alerts, unchanged |

Do the six crashes in one go: five minutes without one, or `reboot`, starts the count again.

## 4. A bad CAN contact

Only on the bench: this disturbs the bus on purpose. Simulator on `drive`.

| ✓ | Do | Expect |
|---|---|---|
| ☐ | Dashboard: `timing <sample point> 1`, wait 10 s, `stats` ("last ... s: ... % of frames") | A sample point that gives more than 2 % errors. **None found at 250k:** 600 gives no errors, 850 only 0.3 %, and the CAN driver refuses 500, 900 and 950 (the dashboard then restarts itself after 30 s, with the normal timing). So make the bad contact by hand, below |
| ☐ | Leave that one on for 10 s | "CAN trouble, trying again" on the screen after 3 s without values, and no alarm; the log says "a bad contact?" and "listening only"; the CAN pill on the web page says "CAN error" |
| ☐ | Simulator: `errors clear`, wait 10 s, `errors` | No bit, stuff, form or CRC errors any more. ACK errors are normal: nobody acknowledges |
| ☐ | Dashboard: `timing default` | Back to normal, no errors |
| ☐ | Pull CANH out and back once, quickly | It stays or comes back to normal by itself within a few seconds |
| ☐ | Wiggle CANH for a while so that it keeps making and losing contact | The waits in the log get longer (2, 5, 10, 10 s with only the ECU and the dashboard on the bus, otherwise 2, 10, 30, 60, 300 s); no red screen, and no alarm unless the bus is really silent |
| ☐ | Leave the wire alone | Back to normal after the wait and two quiet seconds |
| ☐ | The same with `ack off` on the simulator, as in a car with other nodes | The values stay on the screen while it only listens |

Write down the sample point, the percentage and the longest wait: the thresholds were worked out, not
measured.

## 5. A storage that cannot be opened

| ✓ | Do | Expect |
|---|---|---|
| ☑ | Dashboard: `test nostorage` (it restarts; your settings stay) | The screen shows a **new** Wi-Fi password with "Storage error: no values" above it. After a click the red strip is on every page |
| ☑ | `stats`, `storage` | CAN is listen-only; "cannot be opened. Nothing was erased" |
| ☐ | Phone on the new Wi-Fi password | The red banner. Saving something on the Display tab is refused; the Profiles tab says why |
| ☐ | "Erase the storage…", then **Cancel** | Nothing happens |
| ☑ | From the home network, where the page was open before | The page does not answer: the dashboard is not on that network now |
| ☑ | `reboot` | Everything as before, also your own Wi-Fi password and pictures |

**Only on a board with nothing to lose**, or with a backup and your pictures at hand:

- [ ] `test nostorage`, "Erase the storage…", "Erase everything": it restarts as a new dashboard, the page
      says that the storage has been prepared, and "Put a backup back" works.
- [ ] `pio run -e dash -t erase`, then flash again: it starts without any work, and the boot report says
      "a new board".

Do not go back to version 0.9.1 or older while the storage really cannot be opened: those format it
without asking.

## 6. A screen that does not start

| ✓ | Do | Expect |
|---|---|---|
| ☑ | Note "Memory" in `stats`. Then `test displayfail 4` | The log tries again after 1, 2, 4 and 10 s; the web page shows moving values meanwhile |
| ☑ | Wait for the screen | It shows the page at once, without the startup animation |
| ☑ | `stats` | "4 failed starts of the screen since boot", and about as much free memory as before |
| ☐ | `reboot` | A normal start, with the animation |

## 7. Security, and a phone

- [ ] **The old password first:** log in from the home network with the password the page has now. It
      still works (it keeps its 10,000 rounds).
- [ ] **Set it again** (Network tab, on the dashboard's own Wi-Fi), with the dashboard's console open. Write
      down "hashing the page's password took ... ms". The screen and the values go on meanwhile.
- [ ] **Log in on the phone** with it and time "Logging in…". More than about 3 seconds is worth another
      look at the number of rounds.
- [ ] **After the update every device logs in once more**, with the same password. The log says so at the
      first start. After that it is remembered.
- [ ] **A restart with the page open** on the home network, on a phone and a laptop: it connects again and
      works without asking for the password. Change something on the Display tab right after it.
- [ ] **Two tabs** on the laptop and the phone at once, each changing something: no messages.
- [ ] **A large GIF** (1 to 2 MB) uploaded from the home network. Then once more with the power cut while it
      is saved: after the restart it is there, or the page says what to do. No other message.
- [ ] **Log out every device** (on the dashboard's own Wi-Fi): the phone and the laptop ask for the password.
- [ ] **The own Wi-Fi goes off:** Network tab, "After start only", 10 minutes. With no phone on it, it is gone
      after 10 minutes, and back after the ignition was off and on. With a phone on it, it stays; the phone's
      Wi-Fi off, and on again within 10 minutes: it is still there.
- [ ] **The strict page policy:** open every tab on the iPhone and, if there is one, an Android phone, at
      `http://192.168.4.1/` and at `http://mx5dash.local/`. It says "Connected", the drawings of the
      gauges look right, and saving a backup and uploading a picture work.
- [ ] **The page opens quickly** on the iPhone, on the dashboard's own Wi-Fi: within 2 seconds the first time after an update, within 1 second
      after that. Open Display right away, and turn the phone's Wi-Fi off after ten seconds: every tab still opens.
- [ ] **An update with the page open:** the banner "new software" comes by itself, and Reload gives the new page, with what was changed on
      Display and not saved.
- [ ] **Updates:** "Check again" on the Update tab gives a normal answer. A release without a SHA-256 cannot
      be tried for real: every release on GitHub has one. The install itself is tried with the next release.

| Measured | Value |
|---|---|
| Hash on the dashboard | 6453 ms (100,000 rounds) |
| Logging in, phone (which one) | ... s |

## 8. A long run

- [ ] One to two hours of `drive` with the alert and your usual pages: no false alarm, no restart, no "LO
      errors". `stats` at the start and at the end: 0 frames dropped, no bus errors, free memory level,
      about 30 display updates a second.
- [ ] A firmware file uploaded while the simulator sends: it installs and is kept. An alarm for a lost
      signal is possible then, because frames are lost while flash is written.

## 9. In the car

Before the first time:

- [ ] **Power:** follow "Power in the car" in [hardware.md](hardware.md), with the measurements without the
      board.
- [ ] **The boot text on the bus:** with the transceiver on GPIO43/44 every start of the dashboard sends
      about 20 ms of errors to the ECU. Move it to GPIO17/18 (`pins 17 18`), or swap the two wires (GPIO44
      to the module's D/TXD, GPIO43 to its R/RXD, about 1 kΩ in that last one) and set `pins 44 43`. On the bench:
      `errors clear` on the simulator, restart the dashboard ten times, `errors`: none.
- [ ] **Termination:** about 60 Ω between CANH and CANL, everything without power.

Standing still, engine idling:

- [ ] All values are right against another gauge or the ECU's software; Live tab, "CAN bus": no errors.
- [ ] CAN tab: note the real rate of every ID.
- [ ] Unplug the dashboard's CAN connector: "No CAN data" and a red screen within a second, 30 s at most.
      Plug it in: values back, and the engine never reacts.
- [ ] Ignition off: no alarm that stays longer than 30 s.
- [ ] Ignition on and start the engine, ten times: no alarm, no "CAN trouble", no safe mode, no storage error.

Pulling the plug of the oil pressure **sensor** gives no "signal lost": the ECU goes on sending a value.
Whether your low-pressure alert comes on depends on what the ECU sends then. Worth knowing: try it,
standing still, and write down the value.

Driving (a passenger looks at the dashboard, not the driver):

- [ ] A normal drive of half an hour: no false alarm, no "CAN trouble", no restart. Afterwards the Live tab
      shows the errors of the last minute.
- [ ] The strip and the flashing are readable in sunlight, and at night not too bright.

The G-meter (motion sensor):

- [ ] Before the drive, at home: lay the dashboard on its back, then stand it upright. Console, `motion`: z about -1 g, then y
      about -1 g. Otherwise `kOut` and `kPanelTop` are wrong (see [hardware.md](hardware.md)).
- [ ] Built in, on level ground, engine idling: "Level now…" on the Display tab. All three G-forces stay within 0.03 g.
- [ ] While driving, "Level again…" says why it does not.
- [ ] Brake gently in a straight line: the ball goes straight up. Not straight: set "Screen turned" until it does.
- [ ] A right-hand bend: the ball goes to the left. Accelerating: down.
- [ ] A bad road, and the engine at 3000 RPM standing still: the ball stays calm. Choose Calm or Quick.
- [ ] A click on the knob starts the most in each direction again.
- [ ] Meanwhile: touch works, the clock runs, and the Live tab shows no missed frames.
- [ ] Leave the screen alone for ten minutes, then swipe: the first swipe counts. Console, `touch`: no readings without an
      answer, or hardly any.

The graph:

- [ ] A graph of the AFR with the target as its dashed line: a short lift of the throttle shows as a peak.
- [ ] Turn to another page for ten seconds and back: the line has gone on.
- [ ] Ignition off and on with the dashboard still powered: a gap in the line, no line down to 0.

The correction map:

- [ ] A page with the map, engine idling and warm: the dot stands in the right cell, and that cell gets a colour within a second.
- [ ] Drive gently in one gear with the throttle still: the cells fill, the part that is shown moves along, and nothing jumps to and fro at an edge.
- [ ] Lift the throttle: nothing counts while the AFR is at its end. The Logs tab: no cell with an AFR that cannot be.
- [ ] Ignition off and on: the cells are still there (at most the last minute is gone).
- [ ] Logs tab: the numbers are the same as on the screen; "Copy the numbers" pastes as a table in a spreadsheet.
- [ ] Before `Lambda_Trim` counts: look on the CAN or Live tab what it is while the ECU corrects nothing (0, 100 or 1), and choose that form.

The logs:

- [ ] Ignition on for half a minute for the Wi-Fi, off, and on again: the last drive is still in the list on the Logs tab.
- [ ] After a drive of more than a minute: it is there with a higher number than the one before, and how long it was. "View" shows it.
- [ ] Hold a finger on the screen for a second: "Mark 1" in the strip. Go on to two seconds and a half: "Recording", and a red dot below the
      status line. Again: "Recording stopped". Swipes and the double tap work as before. Then once with gloves, and once on a bad road: no marks by themselves.
- [ ] Download a log on the phone over the dashboard's own Wi-Fi while the engine runs: how long does it take, and does the screen go on?
- [ ] The CSV opens in a spreadsheet with a column for each value (in an Excel that expects semicolons: Data, From text/CSV).
- [ ] Two fingers on the graph zoom, one finger moves it, and up and down still scrolls the page.
- [ ] Ignition off in the middle of a drive: at the next start only the last seconds are not there.
- [ ] With the storage almost full and a saved log: walk out of the Wi-Fi while a GIF is sent. The log is still there. Send it again: it is stored, and the Logs tab says which log made way.

Texts, icons and pictures:

- [ ] A logo (PNG) with see-through parts over a picture as the background: the background shows through it.
- [ ] Turn to that page and back a few times: the logo is there within a moment, and the numbers go on.

## Afterwards

The results go into "Bench results" of [simulator.md](simulator.md), the two times into
[roadmap.md](roadmap.md) ("Still to measure"). Then this file can go: the lasting list is the "Bench test
list" in simulator.md.
