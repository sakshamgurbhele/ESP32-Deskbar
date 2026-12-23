"""Pairing a bar without typing the token.

The bar, on your network but without the token, asks to pair. The server
answers with a 4-digit code and a secret request id. The bar shows the code;
the same code shows up in Settings on the Mac (and in the terminal). Pressing
Allow there lets the bar's next poll, which carries its request id, collect the
token once. Nothing is released without someone at the Mac saying yes.
"""

from __future__ import annotations

import secrets
import threading
import time
from typing import Any, Callable

TTL_S = 300          # a request (or an answer waiting to be collected) lives 5 minutes
MAX_PENDING = 3      # bars waiting at once
MIN_GAP_S = 3.0      # between new requests, so nobody can flood the list


class PairingError(ValueError):
    """The request can't be taken right now (rate limit, too many waiting, no --lan)."""


class Pairing:
    def __init__(self, token: Callable[[], str | None], clock: Callable[[], float] = time.time,
                 on_request: Callable[[dict[str, Any]], None] | None = None):
        self._token = token
        self._clock = clock
        self._on_request = on_request
        self._lock = threading.Lock()
        self._items: dict[str, dict[str, Any]] = {}
        self._last = -1e9

    def _expire(self, now: float) -> None:
        for rid in [rid for rid, it in self._items.items() if now - it["at"] > TTL_S]:
            del self._items[rid]

    def request(self, name: str, ip: str) -> dict[str, Any]:
        now = self._clock()
        with self._lock:
            self._expire(now)
            if not self._token():
                raise PairingError("pairing needs Deskbar started with --lan")
            if now - self._last < MIN_GAP_S:
                raise PairingError("too many pairing requests, try again in a few seconds")
            if sum(1 for it in self._items.values() if it["state"] == "pending") >= MAX_PENDING:
                raise PairingError("too many bars are waiting to pair")
            used = {it["code"] for it in self._items.values()}
            code = f"{secrets.randbelow(9000) + 1000}"
            while code in used:
                code = f"{secrets.randbelow(9000) + 1000}"
            rid = secrets.token_urlsafe(18)
            item = {"code": code, "at": now, "state": "pending", "name": (name or "Deskbar bar")[:40], "ip": ip}
            self._items[rid] = item
            self._last = now
        if self._on_request:
            self._on_request(dict(item))
        return {"id": rid, "code": code, "expires_in": TTL_S}

    def poll(self, rid: str) -> dict[str, Any]:
        """What the bar sees. Raises LookupError for unknown or expired ids."""
        now = self._clock()
        with self._lock:
            self._expire(now)
            item = self._items.get(rid or "")
            if item is None:
                raise LookupError(rid)
            if item["state"] == "approved":
                del self._items[rid]
                return {"state": "approved", "token": self._token()}
            if item["state"] == "denied":
                del self._items[rid]
                return {"state": "denied"}
            return {"state": "pending", "code": item["code"],
                    "expires_in": max(0, round(TTL_S - (now - item["at"])))}

    def decide(self, code: str, allow: bool) -> dict[str, Any]:
        """Allow or deny the waiting request with this code. Raises LookupError if none."""
        now = self._clock()
        code = str(code).strip()
        with self._lock:
            self._expire(now)
            for item in self._items.values():
                if item["code"] == code and item["state"] == "pending":
                    item["state"] = "approved" if allow else "denied"
                    item["at"] = now  # give the bar time to collect the answer
                    return {"code": code, "state": item["state"]}
        raise LookupError(code)

    def pending(self) -> list[dict[str, Any]]:
        now = self._clock()
        with self._lock:
            self._expire(now)
            return [{"code": it["code"], "name": it["name"], "ip": it["ip"], "age_s": round(now - it["at"])}
                    for it in self._items.values() if it["state"] == "pending"]
