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
([speed](#speed-on-a-ps-vita)).

![A race through the desert: a rider on a quad bike in dry grass, a dune on the left, the low sun over hills on the right](docs/images/race-desert.jpg)

| | |
|---|---|
| ![A race at dusk: heavy cars on red gravel between burnt trees, the sky yellow and orange](docs/images/race-dusk.jpg) | ![The map page: all zones with their camps, the first one outlined in red](docs/images/map.jpg) |
| ![Night at a camp: the headlights of the buggy on the ground, lamps in the distance](docs/images/night.jpg) | ![A race on a motorbike at the edge of a forest, the low sun behind the trees](docs/images/race-forest.jpg) |

The pictures are screenshots of this port running in the Vita3K emulator.

## What works

- **The world of the game,** streamed from its own files: ground, roads, plants, buildings, water, day and night, rain, snow, storms and lightning.
- **Career races, challenges and free ride** against computer drivers, with the game's vehicles, riders and handling rules. There is no online play.
- **The menus of the game:** camps, career, garage, map, profile pages, race editor, results and unlocks. The game starts straight into the
  menu. Drive into a camp and its menu opens, as in the PC game.
- **Finds in free ride:** the compass shows races, challenges, liveries, vista points and the special trucks near you, and you find them by
  driving up to them.
- **Damage you can see:** sparks, white and then black smoke, dents, scratched paint, doors and bumpers that swing and fall off. After a crash
  the rider of a bike or quad falls off.
- **The films of the game:** the intro, and one for every zone at the first visit to its camp. Any button skips one.
- **Music:** the original from your copy of the game. If you like, also procedural music written for this port, which is put together anew
  while you drive, or [your own files](docs/INSTALL.md#my-music).
- **The game's texts** in English, French, Spanish, German and Italian, as far as your installation has them.
- **The game's 45 trophies:** announced when won and listed under PROFILE. The three that need online play cannot be won. The PS Vita's own
  trophy system knows nothing of them.

### Speed on a PS Vita

The goal is 30 pictures a second. "On time" means that a picture came within 33 ms of the one before. In the night to 30 December 2026 a PCH-2000 drove the first
90 seconds of **all 72 career races** in Quality, the default (build `eb80b39f`):

| All 72 career races, Quality | On the whole | Lowest race |
|---|---|---|
| Pictures a second, on average | 29.8 | 29.3 (races 3 and 60) |
| On time | 99.1 % | 95.3 % (race 60) |
| In the slowest second of a race | 28.7 in the middle race | 15.5 (race 68) |

In 59 of the 72 races no second fell below 27 pictures. In six one fell below 25. In races 36, 61 and 68 that was the short black film while the vehicle is put back onto the
track; in races 3, 29 and 60 (24.2 to 24.6) the graphics chip is at its limit. No race crashed or ran out of memory.

Two faults found that night are repaired, and 16 of the races were driven again on 30 December (build `9a7463e5`). In races 36 and 61 that film no longer holds the picture up: the longest
picture while it plays takes 48 and 42 ms instead of 150 and 117 (race 68 did not come to it this time). A stop of about 0.15 seconds near a large camp in races 5 and 13 is gone; their
longest pictures now take 59 and 53 ms. In none of the 16 races did a second fall below 26 pictures. Races 3, 29 and 60 were not among them: there a second with about 24 pictures remains.

Each of these races began with a fresh start of the game. Build `4464d413`, the same as version 1.0 except for the loudness of the procedural music and one option less, was also left running for 58 minutes without one, on 30 December: 16 races, two of them in Performance, and time
in the free ride at three camps. It did not crash or run out of memory, the music had no gaps, and the races at the end ran like the ones at the start: race 5 at 29.9 pictures a second both times, race 2 at 29.6 and 29.5. A much longer session has not been tried on a console.

Three heavy races, driven whole on 29 December; two numbers are two runs (Quality: build `eb80b39f`, Performance: `5d03efe3`):

| Graphics | Race | Pictures a second, on average | In the slowest second | On time |
|---|---|---|---|---|
| Quality (default) | Race 20 | 29.5 / 29.6 | 25.0 / 25.1 | 96.8 / 97.2 % |
| Quality (default) | Race 3 | 29.5 | 24.0 | 97.2 % |
| Quality (default) | Race 57 | 29.9 | 28.5 | 99.4 % |
| Performance | Race 20 | 29.8 | 26.5 | 98.9 % |
| Performance | Race 57 | 29.9 | 28.8 | 99.6 % |

Free ride in Quality, measured earlier the same day (`2054eee2`): 99.4 % on time in a drive of five minutes from the first camp in the evening, 91.0 % in
one of ten minutes at 22:00. Several savings have been added since.

When a moment is too heavy, the world is drawn a little smaller, down to 640x368 instead of 960x544; menus and the race display always stay
sharp. In race 20 that is the case most of the time.

| Waiting, on the same console | Seconds |
|---|---|
| Start to the title picture | 4 (27 with the intro film, which any button skips) |
| Start to the menu | 10 (33 with the film) |
| Start to the world of the first camp, which loads behind the menu | 41 (64 with the film) |
| Into a race | 13 (race 20) to 19 (race 57) |
| Restart of a race | about 3 |

## What is missing or not right

- **In Performance** half of the trees and bushes are left out (never one with a trunk close to the car), small things more than 300 metres
  away are missing, such as the flags of a camp, and grass grows only near the car. The faint sheets of mist in the heaviest rain are left
  out, and wind-blown dust is made of fewer, thicker puffs.
- The camps at 22:00 are close to the PC in the emulator; this has not been checked on a console yet.
- Steep slopes 40 to 140 metres away are darker than on the PC, in Performance patchier too, because the fine ground textures end nearer to the car there.
- The foam at the shores of the lakes has a harder edge than on the PC.
- When it first rains or snows in a longer session, the picture can stop once for about 0.06 seconds.
- Tree shade from afar is a soft patch, not the shape of the tree; bare trees cast none.
- The tornado breaks fences and signs one after the other, not all at once.
- Only your own car shows dents; the others are drawn with simpler models that have none.
- The port's few own words are translated by the port, not by the game's writers.
- Saves of the PC game cannot be used: the port keeps its own, and you begin a new game.
- Only one edition of the PC game has been tried. With another one the console may have to make its own shader programs first; the game then says what it needs.
- Building it yourself has been tried on macOS and Ubuntu Linux, not on Windows.

The list with its sources: [docs/PROGRESS.md](docs/PROGRESS.md).

## What you need

- Your own installed copy of **FUEL for PC**.
- A **PS Vita with homebrew** (HENkaku / Ensō) and VitaShell, with about 4.5 GB free (5.3 GB for the version with music).

## Getting it onto your Vita

1. Copy everything in the folder of the installed PC game to `ux0:data/fuel` on the Vita.
2. Install one of the two VPKs from a [GitHub release](https://github.com/marcolaux/openfuel/releases) with VitaShell. The program is the same in both:
   - `openfuel-vita-1.0.vpk` (10 MB), without the procedural music
   - `openfuel-vita-1.0-with-music.vpk` (350 MB), with it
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

Accelerate, brake, handbrake, back to the track, the GPS, the camera view and the map can be put on other buttons: Options, the
controls page, Square. Choose an action, press Cross and then the button you want (a button another action uses is
refused). "Default controls" at the end of the list puts everything back as in the table above. The sticks, Start and the
D-pad's left and right stay as they are; its up and down lean as long as nothing else is put on them, and the menus always use the buttons above.

## Settings

- **Options > Display > Graphics:** one choice for races and free ride. It counts at once, in the pause of a race too.

  | Graphics | What you see |
  |---|---|
  | Quality (default) | more grass, plants, mist and smoke, and objects from farther away; in busy places the picture gets less sharp ([speed](#speed-on-a-ps-vita)) |
  | Performance | less of these; the picture stays sharper and a little smoother there |

  The game says the same in two lines while the row is selected.
- **Options > Audio > MUSIC:**

  | MUSIC | What you hear |
  |---|---|
  | ORIGINAL (default) | the music of your PC copy |
  | PROCEDURAL | music written for this port, put together anew while you drive: "Tide" in free ride, and in races music that [follows the race](docs/RACE_MUSIC.md). Only offered where that music is installed ([credits](data/music/README.md)) |
  | MY MUSIC | your files (MP3, AAC, M4A, OGG, OPUS, FLAC, WAV) from `ux0:data/fuel/mymusic/freeride` and, in races, from `ux0:data/fuel/mymusic/race`, in random order ([how](docs/INSTALL.md#my-music)) |
  | ALL | everything there is, mixed by chance, about 30 % of the time the original |

  If your files are too loud beside the rest, MY MUSIC VOLUME, a row that comes with ALL, makes them quieter.
- **Options > Audio:** also the volumes.
- **Options > Language:** the console's language, or one you choose.
- **Options > WEATHER:** the kind of weather and the time of day.
- The camera and GPS settings of the original are in the same menus.

## How it was made

The story, with pictures and wrong turns: [docs/journey/](docs/journey/README.md). Project website and ongoing history log:
[marcolaux.github.io/openfuel](https://marcolaux.github.io/openfuel/) (source in [site/](site/index.html)).

For people who want to read or change the code: [design and layout](docs/DESIGN.md), [build notes](docs/BUILD.md),
[renderer back end](docs/BACKEND.md), [shaders](docs/SHADERS.md), [lighting](docs/LIGHTING.md),
[vehicle physics](docs/VEHICLE_DYNAMICS.md), [menus](docs/MENUS.md), [console testing](docs/CONSOLE_TESTING.md),
[procedural music](docs/PROCEDURAL_MUSIC.md), [My Music](docs/USER_MUSIC.md). `tools/run_host_tests.sh` runs the tests on a computer.

## Credits

FUEL was made by **Asobo Studio** and published by **Codemasters**. All names, pictures, sounds and data of the game
belong to their rights holders. This project is not affiliated with, endorsed by or supported by them.

The films of the game and the files of MY MUSIC are decoded by [FFmpeg](https://ffmpeg.org) (LGPL 2.1 or later, [changes and source](NOTICE)).

The port stands on the homebrew tools of the PS Vita community, above all [VitaSDK](https://vitasdk.org), and on the
[Vita3K](https://vita3k.org) emulator. The procedural music is built from CC0 recordings by Karoryfer Samples
and FreePats ([credits](data/music/README.md)). If you choose to cut the music from your own game instead, your songs are separated
with [Demucs](https://github.com/facebookresearch/demucs).

## Licence

The code and texts written for this project are under the [MIT licence](LICENSE). It covers nothing else: compiled shader
programs and home screen pictures that a release may carry belong to the rights holders of FUEL ([NOTICE](NOTICE)); the
procedural music a release brings has its own note ([data/music](data/music/README.md)), and the parts of FFmpeg in the VPK are under the LGPL.
[NOTICE](NOTICE) names everything else that is linked into the program; the texts are in [licenses](licenses) and in the VPK.

Please own the game.
