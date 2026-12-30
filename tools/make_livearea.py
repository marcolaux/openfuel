#!/usr/bin/env python3
"""Makes the LiveArea pictures of FUELIG001 from the artwork of a retail install, and checks them.

    python3 tools/make_livearea.py [--game-dir DIR] [--out DIR]
    python3 tools/make_livearea.py --check [--out DIR]

The pictures are retail artwork: they go to ~/Projects/vita3k/runs/livearea_retail/ (outside every repository) and
never into git. CMake takes them from there (cache variable FUEL_LIVEAREA_DIR). Only cropping, scaling, brightness and
colour of the game's own pictures; nothing is drawn. Needs Pillow and a C++ compiler; pngquant gives finer colours if it is there ($CXX, clang++ or g++). DIR/sheet.png shows them as the
console puts them together.
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys

from PIL import Image, ImageDraw, ImageEnhance, ImageFont, ImageOps

sys.dont_write_bytecode = True  # no __pycache__ in the tree
from stage_game_data import check_dest_not_in_repo, default_game_dir, game_path  # noqa: E402

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_OUT = os.path.expanduser("~/Projects/vita3k/runs/livearea_retail")
SCREEN = (960, 544)
BG, GATE = (840, 500), (280, 158)
# file: (width, height, most bytes)
WANTED = {"icon0.png": (128, 128, 100_000), "pic0.png": (*SCREEN, 400_000),
          "bg.png": (*BG, 400_000), "startup.png": (*GATE, 100_000)}
# bitmaps of the archives: archive, link id
TITLE = ("WORLD/MENU.DPC", 0xFB2DDC70)  # title screen without its text (src/start_screen.cpp)
LOADING = ("DATAS/LWYOMING.DPC", 0x78308D0C)  # loading screen: helmet and logo on stained paper
RACE = "SetupFiles/ScreenTest.jpg"  # a quad in a race, 1024x641 from y 201 inside black bars


def build_reader(folder):
    program = os.path.join(folder, "livearea_bitmap")
    os.makedirs(folder, exist_ok=True)
    sources = ["tools/livearea_bitmap.cpp"] + [f"src/{n}.cpp" for n in
                                               ("world_streaming", "world_terrain", "world_scene", "dpc_mesh",
                                                "dpc_loader")]
    compiler = os.environ.get("CXX") or shutil.which("clang++") or "g++"
    strip = ["-Wl,-dead_strip"] if sys.platform == "darwin" else ["-ffunction-sections", "-Wl,--gc-sections"]
    subprocess.run([compiler, "-std=c++17", "-O1", "-fno-exceptions", "-fno-rtti", "-Iinclude", "-Isrc", *sources,
                    *strip, "-o", program], cwd=REPO, check=True)
    return program


def bitmap(reader, game, which):
    """A screen picture of the game. The textures are 1024x512; the game draws them over the whole 16:9 screen, so
    their authored proportions are those of the screen."""
    archive, link = which
    out = subprocess.run([reader, game_path(game, archive), hex(link)], check=True, capture_output=True).stdout
    head, _, data = out.partition(b"\n")
    width, height, fmt = map(int, head.split())
    bcn, block = (1, 8) if fmt == 14 else (2, 16) if fmt == 15 else (3, 16)  # DXT1, DXT3, DXT5
    im = Image.frombytes("RGBA", (width, height), data[:width // 4 * (height // 4) * block], "bcn", bcn)
    black = Image.new("RGBA", im.size, (0, 0, 0, 255))
    return Image.alpha_composite(black, im).convert("RGB")


def screen_crop(texture, size, left, top, width):
    """The part of the picture that starts at (left, top) of the 960x544 screen and is `width` wide, at `size`."""
    height = width * size[1] / size[0]
    sx, sy = texture.width / SCREEN[0], texture.height / SCREEN[1]
    return texture.resize(size, Image.LANCZOS, box=(left * sx, top * sy, (left + width) * sx, (top + height) * sy))


def crop(im, size, left, top, width):
    return im.resize(size, Image.LANCZOS, box=(left, top, left + width, top + width * size[1] / size[0]))


def grade(im, gamma=1.0, contrast=1.0, colour=1.0, warm=0.0):
    """Moderate brightening (gamma below 1), contrast, saturation, and warmth."""
    im = im.point([round(255 * (v / 255) ** gamma) for v in range(256)] * 3)
    im = ImageEnhance.Color(ImageEnhance.Contrast(im).enhance(contrast)).enhance(colour)
    r, g, b = im.split()
    return Image.merge("RGB", (r.point(lambda v: min(255, round(v * (1 + warm)))), g,
                               b.point(lambda v: round(v * (1 - warm)))))


def background(game):
    """A quad in a race, 840x500. The gate lies over x 280..560, y 139..297: the rider stays beside it, a bike below."""
    race = Image.open(game_path(game, RACE)).convert("RGB")
    return crop(grade(race, gamma=0.72, contrast=1.1, colour=1.2, warm=0.06), BG, 70, 221, 954)


def gate(loading):
    """The logo on stained paper, without the cut-off helmet. The console lays the start button over it from y 118."""
    return screen_crop(loading, GATE, 125, 98, 700)


def icon(loading):
    """The same as the gate for the bubble, which the console cuts to a circle. The logo is wider than the picture is
    high, so the picture goes on mirrored above and below."""
    screen = loading.resize(SCREEN, Image.LANCZOS)
    tall = Image.new("RGB", (SCREEN[0], 3 * SCREEN[1]))
    for i, part in enumerate((ImageOps.flip(screen), screen, ImageOps.flip(screen))):
        tall.paste(part, (0, i * SCREEN[1]))
    return crop(tall, (128, 128), 167, SCREEN[1] - 57, 650)


def save(picture, path):
    """8-bit palette without interlacing: anything else and the console refuses the package (0x8010113D)."""
    if not shutil.which("pngquant"):
        picture.convert("RGB").quantize(256, dither=Image.Dither.FLOYDSTEINBERG).save(path, optimize=True)
        return
    raw = path + ".rgb.png"
    picture.save(raw)
    subprocess.run(["pngquant", "--force", "--speed", "1", "--strip", "--floyd=1", "--output", path, "256", "--", raw],
                   check=True)
    os.remove(raw)


def check(folder):
    bad = 0
    for name, (w, h, limit) in WANTED.items():
        data = open(os.path.join(folder, name), "rb").read()
        width, height, depth, colour, _, _, interlace = struct.unpack(">IIBBBBB", data[16:29])
        chunks, at = [], 8
        while at < len(data):
            chunks.append(data[at + 4:at + 8])
            at += 12 + struct.unpack(">I", data[at:at + 4])[0]
        ok = (data[:8] == b"\x89PNG\r\n\x1a\n" and (width, height, depth, colour, interlace) == (w, h, 8, 3, 0)
              and len(data) <= limit and b"tRNS" not in chunks)
        bad += not ok
        print(f"{'ok  ' if ok else 'FAIL'} {name}: {width}x{height}, depth {depth}, colour type {colour}, "
              f"interlace {interlace}, {'alpha' if b'tRNS' in chunks else 'no alpha'}, {len(data)} bytes")
    return 1 if bad else 0


def sheet(out):
    """The finished files as the console puts them together. The home screen, the bubble name and the start button are
    stand-ins for what the console draws."""
    def load(name):
        return Image.open(os.path.join(out, name)).convert("RGB")

    try:
        font = ImageFont.truetype("/System/Library/Fonts/Helvetica.ttc", 20)
    except OSError:
        font = ImageFont.load_default()
    page = Image.new("RGB", (SCREEN[0] + 420, SCREEN[1]), (38, 60, 92))
    pen = ImageDraw.Draw(page)
    page.paste(load("bg.png"), (60, 44))
    page.paste(load("startup.png"), (340, 183))  # template a1
    pen.rounded_rectangle((420, 301, 540, 333), 16, fill=(30, 150, 70))
    pen.text((480, 317), "Start", fill="white", font=font, anchor="mm")
    mask = Image.new("L", (512, 512), 0)
    ImageDraw.Draw(mask).ellipse((0, 0, 511, 511), fill=255)
    bubble = load("icon0.png")
    page.paste(bubble, (1106, 60), mask.resize((128, 128), Image.LANCZOS))
    pen.text((1170, 210), "FUEL", fill="white", font=font, anchor="mm")
    page.paste(bubble.resize((280, 280), Image.BICUBIC), (1030, 244), mask.resize((280, 280), Image.LANCZOS))
    page.save(os.path.join(out, "sheet.png"))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--game-dir", default=default_game_dir(), help="retail FUEL directory (default: %(default)s)")
    ap.add_argument("--out", default=DEFAULT_OUT, help="default: %(default)s")
    ap.add_argument("--check", action="store_true", help="only check the pictures in --out")
    args = ap.parse_args()
    out = os.path.abspath(args.out)
    if args.check:
        return check(out)
    check_dest_not_in_repo(out)
    if os.path.realpath(out).startswith(os.path.realpath(REPO) + os.sep):
        sys.exit("refusing to write game-derived data inside a repository: " + out)
    reader = build_reader(os.path.join(out, "reader"))
    loading = bitmap(reader, args.game_dir, LOADING)
    for name, picture in {"icon0.png": icon(loading), "startup.png": gate(loading), "bg.png": background(args.game_dir),
                          "pic0.png": screen_crop(bitmap(reader, args.game_dir, TITLE), SCREEN, 0, 0, 960)}.items():
        save(picture, os.path.join(out, name))
    sheet(out)
    return check(out)


if __name__ == "__main__":
    sys.exit(main())
