"""Google Calendar (or any calendar) through its private iCal (.ics) link.

Google Calendar > Settings > (your calendar) > Integrate calendar >
"Secret address in iCal format". No OAuth, no Google Cloud project: the link
itself is the secret, so keep it in config.local.json.

Includes a small RRULE expander covering what calendars actually emit for
meetings: DAILY / WEEKLY (BYDAY) / MONTHLY (BYMONTHDAY or BYDAY like 1MO,
-1FR) / YEARLY, with INTERVAL, COUNT, UNTIL, EXDATE and moved/cancelled
single occurrences (RECURRENCE-ID).
"""

from __future__ import annotations

import calendar as _cal
import time
from dataclasses import dataclass, field
from datetime import date, datetime, timedelta, timezone
from typing import Any, Callable, Iterator
from zoneinfo import ZoneInfo, ZoneInfoNotFoundError

from ..util import http_get, iso

WEEKDAYS = {"MO": 0, "TU": 1, "WE": 2, "TH": 3, "FR": 4, "SA": 5, "SU": 6}

# Outlook/Exchange calendars use Windows zone names.
WINDOWS_ZONES = {
    "GMT Standard Time": "Europe/London",
    "Greenwich Standard Time": "Atlantic/Reykjavik",
    "W. Europe Standard Time": "Europe/Berlin",
    "Romance Standard Time": "Europe/Paris",
    "Central Europe Standard Time": "Europe/Budapest",
    "India Standard Time": "Asia/Kolkata",
    "Eastern Standard Time": "America/New_York",
    "Central Standard Time": "America/Chicago",
    "Mountain Standard Time": "America/Denver",
    "Pacific Standard Time": "America/Los_Angeles",
    "UTC": "UTC",
}


@dataclass
class Event:
    uid: str = ""
    summary: str = ""
    location: str = ""
    start: datetime | None = None
    end: datetime | None = None
    all_day: bool = False
    tz: Any = None
    rrule: dict[str, str] = field(default_factory=dict)
    exdates: set[datetime] = field(default_factory=set)
    rdates: list[datetime] = field(default_factory=list)
    recurrence_id: datetime | None = None
    cancelled: bool = False
    transparent: bool = False


def unfold(text: str) -> list[str]:
    lines: list[str] = []
    for raw in text.replace("\r\n", "\n").replace("\r", "\n").split("\n"):
        if raw[:1] in (" ", "\t") and lines:
            lines[-1] += raw[1:]
        elif raw:
            lines.append(raw)
    return lines


def split_prop(line: str) -> tuple[str, dict[str, str], str]:
    """'DTSTART;TZID=Europe/Dublin:20261222T090000' -> name, params, value."""
    in_quote = False
    for i, ch in enumerate(line):
        if ch == '"':
            in_quote = not in_quote
        elif ch == ":" and not in_quote:
            head, value = line[:i], line[i + 1:]
            break
    else:
        return line.upper(), {}, ""
    parts = head.split(";")
    params = {}
    for p in parts[1:]:
        k, _, v = p.partition("=")
        params[k.upper()] = v.strip('"')
    return parts[0].upper(), params, value


def unescape(s: str) -> str:
    out, i = [], 0
    while i < len(s):
        if s[i] == "\\" and i + 1 < len(s):
            nxt = s[i + 1]
            out.append("\n" if nxt in "nN" else nxt)
            i += 2
        else:
            out.append(s[i])
            i += 1
    return "".join(out)


def _zone(name: str | None, default: ZoneInfo) -> Any:
    if not name:
        return default
    name = WINDOWS_ZONES.get(name, name)
    try:
        return ZoneInfo(name)
    except (ZoneInfoNotFoundError, ValueError):
        return default


def parse_dt(value: str, params: dict[str, str], default_tz: ZoneInfo) -> tuple[datetime, bool, Any]:
    """Returns (aware datetime, is_all_day, zone used for recurrence)."""
    value = value.strip()
    if params.get("VALUE") == "DATE" or (len(value) == 8 and value.isdigit()):
        d = datetime.strptime(value[:8], "%Y%m%d")
        return d.replace(tzinfo=default_tz), True, default_tz
    if value.endswith("Z"):
        d = datetime.strptime(value[:15], "%Y%m%dT%H%M%S").replace(tzinfo=timezone.utc)
        return d, False, timezone.utc
    tz = _zone(params.get("TZID"), default_tz)
    d = datetime.strptime(value[:15], "%Y%m%dT%H%M%S").replace(tzinfo=tz)
    return d, False, tz


def parse_duration(s: str) -> timedelta:
    """ISO 8601 durations as used by iCal: P1D, PT1H30M, P1W, -PT15M."""
    sign = -1 if s.startswith("-") else 1
    s = s.lstrip("+-")
    if not s.startswith("P"):
        return timedelta(0)
    s = s[1:]
    days = secs = 0
    num = ""
    in_time = False
    for ch in s:
        if ch == "T":
            in_time = True
        elif ch.isdigit():
            num += ch
        else:
            n = int(num or 0)
            num = ""
            if ch == "W":
                days += 7 * n
            elif ch == "D":
                days += n
            elif ch == "H" and in_time:
                secs += 3600 * n
            elif ch == "M" and in_time:
                secs += 60 * n
            elif ch == "S" and in_time:
                secs += n
    return sign * timedelta(days=days, seconds=secs)


def parse_ics(text: str, default_tz: ZoneInfo) -> list[Event]:
    events: list[Event] = []
    cur: Event | None = None
    duration: timedelta | None = None
    depth = 0  # skip nested VALARM etc.
    for line in unfold(text):
        name, params, value = split_prop(line)
        if name == "BEGIN":
            if value.upper() == "VEVENT" and cur is None:
                cur, duration, depth = Event(), None, 0
            elif cur is not None:
                depth += 1
            continue
        if name == "END":
            if cur is not None and depth:
                depth -= 1
            elif cur is not None and value.upper() == "VEVENT":
                if cur.start is not None:
                    if cur.end is None:
                        cur.end = cur.start + (duration if duration is not None else
                                               (timedelta(days=1) if cur.all_day else timedelta(0)))
                    events.append(cur)
                cur = None
            continue
        if cur is None or depth:
            continue
        if name == "UID":
            cur.uid = value
        elif name == "SUMMARY":
            cur.summary = unescape(value)
        elif name == "LOCATION":
            cur.location = unescape(value)
        elif name == "DTSTART":
            cur.start, cur.all_day, cur.tz = parse_dt(value, params, default_tz)
        elif name == "DTEND":
            cur.end, _, _ = parse_dt(value, params, default_tz)
        elif name == "DURATION":
            duration = parse_duration(value)
        elif name == "RRULE":
            cur.rrule = {k.upper(): v for k, _, v in (p.partition("=") for p in value.split(";")) if k}
        elif name == "EXDATE":
            for v in value.split(","):
                if v:
                    cur.exdates.add(parse_dt(v, params, default_tz)[0])
        elif name == "RDATE" and params.get("VALUE", "DATE-TIME") != "PERIOD":
            for v in value.split(","):
                if v:
                    cur.rdates.append(parse_dt(v, params, default_tz)[0])
        elif name == "RECURRENCE-ID":
            cur.recurrence_id = parse_dt(value, params, default_tz)[0]
        elif name == "STATUS":
            cur.cancelled = value.upper() == "CANCELLED"
        elif name == "TRANSP":
            cur.transparent = value.upper() == "TRANSPARENT"
    return events


# --------------------------------------------------------------------------
# recurrence
# --------------------------------------------------------------------------

def _nth_weekdays(year: int, month: int, spec: str) -> list[int]:
    """'1MO' -> [day of first Monday]; '-1FR' -> [last Friday]; 'TU' -> all Tuesdays."""
    wd = WEEKDAYS.get(spec[-2:].upper())
    if wd is None:
        return []
    n_str = spec[:-2]
    days_in = _cal.monthrange(year, month)[1]
    matches = [d for d in range(1, days_in + 1) if date(year, month, d).weekday() == wd]
    if not n_str:
        return matches
    n = int(n_str)
    if n > 0 and n <= len(matches):
        return [matches[n - 1]]
    if n < 0 and -n <= len(matches):
        return [matches[n]]
    return []


def _until(rule: dict[str, str], tz: Any, default_tz: ZoneInfo) -> datetime | None:
    u = rule.get("UNTIL")
    if not u:
        return None
    dt, all_day, _ = parse_dt(u, {}, tz if isinstance(tz, ZoneInfo) else default_tz)
    if all_day:
        dt = dt + timedelta(days=1) - timedelta(seconds=1)
    return dt


def occurrences(ev: Event, window_start: datetime, window_end: datetime,
                default_tz: ZoneInfo, limit: int = 2000) -> Iterator[datetime]:
    """Yield start times of ``ev`` that overlap [window_start, window_end)."""
    assert ev.start is not None and ev.end is not None
    length = ev.end - ev.start
    if not ev.rrule:
        candidates = [ev.start, *ev.rdates]
        for s in candidates:
            if s < window_end and s + length > window_start and s not in ev.exdates:
                yield s
        return

    rule = ev.rrule
    freq = rule.get("FREQ", "").upper()
    interval = max(1, int(rule.get("INTERVAL", "1") or 1))
    count = int(rule["COUNT"]) if rule.get("COUNT", "").isdigit() else None
    until = _until(rule, ev.tz, default_tz)
    byday = [d for d in rule.get("BYDAY", "").split(",") if d]
    bymonthday = [int(d) for d in rule.get("BYMONTHDAY", "").split(",") if d.lstrip("-").isdigit()]
    bymonth = [int(m) for m in rule.get("BYMONTH", "").split(",") if m.isdigit()]

    tz = ev.tz or default_tz
    local = ev.start.astimezone(tz) if tz is not timezone.utc else ev.start
    wall = local.replace(tzinfo=None)  # step in wall-clock time so DST keeps 9:00 at 9:00
    produced = 0
    steps = 0

    def emit(w: datetime) -> datetime:
        return w.replace(tzinfo=tz)

    def periods() -> Iterator[list[datetime]]:
        nonlocal steps
        if freq == "DAILY":
            d = wall
            while True:
                yield [d]
                d += timedelta(days=interval)
        elif freq == "WEEKLY":
            days = sorted({WEEKDAYS[b[-2:]] for b in byday if b[-2:] in WEEKDAYS}) or [wall.weekday()]
            week0 = wall - timedelta(days=wall.weekday())
            k = 0
            while True:
                base = week0 + timedelta(weeks=k * interval)
                yield [base + timedelta(days=d) for d in days]
                k += 1
        elif freq == "MONTHLY":
            y, m = wall.year, wall.month
            while True:
                days: list[int] = []
                dim = _cal.monthrange(y, m)[1]
                if bymonthday:
                    days = sorted({(d if d > 0 else dim + d + 1) for d in bymonthday if 1 <= (d if d > 0 else dim + d + 1) <= dim})
                elif byday:
                    days = sorted({x for b in byday for x in _nth_weekdays(y, m, b)})
                elif wall.day <= dim:
                    days = [wall.day]
                yield [wall.replace(year=y, month=m, day=d) for d in days]
                m += interval
                while m > 12:
                    m -= 12
                    y += 1
        elif freq == "YEARLY":
            y = wall.year
            while True:
                months = bymonth or [wall.month]
                out = []
                for mo in months:
                    dim = _cal.monthrange(y, mo)[1]
                    if byday:
                        out += [wall.replace(year=y, month=mo, day=d) for b in byday for d in _nth_weekdays(y, mo, b)]
                    elif wall.day <= dim:
                        out.append(wall.replace(year=y, month=mo, day=wall.day))
                yield sorted(out)
                y += interval
        else:
            yield [wall]

    for group in periods():
        steps += 1
        if steps > limit:
            return
        for w in group:
            if w < wall:
                continue
            start = emit(w)
            if until is not None and start > until:
                return
            if count is not None and produced >= count:
                return
            produced += 1
            if start >= window_end:
                return
            if start + length > window_start and start not in ev.exdates:
                yield start
    return


def expand(events: list[Event], window_start: datetime, window_end: datetime,
           default_tz: ZoneInfo) -> list[dict[str, Any]]:
    """All occurrences in the window, with moved/cancelled instances applied."""
    overrides: dict[tuple[str, datetime], Event] = {}
    masters: list[Event] = []
    for ev in events:
        if ev.recurrence_id is not None:
            overrides[(ev.uid, ev.recurrence_id.astimezone(timezone.utc))] = ev
        else:
            masters.append(ev)
    out: list[dict[str, Any]] = []
    for ev in masters:
        if ev.cancelled:
            continue
        assert ev.start is not None and ev.end is not None
        length = ev.end - ev.start
        for s in occurrences(ev, window_start, window_end, default_tz):
            key = (ev.uid, s.astimezone(timezone.utc))
            if key in overrides:
                continue  # the override is emitted below
            out.append(_occ(ev, s, s + length, default_tz))
    for ov in overrides.values():
        if ov.cancelled or ov.start is None or ov.end is None:
            continue
        if ov.start < window_end and ov.end > window_start:
            out.append(_occ(ov, ov.start, ov.end, default_tz))
    out.sort(key=lambda o: (o["start"], o["title"]))
    return out


def _occ(ev: Event, start: datetime, end: datetime, tz: ZoneInfo) -> dict[str, Any]:
    loc = ev.location.split("\n")[0]
    if loc.startswith("http"):
        loc = "Online"
    return {
        "title": ev.summary or "(busy)",
        # Local calendar date, so the bar never has to do time zone maths for
        # all-day events (midnight in Dublin is 23:00 UTC in summer).
        "date": start.astimezone(tz).date().isoformat(),
        "location": loc[:60] or None,
        "start": iso(start),
        "end": iso(end),
        "all_day": ev.all_day,
        "free": ev.transparent,
    }


class Calendar:
    def __init__(self, cfg: dict[str, Any], tz: str, get_text: Callable[[str], str] | None = None):
        self.urls: list[str] = [u for u in cfg.get("ics_urls") or [] if u]
        self.holiday_url: str = cfg.get("holidays_ics") or ""
        self.tz = ZoneInfo(tz)
        self.get_text = get_text or (lambda url: http_get(url, timeout=15).decode("utf-8", "replace"))
        self._holidays: tuple[float, list[Event]] | None = None

    @property
    def configured(self) -> bool:
        """True when at least one of your own calendars is set up."""
        return bool(self.urls)

    @property
    def active(self) -> bool:
        return bool(self.urls or self.holiday_url)

    def _holiday_events(self) -> list[Event]:
        """Public holidays change once a year: fetch them once a day."""
        if not self.holiday_url:
            return []
        if self._holidays and time.time() - self._holidays[0] < 86400:
            return self._holidays[1]
        events = parse_ics(self.get_text(self.holiday_url), self.tz)
        self._holidays = (time.time(), events)
        return events

    def refresh(self, now: datetime | None = None) -> tuple[dict[str, Any], float]:
        now = now or datetime.now(timezone.utc)
        local_midnight = now.astimezone(self.tz).replace(hour=0, minute=0, second=0, microsecond=0)
        data: dict[str, Any] = {"configured": self.configured, "events": [], "holidays": []}
        if self.holiday_url:
            try:
                hol = expand(self._holiday_events(), local_midnight, local_midnight + timedelta(days=60), self.tz)
                data["holidays"] = [{"title": h["title"], "date": h["date"]} for h in hol][:4]
            except Exception:  # noqa: BLE001 - holidays are a nice-to-have
                data["holidays"] = []
        if not self.urls:
            return data, 3600
        events: list[Event] = []
        for url in self.urls:
            events.extend(parse_ics(self.get_text(url), self.tz))
        occ = expand(events, local_midnight, local_midnight + timedelta(days=3), self.tz)
        data["events"] = [o for o in occ if o["end"] > iso(now)][:12]
        data["fetched"] = int(time.time())
        return data, 300
