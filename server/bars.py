"""The bars that poll this server, and new firmware for them.

Every /api/state poll from the bar carries a short report header:

    X-Deskbar-Bar: fw=da1c7107b6f810ad;v=1.1;bat=4.05;rssi=-55;up=3600;ota=ok

Settings shows it (battery, Wi-Fi, which build it runs). When a newer build
exists in firmware/build/deskbar.bin, Settings offers to install it; the next
poll from a bar on another build gets {"install": id, "size", "sha256"} in its
state, and the bar fetches /api/firmware.bin?id=..., checks it and restarts
into it. A bar that fails a build (bad download, or it rolled back) says so in
its report and isn't offered that build again until a new one is made.
"""

from __future__ import annotations

import hashlib
import logging
import re
import struct
import threading
import time
from pathlib import Path
from typing import Any, Callable

log = logging.getLogger("deskbar.bars")

HEADER = "X-Deskbar-Bar"
SEEN_S = 600           # a bar counts as "here" if it polled in the last 10 minutes
PENDING_TTL_S = 1800   # an install request gives up after 30 minutes
APP_DESC_MAGIC = 0xABCD5432
PROJECT = "deskbar"

# 18650 cell under light load: volts -> percent
_CURVE = [(3.30, 0), (3.50, 5), (3.60, 10), (3.70, 25), (3.75, 35), (3.80, 45),
          (3.85, 55), (3.90, 63), (4.00, 77), (4.10, 90), (4.18, 100)]


def battery_percent(volts: float | None) -> int | None:
    if volts is None or volts < 2.5:
        return None  # no battery fitted, or not measured
    if volts <= _CURVE[0][0]:
        return 0
    for (v0, p0), (v1, p1) in zip(_CURVE, _CURVE[1:]):
        if volts <= v1:
            return round(p0 + (p1 - p0) * (volts - v0) / (v1 - v0))
    return 100


def wifi_quality(rssi: int | None) -> str | None:
    if rssi is None:
        return None
    return "strong" if rssi >= -60 else "good" if rssi >= -70 else "weak" if rssi >= -80 else "very weak"


def _num(v: str, lo: float, hi: float) -> float | None:
    try:
        x = float(v)
    except ValueError:
        return None
    return x if lo <= x <= hi else None


def parse_report(header: str | None) -> dict[str, Any] | None:
    """The bar's report header, checked field by field; unknown fields are ignored."""
    if not header:
        return None
    out: dict[str, Any] = {}
    for part in header[:400].split(";"):
        key, _, val = part.partition("=")
        key, val = key.strip(), val.strip()
        if key == "fw" and re.fullmatch(r"[0-9a-f]{8,64}", val):
            out["fw"] = val[:16]
        elif key == "v" and re.fullmatch(r"[0-9A-Za-z.+_-]{1,32}", val):
            out["version"] = val
        elif key == "bat" and (x := _num(val, 0, 6)) is not None:
            out["battery_v"] = round(x, 2)
        elif key == "rssi" and (x := _num(val, -127, 0)) is not None:
            out["rssi"] = int(x)
        elif key == "up" and (x := _num(val, 0, 10 ** 9)) is not None:
            out["uptime_s"] = int(x)
        elif key == "ota" and re.fullmatch(r"[a-z_]{1,24}", val):
            out["ota"] = val
        elif key == "bad" and re.fullmatch(r"[0-9a-f]{8,64}", val):
            out["bad_fw"] = val[:16]
    return out or None


def read_build(path: Path) -> dict[str, Any] | None:
    """What's in an ESP-IDF app image: its id (first 16 hex digits of the ELF
    SHA-256, the same id the bar reports), version and build time."""
    try:
        data = path.read_bytes()
    except OSError:
        return None
    if len(data) < 32 + 256 or data[0] != 0xE9:
        return None
    desc = data[32:32 + 256]  # image header (24) + first segment header (8), then esp_app_desc_t
    if struct.unpack("<I", desc[:4])[0] != APP_DESC_MAGIC:
        return None

    def text(a: int, b: int) -> str:
        return desc[a:b].split(b"\0")[0].decode("ascii", "replace")

    return {
        "id": desc[144:176].hex()[:16],
        "version": text(16, 48),
        "project": text(48, 80),
        "built": f"{text(96, 112)} {text(80, 96)}",
        "idf": text(112, 144),
        "size": len(data),
        "sha256": hashlib.sha256(data).hexdigest(),
    }


class Bars:
    def __init__(self, build_path: Path, clock: Callable[[], float] = time.time):
        self.build_path = build_path
        self._clock = clock
        self._lock = threading.Lock()
        self._bars: dict[str, dict[str, Any]] = {}
        self._pending: tuple[str, float] | None = None  # (build id, when asked)
        self._build_key: tuple[float, int] | None = None
        self._build: dict[str, Any] | None = None

    # -- the build on disk ---------------------------------------------------------
    def build(self) -> dict[str, Any] | None:
        try:
            st = self.build_path.stat()
        except OSError:
            self._build_key, self._build = None, None
            return None
        key = (st.st_mtime, st.st_size)
        if key != self._build_key:
            self._build_key, self._build = key, read_build(self.build_path)
        b = self._build
        return dict(b) if b and b["project"] == PROJECT else None

    def firmware(self, want_id: str) -> bytes | None:
        """The build's bytes, only if it's still the build with this id."""
        b = self.build()
        if not b or b["id"] != want_id:
            return None
        data = self.build_path.read_bytes()
        return data if hashlib.sha256(data).hexdigest() == b["sha256"] else None

    # -- bars ------------------------------------------------------------------------
    def seen(self, ip: str, report: dict[str, Any]) -> None:
        now = self._clock()
        with self._lock:
            bar = self._bars.setdefault(ip, {"ip": ip, "first_seen": now})
            before = bar.get("fw")
            bar.update(report, last_seen=now)
            if self._pending and report.get("fw") == self._pending[0] and before != report.get("fw"):
                log.info("the bar at %s is on the new firmware %s", ip, self._pending[0])
            if self._pending and all(b.get("fw") == self._pending[0] or now - b["last_seen"] > SEEN_S
                                     for b in self._bars.values()):
                self._pending = None

    def bars(self) -> list[dict[str, Any]]:
        now = self._clock()
        with self._lock:
            for ip in [ip for ip, b in self._bars.items() if now - b["last_seen"] > 24 * 3600]:
                del self._bars[ip]
            out = []
            for b in sorted(self._bars.values(), key=lambda b: -b["last_seen"]):
                ago = round(now - b["last_seen"])
                out.append({
                    "ip": b["ip"], "fw": b.get("fw"), "version": b.get("version"),
                    "battery_v": b.get("battery_v"), "battery_pct": battery_percent(b.get("battery_v")),
                    "rssi": b.get("rssi"), "wifi": wifi_quality(b.get("rssi")),
                    "uptime_s": b.get("uptime_s"), "ota": b.get("ota"), "bad_fw": b.get("bad_fw"),
                    "last_seen_s": ago, "online": ago <= 30,
                })
            return out

    # -- installing a build ------------------------------------------------------------
    def pending(self) -> str | None:
        with self._lock:
            if self._pending and self._clock() - self._pending[1] > PENDING_TTL_S:
                log.info("gave up waiting for the bar to install %s", self._pending[0])
                self._pending = None
            return self._pending[0] if self._pending else None

    def action(self, action: str) -> dict[str, Any]:
        if action == "cancel":
            with self._lock:
                self._pending = None
            return self.view()
        if action != "install":
            raise ValueError(f"unknown action {action!r}")
        b = self.build()
        if not b:
            raise ValueError("no firmware build found: run idf.py build in the firmware folder")
        with self._lock:
            self._pending = (b["id"], self._clock())
        log.info("offering firmware %s (%s, built %s) to the bar", b["id"], b["version"], b["built"])
        return self.view()

    def offer(self, report: dict[str, Any] | None) -> dict[str, Any] | None:
        """The install instruction for this bar's state, if it should update."""
        pid = self.pending()
        if not pid or not report or not report.get("fw") or report["fw"] == pid or report.get("bad_fw") == pid:
            return None
        b = self.build()
        if not b or b["id"] != pid:
            return None
        return {"install": pid, "version": b["version"], "size": b["size"], "sha256": b["sha256"]}

    def view(self) -> dict[str, Any]:
        return {"bars": self.bars(), "build": self.build(), "pending": self.pending()}
