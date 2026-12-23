# Deskbar firmware

For the Waveshare **ESP32-S3-Touch-LCD-3.49** (AXS15231B panel, 16 MB flash,
8 MB PSRAM), in C with ESP-IDF 5.4. It draws its own screens (no LVGL) and
fetches its own data.

## Build and flash

ESP-IDF 5.4 lives in `~/esp/esp-idf-v5.4`, its tools in `~/.espressif`.

```bash
cd firmware && . ~/esp/esp-idf-v5.4/export.sh && idf.py build
```

```bash
cd firmware && . ~/esp/esp-idf-v5.4/export.sh && idf.py -p /dev/cu.usbmodem101 flash
```

Flashing keeps the saved Wi-Fi and settings (the `nvs` partition). To wipe them:

```bash
cd firmware && . ~/esp/esp-idf-v5.4/export.sh && esptool.py -p /dev/cu.usbmodem101 erase_region 0x9000 0x6000
```

There are two app slots. `tools/bar.py ota` writes the one not running; if the
new build doesn't stay up for 30 seconds, the bootloader goes back to the old one.

### Going back to Waveshare's firmware

Before the first flash, copy everything that's on a new bar to your computer.
The copy isn't in this repository, because it's Waveshare's software:

```bash
cd firmware && . ~/esp/esp-idf-v5.4/export.sh && mkdir -p backup && esptool.py --chip esp32s3 -p /dev/cu.usbmodem101 read_flash 0 0x1000000 backup/waveshare-factory-16MB.bin
```

To put it back:

```bash
cd firmware && . ~/esp/esp-idf-v5.4/export.sh && esptool.py --chip esp32s3 -p /dev/cu.usbmodem101 write_flash 0 backup/waveshare-factory-16MB.bin
```

If the bar doesn't answer, hold BOOT while you plug it in and try again.

## How it works

| task | core | |
|---|---|---|
| `ui` | 1 | reads the touch panel, moves everything on, draws a 640 × 172 picture |
| `send` | 0 | turns and dithers the finished picture and sends it to the panel, while the next is drawn (about 24 a second) |
| `sched` | 0 | downloads one thing at a time and hands the result to the screens |
| `cast` | 0 | one open connection to the Google Home |
| `mic` | 0 | sound to 14 bars, only while the Music screen shows |
| `claude` | 0 | waits for the laptop's small messages (UDP port 8788) |
| `main` | 0 | buttons, motion sensor (50 times a second), backlight, battery |

How often things are fetched: weather and calendar every 10 minutes, fixtures
and results every 30, the scoreboard every 10 (every 30 seconds around and
during your match), the table every 3 hours, planes every 3 minutes (every 20
seconds while you look at them), holidays daily, each club crest once after a
restart, and an album cover when the song changes. After a failure it waits 15 s,
then twice as long each time up to 16 minutes.

The Google Home uses a certificate it made itself, as all Cast speakers do, so
that one local connection can't be checked. Every internet connection is.

```
main/main.c        start-up, tasks, buttons, face down, dimming
main/screens.c     the eight screens, sleep screen, setup screen, pop-ups, swiping
main/rules.c       when the bar changes page by itself, and when it sleeps
main/cat.c         the cat: poses, moods, wandering
main/critter.c     Claude's creature, the same
main/tilt.c        feels tilting, shaking, hands and knocks on the desk; what a slope does to somebody standing on the bar
main/claude.c      what Claude Code is doing, from its messages; their format and key check
main/claude_net.c  receiving and answering those messages
main/gfx.c         shapes and text (stb_truetype + Montserrat) into a picture
main/board.c       panel, touch, backlight, motion sensor, clock chip, battery, power latch
main/sched.c       what to fetch and when, goal and event pop-ups
main/feeds.c       weather, football and plane answers into model.h
main/ical.c, tz.c  calendars with repeats and exceptions; time zones and clock changes
main/fetch.c       HTTPS downloads
main/picture.c     album covers and club crests: PNG and JPEG to small pictures
main/cast.c        Google Home: what's playing, pause, skip, volume
main/net.c         Wi-Fi, setup hotspot and page
main/settings.c    what's saved on the bar
main/focus.c       the focus timer
main/mic.c, spectrum.c   microphones and the visualiser's bars
main/orient.c      which way up it is
main/console.c     USB commands used by tools/bar.py
main/ota.c         writing a build into the spare slot
main/qrcodegen.c   QR codes (Project Nayuki, MIT)
```

## Talking to it over USB

```bash
~/.espressif/python_env/idf5.4_py3.12_env/bin/python -I tools/bar.py shot bar.png
```

Run it without arguments for the full list: screenshots, changing screen, the
log, one test download, drawing speed, free memory, microphones. `preview 1`
shows the normal screens before Wi-Fi is set up, and `feed weather file.json`
treats a saved download as if the bar had just fetched it. `touch X Y MS` puts a
pretend finger on the screen. `pages` lists the last page changes and what made
them, `starts` when and why the bar last restarted. `tilt` says how it's being
held; `tilt -0.4 5`, `shake` and `knock` pretend. It never prints the Wi-Fi name,
passwords, the calendar link or the laptop's key.

## Tests

```bash
cd firmware && sh tests/run.sh
```

Build the firmware once before: that fetches the JPEG decoder the tests use too.
Runs on the Mac with AddressSanitizer and UndefinedBehaviorSanitizer: text,
parsers with broken answers, the focus timer, swipes and taps on every screen,
the scheduler through a simulated 30 hours (a match with goals, an outage, a
rate limit), pictures (including 20,000 damaged ones), the Google Home code
against a pretend speaker, the page rules over days and nights, tilting, shaking
and knocking (with `desk.txt`, two minutes recorded on the real desk: hands,
knocks, typing), and the laptop's script against a pretend bar. The add-on that
tells the limits has its own test: `claude plugin test firmware/tools/deskbar-limits`.

`tests/draw.sh OUT_FOLDER DOWNLOADS_FOLDER` draws every screen on the Mac with
the bar's own code.

To tune the visualiser, record real sound with `bar.py micraw room.raw 4` and
replay it:

```bash
cc -O1 -Imain tests/spectrum_replay.c main/spectrum.c -lm -o build-host/replay && build-host/replay room.raw 6
```

## Hardware notes

* Panel: AXS15231B on SPI3 in QSPI mode (CS 9, CLK 10, D0-D3 11-14, reset 21),
  172 × 640 standing up, sent in strips of 32 rows. Backlight on GPIO 8 (PWM, inverted).
* Touch: I2C at 0x3B on SDA 17 / SCL 18.
* Second I2C bus (SDA 47 / SCL 48): QMI8658 motion sensor (0x6B), TCA9554 IO
  expander (0x20, pin 6 keeps the power on when on battery), PCF85063 clock (0x51, UTC).
* Buttons: BOOT on GPIO 0, PWR on GPIO 16, both active low.
* Battery: ADC1 channel 3 through a 1:3 divider.
* Microphones: ES7210 at 0x40 on the second bus; I2S MCLK 7, BCLK 15, WS 46,
  data in 6; 16 kHz stereo, 30 dB gain. The speaker codec (ES8311) isn't used.
* If drawing stops for 10 s the bar restarts.
