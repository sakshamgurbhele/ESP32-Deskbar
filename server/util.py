"""Small shared helpers: HTTP fetching, time, and a background refresher."""

from __future__ import annotations

import gzip
import json
import logging
import threading
import time
import urllib.error
import urllib.request
import zlib
from datetime import datetime, timezone
from typing import Any, Callable

log = logging.getLogger("deskbar")

USER_AGENT = "Deskbar/0.1 (desk display hub)"


class FetchError(Exception):
    """A fetch that failed. ``status`` is the HTTP status (None if the server
    wasn't reached); ``retry_after`` is how many seconds a 429 or 503 asked us
    to wait, when it said."""

    def __init__(self, message: str, status: int | None = None, retry_after: float | None = None):
        super().__init__(message)
        self.status = status
        self.retry_after = retry_after


def _retry_after(headers: Any) -> float | None:
    """Seconds to wait from Retry-After (seconds only) or X-RateLimit-Reset."""
    for name in ("Retry-After", "X-RateLimit-Reset"):
        value = (headers.get(name) if headers is not None else None) or ""
        try:
            secs = float(value.split(",")[0].strip())
        except ValueError:
            continue
        if 0 <= secs <= 7 * 86400:
            return secs
    return None


def http_get(url: str, timeout: float = 10.0, headers: dict[str, str] | None = None,
             max_bytes: int = 8 << 20) -> bytes:
    """GET a URL and return the (decompressed) body."""
    req = urllib.request.Request(url, headers={
        "User-Agent": USER_AGENT,
        "Accept-Encoding": "gzip, deflate",
        **(headers or {}),
    })
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            raw = resp.read(max_bytes + 1)
            enc = (resp.headers.get("Content-Encoding") or "").lower()
    except urllib.error.HTTPError as e:
        wait = _retry_after(e.headers) if e.code in (429, 503) else None
        raise FetchError(f"HTTP {e.code} from {_host(url)}", e.code, wait) from e
    except (urllib.error.URLError, TimeoutError, OSError) as e:
        raise FetchError(f"can't reach {_host(url)}: {getattr(e, 'reason', e)}") from e
    if len(raw) > max_bytes:
        raise FetchError(f"response from {_host(url)} is too large")
    if enc == "gzip" or raw[:2] == b"\x1f\x8b":
        raw = gzip.decompress(raw)
    elif enc == "deflate":
        raw = zlib.decompress(raw)
    return raw


def http_json(url: str, timeout: float = 10.0, headers: dict[str, str] | None = None) -> Any:
    body = http_get(url, timeout, {"Accept": "application/json", **(headers or {})})
    try:
        return json.loads(body)
    except json.JSONDecodeError as e:
        raise FetchError(f"bad JSON from {_host(url)}") from e


def _host(url: str) -> str:
    return url.split("/")[2] if "//" in url else url


def utcnow() -> datetime:
    return datetime.now(timezone.utc)


def iso(dt: datetime | None) -> str | None:
    if dt is None:
        return None
    if dt.tzinfo is None:
        dt = dt.replace(tzinfo=timezone.utc)
    return dt.astimezone(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def parse_iso(s: str | None) -> datetime | None:
    """Parse ESPN/Open-Meteo style ISO strings ("2027-01-02T20:00Z")."""
    if not s:
        return None
    s = s.strip()
    if s.endswith("Z"):
        s = s[:-1] + "+00:00"
    try:
        dt = datetime.fromisoformat(s)
    except ValueError:
        return None
    return dt


class Feed:
    """Holds the latest data for one source and refreshes it in a thread.

    ``fetch`` returns ``(data, next_interval_seconds)``. On error the last good
    data is kept, the error is recorded, and the retry interval backs off.
    """

    def __init__(self, name: str, fetch: Callable[[], tuple[Any, float]],
                 enabled: bool = True, min_backoff: float = 15, max_backoff: float = 600):
        self.name = name
        self._fetch = fetch
        self.enabled = enabled
        self.data: Any = None
        self.error: str | None = None
        self.updated: float | None = None
        self._lock = threading.Lock()
        self._wake = threading.Event()
        self._stop = threading.Event()
        self._fails = 0
        self._min_backoff = min_backoff
        self._max_backoff = max_backoff
        self._thread: threading.Thread | None = None
        self._gen = 0  # bumped by replace(), so a fetch that was already running can't store stale data

    def refresh(self) -> float:
        """Fetch once now. Returns the number of seconds until the next fetch."""
        with self._lock:
            gen, fetch = self._gen, self._fetch
        try:
            data, interval = fetch()
        except Exception as e:  # noqa: BLE001 - a feed must never kill the server
            with self._lock:
                if gen != self._gen:
                    return 0
                self._fails += 1
                self.error = str(e) or e.__class__.__name__
                fails = self._fails
            log.warning("%s: %s", self.name, self.error)
            return min(self._max_backoff, self._min_backoff * (2 ** min(fails - 1, 6)))
        with self._lock:
            if gen != self._gen:
                return 0
            self._fails = 0
            self.data = data
            self.error = None
            self.updated = time.time()
        return interval

    def replace(self, fetch: Callable[[], tuple[Any, float]], enabled: bool | None = None) -> None:
        """Swap in a new fetch function (settings changed) and refresh straight away."""
        with self._lock:
            self._gen += 1
            self._fetch = fetch
            self.data = None
            self.error = None
            self.updated = None
            self._fails = 0
            if enabled is not None:
                self.enabled = enabled
        if self.enabled and self._thread is None and self._started:
            self.start()
        self.poke()

    def snapshot(self) -> dict[str, Any]:
        with self._lock:
            return {
                "data": self.data,
                "error": self.error,
                "updated": iso(datetime.fromtimestamp(self.updated, timezone.utc)) if self.updated else None,
            }

    def poke(self) -> None:
        """Ask for a refresh as soon as possible."""
        self._wake.set()

    _started = False

    def start(self) -> None:
        self._started = True
        if not self.enabled or self._thread:
            return
        self._thread = threading.Thread(target=self._run, name=f"feed-{self.name}", daemon=True)
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()
        self._wake.set()

    def _run(self) -> None:
        while not self._stop.is_set():
            wait = self.refresh() if self.enabled else 3600
            self._wake.wait(timeout=max(1.0, wait))
            self._wake.clear()
