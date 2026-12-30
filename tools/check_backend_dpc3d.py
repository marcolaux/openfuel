#!/usr/bin/env python3
r"""Check a Vita3K window screenshot of samples/backend_dpc3d against its DPC3D PROBE and DPC3D VIEW lines.

usage: check_backend_dpc3d.py PROGRAM.log SCREENSHOT.png
exit 0 = every DPC3D PROBE and DPC3D VIEW check passes, 1 = mismatch, 2 = cannot check

The screenshot is of the emulator window only; the 960x544 game area is the bottom 544 rows.
PROGRAM.log holds:
  - "DPC3D PROBE x y want label" lines (want in {"clear", "nonclear"}), computed from the exact CPU
    projection of the loaded retail .DPC 3D triangles.
  - "DPC3D VIEW side x0 y0 x1 y1 label" lines giving the screen-space bounding boxes of the left and
    right 3D views so this script can also verify non-trivial rendered silhouette area and 3D shading
    variation across each model.
Needs Pillow.
"""
import math
import re
import sys

try:
    from PIL import Image
except ImportError:
    print("Pillow missing; cannot check")
    sys.exit(2)

W, H = 960, 544


def is_expected_navy_clear(px):
    r, g, b = px
    return r < 65 and g < 85 and 40 <= b <= 125 and b > r + 15


def max_diff(a, b):
    return max(abs(a[0] - b[0]), abs(a[1] - b[1]), abs(a[2] - b[2]))


def lum(px):
    return 0.299 * px[0] + 0.587 * px[1] + 0.114 * px[2]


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
    views = []
    try:
        with open(log_path, errors="replace") as f:
            for line in f:
                m = re.search(r"DPC3D PROBE (-?\d+) (-?\d+) (\S+) (.*)$", line)
                if m:
                    probes.append((int(m.group(1)), int(m.group(2)), m.group(3), m.group(4).strip()))
                    continue
                mv = re.search(r"DPC3D VIEW (\S+) (-?\d+) (-?\d+) (-?\d+) (-?\d+) (.*)$", line)
                if mv:
                    views.append((
                        mv.group(1),
                        int(mv.group(2)),
                        int(mv.group(3)),
                        int(mv.group(4)),
                        int(mv.group(5)),
                        mv.group(6).strip(),
                    ))
    except OSError as e:
        print(f"cannot open log ({e})")
        return 2

    if not probes:
        print("no DPC3D PROBE lines; cannot check")
        return 2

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
    ref_clear = im.getpixel((16, top + 16))
    print(f"reference clear pixel at (16,16): {ref_clear}")
    if not is_expected_navy_clear(ref_clear):
        print(f"FAIL: corner clear pixel {ref_clear} is not the expected deep-navy clear colour")
        return 1

    def match_pixel(px, want):
        d = max_diff(px, ref_clear)
        if want == "clear":
            return d <= 18 and is_expected_navy_clear(px)
        if want == "nonclear":
            return d >= 22
        raise ValueError(f"unknown probe class {want!r}")

    bad = 0
    for x, y, want, label in probes:
        if not (0 <= x < W and 0 <= y < H):
            print(f"  {label:44s} ({x:3d},{y:3d}) out of bounds -> MISMATCH")
            bad += 1
            continue
        best_px = im.getpixel((x, top + y))
        ok = False
        for dy in (0, -1, 1):
            for dx in (0, -1, 1):
                nx, ny = x + dx, y + dy
                if 0 <= nx < W and 0 <= ny < H:
                    px = im.getpixel((nx, top + ny))
                    if match_pixel(px, want):
                        best_px = px
                        ok = True
                        break
            if ok:
                break
        bad += not ok
        print(f"  {label:44s} ({x:3d},{y:3d}) want {want:8s} got {best_px} -> {'ok' if ok else 'MISMATCH'}")

    for side, x0, y0, x1, y1, desc in views:
        cx0 = max(0, min(W - 1, x0))
        cx1 = max(0, min(W - 1, x1))
        cy0 = max(0, min(H - 1, y0))
        cy1 = max(0, min(H - 1, y1))
        nonclear_lums = []
        for py in range(cy0, cy1 + 1):
            for px_x in range(cx0, cx1 + 1):
                px = im.getpixel((px_x, top + py))
                if max_diff(px, ref_clear) >= 22:
                    nonclear_lums.append(lum(px))
        n_cov = len(nonclear_lums)
        if n_cov > 0:
            mean_l = sum(nonclear_lums) / n_cov
            std_l = math.sqrt(sum((v - mean_l) ** 2 for v in nonclear_lums) / n_cov)
            span_l = max(nonclear_lums) - min(nonclear_lums)
        else:
            std_l = 0.0
            span_l = 0.0
        v_ok = n_cov >= 800 and (std_l >= 6.0 or span_l >= 25.0)
        if not v_ok:
            bad += 1
        print(
            f"  view[{side:5s}] [{cx0},{cy0}]..[{cx1},{cy1}] nonclear_px={n_cov} "
            f"luma_std={std_l:.1f} luma_span={span_l:.1f} ({desc}) -> {'ok' if v_ok else 'FAIL'}"
        )

    total = len(probes)
    print(f"{total - min(bad, total)}/{total} probes + {len(views)} view check(s) evaluated")
    print("PASS" if not bad else f"FAIL: {bad} check(s) failed")
    return 1 if bad else 0


sys.exit(main())
