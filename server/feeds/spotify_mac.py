"""Spotify on this Mac: what's playing, plus play/pause/next/previous/volume.

Uses the Spotify app's own AppleScript support, so there's no login or
developer account. It also follows Spotify Connect: when the Mac app is
driving the Google Home or your phone, it still reports the track.

It never starts Spotify: nothing runs unless Spotify is already open. The
first time it talks to Spotify, macOS asks whether to let it control Spotify
(System Settings > Privacy & Security > Automation if you said no).
"""

from __future__ import annotations

import subprocess
import sys
import threading
from typing import Any, Callable

from .speaker import small_image

SEP = "\x1f"  # unit separator: can't appear in track names

STATUS_SCRIPT = f'''
if application "Spotify" is running then
  tell application "Spotify"
    set st to player state as string
    if st is "stopped" then return "stopped"
    set t to current track
    set out to st & "{SEP}" & (name of t) & "{SEP}" & (artist of t) & "{SEP}" & (album of t)
    set out to out & "{SEP}" & (duration of t) & "{SEP}" & (player position) & "{SEP}" & (artwork url of t)
    set out to out & "{SEP}" & (sound volume) & "{SEP}" & (id of t) & "{SEP}" & (shuffling as string)
    return out
  end tell
else
  return "off"
end if
'''

COMMANDS = {
    "toggle": "playpause",
    "play": "play",
    "pause": "pause",
    "next": "next track",
    "prev": "previous track",
}


def parse_status(text: str) -> dict[str, Any]:
    """Turn the script's one line into the same shape the speaker feed uses."""
    text = text.strip()
    if text in ("off", ""):
        return {"running": False, "state": None}
    if text == "stopped":
        return {"running": True, "state": "IDLE"}
    parts = text.split(SEP)
    if len(parts) < 10:
        raise ValueError(f"unexpected answer from Spotify: {text[:80]!r}")
    st, name, artist, album, dur, pos, art, vol, track_id, shuffle = parts[:10]

    def num(s: str) -> float | None:
        try:
            return float(s.replace(",", "."))  # AppleScript uses the system's decimal mark
        except ValueError:
            return None

    duration_ms = num(dur)
    position = num(pos)
    volume = num(vol)
    return {
        "running": True,
        "state": {"playing": "PLAYING", "paused": "PAUSED"}.get(st, st.upper()),
        "title": name or None,
        "artist": artist or None,
        "album": album or None,
        "duration": round(duration_ms / 1000) if duration_ms else None,
        "position": round(position) if position is not None else None,
        "image": art or None,
        "image_small": small_image(art or None),
        "volume": round(volume / 100, 2) if volume is not None else None,
        "is_ad": track_id.startswith("spotify:ad:"),
        "shuffle": shuffle == "true",
        "can_skip": True,
        "app": "Spotify",
    }


def _osascript(script: str, timeout: float = 4) -> str:
    out = subprocess.run(["osascript", "-e", script], capture_output=True, text=True, timeout=timeout)
    if out.returncode != 0:
        err = out.stderr.strip()
        if "-1743" in err or "Not authorized" in err:
            raise PermissionError("macOS hasn't allowed Deskbar to control Spotify "
                                  "(System Settings > Privacy & Security > Automation)")
        raise OSError(err or "osascript failed")
    return out.stdout


def _spotify_running() -> bool:
    """Checked without AppleScript, so a closed Spotify is never opened or asked."""
    try:
        return subprocess.run(["pgrep", "-x", "Spotify"], capture_output=True, timeout=3).returncode == 0
    except (OSError, subprocess.SubprocessError):
        return False


class SpotifyMac:
    def __init__(self, cfg: dict[str, Any],
                 run: Callable[[str], str] = _osascript,
                 is_running: Callable[[], bool] = _spotify_running):
        self.cfg = cfg
        self.run = run
        self.is_running = is_running
        self._lock = threading.Lock()
        self.poke: Callable[[], None] = lambda: None

    @property
    def available(self) -> bool:
        return sys.platform == "darwin" and bool(self.cfg.get("enabled", True))

    def refresh(self) -> tuple[dict[str, Any], float]:
        if not self.is_running():
            return {"running": False, "state": None}, 10
        with self._lock:
            info = parse_status(self.run(STATUS_SCRIPT))
        return info, (3 if info.get("state") == "PLAYING" else 8)

    def control(self, action: str, value: float | None = None) -> dict[str, Any]:
        if not self.is_running():
            raise OSError("Spotify isn't open on this Mac")
        if action in COMMANDS:
            script = f'tell application "Spotify" to {COMMANDS[action]}'
        elif action == "volume":
            if value is None or not 0 <= value <= 1:
                raise ValueError("volume must be between 0 and 1")
            script = f'tell application "Spotify" to set sound volume to {round(value * 100)}'
        elif action in ("volume_up", "volume_down"):
            step = 10 if action == "volume_up" else -10
            script = ('tell application "Spotify" to set sound volume to '
                      f'(((sound volume) + ({step})) as integer)')
        else:
            raise ValueError(f"unknown Spotify action {action!r}")
        with self._lock:
            self.run(script)
        self.poke()
        return {"ok": True, "action": action}
