# Hardening round before the first car test

Started 2026-12-23 on branch `hardening`, from main `03e5ed3` (pull request 26 merged: the correction map and the logs,
logs without a date). The aim: robust, quick and pleasant to use before the dashboard goes into the car. No new
functions except dimming when the display gets hot (part 7).

This file is the working record: what was measured, every finding with how to see it again, what was done about it
and how that was tested, the choices made without the user, and where the work stands.

## Where the work stands

| Part | State |
|---|---|
| 0. Baseline | busy |
| 1. CAN, automatic mapping, sniffer | begun: findings 1 and 4 written, not on the board yet |
| 2. Storing, loading, updating | not started |
| 3. Network | begun: findings 2 and 3 written, not on the board yet |
| 4. Updates of the screen a second | a pace per page and needles that glide are written; to be judged by an A/B measurement |
| 5. The web page | begun: the layout of the tabs at 9 widths in 3 browsers; not yet the windows, the loading, the speed, and losing work |
| 6. Security | not started |
| 7. Dimming when hot | written with its tests; the sensor still has to be measured for the standard limit (80 °C until then) |
| 8. Memory, size, tidying up | not started |
| 9. Long run and last round | finding 5 (stamps of weeks ago); the rest not started |

**Next steps** (2026-12-23, second session):

1. Baseline, part 0: `tools/bench_speed.py pages` and `boot` with `.pio/hardening/fw-old.bin` (5a47110) and `fw-main.bin` (03e5ed3), both with the
   hooks of `tools/bench_hooks`; the simulator on `drive`, 250 kbit/s.
2. Findings 1 to 4 are written and pass their unit tests; build the firmware and try them on the board: `tools/bench.py recover` (needs the simulator
   firmware of this branch: `resend`, `jam`, `crowd`), `bootlog.py` for the Wi-Fi.
3. Two agents work in worktrees of their own: the loading of the web page, and the fuzzing. Their work comes on branches
   `worktree-agent-*` and is looked at before it is taken over.

The working copy of this branch is a worktree, `.claude/worktrees/agent-afd02ad37c2340dda` (its local branch is pushed to `origin/hardening`). The main folder
stays at an older commit until the end: bring it along with `git merge --ff-only origin/hardening`.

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

- The baseline runs with a trial build (`tools/bench_hooks`), so the user's own settings, pages and page password stay as they are.

- The first three failed tries to join the home network are repeated quickly (0.5, 1.5 and 4 s) before the 20 s that was decided earlier, which stays.
- Dimming when hot: the sensor is the one in the chip, right behind the screen. A limit of 50 to 100 °C can be chosen. It dims to 30 % of what was chosen, never
  below level 40 of 255 (or what was chosen, when that is darker), in 40 to 45 s, and comes back once it is 5 °C under the limit. The notice stands in the
  strip at the bottom of the page for 10 s and then 4 s of every minute, and only while no alert is on.
- The sniffer keeps 384 IDs apart instead of 96. The memory for it (22 KB) is PSRAM.

## Findings

Severity: **high** (wrong or missing information while driving, lost settings, a restart, a way in), **medium** (works,
but in a way that hinders or misleads), **low** (cosmetic, or very unlikely).

| # | Part | Severity | What | State |
|---|---|---|---|---|
| 1 | CAN | high | After a restart while the ECU sends, the bitrate is sometimes found only after 8.6 s (2 of 7 restarts): the right bitrate is rejected for a few error frames, and the next try waits 5 s | fix written, unit tests pass; not built for or tried on the board |
| 2 | Network | medium | When the first try to join the home network fails, the dashboard waits 20 s although the router takes the next try: 25 to 33 s in 4 of 19 restarts (reasons 2, 4 and 200) | fix written, unit tests pass; not on the board yet |
| 3 | Network | medium | Joined, but deaf: nothing of the router comes in and after 6 s the connection is lost (reason 200), 2 of 19 restarts | cause not proven; first suspect: the own Wi-Fi starts on channel 1 and has to move to the router's channel at that moment |
| 4 | Sniffer | medium | Not more than 96 IDs; the messages of the others were only counted. And every row was written again three times a second | fix written, unit tests pass; not on the board yet |
| 5 | All | low | A stamp of 25 to 49 days ago counted as one of the future, so as brand new: something that had not happened for that long was held back for weeks. Only when the dashboard stays on that long | fixed, unit tests fail without it; not on the board yet |
| 6 | Mapping | high | The automatic mapping gave wrong signals: on 66 DBC files of which the right answer is known 125 right, 48 wrong, 106 not found, and only 3 of the 8 files that cannot be used got a message that says why | fixed: 227 right, 0 wrong, 0 not found, 39 asked with the reason; 8 of 8 messages. Not with a real ECU |
| 7 | Web page | low | Buttons of 28 to 40 pixels high on every tab, texts over their edge at 320 wide on the Logs tab, and with large letters the tab bar stuck out | fixed, checked in three browsers with `tools/page_layout.mjs` |

### 1. The right bitrate is rejected for a few error frames

- **Again:** simulator on 250 kbit/s, the dashboard's profile on auto. `reboot` in the dashboard's console a few times and look at the
  lines with `[can] probe`. When it goes wrong: `250 kbit/s: 119 frames, 5 errors`, "no clean frames; using 500 kbit/s", and only 6 s
  later "detected 250 kbit/s".
- **Cause:** with only the ECU and the dashboard on the bus nobody acknowledges while the dashboard listens, so the ECU's first frames end
  in error frames. `bitrate::detect` wants a window without any error, although 119 frames with a right checksum are proof enough.
- **Fix:** `dash::BitrateProbe` judges what is heard (5 frames in a row without an error, or 2 on a slow bus), the detection goes round more
  than once, stays where it is on a silent bus and goes on at the first error; after only errors it tries again after 1 s instead of 5.
- **Tested:** `test/test_bitrate_probe` (10 cases, one with the numbers above). Not on the board.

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
lost again, 4 times 25 to 33 s. The CAN bitrate (250 kbit/s, simulator on `drive`): found after 2.2 to 2.6 s, once 8.6 s.

## Left for the user

Filled in while working: everything that needs hands, a real phone or the car.
