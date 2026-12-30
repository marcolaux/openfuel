#!/usr/bin/env python3
"""The mood of the port against the PC game: same camp, same camera, same hour, as numbers and sheets.

    tools/mood_measure.py [-o OUTDIR] [-c camp,..] [-t day,21,22] [-s 4[,..]] [--original] [--no-render]

    -o OUTDIR    default ~/Projects/vita3k/runs/mood11/latest (outside git: it holds pictures)
    -c CAMPS     default all: firstcamp rainier craterlake sanddunes grandcanyon saltlake
    -t TIMES     default day,21,22 (game hours; "day" is the hour of the PC's day picture)
    -s SLOTS     emulator slots (runs/slots/slotN.sh), default 4; with several the camps are split between them
    --original   draw the port in Original (the PC's own chain) instead of Quality
    --no-render  only measure the pictures already in OUTDIR/port
    --compare DIR  instead of PC against port: this run against the port pictures of an earlier run (repeatability)

PC pictures: $FUEL_MOOD_PC (default ~/Projects/vita3k/runs/mood11/pc)/<camp>_<time>.png, else the older pictures
under runs/pc-reference (PC_FALLBACK below). A missing one is listed as missing, nothing is guessed.
Regions: tools/mood_regions.txt. The port is built beforehand (cmake --build build --target fuel_ingame.vpk-vpk).

What the emulator cannot tell (docs/LIGHTING.md, "Mood against the PC"): the brightness of Quality by day and at 21:00.
For console pictures put them as PNG into OUTDIR/port/<camp>_<time>.png and run with --no-render.

Output: port/<camp>_<time>.png, sheets/<camp>_<time>.png (PC left, port right), sheets/regions_*.png (the boxes
drawn in, to correct them), table.md, table.csv. Needs Pillow.
"""
import argparse
import csv
import os
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

from PIL import Image, ImageDraw, ImageStat

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
RUNS = os.path.expanduser("~/Projects/vita3k/runs")
SIZE = (838, 544)  # the PC window 1800x1169 reduced to the Vita's height; the Vita picture loses its sides

# camp: (hour of "day", pose command without the name, yaw as in the PC's TeLePort)
CAMPS = {
    "firstcamp": (9.8334, "cam {n} -51231.99 -30271.92 4.7124 -51228.7188 755.2903 -30271.9199 -51229.6876 755.0426 -30271.9199 61.6455"),
    "rainier": (10.6916, "cam {n} -615.37 -47679.51 4.1740 -612.5626 4484.274 -47677.8333 -613.3954 4484.004 -47678.3307 61.645"),
    "craterlake": (10.6916, "cam {n} 203.64 -2570.99 2.0005 200.6673 2131.776 -2569.6277 201.5491 2131.506 -2570.0318 61.645"),
    "sanddunes": (10.6916, "cam {n} 4239.24 35518.93 4.4905 4242.4298 1290.955 35519.6496 4241.4836 1290.685 35519.4362 61.645"),
    "grandcanyon": (10.6916, "pose {n} 27960.3 50236.4 4.1390"),
    "saltlake": (10.6916, "pose {n} 50580.2 -55458.1 1.5475"),
}
TIMES = ("day", "21", "22")
PC_FALLBACK = {
    "firstcamp_day": "west.png", "firstcamp_21": "dusk_west.png", "firstcamp_22": "night_west.png",
    "rainier_day": "camps/rainier_day.png", "rainier_21": "camps/rainier_dusk.png",
    "craterlake_day": "camps/craterlake_day.png", "craterlake_21": "camps/craterlake_dusk.png",
    "sanddunes_day": "camps/sanddunes_day.png", "sanddunes_21": "camps/sanddunes_dusk.png",
}


def pc_path(name):
    own = os.path.join(os.environ.get("FUEL_MOOD_PC", os.path.join(RUNS, "mood11/pc")), name + ".png")
    if os.path.exists(own):
        return own
    old = PC_FALLBACK.get(name)
    old = old and os.path.join(RUNS, "pc-reference", old)
    return old if old and os.path.exists(old) else None


def common(path):
    """A picture at the common size. PC pictures hold the game's values, the port's are sRGB already (pair_refviews.py)."""
    im = Image.open(path).convert("RGB")
    w = round(im.width * SIZE[1] / im.height)
    if w < SIZE[0]:
        sys.exit(f"{path}: {im.width}x{im.height} is narrower than the common picture")
    im = im.resize((w, SIZE[1]), Image.LANCZOS)
    left = (w - SIZE[0]) // 2
    return im.crop((left, 0, left + SIZE[0], SIZE[1]))


# ---- the port's pictures

def render(out, camps, times, slot, original):
    """One emulator run for these camps: the place is streamed once and shown at every hour."""
    lines = ["realtime 1 30", "vehicle MESH_ID_BUGGY_OFF_3", "set quality=%d" % (2 if original else 1)]
    for camp in camps:
        day, pose = CAMPS[camp]
        for t in times:
            lines.append("time %s 0" % (day if t == "day" else t))
            lines.append(pose.format(n=f"{camp}_{t}"))
    raw = os.path.join(out, f"run_slot{slot}")
    os.makedirs(raw, exist_ok=True)
    poses = os.path.join(raw, "poses.txt")
    with open(poses, "w") as f:
        f.write("\n".join(lines) + "\n")
    cfg = os.path.join(RUNS, f"slots/{slot}/data/fs/ux0/data/fuelgx/perf.cfg")
    if os.path.exists(cfg):
        sys.exit(f"{cfg} is there and would change the pictures; take it away first")
    with tempfile.TemporaryDirectory() as noref:  # the pairing is done here
        env = dict(os.environ, FUEL_REF_DIR=noref)
        env.setdefault("FUEL_REFVIEW_SECONDS", str(600 + 90 * len(camps) * len(times)))
        cmd = [os.path.join(RUNS, f"slots/slot{slot}.sh"), os.path.join(HERE, "run_refviews.sh"), "-n", "-p", poses, raw]
        rc = subprocess.run(cmd, env=env, stdout=subprocess.DEVNULL).returncode
    missing = []
    for camp in camps:
        for t in times:
            name = f"{camp}_{t}.png"
            if os.path.exists(os.path.join(raw, name)):
                shutil.move(os.path.join(raw, name), os.path.join(out, "port", name))
            else:
                missing.append(name)
    if rc or missing:
        print(f"slot {slot}: run_refviews.sh returned {rc}, pictures missing: {missing or 'none'} (see {raw})", file=sys.stderr)


# ---- measuring

def read_regions(path):
    """Lines "camp time region x0 y0 x1 y1" in pixels of the common picture; * matches all. For one picture and region
    the lines of the most exact match are used (camp counts more than time); several such lines are one region."""
    rules = []
    with open(path) as f:
        for number, line in enumerate(f, 1):
            p = line.split("#")[0].split()
            if not p:
                continue
            if len(p) != 7:
                sys.exit(f"{path}:{number}: seven words wanted")
            rules.append((p[0], p[1], p[2], tuple(map(int, p[3:]))))
    return rules


def regions_of(rules, camp, t):
    found = {}
    for c, rt, region, box in rules:
        if c not in ("*", camp) or rt not in ("*", t):
            continue
        rank = 2 * (c != "*") + (rt != "*")
        best = found.get(region)
        if not best or rank > best[0]:
            found[region] = (rank, [box])
        elif rank == best[0]:
            best[1].append(box)
    return {k: v[1] for k, v in found.items() if not k.startswith("hud")}, found.get("hud", (0, []))[1]


def mask_of(boxes, hud):
    m = Image.new("L", SIZE, 0)
    d = ImageDraw.Draw(m)
    for x0, y0, x1, y1 in boxes:
        d.rectangle((x0, y0, x1 - 1, y1 - 1), fill=255)
    for x0, y0, x1, y1 in hud:
        d.rectangle((x0, y0, x1 - 1, y1 - 1), fill=0)
    return m


def luma(rgb):
    return 0.2126 * rgb[0] + 0.7152 * rgb[1] + 0.0722 * rgb[2]


def lab(rgb):
    lin = [(v / 255 / 12.92) if v / 255 <= 0.04045 else ((v / 255 + 0.055) / 1.055) ** 2.4 for v in rgb]
    xyz = [(0.4124 * lin[0] + 0.3576 * lin[1] + 0.1805 * lin[2]) / 0.95047,
           0.2126 * lin[0] + 0.7152 * lin[1] + 0.0722 * lin[2],
           (0.0193 * lin[0] + 0.1192 * lin[1] + 0.9505 * lin[2]) / 1.08883]
    f = [v ** (1 / 3) if v > 0.008856 else 7.787 * v + 16 / 116 for v in xyz]
    return 116 * f[1] - 16, 500 * (f[0] - f[1]), 200 * (f[1] - f[2])


def measure(im, mask):
    """Mean R G B, brightness, saturation (0..100) and the 5th and 95th percentile of brightness in the mask."""
    rgb = ImageStat.Stat(im, mask).mean
    sat = ImageStat.Stat(im.convert("HSV"), mask).mean[1] / 2.55
    hist = im.convert("L", (0.2126, 0.7152, 0.0722, 0)).histogram(mask)
    total, run, p5, p95 = sum(hist), 0, None, 255
    for level, n in enumerate(hist):
        run += n
        if p5 is None and run >= 0.05 * total:
            p5 = level
        if run >= 0.95 * total:
            p95 = level
            break
    return {"r": rgb[0], "g": rgb[1], "b": rgb[2], "y": luma(rgb), "sat": sat, "p5": p5, "p95": p95}


def difference(a, b):
    """Port minus PC: brightness, warmth (red minus blue), saturation, and the colour distance of the means (CIE76)."""
    la, lb = lab((a["r"], a["g"], a["b"])), lab((b["r"], b["g"], b["b"]))
    return {"dy": b["y"] - a["y"], "dwarm": (b["r"] - b["b"]) - (a["r"] - a["b"]), "dsat": b["sat"] - a["sat"],
            "de": sum((x - y) ** 2 for x, y in zip(la, lb)) ** 0.5}


def one_picture(out, rules, camp, t, labels, left_path):
    name = f"{camp}_{t}"
    port_path = os.path.join(out, "port", name + ".png")
    port = common(port_path) if os.path.exists(port_path) else None
    pc = common(left_path) if left_path else None
    if port is None and pc is None:
        return []
    regions, hud = regions_of(rules, camp, t)
    regions["whole"] = [(0, 0) + SIZE]
    rows = []
    for region, boxes in regions.items():
        mask = mask_of(boxes, hud)
        if not mask.getbbox():
            continue
        a = measure(pc, mask) if pc else None
        b = measure(port, mask) if port else None
        rows.append((camp, t, region, a, b, difference(a, b) if a and b else None))
    sheet = Image.new("RGB", (2 * SIZE[0] + 8, SIZE[1] + 18))
    d = ImageDraw.Draw(sheet)
    for i, (im, label) in enumerate(zip((pc, port), labels)):
        x = i * (SIZE[0] + 8)
        if im:
            sheet.paste(im, (x, 18))
        d.text((x + 4, 3), f"{label}: {name}" + ("" if im else "  (missing)"), fill="white")
    sheet.save(os.path.join(out, "sheets", name + ".png"))
    for i, im in enumerate((pc, port)):
        if im:
            x = i * (SIZE[0] + 8)
            for region, boxes in regions.items():
                if region == "whole":
                    continue
                for x0, y0, x1, y1 in boxes:
                    d.rectangle((x + x0, 18 + y0, x + x1 - 1, 18 + y1 - 1), outline="cyan")
                    d.text((x + x0 + 2, 18 + y0 + 1), region, fill="cyan")
    sheet.save(os.path.join(out, "sheets", f"regions_{name}.png"))
    return rows


def fmt(m):
    return "%.0f %.0f %.0f / %.0f" % (m["r"], m["g"], m["b"], m["y"]) if m else "missing"


def write_tables(out, rows, labels):
    a_name, b_name = labels
    with open(os.path.join(out, "table.csv"), "w", newline="") as f:
        w = csv.writer(f)
        keys = ("r", "g", "b", "y", "sat", "p5", "p95")
        w.writerow(["camp", "time", "region"] + [f"{s}_{k}" for s in ("pc", "port") for k in keys] + ["dy", "dwarm", "dsat", "de"])
        for camp, t, region, a, b, diff in rows:
            values = [round(m[k], 1) if m else "" for m in (a, b) for k in keys]
            w.writerow([camp, t, region] + values + [round(diff[k], 1) if diff else "" for k in ("dy", "dwarm", "dsat", "de")])
    lines = [f"# {a_name} against {b_name}", "",
             "Mean sRGB R G B / brightness (0-255). Differences are " + b_name + " minus " + a_name +
             ": brightness, warmth (R-B), saturation (0-100), colour distance (CIE76).", ""]
    # over all pictures that have both sides
    lines += ["## Means by hour and region", "", "| time | region | pictures | d bright | d warm | d sat | dE |",
              "|---|---|---|---|---|---|---|"]
    for t in TIMES:
        for region in dict.fromkeys(r[2] for r in rows):
            d = [r[5] for r in rows if r[1] == t and r[2] == region and r[5]]
            if d:
                mean = {k: sum(x[k] for x in d) / len(d) for k in d[0]}
                absmean = sum(abs(x["dy"]) for x in d) / len(d)
                lines.append("| %s | %s | %d | %+.0f (abs %.0f) | %+.0f | %+.0f | %.1f |" %
                             (t, region, len(d), mean["dy"], absmean, mean["dwarm"], mean["dsat"], mean["de"]))
    lines += ["", "## Every picture", "",
              f"| camp | time | region | {a_name} | {b_name} | d bright | d warm | d sat | dE |", "|---|---|---|---|---|---|---|---|---|"]
    for camp, t, region, a, b, diff in rows:
        tail = "%+.0f | %+.0f | %+.0f | %.1f" % (diff["dy"], diff["dwarm"], diff["dsat"], diff["de"]) if diff else "- | - | - | -"
        lines.append(f"| {camp} | {t} | {region} | {fmt(a)} | {fmt(b)} | {tail} |")
    lines += ["", "## Contrast of the whole picture (5th - 95th percentile of brightness)", "",
              f"| camp | time | {a_name} | {b_name} |", "|---|---|---|---|"]
    for camp, t, region, a, b, _ in rows:
        if region == "whole":
            lines.append("| %s | %s | %s | %s |" % (camp, t, *("%d - %d" % (m["p5"], m["p95"]) if m else "missing" for m in (a, b))))
    with open(os.path.join(out, "table.md"), "w") as f:
        f.write("\n".join(lines) + "\n")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("-o", "--out", default=os.path.join(RUNS, "mood11/latest"))
    ap.add_argument("-c", "--camps", default=",".join(CAMPS))
    ap.add_argument("-t", "--times", default=",".join(TIMES))
    ap.add_argument("-s", "--slots", default="4")
    ap.add_argument("--original", action="store_true")
    ap.add_argument("--no-render", action="store_true")
    ap.add_argument("--compare")
    args = ap.parse_args()
    camps, times, slots = args.camps.split(","), args.times.split(","), args.slots.split(",")
    for c in camps:
        if c not in CAMPS:
            sys.exit(f"unknown camp {c}: {' '.join(CAMPS)}")
    if any(t not in TIMES for t in times):
        sys.exit("times are " + " ".join(TIMES))
    out = os.path.abspath(args.out)
    if out.startswith(REPO + os.sep):
        sys.exit("OUTDIR must be outside the repository: it holds game pictures")
    for sub in ("port", "sheets"):
        os.makedirs(os.path.join(out, sub), exist_ok=True)
    if not args.no_render:
        if not os.path.exists(os.path.join(REPO, "build/samples/fuel_ingame/fuel_ingame.vpk")):
            sys.exit("build first: cmake --build build --target fuel_ingame.vpk-vpk")
        parts = [(camps[i::len(slots)], s) for i, s in enumerate(slots) if camps[i::len(slots)]]
        with ThreadPoolExecutor(len(parts)) as pool:
            list(pool.map(lambda p: render(out, p[0], times, p[1], args.original), parts))
    labels = ("first run", "second run") if args.compare else ("PC", "port Original" if args.original else "port Quality")
    rules = read_regions(os.path.join(HERE, "mood_regions.txt"))

    def left(name):
        if args.compare:
            p = os.path.join(args.compare, "port", name + ".png")
            return p if os.path.exists(p) else None
        return pc_path(name)

    with ThreadPoolExecutor(os.cpu_count() or 4) as pool:
        done = pool.map(lambda j: one_picture(out, rules, j[0], j[1], labels, left(f"{j[0]}_{j[1]}")),
                        [(c, t) for c in camps for t in times])
        rows = [r for part in done for r in part]
    write_tables(out, rows, labels)
    print(f"{out}/table.md, table.csv, sheets/")


if __name__ == "__main__":
    main()
