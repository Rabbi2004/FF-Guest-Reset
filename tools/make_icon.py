#!/usr/bin/env python3
"""Generate resources/app.ico (gold tile + dark lightning bolt) in pure Python.

No third-party packages are required: each image is rasterised with supersampled
signed-distance shapes and written as a PNG-compressed icon entry (Vista+ ICO).
"""
from __future__ import annotations

import os
import struct
import sys
import zlib

SIZES = [16, 20, 24, 32, 40, 48, 64, 128, 256]

# Lightning bolt polygon in a 100 x 100 box (same shape as the in-app vector).
BOLT = [(60.0, 2.0), (22.0, 56.0), (47.0, 56.0), (38.0, 98.0), (80.0, 42.0), (54.0, 42.0), (70.0, 2.0)]


def _bolt_norm():
    pts = []
    for x, y in BOLT:
        pts.append((0.135 + x / 100.0 * 0.73, 0.085 + y / 100.0 * 0.83))
    return pts


BOLT_N = _bolt_norm()


def inside_bolt(u: float, v: float) -> bool:
    inside = False
    n = len(BOLT_N)
    j = n - 1
    for i in range(n):
        xi, yi = BOLT_N[i]
        xj, yj = BOLT_N[j]
        if (yi > v) != (yj > v):
            xint = xi + (v - yi) * (xj - xi) / (yj - yi)
            if u < xint:
                inside = not inside
        j = i
    return inside


def rounded_box_sdf(u: float, v: float) -> float:
    half = 0.5 - 0.045
    r = 0.215
    qx = abs(u - 0.5) - (half - r)
    qy = abs(v - 0.5) - (half - r)
    ax = max(qx, 0.0)
    ay = max(qy, 0.0)
    return (ax * ax + ay * ay) ** 0.5 + min(max(qx, qy), 0.0) - r


def mix(a, b, t):
    return a + (b - a) * t


def shade(u: float, v: float):
    """Return (r, g, b, a) floats in 0..1 for a sample at (u, v)."""
    d = rounded_box_sdf(u, v)
    if d > 0.0:
        return (0.0, 0.0, 0.0, 0.0)
    # Diagonal gold gradient (top-left bright -> bottom-right deep amber).
    t = max(0.0, min(1.0, (u * 0.45 + v * 0.55)))
    r = mix(1.0, 1.0, t)
    g = mix(0.84, 0.55, t)
    b = mix(0.42, 0.02, t)
    # Soft top-left highlight.
    dx, dy = u - 0.28, v - 0.20
    glow = max(0.0, 1.0 - (dx * dx + dy * dy) ** 0.5 / 0.55)
    glow = glow * glow * 0.35
    r = mix(r, 1.0, glow)
    g = mix(g, 0.94, glow)
    b = mix(b, 0.70, glow)
    # Inner rim (kept inside the rounded edge).
    if d > -0.016:
        k = 1.0 - (-d) / 0.016
        rim = 0.35 * k * (1.0 - v * 0.6)
        r = mix(r, 1.0, rim)
        g = mix(g, 1.0, rim)
        b = mix(b, 0.95, rim)
    # Lightning bolt.
    if inside_bolt(u, v):
        r, g, b = 0.105, 0.075, 0.020
    return (r, g, b, 1.0)


def render(size: int, ss: int = 4):
    if size >= 128:
        ss = 3
    elif size <= 24:
        ss = 5
    n = size
    inv = 1.0 / (n * ss)
    rows = []
    for py in range(n):
        row = bytearray()
        row.append(0)  # PNG filter: None
        for px in range(n):
            ar = ag = ab = aa = 0.0
            for sy in range(ss):
                v = (py * ss + sy + 0.5) * inv
                for sx in range(ss):
                    u = (px * ss + sx + 0.5) * inv
                    r, g, b, a = shade(u, v)
                    ar += r * a
                    ag += g * a
                    ab += b * a
                    aa += a
            cnt = ss * ss
            a = aa / cnt
            if aa > 0.0:
                r = ar / aa
                g = ag / aa
                b = ab / aa
            else:
                r = g = b = 0.0
            row += bytes(
                (
                    max(0, min(255, int(r * 255.0 + 0.5))),
                    max(0, min(255, int(g * 255.0 + 0.5))),
                    max(0, min(255, int(b * 255.0 + 0.5))),
                    max(0, min(255, int(a * 255.0 + 0.5))),
                )
            )
        rows.append(bytes(row))
    return rows


def encode_png(size: int, rows) -> bytes:
    raw = b"".join(rows)

    def chunk(tag: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")


def build_ico(path: str):
    images = []
    for size in SIZES:
        print(f"  rendering {size}x{size} ...", flush=True)
        png = encode_png(size, render(size))
        images.append((size, png))
    out = bytearray()
    out += struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    for size, png in images:
        dim = 0 if size >= 256 else size
        out += struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32, len(png), offset)
        offset += len(png)
    for _, png in images:
        out += png
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(out)
    print(f"wrote {path} ({len(out)} bytes, {len(images)} sizes)")


if __name__ == "__main__":
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    dest = sys.argv[1] if len(sys.argv) > 1 else os.path.join(root, "resources", "app.ico")
    build_ico(dest)
