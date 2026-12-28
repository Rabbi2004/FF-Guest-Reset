#!/usr/bin/env python3
"""Convert a square PNG logo into a multi-size Windows icon (resources/app.ico).

Pure standard library: decodes 8-bit non-interlaced PNGs (RGB/RGBA/grey/palette),
area-averages them down to every icon size and writes PNG-compressed ICO entries.
Used automatically by build.ps1 when resources/logo.png is newer than app.ico.

Usage: python tools/png_to_ico.py resources/logo.png resources/app.ico
"""
from __future__ import annotations

import os
import struct
import sys
import zlib
from pathlib import Path

SIZES = [16, 20, 24, 32, 40, 48, 64, 128, 256]


def read_png_rgba(path: Path):
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG file")
    pos = 8
    width = height = bitdepth = colortype = interlace = 0
    idat = bytearray()
    plte = b""
    trns = b""
    while pos + 8 <= len(data):
        (length,) = struct.unpack(">I", data[pos:pos + 4])
        tag = data[pos + 4:pos + 8]
        chunk = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if tag == b"IHDR":
            width, height, bitdepth, colortype, _c, _f, interlace = struct.unpack(">IIBBBBB", chunk)
        elif tag == b"PLTE":
            plte = chunk
        elif tag == b"tRNS":
            trns = chunk
        elif tag == b"IDAT":
            idat += chunk
        elif tag == b"IEND":
            break
    if bitdepth != 8:
        raise ValueError(f"unsupported PNG bit depth {bitdepth} (export an 8-bit PNG)")
    if interlace != 0:
        raise ValueError("interlaced PNGs are not supported (export a non-interlaced PNG)")
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}.get(colortype)
    if channels is None:
        raise ValueError(f"unsupported PNG colour type {colortype}")

    raw = zlib.decompress(bytes(idat))
    stride = width * channels
    bpp = channels
    rows = []
    prev = bytearray(stride)
    p = 0
    for _ in range(height):
        ft = raw[p]
        p += 1
        line = bytearray(raw[p:p + stride])
        p += stride
        if ft == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 255
        elif ft == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 255
        elif ft == 3:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((a + prev[i]) >> 1)) & 255
        elif ft == 4:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
        elif ft != 0:
            raise ValueError(f"unknown PNG filter {ft}")
        rows.append(line)
        prev = line

    rgba = bytearray(width * height * 4)
    o = 0
    if colortype == 6:
        for line in rows:
            for x in range(0, stride, 4):
                rgba[o:o + 4] = line[x:x + 4]
                o += 4
    elif colortype == 2:
        for line in rows:
            for x in range(0, stride, 3):
                rgba[o:o + 3] = line[x:x + 3]
                rgba[o + 3] = 255
                o += 4
    elif colortype == 0:
        for line in rows:
            for x in range(stride):
                g = line[x]
                rgba[o:o + 4] = bytes((g, g, g, 255))
                o += 4
    elif colortype == 4:
        for line in rows:
            for x in range(0, stride, 2):
                g, a = line[x], line[x + 1]
                rgba[o:o + 4] = bytes((g, g, g, a))
                o += 4
    else:  # palette
        pal = []
        for i in range(0, len(plte), 3):
            a = trns[i // 3] if i // 3 < len(trns) else 255
            pal.append((plte[i], plte[i + 1], plte[i + 2], a))
        for line in rows:
            for idx in line:
                r, g, b, a = pal[idx]
                rgba[o:o + 4] = bytes((r, g, b, a))
                o += 4
    return width, height, rgba


def resize_rgba(src: bytearray, sw: int, sh: int, dw: int, dh: int) -> bytearray:
    """Area-weighted box resample (works for both down- and up-scaling)."""
    out = bytearray(dw * dh * 4)
    sx_scale = sw / dw
    sy_scale = sh / dh
    for oy in range(dh):
        y0, y1 = oy * sy_scale, (oy + 1) * sy_scale
        iy0, iy1 = int(y0), min(sh, max(int(y0) + 1, int(y1 + 0.999999)))
        for ox in range(dw):
            x0, x1 = ox * sx_scale, (ox + 1) * sx_scale
            ix0, ix1 = int(x0), min(sw, max(int(x0) + 1, int(x1 + 0.999999)))
            ar = ag = ab = aa = wsum = 0.0
            for sy in range(iy0, iy1):
                wy = min(y1, sy + 1.0) - max(y0, float(sy))
                if wy <= 0.0:
                    continue
                base = sy * sw * 4
                for sx in range(ix0, ix1):
                    wx = min(x1, sx + 1.0) - max(x0, float(sx))
                    if wx <= 0.0:
                        continue
                    w = wx * wy
                    i = base + sx * 4
                    a = src[i + 3] / 255.0
                    ar += src[i] * a * w
                    ag += src[i + 1] * a * w
                    ab += src[i + 2] * a * w
                    aa += src[i + 3] * w
                    wsum += w
            o = (oy * dw + ox) * 4
            if wsum > 0.0 and aa > 0.0:
                alpha = aa / wsum
                out[o] = max(0, min(255, int(ar / wsum / (alpha / 255.0) + 0.5)))
                out[o + 1] = max(0, min(255, int(ag / wsum / (alpha / 255.0) + 0.5)))
                out[o + 2] = max(0, min(255, int(ab / wsum / (alpha / 255.0) + 0.5)))
                out[o + 3] = max(0, min(255, int(alpha + 0.5)))
    return out


def encode_png(size: int, rgba: bytearray) -> bytes:
    rows = bytearray()
    stride = size * 4
    for y in range(size):
        rows.append(0)
        rows += rgba[y * stride:(y + 1) * stride]

    def chunk(tag: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(rows), 9)) + chunk(b"IEND", b"")


def convert(src_path: Path, dest_path: Path):
    sw, sh, src = read_png_rgba(src_path)
    images = []
    for size in SIZES:
        print(f"  scaling {size}x{size} ...", flush=True)
        scaled = resize_rgba(src, sw, sh, size, size)
        images.append((size, encode_png(size, scaled)))
    out = bytearray()
    out += struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    for size, png in images:
        dim = 0 if size >= 256 else size
        out += struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32, len(png), offset)
        offset += len(png)
    for _, png in images:
        out += png
    dest_path.parent.mkdir(parents=True, exist_ok=True)
    dest_path.write_bytes(out)
    print(f"wrote {dest_path} ({len(out)} bytes, {len(images)} sizes from {src_path.name} {sw}x{sh})")


if __name__ == "__main__":
    if len(sys.argv) < 3:
        print(__doc__)
        sys.exit(2)
    convert(Path(sys.argv[1]), Path(sys.argv[2]))
