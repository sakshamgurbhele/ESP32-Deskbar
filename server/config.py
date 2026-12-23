"""Configuration: built-in defaults, then config.json, then config.local.json.

config.local.json is for anything private (calendar links, LAN token) and is
git-ignored. Every key is optional.
"""

from __future__ import annotations

import copy
import json
import os
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parent.parent

DEFAULTS: dict[str, Any] = {
    "port": 8787,
    "timezone": "Europe/Dublin",
    "location": {"name": "Dublin", "lat": 53.3498, "lon": -6.2603},
    # Order of screens on the bar; drop any you don't want.
    "screens": ["home", "muse", "claude", "football", "music", "pet", "focus", "planes", "calendar"],
    "football": {
        # Set "team" to a club name (and "league" if you know it) to follow it.
        "team": "",
        "league": "",
        "team_id": "",
        # Leagues shown when nothing of your team's is on.
        "leagues": ["eng.1", "esp.1", "uefa.champions", "irl.1"],
    },
    "planes": {"radius_nm": 15, "routes": True},
    "weather": {"enabled": True},
    "calendar": {
        # Google Calendar > Settings > your calendar > "Secret address in iCal format".
        # Put these in config.local.json, never in config.json.
        "ics_urls": [],
        "alert_minutes": 5,
        # Public holidays shown on the calendar and home screens ("" to turn off).
        "holidays_ics": "https://calendar.google.com/calendar/ical/en.irish%23holiday%40group.v.calendar.google.com/public/basic.ics",
    },
    "speaker": {
        "enabled": True,
        "host": "",          # IP of the Google Home; found automatically when empty
        "name": "",          # or pick one by its name in the Google Home app
        "chimes": True,      # play chimes for goals, timers and Claude
        "chimes_only_when_idle": True,   # never interrupt music to chime
        "chime_events": ["goal", "focus", "claude_needs_you"],
    },
    # Spotify on this Mac (read through the Spotify app; never opens it).
    "spotify": {"enabled": True},
    # The bar's music visualiser follows the room through its own microphones,
    # only while the Music screen shows something playing. Sound is turned into
    # bar heights on the bar and never stored or sent anywhere.
    "music": {"mic": True},
    "pet": {"kind": "cat", "name": "Mochi"},
    "focus": {"work_min": 25, "break_min": 5, "flip": True},
    "claude": {"done_fades_after_min": 10},
    "lan": {"token": ""},
}


def deep_merge(base: dict[str, Any], over: dict[str, Any]) -> dict[str, Any]:
    out = copy.deepcopy(base)
    for k, v in over.items():
        if isinstance(v, dict) and isinstance(out.get(k), dict):
            out[k] = deep_merge(out[k], v)
        else:
            out[k] = copy.deepcopy(v)
    return out


def _read(path: Path) -> dict[str, Any]:
    if not path.exists():
        return {}
    with path.open(encoding="utf-8") as f:
        data = json.load(f)
    if not isinstance(data, dict):
        raise ValueError(f"{path.name} must contain a JSON object")
    return data


def load(root: Path | None = None) -> dict[str, Any]:
    root = root or ROOT
    cfg = DEFAULTS
    for name in ("config.json", "config.local.json"):
        cfg = deep_merge(cfg, _read(root / name))
    if os.environ.get("DESKBAR_PORT"):
        cfg["port"] = int(os.environ["DESKBAR_PORT"])
    return cfg


def public_view(cfg: dict[str, Any]) -> dict[str, Any]:
    """The parts of the config that are safe to send to the bar/simulator."""
    return {
        "screens": cfg["screens"],
        "location": cfg["location"]["name"],
        "timezone": cfg["timezone"],
        "pet": cfg["pet"],
        "team": cfg["football"].get("team") or None,
        "focus": cfg["focus"],
        "music": {"mic": bool(cfg.get("music", {}).get("mic", True))},
    }
