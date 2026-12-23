"""Deskbar server: one JSON endpoint for the bar, plus the simulator page.

    GET  /api/state            everything the bar draws (poll every 2-5 s)
    POST /api/claude           Claude Code hook events (stdin JSON of the hook)
    POST /api/timer            {"action": "start|pause|resume|toggle|skip|reset|face_down|face_up", "minutes"?: n}
    POST /api/pet              {"action": "feed|pet|play"}
    POST /api/speaker          {"action": "toggle|play|pause|next|prev|volume|volume_up|volume_down|mute|unmute|chime", "value"?: n}
    POST /api/music            same actions, sent to whatever "music" in /api/state is showing
    POST /api/spotify          {"action": "toggle|play|pause|next|prev|volume|volume_up|volume_down", "value"?: 0-1}
    POST /api/alert            {"kind": "test"} shows a test pop-up
    GET  /api/settings         what the settings page edits (no secrets)
    POST /api/settings         change some of it; saved to config.local.json
    GET  /api/search/teams?q=  find a club or country (ESPN)
    GET  /api/search/places?q= find a town for weather and planes (Open-Meteo)
    POST /api/pair             a bar without the token asks to pair -> {"id", "code"} (no token needed)
    GET  /api/pair?id=         the bar asks how it went -> pending | approved (+ token, once) | denied
    GET  /api/pair/pending     codes waiting for an answer (Settings shows them)
    GET  /api/hello?nonce=     proves this server knows the token without sending it (the bar checks
                               this before sending its token to an address it found by itself)
    POST /api/pair/decide      {"code": "4821", "allow": true}
    GET  /api/bars             the bars polling this server (battery, Wi-Fi, firmware) and the newest build
    POST /api/firmware         {"action": "install|cancel"}: offer firmware/build/deskbar.bin to the bar
    GET  /api/firmware.bin?id= that build, for the bar to install (token needed like any /api call)
    GET  /sounds/<name>.wav    chimes, fetched by the Google Home
    GET  /                     the bar simulator

Security: binds to 127.0.0.1 unless started with --lan. In LAN mode every
/api request from another machine needs the token (X-Deskbar-Token header or
?token=). POSTs must be application/json, which stops other web pages in your
browser from poking the API, and the Host header is checked to block DNS
rebinding. The two /api/pair calls a new bar makes need no token, but they only
hand the token over after someone at the Mac presses Allow for the code the bar
shows (see pairing.py).
"""

from __future__ import annotations

import hmac
import ipaddress
import json
import logging
import mimetypes
import secrets
import socket
import threading
import time
from datetime import datetime, timezone
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any
from urllib.parse import parse_qs, urlsplit
from zoneinfo import ZoneInfo

from . import config as config_mod
from . import settings as settings_mod
from . import sounds
from .cast import CastError
from .feeds.calendar_ics import Calendar
from .feeds.football import Football
from .feeds.planes import Planes
from .feeds.speaker import Speaker
from .feeds.spotify_mac import SpotifyMac
from .feeds.weather import Weather
from .bars import HEADER as BAR_HEADER
from .bars import Bars, parse_report
from .pairing import Pairing, PairingError
from .search import Search
from .state import Alerts, ClaudeLight, FocusTimer, Pet
from .util import Feed, FetchError, iso, parse_iso

log = logging.getLogger("deskbar")

MAX_BODY = 64 * 1024
mimetypes.add_type("application/manifest+json", ".webmanifest")
VERSION = "0.1.0"


def lan_ip() -> str | None:
    """The Mac's address on the local network (no packets are sent)."""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("10.255.255.255", 1))
        ip = s.getsockname()[0]
        return None if ip.startswith("127.") else ip
    except OSError:
        return None
    finally:
        s.close()


class Deskbar:
    """Owns the feeds and local state; the HTTP layer only calls into this."""

    def __init__(self, cfg: dict[str, Any], root: Path, lan: bool = False,
                 token: str | None = None, offline: bool = False):
        self.cfg = cfg
        self.root = root
        self.lan = lan
        self.token = token
        self.offline = offline
        self.started = time.time()
        self.data_dir = root / "data"
        self.data_dir.mkdir(exist_ok=True)
        self.lan_address = lan_ip() if lan else None

        self.alerts = Alerts()
        self.pairing = Pairing(lambda: self.token, on_request=self._on_pair_request)
        self.bars = Bars(root / "firmware" / "build" / "deskbar.bin")
        self.claude = ClaudeLight(self.alerts, done_fade_s=cfg["claude"]["done_fades_after_min"] * 60)
        self.timer = FocusTimer(self.alerts, cfg["focus"]["work_min"], cfg["focus"]["break_min"])
        self.timer.flip = bool(cfg["focus"].get("flip", True))
        self.pet = Pet(cfg["pet"].get("kind", "cat"), cfg["pet"].get("name", "Mochi"),
                       path=self.data_dir / "pet.json")

        loc = cfg["location"]
        tz = cfg["timezone"]
        self.football = Football(cfg["football"], tz, self._on_football)
        self.planes = Planes(cfg["planes"], loc["lat"], loc["lon"])
        self.weather = Weather(loc["lat"], loc["lon"])
        self.calendar = Calendar(cfg["calendar"], tz)
        self.speaker = Speaker(cfg["speaker"], self.base_url)
        self.spotify = SpotifyMac(cfg["spotify"])

        live = not offline
        self.feeds: dict[str, Feed] = {
            "football": Feed("football", self.football.refresh, enabled=live),
            "planes": Feed("planes", self.planes.refresh, enabled=live),
            "weather": Feed("weather", self.weather.refresh, enabled=live and cfg["weather"].get("enabled", True)),
            "calendar": Feed("calendar", self.calendar.refresh, enabled=live and self.calendar.active),
            "speaker": Feed("speaker", self.speaker.refresh, enabled=live and cfg["speaker"].get("enabled", True),
                            min_backoff=10, max_backoff=120),
        }
        self.speaker.poke = self.feeds["speaker"].poke
        self.feeds["spotify"] = Feed("spotify", self.spotify.refresh, enabled=live and self.spotify.available,
                                     min_backoff=10, max_backoff=120)
        self.spotify.poke = self.feeds["spotify"].poke

        self.search = Search()
        self._settings_lock = threading.Lock()
        self._meeting_alerted: set[str] = set()
        self._stop = threading.Event()
        self.alerts.listeners.append(self._on_alert)
        self.timer.on_complete.append(lambda what: what == "work_done" and self.pet.cheer("focus"))

    # -- wiring ----------------------------------------------------------------
    def base_url(self) -> str | None:
        if self.lan and self.lan_address:
            return f"http://{self.lan_address}:{self.cfg['port']}"
        return None

    def _on_football(self, ev: dict[str, Any]) -> None:
        if ev["type"] != "goal":
            return
        who = f"{ev['player']} {ev['minute']}" if ev.get("player") else ""
        title = f"GOAL! {ev['team']}" if ev.get("for_you") is not False else f"Goal for {ev['team']}"
        self.alerts.push("goal" if ev.get("for_you") is not False else "goal_against", title,
                         " · ".join(x for x in (ev["score"], who) if x), screen="football", ttl=25)
        if ev.get("for_you") is not False:
            self.pet.cheer("goal")

    def _on_alert(self, alert: dict[str, Any]) -> None:
        kind = alert["kind"]
        if kind == "claude_done":
            self.pet.cheer("claude_done")
        if kind in sounds.CHIMES and self.feeds["speaker"].enabled:
            self.speaker.chime_async(kind)

    def start(self) -> None:
        for feed in self.feeds.values():
            feed.start()
        threading.Thread(target=self._ticker, name="ticker", daemon=True).start()

    def stop(self) -> None:
        self._stop.set()
        for feed in self.feeds.values():
            feed.stop()

    def _ticker(self) -> None:
        while not self._stop.wait(5):
            try:
                self.timer.tick()
                self.check_meetings()
            except Exception:  # noqa: BLE001
                log.exception("ticker")

    def check_meetings(self, now: datetime | None = None) -> None:
        now = now or datetime.now(timezone.utc)
        data = self.feeds["calendar"].data or {}
        lead = float(self.cfg["calendar"].get("alert_minutes", 5)) * 60
        for ev in data.get("events") or []:
            if ev.get("all_day") or ev.get("free"):
                continue
            start = parse_iso(ev["start"])
            if not start:
                continue
            secs = (start - now).total_seconds()
            key = f"{ev['title']}|{ev['start']}"
            if 0 < secs <= lead and key not in self._meeting_alerted:
                self._meeting_alerted.add(key)
                mins = max(1, round(secs / 60))
                self.alerts.push("meeting", ev["title"], f"in {mins} min" + (f" · {ev['location']}" if ev.get("location") else ""),
                                 screen="calendar", ttl=60)
        if len(self._meeting_alerted) > 200:
            self._meeting_alerted = set(list(self._meeting_alerted)[-100:])

    # -- settings ----------------------------------------------------------------
    def update_settings(self, body: dict[str, Any]) -> dict[str, Any]:
        """Check, save and apply settings from the page, without a restart."""
        with self._settings_lock:
            changes = settings_mod.validate(body, self.cfg)
            if changes:
                settings_mod.save(self.root, changes)
                new = config_mod.load(self.root)
                new["port"] = self.cfg["port"]  # the server keeps listening where it is
                self._apply(new, set(changes))
            return {"ok": True, "settings": settings_mod.view(self.cfg)}

    def _apply(self, new: dict[str, Any], changed: set[str]) -> None:
        old, self.cfg = self.cfg, new
        live = not self.offline
        tz = new["timezone"]
        tz_changed = tz != old["timezone"]
        loc = new["location"]
        if "football" in changed or tz_changed:
            self.football = Football(new["football"], tz, self._on_football)
            self.feeds["football"].replace(self.football.refresh)
        if "location" in changed or "planes" in changed:
            self.planes = Planes(new["planes"], loc["lat"], loc["lon"])
            self.feeds["planes"].replace(self.planes.refresh)
        if "location" in changed or "weather" in changed:
            self.weather = Weather(loc["lat"], loc["lon"])
            self.feeds["weather"].replace(self.weather.refresh, enabled=live and new["weather"].get("enabled", True))
        if "calendar" in changed or tz_changed:
            self.calendar = Calendar(new["calendar"], tz)
            self.feeds["calendar"].replace(self.calendar.refresh, enabled=live and self.calendar.active)
            self._meeting_alerted.clear()
        if "speaker" in changed:
            self.speaker = Speaker(new["speaker"], self.base_url)
            self.speaker.poke = self.feeds["speaker"].poke
            self.feeds["speaker"].replace(self.speaker.refresh)
        if "spotify" in changed:
            self.spotify = SpotifyMac(new["spotify"])
            self.spotify.poke = self.feeds["spotify"].poke
            self.feeds["spotify"].replace(self.spotify.refresh, enabled=live and self.spotify.available)
        if "pet" in changed:
            self.pet.kind = new["pet"]["kind"]
            self.pet.name = new["pet"]["name"]
        if "focus" in changed:
            self.timer.work_s = new["focus"]["work_min"] * 60
            self.timer.break_s = new["focus"]["break_min"] * 60
            self.timer.flip = bool(new["focus"].get("flip", True))
        log.info("settings changed: %s", ", ".join(sorted(changed)))

    # -- music: one view over the Google Home and Spotify on this Mac ----------
    MUSIC_FIELDS = ("state", "title", "artist", "album", "image", "image_small", "position", "duration",
                    "volume", "muted", "app", "can_skip", "is_ad")

    def music(self) -> dict[str, Any]:
        """Whichever source is actually playing, so the bar has one Music screen.

        The speaker wins while it plays (that's what the room hears), then
        Spotify on the Mac, then whatever is paused.
        """
        sp = self.feeds["speaker"].snapshot()["data"] or {}
        mac = self.feeds["spotify"].snapshot()["data"] or {}
        sp_found = bool(sp.get("found"))
        mac_on = bool(mac.get("running"))
        if sp_found and sp.get("state") in ("PLAYING", "BUFFERING"):
            src = "speaker"
        elif mac_on and mac.get("state") == "PLAYING":
            src = "spotify"
        elif sp_found and sp.get("title"):
            src = "speaker"
        elif mac_on and mac.get("title"):
            src = "spotify"
        elif sp_found:
            src = "speaker"
        else:
            src = None
        d = sp if src == "speaker" else mac if src == "spotify" else {}
        where = (sp.get("name") or "Speaker") if src == "speaker" else "Spotify on this Mac" if src == "spotify" else None
        return {"source": src, "where": where, **{k: d.get(k) for k in self.MUSIC_FIELDS}}

    def music_control(self, action: str, value: float | None) -> dict[str, Any]:
        src = self.music()["source"]
        if src == "spotify":
            return self.spotify.control(action, value)
        if src == "speaker":
            return self.speaker.control(action, value)
        raise CastError("nothing to control: no speaker found and Spotify isn't open")

    # -- read model ------------------------------------------------------------
    def _on_pair_request(self, item: dict[str, Any]) -> None:
        log.info("a bar at %s wants to pair: code %s. Allow it in Settings: http://localhost:%s/settings.html",
                 item["ip"], item["code"], self.cfg["port"])
        self.alerts.push("pair", f"Pair a bar? Code {item['code']}", "Allow it in Settings on this Mac", "home")

    def state(self, since: int = 0, bar: dict[str, Any] | None = None) -> dict[str, Any]:
        now = datetime.now(timezone.utc)
        feeds = {name: feed.snapshot() for name, feed in self.feeds.items()}
        cal = feeds["calendar"]
        if cal["data"]:
            for ev in cal["data"].get("events") or []:
                start = parse_iso(ev["start"])
                end = parse_iso(ev["end"])
                ev["in_min"] = round((start - now).total_seconds() / 60) if start else None
                ev["now"] = bool(start and end and start <= now < end)
        elif not self.calendar.configured:
            cal["data"] = {"configured": False, "events": [], "holidays": []}
        return {
            "v": 1,
            "now": iso(now),
            "epoch": round(time.time()),
            # The bar has no time zone database: give it today's offset (changes with summer time).
            "tz_offset_s": int(now.astimezone(ZoneInfo(self.cfg["timezone"])).utcoffset().total_seconds()),
            "config": config_mod.public_view(self.cfg),
            "alerts": self.alerts.recent(since),
            "pairing": self.pairing.pending(),
            "firmware": self.bars.offer(bar),
            "claude": self.claude.summary(),
            "timer": self.timer.status(),
            "pet": self.pet.status(),
            "music": self.music(),
            **feeds,
        }

    def health(self) -> dict[str, Any]:
        return {
            "ok": True,
            "version": VERSION,
            "uptime_s": round(time.time() - self.started),
            "lan": self.lan,
            "address": self.base_url(),
            "feeds": {n: {"enabled": f.enabled, "error": f.error, "updated": f.snapshot()["updated"]}
                      for n, f in self.feeds.items()},
        }

    # -- write model -------------------------------------------------------------
    def post(self, path: str, body: dict[str, Any]) -> dict[str, Any]:
        if path == "/api/claude":
            return self.claude.handle(body)
        if path == "/api/timer":
            minutes = body.get("minutes")
            return self.timer.action(str(body.get("action", "")), float(minutes) if minutes else None)
        if path == "/api/pair/decide":
            return self.pairing.decide(str(body.get("code", "")), body.get("allow") is True)
        if path == "/api/firmware":
            return self.bars.action(str(body.get("action", "")))
        if path == "/api/pet":
            return self.pet.action(str(body.get("action", "")))
        if path == "/api/speaker":
            action = str(body.get("action", ""))
            if action == "chime":
                name = str(body.get("sound", "test"))
                if name not in sounds.CHIMES:
                    raise ValueError(f"unknown sound {name!r}")
                return self.speaker.chime(name, force=True)
            value = body.get("value")
            return self.speaker.control(action, float(value) if value is not None else None)
        if path == "/api/music":
            value = body.get("value")
            return self.music_control(str(body.get("action", "")), float(value) if value is not None else None)
        if path == "/api/spotify":
            value = body.get("value")
            return self.spotify.control(str(body.get("action", "")), float(value) if value is not None else None)
        if path == "/api/alert":
            kind = str(body.get("kind", "test"))[:32]
            return self.alerts.push(kind, str(body.get("title", "Hello from Deskbar"))[:60],
                                    str(body.get("body", ""))[:120], screen=body.get("screen"))
        if path == "/api/settings":
            return self.update_settings(body)
        if path == "/api/refresh":
            name = str(body.get("feed", ""))
            if name not in self.feeds:
                raise ValueError(f"unknown feed {name!r}")
            self.feeds[name].poke()
            return {"ok": True}
        raise LookupError(path)


# ------------------------------------------------------------------------------
# HTTP
# ------------------------------------------------------------------------------

class Handler(BaseHTTPRequestHandler):
    server_version = "Deskbar/" + VERSION
    app: Deskbar  # set on the class by make_server
    web_dir: Path
    allowed_hosts: set[str]

    def log_message(self, fmt: str, *args: Any) -> None:  # quieter than the default
        log.debug("%s - %s", self.client_address[0], fmt % args)

    # -- helpers -------------------------------------------------------------
    def _send(self, code: int, body: bytes, ctype: str = "application/json",
              extra: dict[str, str] | None = None) -> None:
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def _json(self, code: int, obj: Any) -> None:
        self._send(code, json.dumps(obj, separators=(",", ":"), default=str).encode())

    def _error(self, code: int, msg: str) -> None:
        self._json(code, {"ok": False, "error": msg})

    def _is_local(self) -> bool:
        try:
            return ipaddress.ip_address(self.client_address[0]).is_loopback
        except ValueError:
            return False

    def _host_name(self) -> str:
        host = (self.headers.get("Host") or "").strip().lower()
        if host.startswith("["):
            return host.split("]")[0] + "]"
        return host.rsplit(":", 1)[0] if ":" in host else host

    def _host_ok(self) -> bool:
        return self._host_name() in self.allowed_hosts

    def _token_ok(self, query: dict[str, list[str]]) -> bool:
        if self._is_local():
            return True
        expected = self.app.token
        if not expected:
            return False
        given = self.headers.get("X-Deskbar-Token") or (query.get("token") or [""])[0]
        return hmac.compare_digest(given.encode(), expected.encode())

    # -- routing -------------------------------------------------------------
    def do_HEAD(self) -> None:
        self.do_GET()

    def do_GET(self) -> None:
        url = urlsplit(self.path)
        query = parse_qs(url.query)
        if not self._host_ok():
            return self._error(421, "unexpected Host header")
        path = url.path
        if path == "/api/hello":
            nonce = (query.get("nonce") or [""])[0]
            if not self.app.token:
                return self._error(404, "not in LAN mode")
            if not (16 <= len(nonce) <= 64) or not all(c in "0123456789abcdef" for c in nonce):
                return self._error(400, "nonce must be 16-64 hex digits")
            return self._json(200, {"v": 1, "proof": hello_proof(self.app.token, nonce, self._host_name())})
        if path == "/api/pair":  # a bar without the token yet; it only learns it once someone allows it
            try:
                return self._json(200, self.app.pairing.poll((query.get("id") or [""])[0]))
            except LookupError:
                return self._error(404, "no such pairing request (it may have expired)")
        if path.startswith("/api/"):
            if not self._token_ok(query):
                return self._error(401, "token required")
            if path == "/api/pair/pending":
                return self._json(200, {"pending": self.app.pairing.pending()})
            if path == "/api/state":
                since = int((query.get("since") or ["0"])[0] or 0)
                report = parse_report(self.headers.get(BAR_HEADER))
                if report:
                    self.app.bars.seen(self.client_address[0], report)
                return self._json(200, self.app.state(since, report))
            if path == "/api/bars":
                return self._json(200, self.app.bars.view())
            if path == "/api/firmware.bin":
                data = self.app.bars.firmware((query.get("id") or [""])[0])
                if data is None:
                    return self._error(409, "that build isn't the current one any more")
                return self._send(200, data, "application/octet-stream")
            if path == "/api/health":
                return self._json(200, self.app.health())
            if path == "/api/speakers":
                self.app.speaker.find(force=True)
                return self._json(200, {"devices": self.app.speaker.devices, "using": self.app.speaker.host})
            if path == "/api/settings":
                return self._json(200, settings_mod.view(self.app.cfg))
            if path in ("/api/search/teams", "/api/search/places"):
                q = (query.get("q") or [""])[0]
                try:
                    found = (self.app.search.teams(q) if path.endswith("teams") else self.app.search.places(q))
                except (FetchError, OSError, ValueError) as e:
                    return self._error(502, f"search failed: {e}")
                return self._json(200, {"results": found})
            return self._error(404, "not found")
        if path.startswith("/sounds/") and path.endswith(".wav"):
            data = sounds.get(path[len("/sounds/"):-4])
            if data is None:
                return self._error(404, "no such sound")
            return self._send(200, data, "audio/wav", {"Cache-Control": "max-age=3600"})
        return self._static(path)

    def do_POST(self) -> None:
        url = urlsplit(self.path)
        query = parse_qs(url.query)
        if not self._host_ok():
            return self._error(421, "unexpected Host header")
        pairing = url.path == "/api/pair"
        if not pairing and not self._token_ok(query):
            return self._error(401, "token required")
        ctype = (self.headers.get("Content-Type") or "").split(";")[0].strip().lower()
        if ctype != "application/json":
            return self._error(415, "send JSON with Content-Type: application/json")
        origin = self.headers.get("Origin")
        if origin and urlsplit(origin).netloc.lower() != (self.headers.get("Host") or "").lower():
            return self._error(403, "cross-origin request refused")
        try:
            length = int(self.headers.get("Content-Length") or 0)
        except ValueError:
            return self._error(400, "bad Content-Length")
        if length > MAX_BODY:
            return self._error(413, "body too large")
        raw = self.rfile.read(length) if length else b"{}"
        try:
            body = json.loads(raw or b"{}")
        except json.JSONDecodeError:
            return self._error(400, "body is not valid JSON")
        if not isinstance(body, dict):
            return self._error(400, "body must be a JSON object")
        if pairing:
            try:
                return self._json(200, self.app.pairing.request(str(body.get("name", "")), self.client_address[0]))
            except PairingError as e:
                return self._error(429, str(e))
        try:
            result = self.app.post(url.path, body)
        except LookupError:
            return self._error(404, "not found")
        except ValueError as e:
            return self._error(400, str(e))
        except (CastError, OSError) as e:
            return self._error(502, str(e))
        self._json(200, result)

    def _static(self, path: str) -> None:
        if path in ("", "/"):
            path = "/index.html"
        rel = path.lstrip("/")
        target = (self.web_dir / rel).resolve()
        if self.web_dir not in target.parents or not target.is_file():
            return self._error(404, "not found")
        ctype = mimetypes.guess_type(target.name)[0] or "application/octet-stream"
        if ctype.startswith("text/") or ctype in ("application/javascript", "application/json"):
            ctype += "; charset=utf-8"
        self._send(200, target.read_bytes(), ctype)


def hello_proof(token: str, nonce: str, host: str) -> str:
    """HMAC-SHA256 of the bar's nonce and the address it used, keyed with the token.
    Tied to the address so a look-alike server can't pass on this server's answer:
    the Host check only lets this server's own names through."""
    msg = f"deskbar-hello|{nonce}|{host}".encode()
    return hmac.new(token.encode(), msg, "sha256").hexdigest()


def make_server(app: Deskbar, host: str, port: int) -> ThreadingHTTPServer:
    allowed = {"localhost", "127.0.0.1", "[::1]"}
    if app.lan:
        allowed.add(socket.gethostname().lower())
        name = socket.gethostname().lower()
        allowed.add(name if name.endswith(".local") else name + ".local")
        if app.lan_address:
            allowed.add(app.lan_address)
    handler = type("DeskbarHandler", (Handler,), {
        "app": app,
        "web_dir": (app.root / "web").resolve(),
        "allowed_hosts": allowed,
    })
    srv = ThreadingHTTPServer((host, port), handler)
    srv.daemon_threads = True
    return srv


def load_or_create_token(app_root: Path, configured: str | None) -> str:
    if configured:
        return configured
    path = app_root / "data" / "token"
    path.parent.mkdir(exist_ok=True)
    if path.exists():
        tok = path.read_text().strip()
        if tok:
            return tok
    tok = secrets.token_urlsafe(18)
    path.write_text(tok)
    path.chmod(0o600)
    return tok
