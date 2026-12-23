# Deskbar protocol (for the bar's firmware)

The bar does not talk to ESPN, adsb.fi, Google or the Google Home itself. It
polls **one** endpoint on the Mac and sends taps back. That keeps the firmware
small: one HTTP client, one JSON parser, no TLS to five different hosts, and no
Cast protocol on the ESP32.

```
 Waveshare 3.49 bar  ──GET /api/state every 2–5 s──▶  Deskbar on the Mac  ──▶ ESPN, adsb.fi, adsbdb,
   (Muse firmware    ◀────── JSON (~4–8 KB) ───────                        Open-Meteo, Google Calendar
    + Deskbar screens)──POST /api/timer, /api/pet,──▶                    ──▶ Google Home (Cast, port 8009)
                        /api/speaker                                     ◀── Claude Code hooks
```

## Connecting

* Start the server with `python3 run.py --lan`. It prints
  `http://<mac-ip>:8787/?token=<token>` and advertises itself with Bonjour as
  `_deskbar._tcp` (via `dns-sd`), with TXT `v=1 ip=<mac-ip>`.
* The bar sends the token on every request: header `X-Deskbar-Token: <token>`.
  Requests from other machines without it get `401`.
* Send `Host: <mac-ip>:8787` (any HTTP client does this). Other host names get
  `421`, which blocks DNS-rebinding attacks from web pages.
* POST bodies must be JSON with `Content-Type: application/json`, at most 64 KB.

### Finding the Mac and pairing (no token typed anywhere)

1. **Find.** The bar queries mDNS for `_deskbar._tcp` and uses the TXT `ip`
   (or the A record) and the SRV port.
2. **Pair**, when the bar has no token:
   `POST /api/pair {"name": "Deskbar bar"}` (no token needed) returns
   `{"id": "<secret>", "code": "4821", "expires_in": 300}`. The bar shows the
   code. Settings on the Mac lists it (`GET /api/pair/pending`, token or
   localhost only) next to **Allow**, which sends
   `POST /api/pair/decide {"code": "4821", "allow": true}` (token or localhost
   only). The simulator also pops up an alert of kind `pair`.
3. **Collect.** The bar polls `GET /api/pair?id=<secret>` every 2 s:
   `{"state": "pending", ...}`, then `{"state": "approved", "token": "..."}`
   exactly once (later polls get `404`), or `{"state": "denied"}`.
   Requests expire after 5 minutes; at most 3 wait at once and new ones are
   limited to one every 3 s (`429`).
4. **Check before sending the token.** Before sending its saved token to an
   address it found by itself, the bar asks `GET /api/hello?nonce=<32 hex>`
   and checks `proof == HMAC-SHA256(token, "deskbar-hello|<nonce>|<host>")`
   (hex), where `<host>` is the address it connected to, lower case, without
   the port. A server that doesn't know the token can't answer, so a
   look-alike on the network never sees it; the bar pairs again instead.
5. A `401` on `/api/state` means the token changed: the bar forgets it and
   pairs again.

### What the bar says about itself

Every `/api/state` poll from the bar carries one header:

```
X-Deskbar-Bar: fw=8c257ddffae5c6a6;v=1.1;bat=4.05;rssi=-55;up=3600;ota=updated;bad=6623921df51ffb6a
```

`fw` is the build id (first 16 hex digits of the ELF SHA-256 in the image's
app description), `v` the version, `bat` battery volts, `rssi` Wi-Fi signal in
dBm, `up` seconds since start, `ota` how the last update went
(`updated`, `rolled_back`, `bad_download`, `bad_image`, `not_deskbar`,
`download`, `flash`, `too_big`, `no_memory`) and `bad` a build that failed on
this bar. The server checks each field and ignores anything else.
`GET /api/bars` (token or localhost) lists the bars seen in the last day with
battery percent and a Wi-Fi word, plus the newest build and any pending
install. Settings shows it under **Your bar**.

### Updating over Wi-Fi

1. `idf.py build` leaves `firmware/build/deskbar.bin`. The server reads its id
   and version from the image itself and only offers Deskbar builds.
2. **Install on the bar** in Settings sends `POST /api/firmware {"action": "install"}`
   (`"cancel"` takes it back; it also gives up after 30 minutes).
3. The next poll from a bar on another build (and not one it failed) gets
   `"firmware": {"install": id, "version", "size", "sha256"}` in its state.
   Otherwise `"firmware"` is `null`.
4. The bar downloads `GET /api/firmware.bin?id=<id>` (token; `409` if that
   build has been replaced) into its spare app slot, checks the size, the
   SHA-256, the image itself and that it's a Deskbar build, then restarts
   into it.
5. The new build has to complete one good `/api/state` poll. If it restarts
   before that, the bootloader goes back to the previous build and the bar
   reports `ota=rolled_back` with `bad=<id>`.

The bar keeps Wi-Fi, address and token in NVS (namespace `deskbar`). Instead
of Bonjour you can type the link on the bar's setup page; a link with
`?token=` skips pairing.

## GET /api/state

Poll every **2 s** while a screen with live data is visible (music, focus,
football during a match), **5 s** otherwise. Pass `?since=<last alert id>` so
only new alerts come back.

Every feed has the same envelope:

```json
"planes": { "data": { ... } | null, "error": "can't reach opendata.adsb.fi" | null, "updated": "2026-12-22T20:18:33Z" }
```

`data` keeps its last good value when a refresh fails; `error` says why.
Draw stale data rather than a blank screen.

### Top level

| key | type | notes |
|---|---|---|
| `v` | int | protocol version, `1` |
| `epoch` | int | server time (Unix seconds). Use it to set the RTC (PCF85063) and to run countdowns between polls |
| `tz_offset_s` | int | the configured time zone's offset from UTC right now, in seconds (0 in a Dublin winter, 3600 in summer). Local time = `epoch + tz_offset_s` |
| `pairing` | object[] | bars waiting for Allow: `{code, name, ip, age_s}` (never the secret id) |
| `firmware` | object or null | an update for this bar, see "Updating over Wi-Fi" |
| `config.screens` | string[] | screen order: `home muse claude football music pet focus planes calendar` |
| `config.timezone` | string | e.g. `Europe/Dublin` |
| `config.music.mic` | bool | the Music screen's visualiser may use the bar's microphones (Settings → Speaker). Off when missing |
| `alerts` | Alert[] | new pop-ups since `since` |

### Alert

```json
{ "id": 7, "kind": "goal", "title": "GOAL! Barcelona", "body": "BAR 2-1 RMA · R. Lewandowski 67'",
  "screen": "football", "at": 1797970429, "ttl": 25 }
```

`kind` is one of `goal`, `goal_against`, `claude_needs_you`, `claude_done`,
`focus`, `meeting`, `test`. Show it as a banner, jump to `screen`, hide it after
`ttl` seconds or on tap. Ignore alerts with `epoch - at > ttl`.
Suggested buzz: none (the speaker header is free for Muse), but flash the
backlight twice for `goal` and `claude_needs_you`.

### claude

```json
{ "state": "working", "since": 1797971013, "project": "deskbar", "tool": "Bash",
  "message": null, "sessions": 1, "working": 1, "waiting": 0, "finished_today": 3 }
```

`state`: `idle` (grey), `working` (amber, slow breathing), `needs_you` (red,
blinking), `done` (green, fades to idle after 10 minutes).

### timer (focus)

```json
{ "phase": "work", "running": true, "paused": false, "left_s": 1497, "length_s": 1500,
  "ends_at": 1797972510, "done_today": 2, "minutes_today": 50 }
```

While `running`, count down locally as `ends_at - now` so the display ticks
every second without polling every second.

### pet

```json
{ "kind": "cat", "name": "Mochi", "mood": "happy", "fullness": 82, "happiness": 76, "energy": 64, "age_days": 3 }
```

`mood`: `happy ok sad hungry tired sleep love eat play celebrate proud full yawn`.
The sprites are 16×16 character maps in `web/pet.js` (`Sprites.MAPS`,
`FACE`, `COLORS`). Copy them into the firmware as `const char*` arrays and draw
each cell as an 8×8 or 9×9 block. The face (eyes and mouth per mood) is drawn
on top at the positions in `FACE`.

### football

```json
{
  "team": { "id": "83", "name": "Barcelona", "league": "esp.1" },
  "match": Match | null,      // your team's match today or now
  "next": Match | null,       // next fixture when nothing is on today
  "last": Match | null,       // last result
  "today": Match[],           // other matches live/today in your leagues (max 8)
  "upcoming": Match[],        // when today is empty
  "live": true,
  "table": Table | null       // your team's league table, 5 rows around it
}
```

Table (ESPN standings, refreshed every 30 minutes on a day your team plays,
every 3 hours otherwise; the last one is kept if ESPN fails):

```json
{ "league": "LaLiga", "name": "2026-27 Spanish LALIGA", "size": 20, "rank": 1,
  "rows": [ { "rank": 1, "id": "83", "abbr": "BAR", "name": "Barcelona", "played": 18, "points": 51, "gd": 53, "mine": true },
            … 4 more, your team in the middle unless it's near the top or bottom … ] }
```

The `upcoming` and `today` lists can come from your other leagues (Settings
keeps `football.leagues`, by default the Premier League, LaLiga, the Champions
League and the League of Ireland), so label them with `league_name`.

Match:

```json
{ "id": "401882913", "league": "esp.1", "league_name": "LaLiga", "start": "2027-01-02T20:00:00Z",
  "state": "in", "detail": "67'", "clock": "67'",
  "home": { "id": "83", "name": "Barcelona", "abbr": "BAR", "color": "#a50044", "logo": "https://…png", "score": 2, "winner": null },
  "away": { … },
  "goals": [ { "team_id": "83", "minute": "12'", "player": "R. Lewandowski", "own_goal": false, "penalty": false } ] }
```

`state`: `pre`, `in` (live), `post`. Draw the team colour as a bar beside the
name rather than downloading logos (500 px PNGs).

### music (`speaker`)

```json
{ "online": true, "found": true, "name": "Kitchen speaker", "model": "Google Home Mini",
  "app": "Spotify", "state": "PLAYING", "title": "Haule Haule Chalo Mere Sajna", "artist": "Asha Bhosle",
  "album": "Sawan Ki Ghata", "image": "https://i.scdn.co/image/…(640 px)", "image_small": "https://i.scdn.co/image/…(64 px)",
  "position": 52.9, "duration": 261, "volume": 0.3, "muted": false, "can_skip": true,
  "chimes": { "enabled": true, "only_when_idle": true } }
```

Use `image_small` on the bar: Spotify's 64 px JPEG decodes quickly with
`esp_jpeg`, and you can scale it ×2 for a 128 px cover. `position` is as of the
poll, so add elapsed time while `state` is `PLAYING`. With Bluetooth playback
`app` is `"Bluetooth Audio"` and `title` is null.

### planes

```json
{ "radius_nm": 15, "count": 4, "on_ground": 4,
  "nearest": { "callsign": "RYR6YT", "airline": "Ryanair", "type": "B38M", "type_name": "737 MAX 8",
               "alt_ft": 11175, "on_ground": false, "speed_kt": 394, "track": 275, "climb_fpm": 2100,
               "dist_nm": 1.6, "bearing": 268, "from_dir": "W",
               "route": { "flight": "FR6YT", "airline": "Ryanair", "from": "DUB", "from_city": "Dublin", "to": "MLA", "to_city": "Valletta" } | null },
  "list": [ …same shape, nearest first, max 6… ],
  "source": "adsb.fi", "source_url": "https://adsb.fi" }
```

`bearing` is the direction from your desk to the plane. If you know which way
the desk faces, subtract that heading and draw an arrow that points out of the window.
`route` is dropped when it doesn't fit where the plane is, because route
databases go stale. Then, or when the callsign isn't known at all, a low plane
near an airport gets a worked-out route instead:
`{"from": "DUB", "from_city": "Dublin", "to": null, "guess": "leaving", …}` or
`{"from": null, "to": "DUB", "to_city": "Dublin", "guess": "landing", …}`
(climbing means leaving, descending means landing; a level plane under
3,500 ft within 8 nm goes by whether it points at the airport). The server
learns where nearby airports are from the endpoints of routes it has looked
up, so this works wherever the location is. Only the nearest three planes get
a route. Credit `source` on screen (adsb.fi asks for it).

### weather

```json
{ "temp": 7, "feels": 4, "label": "Cloudy", "icon": "cloud", "is_day": false, "wind_kmh": 9,
  "high": 9, "low": 4, "sunrise": "08:38", "sunset": "16:08", "rain_next_3h": 63,
  "hours": [ { "time": "21:00", "temp": 7, "rain_pct": 63, "icon": "cloud" } ],
  "days": [ { "day": "Wed", "date": "2026-12-23", "label": "Cloudy", "icon": "cloud",
              "high": 13, "low": 9, "rain_pct": 6 } ] }
```

`icon`: `clear partly cloud fog drizzle rain showers snow storm`. `high`/`low` are
today's; `days` is the next three days (tomorrow first), any number may be
`null`. Home shows them under today's weather, with the chance of rain instead
of the word when it's 40% or more.

### calendar

```json
{ "configured": true,
  "events": [ { "title": "Team sync", "location": "Online", "start": "2027-01-04T10:00:00Z",
                "end": "2027-01-04T10:30:00Z", "all_day": false, "free": false, "in_min": 25, "now": false } ] }
```

## Writes

| endpoint | body | returns |
|---|---|---|
| `POST /api/timer` | `{"action":"toggle"}`, also `start` (`minutes` optional), `pause`, `resume`, `skip`, `reset` | timer |
| `POST /api/pet` | `{"action":"feed"}`, also `pet`, `play` | pet |
| `POST /api/speaker` | `{"action":"toggle"}`, also `play`, `pause`, `next`, `prev`, `volume_up`, `volume_down`, `mute`, `unmute`; `{"action":"volume","value":0.4}`; `{"action":"chime","sound":"test"}` | speaker status (`502` with `error` if the speaker can't be reached) |
| `POST /api/alert` | `{"kind":"test","title":"Hi"}` | the alert |
| `POST /api/refresh` | `{"feed":"football"}` | `{ok:true}` |

## Controls on the bar (firmware in `firmware/`)

* **Swipe left/right**: change screen. On-screen buttons on Pet, Focus and
  Music send the POSTs above.
* **BOOT, short press**: next screen (or wake the screen). **Held 3 s**: reopen
  the Wi-Fi setup hotspot.
* **PWR, short press**: screen on/off. **Held 2 s**: power off on battery (on
  USB the board stays on and the bar says so).
* **Tilt (QMI8658)**: face down starts focus, picking it up pauses it (see the
  last section).
* The music visualiser is drawn from the playing state, not from the
  microphones (yet).
* The backlight dims to 50/255 from 23:00 to 07:00 local time.
* The battery icon in the top strip uses the same volts-to-percent curve as
  the server.
* The clock chip (PCF85063) is set from `epoch` when it's more than 2 s off
  (checked hourly), and the time zone offset is saved, so after a restart
  without the Mac the bar still shows the time. It only trusts a time it set
  itself (marked in the chip's RAM byte); the factory firmware leaves 1 Jan 2025.

## Memory budget on the ESP32-S3 (8 MB PSRAM, 512 KB SRAM)

* State JSON: 4–8 KB, parsed with cJSON into PSRAM every poll.
* Album art: one 64 px JPEG (~3 KB), decoded into a 128×128 RGB565 buffer (32 KB).
* Pet sprites: 16×16 char maps, under 2 KB for all kinds.
* Muse keeps its own buffers. Its test build uses about 2.1 MB of the 4 MB app
  slot, which leaves plenty of room for these screens.

## Settings (for the settings page, not the bar)

* `GET /api/settings` returns what can be changed. Calendar links are never
  included: each appears as `{"index": n, "label": "Google Calendar · som…@gmail.com"}`.
* `POST /api/settings` takes any subset of `football`, `pet`, `location`
  (with optional `timezone`), `screens`, `calendar` (`calendars`: a list of
  `{"index": n}` to keep or `{"url": "https://…"}` to add; `holidays`;
  `alert_minutes`), `speaker`, `focus`, `planes`, `weather`, `spotify`
  (`enabled`), `music` (`mic`). Anything else is
  refused with 400. Changes are checked, saved to `config.local.json` (mode 600)
  and applied without a restart; the bar sees them in `config` on its next poll.
* `GET /api/search/teams?q=` and `GET /api/search/places?q=` back the two
  search boxes (at least 2 characters).

## Music

`music` in `/api/state` is the one thing the Music screen draws: whichever of
the Google Home and Spotify on the Mac is playing (the speaker wins while it
plays). `source` is `"speaker"`, `"spotify"` or `null`; `where` is a label like
`"Kitchen speaker"` or `"Spotify on this Mac"`. Send the buttons to
`POST /api/music {"action": "toggle|next|prev|volume_up|volume_down"}` and the
server routes them to the right place.

## Flip to focus (QMI8658)

The firmware reads the accelerometer every 100 ms (±4 g, 125 Hz). When the
screen side's axis reads below -0.8 g for 1.5 s, it sends
`POST /api/timer {"action": "face_down"}` (only if `config.focus.flip` is on),
turns the backlight off and polls every 10 s. When it reads above -0.4 g for
0.8 s, it sends `{"action": "face_up"}` and turns the backlight back on. The
server decides what that means: face down starts (or resumes) focus; picking
it up pauses it, or cancels it if it was within 15 s of starting.
`timer.face_down` and `timer.flip` show the state.
