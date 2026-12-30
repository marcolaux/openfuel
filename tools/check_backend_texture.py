#!/usr/bin/env python3
"""Check the Vita3K window screenshot of samples/backend_texture against the probes the self-test printed.

usage: check_backend_texture.py PROGRAM.log SCREENSHOT.png
exit 0 = every PROBE matched, 1 = a mismatch (or too few probes), 2 = cannot check

PROGRAM.log (written by tools/run_vita3k.sh) holds lines printed by src/gxm_texture_selftest.cpp:
  SELFTEST PALETTE name x y        a swatch of a known flat colour (calibration)
  SELFTEST PROBE   label x y exp   screen pixel that must show palette colour `exp` (or mix:a:b = neither a nor b)
  SELFTEST INFO    label x y ?     observed only, printed, never fails
The screenshot is of the emulator window only; the 960x544 game area is the bottom 544 rows. The macOS window
capture colour-converts saturated colours (check_backend_boot.py: pure green reads 146,255,57), so a probe is not
compared with the ideal colour: every pixel is classified by the nearest swatch *as captured* (L1 distance), and the
swatch must be the expected one. Needs Pillow.
"""
import re
import sys

try:
    from PIL import Image
except ImportError:
    print("Pillow missing; cannot check")
    sys.exit(2)

W, H = 960, 544
if len(sys.argv) != 3:
    print(__doc__)
    sys.exit(2)
log, shot = sys.argv[1], sys.argv[2]
rx = re.compile(r"SELFTEST (PALETTE|PROBE|INFO) (\S+) (-?\d+) (-?\d+) (\S+)")
items = []
try:
    for line in open(log, errors="replace"):
        m = rx.search(line)
        if m:
            items.append((m.group(1), m.group(2), int(m.group(3)), int(m.group(4)), m.group(5)))
    im = Image.open(shot).convert("RGB")
except OSError as e:
    print(f"cannot open input ({e})")
    sys.exit(2)
if im.width == 2 * W:  # high density display
    im = im.resize((W, im.height // 2), Image.NEAREST)
if im.width != W or im.height < H:
    print(f"unexpected screenshot size {im.size} (window scaled?); cannot check")
    sys.exit(2)
top = im.height - H


def px(x, y):
    return im.getpixel((x, top + y))


def dist(a, b):
    return sum(abs(p - q) for p, q in zip(a, b))


palette = {n: px(x, y) for k, n, x, y, _ in items if k == "PALETTE"}
if len(palette) < 8:
    print(f"only {len(palette)} palette swatches in the log; cannot check")
    sys.exit(2)
print("palette as captured: " + ", ".join(f"{n}={c}" for n, c in palette.items()))


def classify(c):
    return min(palette, key=lambda n: dist(palette[n], c))


bad = ok = 0
for kind, label, x, y, exp in items:
    if kind == "PALETTE":
        continue
    got = px(x, y)
    near = classify(got)
    if kind == "INFO":
        print(f"INFO  {label:28s} ({x:3d},{y:3d}) {got} nearest {near} (distance {dist(palette[near], got)})")
        continue
    if exp.startswith("mix:"):
        _, a, b = exp.split(":")
        good = dist(palette[a], got) >= 40 and dist(palette[b], got) >= 40
        want = f"neither {a} nor {b}"
    else:
        good = near == exp
        want = exp
    ok += good
    bad += not good
    print(f"{'ok   ' if good else 'FAIL '} {label:28s} ({x:3d},{y:3d}) {got} -> {near}, expected {want}")
total = ok + bad
print(f"{ok}/{total} probes match")
if total < 40:
    print("FAIL: too few probes (the self-test did not get far)")
    sys.exit(1)
print("PASS" if not bad else f"FAIL: {bad} probe(s) do not match")
sys.exit(1 if bad else 0)
