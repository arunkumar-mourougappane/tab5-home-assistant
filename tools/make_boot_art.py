#!/usr/bin/env python3
"""Turns a line-art PNG into live/boot_art.h: the picture the start-up screen fades in behind everything else.
   tools/make_boot_art.py picture.png [--width 920] [--preview out.png]

The picture is read as ink: alpha for an image with alpha, else how dark it is. It is cropped to the ink, scaled to --width (area
average, so thin lines stay even) and stored as one byte per pixel, run-length coded: a 0 byte is followed by the number of zeros
(1 to 255), any other byte stands for itself. A byte is (tint << 6) | ink, ink 1 to 63 (0 is no ink). The tint (0 face, 1 V-fin and
antennae, 2 lower half) is a guess from where the pixel is on this particular head; the firmware owns the colours.
Pure Python, no packages. Neither the picture nor live/boot_art.h is kept in git (the artwork is not ours); without the header the start-up
screen has no picture."""
import argparse, struct, sys, zlib
from pathlib import Path

root = Path(__file__).resolve().parent.parent


def read_png(path):
    d = Path(path).read_bytes()
    assert d[:8] == b"\x89PNG\r\n\x1a\n", "not a PNG"
    pos, idat, ihdr = 8, b"", None
    while pos < len(d):
        n, typ = struct.unpack(">I4s", d[pos:pos + 8])
        body = d[pos + 8:pos + 8 + n]
        if typ == b"IHDR": ihdr = struct.unpack(">IIBBBBB", body)
        elif typ == b"IDAT": idat += body
        pos += 12 + n
    w, h, depth, ctype, _, _, inter = ihdr
    assert depth == 8 and inter == 0, "only 8-bit, not interlaced"
    ch = {0: 1, 2: 3, 4: 2, 6: 4}[ctype]
    raw = zlib.decompress(idat)
    stride = w * ch
    rows, prev = [], bytearray(stride)
    p = 0
    for _ in range(h):
        f = raw[p]; line = bytearray(raw[p + 1:p + 1 + stride]); p += 1 + stride
        if f == 1:
            for i in range(ch, stride): line[i] = (line[i] + line[i - ch]) & 255
        elif f == 2:
            for i in range(stride): line[i] = (line[i] + prev[i]) & 255
        elif f == 3:
            for i in range(stride): line[i] = (line[i] + (((line[i - ch] if i >= ch else 0) + prev[i]) >> 1)) & 255
        elif f == 4:
            for i in range(stride):
                a = line[i - ch] if i >= ch else 0; b = prev[i]; c = prev[i - ch] if i >= ch else 0
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
        rows.append(line); prev = line
    ink = []
    for line in rows:
        r = []
        for x in range(w):
            px = line[x * ch:(x + 1) * ch]
            if ctype == 4: r.append(px[1] * (255 - px[0]) // 255)
            elif ctype == 6: r.append(px[3] * (255 - (px[0] + px[1] + px[2]) // 3) // 255)
            elif ctype == 0: r.append(255 - px[0])
            else: r.append(255 - (px[0] + px[1] + px[2]) // 3)
        ink.append(r)
    return w, h, ink


def crop(w, h, ink, thr=8):
    xs = [x for r in ink for x, v in enumerate(r) if v > thr]
    ys = [y for y, r in enumerate(ink) if max(r) > thr]
    x0, x1, y0, y1 = min(xs), max(xs) + 1, min(ys), max(ys) + 1
    return x1 - x0, y1 - y0, [r[x0:x1] for r in ink[y0:y1]]


def weights(n_in, n_out):
    """For each output index the (input index, weight) pairs of an area average."""
    s = n_in / n_out
    out = []
    for o in range(n_out):
        a, b = o * s, (o + 1) * s
        i0, i1 = int(a), min(n_in - 1, int(b - 1e-9))
        out.append([(i, (min(b, i + 1) - max(a, i)) / s) for i in range(i0, i1 + 1)])
    return out


def scale(w, h, ink, nw):
    nh = max(1, round(h * nw / w))
    wx, wy = weights(w, nw), weights(h, nh)
    tmp = [[sum(r[i] * k for i, k in col) for col in wx] for r in ink]
    out = [[min(255, round(sum(tmp[j][x] * k for j, k in row))) for x in range(nw)] for row in wy]
    return nw, nh, out


def tint_of(x, y, w, h):
    """0 face, 1 the V-fin blades and the two tall antennae, 2 the lower half. Geometry of the 1024-wide original."""
    X, Y = x * 1024 / w, y * 1024 / w
    for cx in (X, 1024 - X):
        if cx < 500 and abs(Y - (75 + 0.755 * cx)) < 70: return 1
        if 330 < cx < 450 and Y < 400 and abs(cx - (355 + 0.19 * Y)) < 22: return 1
    return 2 if y > h * 0.62 else 0


def pack(ink, w, h):
    out = []
    for y, r in enumerate(ink):
        for x, v in enumerate(r):
            out.append(0 if v == 0 else (tint_of(x, y, w, h) << 6) | max(1, (v * 63 + 127) // 255))
    return out


def rle(flat):
    out, z = bytearray(), 0
    for v in flat:
        if v == 0:
            z += 1
            if z == 255: out += b"\x00\xff"; z = 0
        else:
            if z: out += bytes((0, z)); z = 0
            out.append(v)
    if z: out += bytes((0, z))
    return bytes(out)


def write_png(path, w, h, rows_rgb):
    raw = b"".join(b"\x00" + bytes(r) for r in rows_rgb)
    def chunk(t, b): return struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
    Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                           + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("png"); ap.add_argument("--width", type=int, default=920); ap.add_argument("--preview"); ap.add_argument("--mask")
    a = ap.parse_args()
    w, h, ink = read_png(a.png)
    w, h, ink = crop(w, h, ink)
    w, h, ink = scale(w, h, ink, a.width)
    flat = pack(ink, w, h)
    z = rle(flat)
    rows = []
    for i in range(0, len(z), 20):
        rows.append("  " + ", ".join(f"{b}" for b in z[i:i + 20]) + ",")
    (root / "live" / "boot_art.h").write_text(
        "#pragma once\n"
        f"// Generated by tools/make_boot_art.py. Do not edit. {w} x {h} ink, {len(z)} bytes run-length coded (see the tool for the format).\n"
        "#include <cstdint>\n\nnamespace live {\nnamespace boot_art {\n"
        f"inline constexpr int kW = {w}, kH = {h};\n"
        "inline constexpr uint8_t kRle[] = {\n" + "\n".join(rows) + "\n};\n}  // namespace boot_art\n}  // namespace live\n")
    print(f"{w} x {h}, {len(z)} bytes coded ({100 * len(z) // len(flat)}% of raw)")
    if a.mask:   # the ink as 8-bit grey (for mock-ups)
        Path(a.mask).write_text("\n".join(" ".join(map(str, r)) for r in ink))
    if a.preview:   # the ink in the firmware's line colour on its background, 1280 x 720, centred
        bg, line = (0x03, 0x0A, 0x10), (0x1B, 0x5A, 0x70)
        W, H, ox, oy = 1280, 720, (1280 - w) // 2, (720 - h) // 2
        img = [[bg] * W for _ in range(H)]
        for y in range(h):
            for x in range(w):
                v = ink[y][x]
                if v: img[oy + y][ox + x] = tuple((bg[k] * (255 - v) + line[k] * v) // 255 for k in range(3))
        write_png(a.preview, W, H, [[c for px in r for c in px] for r in img])


main()
