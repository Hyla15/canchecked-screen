# Notes for Claude

Read README.md first: hardware, build commands, the tabs of the web page and the folder layout.
This file adds what is easy to get wrong.

## Language

- Talk with the user in Dutch. Everything in the repository is English: code, comments,
  commit messages, docs, and every text the dashboard or the web page shows.
- Fixed rule: everything that the dashboard and the web page show or export is English, in one form: a decimal point, and commas between
  the columns of a CSV. No second version for another language or country.
- Fixed rule: everything works completely offline. Never count on the internet or on a phone, for example for a date: what needs one
  (updates, setting the clock) is an extra that nothing else depends on.
- `docs/spec.md` is the original assignment: leave it as it is. Decisions made later go into
  `docs/roadmap.md`; file formats into `docs/profile-schema.md`; the API into `docs/web-api.md`.

## Build and test

- `npm test` (Node 20, no packages) and `pio test -e native` (needs gcc on PATH) after every
  change; `pio run -e dash` when firmware changed. CI runs the same two test suites.
- Flash with `pio run -e dash -t upload`. Never `uploadfs`: it replaces LittleFS, which holds
  the user's settings, profiles and pictures.
- The web page without hardware: `node tools/mock_server.mjs` (`.claude/launch.json`:
  web-mock on 8466). The mock fixes the web build id when it starts, so after changing web
  files it reports "new software" until it is restarted. Like the firmware, it refuses
  changes without `Content-Type: application/json` or `application/octet-stream` (415), and
  with `--elsewhere` (web-mock-elsewhere on 8470) it answers as to a device that is not on the
  dashboard's own Wi-Fi: closed, then a login. `POST /__restarted` on it is a restart without the wait.
  `--replay=<file.mxlog> --speed=4` plays a downloaded log instead of the made-up drive (`tools/log_player.mjs`; on the simulator: `tools/replay_log.mjs`).
- `tools/embed_assets.py` only runs inside PlatformIO (it calls `Import("env")`).

## Where things go

- `lib/dashcore`: everything that can run on the host, with native tests in `test/`. `src/`
  is what needs the ESP32. Native tests read repository files with `test/support/repo_file.h`.
  Every value stays in its channel's own unit (°C, kPa, km/h), also in display.json; only
  `ValueDisplay` (`layout.h`) and the web page convert, for what a person sees or types.
  Its building blocks: `text_util.h` (enum names, colours, cutting UTF-8), `json_doc.h`
  (opening one of the dashboard's JSON files), `json_scan.h` (reading JSON as a stream),
  `line_reader.h` (a line typed on the serial console), `viewport.h` (rectangles, turning them
  with the screen), `pixels.h` (blocks of pixels as the panel takes them, and a layer's veils), `gauge_paint.h` (paints a gauge on a plate, and only what changed; the shapes are in `gauge_plate.cpp`, with more than one value in `gauge_parts.cpp`), `anim_clock.h` (the
  pace of an animation), `needle_sweep.h` (the needles at the start), `wifi_join.h` (which network to join, and when), `retry.h` (when to try a start that failed again), `latest.h` (the newest reading of one task for another, without waiting), `byte_code.h` (numbers in few bytes and a checksum, for the binary files), `correction_map.h` (what a map collects; `map_file.h` keeps it, `map_panel.h` draws it), `log_format.h` (a log as bytes), `log_index.h` (which logs there are, and what goes first), `upload_room.h` (what an upload may cost the logs, and what is said about it), `log_plan.h` (what is logged, and the ring between the CAN task and the one that writes), `motion.h` (from what the motion sensor measures to the G-forces of the car, the filter, levelling), `fast_code.h` (include it last in a file with loops per pixel; `DASH_IN_RAM` for the few that run from internal RAM), `shared_work.h` (work that two cores share; nothing in it may use what another piece writes).
- C++/JS pairs, kept on purpose (the screen and the web page's previews): the decoder, the
  gauge designs, the shift lights, what they do while the engine is cold (`cold_engine.h`, `model/cold_engine.js`; examples in `test/fixtures/shift_lights.json`), the animals, the values that do not come from the CAN bus (`own_value.h`,
  `model/own_values.js`; examples in `test/fixtures/own_values.json`), the units a person can choose (`shown_unit.h`,
  `profile/units.js`; examples in `test/fixtures/shown_units.json`) and the colour gradients (`gradient.h`, `model/gradient.js`; `test/fixtures/gradients.json`), the G-meter, the graphs, and texts, icons and pictures (`g_meter.h`, `graph.h`, `item_art.h`, `model/g_meter.js`, `model/graph.js`, `model/item_art.js`; `test/fixtures/panels.json`); also the encoder (the simulator in C++, the mock server in
  JS), and logging in with the codes of requests from another network (`page_session.h`,
  `model/page_session.js`, and a third time with Node's crypto in `tools/mock_access.mjs`; examples in
  `test/fixtures/page_session.json`), the correction map (`correction_map.h`, `map_panel.h`, `model/correction_map.js`, `model/map_panel.js`; `test/fixtures/correction_map.json`), a log file (`log_format.h`, `model/log_file.js`; `test/fixtures/logs.json`), and which page a rule shows (`page_rules.h`, for the mock server
  `tools/page_switcher.mjs`; the settings in `model/page_rules.js`; `test/fixtures/page_rules.json`). Change both sides, write the traces again (`node tools/gauge_trace.mjs`,
  `node tools/panel_trace.mjs`, `node tools/map_trace.mjs`, `node tools/log_trace.mjs`, `node tools/shift_light_trace.mjs`, `node tools/page_rules_trace.mjs`, `node tools/critter_trace.mjs`) and run both test suites.
- The bench simulator (`env:sim`, `src/sim/`, docs/simulator.md) is a second, classic ESP32.
  Its ECU tables in `src/sim/generated/` come from `node tools/make_sim_ecus.mjs` and are
  committed. Always flash it with `--upload-port`, so the dashboard never gets its firmware.
- The built-in profiles (`profiles/`, committed) come from the channel tables in
  `tools/profiles/`: `node tools/make_profile.mjs` after changing a table or its DBC.
- The dashboard never transmits on the CAN bus: `test/js/no_transmit.test.mjs` guards it.
- `assets/boot`, `assets/critters` and `assets/icons` are generated by `tools/make_boot_animals.mjs`,
  `tools/make_critters.mjs` and `tools/make_icons.mjs` (from `web/js/model/item_icons.js`) and committed. Running them again must give the same bytes unless
  the animals are meant to change. `src/generated/` is made at build time, not in git.
- Web page: plain ES modules, no build step, no packages.
  - `web/js/ui.js` has the building blocks: `h`, `svg`, `field`, `switchRow`, `segmented`,
    `modal` / `ask` / `askText`, `focusOn` (never `el.focus()` on a field: it opens a phone's
    keyboard; do not draw a form again while nothing changed, for the same reason),
    `createSaveBar`, `kvRows`, `rowButton`, `toast`, `debounce`, `copyText`.
  - A tab is `mount(view, ctx)` in `web/js/pages/`. A large tab is split into card modules,
    `createXCard({ st, changed, ... })` returning `{ el, render }` (see `pages/display.js`).
  - How a CAN ID is written, read and looked up: `dbc/can_id.js`.
  - A page as a file for someone else: `profile/page_file.js` (what goes in, how it is checked, how it is opened), `pages/display_share.js`
    (the dialog). A new field of a page, an item or a value has to be added there too: what is not named does not go along.
  - The maps of all pages, and what has to be asked when one changes: `model/map_items.js`. A number for a
    table or a spreadsheet: `model/table_text.js` (a text never becomes a formula).
  - A log: `model/log_file.js` (reads one, from anybody), `log_view.js` (the graph), `log_use.js` (CSV, the map of a log), `log_settings.js`; what a value
    is chosen for has to go in `usedKeys` and `removeDifference` (`model/own_values.js`) as well.
  - Converting and uploading a picture or GIF: `pages/picture_upload.js`. Screen settings:
    `model/screen.js`.
  - Logic that can be tested without a browser goes in `model/`, `dbc/` or `profile/`, with
    a test in `test/js/`. The pages are tested too: `test/js/fake_browser.mjs` is the browser,
    `test/js/mock_dashboard.mjs` the mock server behind it (`pageBench` opens one tab).
- The scripts in `tools/` share `tools/cli.mjs` (`root`, `isMain`).
- The page on the screen is `app::shownPage`; `screen.activePage` is the one that was chosen, and the only
  one that is saved. `app::showPage` is for a choice by hand.
- Firmware: the screen is put together by `dash::Compositor` (`compositor.h`): background,
  widgets, shift lights (each a `LightShape`). Something on a plate is a `PlateContent` in a `SceneWidget`; what a graph shows is remembered outside its widget (`GraphLog`), for every page. A text, an icon or a picture is an `ArtWidget`: no sprite but a picture in inks (`InkBlock`). Widgets derive from `CanvasWidget`
  (`src/display/widgets/canvas_widget.h`), draw in their own sprite and call `drawn()` after
  it; nothing but the compositor writes to the panel while a page is shown. HTTP handlers use
  `src/web/http.h`, picture and animation uploads `src/web/animation_upload.h`; one that reads the
  request's content is registered with `routeWithContent` (and listed in `tools/mock_access.mjs`), and
  changes nothing before it has read all of it (docs/web-api.md, Security). The I2C bus is only used through `src/app/i2c_bus.h`. Take a mutex
  with `app::Lock` (`src/app/lock.h`), restart with `app::requestRestart`. Before storing something large, `logs::makeRoom`
  (`src/app/logs.h`): the logs make way. Only once it is whole and checked (`logs::canMakeRoom` looks before that), and an error names the logs that went. LittleFS is opened in one
  place, `src/storage/fs_start.h`: never `LittleFS.begin(true)`, that erases the user's settings.
- One place per rule: look for an existing helper before writing one, and when the same lines
  turn up twice, give them a name.

## The screen's timing

- Core 0 helps the display task (`src/display/second_core.h`). In `LayoutEngine::update` the GIF is unpacked from
  `updateBackground()` to `takeChanges()`: nothing else of the backdrop may be used in between. A plate is painted during
  `Compositor::flush()` (`LateDrawing`), the numbers before it, two at a time.
- Internal RAM is scarce (Wi-Fi, stacks, the update check): `heapMin` in `/api/info` or `stats` says how little was left. A
  `malloc` of over 4096 bytes comes from PSRAM. Look at it after a change.
- The display task updates every 33 ms, and everything is drawn in each update. A GIF leaves
  frames out when that takes longer (`AnimClock`).
- The panel only takes windows with even x, y, width and height (`alignEvenInward`; the
  compositor aligns what it sends).
- Sprites of up to 4 KB stay in internal RAM; larger ones and the background are in
  PSRAM. A sprite moved to PSRAM draws slower. Reading PSRAM (about 35 MB/s) is what takes
  longest: do not read or copy what did not change, or what is see-through (`SparseBlock`).
- Reading a file takes 0.65 ms per KB, opening it 16 ms. The display task reads of a large
  background only its first frame at once, and the rest after each update in the time that is left
  of it (`storage::PieceReader`, `Backdrop::loadMore`); its frames play as they come in.
- Writing takes about 7.5 ms per KB (a GIF of 1.6 MB in 12 s), and LittleFS lets no other task in
  while a call writes: `storage::writeFileAtomic` writes in pieces of 4 KB, so the display task waits
  for one piece (at most 0.9 s was measured during an upload). Never write a large file in one call.
- Anything that is written regularly while driving (a map, a log) goes in pieces of 1 KB at most, right after an
  update: `app::waitForUpdateEnd()` (`src/app/update_end.h`). Erasing stops both cores; docs/roadmap.md has the figures.
- A full screen takes 18 ms to send at least; every strip costs 0.1 ms on top.
- Judge a speed change only by an A/B measurement on the board: build the old commit in a
  temporary worktree, flash it, run the same measurement, flash the new one, run it again.
  Older logs are not comparable. The console command `stats` shows how the screen keeps up.
  Close the serial port in between: while a PC has it open, its USB interrupts take half of the
  display's core. `fast_math.h` has the root, division and rounding for loops per pixel.

## Git and releases

- The user merges pull requests. Do not merge to main or force-push.
- Ask before pushing a tag: a tag publishes a release, and dashboards with internet offer it.
- The PlatformIO IDE sometimes rewrites `.gitignore`: check `git diff .gitignore` before a
  commit.
- Never commit secrets (Wi-Fi passwords, tokens).

## Reporting

- Say what was tested where: unit tests, the mock server in a browser, or the board. The mock
  draws no AMOLED screen and has no CAN bus.
