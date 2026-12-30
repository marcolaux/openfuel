#!/usr/bin/env python3
"""The console's exposure for pictures of Performance and Quality in Vita3K.

The port measures its exposure on the finished picture. Vita3K does not show the CPU any picture, so it stays at an estimate from
the light, which was up to 1.8 times too bright (docs/LIGHTING.md). This does the same measurement on the screenshots:

  tools/emulator_exposure.py first LIST FIRSTLIST       every view dark and bright, without the horizon glow
  tools/run_refviews.sh -n -p FIRSTLIST DIR             (with the same preset as the run it is for)
  tools/emulator_exposure.py second LIST DIR NEWLIST    LIST with the settled `directexpfix` of every view

The compass, the map and the dials are as bright in the dark picture as in the bright one: that tells them from the world, whose light
grows with the exposure. With the dark picture alone (as until 2026-12-28) they counted ten times too bright: a tenth too little in races.
`cam` and `pose` lines only; a `set` line of LIST keeps its values. Do not use the result to judge the exposure itself: it is
within 5 % at five views whose exposure on the console is known. Needs numpy and Pillow.
"""
import re
import sys

FIRST = 300  # directexpfix of the dark picture: little is cut at white
BRIGHT = 3000  # and of NAME_bright: dark ground is more than one or two steps of 255


def poses(path):
    """(line, tunables that hold for it) of a pose list; `set` lines are taken out."""
    held = ""
    for line in open(path).read().splitlines():
        if line.startswith("set "):
            held = "" if line[4:].strip() == "default" else line[4:].strip()
        else:
            yield line, held


def vignette(log, size):
    """What the vignette leaves of every pixel (exposure::Vignette::At), from the program's log."""
    import numpy as np
    rows = dict(re.findall(r"VIGNETTE (\d+) ([0-9a-f]+)", log))
    if not rows:
        print("no VIGNETTE lines in the log: the exposure comes out about a tenth too high", file=sys.stderr)
        return 1.0
    table = np.array([list(bytes.fromhex(rows[str(y)])) for y in range(len(rows))]) / 255.0

    def places(count, cells):
        at = np.clip((np.arange(count) + 0.5) / count * cells - 0.5, 0.0, cells - 1.0)
        low = at.astype(int)
        return low, np.minimum(low + 1, cells - 1), at - low

    x0, x1, fx = places(size[0], table.shape[1])
    y0, y1, fy = places(size[1], table.shape[0])
    rows = table[:, x0] * (1.0 - fx) + table[:, x1] * fx
    alpha = rows[y0] * (1.0 - fy)[:, None] + rows[y1] * fy[:, None]
    return np.maximum(1.0 - alpha, 0.05)[:, :, None]


def settled(picture, shown, screen, left=1.0, bright=None, partly=1.5):
    """The exposure (as directexpfix) at which the meter of include/fuelgx/picture_exposure.h stands still. `bright`: the same view
    at BRIGHT; `partly`: kPartlyClippedLight, 6 for the meter before 2026-12-28 (exppartly 0)."""
    import numpy as np
    white, clipped, scale = 0.985, 6.0, 0.6
    inverse = lambda v: (1.85 - np.sqrt(np.maximum(0.0, 1.85 ** 2 - 3.4 * np.minimum(v, 1.0)))) / 1.7
    value = lambda p: np.maximum(np.asarray(p.convert("RGB")).astype(float), 0.25) / 255.0 / left
    dark = inverse(value(picture))
    light, cut, fixed = dark / shown, value(picture) >= white, None
    if bright is not None:
        lit, over = inverse(value(bright)), value(bright) >= white
        # The bright picture only where the dark one is coarse: towards the edges its white stays below `white`, for the table of the
        # vignette is not exact there
        light = np.where(np.asarray(picture.convert("RGB")) >= 16, light, lit / (1e-4 * BRIGHT))
        # the HUD: does not follow the exposure. Black is black at any
        fixed = ((lit.max(2) < 3.0 * dark.max(2)) & ~over.any(2))[:, :, None]
    exposure = shown
    for _ in range(60):
        toned = light * exposure
        if fixed is not None:
            toned = np.where(fixed, lit, toned)
        full = cut | (toned >= inverse(white))
        lum = np.where(full, np.where(full.all(2)[:, :, None], clipped, partly), toned) @ np.array([0.30, 0.59, 0.11])
        target = scale * screen / (1.5 * np.exp(np.log(np.maximum(lum / exposure, 0.001)).mean()))
        exposure = 0.5 * (exposure + min(max(target, scale * 0.33 * screen), scale * 20.0 * screen))
    return round(1e4 * exposure)


def main(args):
    if len(args) == 3 and args[0] == "first":
        out = []
        for line, held in poses(args[1]):
            if line.startswith(("cam ", "pose ")):
                name = line.split()[1]
                for value, shot in ((BRIGHT, name + "_bright"), (FIRST, name)):
                    out.append("set " + ",".join(filter(None, [held, f"directexpfix={value},hglow=0,nightshift=0,nightless=0"])))
                    out.append(line.replace(name, shot, 1))
                continue
            out.append(line)
        open(args[2], "w").write("\n".join(out) + "\n")
        return 0
    if len(args) == 4 and args[0] == "second":
        from PIL import Image
        log = open(args[2] + "/program.log", errors="replace").read()
        seen = {n: (float(e), float(s)) for n, e, s in re.findall(r"EXPOSURE (\S+) ([\d.]+) fixed.*screen ([\d.]+)", log)}
        out = []
        for line, held in poses(args[1]):
            if line.startswith(("cam ", "pose ")):
                name = line.split()[1]
                if name in seen:
                    picture = Image.open(f"{args[2]}/{name}.png")
                    try:
                        bright = Image.open(f"{args[2]}/{name}_bright.png")
                    except FileNotFoundError:
                        bright = None
                        print(f"{name}: no bright picture, the HUD counts too much", file=sys.stderr)
                    value = settled(picture, *seen[name], vignette(log, picture.size), bright)
                    held = ",".join(filter(None, [held, f"directexpfix={value}"]))
                    print(f"{name} {value}")
                else:
                    print(f"{name}: no exposure in {args[2]}/program.log, left as it is", file=sys.stderr)
                out.append("set " + (held or "default"))
            out.append(line)
        open(args[3], "w").write("\n".join(out) + "\n")
        return 0
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
