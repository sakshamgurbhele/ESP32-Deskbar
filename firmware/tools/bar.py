#!/usr/bin/env python3
"""Talk to the bar over its USB cable (the firmware's debug console).

    bar.py shot [out.png]      screenshot of what the bar is showing
    bar.py next | prev         change screen
    bar.py go N                0 home, 1 calendar, 2 weather, 3 claude, 4 focus, 5 football, 6 planes, 7 music
    bar.py preview 1 | 0       show the normal screens although Wi-Fi isn't set up yet
    bar.py cat N               0 walk, 1 run, 2 sit, 3 wash, 4 sleep, 5 purr, 6 stretch, 7 hunt, 8 pounce
    bar.py clock               set the bar's clock to this Mac's time
    bar.py feed KIND FILE      treat a saved download as if the bar had just fetched it
                               (place team weather fixtures results board table holidays calendar planes)
    bar.py net                 Wi-Fi state and when each thing was last fetched
    bar.py fetch URL           one secure download by the bar itself
    bar.py speed | heap | stacks | accel   drawing time, free memory, motion sensor
    bar.py starts              how long it has run, and why it started the last few times
    bar.py pages               the last page changes, and what made them
    bar.py claude              how many messages came from the laptop (claude_light.py)
    bar.py tilt [SLOPE SECS]   how it's being held; with numbers: pretend (0.15 = right end a bit down, -0.5 = left end far down)
    bar.py shake | knock       pretend it was shaken, or somebody knocked on the desk
    bar.py web                 the control centre answers every question once: how long, how much
    bar.py log [seconds]       print the bar's log without resetting it
    bar.py ota [file.bin]      install a build over the cable into the spare slot
                               (default build/deskbar.bin; the bar restarts into it)
    bar.py alert KIND TITLE [BODY]  show a pop-up (goal, goal_against, event, focus)
    bar.py song https://...    try an album cover on the Music screen (nothing is played)
    bar.py calendar            send the private calendar link you copied to the bar (never shown)
    bar.py calendar remove     forget it
    bar.py touch X Y MS        as if a finger was on the screen there for that long
    bar.py setup               open the setup page (same as holding BOOT for 3 seconds)
    bar.py side                same as pressing BOOT and PWR together (turn the picture around)
    bar.py mic [seconds]       switch the microphones on and print what the visualiser sees
                               (loudest band in dB, then the 14 bars, low notes on the left)
    bar.py micraw out.raw [s]  record raw microphone audio (16 kHz stereo s16) to replay on the Mac
                               with tests/spectrum_replay.c

Needs pyserial (ESP-IDF's Python has it): ~/.espressif/python_env/*/bin/python bar.py shot
"""
import base64
import glob
import json
import struct
import sys
import time
import zlib

import serial  # pyserial


def port() -> str:
    found = sorted(glob.glob("/dev/cu.usbmodem*"))
    if not found:
        sys.exit("The bar isn't plugged in (no /dev/cu.usbmodem*).")
    return found[0]


def open_bar() -> serial.Serial:
    # macOS raises DTR and RTS when the port opens. The bar resets while RTS is
    # high and DTR low, so drop RTS first, then DTR: no reset.
    s = serial.Serial(port(), 115200, timeout=0.2)
    s.rts = False
    s.dtr = False
    s.reset_input_buffer()
    return s


def command(s: serial.Serial, line: str) -> None:
    data = (line + "\n").encode()
    for i in range(0, len(data), 1024):  # small writes: the bar's USB buffer is 8 KB
        s.write(data[i:i + 1024])
        s.flush()
        time.sleep(0.01)


def read_until(s: serial.Serial, marker: bytes, secs: float) -> bytes:
    buf, end = b"", time.time() + secs
    while time.time() < end and marker not in buf:
        buf += s.read(65536)
    return buf


def png(path: str, w: int, h: int, rgb: bytes) -> None:
    raw = b"".join(b"\x00" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    def chunk(kind: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def shot(out: str) -> None:
    s = open_bar()
    command(s, "shot")
    buf = read_until(s, b"\nEND", 20).decode("ascii", "replace")
    s.close()
    if "SHOT " not in buf or "\nEND" not in buf:
        sys.exit("No screenshot came back. Is the Deskbar firmware running?")
    body = buf[buf.index("SHOT "):buf.index("\nEND")].splitlines()
    _, w, h, n = body[0].split()
    w, h, n = int(w), int(h), int(n)
    rle = base64.b64decode("".join(l.strip() for l in body[1:]))
    if len(rle) != n:
        sys.exit(f"Screenshot was cut short ({len(rle)} of {n} bytes).")
    rgb = bytearray()
    for i in range(0, len(rle), 4):
        rgb += rle[i + 1:i + 4] * rle[i]
    if len(rgb) != w * h * 3:
        sys.exit("Screenshot size doesn't add up.")
    png(out, w, h, bytes(rgb))
    print(out)


def ask(cmd: str, answer: str, secs: float = 5) -> None:
    """Send a command and print the line that starts with `answer`."""
    s = open_bar()
    command(s, cmd)
    end, buf = time.time() + secs, ""
    while time.time() < end:
        buf += s.read(4096).decode("ascii", "replace")
        full = buf[:buf.rfind("\n") + 1]
        line = next((l for l in full.splitlines() if l.startswith(answer)), None)
        if line:
            print(line)
            break
    else:
        print("no answer from the bar")
    s.close()


def simple(cmd: str) -> None:
    s = open_bar()
    command(s, cmd)
    read_until(s, b"OK", 3)
    s.close()


def calendar() -> None:
    """Send the private Google Calendar address from the clipboard to the bar. Never shows it."""
    import re
    import subprocess
    link = subprocess.run(["pbpaste"], capture_output=True, text=True).stdout.strip()
    if not re.fullmatch(r"https://calendar\.google\.com/calendar/ical/\S+/basic\.ics", link):
        sys.exit("That isn't the right link yet. In Google Calendar's settings, copy the\n"
                 "\"Secret address in iCal format\" (it ends in basic.ics), then run this again.")
    if "/public/" in link:
        print("Note: that's the public address. It only works if your calendar is public.")
    s = open_bar()
    command(s, "calendar " + link)
    if b"CALENDAR saved" not in read_until(s, b"CALENDAR ", 5) + s.read(20):
        sys.exit("The bar didn't take it. Is it plugged in and awake?")
    print("Sent. The bar is reading your calendar...")
    for _ in range(20):
        time.sleep(2)
        command(s, "net")
        m = re.search(rb"calendar:(-?\d+)/(ok|never)", read_until(s, b"planes:", 3))
        if m and m[2] == b"ok":
            print("Done: your events are on the Calendar screen. The link is saved on the bar only.")
            break
        if m and m[1] != b"0":
            print(f"Google didn't accept that link (answer {m[1].decode()}). Copy it again, or reset it in Google Calendar.")
            break
    else:
        print("Still trying. Check the Calendar screen in a few minutes.")
    s.close()


def ota(path: str) -> None:
    """Install a build over the cable through the same code as a Wi-Fi update."""
    import hashlib
    data = open(path, "rb").read()
    s = open_bar()
    command(s, f"ota {len(data)} {hashlib.sha256(data).hexdigest()}")
    if b"READY" not in read_until(s, b"READY", 5):
        sys.exit("the bar didn't answer")
    t0 = time.time()
    for i in range(0, len(data), 4096):
        s.write(data[i:i + 4096])
    s.flush()
    out = read_until(s, b"OTA ", 120)
    out += read_until(s, b"\n", 2)
    line = next((l for l in out.decode("ascii", "replace").splitlines() if l.startswith("OTA ")), "no answer")
    print(f"{line} ({len(data)} bytes in {time.time() - t0:.1f} s)")
    s.close()


def log(secs: float) -> None:
    s = open_bar()
    sys.stdout.write(read_until(s, b"\x00never", secs).decode("utf-8", "replace"))
    s.close()


if __name__ == "__main__":
    args = sys.argv[1:] or ["help"]
    if args[0] == "shot":
        shot(args[1] if len(args) > 1 else "bar.png")
    elif args[0] in ("next", "prev"):
        simple(args[0])
    elif args[0] in ("go", "cat", "preview"):
        simple(f"{args[0]} {args[1]}")
    elif args[0] == "clock":
        ask(f"clock {round(time.time())}", "CLOCK")
    elif args[0] == "feed":
        text = open(args[2], encoding="utf-8").read()
        if args[1] in ("holidays", "calendar"):  # line breaks matter there: send them as \\x01
            text = text.replace("\r\n", "\n").replace("\n", "\x01")
        else:
            text = json.dumps(json.loads(text), separators=(",", ":"))
        ask(f"feed {args[1]} {text}", "FEED", 60)
    elif args[0] in ("net", "speed", "heap", "accel", "stacks", "starts", "claude", "pages", "shake", "knock"):
        ask(args[0], args[0].upper())
    elif args[0] == "web":
        s = open_bar()
        command(s, "web")
        buf = read_until(s, b"WEB done", 15).decode("utf-8", "replace")
        s.close()
        print("\n".join(l for l in buf.splitlines() if l.startswith("WEB")) or "no answer from the bar")
    elif args[0] == "tilt":
        ask(" ".join(args[:3]), "TILT")
    elif args[0] == "fetch":
        ask("fetch " + args[1], "FETCH", 40)
    elif args[0] == "ota":
        ota(args[1] if len(args) > 1 else "build/deskbar.bin")
    elif args[0] == "alert":  # alert <kind> <title> [body]
        simple("alert %s|%s|%s" % (args[1], args[2], " ".join(args[3:])))
    elif args[0] == "song" and len(args) > 1:
        simple("song " + args[1])
    elif args[0] == "calendar":
        ask("calendar -", "CALENDAR") if args[1:] == ["remove"] else calendar()
    elif args[0] == "touch" and len(args) == 4:
        simple("touch " + " ".join(args[1:]))
    elif args[0] == "setup":
        simple("setup")
    elif args[0] == "side":
        simple("side")
    elif args[0] == "micraw":
        if len(args) < 2:
            sys.exit("bar.py micraw out.raw [seconds]")
        frames = int(float(args[2]) * 16000) if len(args) > 2 else 64000
        s = open_bar()
        command(s, f"micraw {frames}")
        buf = read_until(s, b"\nEND", frames / 16000 + 25).decode("ascii", "replace")
        s.close()
        if "MICRAW " not in buf or "\nEND" not in buf:
            sys.exit("Nothing came back. Is the Deskbar firmware running?")
        body = buf[buf.index("MICRAW "):buf.index("\nEND")].splitlines()
        if body[0].startswith("MICRAW none"):
            sys.exit("The microphones didn't start.")
        data = base64.b64decode("".join(l.strip() for l in body[1:]))
        open(args[1], "wb").write(data)
        print(f"{len(data) // 4} frames ({len(data) / 64000:.1f} s) in {args[1]}")
    elif args[0] == "mic":
        secs = int(args[1]) if len(args) > 1 else 5
        s = open_bar()
        command(s, f"mic {secs}")
        buf, end = b"", time.time() + secs + 5
        while time.time() < end and b"MIC done" not in buf:
            chunk = s.read(4096)
            buf += chunk
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                text = line.decode("ascii", "replace").strip()
                if text.startswith("MIC") and text != "MIC done":
                    print(text)
                elif text.startswith("MIC done"):
                    buf = b"MIC done"
                    break
        s.close()
    elif args[0] == "log":
        log(float(args[1]) if len(args) > 1 else 10)
    else:
        print(__doc__)
