#!/usr/bin/env python3
"""Render scripted E6B screens with the actual PicoCalc font and vector geometry."""

import argparse
import json
import os
import re
import subprocess
from pathlib import Path

from wb_preview import ROOT, png, render


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out-dir", type=Path, default=ROOT / ".deps/e6b-preview")
    parser.add_argument(
        "--font",
        type=Path,
        default=ROOT / ".deps/PicoCalc/Code/picocalc_helloworld/lcdspi/fonts/font1.h",
    )
    args = parser.parse_args()
    args.out_dir.mkdir(parents=True, exist_ok=True)
    subprocess.run(["make", "test_e6b_ui"], cwd=ROOT, check=True)
    subprocess.run(
        [str(ROOT / "test_e6b_ui")],
        cwd=ROOT,
        check=True,
        env=dict(os.environ, AVIATE_E6B_CAPTURE_DIR=str(args.out_dir.resolve())),
    )
    source = re.sub(r"//[^\n]*", "", args.font.read_text())
    font = bytes(int(n, 16) for n in re.findall(r"0x([0-9A-Fa-f]{2})", source))
    names = ("wind", "crosswind", "tailwind", "invalid")
    combined = bytearray(640 * 640 * 3)
    for i, name in enumerate(names):
        data = render(json.loads((args.out_dir / f"{name}.json").read_text()), font)
        png(args.out_dir / f"{name}.png", data, 320, 320)
        x, y = (i % 2) * 320, (i // 2) * 320
        for row in range(320):
            start = ((y + row) * 640 + x) * 3
            combined[start : start + 960] = data[row * 960 : (row + 1) * 960]
    png(args.out_dir / "preview.png", combined, 640, 640)
    print("Software preview:", args.out_dir / "preview.png")


if __name__ == "__main__":
    main()
