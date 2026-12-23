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
| 5. The web page | not started |
| 6. Security | not started |
| 7. Dimming when hot | written with its tests; the sensor still has to be measured for the standard limit (80 °C until then) |
| 8. Memory, size, tidying up | not started |
| 9. Long run and last round | finding 5 (stamps of weeks ago); the rest not started |

**Next steps** (2026-12-23, second session):

1. Baseline, part 0: `tools/bench_speed.py pages` and `boot` with `.pio/hardening/fw-old.bin` (5a47110) and `fw-main.bin` (03e5ed3), both with the
   hooks of `tools/bench_hooks`; the simulator on `drive`, 250 kbit/s.
2. Findings 1 to 4 are written and pass their unit tests; build the firmware and try them on the board: `tools/bench.py recover` (needs the simulator
   firmware of this branch: `resend`, `jam`, `crowd`), `bootlog.py` for the Wi-Fi.
3. Two agents work in worktrees of their own: the automatic mapping (from the corpus `test/js/dbc_corpus.mjs`) and the fuzzing. Their work comes on branches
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

## Measurements

### Before

Only this so far, version before the logs (5a47110), three restarts with `bboot`: the program runs after 0.51 s, the first picture is there
after 3.4 s and the page after 8.9 s (with the user's own startup animation); 74.8 KB internal memory free, 69.0 KB at the least.
No time to the first values: the active profile has none.

Joining the home network after `reboot`, firmware a13c8b7, 19 restarts (20 started, the last one not counted): 13 times within 6 s, once 7.7 s, once 11.8 s and then
lost again, 4 times 25 to 33 s. The CAN bitrate (250 kbit/s, simulator on `drive`): found after 2.2 to 2.6 s, once 8.6 s.

## Left for the user

Filled in while working: everything that needs hands, a real phone or the car.
