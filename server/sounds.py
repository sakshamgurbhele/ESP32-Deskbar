"""Generates the chime sounds (WAV) the speaker plays. No audio files to ship."""

from __future__ import annotations

import io
import math
import struct
import wave

RATE = 22050

# name -> list of (frequency Hz, start s, duration s, volume)
CHIMES: dict[str, list[tuple[float, float, float, float]]] = {
    # rising major arpeggio, a little celebration
    "goal": [(523.25, 0.00, 0.35, 0.6), (659.25, 0.12, 0.35, 0.6), (783.99, 0.24, 0.35, 0.6),
             (1046.5, 0.36, 0.9, 0.7)],
    # two soft bells
    "focus": [(880.0, 0.0, 1.2, 0.5), (659.25, 0.45, 1.4, 0.5)],
    # gentle "hey" two-note
    "claude_needs_you": [(587.33, 0.0, 0.5, 0.5), (880.0, 0.22, 0.8, 0.5)],
    "claude_done": [(783.99, 0.0, 0.9, 0.4)],
    "meeting": [(698.46, 0.0, 0.5, 0.5), (698.46, 0.35, 0.5, 0.5), (932.33, 0.7, 1.0, 0.5)],
    "test": [(660.0, 0.0, 0.6, 0.5)],
}


def render(name: str) -> bytes:
    notes = CHIMES[name]
    total = max(start + dur for _, start, dur, _ in notes) + 0.1
    n = int(total * RATE)
    buf = [0.0] * n
    for freq, start, dur, vol in notes:
        s0 = int(start * RATE)
        length = int(dur * RATE)
        for i in range(length):
            if s0 + i >= n:
                break
            t = i / RATE
            # bell-ish: fundamental + soft overtone, fast attack, exponential decay
            env = min(1.0, t / 0.008) * math.exp(-3.2 * t / dur)
            sample = math.sin(2 * math.pi * freq * t) + 0.25 * math.sin(2 * math.pi * freq * 2.01 * t)
            buf[s0 + i] += vol * env * sample * 0.6
    peak = max(1e-9, max(abs(x) for x in buf))
    scale = 0.85 / peak if peak > 0.85 else 1.0
    frames = b"".join(struct.pack("<h", int(max(-1.0, min(1.0, x * scale)) * 32767)) for x in buf)
    out = io.BytesIO()
    with wave.open(out, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(frames)
    return out.getvalue()


_cache: dict[str, bytes] = {}


def get(name: str) -> bytes | None:
    if name not in CHIMES:
        return None
    if name not in _cache:
        _cache[name] = render(name)
    return _cache[name]
