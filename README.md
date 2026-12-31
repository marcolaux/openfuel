# OpenFUEL

*FUEL*, the open-world off-road racing game made by Asobo Studio and published by Codemasters in 2009, never came to
handhelds or modern platforms. **OpenFUEL** is an open-source reimplementation that reads the files of the PC copy you own
and lets you play its world natively — starting on the **PlayStation Vita** today, with **Windows, Linux, macOS** and
potentially **Nintendo 3DS** planned next. Alongside bringing *FUEL* to new devices, one of the project's long-term goals
is helping preserve the game so the copy you own stays playable for years to come.

Repository: [github.com/marcolaux/openfuel](https://github.com/marcolaux/openfuel) · Website: [marcolaux.github.io/openfuel](https://marcolaux.github.io/openfuel/)

**This repository contains no game files. You need your own copy of the PC game**, and a PS Vita that can run homebrew.
It is a fan project with no affiliation to Asobo Studio or Codemasters.

OpenFUEL was built with a lot of help from AI coding tools and tested on a real PS Vita: all 72 career races were measured on the console
([speed](docs/SPEED.md)).

![A race through the desert: a rider on a quad bike in dry grass, a dune on the left, the low sun over hills on the right](docs/images/race-desert.jpg)

| | |
|---|---|
| ![A race at dusk: heavy cars on red gravel between burnt trees, the sky yellow and orange](docs/images/race-dusk.jpg) | ![The map page: all zones with their camps, the first one outlined in red](docs/images/map.jpg) |
| ![Night at a camp: the headlights of the buggy on the ground, lamps in the distance](docs/images/night.jpg) | ![A race on a motorbike at the edge of a forest, the low sun behind the trees](docs/images/race-forest.jpg) |

The pictures are screenshots of this port running in the Vita3K emulator.

## What works

- **The whole world of the game,** streamed from its own files, with day and night, rain, snow, storms and lightning.
- **Career races, challenges and free ride** against computer drivers, with the game's vehicles and handling. There is no online play.
- **The game's menus, films, texts and trophies,** and damage you can see.
- **Music:** the original from your copy, procedural music written for this port, or [your own files](docs/INSTALL.md#my-music).
- **About 30 pictures a second:** 29.8 on average in the first 90 seconds of all 72 career races, on a real PS Vita. [All measurements](docs/SPEED.md)

## What is missing or not right

- Heavy moments can be slower for a second, and the picture gets less sharp there.
- Performance mode leaves out part of the plants and small things far away.
- Saves of the PC game cannot be used: you begin a new game.
- Only one edition of the PC game has been tried.

[The full list](docs/KNOWN_ISSUES.md)

## What you need

- Your own installed copy of **FUEL for PC**.
- A **PS Vita with homebrew** (HENkaku / Ensō) and VitaShell, with about 4.5 GB free (5.3 GB for the version with music).

## Getting it onto your Vita

1. Copy everything in the folder of the installed PC game to `ux0:data/fuel` on the Vita.
2. Install one of the two VPKs from a [GitHub release](https://github.com/marcolaux/openfuel/releases) with VitaShell. The program is the same in both:
   - `openfuel-vita-1.0.1.vpk` (10 MB), without the procedural music
   - `openfuel-vita-1.0.1-with-music.vpk` (350 MB), with it
3. Start FUEL. If something is missing, it says what and where it goes.

The guide, with what you should see and what can go wrong: **[docs/INSTALL.md](docs/INSTALL.md)**.

### Building it yourself

```
git clone https://github.com/marcolaux/openfuel.git
cd openfuel
./build.sh "/path/to/FUEL"
```

The one command makes the VPK and the folder with the game's files. What your computer needs: [INSTALL](docs/INSTALL.md#2-building-it-yourself).

## Controls

While driving:

| Vita | Action |
|---|---|
| Left stick or D-pad | steer, lean |
| Right stick | look around |
| R or Cross | accelerate |
| L | brake, reverse |
| Square | handbrake |
| Triangle | back to the track |
| Circle | hide or show the 3D GPS: in a race along the track, in free ride to the target pinned on the map |
| Select | the map |
| Start | pause menu |
| L + Start | next camera view |

In menus: D-pad and left stick to choose, Cross to accept, Circle to go back, L and R to change the page.

Most buttons [can be changed](docs/INSTALL.md#changing-the-buttons) in the options.

## Settings

- **Options > Display > Graphics:** Quality (default) shows more; Performance shows less and stays a little smoother.
- **Options > Audio > MUSIC:** ORIGINAL (default), PROCEDURAL, MY MUSIC or ALL. [What they play](docs/INSTALL.md#the-music)
- **Options > Language** and **Options > WEATHER:** the language, the kind of weather and the time of day.

## How it was made

The story, with pictures and wrong turns: [docs/journey/](docs/journey/README.md). To read or change the code, start with [design and layout](docs/DESIGN.md) and the [build notes](docs/BUILD.md);
the other pages are in [docs/](docs).

## Credits

FUEL was made by **Asobo Studio** and published by **Codemasters**. All names, pictures, sounds and data of the game
belong to their rights holders. This project is not affiliated with, endorsed by or supported by them.

The films of the game and the files of MY MUSIC are decoded by [FFmpeg](https://ffmpeg.org) (LGPL 2.1 or later, [changes and source](NOTICE)).

The port stands on the homebrew tools of the PS Vita community, above all [VitaSDK](https://vitasdk.org), and on the
[Vita3K](https://vita3k.org) emulator. The procedural music is built from CC0 recordings by Karoryfer Samples
and FreePats ([credits](data/music/README.md)). If you choose to cut the music from your own game instead, your songs are separated
with [Demucs](https://github.com/facebookresearch/demucs).

## Support

OpenFUEL is free. If you like it, you can support my work [on Ko-fi](https://ko-fi.com/marcolaux).

## Licence

The code and texts written for this project are under the [MIT licence](LICENSE). It covers nothing else: compiled shader
programs and home screen pictures that a release may carry belong to the rights holders of FUEL ([NOTICE](NOTICE)); the
procedural music a release brings has its own note ([data/music](data/music/README.md)), and the parts of FFmpeg in the VPK are under the LGPL.
[NOTICE](NOTICE) names everything else that is linked into the program; the texts are in [licenses](licenses) and in the VPK.

Please own the game.
