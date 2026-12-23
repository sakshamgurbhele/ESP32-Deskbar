"""Writes the sample pictures for picture_test.c: every PNG kind and filter, and JPEGs (made by macOS's sips)."""
import math, struct, subprocess, sys, zlib
from pathlib import Path

out = Path(sys.argv[1])
out.mkdir(parents=True, exist_ok=True)
W, H = 40, 30


def px(x, y):
    return x * 255 // (W - 1), y * 255 // (H - 1), (x * 7 + y * 13) % 256, 255 if x < 20 else y * 8


def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))


def filtered(rows, bpp):
    raw, up = b"", bytes(len(rows[0]))
    for y, r in enumerate(rows):
        f, line = y % 5, bytearray()
        for i, v in enumerate(r):
            a, b, c = (r[i - bpp] if i >= bpp else 0), up[i], (up[i - bpp] if i >= bpp else 0)
            p = a + b - c
            near = min((abs(p - a), 0, a), (abs(p - b), 1, b), (abs(p - c), 2, c))[2]
            line.append((v - (0, a, b, (a + b) // 2, near)[f]) & 255)
        raw += bytes([f]) + bytes(line)
        up = r
    return raw


def png(name, kind, bits, rows, bpp, extra=b"", w=W, h=H, lace=0, split=100):
    z = zlib.compress(filtered(rows, bpp))
    data = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, bits, kind, 0, 0, lace)) + extra
    for i in range(0, len(z), split):
        data += chunk(b"IDAT", z[i:i + split])
    (out / name).write_bytes(data + chunk(b"IEND", b""))


png("rgba.png", 6, 8, [b"".join(bytes(px(x, y)) for x in range(W)) for y in range(H)], 4)
png("rgb.png", 2, 8, [b"".join(bytes(px(x, y)[:3]) for x in range(W)) for y in range(H)], 3)
png("grey.png", 0, 8, [bytes(px(x, y)[0] for x in range(W)) for y in range(H)], 1)
png("greya.png", 4, 8, [b"".join(bytes((px(x, y)[0], px(x, y)[3])) for x in range(W)) for y in range(H)], 2)
pal = chunk(b"PLTE", bytes(range(48))) + chunk(b"tRNS", bytes(range(100, 110)))
png("pal4.png", 3, 4, [bytes(((x * 2 + y) % 16) << 4 | (x * 2 + 1 + y) % 16 for x in range(W // 2)) for y in range(H)], 1, pal)
png("laced.png", 6, 8, [bytes(W * 4)] * H, 4, lace=1)
png("huge.png", 6, 8, [bytes(16)], 4, w=60000, h=60000)

# a made-up album cover, 640 x 640 and a wide one
def cover(w, h):
    rows = []
    for y in range(h):
        r = bytearray()
        for x in range(w):
            u, v = x / w - .5, y / h - .5
            d, s = math.hypot(u + .08, v - .05), math.sin((u * 3 + v * 5) * 6)
            sun = d < .27
            r += bytes((250, int(150 + 90 * v), 90) if sun else (int(60 + 70 * (v + .5) + 14 * s), int(28 + 30 * (u + .5)), int(110 + 60 * (.5 - v) + 10 * s)))
        rows.append(bytes(r))
    return rows


for name, w, h in (("cover", 640, 640), ("wide", 320, 180), ("tiny", 9, 7)):
    png(name + ".png", 2, 8, cover(w, h), 3, w=w, h=h, split=60000)
    subprocess.run(["sips", "-s", "format", "jpeg", "-s", "formatOptions", "90", str(out / (name + ".png")), "--out", str(out / (name + ".jpg"))], check=True, capture_output=True)
