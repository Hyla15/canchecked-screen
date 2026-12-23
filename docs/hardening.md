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
| 1. CAN, automatic mapping, sniffer | not started |
| 2. Storing, loading, updating | not started |
| 3. Network | not started |
| 4. Updates of the screen a second | not started |
| 5. The web page | not started |
| 6. Security | not started |
| 7. Dimming when hot | not started |
| 8. Memory, size, tidying up | not started |
| 9. Long run and last round | not started |

**Next step:** finish the backup check, then the baseline of `03e5ed3` and of `5a47110` (main before the logs).

## The bench

- Dashboard: COM3 (USB VID 303A), simulator: COM5 (CH9102, VID 1A86). Checked over the serial console on 2026-12-23.
- The PC has a wired network and no Wi-Fi: it reaches the dashboard over the home network only, and cannot join the
  dashboard's own Wi-Fi.
- Backup of the dashboard's whole flash (16 MB) from before the first change: outside the repository, in the user's
  documents, folder `MX5-Dash backup 2026-12-23 before-hardening`. It has Wi-Fi passwords in plain text: never commit it.

## Choices made without the user

None yet.

## Findings

Severity: **high** (wrong or missing information while driving, lost settings, a restart, a way in), **medium** (works,
but in a way that hinders or misleads), **low** (cosmetic, or very unlikely).

| # | Part | Severity | What | State |
|---|---|---|---|---|

## Measurements

### Before

To be filled in by part 0.

## Left for the user

Filled in while working: everything that needs hands, a real phone or the car.
