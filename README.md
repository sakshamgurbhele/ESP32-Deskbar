# Deskbar

A small desk display that looks after itself: the Waveshare
ESP32-S3-Touch-LCD-3.49 (640 × 172, lying on its side) with its own firmware.
Once it's on your Wi-Fi it needs nothing else. No Mac, no phone, no account.
(The [Claude light](#the-claude-light) is an extra: it comes on when you use
Claude Code on a laptop on the same Wi-Fi.)

![The screens](docs/screens.png)

## Set it up (once)

A new bar needs this firmware first: see [firmware/README.md](firmware/README.md).

1. The bar shows **Set me up** with a QR code. Scan it with your phone's camera
   to join the bar's own hotspot (`Deskbar-setup`; the password is on the bar).
2. A page opens (or go to `192.168.4.1`). Pick your home Wi-Fi, type its
   password, check your town and team, and press **Save and start**.
3. The bar restarts and fills itself in within about a minute.

For another Wi-Fi later, **hold a finger on the screen** for a second and choose
**Wi-Fi**. Everything else is in the [control centre](#the-control-centre).

To see your own events the bar needs your Google Calendar's **Secret address in
iCal format** (Google Calendar on a computer → Settings → your calendar →
Integrate calendar; it ends in `basic.ics`). Paste it on that page or in the control
centre (Pages → Calendar), or, with the bar plugged into a Mac, copy it and run `sh firmware/tools/calendar.sh`. It works
like a password: it's kept on the bar and only ever sent to Google.

## The control centre

Any phone, tablet or computer on the same Wi-Fi can open it. Hold a finger on the bar,
choose **Control centre** and scan the code. Or go to **http://deskbar.local**, press
**Show the code on the bar** and type the six numbers you see there. Each browser only
has to do that once. The bar serves the page itself: there is no app, no account, and
nothing leaves your Wi-Fi.

![The control centre](docs/control.png)

*A pretend bar with made-up data, as everywhere in these pictures.*

| | |
|---|---|
| **Now** | a live copy of the screen that you can touch, a button for every page, the music and the focus timer |
| **Pages** | drag them into your order and switch off the ones you never look at (Home always stays). Each has its own settings here: town, °C or °F, 12 or 24 hours, km or miles, calendar, team, speaker, the three focus lengths, how far to look for planes, the picture of the sound |
| **Pet** | a cat, dog, fox or rabbit, in twenty coats altogether; its name; and where it lives: hills, city, seaside or mountains |
| **Night** | when the bar goes to sleep and wakes up, what it shows in between (the two of them asleep, a dark screen, or it just stays awake), and how bright it is by day, at night and asleep |
| **Rules** | what may change the page by itself and for how long, and which pop-ups you want |
| **Bar** | battery, Wi-Fi and speed; restart; turn the picture over; keep a copy of your settings or bring one back; which browsers may change things |

Changes show on the bar at once and stay when it's switched off.

## What it shows

Swipe left for the next page, right for the one before. They come in this order, unless
you chose another one in the control centre, and after the last one it's Home again:

| | |
|---|---|
| **Home** | the time over a little landscape with today's real sky: sunrise, sunset, clouds, rain, snow. A cat lives there (or a dog, a fox or a rabbit). It wanders, sits, washes, hunts and sleeps at night. Touch it and it purrs; touch anywhere else and it comes to look. Tilt the bar and it walks downhill; tilt it a lot and it slides, claws out. Knock on the desk and it wakes up from its nap. What's next (events, the match, a holiday) shows under the clock |
| **Calendar** | your next events, and the public holidays of your country (it knows about 20) |
| **Weather** | now, the next three days, sunrise and sunset, chance of rain |
| **Claude** | Claude's little creature lives here: it walks about, naps, dances to your music and chases sparks. Touch it and it hops. It loves to slide when you tilt the bar. While you use Claude Code it sits down at its laptop and the lamp shows how it's going |
| **Focus** | the Pomodoro timer: 15, 25 or 50 minutes (or your own three), then a break. The cat walks along the progress line |
| **Football** | club crests, your team's next or current match in any competition, the last result and the league table. Goals pop up on every screen |
| **Planes** | what's flying near you, where it's going and where to look |
| **Music** | bars, a wave or lights that move with the sound in the room (from the bar's own microphones, never stored or sent). When the Google Home is playing: the album cover, song, progress (tap to jump), pause, skip, and a volume slider you can drag; tap the little speaker to mute. Over Bluetooth the Google Home isn't told the song or cover, so cast to it instead to see them |

## When it changes page by itself

| When | What the bar does |
|---|---|
| an event starts in 10 minutes | Calendar for 10 seconds, then Home |
| your match kicks off | Football |
| a song starts or changes | Music |
| the same while Claude is working | Music for 10 seconds, then Claude, whatever page you had picked |
| Claude starts working after a song has brought up Music | Claude |
| you send Claude Code a message, or open it after a break | Claude |
| you swipe to a page | stays there until one of these happens |
| you put it on Home yourself | songs don't move it, unless Claude is working |
| 20 minutes with nothing going on (no touch, music, Claude, match or timer), on a page you didn't pick | Home |
| 23:00 to 07:00 | the sleep screen: the cat and Claude's creature asleep under the moon, with a small dim clock |
| you touch it or take it in your hands at night, or it's 07:00 | Home |

Each of these can be switched off in the control centre, and the times are yours to change.

If you're in the middle of something (Claude works, your match is on, the focus
timer runs on its page), Calendar only shows for 10 seconds and then it goes back
there. So does Music during your match, unless Claude is working: then every new
song ends on Claude's page. The focus page isn't interrupted by songs or Claude
at all while the timer runs. The sleep screen waits until nobody has touched the
bar for a minute and the music, the match, the timer or you and Claude are done;
when Claude works on alone at night, the bar sleeps.

## Buttons

You don't need them: hold a finger on the screen for a small menu (control centre,
Wi-Fi, turn it over). They're on the back, next to a third one, RESET, which only restarts
the bar.

| | |
|---|---|
| BOOT, press | next screen, or wake the screen |
| BOOT, hold 3 s | Wi-Fi setup (or use the menu; **Go back** on the screen leaves it without changing anything) |
| PWR, press | screen off or on |
| PWR, hold 2 s | switch off (on battery) |
| BOOT and PWR together | turn the picture the other way up (remembered) |
| lay it face down | starts focus; picking it up pauses it |
| tilt it | the cat (Home) and Claude's creature (Claude) walk or slide to the low end; at work it holds on to its laptop. If the bar stands a bit crooked, it learns that in a few seconds |
| shake it | they get dizzy for a moment |
| knock on the desk | wakes them when they nap or just sit about, and gets them going. Busy, they don't care. On the sleep screen the cat only lifts its head for a moment |

During the night hours the screen is dimmer; touching or tilting it brightens it for a while.

## The Claude light

Works with Claude Code (the Code tab of the Claude app, or the terminal), not with
ordinary Claude chats. Laptop and bar only have to be on the same Wi-Fi.

| the lamp | |
|---|---|
| amber, breathing | Claude is working, on what, and for how long |
| red, blinking | it needs you: a question or a permission. On other pages this pops up |
| green | done |
| red | something went wrong, or a limit is reached (then it says when it's back) |

In the corner: how much is left of your 5-hour limit and until when it has to last,
and how much of this week's. (The Claude app counts the other way: 64% used there
is 36% left here.) They come from Claude Code itself each time they change. While
Claude works, a thin, faint line in the lamp's colour shows at the bottom of the other pages.

Set it up once, with the bar on the USB cable. For now this needs a Mac with ESP-IDF
on it (see [firmware/README.md](firmware/README.md)):

```bash
/usr/bin/python3 firmware/tools/claude_light.py install
```

It adds hooks and a small add-on (`firmware/tools/deskbar-limits`) to
`~/.claude/settings.json`, and keeps the file as it was in
`~/.claude/settings.json.before-deskbar`. To check it, or to take it all out again:

```bash
/usr/bin/python3 firmware/tools/claude_light.py status
```

```bash
/usr/bin/python3 firmware/tools/claude_light.py remove
```

What it sends, scrambled with a key only the two of them have, and only to the bar:
that Claude works, waits or is done, what kind of tool it uses, the name of the
project's folder, and the two limits. Never what you or Claude write. To tell you
from a job that runs by itself, it looks whether the laptop was touched in the last
five minutes; that stays on the laptop.

## Where the data comes from

The bar asks these services itself, over checked HTTPS connections. All are
free and need no account:

* Weather and town search: [Open-Meteo](https://open-meteo.com)
* Football: ESPN's public scores, fixtures, tables and club crests
* Planes: [adsb.fi](https://adsb.fi) open data (personal, non-commercial use),
  adsb.lol if it's down; routes from adsbdb.com
* Holidays and your calendar: Google Calendar
* Music: the Google Home itself, over your own Wi-Fi (Google Cast); covers from
  wherever the music app keeps them (Spotify, YouTube Music, ...)
* Time: pool.ntp.org

If a service is down the bar keeps showing what it last knew and tries again,
waiting longer each time.

## For tinkering

Everything about building, flashing, tests and the USB tool is in
[firmware/README.md](firmware/README.md).

The other folders (`run.py`, `server/`, `web/`, `hooks/`, `scripts/`, `tests/`,
`docs/PROTOCOL.md`) are the first version, where a Mac did the work. The bar
doesn't use any of it any more.

## Licence

MIT, see [LICENSE](LICENSE). These parts come from others and keep their own:

* The Montserrat font: SIL Open Font License 1.1, see
  [firmware/main/fonts/OFL.txt](firmware/main/fonts/OFL.txt)
* `stb_truetype.h` by Sean Barrett: public domain or MIT
* `qrcodegen.c` and `.h` by Project Nayuki: MIT

The display and touch setup follows Waveshare's example for this board.
