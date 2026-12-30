#!/usr/bin/env python3
"""Check a Vita3K window screenshot of samples/fuel_boot against its BOOT PROBE lines.

usage: check_fuel_boot.py PROGRAM.log SCREENSHOT.png
exit 0 = every BOOT PROBE matches, 1 = mismatch, 2 = cannot check

The screenshot is of the emulator window only; the 960x544 game area is the bottom 544 rows.
PROGRAM.log holds "BOOT PROBE x y want label" lines emitted by samples/fuel_boot/main.cpp.
Colour matching uses channel dominance (hi > 200, lo < 160) to account for macOS window capture
colour-space conversion, plus clear grey (25 <= c < 110) and black (< 25). Needs Pillow.
"""
import re
import sys

try:
    from PIL import Image
except ImportError:
    print("Pillow missing; cannot check")
    sys.exit(2)

W, H = 960, 544

PATTERNS = {
    "red":     ("hi", "lo", "lo"),
    "green":   ("lo", "hi", "lo"),
    "blue":    ("lo", "lo", "hi"),
    "cyan":    ("lo", "hi", "hi"),
    "magenta": ("hi", "lo", "hi"),
    "yellow":  ("hi", "hi", "lo"),
    "white":   ("hi", "hi", "hi"),
}


def match(px, want):
    if want in ("clear", "grey"):
        return all(25 <= c < 110 for c in px)
    if want == "black":
        return all(c < 25 for c in px)
    if want == "mid":
        return all(100 <= c <= 165 for c in px)
    pat = PATTERNS.get(want)
    if pat is None:
        raise ValueError(f"unknown colour class {want!r}")
    return all((c > 200) if w == "hi" else (c < 160) for c, w in zip(px, pat))


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    arg1, arg2 = sys.argv[1], sys.argv[2]
    if arg1.lower().endswith(".png") and not arg2.lower().endswith(".png"):
        shot_path, log_path = arg1, arg2
    else:
        log_path, shot_path = arg1, arg2

    probes = []
    try:
        with open(log_path, errors="replace") as f:
            for line in f:
                m = re.search(r"BOOT PROBE (-?\d+) (-?\d+) (\S+) (.*)$", line)
                if m:
                    probes.append((int(m.group(1)), int(m.group(2)), m.group(3), m.group(4).strip()))
    except OSError as e:
        print(f"cannot open log ({e})")
        return 2

    if not probes:
        print("no BOOT PROBE lines; cannot check")
        return 2

    try:
        im = Image.open(shot_path).convert("RGB")
    except OSError as e:
        print(f"cannot open screenshot ({e})")
        return 2

    if im.width == 2 * W and im.height >= 2 * H:
        im = im.crop((0, im.height - 2 * H, 2 * W, im.height)).resize((W, H), Image.NEAREST)
    if im.width != W or im.height < H:
        print(f"unexpected size {im.size} (window scaled?); cannot check")
        return 2

    top = im.height - H
    bad = 0
    for x, y, want, label in probes:
        if not (0 <= x < W and 0 <= y < H):
            print(f"  {label:36s} ({x:3d},{y:3d}) out of bounds -> MISMATCH")
            bad += 1
            continue
        px = im.getpixel((x, top + y))
        ok = match(px, want)
        bad += not ok
        print(f"  {label:36s} ({x:3d},{y:3d}) want {want:7s} got {px} -> {'ok' if ok else 'MISMATCH'}")

    total = len(probes)
    print(f"{total - bad}/{total} probes match")
    print("PASS" if not bad else f"FAIL: {bad} probe(s) do not match")
    return 1 if bad else 0


sys.exit(main())
