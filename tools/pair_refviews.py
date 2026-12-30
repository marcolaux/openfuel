#!/usr/bin/env python3
"""Crop window screenshots to the game picture and pair them with the retail frames (see run_refviews.sh).

The pair shows the same vertical field of view; the Vita picture is cropped to the retail aspect.

pair_refviews.py OUTDIR REFDIR   (needs Pillow)
"""
import glob
import os
import sys

from PIL import Image, ImageDraw

from to_srgb import to_srgb

out, ref = sys.argv[1:3]
W, H = 960, 544


def picture(path):
    """The window screenshot without its title bar, scaled to 960 wide."""
    # Ours go back from the display's colours to the game's (to_srgb.py); the retail frames hold the game's values already.
    im = to_srgb(Image.open(path)) if path.endswith(".raw.png") else Image.open(path).convert("RGB")
    # The title bar is what remains above a picture of the known aspect.
    if path.endswith(".raw.png"):
        top = im.height - round(im.width * H / W)
        im = im.crop((0, max(top, 0), im.width, im.height))
        return im.resize((W, H), Image.LANCZOS)
    # Retail frame (no title bar), narrower than the Vita picture but with the same vertical field of view.
    return im.resize((round(im.width * H / im.height), H), Image.LANCZOS)


for raw in sorted(glob.glob(os.path.join(out, "*.raw.png"))):
    name = os.path.basename(raw)[: -len(".raw.png")]
    vita = picture(raw)
    vita.save(os.path.join(out, name + ".png"))
    os.remove(raw)
    pc_path = os.path.join(ref, name + ".png")
    if not os.path.exists(pc_path):
        continue
    pc = picture(pc_path)
    vita = vita.crop(((W - pc.width) // 2, 0, (W + pc.width) // 2, H))
    sheet = Image.new("RGB", (2 * pc.width + 8, H + 18))
    sheet.paste(pc, (0, 18))
    sheet.paste(vita, (pc.width + 8, 18))
    d = ImageDraw.Draw(sheet)
    d.text((4, 3), f"PC retail: {name}", fill="white")
    d.text((pc.width + 12, 3), "Vita3K", fill="white")
    sheet.save(os.path.join(out, name + "_cmp.png"))
print("pictures in", out)
