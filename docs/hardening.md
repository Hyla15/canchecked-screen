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
| 1. CAN, automatic mapping, sniffer | begun: finding 1 written, not on the board yet |
| 2. Storing, loading, updating | not started |
| 3. Network | not started |
| 4. Updates of the screen a second | not started |
| 5. The web page | not started |
| 6. Security | not started |
| 7. Dimming when hot | not started |
| 8. Memory, size, tidying up | not started |
| 9. Long run and last round | not started |

**Next steps** (stopped on 2026-12-23 at the usage limit):

1. Baseline, part 0. Nothing of it is measured yet but the start of the version before the logs (below). The trial builds are ready:
   `.pio/hardening/fw-old.bin` (5a47110) and `fw-main.bin` (03e5ed3); `flash.sh`, `ask.py`, `bootlog.py`, `native.py` and `quick.py` are
   in the same folder (not in git). The page measurements failed: `bench_speed.py` took the echo of `btrial on` for the answer (changed since,
   not tried). The active profile on the board is `my_ecu`, which has no values, so a trial needs a profile with them: let
   `tools/bench_hooks/apply.py` make `me442` the active one while a trial is on (`src/storage/profile_store.cpp`, `idx.active`).
2. Finding 1: build the firmware (`pio run -e dash`, not done yet), run `pio test -e native`, and try it on the board with `bootlog.py`: ten
   restarts, a wrong bitrate, a silent bus, one message a second.
3. Two agents were stopped halfway; what they had is not reviewed and not committed, in `.claude/worktrees/`:
   `agent-afd02ad37c2340dda` (automatic mapping: a corpus of DBCs; it reported 125 right, 48 wrong, 106 not found before any change) and
   `agent-a0dace938fcb5e928` (fuzzing: the beginning of a harness).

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

## Findings

Severity: **high** (wrong or missing information while driving, lost settings, a restart, a way in), **medium** (works,
but in a way that hinders or misleads), **low** (cosmetic, or very unlikely).

| # | Part | Severity | What | State |
|---|---|---|---|---|
| 1 | CAN | high | After a restart while the ECU sends, the bitrate is sometimes found only after 8.6 s (2 of 7 restarts): the right bitrate is rejected for a few error frames, and the next try waits 5 s | fix written, unit tests pass; not built for or tried on the board |

### 1. The right bitrate is rejected for a few error frames

- **Again:** simulator on 250 kbit/s, the dashboard's profile on auto. `reboot` in the dashboard's console a few times and look at the
  lines with `[can] probe`. When it goes wrong: `250 kbit/s: 119 frames, 5 errors`, "no clean frames; using 500 kbit/s", and only 6 s
  later "detected 250 kbit/s".
- **Cause:** with only the ECU and the dashboard on the bus nobody acknowledges while the dashboard listens, so the ECU's first frames end
  in error frames. `bitrate::detect` wants a window without any error, although 119 frames with a right checksum are proof enough.
- **Fix:** `dash::BitrateProbe` judges what is heard (5 frames in a row without an error, or 2 on a slow bus), the detection goes round more
  than once, stays where it is on a silent bus and goes on at the first error; after only errors it tries again after 1 s instead of 5.
- **Tested:** `test/test_bitrate_probe` (10 cases, one with the numbers above). Not on the board.

## Measurements

### Before

Only this so far, version before the logs (5a47110), three restarts with `bboot`: the program runs after 0.51 s, the first picture is there
after 3.4 s and the page after 8.9 s (with the user's own startup animation); 74.8 KB internal memory free, 69.0 KB at the least.
No time to the first values: the active profile has none.

## Left for the user

Filled in while working: everything that needs hands, a real phone or the car.
