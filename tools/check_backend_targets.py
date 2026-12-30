#!/usr/bin/env python3
"""Check a Vita3K window screenshot of samples/backend_targets against the scene it draws.

usage: check_backend_targets.py SHOT.png        exit 0 = all match, 1 = mismatch, 2 = cannot check

The screenshot is of the emulator window only; the 960x544 game area is the bottom 544 rows. The macOS window capture
colour-converts saturated colours (check_backend_boot.py), so colours are tested by channel dominance (hi > 200, lo < 160),
dark = all channels < 110, not exact values. Needs Pillow.

Layout (screen pixels), see the header comment of samples/backend_targets/main.cpp:
  OFF target 256x256 shown 1:1 at (20,20). Its viewport is (64,32,128,192), scissor (100,70,60,90) in target pixels:
    the four quarters of the virtual 2D space land in the four quarters of the viewport rectangle (red top left, yellow top
    right, cyan bottom left, green bottom right), only inside the scissor; everything else is the dark clear colour.
  DEP target 256x256 shown 1:1 at (300,20); virtual (vx, vy) -> target (vx*256/960, vy*544 -> ty = vy*256/544).
    red (z 0.3) over green (z 0.6) where they overlap, blue (z 0.9, Less) nowhere, yellow (z 0.1) on top of red.
  Shadow atlas (F32_R, value in the red channel) squeezed into (580,20)-(836,276): value 0.25 where the near rectangle is
    (also in the overlap: the far rectangle fails the depth test), 0.75 only where the far one is alone. Compared
    relatively (red channel), because the capture shifts colours.
  Back buffer (all queued, docs/BACKEND.md): Clear calls made outside any scene are replayed in call order at the
    start of the back buffer scene (grey over everything, then a red square (860,440)-(940,520)); the targets, a magenta
    marker quad (600,320)-(700,400) and a green pool triangle (720,400)-(820,400)-(770,480) are drawn over the clears.
    Colours of the off-screen targets surviving next to back buffer draws prove the mixed frame is correct.
Probes marked INFO are printed, never fail (pixel versus tile granularity of the region clip).
"""
import sys

try:
    from PIL import Image
except ImportError:
    print("Pillow missing; cannot check")
    sys.exit(2)

W, H = 960, 544
RED, GREEN, BLUE = ("hi", "lo", "lo"), ("lo", "hi", "lo"), ("lo", "lo", "hi")
CYAN, MAGENTA, YELLOW = ("lo", "hi", "hi"), ("hi", "lo", "hi"), ("hi", "hi", "lo")
DARK = ("dark",) * 3


def tx(vx):  # DEP target: virtual x -> screen x
    return 300 + round(vx * 256 / 960)


def ty(vy):
    return 20 + round(vy * 256 / 544)


PROBES = [
    # OFF target at (20,20): target (tx, ty) -> screen (20 + tx, 20 + ty)
    ("OFF red (top left of viewport)",        130, 120, RED),
    ("OFF yellow (top right)",                165, 120, YELLOW),
    ("OFF cyan (bottom left)",                130, 165, CYAN),
    ("OFF green (bottom right)",              165, 165, GREEN),
    ("OFF scissor: left of it, in red",       100, 120, DARK),
    ("OFF scissor: above it, in red",         130,  70, DARK),
    ("OFF scissor: right of it, in yellow",   185, 120, DARK),
    ("OFF scissor: below it, in green",       165, 190, DARK),
    ("OFF outside viewport, left",             50, 120, DARK),
    ("OFF outside viewport, right",           240, 120, DARK),
    ("OFF outside viewport, below",           130, 260, DARK),
    # DEP target at (300,20)
    ("DEP red only",                    tx(100), ty(450), RED),
    ("DEP overlap: red wins (z 0.3)",   tx(480), ty(450), RED),
    ("DEP green only",                  tx(780), ty(450), GREEN),
    ("DEP blue pass rejected, over red",    tx(480), ty(275), RED),
    ("DEP blue pass rejected, red only",    tx(100), ty(275), RED),
    ("DEP blue pass rejected, green only",  tx(780), ty(275), GREEN),
    ("DEP yellow over red (z 0.1)",     tx(150), ty(150), YELLOW),
    ("DEP clear to the right",          tx(940), ty(300), DARK),
    # back buffer
    ("marker magenta",                  650, 360, MAGENTA),
    ("deferred clear 2: red square",    900, 480, RED),
    ("deferred clear 1 kept outside it", 840, 480, DARK),
    ("pool triangle green",             770, 425, GREEN),
    ("OFF/DEP/atlas survive (OFF red)", 130, 120, RED),
    ("clear grey top left corner",       10,  10, DARK),
    ("clear grey below the targets",    300, 400, DARK),
    ("clear grey right of the atlas",   900, 150, DARK),
]


def match(px, want):
    if want[0] == "dark":
        return all(c < 110 for c in px)
    return all((c > 200) if w == "hi" else (c < 160) for c, w in zip(px, want))


if len(sys.argv) != 2:
    print(__doc__)
    sys.exit(2)
try:
    im = Image.open(sys.argv[1]).convert("RGB")
except OSError as e:
    print(f"cannot open ({e})")
    sys.exit(2)
if im.width == 2 * W and im.height >= 2 * H:
    im = im.crop((0, im.height - 2 * H, 2 * W, im.height)).resize((W, H), Image.NEAREST)
if im.width != W or im.height < H:
    print(f"unexpected size {im.size} (window scaled?); cannot check")
    sys.exit(2)
top = im.height - H


def px(x, y):
    return im.getpixel((x, top + y))


bad = 0
for name, x, y, want in PROBES:
    got = px(x, y)
    ok = match(got, want)
    bad += not ok
    print(f"{name:40s} ({x:3d},{y:3d}) got {got} -> {'ok' if ok else 'MISMATCH'}")

# Region clip granularity (INFO): the scissor starts at target x = 100, y = 70 (not a multiple of the 32 pixel tile).
for name, x, y in [("INFO scissor edge x=98 (pixel clip: dark)", 118, 120), ("INFO scissor edge x=102 (red)", 122, 120),
                   ("INFO scissor edge y=68 (pixel clip: dark)", 130, 88), ("INFO scissor edge y=72 (red)", 130, 92)]:
    print(f"{name:40s} ({x:3d},{y:3d}) got {px(x, y)}")

# Shadow atlas, relative check on the red channel.
lo_only = px(580 + round(0.17 * 256), 140)[0]
overlap = px(580 + round(0.50 * 256), 140)[0]
hi_only = px(580 + round(0.80 * 256), 140)[0]
print(f"atlas red channel: near only {lo_only}, overlap {overlap}, far only {hi_only}")
atlas_ok = abs(lo_only - overlap) < 40 and hi_only - overlap > 40
print(f"{'atlas depth test (overlap shows the near value)':40s} {'ok' if atlas_ok else 'MISMATCH'}")
bad += not atlas_ok

print("PASS" if not bad else f"FAIL: {bad} probe(s) do not match")
sys.exit(1 if bad else 0)
