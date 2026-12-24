<p align="center"><img src="docs/img/banner.jpg" alt="Deskbar: good company, day and night" width="100%"></p>

<p align="center">
  <b>A small screen for your desk that looks after itself.</b><br>
  The time, your day, your music, your team, what Claude is up to. And a cat lives in it.
</p>

<p align="center">
  <a href="#build-one">Build one</a> &nbsp;·&nbsp;
  <a href="#the-control-centre">Control centre</a> &nbsp;·&nbsp;
  <a href="docs/GUIDE.md">Whole guide</a> &nbsp;·&nbsp;
  <a href="firmware/README.md">Firmware</a>
</p>

<p align="center"><img src="docs/img/deskbar.gif" alt="The bar going through its pages: home, calendar, weather, Claude at work, a goal, music" width="760"></p>

Once it's on your Wi-Fi it needs nothing else: **no computer, no phone, no app, no account.**
It fetches everything itself. The hardware is a ready-made
[Waveshare ESP32-S3-Touch-LCD-3.49](https://www.waveshare.com/esp32-s3-touch-lcd-3.49.htm);
the program is plain C and draws every pixel itself, about 24 times a second.

## What it shows

<table>
<tr>
<td width="50%" valign="top"><img src="docs/img/home.webp" alt="Home"><br><b>Home</b><br>The time, under the sky that's really outside: sun, rain, snow, day and night.</td>
<td width="50%" valign="top"><img src="docs/img/calendar.webp" alt="Calendar"><br><b>Calendar</b><br>What's next, from your Google Calendar. Ten minutes before, it comes up by itself.</td>
</tr>
<tr>
<td width="50%" valign="top"><img src="docs/img/weather.webp" alt="Weather"><br><b>Weather</b><br>Now, the next three days, and whether to take the umbrella.</td>
<td width="50%" valign="top"><img src="docs/img/working.webp" alt="Claude"><br><b>Claude</b><br>A lamp for Claude Code: amber while it works, red when it needs you, green when it's done.</td>
</tr>
<tr>
<td width="50%" valign="top"><img src="docs/img/focus.webp" alt="Focus"><br><b>Focus</b><br>A Pomodoro timer. Lay the bar on its face and it starts.</td>
<td width="50%" valign="top"><img src="docs/img/football.webp" alt="Football"><br><b>Football</b><br>Your team: crests, live score, table. Goals pop up on every page.</td>
</tr>
<tr>
<td width="50%" valign="top"><img src="docs/img/planes.webp" alt="Planes"><br><b>Planes</b><br>What's flying over you, where it's going and which way to look.</td>
<td width="50%" valign="top"><img src="docs/img/music.webp" alt="Music"><br><b>Music</b><br>What your Google Home plays, with the cover. Pause, skip, volume.</td>
</tr>
</table>

Swipe through them, or leave it alone: it changes page when something happens, and stays
where you put it otherwise. [The exact rules](docs/GUIDE.md#when-it-changes-page-by-itself)

## Somebody lives there

<table>
<tr>
<td width="50%" valign="top"><img src="docs/img/dog.webp" alt="Four pets, twenty coats"><br><b>Four pets, twenty coats</b><br>Cat, dog, fox or rabbit. They wander, nap and hunt. Tilt the bar and they slide.</td>
<td width="50%" valign="top"><img src="docs/img/seaside.webp" alt="Four places to live"><br><b>Four places to live</b><br>Hills, city, seaside or mountains.</td>
</tr>
<tr>
<td width="50%" valign="top"><img src="docs/img/goal.webp" alt="It speaks up"><br><b>It speaks up</b><br>For a goal, a meeting, or when Claude needs you.</td>
<td width="50%" valign="top"><img src="docs/img/night.webp" alt="And it sleeps"><br><b>And it sleeps</b><br>At eleven the cat curls up next to Claude's creature. Touch it and it's back.</td>
</tr>
</table>

## The control centre

![The control centre on a laptop and a phone](docs/control.png)

Open **http://deskbar.local** on any phone or computer at home. Put the pages in your order,
hide the ones you don't need, choose the pet and its landscape, set bedtime and brightness,
your team and your town, and decide what may interrupt you. The bar serves the page itself,
and a browser is only let in with a code from the bar's screen.

## Build one

There's nothing to solder. You need the board, a USB-C cable and a computer for the first
half hour.

**1. Get the tools.** [ESP-IDF 5.4](https://docs.espressif.com/projects/esp-idf/en/v5.4.5/esp32s3/get-started/index.html) is free, from the makers of the chip:

```bash
git clone -b v5.4.5 --recursive https://github.com/espressif/esp-idf.git ~/esp/esp-idf-v5.4
~/esp/esp-idf-v5.4/install.sh esp32s3
```

**2. Put Deskbar on the bar.** Plug it in, then:

```bash
git clone https://github.com/sakshamgurbhele/ESP32-Deskbar.git
cd ESP32-Deskbar/firmware
. ~/esp/esp-idf-v5.4/export.sh
idf.py build flash
```

**3. Give it your Wi-Fi.** Scan the code on the bar with your phone, then pick your network,
your town and your team. A minute later every page is filled.

> [!TIP]
> Want to be able to go back? [Save Waveshare's own software first](firmware/README.md#going-back-to-waveshares-firmware).

## More

| | |
|---|---|
| [The whole guide](docs/GUIDE.md) | every page, rule, button and setting; your Google Calendar; the Claude light |
| [The firmware](firmware/README.md) | how it works, tests, the USB tool, hardware notes, a pretend bar to try without the real one |
| [Where the data comes from](docs/GUIDE.md#where-the-data-comes-from) | Open-Meteo, ESPN, adsb.fi, Google: asked directly, without accounts |

<details>
<summary>What are the other folders?</summary>

`run.py`, `server/`, `web/`, `hooks/`, `scripts/`, `tests/` and `docs/PROTOCOL.md` are the
first version, where a Mac did the work. The bar doesn't use any of it any more.
</details>

## Licence

MIT, see [LICENSE](LICENSE). These parts come from others and keep their own: the Montserrat
font (SIL Open Font License 1.1, [OFL.txt](firmware/main/fonts/OFL.txt)), `stb_truetype.h` by
Sean Barrett (public domain or MIT), and `qrcodegen` by Project Nayuki (MIT). The display and
touch setup follows Waveshare's example for this board.

A hobby project, not connected with Anthropic, Google, Waveshare, ESPN or any football club.
Everything in the pictures is made up.
