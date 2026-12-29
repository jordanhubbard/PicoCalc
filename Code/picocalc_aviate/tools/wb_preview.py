#!/usr/bin/env python3
"""Render the real scripted W&B screens using the stock PicoCalc bitmap font.

No packages or browser required. This is a software preview, not a hardware capture.
"""

import argparse
import json
import os
import re
import struct
import subprocess
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
COLORS = [
    (255, 255, 255),
    (255, 215, 0),
    (0, 0, 0),
    (0, 0, 0),
    (128, 128, 128),
    (0, 255, 0),
    (255, 255, 255),
    (255, 255, 255),
]
BACKGROUNDS = [
    (0, 0, 0),
    (0, 0, 0),
    (255, 165, 0),
    (255, 215, 0),
    (0, 0, 0),
    (0, 0, 0),
    (15, 50, 90),
    (20, 78, 130),
]


def png(path, pixels, width, height):
    def chunk(kind, data):
        return (
            struct.pack(">I", len(data))
            + kind
            + data
            + struct.pack(">I", zlib.crc32(kind + data))
        )

    raw = b"".join(
        b"\0" + bytes(pixels[y * width * 3 : (y + 1) * width * 3])
        for y in range(height)
    )
    path.write_bytes(
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(raw))
        + chunk(b"IEND", b"")
    )


def render(screen, font):
    data = bytearray(320 * 320 * 3)

    def pixel(x, y, color):
        if 0 <= x < 320 and 0 <= y < 320:
            data[(y * 320 + x) * 3 : (y * 320 + x) * 3 + 3] = bytes(color)

    def rect(x0, y0, x1, y1, color):
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                pixel(x, y, color)

    def glyph(c, x, y, fg, bg):
        start = 4 + (ord(c) - 32) * 12
        for dy in range(12):
            bits = font[start + dy]
            for dx in range(8):
                pixel(x + dx, y + dy, fg if bits & (1 << (7 - dx)) else bg)

    def line(a, b, color):
        x, y = a
        bx, by = b
        dx = abs(bx - x)
        sx = 1 if x < bx else -1
        dy = -abs(by - y)
        sy = 1 if y < by else -1
        err = dx + dy
        while True:
            pixel(x, y, color)
            if x == bx and y == by:
                break
            twice = 2 * err
            if twice >= dy:
                err += dy
                x += sx
            if twice <= dx:
                err += dx
                y += sy

    for row, (text, style) in enumerate(zip(screen["text"], screen["style"])):
        for col, c in enumerate(text):
            glyph(c, col * 8, row * 12, COLORS[style], BACKGROUNDS[style])
    g = screen["graph"]
    if g["enabled"]:
        rect(0, 84, 319, 239, (0, 0, 0))
        envelope = g["envelope"]
        edges = list(zip(envelope, envelope[1:] + envelope[:1]))
        for y in range(84, 240):
            xs = sorted(
                a[0] + int((y - a[1]) * (b[0] - a[0]) / (b[1] - a[1]))
                for a, b in edges
                if a[1] <= y < b[1] or b[1] <= y < a[1]
            )
            for lo, hi in zip(xs[::2], xs[1::2]):
                rect(lo, y, hi, y, (12, 28, 48))
        for a, b in edges:
            line(a, b, (0, 128, 255))
        for a, b in zip(g["path"], g["path"][1:]):
            line(a, b, (0, 255, 255))
        for i, (x, y) in enumerate(g["phase"]):
            if not g.get("phase_mask", 15) & (1 << i):
                continue
            color = (128, 128, 128) if i == 3 else (255, 255, 255)
            rect(x - 2, y - 2, x + 2, y + 2, color)
            label_row = max(
                7, min(19, y // 12 + (-2 if i == 0 else 1 if i == 2 else 0))
            )
            glyph("RTLZ"[i], min(x // 8 + 1, 38) * 8, label_row * 12, color, (0, 0, 0))
        if g["has_failure"]:
            x, y = g["failure"]
            line((x - 3, y - 3), (x + 3, y + 3), (255, 165, 0))
            line((x - 3, y + 3), (x + 3, y - 3), (255, 165, 0))
    drawing = screen.get("drawing", {})
    if drawing.get("lines"):
        inks = [
            (128, 128, 128),
            (255, 255, 255),
            (0, 255, 255),
            (0, 255, 0),
            (255, 165, 0),
            (0, 128, 255),
        ]
        rect(*drawing["bounds"], (0, 0, 0))
        for x0, y0, x1, y1, ink in drawing["lines"]:
            line((x0, y0), (x1, y1), inks[ink])
        for x, y, ink, text in drawing["labels"]:
            for i, c in enumerate(text):
                glyph(c, x + 8 * i, y, inks[ink], (0, 0, 0))
    return data


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument(
        "--font",
        type=Path,
        default=ROOT / ".deps/PicoCalc/Code/picocalc_helloworld/lcdspi/fonts/font1.h",
    )
    ap.add_argument("--out-dir", type=Path, default=ROOT / ".deps/wb-preview")
    ap.add_argument(
        "--profile",
        type=Path,
        help="render this private WBP snapshot instead of the synthetic example",
    )
    args = ap.parse_args()
    args.out_dir.mkdir(parents=True, exist_ok=True)
    subprocess.run(["make", "test_wb"], cwd=ROOT, check=True)
    subprocess.run(
        [
            "python3",
            "tools/wb_import.py",
            "--profile",
            "aircraft/wb_demo.json",
            "--out-dir",
            ".deps/wb-demo",
        ],
        cwd=ROOT,
        check=True,
    )
    subprocess.run(
        [str(ROOT / "test_wb"), "--preview", str(args.profile.resolve())]
        if args.profile
        else [str(ROOT / "test_wb"), str(ROOT / ".deps/wb-demo/DEMO.WBP")],
        cwd=ROOT,
        check=True,
        env=dict(os.environ, AVIATE_WB_CAPTURE_DIR=str(args.out_dir.resolve())),
    )
    source = re.sub(r"//[^\n]*", "", args.font.read_text())
    font = bytes(int(n, 16) for n in re.findall(r"0x([0-9A-Fa-f]{2})", source))
    frames = []
    for i in range(6):
        data = render(json.loads((args.out_dir / f"{i}.json").read_text()), font)
        png(args.out_dir / f"{i}.png", data, 320, 320)
        frames.append(data)
    combined = bytearray(960 * 640 * 3)
    for i, data in enumerate(frames):
        x = (i % 3) * 320
        y = (i // 3) * 320
        for row in range(320):
            start = ((y + row) * 960 + x) * 3
            combined[start : start + 960] = data[row * 960 : (row + 1) * 960]
    png(args.out_dir / "preview.png", combined, 960, 640)
    print("Software preview:", args.out_dir / "preview.png")


if __name__ == "__main__":
    main()
