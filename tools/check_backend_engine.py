#!/usr/bin/env python3
r"""Check a Vita3K window screenshot of samples/backend_engine against its ENGINE PROBE lines.

usage: check_backend_engine.py PROGRAM.log SCREENSHOT.png
exit 0 = every ENGINE PROBE matches, 1 = mismatch, 2 = cannot check

The screenshot is of the emulator window only; the 960x544 game area is the bottom 544 rows.
PROGRAM.log holds "ENGINE PROBE x y want label" lines emitted by samples/backend_engine/main.cpp,
covering SlotForBitmap (format 12 A8R8G8B8 point-filtered quadrants, format 13 24-bit X8R8G8B8
Expand24To32, format 30 embedded DDS A8R8G8B8 and swizzled DXT1), SetDefaultMaterial (null material ->
yellow), SetDefaultBitmap (stale handle -> blue), SetFont + DrawString (plain white, ^900 red, and
1-px black \xB5 outline), camera-driven SetupViewport 3D projection (magenta world-space quad drawn
without manual SetViewMatrix/SetProjectionMatrix), and Virtual77's built-in 8x8 ASCII fallback debug
font (white, ^090 green, hollow clear interior, and 1-px black outline). Also verifies that every
STEP line in PROGRAM.log (including slab sub-allocator stats and Virtual8/16/17/35/38/77 checks)
passed with 0 stubs entered.

The macOS window capture colour-converts saturated colours (e.g. pure green -> ~(146, 255, 57); see
check_backend_draw2d.py), so colours are tested by channel dominance (hi > 200, lo < 160), clear grey 0.2
(~51) by 25 <= c < 110 in all channels, and 1-px black outline by all channels < 25. Needs Pillow.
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
    step_lines = []
    stub_hits = []
    try:
        with open(log_path, errors="replace") as f:
            for line in f:
                m = re.search(r"ENGINE PROBE (-?\d+) (-?\d+) (\S+) (.*)$", line)
                if m:
                    probes.append((int(m.group(1)), int(m.group(2)), m.group(3), m.group(4).strip()))
                sm = re.search(r"(STEP \d+\s+(?:PASS|FAIL):.*)$", line)
                if sm:
                    step_lines.append(sm.group(1).strip())
                if "STUB first call:" in line:
                    stub_hits.append(line.strip())
    except OSError as e:
        print(f"cannot open log ({e})")
        return 2

    if not probes:
        print("no ENGINE PROBE lines; cannot check")
        return 2

    log_bad = 0
    if step_lines:
        required_tags = (
            ("STEP 6 PASS", "slab sub-allocator"),
            ("STEP 7 PASS", "camera SetupViewport"),
            ("STEP 8 PASS", "bounded virtuals"),
        )
        for sl in step_lines:
            if " FAIL:" in sl:
                print(f"  log fail: {sl}")
                log_bad += 1
        for prefix, desc in required_tags:
            if not any(sl.startswith(prefix) for sl in step_lines):
                print(f"  missing {prefix} ({desc}) in log")
                log_bad += 1
    for sh in stub_hits:
        print(f"  unexpected stub entered: {sh}")
        log_bad += 1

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
            print(f"  {label:42s} ({x:3d},{y:3d}) out of bounds -> MISMATCH")
            bad += 1
            continue
        px = im.getpixel((x, top + y))
        ok = match(px, want)
        bad += not ok
        print(f"  {label:42s} ({x:3d},{y:3d}) want {want:7s} got {px} -> {'ok' if ok else 'MISMATCH'}")

    total = len(probes)
    print(f"{total - bad}/{total} probes match")
    if log_bad:
        print(f"FAIL: {log_bad} log check(s) and {bad} probe(s) failed")
        return 1
    print("PASS" if not bad else f"FAIL: {bad} probe(s) do not match")
    return 1 if bad else 0


sys.exit(main())
