"""Checks the bar's calendar reader against the Python one on awkward repeats.
    python3 tests/compare_feeds.py build-host/feeds_cli"""
import random, subprocess, sys, tempfile
from datetime import datetime, timedelta, timezone
from pathlib import Path
from zoneinfo import ZoneInfo
sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from server.feeds.calendar_ics import parse_ics, expand
CLI = sys.argv[1]
RULES = ["FREQ=DAILY", "FREQ=DAILY;INTERVAL=3;COUNT=40", "FREQ=WEEKLY;BYDAY=MO,WE,FR", "FREQ=WEEKLY;INTERVAL=2;BYDAY=TU",
         "FREQ=WEEKLY;COUNT=5", "FREQ=WEEKLY;UNTIL=20270115T235959Z;BYDAY=SA,SU", "FREQ=MONTHLY;BYDAY=1MO", "FREQ=MONTHLY;BYDAY=-1FR",
         "FREQ=MONTHLY;BYMONTHDAY=31", "FREQ=MONTHLY;BYMONTHDAY=-1", "FREQ=MONTHLY;INTERVAL=5", "FREQ=YEARLY", "FREQ=YEARLY;BYMONTH=3;BYDAY=-1SU", ""]
ZONES = ["Europe/Dublin", "America/New_York", "Asia/Kolkata", None, "Z"]
def stamp(d): return d.strftime("%Y%m%dT%H%M%S")
def run(ics, a, b, zone):
    with tempfile.NamedTemporaryFile("w", suffix=".ics", newline="") as f:
        f.write(ics); f.flush()
        out = subprocess.run([CLI, "ics", f.name, str(int(a.timestamp())), str(int(b.timestamp())), zone], capture_output=True, text=True, check=True).stdout
    return sorted((int(l.split()[0]), int(l.split()[1]), l.split(None, 3)[3]) for l in out.splitlines())
def want(ics, a, b, zone):
    ep = lambda s: int(datetime.fromisoformat(s.replace("Z", "+00:00")).timestamp())
    return sorted((ep(o["start"]), ep(o["end"]), o["title"]) for o in expand(parse_ics(ics, ZoneInfo(zone)), a, b, ZoneInfo(zone)))
random.seed(7); bad = total = found = 0
for n in range(1500):
    rows = []
    for i in range(random.randint(1, 4)):
        start = datetime(2024, 1, 1) + timedelta(days=random.randint(0, 1200), minutes=15 * random.randint(0, 95))
        z, rule, uid = random.choice(ZONES), random.choice(RULES), f"e{i}"
        allday = random.random() < .2
        def prop(k, d):
            if allday: return f"{k};VALUE=DATE:{d:%Y%m%d}"
            if z == "Z": return f"{k}:{stamp(d)}Z"
            return f"{k};TZID={z}:{stamp(d)}" if z else f"{k}:{stamp(d)}"
        end = start + (timedelta(days=random.randint(1, 3)) if allday else timedelta(minutes=random.choice([0, 30, 60, 1500])))
        r = ["BEGIN:VEVENT", f"UID:{uid}", prop("DTSTART", start), prop("DTEND", end), f"SUMMARY:Event {i} with a fol", " ded title"]
        if rule: r.append("RRULE:" + rule)
        if rule and random.random() < .4: r.append(prop("EXDATE", start + timedelta(days=7 * random.randint(0, 120))))
        r += ["BEGIN:VALARM", "TRIGGER:-PT10M", "SUMMARY:not this", "END:VALARM", "END:VEVENT"]
        rows += r
        if rule and random.random() < .4:
            was = start + timedelta(days=7 * random.randint(0, 120))
            rows += ["BEGIN:VEVENT", f"UID:{uid}", prop("RECURRENCE-ID", was), prop("DTSTART", was + timedelta(hours=3)), prop("DTEND", was + timedelta(hours=4)), f"SUMMARY:Moved {i}"] + (["STATUS:CANCELLED"] if random.random() < .3 else []) + ["END:VEVENT"]
    ics = random.choice(["\r\n", "\n"]).join(["BEGIN:VCALENDAR"] + rows + ["END:VCALENDAR"])
    zone = random.choice(["Europe/Dublin", "America/New_York", "Asia/Kolkata"])
    a = (datetime(2026, 1, 1) + timedelta(days=random.randint(0, 400))).replace(tzinfo=ZoneInfo(zone)) + timedelta(seconds=1); b = a + timedelta(days=random.choice([1, 3, 14]))
    g, w = run(ics, a, b, zone), want(ics, a, b, zone)
    total += 1; found += len(w)
    if g != w:
        bad += 1
        if bad <= 2: print("MISMATCH", zone, a, b, "\n bar   ", g, "\n python", w, "\n", ics.replace("\r", ""))
print(f"{total} calendars, {found} events, {bad} different"); sys.exit(bad != 0)
