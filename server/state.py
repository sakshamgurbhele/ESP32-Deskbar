"""Local state the server owns: Claude light, focus timer, pet, alerts.

Everything takes an injectable clock so tests can move time.
"""

from __future__ import annotations

import json
import os
import threading
import time
from collections import deque
from pathlib import Path
from typing import Any, Callable

Clock = Callable[[], float]


# --------------------------------------------------------------------------
# alerts
# --------------------------------------------------------------------------

class Alerts:
    """A short ring buffer of things the bar should pop up."""

    def __init__(self, clock: Clock = time.time, keep: int = 20):
        self.clock = clock
        self._items: deque[dict[str, Any]] = deque(maxlen=keep)
        self._next = 1
        self._lock = threading.Lock()
        self.listeners: list[Callable[[dict[str, Any]], None]] = []

    def push(self, kind: str, title: str, body: str = "", screen: str | None = None,
             ttl: float = 15, **extra: Any) -> dict[str, Any]:
        with self._lock:
            item = {"id": self._next, "kind": kind, "title": title, "body": body,
                    "screen": screen, "at": round(self.clock()), "ttl": ttl, **extra}
            self._next += 1
            self._items.append(item)
        for fn in list(self.listeners):
            try:
                fn(item)
            except Exception:  # noqa: BLE001 - a listener (chime) must not break alerts
                pass
        return item

    def recent(self, since_id: int = 0, max_age: float = 120) -> list[dict[str, Any]]:
        now = self.clock()
        with self._lock:
            return [a for a in self._items if a["id"] > since_id and now - a["at"] <= max_age]


# --------------------------------------------------------------------------
# Claude light
# --------------------------------------------------------------------------

PRIORITY = {"needs_you": 3, "working": 2, "done": 1, "idle": 0}


class ClaudeLight:
    """Folds Claude Code hook events from any number of sessions into one light.

    Hook -> state:
      SessionStart -> idle, UserPromptSubmit / PreToolUse / PostToolUse -> working,
      Notification -> needs_you (permission prompt or waiting for input),
      Stop -> done, SessionEnd -> session removed.
    """

    def __init__(self, alerts: Alerts, done_fade_s: float = 600, stale_s: float = 3600,
                 clock: Clock = time.time):
        self.alerts = alerts
        self.done_fade_s = done_fade_s
        self.stale_s = stale_s
        self.clock = clock
        self.sessions: dict[str, dict[str, Any]] = {}
        self.finished_today = 0
        self._day = time.strftime("%Y-%m-%d", time.localtime(clock()))
        self._lock = threading.Lock()

    def handle(self, payload: dict[str, Any]) -> dict[str, Any]:
        event = str(payload.get("hook_event_name") or payload.get("event") or "")
        sid = str(payload.get("session_id") or "default")[:64]
        now = self.clock()
        cwd = str(payload.get("cwd") or "")
        project = os.path.basename(cwd.rstrip("/")) if cwd else None
        with self._lock:
            self._roll_day(now)
            s = self.sessions.get(sid) or {"state": "idle", "since": now, "project": project,
                                           "tool": None, "message": None}
            prev = s["state"]
            if event == "SessionEnd":
                self.sessions.pop(sid, None)
                return self._summary(now)
            if event == "SessionStart":
                new = "idle"
            elif event in ("UserPromptSubmit", "PreToolUse", "PostToolUse", "SubagentStart", "PreCompact"):
                new = "working"
            elif event == "Notification":
                new = "needs_you"
            elif event == "Stop":
                new = "done"
            elif event == "SubagentStop":
                new = prev if prev != "idle" else "working"
            else:
                new = prev
            if event in ("PreToolUse", "PostToolUse"):
                s["tool"] = payload.get("tool_name")
            if event == "Notification":
                s["message"] = str(payload.get("message") or "Claude needs you")[:120]
            elif new != "needs_you":
                s["message"] = None
            if project:
                s["project"] = project
            if new != prev:
                s["since"] = now
            s["state"] = new
            s["seen"] = now
            self.sessions[sid] = s
        if new != prev:
            if new == "needs_you":
                self.alerts.push("claude_needs_you", "Claude needs you", s["message"] or "", screen="claude", ttl=30)
            elif new == "done" and prev == "working":
                self.finished_today += 1
                self.alerts.push("claude_done", "Claude is done", s.get("project") or "", screen="claude", ttl=10)
        return self.summary()

    def _roll_day(self, now: float) -> None:
        day = time.strftime("%Y-%m-%d", time.localtime(now))
        if day != self._day:
            self._day = day
            self.finished_today = 0

    def summary(self) -> dict[str, Any]:
        with self._lock:
            return self._summary(self.clock())

    def _summary(self, now: float) -> dict[str, Any]:
        for sid in [k for k, s in self.sessions.items() if now - s.get("seen", now) > self.stale_s]:
            self.sessions.pop(sid)
        sessions = []
        for s in self.sessions.values():
            state = s["state"]
            if state == "done" and now - s["since"] > self.done_fade_s:
                state = "idle"
            sessions.append({**s, "state": state})
        top = max(sessions, key=lambda s: (PRIORITY[s["state"]], s["since"]), default=None)
        return {
            "state": top["state"] if top else "idle",
            "since": round(top["since"]) if top else None,
            "project": top.get("project") if top else None,
            "tool": top.get("tool") if top and top["state"] == "working" else None,
            "message": top.get("message") if top and top["state"] == "needs_you" else None,
            "sessions": len(sessions),
            "working": sum(1 for s in sessions if s["state"] == "working"),
            "waiting": sum(1 for s in sessions if s["state"] == "needs_you"),
            "finished_today": self.finished_today,
        }


# --------------------------------------------------------------------------
# focus timer
# --------------------------------------------------------------------------

class FocusTimer:
    """Pomodoro-style timer: work -> break -> idle. One shared timer for all screens."""

    def __init__(self, alerts: Alerts, work_min: float = 25, break_min: float = 5,
                 clock: Clock = time.time):
        self.alerts = alerts
        self.work_s = work_min * 60
        self.break_s = break_min * 60
        self.clock = clock
        self.phase = "idle"            # idle | work | break
        self.ends_at: float | None = None
        self.paused_left: float | None = None
        self.length: float = self.work_s
        self.done_today = 0
        self.minutes_today = 0.0
        self.flip = True               # flipping the bar face down starts focus
        self.face_down = False
        self._flipped_at: float | None = None   # when face_down started or resumed a session
        self._day = time.strftime("%Y-%m-%d", time.localtime(clock()))
        self._lock = threading.Lock()
        self.on_complete: list[Callable[[str], None]] = []

    def _left(self, now: float) -> float:
        if self.paused_left is not None:
            return self.paused_left
        if self.ends_at is None:
            return self.length
        return max(0.0, self.ends_at - now)

    def tick(self) -> None:
        """Advance phases whose time is up. Called from status() and a ticker."""
        fired = None
        with self._lock:
            now = self.clock()
            day = time.strftime("%Y-%m-%d", time.localtime(now))
            if day != self._day:
                self._day, self.done_today, self.minutes_today = day, 0, 0.0
            if self.phase != "idle" and self.paused_left is None and self.ends_at is not None and now >= self.ends_at:
                if self.phase == "work":
                    self.done_today += 1
                    self.minutes_today += self.length / 60
                    self.phase, self.length = "break", self.break_s
                    self.ends_at = self.ends_at + self.break_s
                    if self.ends_at <= now:  # the break also ran out while nobody looked
                        self.phase, self.ends_at, self.length = "idle", None, self.work_s
                    fired = "work_done"
                elif self.phase == "break":
                    self.phase, self.ends_at, self.length = "idle", None, self.work_s
                    fired = "break_done"
        if fired == "work_done":
            self.alerts.push("focus", "Focus session done", "Take a 5 minute break", screen="focus", ttl=20)
        elif fired == "break_done":
            self.alerts.push("focus", "Break's over", "Ready for another round?", screen="focus", ttl=20)
        if fired:
            for fn in list(self.on_complete):
                fn(fired)

    def action(self, action: str, minutes: float | None = None) -> dict[str, Any]:
        with self._lock:
            now = self.clock()
            if action == "start":
                length = (minutes * 60) if minutes else self.work_s
                self.phase, self.length = "work", length
                self.ends_at, self.paused_left = now + length, None
            elif action == "break":
                length = (minutes * 60) if minutes else self.break_s
                self.phase, self.length = "break", length
                self.ends_at, self.paused_left = now + length, None
            elif action == "pause" and self.phase != "idle" and self.paused_left is None:
                self.paused_left = self._left(now)
            elif action == "resume" and self.paused_left is not None:
                self.ends_at, self.paused_left = now + self.paused_left, None
            elif action == "toggle":
                if self.phase == "idle":
                    self.phase, self.length = "work", self.work_s
                    self.ends_at, self.paused_left = now + self.work_s, None
                elif self.paused_left is None:
                    self.paused_left = self._left(now)
                else:
                    self.ends_at, self.paused_left = now + self.paused_left, None
            elif action in ("reset", "stop"):
                self.phase, self.ends_at, self.paused_left, self.length = "idle", None, None, self.work_s
            elif action == "skip":
                if self.phase == "work":
                    self.phase, self.length = "break", self.break_s
                    self.ends_at, self.paused_left = now + self.break_s, None
                else:
                    self.phase, self.ends_at, self.paused_left, self.length = "idle", None, None, self.work_s
            elif action == "face_down":
                self._face_down(now)
            elif action == "face_up":
                self._face_up(now)
            elif action not in ("pause", "resume"):
                raise ValueError(f"unknown timer action {action!r}")
        return self.status()

    # Flip to focus: the bar's motion sensor reports when it's put face down on
    # the desk and picked up again. Face down starts (or resumes) a focus
    # session; picking it up pauses it, or cancels it if that was within
    # FLIP_GRACE_S (you were just moving it).
    FLIP_GRACE_S = 15

    def _face_down(self, now: float) -> None:
        self.face_down = True
        if not self.flip:
            return
        if self.phase == "work" and self.paused_left is not None:
            self.ends_at, self.paused_left = now + self.paused_left, None
            self._flipped_at = now
        elif self.phase in ("idle", "break"):
            self.phase, self.length = "work", self.work_s
            self.ends_at, self.paused_left = now + self.work_s, None
            self._flipped_at = now

    def _face_up(self, now: float) -> None:
        self.face_down = False
        started, self._flipped_at = self._flipped_at, None
        if not self.flip or self.phase != "work" or self.paused_left is not None or started is None:
            return
        if now - started < self.FLIP_GRACE_S and self._left(now) >= self.length - self.FLIP_GRACE_S:
            self.phase, self.ends_at, self.paused_left, self.length = "idle", None, None, self.work_s
        else:
            self.paused_left = self._left(now)

    def status(self) -> dict[str, Any]:
        self.tick()
        with self._lock:
            now = self.clock()
            left = self._left(now)
            return {
                "phase": self.phase,
                "running": self.phase != "idle" and self.paused_left is None,
                "paused": self.paused_left is not None,
                "left_s": round(left),
                "length_s": round(self.length),
                "ends_at": round(self.ends_at) if self.ends_at and self.paused_left is None else None,
                "done_today": self.done_today,
                "minutes_today": round(self.minutes_today),
                "flip": self.flip,
                "face_down": self.face_down,
            }


# --------------------------------------------------------------------------
# pet
# --------------------------------------------------------------------------

class Pet:
    """A desk pet whose stats drift with time and react to your day.

    fullness drops ~8/h, energy follows the clock (sleeps at night),
    happiness drops ~4/h and rises when you pet/feed/play with it, finish a
    focus session, Claude finishes, or your team scores.
    """

    def __init__(self, kind: str = "cat", name: str = "Mochi", path: Path | None = None,
                 clock: Clock = time.time):
        self.kind = kind
        self.name = name
        self.path = path
        self.clock = clock
        self.fullness = 80.0
        self.happiness = 70.0
        self.energy = 80.0
        self.updated = clock()
        self.reaction: str | None = None
        self.reaction_until = 0.0
        self.born = clock()
        self._lock = threading.Lock()
        self._load()

    # persistence: survives server restarts
    def _load(self) -> None:
        if not self.path or not self.path.exists():
            return
        try:
            data = json.loads(self.path.read_text())
        except (OSError, json.JSONDecodeError):
            return
        for k in ("fullness", "happiness", "energy", "updated", "born"):
            if isinstance(data.get(k), (int, float)):
                setattr(self, k, float(data[k]))

    def _save(self) -> None:
        if not self.path:
            return
        tmp = self.path.with_suffix(".tmp")
        tmp.write_text(json.dumps({k: getattr(self, k) for k in ("fullness", "happiness", "energy", "updated", "born")}))
        tmp.replace(self.path)

    def _asleep(self, now: float) -> bool:
        hour = time.localtime(now).tm_hour
        return hour >= 23 or hour < 7

    def _decay(self, now: float) -> None:
        hours = max(0.0, min(48.0, (now - self.updated) / 3600))
        if hours <= 0:
            return
        self.fullness = max(0.0, self.fullness - 8 * hours)
        self.happiness = max(0.0, self.happiness - (4 + (4 if self.fullness < 25 else 0)) * hours)
        if self._asleep(now):
            self.energy = min(100.0, self.energy + 15 * hours)
        else:
            self.energy = max(0.0, self.energy - 5 * hours)
        self.updated = now

    def _react(self, reaction: str, seconds: float, now: float) -> None:
        self.reaction, self.reaction_until = reaction, now + seconds

    def action(self, action: str) -> dict[str, Any]:
        with self._lock:
            now = self.clock()
            self._decay(now)
            if action == "feed":
                if self.fullness > 95:
                    self._react("full", 4, now)
                else:
                    self.fullness = min(100.0, self.fullness + 30)
                    self.happiness = min(100.0, self.happiness + 5)
                    self._react("eat", 4, now)
            elif action == "pet":
                self.happiness = min(100.0, self.happiness + 8)
                self._react("love", 4, now)
            elif action == "play":
                if self.energy < 15:
                    self._react("tired", 4, now)
                else:
                    self.happiness = min(100.0, self.happiness + 15)
                    self.energy = max(0.0, self.energy - 10)
                    self.fullness = max(0.0, self.fullness - 5)
                    self._react("play", 5, now)
            elif action == "wake":
                self._react("yawn", 3, now)
            else:
                raise ValueError(f"unknown pet action {action!r}")
            self._save()
        return self.status()

    def cheer(self, why: str) -> None:
        """Called on good news (focus done, Claude done, goal)."""
        with self._lock:
            now = self.clock()
            self._decay(now)
            bonus = {"goal": 12, "focus": 10, "claude_done": 3}.get(why, 5)
            self.happiness = min(100.0, self.happiness + bonus)
            self._react("celebrate" if why == "goal" else "proud", 6, now)
            self._save()

    def status(self) -> dict[str, Any]:
        with self._lock:
            now = self.clock()
            self._decay(now)
            reaction = self.reaction if now < self.reaction_until else None
            if reaction:
                mood = reaction
            elif self._asleep(now):
                mood = "sleep"
            elif self.fullness < 25:
                mood = "hungry"
            elif self.energy < 20:
                mood = "tired"
            elif self.happiness < 30:
                mood = "sad"
            elif self.happiness > 75:
                mood = "happy"
            else:
                mood = "ok"
            return {
                "kind": self.kind,
                "name": self.name,
                "mood": mood,
                "fullness": round(self.fullness),
                "happiness": round(self.happiness),
                "energy": round(self.energy),
                "age_days": int((now - self.born) // 86400),
            }
