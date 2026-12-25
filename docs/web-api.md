# Web API

The web interface (`web/`) talks to the dashboard over this API. Everything is JSON; an
error answers with an HTTP error status and `{"ok": false, "error": "<English message>"}`
that the page shows as it is. `tools/mock_server.mjs` implements the same API with made-up
data, for working on the web interface without the hardware.

The server is ESP-IDF's `esp_http_server` (`src/web/`), at most 10 connections at once.
Any request for another host gets a redirect to `http://192.168.4.1/` (captive portal), so
a phone that joins the dashboard Wi-Fi opens the page by itself.

## Security

Every request under `/api/` is checked first (`lib/dashcore/src/dashcore/request_guard.h`,
`dash::checkRequest`). What it takes depends on the network the request comes from:

| The device is on | What it needs |
|---|---|
| The dashboard's own Wi-Fi: the connection runs from `192.168.4.x` to `192.168.4.1` | Nothing more: the Wi-Fi password is the lock (the Network tab warns while it is still the default). |
| The home network or hotspot | Closed until "Open the page from these networks too" is on (Network tab). Then a device logs in once, and every request has a code of its own, a `GET` as well. |

**On the dashboard's own Wi-Fi** what is left to stop is another website that the phone has open:

- **Host** `192.168.4.1`, `<hostname>` or `<hostname>.local`; otherwise `403`, also for a `GET`.
  This stops DNS rebinding, where a site points its own name at the dashboard's address. Anything
  else that is opened there under another name gets the captive portal's redirect.
- **Content type** of a change (anything but a `GET`) `application/json` or
  `application/octet-stream` (uploads), also without a body; otherwise `415`. A form or a "simple"
  `fetch` of another site can only send the types of a form or none; the two above need a CORS
  preflight, which the dashboard never allows. This holds on every network.

**On another network** anybody can listen in, so nothing that crosses it may be of use to somebody
else: not the password, and not a request that is sent again or changed. Both sides work out the same
keys and codes, and never send them (`lib/dashcore/src/dashcore/page_session.h`,
`web/js/model/page_session.js`; examples in `test/fixtures/page_session.json`). HMAC below is
HMAC-SHA256 with the 32 bytes of a key; keys, digests and random numbers are lowercase hex texts; `\n` is
a line feed.

1. **Logging in**, once per device. `POST /api/login/challenge` (no body) answers `{"ok": true,
   "challenge": "<64 hex>", "salt": "…", "rounds": 100000}`, or `409` while the page has no password.
   `hash` is PBKDF2-HMAC-SHA256 of the password (the salt's hex text as the salt, `rounds` rounds, 32
   bytes), which is what the dashboard keeps of it. The page answers with `POST /api/login`
   `{"challenge": "…", "proof": HMAC(hash, "mx5dash login\n<challenge>")}`.
   - Right: `{"ok": true, "devices": "<32 hex>"}`. The device now works out its **secret**,
     `HMAC(hash, "mx5dash device\n<devices>")`, and keeps only that, in `localStorage` (so per address:
     `http://mx5dash.local/` and `http://192.168.1.57/` each log in once). `devices` is in `wifi.json`
     and is no secret: without the hash it gives nothing.
   - `403` for a wrong password; after five in a row every try gets `429` for a minute. `409` for a
     challenge that is unknown, was used or is older than 30 s. `400` for a page of version 0.9.1 or
     older. On the dashboard's own Wi-Fi it answers `{"ok": true}` and looks at nothing.
2. **A session** for every tab, and again after every start of the dashboard. A request without a
   session is refused with a challenge, and the page answers that with `POST /api/session`
   `{"challenge": "…", "proof": HMAC(secret, "mx5dash session\n<challenge>")}`. That gives
   `{"ok": true, "session": "<16 hex>"}`; the session's **key** is
   `HMAC(secret, "mx5dash key\n<challenge>\n<session>")`. The dashboard keeps 16 sessions in memory; a
   new one takes the place of the one that was used the longest ago.
3. **A code for every request**, in the header **`X-Dash-Code`**:
   `<session>.<number>.<content>.<code>`. `number` counts the requests of the session from 1, `content` is
   the SHA-256 of the request's content (also when there is none), and `code` is `HMAC(key,
   "<method>\n<path with query>\n<Content-Type>\n<number>\n<content>")`, with the path as it is sent and an
   empty text for a request without a `Content-Type`. A header and not a cookie: a browser adds cookies
   by itself, also to a request that another website starts.

What the dashboard does with it:

- **The code is checked before anything of the content is read**, and the content before anything is done
  with it: `web::receivePiece` gives no handler the last piece of content that is not what the code says
  (`400`), also of an upload in pieces. A handler that reads content is registered with
  `routeWithContent`; for any other route a request with content is refused
  (`test/js/request_content.test.mjs` compares the two).
- **A number counts once.** Requests overtake each other, so a lower one than the last is fine as long as
  it is new and at most 255 behind.
- **Refused**, with a `lock` that says what the page does (`web/js/api.js`). Nothing was done with such a
  request:

| Answer | When | The page |
|---|---|---|
| `401` `"lock": "login"`, `challenge` | no code; or, from `/api/session`, a secret that is not right (any more) | starts a session with its secret and asks once more; without one, or when it is no longer right, it shows the login |
| `401` `"lock": "session"`, `challenge` | a code that is not right or of a session that is gone; a challenge that is too old | starts a session and asks once more |
| `409` `"lock": "repeat"` | the number was used | see below |
| `403` `"lock": "closed"` | the page is not open on this network | says so (`web/js/pages/login.js`) |

- **A browser sends a request twice by itself** when it finds the connection dead (Chrome does so with a
  `PUT`). The dashboard does not carry out the second. It remembers its answers to the last 8 changes (up to
  512 bytes each) and gives it along: `"first": {"status": 200, "answer": {…}}`, which the page takes as the
  answer. When the content of the first never arrived whole, the second is refused as `session`, so the
  page sends it again. After a restart the session is gone, with the same result.
- **What ends it:** a new password and `POST /api/wifi/logout` make new `devices`, so every remembered
  secret is worthless and every session ends at once. A restart ends the sessions only.
- **Wrong codes and wrong secrets never count** for the pause after five wrong passwords, so nobody on the
  network can keep out a device that has logged in. Nor do they help to guess the password: `devices` is in
  every secret, and only a right password gives that. Challenges are not kept either (each has a code of
  the dashboard's own), and only a right answer takes a place for a session, so asking for many pushes
  nobody out.
- **Left to the dashboard's own Wi-Fi** (`403` elsewhere), for a phone that was left unlocked and a page
  that was changed while it loaded:
  - `POST /api/wifi/logout`, `POST /api/storage/erase` and `POST /api/update`, a firmware file
    (`dash::onlyOnOwnWifi`). Installing a release from the internet (`/api/update/check`,
    `/api/update/install`) and going back to the firmware that is on the dashboard already
    (`/api/update/previous`) work from anywhere: those only install what is on GitHub under this
    firmware's repository, checked over HTTPS, or what was installed before.
  - In `PUT /api/wifi` (`dash::wifiChangeNeedsOwnWifi`): a network with its password, the
    dashboard's own Wi-Fi (`ap`), its name (`hostname`) and who may open the page (`page`). So no
    password crosses that network at all, and a phone that was left unlocked cannot lock you out.
    From there a device can still choose the network to join, turn it off and forget one.
- Not with a network without a Wi-Fi password on the list, and the dashboard does not stay on a network that
  uses `192.168.4.x` itself: its devices could not be told from phones on the own Wi-Fi.

**What this does not stop.** The codes are no encryption, and nothing proves that the page comes from the
dashboard:

- **Reading along.** Somebody on the same network can still read everything the page and the dashboard
  say: the live values, the settings and pages, profiles with their DBC, pictures, the names of the Wi-Fi
  networks, what the dashboard tells about itself, a crash report. Not in it: any password, hash or secret.
- **The live key** (`live` in `GET /api/info`) can be read too. It opens the [WebSocket](#live-websocket-ws)
  and nothing else: that sends live values and takes no commands. So somebody else can also ask for the
  values, until the next restart or change of who may open the page.
- **Guessing the password** from a login that was overheard, at the cost of PBKDF2 for every try. A long
  password is what stops that.
- **Changing the page while it loads.** Who can change what comes by (not only read it) can put
  something in the page that keeps the secret or the password that is typed, and tell the browser to go on using that page.
  Then only a new password helps, given with a page that is right: clear what the browser keeps of the dashboard first, or
  use the dashboard's own Wi-Fi in a private window.
- **Being in the way:** holding up requests, or keeping the server busy.

HTTPS would stop these, but a browser trusts no certificate for a local address: every device would show a
warning, and people learn to wave that away. So use the page on your own network or hotspot, not on a
shared one.

**Limits of the server.** All headers of a request together may be 2048 bytes (`max_req_hdr_len`;
ESP-IDF's default is 1024), which it only takes from memory when they come: Chromium sends up to 612 bytes of
its own (measured 2026-12-22), and the code adds at most 172. A path with its query may be 512 bytes. A
session belongs to no connection, so the 10 connections are shared as before.

The page files themselves hold no secrets and are open to all. They come with a
`Content-Security-Policy` (`dash::pagePolicy`): only scripts and styles from the dashboard itself, no
script or style in the HTML, connections only to the dashboard, no forms, and no other site can show
the page inside its own. Pictures are drawn on a canvas; the only image address allowed is `data:`, for
the page's icon. The WebSocket's address is in it by name (`ws://<Host>`), because `'self'` does not
cover it in older versions of Safari.

## The page's files

Every file of the page but `index.html` has a fingerprint of the whole page in its address: `/v/<build>/js/app.js`. The build
is the `firmware.web` of `GET /api/info`, and changes when any file does. Relative imports keep it by themselves. So a page
never runs with files of two versions, and a browser does not ask twice for a file.

| Asked for | Answer |
|---|---|
| `/`, `/index.html` | `Cache-Control: no-cache` with an `ETag`: asked for at every visit, mostly a `304`. It names the files of this version |
| `/v/<build>/…` of this version | `Cache-Control: public, max-age=31536000, immutable`, and an `ETag` for a browser that asks all the same |
| `/v/…` of any other version | `404`, `no-store`: never a file of this one |
| `/js/app.js`, `/css/app.css` | `302` to those of this version. The `index.html` of firmware up to 0.9.1 names them, and a browser can still have that |
| anything else | `404`, `no-store` |

`index.html` is made when the firmware is built, by `tools/web_page.py` (the mock server does the same in
`tools/web_page.mjs`; a test compares the two). In `web/` it has plain addresses. That puts the build in them, and adds two lists,
both from the imports in the files:

- `<link rel="modulepreload">` for every file that the page starts with, so a browser asks for them all at once. One without it
  (Safari before 17) finds them one after the other.
- `<meta name="later">` for every other tab: the files it needs besides those, in steps. `web/js/model/later.js` loads them when
  the tab is opened, and quietly, one at a time, once the first tab is there.

**New firmware while a page is open.** The dashboard restarts, so the connection drops. When it is back the page asks
`/api/info`, sees another `firmware.web` than the build in its own address, and shows a banner with a Reload button. Until
then it goes on with the files it has. A tab that was not loaded yet gets a `404`: it says that there is new software and offers
the same reload. Changes on the Display tab that were not saved are there again after it. Without a connection such a tab says that,
with "Try again".

## Live: WebSocket `/ws`

ESP-IDF cannot check who opens a WebSocket. So the dashboard sends nothing until the first
message has the live key: `{"t": "key", "key": "<live of GET /api/info>"}`. Another website can
open the connection, but its browser does not let it read `/api/info`. The key is new after every
start and whenever the page is opened, closed or gets a new password for other networks, or every device
is logged out; a connection with an older or wrong key is closed, and the page asks for the new one when it
connects again. Nothing else is read from the WebSocket: commands go through the API, where the key is of
no use (see [Security](#security) for who can read it).

The dashboard sends every 100 ms while a page is connected, every second while firmware is
being written (an upload or an online update; on a weak Wi-Fi the download needs the
airtime):

```json
{"t": "live", "gen": 12, "pg": 3, "page": 1, "rule": 1, "pages": 2, "up": 845,
 "can": {"state": "running", "kbps": 500, "lo": false, "rx": 123456, "data": true,
         "err": 2, "fpm": 24300, "win": 60},
 "demo": false, "upd": "0.4.0", "v": [3150, 88, 14.72, null]}
```

- `page`: the page on the screen, from 0. `rule`: only present while a rule of display.json `pageRules` shows it: its number,
  from 1. `activePage` of `GET /api/screen` stays the page that was chosen, and `gen` does not change with a rule.
- `upd`: only present when the dashboard found a newer release online (the page marks the
  Update tab).
- `safe`: only present (true) in safe mode; the page shows a banner with a restart button
  and hides it when a save left safe mode.

- `can.state`: `stopped`, `detecting` (finding the bitrate), `running`, `listen-only`,
  `errors` (too many bus errors, also with good frames in between: the dashboard only listens, for
  `can.wait` more seconds at least; `wait` is only there in this state, and `can.alone` (true) when nobody else on the bus
  acknowledges the ECU's frames, so that no new values come in until then), `bus-off`, or `failed` (the controller did not start;
  the dashboard tries again, see the README).
- `can.err`, `can.fpm`: bus errors and frames received in the last `can.win` seconds (a
  minute, less just after the CAN start). The Live tab shows them as errors per frame attempt
  (errors / (frames + errors)), as the console's `stats` does.
- `v`: one number per catalog slot (`/api/catalog` `values`, same order), in the unit of the
  catalog: °C, kPa and km/h, whatever unit the screen shows (display.json `units`). `null` means
  missing or stale: older than 500 ms, or than three and a half times the time between its
  messages when those come slowly (at most 3 s).
- `gen` changes whenever the running configuration changes (screen saved, page switched,
  profile reloaded); `pg` only when the profile changes, so the value list must be fetched
  again.
  Both begin at a random number at every start, so the same number means the same settings, also to a page that stayed open
  while the dashboard restarted.

The page reconnects by itself: 0.5 s, 1 s, 2 s, then every 4 s, and at once when the phone
screen turns on again. Eight seconds without a message count as a lost connection (on a weak
Wi-Fi, TCP itself waits seconds before it sends a lost packet again).

A client that does not keep up (its socket has less than half of its send buffer free,
lwIP's `select()` says not writable) gets no live message until it has caught up: an old
snapshot is not worth sending late, and a send into a full socket would stall the server and
then close the connection. Each message sent counts as traffic for the server's
least-recently-used purge (`httpd_sess_update_lru_counter`): the page sends only its key on the
WebSocket, and without it a new connection while all sockets are taken would close the live
connection first.

Pages that poll (`/api/update`, `/api/wifi`) wait for each answer before the next request
(`repeat` in `web/js/api.js`), so requests do not pile up on a slow link.

The server handles one request at a time. A long one (a firmware or profile upload, a large
download) sends the live messages itself between its chunks (`web::liveDuringRequest`), so
the Live tab keeps running meanwhile.

So nobody may keep the others waiting (`dash::ReadPace`, `request_guard.h`). Only the time in which the server waits for the client
counts:

- The head of a request, a message over the WebSocket and what is left of a request that was refused: 5 s of waiting for every 8 KB.
- The content of a request: 30 s for every 4 KB, so a phone on a weak Wi-Fi can still upload a picture.

After that the server closes the connection. An answer in the middle of an upload ("not enough room") reaches the page once the rest of
the file has come in.

## Screen

| Request | Body / answer |
|---|---|
| `GET /api/catalog` | Profile (`id`, `name`, `warnings`, ...), `values` (slot order: `key`, `label`, `unit`, `decimals`, `available`, `channel`, the plausible range `min`/`max` of a channel, the default gauge scale `gaugeMin`/`gaugeMax`, and the CAN signal behind it: `msg`, `ext`, `signal`; last come the values that do not come from the CAN bus: the G-forces, and the `differences` of `display.json`) and all logical `channels` (`id`, `label`, `unit`, `decimals`, `mapped`). |
| `GET /api/signals` | `signals.json` of the active profile, as stored. |
| `GET /api/screen` | `{gen, config, warnings}`: `config` is `/config/display.json` (see [profile-schema.md](profile-schema.md)). In safe mode the screen shows the standard pages, and `config` is the stored file (a warning says so): saving it leaves safe mode. |
| `PUT /api/screen` | Body: a complete `display.json`, at most 96 KB (413 above that; so has `POST /api/preview`). Checked, saved and shown at once. Answer `{ok, gen, warnings}`. |
| `POST /api/preview?page=N` | Body: a `display.json` (unsaved edits). Answer: `screen` (`w`, `h`, `round`), `layout`, `fallback`, `slots` (`name`, `kind`, `rect`, `key`, `label`, `unit`, `available`, `style` `number`, `gauge` or `both`), `status` rect. For a page with its own layout (`custom`): one slot per value item (`name` `item1`…, `item` its index, `kind` `big` or `value`, `rect` as drawn, without `rect` when it is off the screen), and the `status` and `clock` rects when it has them. Its lines, G-meter, graphs, correction maps, texts, icons and pictures are left out, and so are the shift lights: the page draws those itself (`web/js/model/shift_light.js`, `g_meter.js`, `graph.js`, `map_panel.js`, `item_art.js`). A value that is off is left out: a slot of a fixed layout then has no `key`, an item of a custom page has `available` `false`. |
| `GET /api/startup/<name>` | A startup animation as the display plays it: built in (`raccoon`, `cat`, `monkey`) or your own (`custom`; 404 when none was uploaded) (`application/octet-stream`, format "DBA1": see `lib/dashcore/src/dashcore/boot_anim.h`). The Display tab shows it. |
| `PUT /api/startup/custom` | Body: your own startup animation ("DBA1", at most 2 MB), made by the Display tab. Every frame is checked, and that it is no larger than the screen; then it replaces the stored one. Answer `{ok, size, width, height, frames, frameMs}`; 400 with the reason when it cannot be played, 413 over 2 MB, 507 without room. Chosen with `"startup": {"animation": "custom"}` in `display.json`. |
| `DELETE /api/startup/custom` | Removes your own startup animation. |
| `GET /api/background` | The pictures and GIFs on the dashboard, for page backgrounds and for items of your own layout: `{max, maxBytes, free, files}`. `max` places (ids `"1"` to `"32"`), at most `maxBytes` (2 MB) each, `free` bytes left in LittleFS (what limits them: an upload must leave 64 KB); per file `id`, `size`, `width`, `height`, `frames`, `frameMs`. |
| `GET /api/background/<id>` | A page background as stored ("DBA1", `application/octet-stream`); 404 when none was uploaded there. The Display tab shows it in its previews. With `?first=1` only its first frame, as a file of one frame (`dashcore/boot_anim.h` `bootAnimFirstFrameHead`): what the small previews need, a fraction of a GIF. |
| `PUT /api/background/<id>` | Body: a picture or GIF made by the Display tab ("DBA1", at most 2 MB). Checked as the startup animation (every frame, no larger than the screen), written to a temporary file and then moved over `/bg/<id>.anim`, so a broken upload changes nothing. Recorded and automatic logs only make way for it once it is whole and good. Answer `{ok, id, size, width, height, frames, frameMs}`; 400 with the reason, 413 over 2 MB, 507 without room (the file plus 64 KB must fit beside the one it replaces). A page shows it with `"background": {"type": "picture" or "gif", "file": "<id>"}` in `display.json`, or an item `{"type": "picture", "file": "<id>"}` of its own layout; the screen loads the new file at once. |
| `DELETE /api/background/<id>` | Removes a page background, also while the screen reads it (it waits up to a second). Pages that still name it show their colour, and items nothing; the Display tab saves them without it at once. |
| `GET /api/critters/<animal>` | The sprites of a background animal (`raccoon`, `cat`, `monkey`), built into the firmware ("DBA1", 48 × 48 frames, black is see-through). The previews draw the animals with them. |
| `GET /api/maps` | What the correction maps collected: `{maps: [...]}`. Of one that is on a page now (`live`): `id`, `key` (what it measures, as `mapKey()` in `web/js/model/correction_map.js` writes it), `loaded` (what was saved has been read), `problem` (why that could not be used), `measuredUnit` and `targetUnit` (`afr`, `lambda` or empty: not known), `odd` (the last correction could not be one), and `cells`: only those with readings, each `[place, count, sum, corrected, correction]`. The place counts from the lowest point to the right, and then up; `sum` is in thousandths of the mixture, `correction` in ten-thousandths, over `corrected` readings. Of one that no page has any more: `id` and `live` `false`. |
| `DELETE /api/maps/<id>` | Starts that map again: nothing is left of what it collected. 404 when there is no such map. |
| `GET /api/layouts` | `screen` and every layout: `id`, `name`, `description`, `fits`, `slots` (`name`, `kind`, `preferred`), `settings` (`key`, `label`, `type`, `default`, `min`, `max`), `preview` rects with all slots used. |
| `POST /api/page` | `{"index": 1}`: show that page. Saved after 2 s without further changes. It is a choice by hand, also for the page that was chosen already: the page rules that apply now wait until they have been over. |
| `POST /api/nav` | `{"action": "left\|right\|up\|down\|click\|mark\|record"}`: same as the knob and the touch screen. `mark` and `record` (starts or stops) also say on the screen what happened. Left and right count from the page on the screen, also when a rule shows it. A click takes an alert off the whole screen, or else starts the highest and lowest values again. |
| `GET /api/device` | `brightness`, `rotation` (quarter turns), `touch` (the touch screen's gestures on), `hot` (`dim`: the screen dims while the display itself is at `limitC` °C or more; `dimmed`: it does now), `width`, `height`, `round`, `panel`, and `motion`: `sensor` (it answers), `levelled`, `filter` (`calm` or `quick`), `turn` (degrees). |
| `PUT /api/device` | All of it is checked before any of it is used. `{"brightness": 0-255}` (applied at once, saved after 2 s quiet) and/or `{"rotation": 0-3}` and/or `{"touch": true\|false}` (from the next touch) and/or `{"hot": {"dim": true\|false, "limitC": 50-100}}` (at once) and/or `{"motion": {"filter": "calm"\|"quick", "turn": -180-180}}` (at once; see `device.json` in [profile-schema.md](profile-schema.md)). |
| `POST /api/device/level` | Levels the motion sensor: takes what it measured in the last two seconds as standing still on level ground, and stores that. No body. Answer `{ok}`; 409 with the reason in `error` when the sensor does not answer, the car drives or moves, or what it measures is not gravity. |

## Logs

What is logged is in `display.json` (`log`, see [profile-schema.md](profile-schema.md#what-is-logged)). Everything here is as any other request: closed on another network until the page is
opened there, and with a code. None of the `POST`s takes content.

| Request | Answer |
|---|---|
| `GET /api/logs` | `ready` (the folder has been read), `off` (logs cannot work: no storage, or safe mode), `running` (values are logged now), `recording`, `full` (no room to write at all), `drive` (the drive of now; not there while nothing was logged since the start), `now` (ms since the start), `kept` and `most` (bytes that recorded and saved logs take, in whole pieces, and may take now), `all` (bytes of all logs), `next` (the log that goes first when there is no room; not there without one), `lostMs` (that writing could not keep up with), `mostLogs` (as many recorded and saved logs are kept, 50), `removed` (ids of recorded and saved logs that made way since the start, for room or as there were too many; the last 20), and `logs`, newest first: `id`, `kind` (`automatic`, `recorded`, `saved`), `drive`, `from`, `to` (ms since the start of its drive), `bytes` (about: its part of the pieces), `running`, `recording`. |
| `GET /api/logs/<id>` | The log as a file ([Log file](profile-schema.md#log-file), `application/octet-stream`), also while it goes on. 404 when there is none. |
| `DELETE /api/logs/<id>` | Removes it. One that is recorded now stops. |
| `POST /api/logs/<id>/save` | Keeps an automatic log: a new drive does not replace it any more. Of the drive of now it keeps what there is so far. Nothing is copied. |
| `POST /api/logs/start`, `/stop` | Starts and stops recording. Started before the ECU sends anything, it begins when that does. 503 when logs cannot work. |
| `POST /api/logs/mark` | Sets a mark, now. 409 when nothing is logged. |

An upload that does not fit makes logs go first, the automatic ones before those that were recorded or saved (`logs::makeRoom`).

## CAN

| Request | Body / answer |
|---|---|
| `GET /api/frames` | The last frame of every CAN ID: `{now, ids, untracked, rx, frames: [{id, ext, dlc, data: "D007…", hz, n, age}]}`, sorted by ID. `age` in ms; `untracked` counts frames of IDs beyond the 384 that are tracked. The CAN tab decodes `data` itself with `/api/signals` (`web/js/dbc/decode.js`). |
| `POST /api/frames/reset` | Clear the counters. |

The dashboard only listens on the bus; nothing in the API sends CAN frames.

## Profiles

The Profiles tab does the DBC work in the browser (parser, automatic mapping, comparing
versions) and sends the dashboard finished files. The format of the files and the commit
are in [profile-schema.md](profile-schema.md).

| Request | Body / answer |
|---|---|
| `GET /api/profiles` | `active`, `profiles` (`id`, `name`, `active`, `hasDbc`, `fileName`, `version`, `size`, `createdAt`, `updatedAt`, `bitrate`, `autoBitrate`, `problem` when its `profile.json` cannot be read), `builtins` (the profiles built into the firmware: `id`, `name`, `installed` when a profile with that id is in the list), `fsUsed` (as counted after the last change, at most a minute ago: counting stops the screen for a moment), `fsTotal`, `maxFile`, and the loaded profile (below). |
| `GET /api/profiles/file?id=…&name=…` | One file of a profile as stored (`profile.json`, `signals.json`, `mapping.json`, `source.dbc`). |
| `PUT /api/profiles/file?id=…&name=…` | Body: the file. Stored as `<name>.new` next to the current one; nothing changes yet. At most 4 MB (`profile.json` and `mapping.json`: 512 KB), and 64 KB of the storage stays free. Where there is no room, logs make way for each piece that arrives; when the upload then goes wrong, the message names them. Answer `{ok, size}`. A new id makes a new directory. |
| `POST /api/profiles/commit` | `{"id": "emu_black", "files": ["source.dbc", "signals.json", "mapping.json", "profile.json"], "activate": true}`: checks the profile as it will be and puts the uploaded files in place, all or nothing. With `activate`, or when it is the active profile, the dashboard loads it at once. Answer `{ok, created, warnings}` and the loaded profile. |
| `POST /api/profiles/active` | `{"id": "emu_black"}`: switch to that profile. |
| `POST /api/profiles/builtin` | `{"id": "haltech"}`: puts a built-in profile back in the list, as the firmware has it (staged and committed like an upload); it does not become active. 404 for an id the firmware has no profile for, 409 when a profile with that id is in the list. Answer as the commit. |
| `DELETE /api/profiles?id=…` | Delete a profile. The active one cannot be deleted. |

Answers that may load a profile include `gen`, `pg` and `loaded` (`id`, `fromSeed`,
`problem`, `warnings`): what the dashboard runs now. When the stored profile could not be loaded,
`problem` says why. Then `fromSeed` is true and the dashboard runs its built-in copy of the same
profile, or, when it has none, `id` is empty and there are no values (`/api/catalog` has none
either): never the profile of another ECU. The page then fetches `/api/catalog` again.

## System

| Request | Body / answer |
|---|---|
| `GET /api/info` | `firmware` (`version`, `built`, `web`, `idf`, `arduino`), `device` (chip, uptime, `reset`: why it last started, `powerOn`, `restart`, `crash`, `watchdog`, `brownout`, `resetPin` or `other`; `crashesInARow`, `safeMode` and, in safe mode, `safeReason` and `safeNoValues` (after more crashes: the profile and the settings are not read); `screenUnread`, only when it is so: the stored `display.json` cannot be used, the screen shows the standard pages without the user's alerts, and only `PUT /api/screen` writes over the file; `crashReport`; memory; `fsUsed`, `fsTotal` and `storage`: `ok`, `new` (it was empty and has been formatted at this start) or `error` (it [cannot be opened](#a-storage-that-cannot-be-opened))), `profile` (`loaded`, `fromSeed`, `problem`, as under [Profiles](#profiles); the page asks again when `pg` in the live message changes), `demo`, `live` (the key for the WebSocket, and for nothing else), `wifi` status. `web` is a fingerprint of the web page in this firmware (over all files in `web/`): the page asks each time it connects and remembers the first one; when it changes (new firmware, over the air or over USB), it offers to reload, because the open page is still the old version. |
| `GET /api/wifi` | `settings` (`ap`: `ssid`, `mode`, `minutes`; `sta`: `enabled`, `networks` (`ssid`, `hasPassword`); `page`: `open`, `hasPassword`; `hostname`), `status`, and `ownWifi`: whether this request came over the dashboard's own Wi-Fi. In `status.sta`: `state` (`off`, `searching`, `connecting`, `connected`, `waiting`), `ssid` (the network it is on, or tried last), `ip`, `rssi`, `problem`, `retryInS`, and `waitsForPhones`: no tries now, as a phone is on the dashboard's own Wi-Fi. Passwords are never sent back. |
| `PUT /api/wifi` | Partial settings, e.g. `{"sta": {"enabled": true, "networks": [{"ssid": "Home"}, {"ssid": "Phone", "password": "..."}]}}`: `networks` is the whole list, three at most. A password that is left out is kept; for a network that was not on the list it means an open one. The dashboard applies the change 0.4 s after the answer, stays on a network that is still on the list, and otherwise tries at once. `{"page": {"open": true, "password": "..."}}` (8 to 64 characters) opens the page on the home network or hotspot. What another network can change: [Security](#security). |
| `POST /api/wifi/logout` | Every device on another network logs in again: what they remember is of no use any more, the page's password stays. `409` while the page has no password. Only on the dashboard's own Wi-Fi. |
| `POST /api/login/challenge` | A one-time challenge for logging in, with `salt` and `rounds`, see [Security](#security). |
| `POST /api/login` | `{"challenge": "...", "proof": "..."}`: logs a device on another network in, see [Security](#security). |
| `POST /api/session` | `{"challenge": "...", "proof": "..."}`: a session for a tab of a device that has logged in, see [Security](#security). |
| `POST /api/wifi/join` | `{"ssid": "Phone"}`: to this network of the list now, also when it is on another one. When that fails, it goes on with the others. 404 when it is not on the list. |
| `POST /api/wifi/scan`, `GET /api/wifi/scan` | Start a scan; then `{running, ageS, networks: [{ssid, rssi, open}]}`. |
| `GET /api/update` | `version`, `built`, `app`, `hw`, `chipId` (what a file must match), `running`/`next` slot, `maxBytes`, `previous` (`version` of the firmware in the other slot; absent when there is none to go back to), `pendingVerify`, `uploading`, `received`, `total`, `last` (`result`: `installed` or `rolledBack`, `version`, `from`, `message`), `online` (see below) and `ownWifi`: whether this request came over the dashboard's own Wi-Fi, the only place a file is installed from. |
| `POST /api/update` | Body: the raw `firmware.bin`. Only on the dashboard's own Wi-Fi. See below. |
| `POST /api/update/check` | Look for a new release on GitHub now (needs internet). |
| `POST /api/update/install` | `{"version": "0.4.0"}`: download and install the release that the last check found. |
| `POST /api/update/previous` | `{"version": "0.8.0"}`: back to the firmware in the other slot, the one `previous` names. Answers like `POST /api/update`. |
| `DELETE /api/update/last` | Forget the last result. |
| `GET /api/crash` | The report of the last crash: `version` (of the firmware that crashed, or `unknown`) and `text`; 404 when there is none. `device.crashReport` in `/api/info` says whether there is one. The copy of the memory behind it cannot be asked for: it is erased when the report is made. |
| `DELETE /api/crash` | Delete the report. |
| `POST /api/demo` | `{"on": true}`: moving test values instead of CAN data. |
| `POST /api/restart` | Restart in 1 s. |
| `POST /api/storage/erase` | `{"erase": true}`: format a storage that cannot be opened, and restart in 1 s. Everything in it is lost; the page asks first. Only on the dashboard's own Wi-Fi. `409` when the storage works, `500` when it could not be formatted. |
| `GET /api/time` | The clock: `valid`, `now` (ms since 1970, UTC; only when valid), `source` (`none`, `rtc`, `phone`, `internet`), `setAgoS`, `zone` (e.g. `Europe/Amsterdam`), `tz` (POSIX), `rtc` (the RTC chip answers), `rtcKept` (it still had the time at start-up). |
| `POST /api/time` | `{"now": 1796912733077, "tz": "CET-1CEST,M3.5.0,M10.5.0/3", "zone": "Europe/Amsterdam"}`: the phone's clock, sent by the page each time it connects. The time is taken unless the internet set it less than a day ago, and only when it differs by more than a second; the time zone is saved. Answers like `GET`. |

### A storage that cannot be opened

While `device.storage` is `error` the dashboard runs with the standard settings, without a profile. A
change that needs the storage is refused with `503` (`dash::worksWithoutStorage` lists the ones that
do not: a restart, a firmware file, erasing the storage, the page on the screen, ...). Going back to
the previous firmware is refused too, as version 0.9.1 and older format such a storage without asking.
`GET /api/profiles` answers `500` with the reason. The dashboard's own Wi-Fi has a new password at every start (on the
screen), and it joins no other network, so the page is only open there.

## Firmware update

1. The page checks the file first (`web/js/model/firmware.js`), then asks twice: whether to
   install, and to keep the ignition on.
2. The dashboard checks while it receives (`lib/dashcore/firmware_check`):
   - ESP image header;
   - chip ESP32-S3;
   - an app image, not a bootloader or full flash image;
   - the marker `#CANDASH-FW#app=canchecked-screen;hw=esp32s3-16mb;ver=...;` that every
     dashboard firmware carries.

   A wrong file is refused before anything is switched. It writes to the other app slot,
   lets ESP-IDF verify the image, switches the boot slot and restarts after 2 s.
3. The new firmware starts in "pending verify". It confirms itself only once its web server has
   run for 8 s and its screen and CAN tasks run too (`dash::FirmwareTrial`; they run without a car
   as well). If it crashes or resets before that, the bootloader goes back to the previous slot;
   when one of the three still does not run after a minute, it goes back by itself. The Update tab
   then shows that the update was rolled back, with what did not start when that is known.
4. Settings and profiles on LittleFS are not touched. The new fields in `display.json` are
   optional, so an older firmware can still read the file after a rollback.

The firmware from before an update stays in the other slot until the next one. `previous` in
`GET /api/update` is its version, once ESP-IDF has verified the image and its marker was found; not
while the running firmware is on trial itself, and not for one that went back before.
`POST /api/update/previous` restarts into it, and it is on trial then like a new one.

## Updates from GitHub

Only when the dashboard has internet through a home network or phone hotspot (Network tab).

- The dashboard looks for the latest release of `RELEASE_REPO` (`platformio.ini`,
  `Hyla15/canchecked-screen`) 10 s after it gets internet, then every 12 h (30 min after a
  failed try), and when the user taps *Check*. It asks
  `https://api.github.com/repos/<repo>/releases/latest`; pre-releases and drafts are skipped
  by GitHub.
- A release qualifies when its tag is a version (`v0.4.0`) and it has one `firmware.bin`
  (`lib/dashcore/release_info`). It is offered when it is newer than the running firmware.
- `online` in `GET /api/update`: `repo`, `internet`, `state` (`idle`, `checking`,
  `upToDate`, `available`, `noRelease`, `downloading`, `installed`, `failed`),
  `checkedAgoS`, `message`, `latest` (`version`, `name`, `notes`, `published`, `size`,
  `sha256`, `newer`, and `problem` when the dashboard will not install it, with the reason; `notes` not
  during the download), and during the download `received` /
  `total`, `resumes` (how often it continued after a break) and `retrying` (true while it
  waits to continue).
- The install asks twice on the page, like a file. The dashboard then downloads over HTTPS
  (certificates from ESP-IDF's bundle) in a task of its own, so the screen and the web page
  keep working, and writes through the same checks as an upload. The download must match the SHA-256
  that GitHub lists for the file (`digest`). A release without one is offered but not installed: `POST
  /api/update/install` answers `409` before anything is downloaded (`dash::installProblem`). A `.bin`
  can still be uploaded by hand. Then the same restart and rollback.
- A download that breaks off (a weak Wi-Fi, a read that waits 15 s) continues where it
  stopped: after 2, 4, 8, then 15 s, and once the dashboard is back on its network, it asks
  `browser_download_url` again with `Range: bytes=<received>-` (GitHub's download server
  answers `206` with a `Content-Range`; a server that sends the whole file again is read past
  what is already written). The SHA-256 and the checks go on with the bytes that follow. Six
  requests in a row that bring nothing end the download; nothing is changed then.
- Wi-Fi modem sleep is off: the dashboard runs on the car's power, and a sleeping radio only
  hears the router at each beacon, which slows every answer and stalls a weak link.
- `.github/workflows/release.yml` builds a release for every tag `v*`: tests, firmware with
  the version from the tag (`FW_VERSION`, see `tools/embed_assets.py`), and `firmware.bin`
  as the release asset. A tag with a suffix (`v0.4.0-rc1`) becomes a pre-release.
