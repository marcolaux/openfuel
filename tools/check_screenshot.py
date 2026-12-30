#!/usr/bin/env python3
"""Check the Vita3K window screenshot of gxm_smoke step 5 against the expected colours.

usage: check_screenshot.py screenshot.png     (exit 0 = all probes match, 1 = mismatch, 2 = cannot check)

The screenshot is of the emulator window only; the 960x544 game area is the bottom 544 rows (title bar above).
Probe positions are the same as readback_check() in samples/gxm_smoke/main.c. Needs Pillow.

The macOS window capture is colour-converted (saturated colours move by up to about 55 per channel, e.g. orange
255,64,32 reads 222,64,34; grey and the dark background are unchanged), so saturated probes use tolerance 70:
enough to tell orange from blue from background, and to show the v direction of the checker, not an exact match.
"""
import sys

try:
    from PIL import Image
except ImportError:
    print("Pillow missing; cannot check")
    sys.exit(2)

W, H = 960, 544
# (name, ndc x, ndc y, expected rgb, tolerance)
PROBES = [
    ("background", -0.2, -0.8, (26, 26, 46), 6),
    ("triangle centroid", -0.66, -0.0833, (85, 85, 85), 10),
    ("quad cell orange", -0.21, 0.35, (255, 64, 32), 70),
    ("quad cell blue", -0.15, 0.35, (64, 192, 255), 70),
    ("rt quad background", 0.4344, 0.376, (26, 26, 46), 8),
    ("rt quad cell orange", 0.54, 0.2, (255, 64, 32), 70),
    ("rt quad cell blue", 0.588, 0.2, (64, 192, 255), 70),
]

im = Image.open(sys.argv[1]).convert("RGB")
if im.width != W or im.height < H:
    print(f"unexpected screenshot size {im.size} (window scaled?); cannot check")
    sys.exit(2)
top = im.height - H
bad = 0
for name, nx, ny, exp, tol in PROBES:
    x = int((nx + 1) * 0.5 * W)
    y = top + int((1 - ny) * 0.5 * H)
    got = im.getpixel((x, y))
    ok = all(abs(g - e) <= tol for g, e in zip(got, exp))
    bad += not ok
    print(f"probe {name:<20} ({x:3d},{y - top:3d}) got {got} expect {exp} -> {'ok' if ok else 'MISMATCH'}")
print("PASS" if not bad else f"FAIL: {bad} mismatches")
sys.exit(1 if bad else 0)
