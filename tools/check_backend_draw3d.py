#!/usr/bin/env python3
"""Check Vita3K window screenshots of samples/backend_draw3d against the probes the self-test prints.

usage: check_backend_draw3d.py PROGRAM.log SHOTDIR [--all]
exit 0 = every REQUIRED phase has no mismatching probe; 1 = a REQUIRED phase has a mismatch; 2 = cannot check (a required
screenshot or the probe lines are missing). Report-only phases never change the exit status.

PROGRAM.log holds the "SELFTEST3D PROBE x y expect label" lines (positions computed on the host side of the scene,
src/draw3d_scene.h, from Direct3D convention matrices) and one "SELFTEST3D PHASE name: ..." line per phase;
SHOTDIR holds screenshot_<phase>.png for each phase (window screenshot, the 960x544 game area is the bottom 544 rows).
The macOS window capture colour-converts saturated colours (see check_backend_boot.py), so colours are tested by
channel dominance, not exact values. The clear colour is grey 0.2 (about 51). Light cell: LITA (dot 0.87, about
(221, 221, 77)), LITC (dot 0.5, about (128, 128, 77)), DARK (ambient only, about (0, 0, 77)).
Each probe looks at the pixel and, for one-pixel misses at an edge, takes the best of the 3x3 neighbourhood.
Phases (src/gxm_draw3d_selftest.cpp): "shipped" = the library defaults (no SetClipFixup call), "zero_to_w" = no z
fix-up, "yflip" = SetClipFixup(true, ..), "vp_half" = explicit viewport with z offset / scale 0.5 / 0.5, "vp01" = explicit
viewport with 0 / 1 (the last two show what the default viewport is). "shipped", "zero_to_w" and "vp_half" must pass for
the exit status to be 0; "yflip" and "vp01" are REPORT-ONLY: they show what a different clip fix-up / viewport does, so their
differences are expected, are printed as "REPORT-ONLY DIFF" and are not failures. Use --all to require all phases.
The last lines are "SUMMARY required: ..." (failures), "SUMMARY report-only: ..." (labelled differences, not failures) and
"SUMMARY known emulator differences: ..." (not failures, listed per phase).
KNOWN: Vita3K does not clip at the near plane (geometry in front of z = 0 is drawn, see docs/BACKEND.md), so the
probes that expect near-plane clipping are reported as "known emulator difference" and do not fail the check. They are
listed in the output and count in the summary line; a console may well clip there.
Needs Pillow.
"""
import os
import re
import sys

try:
    from PIL import Image
except ImportError:
    print("Pillow missing; cannot check")
    sys.exit(2)

W, H = 960, 544
HI, LO = 200, 150


def cls(px, want):
    r, g, b = px
    if want == "clear":
        return all(c < 110 for c in px)
    if want == "red":
        return r > HI and g < LO and b < LO
    if want == "green":
        return g > HI and r < LO and b < LO
    if want == "blue":
        return b > HI and r < LO and g < LO
    if want == "yellow":
        return r > HI and g > HI and b < LO
    if want == "magenta":
        return r > HI and b > HI and g < LO
    if want == "cyan":
        return g > HI and b > HI and r < LO
    if want == "lita":
        return r > 175 and g > 175 and b < 140
    if want == "litc":
        return 90 < r < 170 and 90 < g < 170 and b < 130
    if want == "black":
        return all(c < 40 for c in px)
    if want == "dark":
        return r < 50 and g < 50 and 40 < b < 130
    raise ValueError(want)


# Probes whose expectation (clipped in front of the near plane) Vita3K does not meet. Matched by label prefix.
KNOWN_EMULATOR_DIFF = ("zclip off: z 0.", "zclip on: z 0.", "z range: quad in front of the near plane")
REQUIRED = ("shipped", "zero_to_w", "vp_half")


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    require_all = "--all" in sys.argv
    if len(args) != 2:
        print(__doc__)
        return 2
    log, shotdir = args
    probes, phases = [], []
    for line in open(log, errors="replace"):
        m = re.search(r"SELFTEST3D PROBE (\S+) (\S+) (\S+) (.*)$", line)
        if m:
            probes.append((float(m.group(1)), float(m.group(2)), m.group(3), m.group(4).strip()))
        m = re.search(r"SELFTEST3D PHASE (\w+):", line)
        if m:
            phases.append(m.group(1))
    if not probes or not phases:
        print("no SELFTEST3D PROBE / PHASE lines in the log; cannot check")
        return 2
    status = 0
    req_phases = [ph for ph in phases if ph in REQUIRED or require_all]
    req_bad = rep_bad = known_total = 0
    for ph in phases:
        required = ph in REQUIRED or require_all
        tag = "REQUIRED" if required else "REPORT-ONLY"
        path = os.path.join(shotdir, f"screenshot_{ph}.png")
        if not os.path.exists(path):
            print(f"[{ph}] ({tag}) no screenshot")
            if required:
                status = max(status, 2)
            continue
        im = Image.open(path).convert("RGB")
        if im.width != W or im.height < H:
            print(f"[{ph}] ({tag}) unexpected size {im.size}; cannot check")
            if required:
                status = max(status, 2)
            continue
        top = im.height - H
        bad = known = 0
        print(f"[{ph}] ({tag})")
        for x, y, want, label in probes:
            xi, yi = int(round(x)), int(round(y))
            best = None
            ok = False
            exact = label.startswith("exact:")  # pixel-edge probes: no neighbourhood
            for dy in ((0,) if exact else (0, -1, 1)):
                for dx in ((0,) if exact else (0, -1, 1)):
                    px = (xi + dx, yi + dy)
                    if not (0 <= px[0] < W and 0 <= px[1] < H):
                        continue
                    v = im.getpixel((px[0], top + px[1]))
                    if best is None:
                        best = v
                    if cls(v, want):
                        ok, best = True, v
                        break
                if ok:
                    break
            is_known = (not ok) and label.startswith(KNOWN_EMULATOR_DIFF)
            known += is_known
            bad += (not ok) and not is_known
            verdict = "ok" if ok else "KNOWN EMULATOR DIFF (not a failure)" if is_known else ("MISMATCH" if required else "REPORT-ONLY DIFF")
            print(f"  {label:56s} ({xi:3d},{yi:3d}) want {want:8s} got {best} -> {verdict}")
        known_total += known
        if required:
            req_bad += bad
            print(f"[{ph}] REQUIRED: " + ("PASS" if not bad else f"FAIL, {bad} probe(s) do not match") +
                  f" ({known} known emulator difference(s), not failures)")
            if bad:
                status = max(status, 1)
        else:
            rep_bad += bad
            print(f"[{ph}] REPORT-ONLY: {bad} differing probe(s), not counted as failures" +
                  f" ({known} known emulator difference(s))")
    print(f"SUMMARY required: phases {', '.join(req_phases) or '-'}: {req_bad} failing probe(s) -> " + ("PASS" if not status else "FAIL"))
    print(f"SUMMARY report-only: {rep_bad} differing probe(s) in phases {', '.join(p for p in phases if p not in req_phases) or '-'} (labelled, not failures)")
    print(f"SUMMARY known emulator differences: {known_total} (near-plane clipping; not failures)")
    return status


sys.exit(main())
