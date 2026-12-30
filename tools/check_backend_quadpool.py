#!/usr/bin/env python3
"""Check a Vita3K window screenshot of samples/backend_quadpool against the scene it draws.

usage: check_backend_quadpool.py SHOT.png        exit 0 = all match, 1 = mismatch, 2 = cannot check

The screenshot is of the emulator window only; the 960x544 game area is the bottom 544 rows. Colours are tested by
channel dominance (hi > 200, lo < 160; the macOS window capture colour-converts saturated colours, see
check_backend_boot.py), the clear colour is grey 0.2 (all channels < 110).

Scene (samples/backend_quadpool/main.cpp): 80 x 33 grid of 10 x 10 quads, pitch 12, quad (c, r) at
(12c + 1, 12r + 1), hue (c + r) % 6 = red green blue yellow cyan magenta. The pool buffer holds 8192 records = 2048 quads,
so rows 0..24 come from the first pool buffer and rows 25..32 from the second (pool growth). Row 5 reserves two quads it
does not commit (at (860,480) and (830,480)); they must not appear.

Queued drawing (docs/BACKEND.md): the draws come out in the order of the queue's sort key, not in call order.
  kind rule  the blended red strip is called BEFORE the opaque white one; the opaque one (kind 0xF) is drawn first, so
             red-on-white shows where they overlap (with call order the white strip would cover the red one).
  pass rule  a DrawQuadRect (dynamic batch, sort byte 3) called BEFORE a pool strip (sort byte 0) is drawn AFTER it: the
             blue quad (700,450)-(760,520) covers the magenta strip x 720..800, y 430..500 where they overlap.
Dynamic batch (Virtual92 / Virtual93), x 880..940: A yellow (880,430)-(940,470), B cyan (880,480)-(940,510) of which only
4 of 8 reserved vertices are committed (the other 4 would draw a red band at y 415..425), C magenta (880,518)-(940,538);
the gaps between them stay grey (joins are degenerate).
"""
import sys

try:
    from PIL import Image
except ImportError:
    print("Pillow missing; cannot check")
    sys.exit(2)

W, H = 960, 544
RED, GREEN, BLUE = ("hi", "lo", "lo"), ("lo", "hi", "lo"), ("lo", "lo", "hi")
YELLOW, CYAN, MAGENTA = ("hi", "hi", "lo"), ("lo", "hi", "hi"), ("hi", "lo", "hi")
WHITE = ("hi", "hi", "hi")
GREY = ("dark",) * 3
HUES = [RED, GREEN, BLUE, YELLOW, CYAN, MAGENTA]
# alpha 0.5 red over white: red stays high, green / blue about half
RED_ON_WHITE = ("hi", "mid", "mid")
# alpha 0.5 red over the grey clear (0.2): red about 0.6, green / blue about 0.1
RED_ON_GREY = ("mid2", "lo", "lo")

PROBES = []


def cell(c, r, tag=""):
    PROBES.append((f"grid ({c},{r}) {tag}".strip(), 12 * c + 6, 12 * r + 6, HUES[(c + r) % 6], 0))


for c, r in [(0, 0), (1, 0), (2, 0), (3, 0), (4, 0), (5, 0), (79, 0), (40, 4), (0, 5), (79, 5), (41, 12), (0, 24), (79, 24)]:
    cell(c, r, "first pool buffer")
for c, r in [(0, 25), (1, 25), (2, 26), (3, 27), (40, 28), (79, 31), (78, 32), (79, 32)]:
    cell(c, r, "second pool buffer")
PROBES += [
    # gaps between quads show the clear colour
    ("gap between grid quads",           12 * 10 + 11, 12 * 10 + 5, GREY, 0),
    ("gap below row 30",                 12 * 30 + 11, 12 * 30 + 5 - 0, GREY, 0),
    ("clear below the grid",             480, 405, GREY, 0),
    ("uncommitted quad (860,480) absent", 870, 490, GREY, 0),
    ("uncommitted quad (830,480) absent", 840, 490, GREY, 0),
    ("DrawTriangleRecords green",        70, 450, GREEN, 0),
    ("clear outside the triangle",       25, 495, GREY, 0),
    ("DrawStripRecords cyan left",       215, 430, CYAN, 0),
    ("DrawStripRecords cyan right",      265, 490, CYAN, 0),
    ("DrawStripRecords2 yellow left",    355, 430, YELLOW, 0),
    ("DrawStripRecords2 yellow right",   405, 490, YELLOW, 0),
    ("opaque white strip only",          580, 430, WHITE, 0),
    ("blended red over white",           620, 470, RED_ON_WHITE, 0),
    ("blended red over clear",           660, 510, RED_ON_GREY, 0),
    ("clear right of the strips",        850, 470, GREY, 0),
    # pass rule: the batch quad (called first) is on top of the pool strip (called second)
    ("pass rule: batch quad over pool strip", 740, 475, BLUE, 0),
    ("pass rule: pool strip alone",       790, 440, MAGENTA, 0),
    ("pass rule: batch quad alone",       710, 510, BLUE, 0),
    # dynamic batch
    ("batch A yellow",                    910, 450, YELLOW, 0),
    ("batch B cyan",                      910, 495, CYAN, 0),
    ("batch C magenta",                   910, 528, MAGENTA, 0),
    ("batch B: uncommitted vertices not drawn", 910, 420, GREY, 0),
    ("batch join gap A / B stays clear",  910, 475, GREY, 0),
    ("batch join gap B / C stays clear",  910, 514, GREY, 0),
    ("batch: left of A stays clear",      870, 450, GREY, 0),
]


def match(px, want):
    out = []
    if want[0] == "dark":
        return all(c < 110 for c in px)
    for c, w in zip(px, want):
        if w == "hi":
            out.append(c > 200)
        elif w == "lo":
            out.append(c < 160)
        elif w == "mid":
            out.append(80 < c < 190)
        elif w == "mid2":
            out.append(110 < c < 200)
    return all(out)


if len(sys.argv) != 2:
    print(__doc__)
    sys.exit(2)
try:
    im = Image.open(sys.argv[1]).convert("RGB")
except OSError as e:
    print(f"cannot open ({e})")
    sys.exit(2)
if im.width != W or im.height < H:
    print(f"unexpected size {im.size} (window scaled?); cannot check")
    sys.exit(2)
top = im.height - H
bad = 0
for name, x, y, want, rad in PROBES:
    px = im.getpixel((x, top + y))
    ok = match(px, want)
    bad += not ok
    print(f"{name:40s} ({x:3d},{y:3d}) got {px} -> {'ok' if ok else 'MISMATCH'}")
print("PASS" if not bad else f"FAIL: {bad} probe(s) do not match")
sys.exit(1 if bad else 0)
