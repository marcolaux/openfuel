#!/usr/bin/env python3
"""Check the Vita3K window screenshot of samples/backend_uniprobe against the probes the program prints.

usage: check_backend_uniprobe.py PROGRAM.log SCREENSHOT.png     exit 0 = every REQUIRED probe matches, 1 = mismatch, 2 = cannot check

PROGRAM.log holds "UNIPROBE PROBE vx vy rx ry r g b label" lines: the pixel of a test vertex program's quad, the pixel of its
reference quad (the expected colour r g b, 0..255, written into the program as a literal; both go through the same fragment
path) and the label. The window capture colour-converts saturated colours, so a REQUIRED probe passes when the variant pixel equals
the reference pixel (every channel within TOL); the expected values are printed for information. Probes labelled "unfixed:" are
REPORT-ONLY: they document what SceShaccCg does with a scalar first argument and never change the exit status.
Needs Pillow.
"""
import re
import sys

try:
    from PIL import Image
except ImportError:
    print("Pillow missing; cannot check")
    sys.exit(2)

W, H, TOL = 960, 544, 10


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    probes = []
    for line in open(sys.argv[1], errors="replace"):
        m = re.search(r"UNIPROBE PROBE (\d+) (\d+) (\d+) (\d+) (\d+) (\d+) (\d+) (.*)$", line)
        if m:
            probes.append((int(m.group(1)), int(m.group(2)), int(m.group(3)), int(m.group(4)),
                           tuple(int(m.group(i)) for i in (5, 6, 7)), m.group(8).strip()))
    if not probes:
        print("no UNIPROBE PROBE lines; cannot check")
        return 2
    im = Image.open(sys.argv[2]).convert("RGB")
    if im.width != W or im.height < H:
        print(f"unexpected size {im.size}; cannot check")
        return 2
    top = im.height - H
    bad = 0
    unfixed_diff = unfixed_same = 0
    for x, y, rx, ry, want, label in probes:
        got = im.getpixel((x, top + y))
        ref = im.getpixel((rx, top + ry))
        same = all(abs(g - r) <= TOL for g, r in zip(got, ref))
        if label.startswith("unfixed:"):
            # Cg source without the translator's prelude overload: documents what SceShaccCg does (all channels = channel x
            # of the result). Report-only; a probe that starts to match means the compiler behaviour changed.
            unfixed_diff += not same
            unfixed_same += same
            verdict = "differs, as documented (report-only)" if not same else "MATCHES NOW (report-only: compiler behaviour changed?)"
        else:
            bad += not same
            verdict = "ok" if same else "MISMATCH"
        print(f"  {label:62s} variant {got} reference {ref} (expected {want}) -> {verdict}")
    req = len(probes) - unfixed_diff - unfixed_same
    print(f"REQUIRED: {req - bad} of {req} probes match" + ("" if not bad else f", {bad} do not"))
    print(f"REPORT-ONLY (unfixed forms): {unfixed_diff} differ as documented, {unfixed_same} match")
    return 1 if bad else 0


sys.exit(main())
