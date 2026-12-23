"""The Google Home (or any Cast speaker): now playing, controls, chimes."""

from __future__ import annotations

import logging
import threading
import time
from typing import Any, Callable

from .. import cast

log = logging.getLogger("deskbar")

# Spotify serves the same cover at several sizes; the 640px default is too big
# for the bar to decode, the 64px one is perfect.
SPOTIFY_SIZES = ("ab67616d0000b273", "ab67616d00001e02", "ab67616d00004851")


def small_image(url: str | None) -> str | None:
    if not url:
        return None
    for big in SPOTIFY_SIZES[:2]:
        if big in url:
            return url.replace(big, SPOTIFY_SIZES[2])
    return url


class Speaker:
    def __init__(self, cfg: dict[str, Any], base_url: Callable[[], str | None],
                 discover: Callable[[], list[dict[str, str]]] = cast.discover):
        self.cfg = cfg
        self.base_url = base_url
        self._discover = discover
        self.host: str | None = cfg.get("host") or None
        self.name: str | None = cfg.get("name") or None
        self.model: str | None = None
        self.devices: list[dict[str, str]] = []
        self._last_discover = 0.0
        self._lock = threading.Lock()
        self.poke: Callable[[], None] = lambda: None
        self.last_chime: dict[str, Any] | None = None

    # -- finding the speaker -------------------------------------------------
    def find(self, force: bool = False) -> str | None:
        if self.cfg.get("host") and not force:
            return self.host
        if self.host and not force:
            return self.host
        if time.time() - self._last_discover < 60 and not force:
            return self.host
        self._last_discover = time.time()
        self.devices = self._discover()
        want = (self.cfg.get("name") or "").strip().lower()
        pick = None
        for d in self.devices:
            if not d.get("host"):
                continue
            if want and want in (d.get("name") or "").lower():
                pick = d
                break
            if pick is None:
                pick = d
        if pick:
            self.host, self.name, self.model = pick["host"], pick.get("name"), pick.get("model")
        return self.host

    # -- feed ----------------------------------------------------------------
    def refresh(self) -> tuple[dict[str, Any], float]:
        host = self.find()
        if not host:
            return {"online": False, "found": False, "name": None}, 60
        try:
            info = cast.now_playing(host)
        except (OSError, cast.CastError) as e:
            # The speaker may have a new IP after a router restart: look again next time.
            if not self.cfg.get("host"):
                self.host = None
            raise cast.CastError(f"speaker not answering ({e})") from e
        info["name"] = self.name
        info["model"] = self.model
        info["found"] = True
        info["image_small"] = small_image(info.get("image"))
        info["chimes"] = self.chimes_status()
        playing = info.get("state") in ("PLAYING", "BUFFERING")
        return info, (3 if playing else 10)

    def chimes_status(self) -> dict[str, Any]:
        if not self.cfg.get("chimes", True):
            return {"enabled": False, "reason": "turned off in config"}
        if not self.base_url():
            return {"enabled": False, "reason": "start the server with --lan so the speaker can fetch sounds"}
        return {"enabled": True, "only_when_idle": bool(self.cfg.get("chimes_only_when_idle", True))}

    # -- control -------------------------------------------------------------
    def control(self, action: str, value: float | None = None) -> dict[str, Any]:
        host = self.find()
        if not host:
            raise cast.CastError("no speaker found on the network")
        with self._lock:
            result = cast.control(host, action, value)
        self.poke()
        return result

    def chime(self, name: str, force: bool = False) -> dict[str, Any]:
        """Play one of the generated chimes. Never interrupts music unless allowed."""
        status = self.chimes_status()
        if not status["enabled"]:
            return {"ok": False, "skipped": True, "reason": status["reason"]}
        if not force and name not in (self.cfg.get("chime_events") or []):
            return {"ok": False, "skipped": True, "reason": f"{name} chimes are off"}
        host = self.find()
        if not host:
            return {"ok": False, "skipped": True, "reason": "no speaker found"}
        url = f"{self.base_url()}/sounds/{name}.wav"
        only_idle = bool(self.cfg.get("chimes_only_when_idle", True)) and not force
        try:
            with self._lock:
                result = cast.play_url(host, url, "audio/wav", title=f"Deskbar: {name}", only_if_idle=only_idle)
        except (OSError, cast.CastError) as e:
            result = {"ok": False, "error": str(e)}
        self.last_chime = {"name": name, "at": round(time.time()), **result}
        log.info("chime %s: %s", name, result)
        self.poke()
        return result

    def chime_async(self, name: str) -> None:
        threading.Thread(target=self.chime, args=(name,), daemon=True, name=f"chime-{name}").start()
