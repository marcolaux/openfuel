#!/usr/bin/env python3
"""Check Vita3K window screenshots of samples/backend_gameshader against the probes the program prints.

usage: check_backend_gameshader.py PROGRAM.log SHOTDIR        exit 0 = all probes match, 1 = mismatch, 2 = cannot check

PROGRAM.log holds "GAMESHADER PROBE <phase> x y want label" lines (positions predicted on the program side from the
camera, projection and sphere radius) and the summary lines of the name table and of the coverage pass; SHOTDIR holds
screenshot_<phase>.png per phase (window screenshot, the 960x544 game area is the bottom 544 rows).
The window capture colour-converts saturated colours, so colours are tested by channel dominance, not exact values.
Clear colour: grey 0.35 (about 89). Classes:
  clear     all channels 70..110, spread < 20
  nonclear  not clear
  lit       r, g, b all > 100 and spread < 70 (white texture row, lit)
  litYellow r, g > 100, b < 70 (yellow texture row, lit)
  dark      all channels < 60
  red / green / blue / yellow / white   channel dominance of a texel colour
  bluish    b > 120 and b > r + 60
  domR / domG / domB   that channel > 150 and more than 80 above both others (material colour per channel)
Each probe takes the best of the 3x3 neighbourhood. Besides the probes, relative checks compare phases (a changed input
must change the picture in the predicted direction). The coverage and name table summary lines are printed too; they
are information, not pass / fail ("draws without a GXM error" is not "renders correctly").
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


def cls(px, want):
    r, g, b = px
    spread = max(px) - min(px)
    clear = all(70 <= c <= 110 for c in px) and spread < 20
    if want == "clear":
        return clear
    if want == "nonclear":
        return not clear
    if want == "red":
        return r > 150 and g < 90 and b < 90
    if want == "green":  # the window capture turns pure green into about (146, 255, 57)
        return g > 200 and g > r + 80 and g > b + 120
    if want == "blue":
        return b > 150 and r < 90 and g < 90
    if want == "yellow":
        return r > 150 and g > 150 and b < 90
    if want == "white":
        return min(px) > 170
    if want == "lit":
        return min(px) > 100 and spread < 70
    if want == "litYellow":
        return r > 100 and g > 100 and b < 70
    if want == "dark":
        return max(px) < 60
    if want in ("domR", "domG", "domB"):  # one channel clearly dominant (material colour per channel)
        i = "RGB".index(want[3])
        o = [px[k] for k in range(3) if k != i]
        return px[i] > 150 and all(px[i] > c + 80 for c in o)
    if want == "bluish":
        return b > 120 and b > r + 60
    raise ValueError(want)


def lum(px):
    return sum(px) / 3.0


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if len(args) != 2:
        print(__doc__)
        return 2
    log, shotdir = args
    probes = {}
    phases = []
    info = []
    for line in open(log, errors="replace"):
        m = re.search(r"GAMESHADER PROBE (\w+) (-?\d+) (-?\d+) (\S+) (.*)$", line)
        if m:
            ph = m.group(1)
            if ph not in phases:
                phases.append(ph)
            probes.setdefault(ph, []).append((int(m.group(2)), int(m.group(3)), m.group(4), m.group(5).strip()))
        m = re.search(r"(?:^|\] )(GAMESHADER (NAMES|COVERAGE|PHASE) .*)$", line)
        if m:
            info.append(m.group(1).strip())
    if not probes:
        print("no GAMESHADER PROBE lines in the log; cannot check")
        return 2
    status = 0
    shots = {}
    n_req = n_bad = n_find = 0
    for ph in phases:
        path = os.path.join(shotdir, f"screenshot_{ph}.png")
        if not os.path.exists(path):
            print(f"[{ph}] no screenshot")
            status = max(status, 2)
            continue
        im = Image.open(path).convert("RGB")
        if im.width != W or im.height < H:
            print(f"[{ph}] unexpected size {im.size}; cannot check")
            status = 2
            continue
        shots[ph] = im
        top = im.height - H
        bad = 0
        print(f"[{ph}]")
        for x, y, want, label in probes[ph]:
            best, ok = None, False
            for dy in (0, -1, 1):
                for dx in (0, -1, 1):
                    px = (x + dx, y + dy)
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
            finding = label.startswith("finding:")  # a known, unexplained difference: reported, does not fail the check
            bad += (not ok) and not finding
            n_req += not finding
            n_bad += (not ok) and not finding
            n_find += (not ok) and finding
            print(f"  {label[:70]:70s} ({x:3d},{y:3d}) want {want:9s} got {best} -> {'ok' if ok else 'FINDING (known difference)' if finding else 'MISMATCH'}")
        print(f"[{ph}] " + ("PASS" if not bad else f"{bad} probe(s) do not match"))
        if bad:
            status = max(status, 1)

    def px(ph, x, y):
        im = shots[ph]
        return im.getpixel((x, im.height - H + y))

    rel = []
    if "lit_a" in shots and "lit_b" in shots:
        rel.append(("light direction flipped: centre-upper gets darker", lum(px("lit_a", 480, 192)) > lum(px("lit_b", 480, 192)) + 40))
    if "lit_c" in shots:
        rel.append(("light along +x: right side brighter than left side", lum(px("lit_c", 570, 272)) > lum(px("lit_c", 390, 272)) + 40))
    if "lit_a" in shots and "mat_dim" in shots:
        rel.append(("material diffuse 0.4 -> 0.2: upper gets darker", lum(px("mat_dim", 480, 192)) < lum(px("lit_a", 480, 192)) - 30))
    # Material colour per channel (the upper pixel): the dominant channel of the colour, the other two about equal and low.
    for ph, i in (("mat_dr", 0), ("mat_dg", 1), ("mat_db", 2), ("mat_er", 0), ("mat_eg", 1), ("mat_eb", 2)):
        if ph in shots:
            p = px(ph, 480, 192)
            o = [p[k] for k in range(3) if k != i]
            if i == 1:  # the window capture turns pure green into about (146, 255, 57): only "green clearly highest" can be tested
                ok = p[1] > 200 and p[0] < 180 and p[2] < 110
                what = "G high, R below 180 and B below 110 (capture converts pure green to about 146, 255, 57)"
            else:
                ok = p[i] > 150 and abs(o[0] - o[1]) < 40 and max(o) < p[i] - 80
                what = f"{'RGB'[i]} high, the other two equal within 40 and below it"
            rel.append((f"{ph}: {p[0]}, {p[1]}, {p[2]}: {what}", ok))
    if "mat_dim" in shots and "mat_er" in shots:
        a, m = px("mat_dim", 480, 192), px("mat_er", 480, 192)
        rel.append(("emissive (0.5, 0, 0): red rises against the grey, green stays", m[0] > a[0] + 60 and abs(m[1] - a[1]) < 60))
    if "lit_a" in shots and "fog_on" in shots:
        a, f = px("lit_a", 480, 192), px("fog_on", 480, 192)
        rel.append(("fog on (blue): blue rises relative to red", (f[2] - f[0]) > (a[2] - a[0]) + 60))
    if "skinned_mesh" in shots:
        orig = lum(px("skinned_mesh", 480, 272))
        left = lum(px("skinned_mesh", 296, 306))
        right = lum(px("skinned_mesh", 664, 306))
        top = lum(px("skinned_mesh", 480, 129))
        rel.append(("skinned_mesh: bones displaced left/right and morph displaced top brighter than origin",
                    left > orig + 30 and right > orig + 30 and top > orig + 30))
    if "pixel_omni" in shots:
        l, c, r = px("pixel_omni", 262, 272), px("pixel_omni", 480, 272), px("pixel_omni", 698, 272)
        rel.append(("pixel_omni: red left, blue right, center darker than both",
                    l[0] > l[2] + 80 and r[2] > r[0] + 80 and lum(c) + 40 < min(l[0], r[2])))
    if "postfx" in shots:
        raw_out, bloom_halo = px("postfx", 296, 136), px("postfx", 296, 408)
        rel.append(("postfx: bloom halo (296,408) brighter than raw outside (296,136)", lum(bloom_halo) > lum(raw_out) + 60))
        raw_mid, tinted_mid = px("postfx", 240, 136), px("postfx", 720, 408)
        rel.append(("postfx: slot-32 tint (720,408) shifts white (240,136) to blue",
                    (tinted_mid[2] - tinted_mid[0]) > (raw_mid[2] - raw_mid[0]) + 100))
    print("[relative]")
    for name, ok in rel:
        finding = name.startswith("finding:")
        n_req += not finding
        n_bad += (not ok) and not finding
        n_find += (not ok) and finding
        print(f"  {name:70s} -> {'ok' if ok else 'FINDING (known difference)' if finding else 'MISMATCH'}")
        if not ok and not finding:
            status = max(status, 1)
    print(f"SUMMARY required (probes + relative checks): {n_req - n_bad} of {n_req} pass, {n_bad} fail; "
          f"report-only findings (label starts with 'finding:', not failures): {n_find} differ")
    print("[program summary lines]")
    for l in info:
        if "GAMESHADER PHASE" in l or "NAMES" in l or "COVERAGE" in l:
            print("  " + l)
    return status


sys.exit(main())
