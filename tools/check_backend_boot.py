#!/usr/bin/env python3
"""Check Vita3K window screenshots of samples/backend_boot against the clear colour the program was showing.

usage: check_backend_boot.py SHOT.png COLOUR [SHOT.png COLOUR ...]     COLOUR in red|green|blue|yellow
exit 0 = all match, 1 = mismatch, 2 = cannot check

The screenshot is of the emulator window only; the 960x544 game area is the bottom 544 rows. Five points inside the
area (not at the edge) are sampled and must all be dominated by the expected colour. The macOS window capture
colour-converts saturated colours (see check_screenshot.py; observed here: pure green reads 146,255,57 and pure
yellow 255,255,57), so the test is by channel dominance (high channels above 200, low channels below 160), not an
exact match. Needs Pillow.
"""
import sys

try:
    from PIL import Image
except ImportError:
    print("Pillow missing; cannot check")
    sys.exit(2)

W, H = 960, 544
EXPECT = {  # channel is "hi" (>200) or "lo" (<160)
    "red": ("hi", "lo", "lo"),
    "green": ("lo", "hi", "lo"),
    "blue": ("lo", "lo", "hi"),
    "yellow": ("hi", "hi", "lo"),
}
POINTS = [(0.5, 0.5), (0.1, 0.1), (0.9, 0.1), (0.1, 0.9), (0.9, 0.9)]

args = sys.argv[1:]
if not args or len(args) % 2:
    print(__doc__)
    sys.exit(2)
bad = 0
for path, colour in zip(args[0::2], args[1::2]):
    try:
        im = Image.open(path).convert("RGB")
    except OSError as e:
        print(f"{path}: cannot open ({e})")
        sys.exit(2)
    if im.width != W or im.height < H:
        print(f"{path}: unexpected size {im.size} (window scaled?); cannot check")
        sys.exit(2)
    top = im.height - H
    ok_all = True
    for nx, ny in POINTS:
        x, y = int(nx * W), top + int(ny * H)
        got = im.getpixel((x, y))
        ok = all((g > 200) if want == "hi" else (g < 160) for g, want in zip(got, EXPECT[colour]))
        ok_all &= ok
        print(f"{path.split('/')[-1]} ({x:3d},{y - top:3d}) got {got} expect {colour} -> {'ok' if ok else 'MISMATCH'}")
    bad += not ok_all
print("PASS" if not bad else f"FAIL: {bad} screenshot(s) do not match")
sys.exit(1 if bad else 0)
