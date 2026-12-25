# Hardening round before the first car test

Started 2026-12-23 on branch `hardening`, from main `03e5ed3` (pull request 26 merged: the correction map and the logs,
logs without a date). The aim: robust, quick and pleasant to use before the dashboard goes into the car. No new
functions except dimming when the display gets hot (part 7).

This file is the working record: what was measured, every finding with how to see it again, what was done about it
and how that was tested, the choices made without the user, and where the work stands.

## Where the work stands

| Part | State |
|---|---|
| 0. Baseline | done for a13c8b7 and main; the whole of it again at the end |
| 1. CAN, automatic mapping, sniffer | done: the sniffer open for an hour (309 IDs, nothing wrong, after finding 125), the mapping, the user's drives (36, and 24 more with noise while starting; all right), every value of the ME442, the Haltech and the EMU Black, every bitrate up to a full bus, trouble on the bus 156 times |
| 2. Storing, loading, updating | done: storing and reading back, 210 resets while writing, crashes in a row, logs, updates by file and from GitHub, an empty board and safe mode |
| 3. Network | done: findings 2, 3, 16, 17, 44, 53, 55 and 126 fixed; every case with the simulator's board as router and phone (`tools/bench_net.py`) all right, also the redirect of a phone's own check |
| 4. Updates of the screen a second | done: a pace per page and needles that glide, measured against main |
| 5. The web page | done: 9 widths in 3 browsers, loading, smoothness, losing work, an hour open, the walk through as a new user |
| 6. Security | readers fuzzed, every address read, findings 17 and 96; done |
| 7. Dimming when hot | done and tried with `test heat`, the return after cooling too |
| 8. Memory, size, tidying up | done: 82.3 % full (was 93.0), 51 KB of internal memory left at the least instead of 18 |
| 9. Long run and last round | fresh reviewers: round 2 gave findings 56 to 77, round 3 78 to 97 (two of them high for the web page, one high but very rare for the storage), round 4 98 to 115 (none high for the firmware, one for the web page), all repaired or left on purpose; round 5 (web page) 116 to 124, none high. The run of 12 hours was right in all 72 rounds, two hours with the last version in all 24. The wait after bus errors (asked on 25 December) and its reviewer: 132 to 138; 139 was found while measuring. The whole baseline again and the empty board: done |

**All steps are done** (2026-12-25). What was done, in this order:

1. Done: `bench.py buffer` and `bench.py full` with the first repair of finding 125, all right (0 wrong frames in 5,400 interrupts that were held up, and on a full bus of 125 to 1000 kbit/s).
2. Done with the firmware of cf21a6b: all cases of `tools/bench_net.py`, `buffer` and `full` once more, and the storage of the backup and the simulator are back. The sniffer was open for an hour:
   309 IDs, 0 wrong, slowest answer 88 ms, 3390 -> 3462 KB. **The board has a measuring firmware.** One thing is left of the networks: whether Android's own check gets the redirect to the page. The measuring build answers to every
   name while `bopen` is on; `bench_net.py phone` switches that off now. Do it with the empty board.
3. The first long run found finding 131 after an hour and ten minutes (a false alarm; the rest was right). Repaired, and seen on the board: 5 of 5 times wrong before, 0 of 5 now. 24 drives
   after it (`tools/bench_drive.py`, also with noise while starting) were all right. The twelve hours again from the
   beginning (24 December 18:53 to 25 December 06:54): done, 72 of 72 rounds right, see [the measurements](#twelve-hours).
   All right on the real board before: finding 104 (other numbers at each start) and `tools/page_back.mjs` (10 of 10).
4. The 15 tests of findings 116 to 124 pass, and all fail on the page of before (2094b6d). Done as well: `tools/page_layout.mjs` (all tabs and windows, some 4,200 views) and `tools/page_work.mjs` on the last web page, in three browsers.
5. Done, asked by the user on 25 December: the wait after bus errors. Only the ECU and the dashboard on the bus: 2, 5 and then 10 s each time; with another device that acknowledges, or when in doubt,
   2, 10, 30, 60 and 300 s. No setting was needed: the dashboard sees by itself who is there. On the screen nothing for a short disturbance, and a small calm label after 3 s without values. What was
   chosen is in [roadmap.md](roadmap.md) ("The wait after errors on the bus"), the measurements are [below](#the-wait-after-errors-on-the-bus). A reviewer looked four times (findings 133 to 138, all
   repaired). The last version (1cc1a66) went through every case, 16 drives and two hours.
6. Done: the whole baseline again, [at the end](#the-baseline-again-at-the-end). It gave finding 140, repaired.
7. Done: the empty board and safe mode, and the redirect of Android's own check, [below](#an-empty-board-and-safe-mode).
8. Done: everything put back. The storage and the settings on the board were the backup byte for byte before the first start, and all 27 files still the same after it had run. The dashboard has the ordinary firmware of
   41b7388 without test code (what came after it is only a test and this file), the simulator its new firmware with the settings that it was found with. `pio test -e native`: 713 of 713, `npm test`: 808 of 808.

## The bench

- Dashboard: COM3 (USB VID 303A), simulator: COM5 (CH9102, VID 1A86). Checked over the serial console on 2026-12-23.
- The PC has a wired network and no Wi-Fi: it reaches the dashboard over the home network only, and cannot join the
  dashboard's own Wi-Fi.
- Backup of the dashboard's whole flash (16 MB) from before the first change: outside the repository, in the user's
  documents, folder `MX5-Dash backup 2026-12-23 before-hardening`. It has Wi-Fi passwords in plain text: never commit it. Read twice,
  both the same; its 27 files are unpacked there with their hashes in `manifest.txt`.
- As found, to put back at the end: the dashboard on firmware a13c8b7 (built locally, `.pio/final/firmware.bin`, the same as
  in the backup), active profile `my_ecu`, CAN pins 43/44, brightness 8, rotation 0; the
  simulator on `ecu me442`, `scenario alerts`, 250 kbit/s, no faults.

## Choices made without the user

- When a new free-room count is uncertain (LittleFS cuts its own count off in a nearly full storage), the dashboard counts again for up to half a second and then keeps the last
  good count, instead of refusing an upload or removing logs for nothing.
- The network tests use names and passwords made up for the bench, and the storage of the backup is written back after them, so the user's own passwords are never read or typed.
- The baseline runs with a trial build (`tools/bench_hooks`), so the user's own settings, pages and page password stay as they are.

- Joining the home network takes the strongest box and not the first (finding 55): that takes 7 s after a start instead of 4.5 at best, as every channel is listened to first.
- The first four failed tries to join the home network are repeated quickly (0.5, 1.5, 4 and 8 s) before the 20 s that was decided earlier, which stays.
- Dimming when hot: the sensor is the one in the chip, right behind the screen. A limit of 50 to 100 °C can be chosen. It dims to 30 % of what was chosen, never
  below level 40 of 255 (or what was chosen, when that is darker), in 40 to 45 s, and comes back once it is 5 °C under the limit. The notice stands in the
  strip at the bottom of the page for 10 s and then 4 s of every minute, and only while no alert is on.
- What is built into the firmware and is not for a browser (the ECU profiles, the startup animations, the walking animals, the icons) is packed now, and unpacked into PSRAM
  by the chip's own ROM when it is needed. That made room without leaving anything out: 93.0 % full before, 81.5 % after.
- A request that takes more than 5 s to send its head is dropped. The web server takes one request at a time, so it kept everybody else waiting.
- `malloc()` takes from PSRAM what is larger than 700 bytes, instead of 4096. What the drawing uses in every update asks for internal RAM by name (`psram::NotInPsram`).
- When another phone or tab saved something in the meantime, Save does not go on without a choice of whose changes to keep.
- The sniffer keeps 384 IDs apart instead of 96. The memory for it (22 KB) is PSRAM.
- After an error on the bus the dashboard only listens for 2, 10, 30, 60 s and then 5 minutes (docs/roadmap.md); that stays. On a bus with only the ECU and the dashboard, nobody
  acknowledges the ECU meanwhile, so it repeats one old frame and the values show "--". After trouble of a second or longer the values are then back later than the 2 s that were
  asked for. Measured with trouble of 3 s, five times within three minutes (`tools/bench.py repeats`): 0.2, 4.4, 24.6 and 54.5 s after it was over, and the fifth time
  5 minutes. After 10 minutes without trouble it begins again at 2 s. Short trouble does not bring this about, and with a third node on the bus it is 0.2 s. To put to the user.
- A repeat of the frame right before it, within 3 ms and while only listening, is not taken as a new value (finding 24).
- A number that cannot be used stays in its field with what it has to be, and Save refuses until it is right (finding 28). It used to be left out.

## Findings

Severity: **high** (wrong or missing information while driving, lost settings, a restart, a way in), **medium** (works,
but in a way that hinders or misleads), **low** (cosmetic, or very unlikely).

| # | Part | Severity | What | State |
|---|---|---|---|---|
| 1 | CAN | high | After a restart while the ECU sends, the bitrate is sometimes found only after 8.6 s (2 of 7 restarts): the right bitrate is rejected for a few error frames, and the next try waits 5 s | fixed; on the board over 40 restarts found within 2.3 s each time (before: 8.6 s) |
| 2 | Network | medium | When the first try to join the home network fails, the dashboard waits 20 s although the router takes the next try: 25 to 33 s in 4 of 19 restarts (reasons 2, 4 and 200) | fixed: 40 restarts, the slowest 11.9 s (before 33.2 s); 8 first tries failed and were joined at 6.3 s |
| 3 | Network | medium | Joined, but deaf: nothing of the router comes in and after 6 s the connection is lost (reason 200), 2 of 19 restarts | the cause was found later: finding 55. Starting the own Wi-Fi on the channel of last time stays, so it need not move while it joins |
| 4 | Sniffer | medium | Not more than 96 IDs; the messages of the others were only counted. And every row was written again three times a second | fix written, unit tests pass; not on the board yet |
| 5 | All | low | A stamp of 25 to 49 days ago counted as one of the future, so as brand new: something that had not happened for that long was held back for weeks. Only when the dashboard stays on that long | fixed, unit tests fail without it; not on the board yet |
| 6 | Mapping | high | The automatic mapping gave wrong signals: on 66 DBC files of which the right answer is known 125 right, 48 wrong, 106 not found, and only 3 of the 8 files that cannot be used got a message that says why | fixed: 227 right, 0 wrong, 0 not found, 39 asked with the reason; 8 of 8 messages. Not with a real ECU |
| 7 | Web page | low | Buttons of 28 to 40 pixels high on every tab, texts over their edge at 320 wide on the Logs tab, and with large letters the tab bar stuck out | fixed, checked in three browsers with `tools/page_layout.mjs` |
| 8 | CAN | high | With only the ECU and the dashboard on the bus, and a bitrate that is half of the ECU's, the dashboard itself keeps the bus busy for good: no messages, no errors, and it does not look for another bitrate | fixed: 40 changes on such a bus, half back within 1.07 s, the slowest 1.32 s (before: 2 of 6 never) |
| 9 | Security | high | A log with more than 64 KB of names read outside an empty buffer, which can crash the dashboard; one name of over 256 bytes made the whole log unreadable | fixed, found by fuzzing; not on the board yet |
| 10 | Security | medium | Broken or hostile files: a display.json of 96 KB grew to 3 MB in memory, a JSON object with 30,000 members took 4 s on a PC, profile.json and mapping.json up to 4 MB were read whole, a GIF of 50 bytes made the page ask for 4 GB, and nine smaller ones | fixed, each with a test; the readers are fuzzed in both test suites now (`tools/fuzz.mjs` for a long run) |
| 11 | Web page | medium | Every visit asked for all 102 modules one by one: 2.3 s until it can be used at first, 1.7 s after that (mock server, slow link, slow processor) | fixed: from the board 0.80 and 0.32 s, on main 2.38 and 1.76 s |
| 12 | CAN | high | A storm of bus errors (a wrong bitrate, or noise) restarts the dashboard: up to 40 error interrupts every ms, and once in 12 changes of the bitrate the processor got to nothing else for 300 ms, so that the interrupt watchdog stepped in | fixed; some 350 disturbances on three kinds of bus after it without a restart |
| 13 | Console | low | When a computer types on the USB console before the dashboard is ready, the console never hears anything again, also after a restart (8 of 8 times) | fixed, 0 of 10 |
| 14 | Web page | high | Two phones, or two tabs of a browser: Save wrote over what the other one had saved in the meantime, without a word, when its live message had not come (a phone that was out of reach) | fixed: the page asks the dashboard before it saves. The Display tab then lets you choose whose changes to keep, the Profiles tab asks "Save over the other changes?". Save is also locked from the first tap on, not only after a question. Tests of both tabs fail without it |
| 15 | Memory | medium | Not more than 17 to 28 KB of internal memory was left on the heavier pages. Wi-Fi, the web server and the stacks need it, and without it the web page stops answering first | fixed: 54 KB at the least with everything that the screen reads in every update still in internal memory, and the pages as fast as before (four runs in turn) |
| 16 | Network, screen | medium | Whenever the web page asked how things are (`/api/info`, the profiles, the pictures), the screen stood still for 0.18 s: LittleFS looked at every file to add up what is in use, twice | fixed: 40 ms (without any request 37 ms), and the answer comes in 0.07 s instead of 0.26 s |
| 17 | Network, security | medium | Content that comes in a byte a second kept everybody else from the web page for as long as somebody liked; so did a message over the WebSocket, also of somebody who had not logged in. The screen and the CAN bus did not notice | fixed: 30 s of waiting for each 4 KB, 5 s for a message; `tools/bench_web.py slow-content slow-frame` got no answer within 40 s before |
| 18 | Web page | medium | Every tab jumped while it loaded, as its cards came in one by one: a tap could land on another button. Shift of the layout (0 is none): Live 0.28, Display 0.69, Logs 0.17, CAN 0.18, Update 0.38 | fixed: a tab shows once its first answers are in (1.5 s at most), 0.003 or less on each |
| 19 | Web page | low | With an iPhone on its side the title, the status, the tab bar and the Save bar were partly under the notch, and with the keyboard open a field could be under the Save bar | fixed, 42 views with a notch checked, nothing under it. The first version of this gave narrow screens far too wide margins; seen on a screenshot and repaired the same evening |
| 20 | Web page | medium | A profile without any signal of an ECU ("Start without a DBC", which is what this dashboard has now) said nowhere why there were no engine values; the Live tab only showed empty tiles | fixed: Live says that there are no engine values and NO ALERTS, with a button to Profiles |
| 21 | Web page | low | Nothing on the Display tab said that alerts are set by tapping a value | fixed: the card is called "Values and alerts", with the number of alerts, and its first line says so |
| 22 | Storage | medium | When a file is open twice and one of the two is closed, LittleFS counts it twice until the other is closed too: the screen reads the picture of its page (1.5 to 5 s after every save or change of page) and the web page asks for the list of pictures. With a nearly full storage an upload was then refused although there was room, or logs could make way for nothing. Seen as "1300 KB free" where there were 2076; the difference is the size of that picture, 3 of 3 times | fixed: the dashboard keeps track of the files that are counted twice (`dash::OpenReads`), and a count that began before a change no longer overwrites a newer one (`dash::KnownUse`). On the board the free room now stays the same in every order of opening and closing; `tools/bench_store.py count` checks it |
| 23 | CAN | high | A false "signal lost" alarm: when all messages fall away for a moment and come back (the ECU that starts again, a bad contact) with the RPM first, every value whose message had not had its turn yet was called lost, for a second and over the whole screen when it has such an alert | fixed: time in which nothing came in at all does not count for a signal; `test_back_after_a_gap` fails without it, and one that really stays away still gives the alarm; to be tried on the board with `tools/bench_drive.py` |
| 24 | CAN | high | With only the ECU and the dashboard on the bus, nobody acknowledges while the dashboard only listens, and the ECU repeats one frame with the same old data thousands of times a second. Each copy counted as a new reading: that value stood on the screen as fresh (worked out: 9 s after a second disturbance, 29 s after a third), its limit alarm looked at old data | fixed: while it only listens, a frame that is the same as the one right before it is not read (`dash::RepeatFilter`), so that value goes stale like the others. Unit tests, and four times trouble on the board with `ack on` and `resend on` (`tools/bench.py repeats`): the old value was never shown |
| 25 | CAN | high | The first acknowledge waits for a whole second without any error, so with 0.1 to 0.3 % errors on such a bus it can take minutes, or for ever (worked out on a model) | fixed: at most 0.5 % errors in a second is good enough, as it was already after trouble; the test fails without it |
| 26 | Mapping | high | A signal chosen by hand keeps its old conversion when a new version of the DBC gives it another unit: an oil pressure of 400 kPa shows as 40000, 100 °C as 37.8 | fixed: another unit is converted from, also for a signal chosen by hand; one that does not go with the value is taken off and asked about. The test fails without it |
| 27 | Web page | high | When the page on the screen is switched (a swipe, the knob, another phone) while a number is typed on the Display tab, the field is drawn again: half of the number is kept and saved ("10" of "105") | fixed: the page does not follow the dashboard while somebody types, and does so right after. The same happened when the signals of the profile came in; fixed too. Tests fail without it |
| 28 | Web page | high | A number in an alert that is refused gets a red edge only. Save then says "Saved" and leaves it out: no delay, or a new alert "above 0" that is always on | fixed: the field says what it has to be, and Save says which field and does not save. Seen in WebKit at 360 wide |
| 29 | Web page | high | Save in Advanced writes the profile.json back that was read when the tab opened: an old name returns, or a description that does not fit a newer DBC, after which no backup can be made | fixed: it takes the profile.json that the dashboard has now; the test fails without it |
| 30 | Web page | high | Putting a backup back can stop halfway without a word, when the page is loaded again or another tab is opened meanwhile | fixed: a reload or another tab is asked about, and how it ended is also said on another tab; the test fails without it |
| 31 | Web page | high | Two phones that make a profile with the same name: the second replaces the first one's, as the list of names was read when the tab opened | fixed: the list is asked again right before the profile is made; the test fails without it |
| 32 | Web page | medium | The first tap on Save does nothing while a number field has the focus: the bar's buttons are made again by the change that the tap itself causes | fixed: the bar keeps its buttons; the test fails without it |
| 33 | Security | medium | A log of somebody else can put a formula in a spreadsheet that separates on `;` (as with Windows in Dutch): the text `CLT;=1+1` | fixed: such a text gets commas; tests fail without it |
| 34 | Web page | medium | The phone's Back button leaves a question open over another tab, where it can still be answered | fixed: the question closes as with Cancel; the test fails without it |
| 35 | Web page | low | A half filled-in form (a signal of your own, a network) disappears without a question when another tab is opened | fixed: it is asked about, and a signal that was left open comes back as it was; tests fail without it |
| 36 | Web page | low | When the browser cannot keep a draft (storage blocked or full), changes on Display are lost on a change of tab without a question | fixed: then it asks before the tab is left; the test fails without it |
| 37 | Web server | low | `PUT /api/device` stores the first settings of a request that it then refuses for a later one | fixed: every field is checked first; the mock server does the same. A test looks at every handler for it, and fails on the old one |
| 38 | CAN | low | A false "signal lost" for a moment when the screen itself stood still for over half a second just while the ECU starts again | fixed: after an update that came late, every signal gets its turn first; the test fails without it |
| 39 | Screen | low | A needle can step back for one update after a late one | fixed: how long a step takes is decided once for each reading; the test fails without it |
| 40 | CAN | low | A value that last came in 49.7 days ago counts as new again for a minute | fixed: a value of 24 days ago is forgotten; the test fails without it |
| 41 | Screen | low | "Display hot, screen dimmed" also shows when the chosen brightness is already so low that nothing is dimmed | fixed: only when it is darker than what was chosen; the test fails without it |
| 42 | Storage | high | A display.json that is there but cannot be read (a bad block, a file that does not open) becomes the standard screen without the user's alerts, and nothing on the screen says so. The next change of page writes that standard screen over the file | fixed: it is tried three times, then "Settings error: no alerts" stands on the screen and the file stays as it is until the user saves; `readFile` also refuses a part of a file. Unit test; still to be tried on the board |
| 43 | Logs | medium | With less than 1.06 MB free besides the logs (five or six large GIFs), all logs are deleted at the start of a drive although that does not make enough room, nothing is logged, and the storage is counted every 4 s for the whole drive, each time a pause of the screen | fixed: a log only goes when that makes enough room, and a full storage is counted again after a change or 10 minutes. Unit test of what the logs can give; still to be tried on the board |
| 44 | Network | low | Arduino makes a try of its own to join the home network after the first failure. When that one works, the dashboard does not know it: the page says there is no network, and 20 s later the connection is dropped and made again | fixed: an address that arrives while the dashboard waits or searches counts too. Not seen on the board yet (`tools/bench_net.py`) |
| 45 | Storage | low | Saving the screen settings does not let logs make way when there is no room | fixed: when the save fails for lack of room, a log makes way and it is saved again; the page says which |
| 46 | Network | low | The own Wi-Fi and the web server are started once; when that fails there is no page until the next start | fixed: both are tried again, after 1, 2 and 4 s and then every 10 s. That a start fails could not be brought about here |
| 47 | Logs | low | A recording that is started and stopped within the first 8 s is lost, and one that never got data leaves an empty file behind | fixed: a recording that is over before the first write gets its log with it, one without anything of the ECU goes, and so do files that nothing needs. Unit test of the last; still to be tried on the board |
| 48 | Storage | low | device.json: a save that fails is not tried again, and two tasks that save at the same time can leave the older one | fixed: one save at a time, each of the newest settings, and again after 30 s when it failed |
| 49 | Screen | low | Removing the map of the longest ago, when a ninth is kept, holds the lock that the display needs | fixed: the file is removed after the lock was let go |
| 50 | Screen | low | A page that was chosen less than 2 s before a restart from the web page is forgotten | fixed: the page is written before the restart; seen on the board (`tools/bench_store.py early`) |
| 51 | Storage | low | A file of a profile is not checked after it was closed, although a full storage can show only then | fixed: the size in the storage is compared with what was sent |
| 52 | Start | low | Crashes are only counted after the storage was opened and its settings were read. When that is what crashes, safe mode never comes and the dashboard goes on restarting. Found by reading, not seen | fixed: counted first; after nine in a row the storage stays closed, as when it does not open. Unit test, and ten crashes in a row on the board (`test crash`): safe mode after 3, without values after 6, the storage closed after 9, and after a restart everything as it was |
| 53 | Network | low | After a reset without a goodbye the router refuses the first try (37 of 60, reason 202: it still has the dashboard on its list). Arduino then tries again at once by itself, and 0.5 s later a try of our own broke that one off | fixed: that one is left alone, and a fourth quick try comes before the long wait. 60 resets each, in turn on the board: joined half 4.9 → 4.5 s, 90 % 8.2 → 6.1 s, longer than 7 s 10 → 5 times |
| 54 | Alarms | medium | When everything is switched off at once (or the plug comes out), "CLT signal lost" and the like come on for a moment before "No CAN data", as the messages did not all have their turn at the same moment. They are in the log as well. Seen in the drives on the bench (`tools/bench_drive.py`), at every drive that ends that way | fixed: while nothing at all comes in, no signal is named. 200 silences at random moments in a test, which fails without it; still to be tried on the board |
| 55 | Network | high | A home network that comes from more than one box (a repeater, a mesh): the dashboard joined the first one it heard, not the strongest. On the bench at times one at -92 dBm (channel 1) while the router was there at -46 (channel 6). Small messages arrived, but pages and uploads did not: a request of 60 KB stood still until it was given up, and a ping of 1400 bytes was lost 4 of 5 times. This is what was behind the first tries that were refused, the lost connections (reason 200) and the download that stood still for 90 s | fixed: it listens on every channel first and takes the strongest. 16 restarts: always the near one, no try refused, joined in 6.7 to 7.2 s (before half in 4.5 s, but also 11 to 45 s), and after that 75 requests in a row without one that waited. The console says the channel and the strength |
| 56 | Logs | medium | A start in which display.json cannot be read uses the standard settings for the logs too: 4 MB. Whoever allowed 8 MB lost the oldest saved and recorded logs, 10 s after the start | fixed: then the most that can be set counts. Unit test |
| 57 | Logs | medium | A large picture that comes while a drive is logged: the logs counted the free room when half of it was there, and took the rest for theirs. The 1 MB that is kept free could go down to a few KB, and then settings cannot be saved (worked out with the real file on a storage in memory) | fixed: they count again once it is stored (`logs::RoomChanges`). A test that every upload does so; on the board `tools/bench_store.py reserve` |
| 58 | Storage | medium | The power goes while a profile is replaced, and at the next start one rename does not work: the staged files were thrown away, and the profile stayed half old and half new for good | fixed: they stay, and the next start goes on. `test/test_profile_store` runs the board's own file on a storage in memory (`test/support/board`): 1200 dashboards with the power going at any change; it fails without the repair |
| 59 | Storage | low | device.json, wifi.json and a map: a read that fails for a moment counted as "there is none", and the standard settings (or an empty map) were written over it later | fixed: tried three times as display.json (`storage::readOwnFile`), and when it still cannot be read nothing is saved over it by itself. Read in the code; such a failure cannot be brought about here |
| 60 | Updates | low | A file that is refused on its first piece made "back to the version before" disappear from the page until a restart, although nothing was written over it | fixed: only from the first piece that is written |
| 61 | Storage | low | The page that was chosen was not saved again after a save that failed; and a backup made while display.json cannot be read held the standard pages without a word | fixed: again after 30 s; and no backup then, with what to do. Test of the second |
| 62 | Automatic mapping | medium | `Sensor_Supply_Voltage` (the 5 V of the sensors) was taken for the battery without asking, when the file has no range and nothing is on the bus | fixed: a supply voltage is asked about, but for `ECU_Supply_Voltage`. Three files added to the list |
| 63 | CAN | low | The voltage dips within a few ms after the bitrate was found by itself: the detection starts again, hears nothing and stops at another bitrate, and the dashboard acknowledged there. Until it noticed (0.1 s) it answered the frames of the ECU with error frames | fixed: at another bitrate on a silent bus it listens first (`BusGuard::unknown`). Unit test |
| 64 | CAN tab | low | A multiplexed signal of which the switch has a factor, an offset or a sign: the dashboard compares the bits, the page compared the value, so it showed the wrong part of the message. And a correction of where the switch is did not count on the dashboard | fixed: the page compares the bits too, and the dashboard follows the correction. The same cases in both test suites |
| 65 | Web page | high, rare | While display.json cannot be read the page shows the standard screen, and any switch on the Logs tab wrote that over all pages and alerts of the user, with only "Saved." (played in a browser). Adding the values of a new profile took the same way | fixed: refused, with what to do (`screenToChange`). Tests of 65 to 76: `test/js/page_two_phones.test.mjs`; all fail on the page of before |
| 66 | Web page | high on an iPhone | Fields for numbers asked for a keypad that has no minus on an iPhone: an offset of -40, a gauge from -40 or a screen turned to the left could not be typed. And a factor of `0,1` was refused on Advanced | fixed: the ordinary keyboard for what can be below zero, and a comma is a point. That the keypad has no minus is known, not tried: on the list for the user |
| 67 | Web page | medium | A window (points of a map, another picture) that is open while the page on the screen is switched: what was typed went to a draft that was not there any more, without a word | fixed: the page follows once the window is closed |
| 68 | Web page | medium | Network: saving one card emptied the other, also a password for the page that was just typed | fixed: each card by itself |
| 69 | Web page | medium, rare | Removing a picture saved the settings as this phone knew them, over what another phone had saved meanwhile | fixed: it looks first, and a question about somebody else's changes stays open |
| 70 | Web page | medium | An upload that ended after the tab was left put the draft of then back over newer changes | fixed: a tab that was left changes nothing, and it says where the picture is |
| 71 | Web page | medium | With the cursor in a field and another page on the screen the page asked for all settings ten times a second | fixed: once, and again when the cursor is out |
| 72 | Web page | low | A save of which the answer did not come was shown as somebody else's change | fixed: "Your last changes were saved after all." |
| 73 | Web page | low | Two phones that upload a picture at the same time: the second one took the place of the first | fixed: the list is asked for right before a place is chosen; without a list no upload |
| 74 | Web page | low | Update and Network made their buttons again every few seconds: 2 to 3 taps in 100 had that moment in them and did nothing | fixed: only what looks different is made again |
| 75 | Web page | low | Logs: a setting that was not saved kept looking saved | fixed: it goes back |
| 76 | Web page | low | Live: the last numbers stayed as they were when the connection was gone, and looked like those of now | fixed: dimmed until it is back |
| 77 | Updates | low | A file that is refused on its first piece (for another board, too large): the server reads the rest before it answers anybody else, up to a minute and a half, and the reason can get lost. The page checks a file before it sends it, so nobody meets this there | left: it is how the web server of ESP-IDF ends a request |
| 78 | Logs | medium, only on power that never goes off | When millis() begins again (49.7 days without a stop) the file that is written counted as one that nobody needs: the log stood still at the last minutes before that moment, and a recording ended there (played with the real `LogIndex`) | fixed: the drive ends there and another one begins; a recording goes on in a log of its own. Test in `test/test_logs` |
| 79 | Storage | high, very rare | A read that fails for a moment while the list of profiles is looked at during the start: a good list was made again without the profile in use, and with a second failure the user's own profiles were removed at the start after it (played on the storage in memory) | fixed: tried three times, and while it cannot be read nothing is made or removed at that start. `test_looks_that_fail_lose_no_profile`: 240 starts with looks that fail; it fails on the code of before |
| 80 | Screen | low | A swipe during the moment that the chosen page is saved (0.2 s with many pages) made the screen wait for 0.1 s and was then dropped (read in the code) | fixed: the screen goes on and shows the page as soon as it can, for 3 s at most (`dash::PageWish`, unit test) |
| 81 | Logs | medium, very rare | A folder, a size or a last block that cannot be read for a moment counted as "not there": a kept log could be removed, or get too early an end | fixed: then nothing is tidied up and it is read again at the next write. The file that names a log is made again when that failed. Read in the code; such failures cannot be brought about here |
| 82 | CAN | low | Another profile is chosen while the bitrate is being searched: for at most 3.5 s a value of the new profile could show a G-force | fixed: the own values wait until the CAN task has the new profile. Read in the code |
| 83 | Maps, logs | low | A map that no page has any more was given up when its last save failed once; marks made while nothing can be written kept taking memory | fixed: five tries; no more marks above 3 KB |
| 84 | CAN | low, known | Erasing a block of the flash for a log stops both cores for some 30 ms, and then the messages of that moment are lost: on a full bus of 500 kbit/s 0.3 %, once or twice in 18 s; with the logs off 0 of 154,820. The console called that "0 dropped", as it only counts its own queue; it also says now how often the controller had no room | left: no value misses more than one or two of its updates, and nothing on the screen or in an alert shows it. An interrupt that goes on meanwhile needs other libraries under Arduino: not right before the first drive |
| 85 | Storage | low, very rare | A device.json that can be read but is no JSON is written over by the next save, with the standard pins | left: what is in it cannot be used, and otherwise there would be no way to save the pins again |
| 86 | Web page | **high** | Save while a picture or GIF was uploaded: the page said "Uploaded. Save to show it", then "Saved", and the choice was gone without a word (5 of 5 times with answers one at a time, as the ESP32 gives them) | fixed: what came in during a save stays an unsaved change, and the page says so |
| 87 | Web page | **high** | Changes in Advanced that were "kept in this browser tab" were nowhere to be seen when Profiles opened again, and choosing another profile threw them away without a question: the normal route of a new user (upload a DBC, answer a question, look at Live, come back) | fixed: Advanced opens with them and the bar to save; every way that drops them asks first. Those of another profile stay for when that one is used again |
| 88 | Web page | medium | A backup that was being put back could not be seen any more after a look at another tab: the card looked idle, and a reload stopped it halfway without a question | fixed: the card shows it again, a reload asks, and no backup is put back while firmware comes in |
| 89 | Web page | medium | A file that the phone cannot read (in the cloud, with the phone on the dashboard's Wi-Fi) gave no reaction at all, or only the browser's own words | fixed: it says to save the file on the phone itself first |
| 90 | Web page | medium | Profiles did not follow another phone that chose another profile; an upload of a DBC that ended while another tab was open showed no result and no questions | fixed: the list follows, a message says that it is done, and the result with its questions is there |
| 91 | Web page | low | A new DBC adds values to the list of the screen; with unsaved changes on Display that looked like the change of another phone, and "Use theirs" then dropped the user's own | fixed: the unsaved changes get those values too |
| 92 | Web page | low | The question whose changes to keep (two phones) was gone after another edit and a look at another tab: the next Save wrote over the other phone's changes | fixed: it is kept with the draft |
| 93 | Web page | low | Save within the second in which a picture is removed: the saved page pointed at a picture that is gone | fixed: no save in between |
| 94 | Web page | low | A picture went to the wrong page when the pages were moved or deleted during its upload; a page opened from a file was lost when the tab was left at once | fixed: it stays with its page; the page is kept first |
| 95 | Web page | low | Save refused a wrong number in a card that was closed, and left it closed; an item that was dragged jumped back when the screen changed page; two quick visits to a tab switched off its question; "Add a network" before the first answer gave an error | fixed, all four |
| 96 | Security | low | A GIF of 23 KB that says it has 1000 frames of 4096 x 4096 kept the page busy for 85 s on this PC | fixed: refused after some 5 s, with the reason |
| 97 | Web page | low | With a DBC near the limit of the page (7,900 signals) a tap in Advanced takes 0.5 to 2.2 s on a slow phone; the DBCs of ECUs that exist take 0.05 to 0.13 s | left |
| 98 | Wi-Fi | medium, very rare | A wifi.json that is there but cannot be used (damaged, or written by newer firmware before going back to an older one) counted as none: new settings went over it, and the home networks and passwords were gone | fixed: the file stays until the user saves something, and the dashboard says a new password at every start meanwhile. Read in the code; the parsing was tried on the PC |
| 99 | Storage | low, very rare | A profile was read once: when that failed for a moment, the built-in copy came instead of the user's own version, and only the web page said so | fixed: tried three times, and the screen says "Profile error: built-in copy". `test_the_profile_in_use_is_tried_more_than_once` |
| 100 | Storage | low, very rare | Power gone in the middle of storing a profile, and at the start after it a read that fails for a moment: half of the old and half of the new profile stayed | fixed: what cannot be read is left for the next start, and a file is replaced in one step. `test_a_commit_that_stopped_and_looks_that_fail` (4800 starts) |
| 101 | Storage | low, very rare | With the list of profiles gone and one file of a built-in profile missing, all files of that profile were written again, also the mapping that the user had changed | fixed: only what is missing. `test_a_list_that_is_made_again_keeps_changes` |
| 102 | Logs | low, very rare | A file of a log that cannot be read ten times in a row could take the other parts of that drive with it, also when it was kept | fixed: it stays in the list; without the folder nothing is decided. Read in the code |
| 103 | Screen | low | A brightness that was chosen while the startup animation played was not sent to the panel | fixed. Read in the code |
| 104 | Web page | **high** | The numbers that tell the page that the settings or the profile changed began at 1 at every start. A page that stayed open while the ignition was off and on could take the pages or the profile of now for those it had: values under the wrong names, "Save" over what another phone made without a question, and after a swipe on the screen the wrong page marked and saved | fixed: they begin at a random number at every start; the mock server does so too. `page_leaving.test.mjs`, "after a restart…" |
| 105 | Web page | medium | A log that was still being read when another tab was opened came on that tab, under its name, with its save bar | fixed. `page_logs_list.test.mjs` |
| 106 | Web page | medium | The Wi-Fi goes when all of a firmware file was sent and before the answer: "Nothing was changed; try again", while the dashboard restarted into it | fixed: the page looks what came of it, and says that. `page_update.test.mjs`, two tests |
| 107 | Web page | medium | The previews kept every frame of every GIF as a canvas: 387 MB after looking at four of 120 frames | fixed: 32 MB for all files together. `background.test.mjs` |
| 108 | Web page | low | "+" and "−" in the graph of a log zoomed to the line, also when that was left behind in another part | fixed. `page_logs_list.test.mjs` |
| 109 | Web page | low | Two quick taps on "Start recording" started and stopped it, without a word | fixed: the second does nothing for 0.7 s, and it says what happened. `page_logs_list.test.mjs` |
| 110 | Web page | low | The first tap after typing in a number field was lost: the change drew the buttons again under the finger | fixed on the Display tab and in Advanced (`createPressWatch` in `ui.js`). `page_display.test.mjs` |
| 111 | Web page | medium, rare | CAN tab: when the corrections did not arrive once, values were shown without them; when the signals did not, every ID was "unknown". Neither was said. And the names of an old profile stayed when another phone chose another one | fixed: "This page could not load", with "Try again", and the names follow. `page_small.test.mjs`, `device.test.mjs` |
| 112 | Web page | low | "Save as a file" and "Download…" showed nothing while the file was fetched, and a second tap fetched it again | fixed. `page_logs_list.test.mjs`, `page_share.test.mjs` |
| 113 | Web page | low | Undo after "Make this the default look" left the other pages with the new look | fixed. `page_layout_editor.test.mjs`, `page_display.test.mjs` |
| 114 | Web page | low | The Back of a phone left the Logs tab when a log was open; a very long name of a value or a mark in the log of somebody else made the page scroll sideways; the maps were asked for while a log was shown | fixed. `page_logs_list.test.mjs` |
| 115 | Web page | low | Network: what was typed while a form was saved was gone, and two taps sent it twice. Advanced saved without the number that it had refused | fixed. `page_small.test.mjs`, `page_profiles.test.mjs` |
| 116 | Web page | medium | Advanced showed the value of the old signal beside a signal that was only just chosen | fixed: "after Save" until it is saved. `page_profiles.test.mjs` |
| 117 | Web page | medium | Logs: a difference that was one of something else when the log was made was shown in the unit that it has now | fixed: only converted when the unit of the log is the one it has now. `page_logs_list.test.mjs` |
| 118 | Web page | medium | Save, and removing a picture, went on when the look at what another phone saved had failed, and wrote over that | fixed: not saved, and it says so. `page_two_phones.test.mjs` |
| 119 | Web page | medium | What was changed on Display was gone when the tab was left and opened again during a slow save | fixed: only the draft that was saved goes. `page_two_phones.test.mjs` |
| 120 | Web page | low | "Your own": another value kept the zones, the middle and the ends of the bar of the one before, and a new bar was always 0 to 7500 | fixed. `page_layout_editor.test.mjs` |
| 121 | Web page | low | A value that is not saved yet stayed empty in the preview of a fixed layout, without a word; "Choose automatically" switched off before the preview was there emptied the page | fixed: a note, and the switch waits. `page_display.test.mjs` |
| 122 | Web page | low | After another phone changed the profile: Live showed new values under old names for a moment, Advanced gave up when the catalog did not come once, Display kept the signals of the other profile, Profiles stopped following | fixed. `page_small.test.mjs`, `page_profiles.test.mjs`, `page_two_phones.test.mjs` |
| 123 | Web page | low | A correction map went on with its old readings when its difference became one of two other values | fixed: it asks and starts again, as for other points. `correction_map.test.mjs` |
| 124 | Web page | low | Display left listeners behind on the page each time; the CAN tab looked live without an answer; two taps on Save of a log asked twice | fixed. `page_two_phones.test.mjs`, `page_small.test.mjs`, `page_logs_list.test.mjs` |
| 125 | CAN | high, rare | A message that nobody sent: the sniffer for an hour on a full bus with 300 extra IDs showed 22 IDs that do not exist and 16 frames with wrong bytes, from minute 53 on. The receive buffer of the ESP32-S3's CAN controller (64 bytes, five frames) runs over during every erase of the flash (finding 84). Once in some 1,500 times that leaves it at a wrong place, and from then on the first frame after each time is made of pieces of others: that can be an ID of the ECU with values that are not true, so also an alert. Not the ESP32's fault with 64 frames in the buffer: 378 times at 64 went well, and it went wrong with 61 | fixed: after it ran over, the buffer begins again right after the next frame (`lib/twai_diag`, reset mode, some microseconds). See [below](#frames-that-nobody-sent). `bench.py buffer`, `bench.py full` looks at IDs and content too, `driver_hooks.test.mjs` |
| 126 | Network | medium | A router that starts again at once, on the same channel: the dashboard sometimes does not notice, as the beacons hardly stop. It says "connected" for as long as they are there, while the router does not know it any more and nobody can reach the page | fixed: whatever comes in from the network shows that it works. After 20 s of nothing (3 s right after joining) the dashboard asks for the address of the router (ARP), and joins again when ten questions in a row, one a second, bring nothing in either. When nothing comes in after that, the next time comes later and later (up to 21 minutes). A reviewer found two holes in the first version, before it was on the board: a router that did this within a minute of joining was never noticed, and one that was away while the rest of the network worked cost a good connection. The bench found a third in the second version: a router that did it twice in a row, the second time right after joining, was given up for good. On the board, 0 to 61 s after joining: a router that starts again at once 5 times, back within 38 s; one that is without power for a second (never noticed before) 5 times, back within 39 s. `test_wifi_join`, `bench_net.py again` |
| 127 | Network | low | The first time since the start that a working connection is lost Arduino tries again at once by itself (as in finding 53), which was only expected of a try that failed. The first refused try after it then waited 20 s for a try that nobody made. Found by a reviewer | fixed: the first loss counts as well |
| 128 | CAN | low | `stats` on the console reads the error counters while the CAN task can take the controller away (a new bitrate): use after free, in a window of microseconds. Found by a reviewer, not seen | fixed: a lock |
| 129 | CAN | low, suspected | More than 25 bus errors in a moment switch their interrupt off for a while (finding 12). The code of an error meanwhile stays unread, and until it is read no other one is said to interrupt: the count could stand still. Found by a reviewer in the header of ESP-IDF, not seen | the code is read before the interrupt is switched on again |
| 130 | Web page | low | A message at the top ("Counters cleared.") can lie over a button for 3.5 s, and a tap there did nothing | fixed: a tap takes the message away; the test fails without it |
| 131 | Alarms | high | False alarms "RPM signal lost", "CLT signal lost" and so on, found by the first long run in its seventh round: the bus had another bitrate for 3 s. With only the ECU and the dashboard on the bus the dashboard only listens for 2 s after that, and the ECU repeats one frame meanwhile: one message, and then nothing again. The silence before it had been counted in the usual time between messages, so the second silence was not seen as one, and every other signal was called lost (the rest of finding 23). A bad contact does the same | fixed: a silence counts in no time between messages, not of the bus and not of a signal. `test_back_in_pieces` and `test_a_bus_that_comes_and_goes` fail without it. On the board (`tools/bench_long.py --only bitrate`): 19 false alarms in 5 times before, none in 5 times now |
| 132 | CAN | high | A bad contact of the dashboard itself put the ECU off the bus: 12 to 17 times in five seconds with a contact that opened and closed about every millisecond (`bench.py contact`, with a contact played by the firmware of `tools/bench_hooks`). Each frame that the dashboard reads wrong it answers with an error frame, and `BusGuard` only looks at whole seconds. Older than this branch; found with the question of 25 December whether the ECU stays on the bus | fixed: the interrupt counts what the ECU's error counter can have become and takes the TX pin off the controller in time (`dash::HarmLimit`); a model of the ECU's controller with 400 bad contacts goes bus-off without it and never with it (`test_a_bad_contact_does_not_put_the_ecu_off_the_bus`), and on the board seven kinds of bad contact give 0 times bus-off |
| 133 | CAN | high | Found by the seventh reviewer in the first version of the repair of 132, with a model of the ECU's controller: with an automatic bitrate the pause was skipped (5 times bus-off in a minute); a pause could last for hours with one error every 250 ms; without an upper limit 8 of 4,000 bad contacts still put the ECU off the bus; and errors that the dashboard made itself after it had stopped were counted | fixed: the order in `guardBus`, a pause ends after two quiet seconds, from `HarmLimit::kHeavy` on ten clean seconds first. The model is a test now (`test_a_bad_contact_does_not_put_the_ecu_off_the_bus`); in the reviewer's own 0 of 4,000 contacts of a minute and 0 of 800 of ten minutes |
| 134 | Alarms | medium | From the same review, also in this new code: one error every 0.6 s on a wire that hangs loose hid "No CAN data" and gave no notice either; while 20 % of the frames went wrong, a signal that was really lost got its alarm after half an hour | fixed: `dash::HeldUp` begins with two looks of five, and `Excuse::Part`. Both have a test |
| 135 | CAN | high for an ECU with few messages | From the second round of the seventh reviewer, older than this branch: of an ECU that sends less than some 50 frames a second one error is 2 % of a second already, so an error every 2 s took the values away for 244 s of ten minutes (36 frames a second, in the model) | fixed: a second is only bad with three errors, or without one good frame (`BusGuard::kFewErrors`); in the model 0 s, and still no contact that puts the ECU off the bus |
| 136 | Alarms | medium | The same round, about the repairs of 133 and 134: five minutes without values after noise while starting, with an ECU of 11 frames a second and an error now and then; noise at random moments on a loose wire still hid the alarm for a part of the time; false "signal lost" with a bad contact of some seconds | fixed: half a minute at most; `dash::HeldUp` only begins with repeated frames, or when something happens nearly all the time, once the values are away; `Excuse::Part` only when somebody else acknowledges. Checked with the reviewer's own programs |
| 137 | CAN | medium | From the third round of the seventh reviewer, older than this branch: alone with the ECU and with a contact that rattles, the frame that the ECU repeats comes in with gaps, and `dash::RepeatFilter` took it for a new one. So an old value could pass for a new one, the dashboard could believe until a restart that another device acknowledges (19 of 800 contacts in the model, with waits of up to 300 s), and nothing was shown while the values were away (22 of 1,000, more than 10 s) | fixed: while there are errors on the bus and nobody else is known to acknowledge, the same frame again is a repeat, also after a longer time; the calm notice also comes when only a value now and then gets through. In the model 0 of 1,600, values back within 11 s after the contact is good again. What it costs: an ECU with one single message that never changes shows no values while the dashboard only listens and there are errors |
| 138 | CAN | medium | From the last look of the seventh reviewer, made by the repair of 137: with another device that acknowledges, errors every second, and one message that is most of the traffic and hardly changes, its frames counted as repeats, so "CAN trouble" stayed on while all values came in (74 of 90 s in the model) | fixed: when the ID was another one three times within a second, nothing is stuck and the frames are new. In the model at most 0.1 s, and still no other device seen by mistake |
| 139 | Web | medium | Found while measuring the pauses, older than this branch: choosing a page on the web page while the choice before it is just being written (2 s after it) was refused with "That page does not exist (or the screen is busy)", as the request waited 100 ms at the most | fixed: it waits for that, and "busy" is a 503 of its own; `tools/bench_pauses.py` stopped at it within four changes of the page |
| 140 | Screen | low | Found with the baseline at the end, made on 23 December: the first page came 0.4 s later than on main, as blocks of a little over 512 bytes had moved to PSRAM | fixed: the limit is 700 bytes, which costs 5 KB of the internal memory (see the measurements) |
| 141 | Tests | low | `test_two_threads_lose_nothing_unsaid` failed once in the last round: when the ring was full at the very last sample, the test offered that one again and took the empty gap for a mistake (393 of 20,000 times with short runs, always there). The dashboard never offers a sample twice | the test allows it for the last one; 0 of 20,000 |

### 1. The right bitrate is rejected for a few error frames

- **Again:** simulator on 250 kbit/s, the dashboard's profile on auto. `reboot` in the dashboard's console a few times and look at the
  lines with `[can] probe`. When it goes wrong: `250 kbit/s: 119 frames, 5 errors`, "no clean frames; using 500 kbit/s", and only 6 s
  later "detected 250 kbit/s".
- **Cause:** with only the ECU and the dashboard on the bus nobody acknowledges while the dashboard listens, so the ECU's first frames end
  in error frames. `bitrate::detect` wants a window without any error, although 119 frames with a right checksum are proof enough.
- **Fix:** `dash::BitrateProbe` judges what is heard (5 frames in a row without an error, or 2 on a slow bus), the detection goes round more
  than once, stays where it is on a silent bus and goes on at the first error; after only errors it tries again after 1 s instead of 5.
- **Tested:** `test/test_bitrate_probe` (10 cases, one with the numbers above). On the board 40 restarts: 2.3 s, half of them and the slowest alike (before: 2.2 and 8.6 s).

### 8. The dashboard keeps the bus busy itself

- **Again:** only the two boards on the bus, the simulator with `ack on`, `resend on`, running at 250 kbit/s, and then `bitrate 500`. In about half of the tries the dashboard
  stays on "running, 250 kbit/s" with not one message or error more, until it is restarted. `tools/bench.py recover --kinds bitrate --buses alone` has it.
- **Cause, measured** with `bpins` of the measuring build: the dashboard's TX line is low 36 % of the time, and the simulator counts 30 stuff errors every ms. The controller
  answers what it cannot read with an overload frame, that destroys the ECU's next try, and so on. The driver reports an overload frame as nothing at all, so the guard, which
  looked at errors, saw a silent bus.
- **Fix:** the guard also looks at the line itself: a second without a good message in which the line does move is a wrong bitrate too. The dashboard then lets go of the bus and looks
  for the bitrate. That second begins at the last good message now, not at the next whole second, which saves up to a second for every wrong bitrate.
- **In the car** an ECU does not change its bitrate while it runs, so it is unlikely there; but nothing except pulling the plug would have ended it.

### 12. A storm of errors restarts the dashboard

- **Again:** `tools/bench.py recover --kinds bitrate --buses alone` on the firmware before the fix. The crash report on the console (`crash`): "interrupts were off for too long on
  core 1", in `CanDriver::onError`.
- **Cause:** the driver has an interrupt for each bus error. Its handler runs from flash, that is shared with the picture memory, so it takes a few microseconds to tens of them. At 40 errors
  a millisecond the next one is there before this one is done.
- **Fix:** after 25 errors the interrupt goes off until the CAN task has had its turn, at most every 5 ms (`dash::ErrorBudget`, `twai_diag::allowErrors`). So at most 5000 errors a
  second are counted. The rules of the guard need 20.
- **In the car** a bad contact or a disturbance on the wires could have done the same, so this one mattered.

### 13. A console that hears nothing

- **Cause:** what the PC sent before `Serial.begin()` stays in the USB port, `begin()` clears the interrupt for it, and the port takes nothing new until somebody reads the old. The port
  is not restarted with the chip, so a restart does not help either; flashing did.
- **Fix:** read what is in the port once, right after `begin()`. Only the bench and somebody with a serial monitor ever notice it.

### 5. Stamps of weeks ago

- **Again:** `msElapsed(25 days, 0, 2 s)` was false, and `msAge` said 0; `test/test_ms_time` has it for 1 to 49 days.
- **Cause:** `ms_time.h` counted the difference signed, to take a stamp of another task that is a little later than `now` as new.
- **Fix:** only a stamp up to a minute later is new, as `ValueTable` did already. `msDue` is for what may not have been looked at for weeks (a log's next row).

### 6. Automatic mapping

- **Again:** `node test/js/dbc_corpus.mjs --all` has every file and answer; `test/js/automap_corpus.test.mjs` fails on any wrong one.
- **Cause:** a name that only looked like it was enough, whatever its unit, range or message said; signals with equally good names were chosen between by their order.
- **Fix:** a channel only gets a signal when the name, the unit, the place in the message and what is on the bus leave one answer. With any doubt it stays
  without one, and the Profiles tab asks, with the candidates, their value of now and the reason. The rules are in `docs/profile-schema.md`.
- **Tested:** the list grew to 105 files (364 right, 0 wrong, 60 asked). Checked apart from that with four files that were not used while writing it (names of MaxxECU,
  Link, ECUMaster and a factory ECU): 36 channels right, 0 wrong. The built-in profiles did not change.
- **Stays:** a digit that is lost from an ID or a factor, in a line that is otherwise right, cannot be seen.

## Measurements

### Before

Measured on 2026-12-23 with `tools/bench_speed.py`, the simulator on `drive` (410 messages a second, 250 kbit/s), brightness 8, 25 s a page. "Old" is
5a47110, from before the logs; "main" is 03e5ed3. No message was lost on any page. Times in ms, memory in KB (internal).

| Page | Version | Updates/s | Longer than 33 ms | Took: half / 95 % / most | Longest pause | GIF/s | Free | Lowest |
|---|---|---|---|---|---|---|---|---|
| quiet | old | 30.3 | 0 of 765 | 4.5 / 6.0 / 8.2 | 33.5 | - | 76 | 37.5 |
| heavy | old | 30.3 | 30 of 766 | 26.5 / 32.5 / 36.9 | 37.0 | 20.0 | 62 | 37.5 |
| rolling scale over GIF | old | 30.3 | 13 of 766 | 30.5 / 32.5 / 45.2 | 45.3 | 20.0 | 58 | 29.4 |
| quiet | main | 30.3 | 0 of 765 | 4.5 / 6.0 / 8.3 | 33.5 | - | 65 | 27.5 |
| heavy | main | 30.3 | 29 of 764 | 27.0 / 32.5 / 51.4 | 51.6 | 20.0 | 51 | 27.5 |
| heavy, logs | main | 30.3 | 40 of 765 | 27.0 / 33.5 / 53.3 | 53.4 | 20.0 | 47 | 27.1 |
| heavy, most logs | main | 30.3 | 31 of 765 | 27.0 / 33.0 / 63.4 | 63.5 | 20.0 | 43 | 22.1 |
| heavy, logs, download | main | 30.3 | 108 of 764 | 28.0 / 36.5 / 87.2 | 87.3 | 20.0 | 43 | 19.2 |
| map over GIF, logs | main | 30.3 | 3 of 765 | 25.5 / 29.0 / 56.3 | 56.3 | 20.0 | 39 | 18.8 |
| rolling scale over GIF | main | 30.3 | 36 of 765 | 31.0 / 33.0 / 45.7 | 47.3 | 20.0 | 39 | 16.8 |

"Lowest" is since the start, so over the pages above it as well, and the first page has it from loading the trial page.
How busy the cores are (0 / 1), main: quiet 16 / 15 %, heavy with logs 27 / 66 %, map 29 / 60 %, rolling scale 46 / 81 %. The chip: 45 °C (quiet) to 47 °C.
Stacks, the least that was left on main: draw_help 2072 (old: 1224), console 1076 (with the bench's own commands), log 2552, the others over 1600 bytes.

The start (five restarts each, with the user's own startup animation of 5 s): the program runs after 0.52 (old) / 0.56 s (main), the first picture 3.48 / 3.58 s, the page and the
values 8.98 / 9.21 s; internal memory free 72.5 / 55.7 KB, at the least 67.3 / 49.9 KB.

Joining the home network after `reboot`, firmware a13c8b7, 19 restarts (20 started, the last one not counted): 13 times within 6 s, once 7.7 s, once 11.8 s and then
lost again, 4 times 25 to 33 s. Half within 5.2 s, 90 % within 25.8 s. The CAN bitrate (250 kbit/s, simulator on `drive`): found after 2.2 to 2.6 s, once 8.6 s.

### Now, on the same pages

Firmware 20efd81, before the change of the memory limit (finding 15), measured in the same way on the same evening. No message was lost.

| Page | Updates/s | Longer than 33 ms | Took: half / 95 % / most | Longest pause | GIF/s | Free | Lowest |
|---|---|---|---|---|---|---|---|
| quiet | **58.8** | 0 of 1484 | 4.0 / 5.5 / 9.5 | **19.7** | - | 66 | 30.7 |
| heavy | 30.3 | 31 of 764 | 26.5 / 32.5 / 49.3 | 49.5 | 20.0 | 52 | 30.2 |
| heavy, logs | 30.3 | 28 of 766 | 26.5 / 32.5 / 73.6 | 73.7 | 20.0 | 47 | 28.3 |
| heavy, most logs | 30.3 | 37 of 765 | 27.0 / 33.0 / 53.8 | 54.0 | 20.0 | 44 | 22.6 |
| heavy, logs, download | 30.3 | 179 of 765 | 29.0 / 38.5 / 60.0 | 60.1 | 20.0 | 44 | 20.1 |
| map over GIF, logs | 30.3 | 5 of 764 | 25.5 / 28.5 / 78.1 | 78.6 | 19.9 | 40 | 19.9 |
| rolling scale over GIF | 30.3 | 25 of 764 | 30.5 / 33.0 / 40.5 | 43.5 | 20.0 | 40 | 17.6 |

The start, five restarts: the program after 0.49 s, the first picture 3.51 s, the page and the values 9.11 s (main: 0.56, 3.58 and 9.21).

What `malloc()` takes from PSRAM, larger than 512 bytes instead of 4096, in turn on the board, 25 s a page:

| Page | 4096: free / lowest | 512: free / lowest | 4096: longer than 33 ms | 512: longer than 33 ms |
|---|---|---|---|---|
| heavy, most logs, everything over the limit in PSRAM | 45 / 22 to 27 | 79 / 62 | 38 and 39 of 765 | 50 and 29 |
| heavy, logs, download, the same | 45 / 21 to 22 | 80 / 62 | 98 and 80 of 765 | 134 and 115 |
| heavy, most logs, what the parts of a page keep (1 to 4 KB each) in internal RAM | 45 / 18 to 26 | 71 / 55 | 40 and 33 of 765 | 35 and 38 |
| heavy, logs, download, the same | 45 / 18 to 22 | 72 / 55 | 75 and 86 of 765 | 89 and 68 |

The last two are how it was until 25 December. The baseline showed then that the first page came 0.4 s later than on main. With the same firmware and another limit (`bext`), two starts
each, and the heaviest page (rolling scale over GIF) for 15 s:

| Limit | First page after | Free, just started | Rolling scale: longer than 33 ms |
|---|---|---|---|
| 512 | 9.78 to 9.86 s | 76 KB | 42 to 69 of 463 |
| **700** | 9.44, 9.45 s | 71 KB | 52 |
| 920, 940, 1010, 1024 | 9.40 to 9.53 s | 65 to 69 KB | 43 to 68 |
| 4096 | 9.43 to 9.55 s | 54 KB | 36, 49 |
| main (4096) | 9.48, 9.48 s | 56 KB | 18 |

So it is 700 now.

Loading the web page from the dashboard itself, over the home network (3 to 5 ms away), Chrome 159 with a processor four times as slow, the median of three
(`tools/page_speed.mjs http://<address>/`), ME442 with values coming in:

| Until the Live tab can be used | main | Now |
|---|---|---|
| First visit | 2380 ms (109 requests, 368 KB) | **796 ms** (38 requests, 120 KB) |
| Second visit | 1758 ms (107 requests, 40 KB) | **318 ms** (6 requests, 11 KB) |
| Reload | 1750 ms | **196 ms** |

Display opened at that very moment, the first time: 1.3 s (main: 0.3 s, as it had loaded everything by then). An upload goes at 66 to 77 KB/s, on main as well as now.

The web page itself, on a PC with the processor four times as slow and a slow link (mock server):

| What | Result |
|---|---|
| Losing work (`tools/page_work.mjs`): connection gone while editing, two tabs, tapping Save twice, the back button, reloading | 7 cases, all right in Chromium, WebKit and Firefox |
| A tap until something happens (`tools/page_smooth.mjs`) | 48 to 72 ms; once 104 ms while other tests ran beside it |
| Scrolling, dragging in the editor, a graph with a log of an hour | 17 ms a picture |
| Open for an hour with values coming in (`tools/page_smooth.mjs --open=60`) | memory 1801 -> 1837 KB, 458 -> 465 elements, 4 to 6 % busy all the time |
| All tabs and windows (`tools/page_layout.mjs`), 240 to 1440 wide, upright and on its side, large letters, notch | nothing sideways, cut off or too small. The only reports left are a toast that covers a button for a moment, and arrows that were still turning |
| Keyboard open (380 high) | Chromium: every field in sight. Firefox: 5 fields a few pixels under a bar |

Storing and reading back (`tools/bench_store.py`, on the board): built-in profiles, a picture of 2 MB, a startup animation, a display.json with 8 pages and a profile
of 2356 messages (3141 KB, 53 s) all come back byte for byte. Eleven broken files were refused with a reason, and the room was back after removing.
With the storage full, two logs made way for a picture and the settings could still be saved.

Dimming when hot (`test heat`, on the board): 95 °C with the switch off changes nothing; with it on the screen dims, stays so at 77 °C, and the chosen brightness stays what it was.
Back at 70 °C it is as bright as chosen again after 89 s, and it stays so.

A full bus (`tools/bench.py full`, Haltech, 300 different IDs, 24 December). Messages sent, and how many of them did not arrive:

| Bitrate | Messages a second | Logs off | Two browsers reading, logs off | With a log of the drive |
|---|---|---|---|---|
| 125 | 1021 | 0 of 12,506 | 0 of 12,508 | 40 of 12,492 |
| 250 | 2038 | 0 of 24,944 | 0 of 24,920 | 85 of 24,999 |
| 500 | 3991 | 0 of 48,822 | 0 of 48,765 | 194 of 48,815 |
| 1000 | 7161 | 0 of 87,594 | 0 of 87,849 | 494 of 87,787 |

Once more after the repair of finding 125, now with a look at every ID and its content (all as sent): 0 missing with the logs off and with two browsers, and with a log 32, 121, 185 and 333.

The bitrate itself was found within 0.1 to 0.5 s. What a log costs is finding 84.

Trouble on the bus (`tools/bench.py recover`, Haltech, 24 December), 156 times: values back after silence and disturbances within 0.19 s at the most, after another bitrate within 1.79 s, after a
restart within 2.47 s; as well with other devices on the bus as with only the ECU. That is with the trouble far enough apart: after trouble that comes back within ten minutes the
dashboard waits longer on purpose (see the choices).

The home network, with the simulator's board as the router and as a phone (`tools/bench_net.py`, 24 December):

| What | Result |
|---|---|
| A network that is added, 5 times | joined within 4.3 s |
| The router is switched off for 3, 12 or 45 s, 5 times | noticed within 0.1 s (8.5 s once, when its goodbye got lost), joined again within 19.7 s after it was back |
| The router starts again at once, 0 to 61 s after joining, 5 times | joined again within 38 s |
| The router is without power for a second, 0 to 61 s after joining, 5 times | joined again within 39 s (before finding 126: not at all) |
| The router moves to another channel, 5 times | joined again within 17.4 s |
| Another range of addresses; one that is the dashboard's own (192.168.4.x) | joined with the new address; refused, and it says why |
| Two networks on the list, of which the other one is there each time, 4 times | joined within 12.5 s |
| A wrong password | said after 13.9 s; joined by itself once the router has the right one |
| The own Wi-Fi goes off after its time | not in the 200 s that a phone downloaded 13 MB, although its time was one minute; 10 minutes after the phone had left |
| A weak signal (the router at 2 dBm) | joined after 4.2 s, still there after 20 s |
| A phone on the own Wi-Fi that walks away and comes back, 5 times | on it within 1.9 s |
| A phone that asks all the time | `/api/info` 60 times, the page 301 times, a picture of 1.3 MB twice: none failed; the screen stays at 30 a second, once 91 ms between two pictures |

Searching and installing from GitHub (24 December): a firmware that calls itself 0.9.0 found release 0.9.1, installed it and started with it ("installed 0.9.1 from 0.9.0").

The power that goes at any moment (`tools/bench_power.py --count 210`, seed 203943717, 23 December): 210 resets at random moments while a display.json, device.json, the chosen page, a
picture, the startup animation, a profile or a log was written. Nothing was damaged and the dashboard always started; 69 times the new version was there, otherwise the old one. The page
was back within 10.1 s after 207 of them, and after 16.3, 17.4 and 44.9 s after the others: that is the home network (finding 2).

A real drive, played 36 times with the simulator as the ME442 (`tools/bench_drive.py --count 36`, 24 December; the dashboard on before the ECU, the ECU first, or both at once; while
the starter turns nothing, messages away for 0.1 to 1.5 s, or the dashboard that restarts; switched off with or without a word of it, and on again after 1 to 6 s):

| | Slowest of 36 |
|---|---|
| Values there after the ignition, the dashboard on already | 0.09 s |
| Values there after a start or restart of the dashboard | 3.13 s (without a startup animation, as after a dip of the voltage) |
| Values back after messages fell away | 0.09 s |
| Alarms that were not true | 0 (finding 54 was found with this) |
| Logs that could not be read | 0 |

Logs compared with what the simulator sent (`tools/bench_logs.py`): 40 steps of 5 values and 0 samples wrong, a sample every 50 ms (59 at most) and no holes; starting, stopping, marking,
saving and removing in every order, a restart in the middle, drives of a few seconds, and 60 saved logs (50 stay, the last ones): all as it should be.

Updates over Wi-Fi (`tools/bench_ota.py`, 24 December, files made from the firmware itself): refused with a reason and without a change were an empty file, text, half a file, all
but the last byte, one for another app, without the marker and for another chip. Broken off at 0, 2, 50, 97 and 99.99 %: nothing changed, and the next update could begin. 2590 KB
went in 23 s, and the new firmware's page answered 9.1 s later; going back to the version before works; a reset while it is on trial, a firmware that crashes at the start (20 s) and one
that starts without a web page (73 s) all go back by themselves, and the page says so. 15 resets at random moments during an update: it always started, 3 times with the new firmware.
All settings, profiles and pictures were the same after each of these.

When things go wrong with the storage (`tools/bench_store.py tight reserve unread early`): with 100 KB free no log is lost and the page says why nothing is written; after a large picture
during a drive the logs count on the room that is really there (2058 of 2060 KB); half a display.json is said on the page, nothing is written over it by a page switch and two restarts,
and with the file back all 6 pages are there again; a page chosen right before a restart is the page after it, and a recording stopped 7 s after the start is there whole.

The console says `i2c_master_transmit_receive failed: ... ESP_ERR_INVALID_STATE` about once a minute. That is no fault: the touch controller is put to sleep and woken every 60 s on
purpose (`touchpanel::nap`), it is asked until it does not answer any more, and Arduino writes a line for every transfer without an answer.

On a slow phone (4 times slower) with slow Wi-Fi (150 KB/s, 80 ms there and back) every tap but the very first got its answer within 60 ms, scrolling and dragging go at 60 pictures a
second and nothing jumps (`tools/page_smooth.mjs` through `tools/slow_link.mjs`).

The heavy pages again on 24 December, with everything up to finding 77: quiet 58.8 updates a second, longest pause 20.5 ms; the others 30.2 or 30.3, 6 to 48 of 766 longer than 33 ms (136 while
a log is downloaded), at least 58.2 KB of internal memory free. Loading the web page from the board: 1037, 549 and 316 ms (first, second, reload), with one tab's code more than before.

### The baseline again, at the end

25 December, one after the other on the same board with the same storage, the simulator and the pages as [before](#before): "old" 5a47110, "main" 03e5ed3, "now" abd3022 (the limit of finding 140). No message was
lost on any page. Times in ms, memory in KB (internal), 25 s a page.

| Page | Version | Updates/s | Longer than 33 ms | Took: half / 95 % / most | Longest pause | Free | Lowest |
|---|---|---|---|---|---|---|---|
| quiet | old | 30.3 | 0 of 765 | 4.0 / 6.0 / 8.3 | 34.8 | 77 | 48.7 |
| | main | 30.3 | 0 of 765 | 4.5 / 5.5 / 12.3 | 33.5 | 61 | 27.4 |
| | **now** | **58.8** | 0 of 1484 | 4.0 / 5.5 / 8.5 | **17.9** | 74 | **56.9** |
| heavy | old | 30.3 | 29 of 766 | 27.0 / 33.0 / 37.5 | 37.5 | 63 | 48.7 |
| | main | 30.3 | 30 of 764 | 26.5 / 33.0 / 45.9 | 45.9 | 46 | 27.4 |
| | **now** | 30.3 | 33 of 765 | 27.5 / 33.0 / 45.7 | 45.9 | 66 | 56.9 |
| heavy, logs | main | 30.2 | 40 of 763 | 26.5 / 33.5 / 87.5 | 87.6 | 46 | 22.5 |
| | **now** | 30.2 | 55 of 763 | 27.0 / 34.0 / 88.9 | 90.5 | 66 | 56.9 |
| heavy, most logs | main | 30.3 | 40 of 764 | 27.0 / 33.5 / 83.8 | 83.8 | 43 | 20.0 |
| | **now** | 30.3 | 48 of 764 | 27.5 / 34.5 / 55.5 | 55.9 | 65 | 56.9 |
| heavy, logs, download | main | 30.3 | 170 of 766 | 29.0 / 37.5 / 81.1 | 81.2 | 44 | 18.8 |
| | **now** | 30.3 | 255 of 764 | 30.5 / 40.0 / 70.2 | 70.4 | 66 | 56.4 |
| map over GIF, logs | main | 30.2 | 10 of 764 | 25.5 / 30.5 / 82.8 | 83.2 | 40 | 18.8 |
| | **now** | 30.2 | 12 of 763 | 26.0 / 31.5 / 91.5 | 93.2 | 68 | 55.8 |
| rolling scale over GIF | old | 30.3 | 11 of 764 | 30.5 / 32.5 / 45.1 | 44.7 | 59 | 40.5 |
| | main | 30.3 | 14 of 765 | 30.5 / 32.5 / 46.6 | 47.6 | 40 | 15.8 |
| | **now** | 30.3 | 119 of 765 | 31.5 / 34.0 / 49.9 | 50.0 | 73 | 55.8 |

How busy the cores are (0 / 1), main and now: quiet 11 / 16 and 19 / 27 %, heavy with logs 28 / 66 and 29 / 68 %, rolling scale 46 / 81 and 47 / 84 %. The chip: 38 to 41 °C, the same for all three (a colder room than on the 23rd).

The late updates of the heavy pages did not become fewer. The heaviest one takes 30 to 32 ms for an update of 33, so half a millisecond decides how many are late, and that differs from one measurement to the next:
main had 14, 18 and 74 of them on this day, now 100 and 119, and the firmware of 23 December 17:22 (20efd81) 39 and 111. What is sure is some 0.5 to 1 ms more for each update, probably because needles and scales
now run on between two readings, so that every update has something to draw. The pace stays 30 a second.

| | main | Now |
|---|---|---|
| The program runs / the first picture after | 0.55 / 3.60 s | 0.51 / 3.78 s |
| The page and the values after (with the user's startup animation of 5 s) | 9.20 s | 9.43 s |
| The web page usable: first visit, again, reload | 2191, 1728, 1539 ms | **1002, 458, 201 ms** |
| Requests and KB until then | 107, 367 KB | 38, 124 KB |
| Joined with the home network, 20 restarts | (23 December, 19 restarts) half within 5.2 s, 4 times 25 to 33 s | 7.0 to 7.6 s, every time |

Right after one another (`ab.sh`, two starts each) main had its first page after 9.48 s and now 9.41 s: the start differs a little from one series to the next.

Half an hour of everything at once with this version (`tools/bench_long.py --hours 0.5 --seed 21`): 6 of 6 rounds right, 1.1 % of the updates late (2.0 % in the two hours before, with the limit of 512 bytes), the longest
pause of a round 125 to 175 ms (150 to 354), internal memory 69 KB at the beginning and the end and 51.0 KB at the least.

### The wait after errors on the bus

On the board, 25 December. "Alone": the simulator sends a frame again until it is acknowledged, and only the dashboard can do that. "Others": its frames need no acknowledge, as when a
third device gives it. A real third device was not there.

| | Alone | Others |
|---|---|---|
| `bench.py who`: 125, 250, 500, 1000 kbit/s, ME442; 500 with a full bus of 300 IDs; 1000 with Haltech | seen as alone 12 of 12 times | taken for alone 0 of 12 times |
| Values back after a first and a second disturbance (from the end of it) | 0.7 to 0.9 s, 2.7 to 2.8 s | never away for longer than the disturbance and 0.8 s |
| `bench.py repeats`: disturbances of 3 s, one after the other | back within 11 s of the start of each (waits of 10 s); before up to 5 minutes. An old value was shown 0 times | 0.1 to 0.2 s |

`bench.py contact`, five seconds of a bad contact of the dashboard itself, alone with the ECU:

| Open / closed, about | ECU off the bus before | Now | Values back after it |
|---|---|---|---|
| 0.1 / 20 ms, 0.1 / 3 ms | 0, 0 | 0, 0 | 2.2, 2.1 s |
| 0.3 / 1 ms | **12 times** | 0 | 2.2 s |
| 1 / 1 ms | **17 times** | 0 | 2.1 s |
| 5 / 5 ms, 30 / 30 ms, 200 / 200 ms | 0, 0, 0 | 0, 0, 0 | 2.1, 2.2, 0.0 s |

On the screen (pictures of what goes to the panel): nothing but "--" during a short disturbance, the small label "CAN trouble, trying again" after 3 s, gone with the first values. No "No CAN data" and no lost
signal in three disturbances.

### Twelve hours

`tools/bench_long.py --hours 12` with the ME442 simulator, the web page open next to it (`tools/page_smooth.mjs --open=715`), 24 and 25 December, firmware of 5fd1564. Every ten minutes driving on six pages,
a picture, a recording, a profile or the settings, and the bus silent, disturbed, at another bitrate, or the ignition off and on.

| | First hours | Last hours |
|---|---|---|
| Rounds with something wrong (a restart, a value that stays, a false alarm, a log that cannot be read) | 0 | 0 of 72 in all |
| Internal memory free, by page (1 to 6) | 71.4, 66.0, 69.4, 72.9, 66.0, 67.6 KB | 71.4, 66.1, 69.6, 73.1, 66.2, 67.9 KB |
| PSRAM free, by page | 7988, 6273, 6442, 6275, 7669, 7891 KB | 7987, 6275, 6441, 6275, 7670, 7893 KB |
| Least internal memory free | 57.7 KB | 51.9 KB |
| Updates that were late | 1.93 % | 1.86 % |
| Values back after trouble | 0.1 to 0.2 s; after another bitrate or a disturbance 0.1 to 2.3 s | the same |
| The web page | 1827 KB, 474 elements | 1892 KB, 474 elements; 0.7 to 1 % busy |

The script itself says FAIL about the PSRAM: it compared rounds that ended on different pages. It looks at page 1 from now on.

### Two hours with the last version

`tools/bench_long.py --hours 2 --round 300 --seed 12`, 25 December 09:55 to 11:55, firmware 1cc1a66, the web page open next to it, now also with a bad contact of the dashboard as trouble: 24 of 24 rounds
right, no message lost, values back within 0.1 s after silence and the ignition, 1.3 s after a disturbance or another bitrate, and 2.0 s after a bad contact. Internal memory 72.2 KB at the beginning and 72.3 KB at the end,
57.7 KB at the least; 2.0 % of the updates late. The web page: 1701 to 1897 KB, 0.7 % busy.

### An empty board and safe mode

`tools/bench_empty.py --erase --pins "43 44" --shots <folder>`, 25 December, all 35 checks right, and the pictures of the screen looked at. (`--pins`, as the two CAN wires of this bench are the other way round than a new
board expects.)

- **First start with nothing on it:** the storage is made once, the built-in ECUs are there, and the dashboard makes a password of its own for its Wi-Fi (10 characters, the same after a restart). The screen says "Scan with
  your phone", with a QR code, the name and the password. Every address of the web page that was asked answers.
- **After choosing the ME442:** 16 values within 10 s, on the standard page, and again after a restart.
- **Six crashes in a row** (`test crash`): after the third the standard page with the 16 values and "SAFE" next to the bitrate, after the sixth no values, with "Safe mode: no values" in red above the QR code. The web page says why
  each time. After `reboot` everything is as before.
- The standard is a screen that is turned a quarter (`rotation` 1, from the first version on); on the user's board it is 0.
- **A phone on the own Wi-Fi** (`tools/bench_net.py phone`): on it within 1.3 s, 5 of 5 times, and Android's own check (`/generate_204`) gets a redirect to the page every time.

### Where the longest pauses come from

In the twelve hours the longest pause of a round was 160 to 330 ms. `tools/bench_pauses.py --count 5`, 25 December, ms, half of the five / most; the new firmware twice:

| What was done | Before this round (main) | Now | Now, again |
|---|---|---|---|
| nothing | 34 / 34 | 21 / 22 | 21 / 21 |
| another page | 75 / 131 | 104 / 194 | 108 / 167 |
| storing a picture | 50 / 55 | 37 / 44 | 39 / 51 |
| storing a profile | 105 / 229 | 98 / 187 | 90 / 309 |
| storing the settings | 51 / 56 | 54 / 138 | 50 / 196 |
| another page while a picture is stored | 237 / 376 | 339 / 461 | 194 / 365 |
| another page while a profile is stored | 224 / 284 | 243 / 466 | 252 / 478 |
| another page while the settings are stored | 194 / 230 | 176 / 402 | 144 / 281 |

So it is one update that takes longer: the first one of another page, which opens files and paints the plates, and it waits when the storage is being written from the
web page at that moment. While driving nothing is stored from the web page, and the logs are written in small pieces between two updates. Going to another page takes some
25 ms longer than before on average (120 against 93 ms, of ten and five times); that is left as it is.

### Frames that nobody sent

Finding 125. A measuring build kept the interrupts of the CAN task's core off for 1 to 30 ms, over and over, on a full bus of 250 kbit/s: what an erase of the flash does, without wearing it. The frames
of the simulator's `crowd` count on, so each can be checked by itself. 2,700 times take a minute.

| Firmware | Interrupt held up | Buffer ran over | Wrong frames |
|---|---|---|---|
| as it was | 2,700 times | 2,561 times | 1,919 |
| as it was, and the buffer begun again after the first wrong frame | 2,700 times | 2,548 times | 3, one each time that it went wrong |
| begun again at the first missed frame | 24,000 times | 22,685 times | 0 |
| now: begun again right after the next frame | 13,500 times | 12,674 times | 0 |
| now, at 1 Mbit/s, held up to 20 ms | 7,500 times | 7,514 times | 0 |

At the first missed frame it broke off the acknowledging of a frame in 11 of 1,145 times, so the simulator had to send that one again. Right after the next frame that was 0 of 1,140 times.

When it runs over twice without a frame in between, the buffer is not empty in the interrupt that should begin it again. The first frame of that interrupt is left out then, as it can be the one that is
made of pieces (a reviewer worked this out on a model). `bblock` holds the interrupt up twice in a row half of the time for it.

What was suspected first, a buffer with 64 frames as on the ESP32, is not it: it stood at 64 for 378 times without a wrong frame, before the repair, and it went wrong after 113, 1,196 and 2,974 times of all sizes.

## Proposed for CLAUDE.md

That file has the user's instructions, so it is not changed in this round. What is out of date in it or worth adding:

- "The mock fixes the web build id when it starts, so after changing web files it reports "new software" until it is restarted": not any more, it reads `web/` again when
  the page is opened.
- `tools/web_page.py` and `tools/web_page.mjs` are a pair (what index.html lists, the version in the addresses). A new tab needs `load: () => import('./pages/<id>.js')` in `app.js`.
- "A `malloc` of over 4096 bytes comes from PSRAM": over 700 bytes now (`src/main.cpp`), and `psram::NotInPsram` for what has to stay in internal RAM.
- Building blocks that came: `repeat_filter.h`, `storage_count.h` (with `storage::OpenFile`: a file that is read for longer is opened with it, or the free room is counted wrong),
  `frame_pace.h`, `value_glide.h`, `hot_dimmer.h`, `router_watch.h` (does the router still know the dashboard), `bus_company.h` (does another device acknowledge), `harm_limit.h` (what the ECU's error counter can have become, counted in the interrupt), `held_up.h` (when the screen says "CAN trouble" and which alarms it holds back); for the web page `numberField`, `firstWrong`, `showField`, `createPressWatch` (what a change draws again waits for the tap that ended the typing) and `readFile` (a file that the user chose) in `ui.js`,
  `screenToChange()` in `api.js` (display.json, to change one thing of it), and `DISPLAY_DRAFT` in `store.js`.
- What goes on after a tab was left (an upload, a backup) belongs to the module and not to one `mount()`: see `job` in `pages/backup_card.js` and `mounted` / `left` in `pages/profiles.js`.
- `lib/twai_diag` stands between the CAN driver and the chip, with functions that the linker puts in the place of the driver's own (`-Wl,--wrap=` in platformio.ini). After another version of
  the platform: `bench.py buffer` and `bench.py full`.
- `test/support/board`: a storage in memory with which a file of `src/` can be built in a native test.
- `tools/bench_store.py`, `bench_power.py`, `bench_web.py`, `bench_drive.py`, `bench_net.py`, `bench_ota.py`, `bench_logs.py`, `bench_pauses.py`, `bench_empty.py` (erases the dashboard) and `bench_long.py` next to `tools/bench.py` (what each does is at its top), and `tools/bench_hooks` for a measuring build.
- The rules of the automatic mapping: `dbc/signal_names.js`, `dbc/signal_choice.js`, with `test/js/dbc_corpus.mjs` as the list of files and right answers.

## Left for the user

Everything that needs hands, a real phone or the car. The full lists with what is measured are in [test-plan.md](test-plan.md) (sections 7 to 9); these are the short ones.

### At home, a quarter of an hour

The dashboard on the bench with the simulator (`scenario drive`), and the profile of the ME442 chosen.

1. **Phone on the dashboard's own Wi-Fi** (3 min): open `http://192.168.4.1/`. The Live tab can be used within 2 seconds, and within 1 second after a reload. Open every tab once. Nothing is
   cut off, and a field does not zoom the page in.
2. **Fingers, then the same with gloves** (3 min): swipe left and right, double tap, hold for a second ("Mark 1") and for two and a half ("Recording", a red dot). No page or mark by itself.
3. **The CAN wire** (3 min): pull it out: "No CAN data" and a red screen within a second, and no other alarm. Put it back: the values are there within 2 seconds. Three times, and once with a
   plug that is wiggled: then a small label "CAN trouble, trying again" can come instead, with the values back within some 12 seconds.
4. **How it looks** (3 min): the needles on a quiet page (59 updates a second now) next to a page with a GIF (30), and the map over a GIF. Do they move evenly?
5. **Hot screen** (1 min): Display tab, "Dim the screen when the display gets too hot" on; then on the console `test heat 95`: it dims in about 40 s, stays readable and says why. `test heat off`:
   it comes back by itself. Switch it off again if it is not wanted.
6. **Files on the phone** (2 min): send a GIF, open a log ("View"), download it. On an iPhone: can a minus and a decimal point be typed in a number field (Display tab, a value, "Gauge from")?

### In the car

Standing still, ignition off:

1. Power and wiring as in [hardware.md](hardware.md); 60 ohm between CANH and CANL; `pins 44 43` when the two CAN wires were swapped.
2. Choose the profile of the ECU: the active one, `my_ecu`, is empty, so with it nothing is shown. In the settings of now an alert on the RPM is always on ("above 0") and the oil pressure is
   called "hans": set those as they are meant.

Standing still, engine on:

3. Ignition on: values within about 3 seconds, the page on the phone within 10.
4. Start the engine, ten times, also right after switching off: no alarm, no restart that stays, values back at once.
5. Compare the values with another gauge or the ECU's software. CAN tab: note how often each ID really comes. Live tab, "CAN bus": no errors.
6. The CAN plug out and in, with the engine idling: "No CAN data", and the engine does not react.
7. Ignition off: no alarm that stays longer than 30 seconds. Ignition on again: the log of the last drive is on the Logs tab.
8. "Level now..." for the G-meter, on level ground.

Driving, with a passenger who looks at the screen:

9. Half an hour: no false alarm, no "CAN trouble", no restart. Readable in the sun, not too bright at night.
10. The G-meter: braking moves the ball up, a right-hand bend to the left. Calm on a bad road.
11. The map: the dot stands in the right cell, and the cells fill.
12. Hold a finger for a mark, once with gloves; on a bad road no marks by themselves.
13. Afterwards: download the log over the dashboard's own Wi-Fi, look at the graph, and at the temperature of the display itself (Device tab): that says whether the limit of 80 degrees is right.
