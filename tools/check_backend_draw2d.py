#!/usr/bin/env python3
"""Check a Vita3K window screenshot of samples/backend_draw2d against the scene it draws.

usage: check_backend_draw2d.py SHOT.png        exit 0 = all match, 1 = mismatch, 2 = cannot check

The screenshot is of the emulator window only; the 960x544 game area is the bottom 544 rows. Every probe is a point
(or, for 1-pixel lines, a small window searched for a matching pixel) at a place samples/backend_draw2d/main.cpp draws.
The macOS window capture colour-converts saturated colours (see check_backend_boot.py), so colours are tested by
channel dominance (hi > 200, lo < 160), not exact values. The clear colour is grey 0.2 (about 51): all channels < 110.
Needs Pillow.

Corrected conventions (docs/CONVENTIONS_CHECK.md; each probe names the row): lines land on the row / column of their integer
coordinate (D16), a line with alpha 0.5 is not blended (D9 / D18), 0.25 vertex colour reads as mid grey (x2, D14), a quad of
alpha 0.5 is blended, the flag byte switches the depth test (D7 / D10: a pair of quads at z 0.3 and 0.6 overlapping, flag 1
keeps the nearer, flag 0 draws the later one over it), the cross marker and the projected line take view-space points (L1 / L2),
and the text glyph quads sit where the advance and the newline put them (L3, with the outline).

The last probes check the two textured quads (point-filtered A8R8G8B8 checker, linear R5G6B5): texel colours at texel
centres, two points 3 px either side of a point-filtered texel edge (a linear filter would blend them), and a blend
between two texels of the linear one.
"""
import sys

try:
    from PIL import Image
except ImportError:
    print("Pillow missing; cannot check")
    sys.exit(2)

W, H = 960, 544
RED, GREEN, BLUE = ("hi", "lo", "lo"), ("lo", "hi", "lo"), ("lo", "lo", "hi")
CYAN, MAGENTA, WHITE, YELLOW = ("lo", "hi", "hi"), ("hi", "lo", "hi"), ("hi", "hi", "hi"), ("hi", "hi", "lo")
GREY = ("dark",) * 3
MID = ("mid",) * 3            # 100..160 in every channel
BLACK = ("black",) * 3        # < 25 in every channel
GREEN_FULL = ("lo", "gmin", "lo")  # green channel above 170 (a blended 0.8 green over grey 0.2 reads about 128)
BLENDED = ("lighter",) * 3    # 130..200 in every channel (white at alpha 0.5 over grey 0.2 = 0.6)

# (name, x, y, expected, search radius in pixels)
PROBES = [
    ("DrawQuadRect red",        140, 120, RED, 0),
    ("DrawQuad2D green",        400, 120, GREEN, 0),
    ("gradient top (yellow)",   660,  60, YELLOW, 0),
    ("gradient bottom (blue)",  660, 180, BLUE, 0),
    ("DrawTriangle2D cyan",     160, 440, CYAN, 0),
    ("DrawFan2D top",           400, 345, MAGENTA, 0),
    ("DrawFan2D left",          345, 400, MAGENTA, 0),
    ("DrawFan2D right",         455, 400, MAGENTA, 0),
    ("DrawFan2D bottom",        400, 455, MAGENTA, 0),
    ("DrawStrip2D white left",  590, 350, WHITE, 0),
    ("DrawStrip2D white right", 650, 350, WHITE, 0),
    ("DrawLine2D on row 500",   730, 500, GREEN, 0),
    ("D16 row 499 clear",       730, 499, GREY, 0),
    ("D16 row 501 clear",       730, 501, GREY, 0),
    ("D16 column 930",          930, 350, GREEN, 0),
    ("D16 column 929 clear",    929, 350, GREY, 0),
    ("D16 column 931 clear",    931, 350, GREY, 0),
    ("D9 line alpha 0.5 not blended (green > 170)", 730, 520, GREEN_FULL, 0),
    ("cross horizontal arm",    785, 350, RED, 0),
    ("cross vertical arm",      800, 335, RED, 0),
    ("L2 cross row above clear", 785, 349, GREY, 0),
    ("L1 projected line on row 450", 740, 450, YELLOW, 0),
    ("L1 row 449 clear",        740, 449, GREY, 0),
    ("L1 row 451 clear",        740, 451, GREY, 0),
    ("D14 x2: 0.25 reads mid grey", 140, 245, MID, 0),
    ("D9 alpha 0.5 quad is blended", 400, 260, BLENDED, 0),
    ("D7 flag 1 / 1: overlap keeps the first (red)", 605, 260, RED, 0),
    ("D7 flag 1 / 1: first only (red)",  575, 260, RED, 0),
    ("D7 flag 1 / 1: second only (blue)", 635, 260, BLUE, 0),
    ("D7 flag 1 / 0: overlap shows the second (blue)", 715, 260, BLUE, 0),
    ("D7 flag 1 / 0: first only (red)",  685, 260, RED, 0),
    ("L3 text 'A' (red)",       795, 240, RED, 0),
    ("L3 text 'B' (blue)",      806, 240, BLUE, 0),
    ("L3 text after the newline 'B' (blue)", 796, 251, BLUE, 0),
    ("L3 text after the newline 'A' (red)",  807, 251, RED, 0),
    ("L3 text right of 'B' clear", 815, 240, GREY, 0),
    ("L3 outlined 'A' (red)",   845, 240, RED, 0),
    ("L3 outline pixel left of 'A' (black)", 839, 240, BLACK, 0),
    ("D14 x2 with a texture: 0.25 x white reads mid grey", 905, 260, MID, 0),
    # places that must still show the clear colour
    ("clear, top left corner",   10,  10, GREY, 0),
    ("clear, between quads",    270, 120, GREY, 0),
    ("clear, below the fan",    400, 510, GREY, 0),
    ("clear, right of cross",   900, 350, GREY, 0),
    ("clear, outside triangle", 60, 300, GREY, 0),
    # textured quads. A: A8R8G8B8 4x4 checker red/blue, point filter, quad (780,30)-(940,110), texel 40 x 20,
    # texel (0,0) red. B: R5G6B5 2x2 (red green / blue white), linear filter, quad (780,130)-(940,210), texel 80 x 40.
    ("tex A texel (0,0) red",    800,  40, RED, 0),
    ("tex A texel (1,0) blue",   840,  40, BLUE, 0),
    ("tex A texel (0,1) blue",   800,  60, BLUE, 0),
    ("tex A texel (2,1) blue",   880,  60, BLUE, 0),
    ("tex A texel (3,3) red",    920, 100, RED, 0),
    ("tex A point, 3px left of a texel edge",  817, 40, RED, 0),
    ("tex A point, 3px right of a texel edge", 823, 40, BLUE, 0),
    ("tex B texel (0,0) red",    820, 150, RED, 0),
    ("tex B texel (1,0) green",  900, 150, GREEN, 0),
    ("tex B texel (0,1) blue",   820, 190, BLUE, 0),
    ("tex B texel (1,1) white",  900, 190, WHITE, 0),
    ("tex B linear, texel edge is a red/green mix", 860, 150, ("not", RED, GREEN), 0),
    ("clear, below tex B",       860, 240, GREY, 0),
]


def match(px, want):
    if want[0] == "not":  # none of the listed colours (a blend between them)
        return not any(match(px, w) for w in want[1:])
    if want[0] == "dark":
        return all(c < 110 for c in px)
    if want[0] == "mid":
        return all(100 <= c <= 160 for c in px)
    if want[0] == "black":
        return all(c < 25 for c in px)
    if want[0] == "lighter":
        return all(130 <= c <= 200 for c in px)
    if want == ("lo", "gmin", "lo"):
        return px[1] > 170 and px[0] < 160 and px[2] < 160
    return all((c > 200) if w == "hi" else (c < 160) for c, w in zip(px, want))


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
    best = None
    ok = False
    for dy in range(-rad, rad + 1):
        for dx in range(-rad, rad + 1):
            px = im.getpixel((x + dx, top + y + dy))
            if best is None:
                best = px
            if match(px, want):
                ok, best = True, px
                break
        if ok:
            break
    bad += not ok
    print(f"{name:26s} ({x:3d},{y:3d}) got {best} -> {'ok' if ok else 'MISMATCH'}")
print("PASS" if not bad else f"FAIL: {bad} probe(s) do not match")
sys.exit(1 if bad else 0)
