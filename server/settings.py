"""Settings you can change from the browser.

Only the keys listed here can be written, each one checked, and they go into
config.local.json (kept private, mode 600) next to anything already there.
Calendar links are secret, so they are never sent back out: the page only sees
a short label for each, and refers to existing ones by position.
"""

from __future__ import annotations

import ipaddress
import json
import os
import re
from pathlib import Path
from typing import Any
from urllib.parse import urlsplit
from zoneinfo import ZoneInfo, ZoneInfoNotFoundError

from .config import DEFAULTS, deep_merge
from .search import league_label

ALL_SCREENS = ["home", "muse", "claude", "football", "music", "pet", "focus", "planes", "calendar"]
PET_KINDS = ["cat", "dog", "dragon", "blob"]
CHIME_EVENTS = ["goal", "focus", "claude_needs_you", "claude_done", "meeting"]
HOLIDAYS_ICS = DEFAULTS["calendar"]["holidays_ics"]
MAX_CALENDARS = 5
_SLUG = re.compile(r"^[a-z0-9]+(\.[a-z0-9_]+){0,3}$")


class SettingsError(ValueError):
    pass


def _text(v: Any, field: str, max_len: int, allow_empty: bool = True) -> str:
    if not isinstance(v, str):
        raise SettingsError(f"{field} must be text")
    v = " ".join(v.split())
    if not v and not allow_empty:
        raise SettingsError(f"{field} can't be empty")
    if len(v) > max_len:
        raise SettingsError(f"{field} is too long (max {max_len})")
    return v


def _number(v: Any, field: str, lo: float, hi: float, integer: bool = False) -> float | int:
    if isinstance(v, bool) or not isinstance(v, (int, float)):
        raise SettingsError(f"{field} must be a number")
    if not lo <= v <= hi:
        raise SettingsError(f"{field} must be between {lo:g} and {hi:g}")
    return int(round(v)) if integer else float(v)


def _bool(v: Any, field: str) -> bool:
    if not isinstance(v, bool):
        raise SettingsError(f"{field} must be true or false")
    return v


def _subset(v: Any, field: str, allowed: list[str], min_items: int = 0) -> list[str]:
    if not isinstance(v, list) or not all(isinstance(x, str) for x in v):
        raise SettingsError(f"{field} must be a list")
    out: list[str] = []
    for x in v:
        if x not in allowed:
            raise SettingsError(f"{field}: unknown {x!r}")
        if x not in out:
            out.append(x)
    if len(out) < min_items:
        raise SettingsError(f"{field} needs at least {min_items}")
    return out


def calendar_label(url: str) -> str:
    """Something recognisable that doesn't give the secret away."""
    parts = urlsplit(url)
    path = parts.path
    if "calendar.google.com" in parts.netloc:
        m = re.search(r"/ical/([^/]+)/", path)
        who = m.group(1).replace("%40", "@").replace("%23", "#") if m else ""
        if "@" in who:
            user, _, domain = who.partition("@")
            who = (user[:3] + "…@" + domain) if domain else user[:3] + "…"
        return f"Google Calendar · {who}" if who else "Google Calendar"
    return parts.netloc or "Calendar"


def _calendar_url(v: Any) -> str:
    url = _text(v, "calendar link", 2048, allow_empty=False)
    if url.startswith("webcal://"):
        url = "https://" + url[len("webcal://"):]
    parts = urlsplit(url)
    if parts.scheme != "https" or not parts.netloc:
        raise SettingsError("calendar links must start with https:// (or webcal://)")
    host = (parts.hostname or "").lower()
    try:
        ip: ipaddress.IPv4Address | ipaddress.IPv6Address | None = ipaddress.ip_address(host)
    except ValueError:
        ip = None
    # The server fetches this link, so it must not be a way to reach things on
    # your own network (the router, other devices) through Deskbar.
    if (ip is not None and not ip.is_global) or host == "localhost" or host.endswith((".local", ".localhost", ".lan", ".home")):
        raise SettingsError("calendar links must point to the internet, not this network")
    return url


def view(cfg: dict[str, Any]) -> dict[str, Any]:
    """What the settings page shows. No secrets."""
    fb, cal, sp = cfg["football"], cfg["calendar"], cfg["speaker"]
    return {
        "football": {"team": fb.get("team") or "", "team_id": str(fb.get("team_id") or ""),
                     "league": fb.get("league") or "",
                     "league_name": league_label(fb.get("league") or "")},
        "pet": {"kind": cfg["pet"].get("kind", "cat"), "name": cfg["pet"].get("name", "")},
        "location": dict(cfg["location"]),
        "timezone": cfg["timezone"],
        "screens": list(cfg["screens"]),
        "calendar": {
            "calendars": [{"index": i, "label": calendar_label(u)} for i, u in enumerate(cal.get("ics_urls") or [])],
            "holidays": bool(cal.get("holidays_ics")),
            "alert_minutes": cal.get("alert_minutes", 5),
        },
        "speaker": {"name": sp.get("name") or "", "host": sp.get("host") or "",
                    "chimes": bool(sp.get("chimes", True)),
                    "chime_events": list(sp.get("chime_events") or [])},
        "focus": dict(cfg["focus"]),
        "planes": {"radius_nm": cfg["planes"].get("radius_nm", 15)},
        "weather": {"enabled": bool(cfg["weather"].get("enabled", True))},
        "spotify": {"enabled": bool(cfg.get("spotify", {}).get("enabled", True))},
        "music": {"mic": bool(cfg.get("music", {}).get("mic", True))},
        "choices": {"screens": ALL_SCREENS, "pet_kinds": PET_KINDS, "chime_events": CHIME_EVENTS},
    }


def validate(body: dict[str, Any], cfg: dict[str, Any]) -> dict[str, Any]:
    """Turn what the page sent into a checked partial config. Unknown keys are refused."""
    known = {"football", "pet", "location", "screens", "calendar", "speaker", "focus", "planes", "weather", "spotify", "music"}
    extra = set(body) - known
    if extra:
        raise SettingsError(f"can't change {', '.join(sorted(extra))} here")
    out: dict[str, Any] = {}

    if "football" in body:
        fb = body["football"]
        if not isinstance(fb, dict):
            raise SettingsError("football must be an object")
        team = _text(fb.get("team", ""), "team", 60)
        team_id = str(fb.get("team_id") or "")
        if team_id and not team_id.isdigit():
            raise SettingsError("team id must be a number")
        league = _text(fb.get("league", ""), "league", 40)
        if league and not _SLUG.match(league):
            raise SettingsError("league looks wrong")
        out["football"] = {"team": team, "team_id": team_id if team else "", "league": league if team else ""}

    if "pet" in body:
        pet = body["pet"]
        if not isinstance(pet, dict):
            raise SettingsError("pet must be an object")
        kind = pet.get("kind", cfg["pet"].get("kind"))
        if kind not in PET_KINDS:
            raise SettingsError(f"pet kind must be one of {', '.join(PET_KINDS)}")
        out["pet"] = {"kind": kind, "name": _text(pet.get("name", cfg["pet"].get("name", "")), "pet name", 16,
                                                  allow_empty=False)}

    if "location" in body:
        loc = body["location"]
        if not isinstance(loc, dict):
            raise SettingsError("location must be an object")
        out["location"] = {"name": _text(loc.get("name", ""), "place name", 40, allow_empty=False),
                           "lat": _number(loc.get("lat"), "latitude", -90, 90),
                           "lon": _number(loc.get("lon"), "longitude", -180, 180)}
        tz = loc.get("timezone")
        if tz is not None:
            try:
                ZoneInfo(_text(tz, "time zone", 64, allow_empty=False))
            except (ZoneInfoNotFoundError, ValueError):
                raise SettingsError(f"unknown time zone {tz!r}") from None
            out["timezone"] = tz

    if "screens" in body:
        out["screens"] = _subset(body["screens"], "screens", ALL_SCREENS, min_items=1)

    if "calendar" in body:
        cal = body["calendar"]
        if not isinstance(cal, dict):
            raise SettingsError("calendar must be an object")
        c: dict[str, Any] = {}
        if "calendars" in cal:
            current = list(cfg["calendar"].get("ics_urls") or [])
            items = cal["calendars"]
            if not isinstance(items, list) or len(items) > MAX_CALENDARS:
                raise SettingsError(f"up to {MAX_CALENDARS} calendars")
            urls: list[str] = []
            for it in items:
                if isinstance(it, dict) and "index" in it:
                    i = it["index"]
                    if isinstance(i, bool) or not isinstance(i, int) or not 0 <= i < len(current):
                        raise SettingsError("that calendar is gone; reload the page")
                    url = current[i]
                elif isinstance(it, dict) and "url" in it:
                    url = _calendar_url(it["url"])
                else:
                    raise SettingsError("calendar entries look wrong")
                if url not in urls:
                    urls.append(url)
            c["ics_urls"] = urls
        if "holidays" in cal:
            c["holidays_ics"] = HOLIDAYS_ICS if _bool(cal["holidays"], "holidays") else ""
        if "alert_minutes" in cal:
            c["alert_minutes"] = _number(cal["alert_minutes"], "meeting alert", 0, 60, integer=True)
        out["calendar"] = c

    if "speaker" in body:
        sp = body["speaker"]
        if not isinstance(sp, dict):
            raise SettingsError("speaker must be an object")
        s: dict[str, Any] = {}
        if "name" in sp:
            s["name"] = _text(sp["name"], "speaker name", 60)
        if "host" in sp:
            host = _text(sp["host"], "speaker address", 45)
            if host:
                try:
                    ip = ipaddress.ip_address(host)
                except ValueError:
                    raise SettingsError("speaker address must be an IP like 192.168.1.20") from None
                if not (ip.is_private or ip.is_link_local):
                    raise SettingsError("the speaker must be on your home network")
            s["host"] = host
        if "chimes" in sp:
            s["chimes"] = _bool(sp["chimes"], "chimes")
        if "chime_events" in sp:
            s["chime_events"] = _subset(sp["chime_events"], "chime events", CHIME_EVENTS)
        out["speaker"] = s

    if "focus" in body:
        f = body["focus"]
        if not isinstance(f, dict):
            raise SettingsError("focus must be an object")
        out["focus"] = {"work_min": _number(f.get("work_min", cfg["focus"]["work_min"]), "focus length", 5, 120, True),
                        "break_min": _number(f.get("break_min", cfg["focus"]["break_min"]), "break length", 1, 60, True),
                        "flip": _bool(f.get("flip", cfg["focus"].get("flip", True)), "flip to focus")}

    if "planes" in body:
        p = body["planes"]
        if not isinstance(p, dict):
            raise SettingsError("planes must be an object")
        out["planes"] = {"radius_nm": _number(p.get("radius_nm"), "plane radius", 3, 50, True)}

    if "weather" in body:
        w = body["weather"]
        if not isinstance(w, dict):
            raise SettingsError("weather must be an object")
        out["weather"] = {"enabled": _bool(w.get("enabled"), "weather")}

    if "spotify" in body:
        sp = body["spotify"]
        if not isinstance(sp, dict):
            raise SettingsError("spotify must be an object")
        out["spotify"] = {"enabled": _bool(sp.get("enabled"), "spotify")}
    if "music" in body:
        mu = body["music"]
        if not isinstance(mu, dict):
            raise SettingsError("music must be an object")
        out["music"] = {"mic": _bool(mu.get("mic"), "visualiser microphone")}

    return out


def save(root: Path, changes: dict[str, Any]) -> None:
    """Merge the checked changes into config.local.json, atomically and privately."""
    path = root / "config.local.json"
    current: dict[str, Any] = {}
    if path.exists():
        current = json.loads(path.read_text(encoding="utf-8") or "{}")
        if not isinstance(current, dict):
            raise SettingsError("config.local.json isn't a JSON object; fix it by hand first")
    merged = deep_merge(current, changes)
    # Lists replace rather than merge (screens order, calendar links).
    for section, value in changes.items():
        if isinstance(value, list):
            merged[section] = value
        elif isinstance(value, dict):
            for k, v in value.items():
                if isinstance(v, list):
                    merged[section][k] = v
    tmp = path.with_name(".config.local.json.tmp")
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w", encoding="utf-8") as f:
        json.dump(merged, f, indent=2, ensure_ascii=False)
        f.write("\n")
    os.replace(tmp, path)
    path.chmod(0o600)
