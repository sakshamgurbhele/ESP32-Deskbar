"""Minimal Google Cast (CASTV2) client, standard library only.

Talks to a Google Home / Nest / Chromecast on port 8009 over TLS. Each message
is a 4-byte big-endian length followed by a protobuf ``CastMessage``; the
payload itself is JSON. Only the handful of protobuf fields Cast uses are
encoded by hand here, so there is no dependency on ``protobuf``.

Used by the Deskbar server to show what the speaker is playing, change its
volume, pause/resume, and (optionally) play a short alert sound.
"""

from __future__ import annotations

import json
import shutil
import socket
import ssl
import struct
import subprocess
import time
from typing import Any

NS_CONNECTION = "urn:x-cast:com.google.cast.tp.connection"
NS_HEARTBEAT = "urn:x-cast:com.google.cast.tp.heartbeat"
NS_RECEIVER = "urn:x-cast:com.google.cast.receiver"
NS_MEDIA = "urn:x-cast:com.google.cast.media"

DEFAULT_MEDIA_RECEIVER = "CC1AD845"
BACKDROP_APP = "E8C28D3C"  # the idle screen/ambient app on some devices

SENDER = "sender-deskbar"
RECEIVER = "receiver-0"


# --------------------------------------------------------------------------
# protobuf: just enough of CastMessage
# --------------------------------------------------------------------------

def _varint(n: int) -> bytes:
    out = bytearray()
    while True:
        b = n & 0x7F
        n >>= 7
        if n:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)


def _key(field: int, wire: int) -> bytes:
    return _varint((field << 3) | wire)


def _len_field(field: int, data: bytes) -> bytes:
    return _key(field, 2) + _varint(len(data)) + data


def encode_message(source: str, dest: str, namespace: str, payload: str) -> bytes:
    """Encode a CastMessage with a UTF-8 (string) payload."""
    body = (
        _key(1, 0) + _varint(0)                      # protocol_version CASTV2_1_0
        + _len_field(2, source.encode())
        + _len_field(3, dest.encode())
        + _len_field(4, namespace.encode())
        + _key(5, 0) + _varint(0)                    # payload_type STRING
        + _len_field(6, payload.encode())
    )
    return struct.pack(">I", len(body)) + body


def _read_varint(buf: bytes, i: int) -> tuple[int, int]:
    shift = 0
    result = 0
    while True:
        if i >= len(buf):
            raise ValueError("truncated varint")
        b = buf[i]
        i += 1
        result |= (b & 0x7F) << shift
        if not b & 0x80:
            return result, i
        shift += 7
        if shift > 63:
            raise ValueError("varint too long")


def decode_message(body: bytes) -> dict[str, Any]:
    """Decode a CastMessage body (without the length prefix)."""
    names = {2: "source", 3: "dest", 4: "namespace", 6: "payload", 7: "payload_binary"}
    out: dict[str, Any] = {}
    i = 0
    while i < len(body):
        key, i = _read_varint(body, i)
        field, wire = key >> 3, key & 7
        if wire == 0:
            val, i = _read_varint(body, i)
            if field == 5:
                out["payload_type"] = val
        elif wire == 2:
            ln, i = _read_varint(body, i)
            data = body[i:i + ln]
            if len(data) != ln:
                raise ValueError("truncated field")
            i += ln
            if field in names:
                out[names[field]] = data if field == 7 else data.decode("utf-8", "replace")
        elif wire == 5:
            i += 4
        elif wire == 1:
            i += 8
        else:
            raise ValueError(f"unsupported wire type {wire}")
    return out


# --------------------------------------------------------------------------
# connection
# --------------------------------------------------------------------------

class CastError(Exception):
    pass


class CastConnection:
    """One TLS session to a Cast device. Use as a context manager."""

    def __init__(self, host: str, port: int = 8009, timeout: float = 5.0):
        self.host = host
        self.port = port
        self.timeout = timeout
        self._sock: ssl.SSLSocket | None = None
        self._req = 0
        self._connected: set[str] = set()
        self._buf = b""

    # -- lifecycle ---------------------------------------------------------
    def __enter__(self) -> "CastConnection":
        self.open()
        return self

    def __exit__(self, *exc: object) -> None:
        self.close()

    def open(self) -> None:
        ctx = ssl.create_default_context()
        # Cast devices present a self-signed certificate; there is nothing to
        # verify it against, so this is the same trust model every Cast sender uses.
        ctx.check_hostname = False
        ctx.verify_mode = ssl.CERT_NONE
        raw = socket.create_connection((self.host, self.port), timeout=self.timeout)
        self._sock = ctx.wrap_socket(raw)
        self._sock.settimeout(self.timeout)
        self._connect_to(RECEIVER)

    def close(self) -> None:
        if self._sock is None:
            return
        try:
            for dest in list(self._connected):
                self._send(NS_CONNECTION, {"type": "CLOSE"}, dest)
        except OSError:
            pass
        try:
            self._sock.close()
        finally:
            self._sock = None
            self._connected.clear()

    # -- framing -----------------------------------------------------------
    def _send(self, namespace: str, payload: dict[str, Any], dest: str = RECEIVER) -> None:
        if self._sock is None:
            raise CastError("not connected")
        self._sock.sendall(encode_message(SENDER, dest, namespace, json.dumps(payload)))

    def _recv_exact(self, n: int) -> bytes:
        assert self._sock is not None
        while len(self._buf) < n:
            chunk = self._sock.recv(65536)
            if not chunk:
                raise CastError("connection closed by device")
            self._buf += chunk
        out, self._buf = self._buf[:n], self._buf[n:]
        return out

    def recv(self) -> dict[str, Any]:
        (length,) = struct.unpack(">I", self._recv_exact(4))
        if length > 1 << 20:
            raise CastError("message too large")
        msg = decode_message(self._recv_exact(length))
        try:
            msg["data"] = json.loads(msg.get("payload") or "{}")
        except json.JSONDecodeError:
            msg["data"] = {}
        if msg.get("namespace") == NS_HEARTBEAT and msg["data"].get("type") == "PING":
            self._send(NS_HEARTBEAT, {"type": "PONG"}, msg.get("source", RECEIVER))
        return msg

    def _connect_to(self, dest: str) -> None:
        if dest in self._connected:
            return
        self._send(NS_CONNECTION, {"type": "CONNECT", "origin": {}}, dest)
        self._connected.add(dest)

    def request(self, namespace: str, payload: dict[str, Any], dest: str = RECEIVER,
                want: tuple[str, ...] = ()) -> dict[str, Any]:
        """Send a request and wait for the reply with the same requestId."""
        self._connect_to(dest)
        self._req += 1
        rid = self._req
        self._send(namespace, {**payload, "requestId": rid}, dest)
        deadline = time.monotonic() + self.timeout
        while time.monotonic() < deadline:
            msg = self.recv()
            data = msg["data"]
            # Only our own reply counts: devices also broadcast status changes
            # (requestId 0) at any moment, and those must not be mistaken for it.
            if data.get("requestId") == rid:
                if data.get("type") in ("INVALID_REQUEST", "LOAD_FAILED", "LAUNCH_ERROR", "INVALID_PLAYER_STATE"):
                    raise CastError(f"{data.get('type')}: {data.get('reason', '')}")
                if want and data.get("type") not in want:
                    raise CastError(f"unexpected reply {data.get('type')} to {payload.get('type')}")
                return data
        raise CastError(f"no reply to {payload.get('type')}")

    # -- receiver ------------------------------------------------------------
    def receiver_status(self) -> dict[str, Any]:
        reply = self.request(NS_RECEIVER, {"type": "GET_STATUS"}, want=("RECEIVER_STATUS",))
        return reply.get("status", {})

    def set_volume(self, level: float | None = None, muted: bool | None = None) -> dict[str, Any]:
        vol: dict[str, Any] = {}
        if level is not None:
            vol["level"] = max(0.0, min(1.0, float(level)))
        if muted is not None:
            vol["muted"] = bool(muted)
        reply = self.request(NS_RECEIVER, {"type": "SET_VOLUME", "volume": vol}, want=("RECEIVER_STATUS",))
        return reply.get("status", {})

    def launch(self, app_id: str) -> dict[str, Any]:
        reply = self.request(NS_RECEIVER, {"type": "LAUNCH", "appId": app_id}, want=("RECEIVER_STATUS",))
        status = reply.get("status", {})
        # The launch reply can come before the app is up; poll briefly for it.
        for _ in range(20):
            if _find_app(status, app_id):
                return status
            time.sleep(0.25)
            status = self.receiver_status()
        raise CastError(f"app {app_id} did not start")

    # -- media -------------------------------------------------------------
    def media_status(self, transport_id: str) -> dict[str, Any] | None:
        reply = self.request(NS_MEDIA, {"type": "GET_STATUS"}, dest=transport_id, want=("MEDIA_STATUS",))
        items = reply.get("status") or []
        return items[0] if items else None

    def media_command(self, transport_id: str, session_id: int, command: str,
                      **extra: Any) -> dict[str, Any] | None:
        payload = {"type": command, "mediaSessionId": session_id, **extra}
        reply = self.request(NS_MEDIA, payload, dest=transport_id, want=("MEDIA_STATUS",))
        items = reply.get("status") or []
        return items[0] if items else None

    def load(self, transport_id: str, url: str, content_type: str, title: str = "",
             stream_type: str = "BUFFERED") -> dict[str, Any] | None:
        media = {
            "contentId": url,
            "contentType": content_type,
            "streamType": stream_type,
            "metadata": {"metadataType": 0, "title": title or "Deskbar"},
        }
        reply = self.request(NS_MEDIA, {"type": "LOAD", "media": media, "autoplay": True},
                             dest=transport_id, want=("MEDIA_STATUS",))
        items = reply.get("status") or []
        return items[0] if items else None


def _find_app(status: dict[str, Any], app_id: str | None = None) -> dict[str, Any] | None:
    for app in status.get("applications") or []:
        if app_id is None or app.get("appId") == app_id:
            return app
    return None


# --------------------------------------------------------------------------
# high-level helpers used by the server
# --------------------------------------------------------------------------

def summarize(receiver: dict[str, Any], media: dict[str, Any] | None) -> dict[str, Any]:
    """Flatten receiver + media status into what the bar needs to draw."""
    vol = receiver.get("volume") or {}
    app = _find_app(receiver)
    out: dict[str, Any] = {
        "online": True,
        "volume": round(float(vol.get("level", 0.0)), 2),
        "muted": bool(vol.get("muted", False)),
        "app": None,
        "status_text": None,
        "state": "IDLE",
        "title": None,
        "artist": None,
        "album": None,
        "image": None,
        "position": None,
        "duration": None,
        "can_skip": False,
    }
    if app and not app.get("isIdleScreen") and app.get("appId") != BACKDROP_APP:
        out["app"] = app.get("displayName")
        out["status_text"] = app.get("statusText")
    if media:
        md = (media.get("media") or {}).get("metadata") or {}
        images = md.get("images") or []
        out.update({
            "state": media.get("playerState", "IDLE"),
            "title": md.get("title") or md.get("songName"),
            "artist": md.get("artist") or md.get("albumArtist") or md.get("subtitle"),
            "album": md.get("albumName"),
            "image": images[0].get("url") if images else None,
            "position": media.get("currentTime"),
            "duration": (media.get("media") or {}).get("duration"),
            "can_skip": bool(media.get("supportedMediaCommands", 0) & (64 | 128)),
        })
        # Bluetooth and some radio apps report their own name as the "title".
        if out["title"] and out["title"] == out["app"]:
            out["title"] = None
    elif out["status_text"] and out["status_text"].lower().startswith("casting: "):
        # No media session visible to us, but the receiver still says what is on.
        out["title"] = out["status_text"][len("Casting: "):]
        out["state"] = "PLAYING"
    return out


def now_playing(host: str, port: int = 8009, timeout: float = 4.0) -> dict[str, Any]:
    with CastConnection(host, port, timeout) as conn:
        receiver = conn.receiver_status()
        app = _find_app(receiver)
        media = None
        if app and app.get("transportId") and any(
                ns.get("name") == NS_MEDIA for ns in app.get("namespaces") or []):
            try:
                media = conn.media_status(app["transportId"])
            except CastError:
                media = None
        return summarize(receiver, media)


def control(host: str, action: str, value: float | None = None, port: int = 8009,
            timeout: float = 4.0) -> dict[str, Any]:
    """Run one control action: play, pause, toggle, next, prev, volume, mute, unmute."""
    with CastConnection(host, port, timeout) as conn:
        receiver = conn.receiver_status()
        if action == "volume":
            if value is None:
                raise CastError("volume needs a value between 0 and 1")
            receiver = conn.set_volume(level=value)
            return summarize(receiver, None) | {"ok": True}
        if action in ("mute", "unmute"):
            receiver = conn.set_volume(muted=(action == "mute"))
            return summarize(receiver, None) | {"ok": True}
        if action in ("volume_up", "volume_down"):
            level = float((receiver.get("volume") or {}).get("level", 0.3))
            step = 0.05 if action == "volume_up" else -0.05
            receiver = conn.set_volume(level=round(level + step, 2))
            return summarize(receiver, None) | {"ok": True}

        app = _find_app(receiver)
        if not app or not app.get("transportId"):
            raise CastError("nothing is playing on the speaker")
        media = conn.media_status(app["transportId"])
        if not media:
            raise CastError("the app on the speaker doesn't expose playback controls")
        sid = media["mediaSessionId"]
        tid = app["transportId"]
        if action == "toggle":
            action = "pause" if media.get("playerState") == "PLAYING" else "play"
        commands = {
            "play": ("PLAY", {}),
            "pause": ("PAUSE", {}),
            "stop": ("STOP", {}),
            "next": ("QUEUE_UPDATE", {"jump": 1}),
            "prev": ("QUEUE_UPDATE", {"jump": -1}),
        }
        if action not in commands:
            raise CastError(f"unknown action {action!r}")
        cmd, extra = commands[action]
        media = conn.media_command(tid, sid, cmd, **extra) or media
        return summarize(receiver, media) | {"ok": True}


def play_url(host: str, url: str, content_type: str = "audio/wav", title: str = "Deskbar",
             only_if_idle: bool = True, port: int = 8009, timeout: float = 6.0) -> dict[str, Any]:
    """Play a sound on the speaker through the Default Media Receiver.

    Casting a URL replaces whatever app is running (Spotify, YouTube Music...),
    so by default this refuses when something is already playing.
    """
    with CastConnection(host, port, timeout) as conn:
        receiver = conn.receiver_status()
        app = _find_app(receiver)
        busy = bool(app and not app.get("isIdleScreen") and app.get("appId") not in (BACKDROP_APP, DEFAULT_MEDIA_RECEIVER))
        if busy and only_if_idle:
            return {"ok": False, "skipped": True, "reason": f"{app.get('displayName')} is playing"}
        receiver = conn.launch(DEFAULT_MEDIA_RECEIVER)
        dmr = _find_app(receiver, DEFAULT_MEDIA_RECEIVER)
        assert dmr is not None
        conn.load(dmr["transportId"], url, content_type, title)
        return {"ok": True}


# --------------------------------------------------------------------------
# discovery
# --------------------------------------------------------------------------

def discover(timeout: float = 4.0) -> list[dict[str, str]]:
    """Find Cast devices with the OS's mDNS tools (dns-sd on macOS, avahi on Linux).

    Python's own multicast sockets are often blocked by macOS's Local Network
    privacy prompt, while the system resolver is not, so this shells out.
    """
    if shutil.which("avahi-browse"):
        return _discover_avahi(timeout)
    if shutil.which("dns-sd"):
        return _discover_dnssd(timeout)
    return []


def _run_for(cmd: list[str], seconds: float) -> str:
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    try:
        out, _ = proc.communicate(timeout=seconds)
    except subprocess.TimeoutExpired:
        proc.terminate()
        out, _ = proc.communicate()
    return out or ""


def _discover_dnssd(timeout: float) -> list[dict[str, str]]:
    browse = _run_for(["dns-sd", "-B", "_googlecast._tcp", "local."], timeout)
    names = []
    for line in browse.splitlines():
        parts = line.split()
        if len(parts) >= 7 and parts[1] == "Add" and parts[5] == "_googlecast._tcp.":
            names.append(" ".join(parts[6:]))
    devices = []
    for name in dict.fromkeys(names):
        info = _run_for(["dns-sd", "-L", name, "_googlecast._tcp", "local."], 2.5)
        dev = parse_dnssd_lookup(info)
        if dev.get("target"):
            ip = _resolve_v4(dev["target"])
            if ip:
                dev["host"] = ip
        dev["instance"] = name
        devices.append(dev)
    return devices


def parse_dnssd_lookup(text: str) -> dict[str, str]:
    """Parse ``dns-sd -L`` output into target/port and the TXT keys we use."""
    dev: dict[str, str] = {}
    for line in text.splitlines():
        if "can be reached at" in line:
            target = line.split("can be reached at", 1)[1].split()[0]
            host, _, port = target.rpartition(":")
            dev["target"] = host.rstrip(".")
            dev["port"] = port
        elif " id=" in line or line.lstrip().startswith("id="):
            # TXT keys are space separated; values escape spaces as "\ ".
            for key, val in _split_txt(line.strip()):
                if key == "fn":
                    dev["name"] = val
                elif key == "md":
                    dev["model"] = val
                elif key == "id":
                    dev["id"] = val
    return dev


def _split_txt(line: str) -> list[tuple[str, str]]:
    items, cur, i = [], "", 0
    while i < len(line):
        ch = line[i]
        if ch == "\\" and i + 1 < len(line):
            cur += line[i + 1]
            i += 2
            continue
        if ch == " ":
            if cur:
                items.append(cur)
            cur = ""
        else:
            cur += ch
        i += 1
    if cur:
        items.append(cur)
    out = []
    for item in items:
        if "=" in item:
            k, _, v = item.partition("=")
            out.append((k, v))
    return out


def _resolve_v4(name: str) -> str | None:
    try:
        return socket.gethostbyname(name)
    except OSError:
        pass
    if shutil.which("dns-sd"):
        out = _run_for(["dns-sd", "-G", "v4", name], 2.0)
        for line in out.splitlines():
            parts = line.split()
            if len(parts) >= 6 and parts[1] == "Add" and parts[-3].count(".") == 3:
                return parts[-3]
            for p in parts:
                if p.count(".") == 3 and all(x.isdigit() for x in p.split(".")):
                    return p
    return None


def _discover_avahi(timeout: float) -> list[dict[str, str]]:
    out = _run_for(["avahi-browse", "-rtp", "_googlecast._tcp"], timeout)
    devices = []
    for line in out.splitlines():
        if not line.startswith("="):
            continue
        f = line.split(";")
        if len(f) < 10 or ":" in f[7]:
            continue
        dev = {"instance": f[3], "target": f[6], "host": f[7], "port": f[8]}
        for key, val in _split_txt(f[9].replace('" "', " ").strip('"')):
            if key == "fn":
                dev["name"] = val
            elif key == "md":
                dev["model"] = val
        devices.append(dev)
    return devices


if __name__ == "__main__":  # quick manual check: python3 -m server.cast [host]
    import sys
    if len(sys.argv) > 1:
        print(json.dumps(now_playing(sys.argv[1]), indent=2))
    else:
        print(json.dumps(discover(), indent=2))
