# Profile and screen configuration format (schema 1)

A **profile** describes one ECU: which CAN messages it sends and which signal means what.
The **screen configuration** describes what the dashboard shows. The two are independent:
the screen refers to *logical channels* (`rpm`, `clt`, ...) where possible, so switching
to another ECU keeps the screen setup working.

All files are UTF-8 JSON on the LittleFS partition. Every file has a `schema` number.
A firmware refuses files with a higher number than it knows, so it never misreads them.
Older numbers are migrated on load; the hooks are in `src/storage/profile_store.cpp` and
`lib/dashcore/src/dashcore/screen_config.cpp`.

## Files on the device

```
/config/device.json            hardware: pins, panel, CAN mode, motion sensor (src/config/device_config.h)
/config/display.json           screen configuration (this document, below)
/config/wifi.json              Wi-Fi: the dashboard's access point, optional home networks
/config/update.json            an installed update waiting to prove itself (firmware only)
/config/update_last.json       result of the last update, shown on the Update tab
/config/crash.json             the report of the last crash: version and text (firmware only)
/maps/<id>.map                 what a correction map collected (see [Correction map](#correction-map))
/logs/                         the logs (see [Logs on the dashboard](#logs-on-the-dashboard))
/profiles/index.json           list of profiles and the active one
/profiles/builtins.json        the built-in profiles this dashboard was given (see below)
/profiles/<id>/profile.json    meta data and CAN settings
/profiles/<id>/source.dbc      layer 1: the uploaded DBC, byte for byte
/profiles/<id>/signals.json    layer 2: signal definitions read from the DBC
/profiles/<id>/mapping.json    layer 3: logical channels, overrides, manual signals
/profiles/<id>/<file>.new      an upload that is not committed yet
/profiles/<id>/commit.json     journal of a commit in progress
```

In `device.json`, `"display": {"hot": {"dim": true, "limitC": 80}}` dims the screen while the dashboard itself is that hot (50 to 100 °C); without
it, it does not. That temperature is in no log and is no value for a page, an alert or a rule: it is not the engine's.

In `device.json`, `"motion": {"filter": "quick", "turn": -25, "rest": [0.02, -0.71, 0.69]}` belongs to where the
dashboard is built in, so it is there and not in `display.json`: `rest` is what the motion sensor measured on level
ground, standing still, in g along its own axes (without it the sensor is not levelled, and the G-forces show `--`);
`turn` (-180 to 180) how many degrees the screen is turned to the right-hand side of the car, seen from the driver;
`filter` is `calm` (default) or `quick`. Only what is not the default is written.

The dashboard formats this partition by itself only on a new board: LittleFS does not open, has no
superblock, and there is no note that it ever did. That note is `storageOpened` in NVS (namespace
`dash`), so outside this partition. Otherwise a partition that does not open is left alone until the
user erases it (`src/storage/fs_start.h`).

The firmware has the seed profiles from `profiles/` in the repository built in: ME442,
ECUMaster EMU Black and Haltech (`profiles/seeds.json`, the first is the default active
profile). They are written on first start, when `/profiles/index.json` does not exist yet.
A firmware with a seed the dashboard has never had adds it to the list once, at its first
start, also when there are profiles already: `/profiles/builtins.json`
(`{"offered": ["me442", "emu_black", "haltech"]}`) records which seeds the dashboard was
given, so a seed that was deleted does not come back by itself (the Profiles tab can add it
again, `POST /api/profiles/builtin`). A profile that has the seed's id is never overwritten,
and the active profile stays. The record is a file of its own: older firmware rewrites
`index.json` without fields it does not know, but leaves files in `/profiles/` alone.

If the stored active profile cannot be read, the firmware uses its built-in copy of the same profile.
When it has none, it decodes nothing and shows no values; it never takes another profile. An
`index.json` that is damaged is made again from the profiles that are there; when the damaged text
no longer says which one was active and there is more than one, `active` is `""` until someone
chooses. The screen, the web page and the log say so.

### Changing a profile: staged files and commit

The Profiles tab never writes a profile file directly. It uploads each file as
`<file>.new` (`PUT /api/profiles/file`), then asks for a commit
(`POST /api/profiles/commit`, see [web-api.md](web-api.md)). The commit:

1. builds the profile as it will be (the staged files plus the current ones) and refuses
   it if it cannot load: `profile.json` must carry the same `id`, the name is at most 64
   bytes, and `mapping.json` and `signals.json` must parse;
2. writes `commit.json` with the list of files;
3. renames each `.new` file over the current one;
4. adds the profile to `index.json` or updates its name there, and removes the journal.

At start, `ensureSeeded()` finishes a commit whose journal exists, deletes `.new` files
without a journal, and deletes directories that are not in `index.json` (an upload that
never got committed, or a delete that was cut off). So a power loss leaves either the old
or the new version of a profile, never a mix. Deleting writes `index.json` first, then
removes the directory.

### index.json

```json
{ "schema": 1, "active": "me442", "profiles": [ { "id": "me442", "name": "ME442 (MX-5 NB)" } ] }
```

Profile ids use `a-z`, `0-9`, `_` and `-`, with at most 32 characters. The page makes
them from the name (`EMU Black` → `emu_black`, then `emu_black_2`, ...). The name in the
index is a copy of the one in `profile.json`, for the list.

When the file is missing or damaged at a start (no JSON, or a list without a single profile), the
firmware makes it again from the folders in `/profiles`: every folder with at least one file of a
profile counts, so nothing is cleared away as unknown. The active profile is the one the damaged text
still names, if it is there; otherwise the default one. A list of newer firmware is left alone.

## Layer 1: source.dbc

This is the original file, stored unchanged. Every other layer can be derived from it
again, and a newer parser can re-read it.

## Layer 2: signals.json

This layer is made by the DBC parser in the browser (`web/js/dbc/parser.js`), so the
device never parses DBC text. It holds the definitions as the DBC states them, with
nothing corrected.

```json
{
  "schema": 1,
  "messages": [
    {
      "id": 772, "ext": false, "name": "ME1_5", "dlc": 8, "tx": "", "mode": "broadcast",
      "comment": null,
      "signals": [
        {
          "name": "CLT", "start": 32, "len": 16, "order": "intel", "signed": true,
          "type": "int", "factor": 0.1, "offset": 0, "min": null, "max": null,
          "unit": "deg C", "mux": null, "comment": null, "values": null, "bits": null
        }
      ]
    }
  ]
}
```

**Message fields:**

| Field | Meaning |
|---|---|
| `id`, `ext` | Identifier without the DBC's bit 31. `ext: true` means a 29-bit identifier. The same number in a standard and an extended frame is two different messages. |
| `dlc` | Length in bytes from the DBC. Frames may be shorter: a signal that does not fit in the received frame is skipped. |
| `tx` | Sending node; `Vector__XXX` becomes `""`. |
| `mode` | `broadcast` only. `poll` (request/response) is reserved for later. |
| `comment` | `CM_ BO_` text, or `null`. |

**Signal fields:**

| Field | Meaning |
|---|---|
| `start`, `len` | Exactly as in the DBC. `intel`: `start` is the least significant bit. `motorola`: `start` is the most significant bit in the DBC "sawtooth" numbering, where bit 7 is the MSB of byte 0 and bit 8 is the LSB of byte 1. |
| `order` | `intel` (`@1`) or `motorola` (`@0`). |
| `signed` | `@…-` in the DBC. |
| `type` | `int`, `float32` or `float64` (`SIG_VALTYPE_` 1 or 2; the length must be 32 or 64). |
| `factor`, `offset` | physical = raw × factor + offset |
| `min`, `max` | The DBC range. `[0\|0]` in the DBC means "not given" and is stored as `null`. A range is never used to clamp values. |
| `unit` | As written in the DBC (`deg C`, `kph`, ...). The display unit is derived from it (`°C`, `km/h`). |
| `mux` | `null`; `{"role":"multiplexor"}`; or `{"switch":"Mode","value":3}`. A multiplexed signal is only present when the multiplexor has that value. `SG_MUL_VAL_` says which multiplexor when there are more; of nested ones only the last is followed. `"switch": null`: the file does not say which. Such a signal is read from every message, so the automatic mapping never chooses it by itself. |
| `comment` | `CM_ SG_` text, which may span several lines. |
| `values` | Value table from `VAL_`, for example `{"0":"N","1":"1st"}`. |
| `bits` | Bit descriptions taken from the comment when at least two lines look like `0 - Oil Temperature` or `bit 3: Lambda`, for example `{"0":"Oil Temperature", ...}`. |

Two lists are only there when the DBC has something wrong, for the automatic mapping (the device skips them):

- **`lost`:** `[{ "name": "Oil_P", "line": 84 }]`, the signals on lines that could not be read.
- **`loose`:** `[{ "msg": 100, "ext": false, "signal": "CLT" }]`, signals after an empty line in a file that has no
  others: the line that starts their message (`BO_`) may be gone.

Two messages with one identifier both stay in the list; a reference is the first signal of that name in either.

**What the parser reads.** UTF-8, UTF-16 and Windows-1252, any line end, indented lines. A line that cannot be read
is skipped, with its number in the notes; when it starts a message, the signals below it are skipped too. A file in
which nothing can be read, that stops halfway, that has more than 8000 signals, or that is something else (a zip file,
a web page, a PDF, ...) is refused with what to do. The DBC of a profile that exists already is not refused for these.

The device reads this file one message at a time (`dash::loadSignals`). It keeps only the
signals that are mapped or shown, so its memory use does not grow with the DBC's size.

## Layer 3: mapping.json

```json
{
  "schema": 1,
  "channels": {
    "rpm": { "msg": 768, "ext": false, "signal": "RPM", "auto": false, "convert": null },
    "clt": { "msg": 772, "ext": false, "signal": "CLT", "auto": false,
             "convert": { "from": "K", "to": "degC", "scale": 1, "offset": -273.15 } }
  },
  "overrides": [
    { "msg": 772, "ext": false, "signal": "CLT", "set": { "factor": 0.1 } }
  ],
  "manual": [
    { "msg": 900, "ext": false, "signal": "Boost", "dlc": 2,
      "def": { "start": 7, "len": 16, "order": "motorola", "signed": false,
               "factor": 0.1, "offset": 0, "unit": "kPa" } }
  ],
  "snapshot": {
    "clt": { "msg": 772, "ext": false, "signal": "CLT", "start": 32, "len": 16, "order": "intel",
             "signed": true, "type": "int", "factor": 0.1, "offset": 0, "unit": "deg C" }
  }
}
```

- **A signal is always identified by `msg` + `ext` + `signal`.** Signal names repeat
  across messages; ME1_4 has `Vehicle_Speed` in both 773 and 832.
- **A signal is always identified by `msg` + `ext` + `signal`.** That reference is also
  its value key (below), and it does not change when an override moves the signal.
- **`channels`:** maps a logical channel to a signal.
  - `auto: true` when the automatic mapping chose it, `false` when it was chosen (or its
    conversion set) by hand. A new version of the DBC may re-map automatic channels, never
    the ones chosen by hand.
  - `null` means "switched off by hand": a new DBC does not map it again by itself.
  - `convert` is an affine conversion applied after decoding: `value × scale + offset`.
    `from` and `to` are for display only. Every conversion needed (K→°C, °F→°C, bar and
    psi→kPa, mph→km/h, λ↔AFR with 14.7) is affine. A unit that says what a pressure counts from (`psig`,
    `bar abs`) gets 101.325 kPa added or taken off when the channel counts from the other: MAP from vacuum, oil
    and fuel pressure from the outside air. The units the page knows are in `web/js/profile/units.js`.
  - Unknown channel ids are ignored with a warning.
- **`overrides`:** change single fields of a signal (`start`, `len`, `order`, `signed`,
  `type`, `factor`, `offset`, `unit`), or move it to another CAN message with `msg` and
  `ext` (decoded from that frame, still named by its reference). The original stays in
  `signals.json`, so an override can always be reverted, and a new version of the DBC
  keeps it.
- **`manual`:** signals that are not in the DBC (or all signals of an ECU without a DBC).
  A manual signal with the same reference as a DBC signal takes precedence.
- **`snapshot`:** the definition of each mapped DBC signal at the moment it was mapped.
  When a new version of the DBC is uploaded, the page compares against it to report a
  signal that is defined differently, moved to another message, or gone.

### profile.json

```json
{
  "schema": 1, "id": "me442", "name": "ME442 (MX-5 NB)",
  "createdAt": "2026-12-07T22:15:15Z", "updatedAt": "2026-12-07T22:15:15Z",
  "source": { "fileName": "ME1_4.dbc", "size": 3285, "sha256": "…", "version": "" },
  "can": { "bitrate": 500000, "bitrateMode": "auto" }
}
```

`source` is missing for a profile without a DBC (own signals only); `signals.json` then
has `"messages": []`. `version` is the DBC's `VERSION` line, left empty when it is the
placeholder that CANdb++ writes.

The CAN bitrate belongs to the ECU, so it is stored in the profile.

- `bitrateMode: "auto"` probes 500k, 1M, 250k and 125k in listen-only mode at start. If that
  fails, it falls back to `bitrate`.
- `"fixed"` always uses `bitrate`.
- The console command `bitrate` and the Profiles tab (Advanced, CAN speed) change it.

### Export file

The Profiles tab exports a whole profile as one JSON file, `<id>.profile.json`:

```json
{ "format": "canchecked-profile", "schema": 1, "exportedAt": "2026-12-10T20:15:00Z",
  "profile": { … profile.json … }, "mapping": { … mapping.json … },
  "dbc": { "fileName": "emu_black.dbc", "base64": "…" } }
```

`dbc` is `null` for a profile without a DBC. `signals.json` is not in the file: the page
makes it again from the DBC on import, with the parser it has then. An import never
replaces a profile: with the same id or name, it gets a new one.

### Backup file

The Update tab saves everything you set up as one JSON file, `dashboard-<date>.backup.json`, and
puts it back:

```json
{ "format": "canchecked-backup", "schema": 1, "savedAt": "2026-12-17T08:00:00Z",
  "firmware": "0.9.0", "screen": { … display.json … },
  "device": { "brightness": 200, "rotation": 3, "touch": true },
  "active": "me442", "profiles": [ { … export file … }, … ] }
```

- **`profiles`** holds the export file (above) of every profile that is not damaged. Putting a backup
  back replaces the profile with the same id, as it is the same one. Profiles that are not in the
  backup stay.
- **`device.touch`** (the touch screen on or off) is newer than the format: a backup without it leaves
  the setting as it is.
- **`device.hot`** (`dim` and `limitC`: dimming while the display itself is hot) is newer too.
- **`device.motion`** (`filter` and `turn` of the motion sensor) is newer too. That the sensor is levelled is not in
  it: that is measured in the car.
- **Not in it:** the Wi-Fi settings, as the dashboard never gives a password away, and pictures and
  GIFs, what the correction maps collected, and the logs. What is logged (`log`) is in it, as part of the screen settings. The pins and the panel in `device.json` belong to the board and are not in it either.
- **Checked first:** the page reads the whole file, compares each DBC with the `sha256` in its
  `profile.json`, and lets the dashboard check the screen settings (`POST /api/preview`). Only then
  it asks, and only after that something changes: the profiles one by one, the active profile, the
  screen, the brightness and the rotation. When that stops halfway, the same file finishes it.

## Value keys

The screen configuration and the value catalog use one text key per value:

| Key | Meaning |
|---|---|
| `rpm`, `clt`, … | logical channel (list below) |
| `768:RPM` | signal `RPM` in the standard frame 768 (decimal) |
| `x419360254:Name` | signal `Name` in the extended frame 419360254 |
| `diff1` … `diff8` | one value minus another, see [Values that do not come from the CAN bus](#values-that-do-not-come-from-the-can-bus) |
| `g_lat`, `g_long`, `g_total` | a G-force from the dashboard's own sensor, idem |

## Logical channels

| id | Label | Unit | Decimals | Plausible range |
|---|---|---|---|---|
| `rpm` | RPM | | 0 | 0 … 12000 |
| `tps` | TPS | % | 0 | −5 … 105 |
| `map` | MAP | kPa | 0 | 0 … 400 |
| `clt` | CLT | °C | 0 | −40 … 150 |
| `iat` | IAT | °C | 0 | −40 … 120 |
| `afr` | AFR | | 1 | 6 … 25 |
| `lambda` | Lambda | λ | 2 | 0.4 … 1.7 |
| `afr_target` | AFR tgt | | 1 | 6 … 25 |
| `lambda_target` | Lam tgt | λ | 2 | 0.4 … 1.7 |
| `batt` | Batt | V | 1 | 6 … 18 |
| `ign_adv` | Ign | ° | 1 | −30 … 60 |
| `oil_press` | Oil P | kPa | 0 | 0 … 1200 |
| `oil_temp` | Oil T | °C | 0 | −40 … 170 |
| `fuel_press` | Fuel P | kPa | 0 | 0 … 1000 |
| `egt1` | EGT | °C | 0 | −40 … 1250 |
| `gear` | Gear | | 0 | 0 … 8 |
| `speed` | Speed | km/h | 0 | 0 … 300 |
| `protection_flags` | Prot | | 0 | bit mask |

The plausible range catches a wrong DBC or wrong scaling. It is not meant to judge the
engine: the automatic mapping uses it to drop signals whose DBC range cannot hold a
plausible value, and the Live tab marks a value that stays outside it. The source is
`lib/dashcore/src/dashcore/channels.cpp`; `web/js/profile/channels.js` has the same table
plus the names each channel is recognised by (a test keeps the two equal).

### Automatic mapping

`web/js/profile/automap.js` runs in the browser when a DBC is uploaded. **A wrong mapping is worse than none**, so it
maps a channel only when one signal is left without any doubt. Otherwise the channel is not in `channels` (so the
value is not shown), and the page has the candidates with the reason. What the user chooses is `auto: false`; a unit
that was chosen with it is an override of `unit`; "none of them" is `null`.

1. **The name** (`web/js/profile/signal_names.js`) is read as words, without accents. All of them have to be a name of
   the channel (`Oil_Pressure`, `OILP`, `Öldruck`), a word that says nothing (`ECU1_EngRPM_x`), a unit, or what the
   message or every signal of the file is called. A word about something else (`RPM_Limit`, `Fan_RPM`) makes it no
   candidate; one that nobody knows (`Block_CLT`) or a second one (`EGT2`) makes it a doubt. A general name (`Speed`)
   only counts when there is no better one.
2. **Dropped**, with the reason on the page: another quantity as unit, too few bits, a range that cannot hold a plausible
   value, a factor of 0, a place outside 8 bytes, a multiplexor that depends on another.
3. **With CAN data** (`GET /api/frames`) only messages that are received count (a channel that has none is listed), and an
   impossible value only when there is nothing else. CAN data without any message of the DBC is ignored, with a warning.
4. **In doubt** is what is left when:
   - more signals have an equally clear name (one in a message to the ECU, `ME1_In_1`, is less clear);
   - the message is called after something else (`Limits`, `Gearbox`, `Cooling_Fan`);
   - there is no unit, or one that says too little (`counts`, `deg` for a temperature). Without one it is still clear for
     RPM, gear, the bit mask and an angle; for the throttle, voltage, AFR and lambda when the range and the steps leave
     one unit; for a temperature or the speed when all others in the file have the channel's unit, and one of them has
     the same scale. Never for a pressure;
   - the unit counts from the outside air and the channel from vacuum, or the other way round; or the name says another
     unit than the file;
   - bits are shared with another signal, or lie beyond the length of the message; two messages have the identifier, or
     two signals the name; the multiplexor is not known; 32 bits have no scale (a float that is not marked);
   - it cannot get as high as the channel has to (`needs`), its range goes far beyond it (the battery of a hybrid), or
     its value table says that gear 1 is reverse;
   - the value on the bus is impossible now (0 is not: the engine may be off);
   - a line that could not be read, or an empty line where a message may be missing, has to do with it.

A new version of the DBC follows the same rules: an automatic signal that moved or has another unit is only followed when
there is no doubt. Profiles that exist keep their mapping as it is.

`test/js/dbc_corpus.mjs` has DBC files as people have them, with the right answer of each;
`node test/js/dbc_corpus.mjs --all` shows what became of them, and with the name of a file what the page makes of that
one. `test/js/automap_corpus.test.mjs` keeps the wrong ones at 0. ME1_4 gives the hand-made ME442 table.

## Screen configuration: /config/display.json

```json
{
  "schema": 1,
  "values": [
    { "key": "rpm" },
    { "key": "clt", "label": "Water", "peak": "max", "gaugeMin": 40, "gaugeMax": 130 },
    { "key": "map", "showIn": "kPa" },
    { "key": "774:Knock_Evs_Cnt", "label": "Knock", "enabled": false, "decimals": 0 }
  ],
  "pages": [
    { "layout": "big1small4", "assign": "auto", "settings": { "bigBar": 1, "barMax": 7500 },
      "styles": ["both", "gauge"] },
    { "layout": "grid6", "assign": ["rpm", "clt", "", "774:Knock_Evs_Cnt"], "settings": {} }
  ],
  "units": { "temperature": "degF", "pressure": "psi" },
  "activePage": 0,
  "pixelShift": true,
  "refresh": 5,
  "theme": { "background": "#000000", "value": "#FFFFFF", "label": "#808080",
             "unit": "#BDBDBD", "bar": "#9C9C9C", "needle": "#FF4A1C" },
  "shiftLight": { "enabled": true, "rpm": 6500 },
  "startup": { "animation": "raccoon", "seconds": 3 },
  "gaugeLook": { "design": "sport", "colors": { "rim": "#1E6BFF" } },
  "stillWhileDriving": { "enabled": true, "speed": 10, "rpm": 2500 },
  "signalLostAlert": false,
  "coldEngine": { "enabled": true, "key": "oil_temp", "below": 70, "rpm": 4000, "color": "#378ADD" },
  "pageRules": [ { "key": "rpm", "when": "above", "limit": 5000, "forMs": 1000, "page": 1 } ],
  "differences": [ { "id": 1, "a": "afr", "b": "afr_target" } ],
  "log": { "auto": true, "minutes": 30, "rate": 20, "maxMB": 4, "touch": true, "values": ["rpm", "tps", "afr", "diff1"] }
}
```

A page may also have a `"background"` (see [Page backgrounds](#page-backgrounds)). A page that was opened from
[a file](#page-file) can have a `"theme"` and a `"gaugeLook"` of its own, written as those of the screen, for that page
only. Without them it has those of the screen.

A page can also hold `"saved"`, the setup of layouts it used before. It has the same
`assign`, `settings`, `styles` and `labelAligns` per layout id, for example
`"saved": { "grid6": { "assign": "auto", "settings": {} } }`. Switching back to that
layout restores it. Up to 16 layouts.

### Your own layout: `"layout": "custom"`

A page with the layout `custom` places its items itself. The Display tab edits it by
dragging; see [Layouts](#your-own-layout).

```json
{
  "layout": "custom", "assign": "auto", "settings": {},
  "custom": {
    "mode": "easy", "w": 466, "h": 466,
    "items": [
      { "type": "value", "key": "rpm", "x": 78, "y": 70, "w": 310, "h": 160,
        "big": true, "bar": true, "barMin": 0, "barMax": 7500 },
      { "type": "value", "key": "clt", "x": 78, "y": 240, "w": 150, "h": 150,
        "big": false, "bar": false, "barMin": 0, "barMax": 7500, "style": "both",
        "look": { "design": "ring", "colors": { "fill": "#FF8A1F" } } },
      { "type": "line", "x": 78, "y": 232, "w": 310, "h": 4, "color": "#808080" },
      { "type": "status", "x": 108, "y": 394, "w": 250, "h": 30 },
      { "type": "clock", "x": 174, "y": 20, "w": 118, "h": 44, "seconds": false, "hour12": false }
    ]
  }
}
```

- **`mode`:** `easy` (default) or `free`. Only the web editor uses it: in `easy` items snap
  to a grid, do not overlap and stay on the screen; `free` allows anything. The screen
  draws both the same way.
- **`w`, `h`:** the size of the screen the items were placed on (1–2048). On a screen of
  another size the items are scaled to fit. Missing or out of range: the items are in the
  screen's own pixels.
- **`items`**, in drawing order: a later item is drawn on top of an earlier one. At most 12 values, status line and
  clock together; besides those 12 lines, one G-meter, four graphs, two correction maps, eight texts, eight icons and four pictures.
  - `x`, `y`, `w`, `h`: the item's rectangle. Parts outside the screen (with a 2-pixel
    margin, for the pixel shift) are cut off; an item smaller than 16 pixels is ignored.
  - `type`: `value` (default), `status` (the CAN status line), `clock` (the time of day),
    `line` (a dividing line), `gmeter` (see [G-meter](#g-meter)), `graph` (see [Graph](#graph)),
    `map` (see [Correction map](#correction-map)), or `text`, `icon` or `picture` (see [Texts, icons and pictures](#texts-icons-and-pictures)). At most one status
    line, one clock and one G-meter.
  - `key`: the value key. A value that is off in `values` is left out: its alerts are off
    too. One that the profile cannot decode shows `--`.
  - `big`: larger digits, never averaged (see `refresh`). `true`/`false`, or 1/0.
  - `bar`: a bar along the bottom from `barMin` to `barMax`. Only with the style `number`.
  - `style`: `number` (default), `gauge` or `both`, as in a page's `styles` (see
    [Analog gauges](#analog-gauges)). Unknown: `number`.
  - `labelAlign`: where the label of a number goes in the row above it: `left`, `center`
    (default) or `right`, as in a page's `labelAligns`. Only written when it is not `center`.
  - `look` (optional): the gauge's own design and colours (see
    [Gauge designs](#gauge-designs)). Without it the item uses the default look
    `gaugeLook`.
  - `zoneLow`, `zoneHigh` and `middle` (optional, finite, in the value's own unit): where the
    design `zones` has its middle zone, and where the arc of `middle` starts (see
    [Designs on a plate](#designs-on-a-plate)). Kept with any design; only written when set.
  - `parts` (optional): the values of a design with more than one (see
    [Designs with more values](#designs-with-more-values)).
  - `seconds` (clock): `14:05:09` instead of `14:05`. `hour12` (clock): `2:05 PM` instead
    of `14:05`. While the dashboard does not know the time, the clock shows `--:--`.
  - A line is vertical when `h` is more than `w`, else horizontal. The shorter side is its
    thickness: an even number from 2 to 20 (another number is rounded up or limited). It is as
    thick on a screen of another size. A line less than 16 pixels long is ignored. `color`
    (line): `#RRGGBB`, default `#808080`.
- Unknown item types, values without a key, items that are too small and a second status
  line, clock or G-meter are ignored with one warning.
- `custom` stays when the page switches to another layout, so switching back brings it back.
- **Compatibility:** firmware before 0.5 does not know the layout `custom` and shows the
  page with the first layout that fits instead. It keeps `custom` in the file only until it
  saves the configuration itself.

#### G-meter

```json
{ "type": "gmeter", "x": 78, "y": 78, "w": 310, "h": 310, "range": 1, "trail": 3, "flip": false, "peaks": true,
  "look": { "colors": { "needle": "#00FF00" }, "opacity": { "face": 40 } } }
```

A ball on a round plate that goes to where the car pushes you, with the way it came, circles, the G-forces together
as a number and the most there was in each direction (number 1 of [gauge-designs.svg](gauge-designs.svg)). It needs 76 × 76
pixels.

- `range`: the G-force at the outer circle, 0.2 to 4 (default 1); the inner one is half of it. Past the outer circle
  the ball stops just outside of it; the number goes on.
- `trail`: how many seconds of its way the ball shows, 0 (none) to 10 (default 3).
- `flip`: `false` (default): the ball goes to where you are pushed: up when braking, left in a right-hand bend. `true`:
  to where the car is pushed.
- `peaks` (default `true`): the most in each direction, around the circle where the ball was then. It counts and starts again
  as the [highest and lowest value](#highest-and-lowest-value), also while another page is up.
- `look` (optional): only `colors` and `opacity`, as in a [gauge's look](#gauge-designs), and only what is different.
  Roles: `face` (the plate, `#000000`, with `opacity`, or `none`), `rim` (`#5E5E5E` or `none`), `major` (the outer circle,
  `#5E5E5E`), `minor` (the inner circle and the cross, `#444444`), `fill` (the trail, `#993C1D`), `needle` (the ball, `#F0997B`),
  `digits` (the number, `#FFFFFF`) and `label` (the most in each direction, `#B3B3B3`).
- The number is the value `g_total`: its unit, decimals and alerts come from `values`, also when it is off in there.
  An alert colours the number, the plate or the screen.

#### Graph

```json
{ "type": "graph", "key": "afr", "x": 2, "y": 2, "w": 462, "h": 462, "seconds": 30, "wide": false,
  "min": 10, "max": 20, "helpKey": "afr_tgt", "look": { "band": "thick", "colors": { "fill": "#00FF00" } } }
```

The value `key` over the last seconds, with its number, and a dashed line to compare with (number 3 of
[gauge-designs.svg](gauge-designs.svg)). It needs 76 × 76 pixels, or 90 × 60 with `wide`.

- `seconds`: 10 to 60 (default 30).
- `wide`: `false` (default) a round plate, `true` a rectangle that fills the item.
- `min`, `max` (optional, in the value's own unit): the ends of the scale. One that is missing goes around what the line and
  the dashed line do, between round numbers; it gets larger at once, and smaller when the line fills less than half of
  it. It is never less than a tenth of the value's gauge scale. With `min` not below `max` neither counts. What is off the
  scale runs along its edge.
- `helpAt` (optional, in the value's own unit): the dashed line is at this number. `helpKey` (optional): it is at what that
  value is now, one of the same kind; `helpAt` goes first. A dashed line that is off the scale is not drawn.
- `look` (optional): only `colors`, `opacity` and `band`, as in a [gauge's look](#gauge-designs), and only what is different.
  Roles: `face`, `rim`, `digits` and `label` as on the G-meter, `fill` (the line, `#F0997B`) and `major` (the dashed line,
  `#878787`). `band` is the thickness of the line: `thin`, `normal` or `thick`.
- **What it remembers:** the graph is made of columns, two or three pixels wide, and never shorter than 66 ms. Each has the lowest and
  the highest that the value was in that time, as the screen saw it (30 times a second). Without a fresh value there is a gap.
- **It goes on while another page is up**, and after saving the settings as long as its value, time and size stay. It starts
  again with another profile, when the demo starts or ends, and after a restart.
- The number, its alerts and its gradient are those of the value in `values`. A value that is off there is left out.

#### Correction map

```json
{ "type": "map", "x": 2, "y": 2, "w": 462, "h": 462,
  "across": { "key": "rpm", "points": [500, 1000, 1500, 2000] }, "up": { "key": "tps", "points": [0, 10, 40, 100] },
  "measured": "afr", "target": "afr_target", "trim": "774:Lambda_Trim", "trimForm": "off",
  "stayMs": 500, "warm": true, "warmKey": "clt", "warmFrom": 70,
  "shows": "factor", "cells": 6, "numbers": "auto", "bigNumber": true, "span": 10, "wide": false }
```

A grid with a dot where the engine runs now. Each cell collects how far the measured mixture was from what was wanted. It needs
76 × 76 pixels, or 100 × 80 with `wide`. The rules are in `lib/dashcore/src/dashcore/correction_map.h`, how it looks in `map_panel.h`; the
web page has both in `web/js/model/`.

**What it measures.** Another text here is another map, with cells of its own; two items with the same are one map.

- `across`, `up`: the value of each side and its `points`: 4 to 16 rising numbers in the value's own unit, not necessarily as far
  apart. Without them, or when they make no sense (with a warning): 500 to 8000 for `rpm`, 0 to 100 for `tps`, 20 to 170 for `map`, and 0 to 75 for
  another value. A cell reaches halfway to the points beside it, and as far past the ends.
- `measured`: the measured mixture. `target`: what was wanted, or `targetAt` (optional): a fixed number, which goes first. Without either the
  correction is `--`, and the measured mixture goes on.
- `trim` and `trimForm`: the correction that the ECU makes itself: `off` (default: it does not count), `percent0` (0 is none, +5 is 5 % more),
  `percent100` (100 is none) or `factor` (1 is none).
- The correction is measured / wanted × trim. AFR against lambda is converted (lambda 1 is AFR 14.7) when the unit or the channel of both says what they
  are; otherwise they are taken for the same kind. A correction above 4 or below 0.25 cannot be one and does not count.

**When a reading counts.** Of two items with the same map the first one's count.

- `stayMs`: 0 to 5000 (default 500): so long in the same cell, with fresh values. After that ten readings a second.
- `low`, `high` (optional): the mixture lies between them. Without: 10 and 18, for lambda 0.68 and 1.22.
- `warm` (default `true`): only when `warmKey` (default `clt`) is `warmFrom` (default 70) or more. A temperature that is not there does not stop anything.
- The values of the demo never count.

**How it looks.** None of this changes what was collected.

- `shows`: `factor` (1.05), `percent` (+5) or `measured` (the mixture, on average).
- `cells`: 2 to 16, even (default 6): so many each way. A map with more shows the part around the dot: from 6 on it moves when the dot
  comes in the outer row, below that when it leaves. A side with fewer points shows all of them.
- `numbers` in the cells: `auto` (default: where they are at least 15 pixels high), `on` or `off`. `bigNumber` (default `true`): that of the cell with the dot.
- `span`: 1 to 50 percent (default 10): so far off is all of the colour for rich or lean. `goodAt` (optional): the good mixture for `measured` without a
  target; default 14.7, for lambda 1.
- `wide`: `false` (default) a round plate, `true` a rectangle.
- `look` (optional): only `colors` and `opacity`. Roles: `face`, `rim`, `digits` and `label` as on the G-meter, `track` (a cell without
  readings, `#242424`, with `opacity`), `low` (rich, `#2F7DE1`), `fill` (good, `#2E9E4F`), `high` (lean, `#E8472B`), `numbers` (the points, `#B3B3B3`) and
  `needle` (the dot, `#FFFFFF`). A cell with fewer than 100 readings is fainter, in three steps (10, 30, 100).

At most four that are different on all pages together; a fifth is left out with a warning.

**What was collected** is not in `display.json`, in a backup or in a page file. It is in `/maps/<id>.map`, `id` being the CRC-32 of what the map
measures as a text (`MapMeasures::key()`), and saved at most once a minute, only when something changed. Little-endian: `MXM1`, that text, the number of cells
that have readings, of each its place, count, sum, count and sum of the corrections, and a CRC-32 of it all. A number is written in 7 bits a byte, lowest
first; one that can be negative as 0, -1, 1, -2. A text has its length in front. A map that no page has any more keeps its file, in case it comes back; the first of more than
eight goes.

#### Texts, icons and pictures

```json
{ "type": "text", "text": "OIL 90°C", "x": 160, "y": 20, "w": 150, "h": 32, "align": "left", "color": "#FF8000", "opacity": 60 }
{ "type": "icon", "icon": "oil", "x": 40, "y": 200, "w": 60, "h": 60, "color": "#FFB000" }
{ "type": "picture", "file": "5", "x": 150, "y": 150, "w": 160, "h": 120, "opacity": 50 }
```

- `opacity` (optional): 0 to 100 percent (default 100). What lies below shows through the rest.
- `text`: at most 48 bytes of UTF-8. The screen has the printable ASCII characters and draws `°` itself; it leaves out what it does
  not have, and the web page says so. The text is as large as fits in the height and the width of the item.
  `align`: `left`, `center` (default) or `right`. `color`: default `#FFFFFF`.
- `icon`: `oil`, `water`, `battery`, `fuel`, `turbo`, `temperature` or `warning` (also for a name that is not known). As large as fits, in
  the middle. `color`: default `#FFFFFF`. The drawings are in `web/js/model/item_icons.js`; the firmware has them as
  `assets/icons/icons.anim`, made by `tools/make_icons.mjs`.
- `file`: one of the 32 places for uploaded pictures and GIFs, which it shares with the [page backgrounds](#page-background); of a GIF the
  first frame. As large as fits, in its own shape, in the middle. `color` (optional): all of the picture in this
  colour; without it, its own. An empty place, or a file that is not there, shows nothing.
- The web page makes a picture as large as its item when it is uploaded, at most 256 colours, and keeps what is
  see-through. Another size later stretches it.
- Without a text, or without a file, an item is left out.

### Analog gauges

Every value on the screen can be a number, an analog gauge or both.

- **`styles`** (page, optional): one entry per slot, in slot order: `"number"`, `"gauge"`
  or `"both"` (a gauge with the number in it). Missing entries, unknown names and slots
  past the end are `number`; at most 16 entries are read. Only written when a slot is not
  `number`. In the layout `custom` each item has its own `style` instead.
- **`labelAligns`** (page, optional): in the same way where the label of each slot's number
  goes: `"left"`, `"center"` (default) or `"right"` in the row above it. The highest or lowest
  value (`peak`) stays behind the label; the number itself stays in the middle, and a gauge has its
  label in the dial. In the layout `custom` each item has its own `labelAlign` instead.
- **Scale:** from `gaugeMin` to `gaugeMax` of the value (both optional, finite, at most
  10^9 in size). The defaults per channel:

  | Channel | Scale | Channel | Scale |
  |---|---|---|---|
  | `rpm` | 0–8000 | `batt` | 10–16 V |
  | `tps` | 0–100 % | `ign_adv` | −10–50° |
  | `map` | 0–200 kPa | `oil_press` | 0–700 kPa |
  | `clt` | 40–120 °C | `oil_temp` | 40–160 °C |
  | `iat` | 0–80 °C | `fuel_press` | 0–600 kPa |
  | `afr`, `afr_target` | 10–20 | `egt1` | 0–1000 °C |
  | `lambda`, `lambda_target` | 0.7–1.3 | `gear` | 0–6 |
  | `speed` | 0–200 km/h | | |

  In another unit (see [Units](#units)) the ends become round numbers: 0–1200 kPa is 0–180 psi, not
  174. An end that is a short number in that unit (`174.0`, `1.45` bar) stays as it is: it was
  typed there.

  Other values use the plausible range of their channel, otherwise 0–100. A scale whose end
  is not above its start uses the default; when both ends are in the file, with a warning.
  A value outside the scale puts the needle at the nearest end.
- **Shape:** a 270° dial where the place is about square, a half-round 180° dial where it
  is clearly wider than high. Major ticks with numbers at round steps (1, 2, 2.5 or 5
  times a power of ten), minor ticks between them. Scales from 2000 on count in thousands,
  marked `x1000`. A small gauge leaves out the numbers; a place too small for a dial with
  a radius of 24 pixels shows the number instead.
- **Colours:** the alerts of the value with `above` or `below` colour the part of the scale
  beyond their limit in the alert's colour. An alert that colours the number also colours
  the needle and shows its text in place of the label; one that colours the background
  colours the gauge's background. Without a fresh value the needle rests at the start of
  the scale, in the stale colour.
- **Speed:** the needle follows every reading, never the averaged one (see `refresh`). The
  digits of `both` are averaged like other small values, unless `big` is on. The dial is
  drawn once into a PSRAM cache; each change only redraws and sends the strip around the
  old and new needle.
- **Bars:** a gauge has no bar. `bigBar` of `big1small4` only draws when its big slot is a
  number.

### Gauge designs

A gauge has one of twenty designs, with colours and options of its own. The root
`gaugeLook` is the default look: the fixed layouts use it for every gauge, and so does an
item of `custom` without its own `look`. Both have the same format. On the web page a
gauge's look is chosen in the item panel of a "Your own" page (Display tab): a design,
its colours and options, and "Make this the default look" for `gaugeLook`.

```json
{ "design": "vintage", "arc": "240", "scaleNumbers": true, "minorTicks": false,
  "needle": "thin", "band": "normal", "colors": { "needle": "#112233", "face": "none" } }
```

- **`design`:**
  - `classic` (default): the gauge as it was before the designs, in the theme colours.
    The old styles `gauge` and `both` without a look are Classic, pixel for pixel.
  - `sport`: black dial, thick coloured rim, big ticks and numbers, bright alert zones, a
    long slender needle with a glowing tip.
  - `ring`: no needle. A thick arc with round ends fills up to the value; the empty part
    is dimmed (`track`).
  - `segments`: an LED bargraph. Blocks light up to the value (`fill`), the others are
    dimmed (`track`). The number of blocks follows the size (10 to 48).
  - `vintage`: cream dial, dark serif numbers, many fine minor ticks, a thin dark needle
    with a counterweight, and a two-tone metal rim.
  - `zones`, `peak`, `middle`, `picture`, `swell`, `rays`, `level`, `rolling`, `limit`: see
    [Designs on a plate](#designs-on-a-plate).
  - `rings`, `halves`, `gear`, `trio`, `bars`, `quarters`: see
    [Designs with more values](#designs-with-more-values). Only in an item's `look`; as `gaugeLook` they
    are Classic.
  - Unknown: `classic`.
- **`arc`:** `auto` (default: about square gives 270°, clearly wider than high gives a
  half circle), `"270"`, `"240"` or `"180"`. A number is read too.
- **`scaleNumbers`** (default `true`) and **`minorTicks`** (default on for Classic, Sport
  and Vintage, off for Ring and Segments).
- **`needle`** (Classic, Sport, Vintage, and the pointer of Zones, Rays and Rolling) and
  **`band`** (the arc or blocks of Ring and Segments, and the arc of the designs on a plate but
  Level and Rolling): `thin`, `normal` (default) or `thick`.
- **`colors`:** `#RRGGBB` per part: `face` (the dial), `rim`, `track` (empty arc, unlit
  blocks), `low` and `high` (the outer zones of Zones; `low` is also the line of Limit while the engine is cold), `fill` (filled arc, lit blocks), `major`
  and `minor` (ticks), `numbers` (scale), `needle`, `tip`, `hub`, `digits`, `label`, `unit`.
  `"none"` leaves a part out: `face`, `track`, and on a plate the `rim`. Each design uses some of them; the rest are ignored, as are unknown names and colours that are
  not `#RRGGBB`. The defaults of Classic are the theme colours (`needle` for needle and hub,
  `label` and `unit` for rim, ticks and numbers, `value` for the digits); the other designs
  have fixed defaults that read well on black (the table is `kDefaults` in
  `lib/dashcore/src/dashcore/gauge_design.cpp`, the same as `DESIGN_DEFAULTS` in
  `web/js/model/gauge_design.js`).
- **`opacity`:** how much `face` and `track` hide of what lies behind them, in percent from 1
  to 100: `{ "face": 60, "track": 45 }`. Default 100, for the track of `picture` 45. The two
  count together where the track lies on the plate.
- **Alerts** keep their colours: the alert zones on the scale (and the blocks of Segments
  in a zone) take the colour of the alert rule. An alert that colours the number also
  colours the needle, the filled arc or the lit blocks.
- **Written:** the design, and only what differs from its defaults. `gaugeLook` is left out
  when it is Classic with every default. An item's `look` is kept even when it equals
  Classic: that item does not follow `gaugeLook`.
- **Size:** each design has its smallest dial, a radius of 24 pixels (Classic, Ring), 32
  pixels (Sport, Segments, Vintage) or 36 pixels (on a plate). A smaller place shows the number.
- **Drawing:** the dial (with the piece of page background behind it) is drawn once into a
  PSRAM cache. A change redraws only the strip around the old and new needle (Classic,
  Sport, Vintage) or the part of the arc between the old and new value (Ring, Segments),
  with the needle or value on top. The designs on a plate: see there.
- **Older firmware** (up to 0.9) does not know the designs on a plate and shows them as Classic with
  the same value, or the first one of more. It ignores `parts`, `opacity`, `low` and `high`, and a `"none"` for the track, and leaves
  out what it does not know when it saves the file itself.

#### Designs on a plate

A round black plate with a thin grey rim, a thick flat arc on a dark track, a large white number and
a small line under it. Their sizes and colours are those of
[gauge-designs.svg](gauge-designs.svg), which numbers them.

| `design` | In the SVG | What it shows |
|---|---|---|
| `zones` | 7 | An arc in three colours (`low`, `fill`, `high`) with a pointer on it. The zones begin and end at `zoneLow` and `zoneHigh` of the item; without them at the limits of the value's alerts, or else at about a quarter and three quarters of the scale. |
| `peak` | 10 | An arc with a mark (`tip`) at the highest or lowest value, which is also under the number ("max 8120"). It uses the value's own `peak`; the web page turns that on when this design is chosen. |
| `middle` | 11 | An arc that grows to the left or to the right from the middle: `middle` of the item, otherwise 14.7 for the AFR (and its target), 1 for lambda, and halfway the scale for other values. |
| `picture` | 12 | A ring without a plate, with a track that is half see-through, for a page with a picture. |
| `swell` | 13 | An arc that gets thicker to the end of the scale. |
| `rays` | 14 | 51 rays that light up to the value, and a pointer. |
| `level` | 15 | A glass that fills with the value. The label is above the number. |
| `rolling` | 17 | A scale that turns under a fixed pointer, with 42° between two numbers. |
| `limit` | 4 | A plain ring for the RPM. While the engine is cold (`coldEngine`) it has a mark (`tip`) at the RPM to stay under, and under the number "Cold, max 4000" (`low`) and how warm it is. With another value than the RPM, or without `coldEngine`, it stays a plain ring. |

- **`arc`:** `auto` is 270°, and 180° for `middle`; Level and Rolling do not have it. The plate is
  always a whole circle, as large as its place allows.
- **The unit** is behind the number when it has one or two characters ("92 °C", "54 %"). A longer one
  is behind the label ("Oil kPa"), so the number stays large.
- **Alerts:** one that colours the number also colours the meter. One that colours the background
  colours the plate. One over the whole screen is seen through the plate for as long as it is on:
  otherwise a gauge as large as the screen would hide it. In each, what lies on the colour turns black
  or white where it would be lost.
- **Without a fresh value:** `--`, an empty meter, and the pointer at the start of the scale.
- **Drawing:** no cached dial, but every part that changed is painted again from the plate up, by
  `gauge_paint.h`. The compositor gives the plate and the track their colour and share, so a plate
  costs no reading of PSRAM where nothing else is on it.

#### Designs with more values

The same plate with two to five values, for an item of the layout `custom`. The item's own `key` is the
first value. `parts` has one entry for each place, in this order:

| `design` | In the SVG | The places |
|---|---|---|
| `rings` | 2 | the outer ring with the large number; the inner ring with the line under it |
| `halves` | 5 | the large number; the half ring on the left; the one on the right |
| `gear` | 6 | the blocks around, with the line at the bottom; the large number |
| `trio` | 8 | the small ring at the top; on the left; on the right |
| `bars` | 9 | the bars, from left to right |
| `quarters` | 16 | the number in the middle; the quarters from the top left on, clockwise |

```json
{ "type": "value", "key": "rpm", "x": 2, "y": 2, "w": 462, "h": 462, "style": "both",
  "look": { "design": "halves" },
  "parts": [ { "label": "Engine" }, { "key": "clt", "gaugeMin": 50 }, { "key": "oil_temp", "color": "#F0997B" } ] }
```

- **`key`:** the value in this place; the first place has none, it is the item's. Without one, or with a
  value that is off or that the profile does not have, the place stays empty.
- **`color`** (`#RRGGBB`): of its meter, or of its number where it has no meter. Not kept when it is the
  design's own (`kValueColors` in `gauge_design.cpp`, `DESIGN_PARTS` in `gauge_design.js`).
- **`label`:** instead of the value's label, only here.
- **`gaugeMin`, `gaugeMax`:** the ends of its scale, only here, in the value's own unit. Each on its own;
  without one that of the value list counts.
- Everything else is the value's, from the value list: its unit, decimals, alerts and peak. The peak is a
  mark on its meter, or behind the label where it has none.
- **Alerts** colour only the part of their own value: its number, text and meter, or the piece of the
  plate behind them.
- They always show their numbers; `style` `gauge` is drawn as `both`. Empty entries at the end are left
  out, and `parts` of a design with one value is not kept.

### Page backgrounds

Each page can have its own background:

```json
"background": { "type": "gif", "file": "2", "darken": 35, "animal": "cat", "animalSize": 4 }
```

On the web page: Display tab, "Background and colours", per page (with "Use this
background on every page"), with a preview in which the animal's jokes and moods can be
tried.

- **`type`:** `theme` (default: the theme's `background` colour; "Colour" on the web
  page), `picture` or `gif` (`file`). Unknown: `theme`, with a warning.
- **`file`:** `"1"` to `"32"` (a number is read too): the picture or GIF uploaded with
  `PUT /api/background/<id>` (see [web-api.md](web-api.md)) and kept in
  `/bg/<id>.anim`. Pages may share a file. Without the file the page shows its colour.
  Firmware before 2026-12-21 had 4 places and shows a page with a higher one in its colour.
- **`darken`** (0–90 %, default 0): darkens the whole background, colour included.
- **`animal`:** `raccoon`, `cat` or `monkey`: the pixel art of the startup screen as small
  figures that live on the page; none by default. Unknown: none, with a warning.
  - **`animalSize`** (1–5, default 3, written only with an animal and when it is not 3):
    the sprites of 48 × 48 pixels are 1, 1.5, 2, 2.5 or 3 times enlarged ("Tiny" to
    "Huge"). The animal's whole world grows with it (its steps, jumps, the rubbish bin and
    the vine), so it behaves the same at every size. Outside 1–5: the nearest.
  - The raccoon sneaks along the bottom edge, the cat walks along it, the monkey swings on
    a vine across the top. They prefer the free room between the items; behind an item
    they are drawn under it.
  - Every 20 to 60 seconds a joke, calm in between. Raccoon: dives into a rubbish bin,
    throws out a can and a fish bone, peeks, steals. Cat: hunts a butterfly or a laser dot
    and misses, rolls over, washes itself, sleeps with zzz. Monkey: eats a banana and
    throws the peel, does a somersault, scratches its head.
  - The car: with the engine off or idling (no RPM, or under 1200 RPM without rolling) it
    dozes off; from 6000 RPM it runs or holds on tight; when the shift lights flash it is
    startled. A profile without `rpm` and `speed`: just the calm life.
  - The rules live in `lib/dashcore` (`critters.cpp`) and, the same, in
    `web/js/model/critters.js`; the sprites are built into the firmware
    (`assets/critters/<animal>.anim`, made by `tools/make_critters.mjs`).
- **Files:** DBA1 animations as for the startup screen (`/config/startup.anim`): at most
  2 MB each, at most the screen size, at most 255 frames, all equally long, 256 colours.
  The Display tab converts a picture (one frame) or a GIF (at most 20 s, then it loops)
  in the browser, as for the startup screen: whole, larger or filling the screen, less
  sharp (2, 3 or 4 screen pixels per pixel) when it would be over 2 MB, and then with one in
  2, 4 or 8 frames, each shown that much longer. On the screen it is enlarged by whole pixels
  and centred. A GIF file is packed tighter than this format (the dashboard has to unpack it
  quickly), so a GIF of a few hundred KB can reach the limit.
- **See-through files:** the last field of the DBA1 header, 0 in every file until now, holds flags. With flag 1 a
  table follows the frame table: per colour of the palette how much of it is seen (0 to 255). Only pictures made for an
  item of [your own layout](#texts-icons-and-pictures) have it. Behind a page such a picture shows the page's colour where it
  is see-through. Older firmware looks at neither the flags nor what lies before the first frame: it accepts such
  a file, and shows black where it is see-through.
- **Drawing:** the background lies under everything else; how the screen is put together is
  under [Your own layout](#your-own-layout). It moves with the pixel shift.
  - The frame of a GIF is kept in its own size (a byte per pixel), and enlarged and coloured
    while the screen is put together. Only the parts that changed are sent; the numbers and
    gauges over them are not drawn again.
  - A GIF plays with its own timing, in step with the screen, which updates every 33 ms: at
    most 30 frames a second. When the dashboard cannot keep up it leaves frames out, so the
    GIF keeps its speed. An animal moves 10 steps a second.
  - An alert with the style `background` colours its value's area over the background.
    `flash` flashes the whole screen in the alert colour; the animation pauses and the
    background comes back after the flash.
  - Without the PSRAM for the frame the page shows its colour (logged).
- **`stillWhileDriving`** (root, for every page): `enabled` (default `true`), `speed`
  (0–300 km/h, default 10) and `rpm` (0–20000, default 2500). When enabled, the background
  stands still while the `speed` channel reads above `speed`, or, without a fresh speed
  reading, while the RPM is above `rpm`. Written only when it differs from the defaults, so a
  dashboard where it was turned off keeps `"enabled": false`. The Display tab asks before it is
  turned off: whoever does so takes the responsibility.
- AMOLED screens burn in: a still, bright picture leaves a shadow after many hours. Darken
  it and keep `pixelShift` on.

If the file is missing, the defaults apply.

- **Defaults:** every channel in the order `rpm, clt, afr, batt, oil_temp, oil_press, iat,
  map, tps, speed, gear, ign_adv, afr_target, fuel_press, egt1, lambda`, and the pages
  `big1small4` and `grid6`.
- **`values`:** the values that may be shown, in order of importance. `label` and `decimals`
  override the defaults, and so does `showIn` (see [Units](#units)). `unit` is only a text behind the
  number. `gaugeMin` and `gaugeMax` set the scale of its gauges
  (see [Analog gauges](#analog-gauges)). `peak` (optional, `"max"` or `"min"`) also shows the highest
  or the lowest the value has been (see [Highest and lowest value](#highest-and-lowest-value)).
  `gradient` lets its colour go along with it (see [Colour gradients](#colour-gradients)). A
  channel that the active profile does not provide is
  allowed: it is skipped, or shows `--` when it is assigned explicitly. `"auto": false` (since 2026-12-23) keeps a value off the
  pages with `"assign": "auto"`; it is only shown where someone put it. Values that come with a [page file](#page-file) have it.
  The first 256 count. A label or a unit is at most 96 bytes, also one that comes from a DBC.
- **`assign`:**
  - `"auto"`: each layout slot first gets its preferred channel. The remaining slots are
    filled with the enabled values in list order, skipping values the profile cannot
    decode.
  - A list: one key per slot, in slot order, 16 at most. `""` leaves a slot empty, and so does a value
    that is off in `values`; layouts give the space of empty slots to the others.
- **`settings`:** numbers, with booleans as 0/1. Unknown keys are kept, up to 32.
- **`pixelShift`:** moves the picture in 2-pixel steps every 3 minutes, against AMOLED
  burn-in.
- **`refresh`** (0–10, default 5): how often the small values change.
  - From 0 to 9 the readings in each interval are averaged, so values like AFR stay
    readable. The intervals are 2000, 1000, 700, 500, 300, 200, 150, 100, 70 and 50 ms.
  - 10 shows every reading, as before phase 3.
  - A value that goes missing, or comes back, is shown at once.
  - The big value is never averaged.
- **`theme`:** colours as `#RRGGBB` (shown as RGB565 on the screen). `needle` (default
  `#FF4A1C`) is the needle colour of the Classic design. The web page shows the other
  theme colours under "Background and colours" and a needle's colour with the gauge's
  look (a look's `needle` colour wins), so it is set in one place.
- **`shiftLight`:** lights along the edge of the screen, on every page, driven by the `rpm`
  channel.
  - `enabled` (default `false`): `true`/`false`, or 1/0.
  - `rpm` (1000–20000, default 6500): the shift RPM. Outside that range it is clamped,
    with a warning.
  - `shape`: how much of the edge they take. `top` (default): 11 lights along the top.
    `half`: 23 lights, half a ring, from halfway up one side over the top to halfway up the
    other. `ring`: 45 lights, all the way round.
  - `style`: `dots` (default), or `solid`: a closed band against the edge, in as many pieces as
    there would be dots.
  - `shape` and `style` are only written when they are not the default. Unknown: the default,
    with a warning.
  - The lights come on in pairs from the outside in (for the full ring: from the bottom up),
    the last one alone in the middle of the top. The first pair comes on at 80 % of `rpm`, the
    others in equal steps up to `rpm`: 6, 12 or 23 steps. The first half of the steps is green,
    the last sixth red, orange in between. For 6500 and `top`: green from 5200, orange from 5850,
    red from 6283.
  - From `rpm` on, all lights flash (0.1 s on, 0.1 s off), starting with all of them on at
    the moment `rpm` is reached.
  - A step goes off only when the RPM is a little below where it came on (1/24 of the way from
    the first pair to `rpm`; 54 for 6500), so a needle on the edge does not flicker.
  - Missing or stale RPM, or a profile without `rpm`: all lights off.
  - Round screen: along the circle, the red one at the top. Rectangular screen: along the top, for
    `half` and `ring` around the corners as well.
  - A dot that is off draws nothing. A dot that is on is always in front of everything else:
    values, gauges, the status line, the clock and the background.
- **`coldEngine`** (optional): the shift lights while the engine is cold. They then come on at a lower RPM, all in one
  colour, the flash too. It is only a picture: nothing is sent to the ECU, and its rev limiter stays as it is.
  - `enabled` (default `false`): on its own switch, so it also works with `shiftLight` off. The `shape` and `style` are those
    of `shiftLight`.
  - `key` (default `"oil_temp"`): the value that says how warm the engine is. The web page offers temperatures. `""`:
    none, and then it is off; that is what is left when the difference it looked at is removed. An unknown key
    switches it off with a warning.
  - `below` (default 70, from -1000 to 1000): cold under this, in the value's own unit.
  - `rpm` (1000–20000, default 4000): the shift RPM while cold. The lights never come later than they do when warm:
    with a lower `rpm` in a `shiftLight` that is on, that one counts.
  - `color` (default `"#378ADD"`).
  - Warm from `below` on, and cold again only 5 under it; both once it has been so for 1 second. The first temperature
    counts at once.
  - Without a temperature (missing, stale, or not in the profile) the lights work as `shiftLight` says.
  - Only written when something in it is not the default.
- **`pageRules`** (optional, at most 8): pages that come on the screen by themselves. The order is the priority: of the
  rules that apply, the page of the first one is shown.
  - `key`: the value it looks at, any [value key](#value-keys): also a G-force or a difference.
  - `when`: `"above"` (default) or `"below"` the `limit`, in the value's own unit; the limit itself counts, as for alerts.
  - `forMs` (0 to 60000, default 0): only once it has been so for this long.
  - `page`: the page it shows, from 0, as `activePage`.
  - **Over again** when the value is back over the limit by a margin: a fortieth of the value's default gauge scale (200
    rpm, 2 °C coolant, 0.05 g), and at most halfway to the end of that scale.
  - **`activePage` stays the page that was chosen.** It comes back when no rule applies any more, and after a restart.
    A page that a rule shows is never written to the file.
  - Someone who chooses a page (a swipe, the knob, the web page, the console) wins: the rules that apply at that
    moment do nothing until they have been over.
  - A page stays for at least 3 seconds before a rule changes it, also one that was just chosen. After a start
    a rule applies at once.
  - Without a value (missing, stale, or not in the profile) a rule does nothing. That is not the same as being over: after a
    page was chosen, it still waits.
  - A rule that is not complete, or whose page is not there, is left out with a warning. Safe mode has no rules.
- **`startup`:** the startup screen, shown once when the dashboard starts, before the
  first page.
  - `animation` (default `"raccoon"`): `"raccoon"`, `"cat"` or `"monkey"`, a pixel-art
    animal spinning on a turntable; `"custom"`, your own picture or GIF (uploaded, see
    below); or `"off"`. An unknown name gives a warning and the raccoon.
  - `seconds` (1–5, default 3): how long at most. Outside that range it is clamped, with a
    warning.
  - `sweep` (default off, only written when `true`): once the first page is up, the needles, arcs, blocks and
    bars of its gauges go from where they are to the end of their scale and back, in 1.1 s. Numbers keep
    showing the real values, or `--`. An alert or another page ends it at once. Under the same conditions as
    the animation, but also with `"off"`; and not in safe mode.
  - It plays while the other tasks start CAN, Wi-Fi and the web server, so it costs little
    extra time. Any knob action (or a button on the Live tab) ends it at once.
  - After a crash, a watchdog reset or a brownout (the voltage dip when the engine cranks)
    it is left out, so the values come back straight away. After power-on, an update, a
    rotation change or a restart from the console it plays.
  - The animals are built into the firmware (`assets/boot/<animal>.anim`, made by
    `tools/make_boot_animals.mjs`): 24 frames of 120 × 120 pixels with a palette and
    run-length coding, about 50 KB each, shown three times enlarged (360 × 360, centred).
  - Your own (`"custom"`): the Display tab reads a picture (JPG, PNG, WebP: one frame) or a
    GIF (all its frames, at most the first 5 s) on the phone and converts it in the browser
    (`web/js/model/startup_upload.js`, `gif.js`): placed on the screen (whole picture inside
    the circle, larger, or filling the screen; the rest black), at most 256 colours, every
    frame equally long (the usual delay of the GIF). It tries one screen pixel per pixel
    first and, when the file would be over 2 MB, 2, 3 or 4, and then one in 2, 4 or 8
    frames. The result is uploaded with
    `PUT /api/startup/custom` and kept in `/config/startup.anim` (through updates). The
    dashboard checks every frame and that it fits the screen before it stores it. Without a
    stored picture `"custom"` starts without an animation. A still picture is drawn once.
- **`alerts`** (per value, at most 4):
  `{"when": "above"|"below", "limit": 105, "style": "number"|"background"|"screen"|"flash", "color": "#FF0000"}`,
  or for one bit of a bit mask such as `EPS_Ev_Msk`:
  `{"when": "bit", "bit": 1, "style": "flash", "color": "#FF0000", "text": "OIL PRESSURE"}`.
  - `above` / `below`: on while the value is at or above (below) `limit`.
  - `bit` (0–31): on while that bit of the value is 1. The Display tab names the bits from
    the DBC (the signal's `bits` in `signals.json`, or a value table of powers of two). It
    refuses this for a signal of more than 24 bits: values are kept as a float, which cannot
    tell those bits apart.
  - `text` (optional, at most 20 bytes): shown instead of the value's label while the alert
    is on, in the colour the number has then.
  - `if` (optional): `{"key": "rpm", "when": "above"|"below", "limit": 500}`: the alert is only
    on while this other value is at or above (below) its limit too, such as a low oil pressure
    only with the engine running. One condition per alert. Without data for that value the
    alert does not come on. An `if` that cannot be read is left out with a warning, and the
    alert works without it.
  - `forMs` (optional, at most 60000): the alert (with its condition) must last this long, in
    milliseconds, before it comes on. Missing or 0: at once.
  - `keepMs` (optional, at most 600000): once it is on, the alert stays at least this long, in
    milliseconds, also when the value is back sooner (but not without data). Missing or 0: the
    usual second.
  - `showMs` (optional, at most 600000): the alert shows this long at most, in milliseconds, also
    when it is still true, and also with a longer `keepMs`. It shows again after it has been over.
    Missing or 0: as long as it lasts.
  - `otherPages` (optional, default `true`): the alert also shows while a page without this value
    is up: in a strip at the bottom of the screen, from edge to edge in the alert's colour, with its
    `text` (or the value's label) and the value. With more than one, the strongest style comes first,
    then the order of `values`. `false`: nothing shows of it on those pages, also not over the whole
    screen; `showMs` counts from the first page that does show it.
  - `number`: the number turns that colour.
  - `background`: the background of that value turns that colour.
  - `screen`: the whole screen background is that colour while the alert is on, instead of the
    page's colour, picture or animal, on every page (see `otherPages`).
  - `flash`: the whole screen background flashes (0.4 s on, 0.4 s off), on every page (see
    `otherPages`).
    The number keeps its own colour, also between the flashes, unless a `number` alert is on too.
  - An alert's colour is taken as it is, whatever the page's background is: a black number on a black
    page cannot be seen. Only the strip changes its two colours round where it would be lost. Texts
    that are not in an alert's colour themselves turn black or white where that colour lies behind
    them and would hide them.
  - Alerts of one value work together: with a `flash` and a `number` the screen flashes and the
    number has its own alert colour. Between two of the same style, the last in the list wins. The
    strip has one colour: that of the strongest, `flash`, then `screen`, `background` and `number`.
    The text is that of the strongest one that has a text.
  - An alert stays on for 1 s after the value is back, against flicker.
  - A value that does not come in is not above or below anything: the alert ends at once, and
    `signalLostAlert` has an alarm for that. A value that is switched off never alerts.
  - Alerts react to the raw readings, not to the averaged ones (see `refresh`).
  - A click on the knob (or the middle button on the Live tab) takes the alerts that are on off
    the whole screen. They stay visible as a coloured background until they end, unless another alert
    colours that value already; an alert that comes back later takes the screen again.
- **`signalLostAlert`** (optional, default `true`): an alarm when a signal is lost while the engine
  runs. `false` turns it off; `true` is not written. See below.
- **Pages:** at most 8; more are ignored with a warning.

### Values that do not come from the CAN bus

They are used as any other value: in `values` with a label, unit, decimals, alerts, a gradient and a
peak, in the slots of a page and in an item of your own layout. In the value table they have eleven places of
their own after the 64 of the CAN bus, so they are never cut off.

- **`differences`** (root, optional): at most eight values that are one minus another, `a` minus `b`. The
  `id` (1 to 8) gives the key: `diff1` to `diff8`.
  - `a` and `b` are keys of values from the CAN bus, and **of the same kind**: two channels that measure the same
    (AFR and AFR tgt, two temperatures), or else the same unit; for two signals without a unit that is up to you.
    With two kinds it never has a number, and the profile gets a warning. In a profile without one of the two it
    shows `--`.
  - It is worked out a hundred times a second, and shows `--` as soon as `a` or `b` does.
  - Without a `label`, `unit` and `decimals` in `values` it is called "AFR - AFR tgt", with the unit of `a` and the
    decimals of the one that has the most. Its gauges go as far from 0 on both sides as half of the usual scale of `a`.
  - **Units:** it follows `units`, or has a `showIn`, as its `a` would. A temperature goes to °F with × 1.8 only: 10 °C
    more is 18 °F more, not 50. Its limits and gauge ends in this file are in °C, kPa or km/h, as always.
- **`g_lat`, `g_long`, `g_total`:** the G-force to the sides (to the right, in a right-hand bend, is positive), forwards
  (while the car accelerates is positive) and in any direction, in g. They are there in any profile and without
  CAN, and show `--` when the sensor does not answer.
- **`signalLostAlert`** looks at the `a` and `b` of a difference, and not at the G-forces: that is no signal.
- An incomplete difference, or one with an `id` that is taken, is ignored with a warning.

### A signal that is lost

- **What is watched:** the signal of every value in `values` that is on and has `alerts`, the value in
  the `if` of those alerts (without it such an alert never comes on), and whether any CAN data comes
  in at all, also without any alerts.
- **How it shows:** as an alert of the value it belongs to, with the text `Oil P signal lost`, in the
  style and colour of the strongest alert that needs the signal; on every page, whatever
  `otherPages` says. No CAN data at all is one alarm for everything: the screen flashes red and the
  strip says `No CAN data`, on every page. A click takes both off the whole screen, as with any alert.
- **When:** while the engine runs, which is from 5 s after the RPM has come to 500 (the same rule as
  for the lowest value), and only for a signal that did come in: at least four times since the start,
  the last change of profile, the demo or a restart of CAN that was asked for. It is lost after 0.5 s,
  or three and a half times the usual time between its readings when that is longer. One that comes
  less than once a minute is not watched. While nothing comes in at all no signal is named: after 0.5 s that is `No CAN data`.
- **How long:** as long as the RPM says that the engine runs. Without an RPM that is not certain, as
  the ignition may be off: then 30 s at most, and again only when something came in and is gone once
  more. In a profile without an RPM, or with an ECU that never sends it, that is always so.
- A sensor that is broken while its ECU goes on sending a value is not seen by this.

### Units

Temperatures, pressures and the speed can be shown in another unit:

| `units` (root, optional) | Names | For the channels |
|---|---|---|
| `temperature` | `degC`, `degF` | `clt`, `iat`, `oil_temp`, `egt1` |
| `pressure` | `kPa`, `bar`, `psi` | `map`, `oil_press`, `fuel_press` |
| `speed` | `km/h`, `mph` | `speed` |

- **`showIn`** (per value, optional): the same names, for this value alone. Without it the value
  follows `units`; without either it shows °C, kPa or km/h.
- **Every number in this file stays in °C, kPa and km/h**, whatever is shown: `gaugeMin` and
  `gaugeMax`, `at` of a gradient, the `limit` of an alert and of its `if`, `barMin` and `barMax`, and `speed` of
  `stillWhileDriving`. So are the readings the alerts look at. The web page converts what it shows
  and what is typed.
- **Decimals:** one in bar (the MAP two), otherwise none; `decimals` of the value wins.
- **A value with a `unit` text is not converted**, not by `units` either: the profile may have done
  that already. The web page offers the text only for values without a choice of units, and takes it
  away when a unit is chosen.
- An unknown name, or one for another kind of value, counts as no choice, with a warning.

### Colour gradients

`gradient` of a value lets its colour go along with it: blue when the engine is cold, white when it is warm,
red when it gets hot. It works on every page, for numbers and for every gauge design.

```json
{ "key": "clt", "gradient": { "on": "both",
  "points": [ { "at": 40, "color": "#378ADD" }, { "at": 90, "color": "#FFFFFF" }, { "at": 110, "color": "#E24B4A" } ] } }
```

- **`points`:** two to four, each a value (`at`, in the channel's own unit) with its colour (`#RRGGBB`). They are
  kept from low to high. Below the first and above the last the colour stays the same, and in between there
  are sixteen tints from one point to the next.
- **`on`:** what has the colour: `number`, `meter` (the needle, arc, blocks or bar) or `both` (the default, not
  written). A meter with coloured zones then has one colour.
- **An alert's colour comes first**, as long as it is active. A stale value is grey. Where an alert's colour
  behind the value would hide a tint, or the dial's own face, that is black or white.
- With fewer than two usable points there is no gradient, and saving gives a warning. Older firmware (up to
  0.9) ignores it, and drops it at the next save from its own settings.

### What is logged

`log` (optional) says what the dashboard writes down of a drive. Without it, or for a field that is not there or not possible, it is as if it
said the defaults; when all of them are the defaults, it is not written.

- `auto` (default `true`): keeps the last `minutes` (5, 15 or 30; default 15) of every drive by itself, of the last three drives.
- `rate`: 1 to 20 samples a second (default 10).
- `maxMB`: 1 to 8 (default 4): so much of what was recorded and saved is kept, together, and never more than 50 logs. The oldest goes first.
- `values`: up to 24 value keys, of any kind ([Value keys](#value-keys)). Not there or empty: the values that are on in `values`. A key that the
  profile does not have is not logged; it stays in the list.
- `touch` (default `true`): a finger that is held on the screen sets a mark, or starts and stops recording.

It is part of a backup, and never of a [page file](#page-file).

### Highest and lowest value

`peak` of a value in `values`: `"max"` shows the highest it has been since the dashboard started,
`"min"` the lowest. Without it, or with anything else (a warning), only the value itself shows.

- **Where:** a number has it behind its label ("CLT max 104"), in the same unit and decimals; while
  an alert's text is there it waits. A gauge has a mark at that place of its scale, also when it has
  digits; a value off the scale is marked at the end.
- **What counts:** what is in the value table at each update of the screen (30 times a second), like
  the alerts, also for values on another page. A value off in `values` does not count.
- **The lowest value counts only while the engine runs:** from 5 s after the RPM has come to 500, until
  it drops below that. Otherwise the lowest oil pressure is always 0. In a profile without an RPM it
  always counts.
- **It starts again** after a restart, with another profile, when the demo starts or ends, and at a
  click on the knob (or the middle button on the Live tab) while no alert has the whole screen.
  Nothing of it is saved.

### Older firmware

- `theme` and `gaugeLook` of a page and `auto` of a value are optional (since 2026-12-23). Firmware before them shows such a page
  in the colours of the screen, can show such a value on a page with `"assign": "auto"`, and drops all three when it saves the file
  itself.
- `log` is optional (since 2026-12-23). Firmware before it logs nothing, drops it when it saves the file itself, and leaves the files in `/logs` alone.
- The item type `map` is optional (since 2026-12-23). Firmware before it leaves it out, with a warning, and drops it when it saves the file itself.
- The item types `gmeter`, `graph`, `text`, `icon` and `picture` are optional. Firmware before them (up to 0.9) leaves them out, with a warning, and
  drops them when it saves the file itself.
- `differences` and the keys `diff1` … `diff8`, `g_lat`, `g_long` and `g_total` are optional. Firmware before them
  (up to 0.9) leaves those values out, with a warning, and drops them when it saves the file itself.
- `signalLostAlert` is optional. Firmware before it (up to 0.9.1) has no such alarm, and drops the
  field when it saves the file itself; the alarm is on again after the next update.
- `peak` is optional. Firmware before it shows the value alone, and drops it when it saves the file
  itself.
- `units` and `showIn` are optional. Firmware before them shows °C, kPa and km/h, with the same alerts,
  and drops both when it saves the file itself.
- `pageRules` is optional (since 2026-12-23). Firmware before it stays on the chosen page, and drops the rules when it saves
  the file itself.
- `coldEngine` and the design `limit` are optional (since 2026-12-23). Firmware before them has the usual shift lights,
  shows the design as Classic, and drops `coldEngine` when it saves the file itself.
- `shape` and `style` of `shiftLight`, `labelAligns`, `labelAlign` and the item type `line` are
  optional (since 2026-12-21). Firmware before them shows the dots along the top, the labels in the
  middle and no lines, and drops them when it saves the file itself.
- **Compatibility:** `saved`, `refresh`, `theme`, `alerts`, `shiftLight`, `startup`,
  `styles`, `style`, `gaugeMin`, `gaugeMax`, `needle`, `gaugeLook`, `look`, `background`
  and `stillWhileDriving` are optional and the schema stays 1.
  Firmware before the gauge designs draws every gauge as Classic and every page on the
  theme colour, and drops `gaugeLook`, `look`, `background` and `stillWhileDriving` when it
  saves the file itself. Firmware before 2026-12-21 had `stillWhileDriving` off when the file
  does not have it; since then it is on.
  Firmware before the analog gauges shows every value as a number and drops the gauge
  fields when it saves the file itself.
  Firmware before the shift lights ignores `shiftLight` and drops it when it saves the file;
  firmware before the startup screen does the same with `startup`.
  Firmware before `if`, `forMs`, `keepMs`, `showMs` and `otherPages` shows such an alert without its
  condition, at once, as long as it lasts and on every page, and drops them when it saves the file
  itself. It leaves out an alert with the style `screen`, with a warning.
  Firmware 0.3 reads a `bit` alert as an `above` alert with an incomplete limit and skips
  it with a warning.
  Firmware from phase 2 reads the file and ignores them, so a rollback after an update
  keeps working.

## Page file

One page as a file, to give to someone else (Display tab, "Save as a file" and "Open a page from a file…"). Made, checked
and opened by the web page (`web/js/profile/page_file.js`); the dashboard itself never sees one. Its name ends in
`.page.json`.

```json
{
  "format": "canchecked-page", "schema": 1, "savedAt": "2026-12-23T09:00:00.000Z",
  "screen": { "w": 466, "h": 466 },
  "page": { "layout": "custom", "assign": "auto", "settings": {}, "custom": { }, "background": { "type": "picture", "file": "4" } },
  "theme": { "background": "#000000", "value": "#FFFFFF", "label": "#808080", "unit": "#BDBDBD", "bar": "#9C9C9C", "needle": "#FF4A1C" },
  "gaugeLook": { "design": "sport" },
  "values": [ { "key": "rpm", "gaugeMax": 7500, "alerts": [ { "when": "above", "limit": 7000, "style": "flash" } ] } ],
  "differences": [ { "id": 1, "a": "afr", "b": "afr_target" } ],
  "names": { "rpm": "RPM", "diff1": "AFR - target" },
  "pictures": { "4": { "sha256": "…", "data": "<base64 of the picture as the dashboard has it>" } }
}
```

- **`page`:** as in `display.json`, without `saved`. A page with automatic values has the values that were on it when it was saved.
- **`theme`, `gaugeLook`:** all colours and the default look the page was made with.
- **`values`:** what was set for the values that are on the page, as in `display.json`, without `enabled` and `auto`.
- **`differences`:** A and B of every difference that the page or the condition of an alert in the file uses. Its `id` only means
  something within the file.
- **`names`:** what each value was called, for a dashboard whose profile does not have it.
- **`pictures`:** the background and the pictures that are items, by their id within the file. A picture that was not on the
  dashboard is not in it, and neither is what showed it.
- **Not in it:** Wi-Fi, passwords, units, shift lights, page rules, the startup screen, the profile, and settings of the device.

**Reading one.** A file from someone else can hold anything. At most 16 MB; only the fields above are read, each checked for its type and
range; texts are cut to 64 bytes and only ever shown as text. It is refused as a whole, with the reason, when it is not JSON, has another `format`, a newer
`schema`, a layout this dashboard does not have, a value key that cannot exist, a difference without its A and B, or a picture that is missing, does not have
its `sha256` or cannot be decoded.

**Opening one** adds a page to the draft on the Display tab:

- Values that are in the value list keep the settings they have. Others are added with those of the file and `"auto": false`.
- A difference with the same A and B is used; another one gets a free number. Every place that names it follows: items, parts, `helpKey` of a
  graph, the values of a correction map and the condition of an alert.
- Alerts only when someone turns them on. They come after those the value has, four at most.
- Pictures get an empty place, never one that is in use.
- `theme` and `gaugeLook` are only kept on the page when they differ from those of the screen.

## Log file

What `GET /api/logs/<id>` gives, and what the Logs tab saves as `<name>.mxlog` and opens again. One encoder writes it on the dashboard
(`lib/dashcore/src/dashcore/log_format.h`) and one in the browser (`web/js/model/log_file.js`); `test/fixtures/logs.json` has examples that both give byte
for byte.

It begins with the 8 bytes `MXLOG`, CR, LF, 0. After that come blocks:

| Bytes | What |
| --- | --- |
| 2 | `LG` |
| 1 | type |
| 2 | length of the content, little-endian |
| … | content |
| 4 | CRC-32 of the type, the length and the content, little-endian |

A block that is damaged or not whole is skipped up to the next `LG` that begins a good one, so half a write at the end costs only that write. A type that a
reader does not know is skipped too.

In the content a number is written in 7 bits a byte, lowest first; one that can be negative as 0, -1, 1, -2, …. A text is its length in bytes and UTF-8, at most 256 bytes: a longer
name is cut when it is written. Every time
is in milliseconds since the dashboard started.

| Type | Content |
| --- | --- |
| 0 Info | version (1 byte, now 1), id, kind (1 byte: 0 automatic, 1 recorded, 2 saved), from, to (0: open), firmware. Only what lies between from and to is of this log. |
| 1 Head | version (1 byte), milliseconds between samples (2 bytes), name of the profile, number of values (up to 24), and of each: key, label, unit, decimals (1 byte). A new one follows when the values change. |
| 2 Samples | the last byte of the head's checksum they belong to (a head that is lost does not give wrong names), time of the first, how long after it the last is; then the samples: from the second on first the difference of its time with what `rate` gives, then one bit per value that changed, and of those the difference |
| 3 Mark | time, kind (1 byte: 0 by hand, 1 an alert that began, 2 a note: trouble on the CAN bus that began or was over), text |
| 4 Gap | from, how long: the dashboard could not write this part |

A value is a whole number of its last decimal; 0 stands for "not there", so 0 and more are written one higher. It is in the unit of its channel (°C, kPa, km/h), also
when the screen shows another one, with up to two decimals more than the screen has where the signal is that fine. Every block with samples begins from nothing, so
each can be read alone. Ten samples a second of 16 values is about 11 KB a minute.

The web page treats a file as something from a stranger: at most 32 MB, every length and number checked, texts only as text, and a cell of a CSV never begins a formula.

### Logs on the dashboard

A drive goes from the start of the dashboard until it goes off. It is written once, however many logs have a part of it, in pieces of about 64 KB. Everything about the logs is in the
names in `/logs`, so nothing has to be kept in step:

```
12-60000.seg                    drive 12, from 60.000 s on: blocks as above, without the 8 bytes in front
13-12-r-60000-720000.log        log 13 (empty file): of drive 12, recorded (a automatic, s saved), from and to; 0: goes on
13.last                         the last number that was given
```

A piece goes when no log has a part of it any more.

## Wi-Fi: /config/wifi.json

```json
{
  "schema": 1,
  "ap": { "ssid": "MX5-Dash", "password": "k7mhq2xw9d", "passwordNew": true, "mode": "timeout", "minutes": 10 },
  "sta": { "enabled": true, "ssid": "Home", "password": "…", "others": [{ "ssid": "Phone", "password": "…" }] },
  "page": { "open": true, "salt": "9f…", "hash": "41…", "rounds": 100000, "devices": "c0…" },
  "hostname": "mx5dash"
}
```

- **`ap`:** the dashboard's own network. The password must be 8–63 characters.
  - The dashboard makes one itself when there is no file, when it cannot be read, or when the password
    is still `mx5dashboard`, which every dashboard had up to version 0.8.0.
  - `passwordNew`: the dashboard made it and no phone has used it yet, so the screen shows it.
    Left out otherwise. Older firmware ignores it.
  - `mode` `timeout`: it turns off `minutes` after start, but not while a phone is connected or
    `passwordNew` is there, nor in the ten minutes after that (`dash::ApTimer`). It is on again after
    the next start. What a new dashboard has, with 10 minutes.
  - `mode` `always`: the network is always on. Also when the file has no `mode`: that was the default
    until 2026-12-22, and a dashboard keeps what it did.
  - The serial command `wifi reset` starts with new settings, and a new password.
- **`sta`:** optional home networks and phone hotspots, three at most: the first in `ssid` and
  `password`, the rest in `others`. So firmware from before the list reads the first one. A
  password may be empty (open network) or 8–64 characters.
  - The dashboard joins the strongest one it sees, and stays on it until it is gone. When one does
    not work, it tries another one first.
  - It tries again every 20 s, but not while a phone is on its own Wi-Fi: looking for networks can
    interrupt that phone. After a start, a change or a lost connection it always tries once.
  - Its own network stays on.
- **`page`:** the web page on the home network or hotspot (see [web-api.md](web-api.md),
  Security). Missing: closed.
  - `open`: the page opens there, after logging in. Needs a password, and a Wi-Fi password
    on every network of the list; otherwise the dashboard reads it as `false`.
  - `salt`, `hash`, `rounds`: PBKDF2 (HMAC-SHA-256) of the page's password, in hex; the salt goes
    in as its hex text. The password itself is not kept.
  - `devices`: 16 random bytes in hex. What a device remembers after logging in is made of `hash` and
    this. Another one, with a new password or "Log out every device", makes that worthless for all of
    them. It is no secret. Missing while there is a password: made at the start.
  - `key`: only in files of firmware up to 0.9.1, the secret that every request then carried readable
    over the network. It is not read any more, nothing is made from it, and it leaves the file at the first
    start: every device logs in once more, with the same password.
  - **Back to firmware up to 0.9.1:** that wants a `key` and finds none, so it keeps the page closed on other
    networks, and drops the password with its next save. On its own Wi-Fi everything works; set the
    password for the page again there.
- **`hostname`:** the name for `http://<hostname>.local/` (a–z, 0–9, -).

The file holds the Wi-Fi passwords in plain text. The API never sends them back, nor `hash`; `devices`
only goes to a device that logs in.

## Layouts

A layout only decides geometry. The shared widgets draw the values, as a number or an
analog gauge (see [Analog gauges](#analog-gauges)), show `--` for missing or stale data,
and redraw only what changed. A new layout is one file in
`lib/dashcore/src/dashcore/layouts/` with `DASH_REGISTER_LAYOUT`.

| id | Name | Slots (preferred channels) | Settings |
|---|---|---|---|
| `big1small4` | One big + four small | big (rpm), small1 (clt), small2 (afr, lambda), small3 (batt), small4 (oil_temp, iat) | `bigBar` (0/1, default 1), `barMin` (0), `barMax` (7500) |
| `grid6` | Grid | six cells (rpm, clt, afr/lambda, batt, oil_temp, oil_press/iat) | none |

Both layouts support round and rectangular screens of 200×160 pixels or more.

**Round screens:** each row is as wide as the circle allows at that height.

**`big1small4`:**
- portrait and round: small values in rows of two below the big value;
- landscape: beside it.

**`grid6`:**
- portrait and round: up to 3 values in one column, more in rows of 2;
- landscape: up to 3 in one row, more in 2 rows.

The native tests (`test/test_layout`) check every combination of used slots on six screen
types. Every rect must be even-aligned, inside the visible area (also after the 2-pixel
shift) and free of overlap.

### Your own layout

The layout `custom` (format above) has no slots: each item has its own rectangle.

- **Easy mode** (web editor): a grid of 24 × 24 cells. Items snap to the grid lines, keep
  a minimum size of 60 × 40 pixels (status line 60 × 18, clock 60 × 24, G-meter and graph 96 × 96, a
  rectangular graph 96 × 64, correction map 116 × 116 or 116 × 96, text 36 × 18, icon and picture 24 × 24), cannot overlap and stay inside
  the visible area, on a round screen inside the circle. An item dropped where it does
  not fit goes to the nearest place where it does.
  A line lies with its middle on a grid line, or halfway between two items less than a cell apart.
  It may cross other lines and stick out of a round screen, which cuts it off, but not run
  through an item: where something is in its way it gets shorter.
- **Advanced mode:** placement to the pixel (even numbers), minimum 32 × 24 pixels (status
  line and clock 32 × 16, a line 24 long, G-meter and graph 76 × 76, a rectangular graph
  90 × 60, correction map 76 × 76 or 100 × 80, text, icon and picture 16 × 16), overlap allowed. The editor marks items that overlap or stick out.
- Switching from Advanced to Easy moves only the items that do not fit, to the nearest
  free place (smaller if needed), after asking.
- **Drawing:** every item draws in a sprite of its own, only what is different. The screen is
  put together from the bottom up (`dash::Compositor`): the page's background (colour,
  picture, GIF, animal), the items in their order, and the shift lights over all of them. An
  item is see-through where it has no text or dial, except with an alert background. Only the
  areas where something changed are put together again, with everything that lies there, and
  sent to the screen in strips; so nothing flickers, and what lies on top stays on top. An
  item without memory for its sprite is left out (logged).

## Numbers

ArduinoJson 7 stores numbers with few digits as `float` and rounds the last bit
imprecisely, for example `0.05` becomes 0.049999997. The firmware reads profile numbers
with `dash::jsonNumber`, which recovers every decimal with up to 6 significant digits
exactly. That covers DBC factors and offsets. Values in the value table are `float`.

A number of more than 10^9 in `display.json`, for a scale, a line or a setting, is no number: as if it was not there.

A file in which an object has more than 300 members is refused: the time that ArduinoJson takes goes with the square of their
number, and nothing here needs so many. Of what is wrong in a file, the first 100 warnings are kept.

## Seed profiles and tests

- **`profiles/me442/`, `profiles/emu_black/`, `profiles/haltech/`, `profiles/seeds.json`:**
  generated by `node tools/make_profile.mjs` from the DBCs in `test/fixtures/`. The list and
  the channel tables are in `tools/profiles/` (`index.mjs`, one file per ECU); the
  automatic mapping gives the same tables (`test/js/profile.test.mjs`), and a unit that
  converts (bar to kPa) is converted as the automatic mapping does.
  `node tools/make_profile.mjs --check` and the JS tests fail when the committed files are
  out of date.
- **`test/fixtures/ECUMaster_EMU_Black_CAN_stream.dbc`:** written for this project from the
  table in ECUMaster's EMU Black User Manual (document version 1.4, chapter "CAN Stream"):
  the seed profile, the simulator and the mock server use it. `test/js/emu_dbc.test.mjs` checks
  every signal with frames filled in by hand.
- **`test/fixtures/Haltech_Broadcast_V2.dbc`:** written from Haltech's published protocol
  description; not checked against an ECU.
- **`test/fixtures/decode_vectors.json`:** shared test vectors with expected values worked
  out by hand. The JS decoder (`test/js/`) and the C++ decoder (`test/test_profile`) must
  both produce them. They include all ME442 channels from real frame layouts.
