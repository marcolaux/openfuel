# Installing

From your own PC copy of FUEL to driving on your PlayStation Vita. Vita is the first playable target, with Windows, Linux,
macOS and potentially Nintendo 3DS planned next. There are two ways to set it up:

- **[The short way](#1-the-short-way-copy-the-game-install-the-vpk):** you have the VPK of a release. Copy the game, install the VPK, play.
- **[Building it yourself](#2-building-it-yourself)** with one command, `./build.sh`.

## 1. The short way: copy the game, install the VPK

You need a **PS Vita with homebrew** (HENkaku / Ensō) with VitaShell and about 4.5 GB free (5.3 GB for the version with music), your own installed copy of **FUEL for PC**, and one of
the two VPKs from a [GitHub release](https://github.com/marcolaux/openfuel/releases). No computer programs, no shader compiler.

| File | Holds | Size | Installed |
|---|---|---|---|
| `openfuel-vita-1.0.1.vpk` | everything but the procedural music | 10 MB | 33 MB |
| `openfuel-vita-1.0.1-with-music.vpk` | the same program, and the [procedural music](#the-music) for free ride and races | 350 MB | 446 MB |

1. **Copy the whole game.** Connect the Vita over USB with VitaShell and copy everything in the folder of the installed game (the one with
   `FUEL.exe`) to `ux0:data/fuel` on the memory card, so that there is a file `ux0:data/fuel/WORLD/USA1.DPC`. That is 4.1 GB.
2. **Install the VPK** with VitaShell.
3. **Start FUEL.**

Everything of ours is inside the VPK: the shader programs, their tables and, in the large one, the procedural music for free ride and races. The game makes its own folder
`ux0:data/fuelgx` for what it notes down. To update, install the new VPK over the old one; nothing else has to be copied or deleted.

If something is missing, the game says so at the start, in the language of your console, and what to do: see
[the messages](#4-the-shader-programs-and-sonys-compiler). Then go on with [the first start](#5-first-start).

## 2. Building it yourself

### What you need

- **FUEL for PC**, installed. The folder to point at holds `FUEL.exe` and the folders `WORLD`, `DATAS`, `MUSIC`.
- A **PS Vita with homebrew** (HENkaku / Ensō), with VitaShell, and about 4.5 GB free on the memory card (5.3 GB for the version with music).
- A computer with about 7 GB free and these programs:

| System | Command |
|---|---|
| macOS | `xcode-select --install`, then `brew install cmake ninja` |
| Debian, Ubuntu | `sudo apt update`, then `sudo apt install python3 python3-venv build-essential cmake ninja-build curl bzip2 xz-utils git` |
| Windows | in PowerShell `wsl --install -d Ubuntu`, then inside Ubuntu the line above |

The build never installs anything system-wide and never uses `sudo`.

### Build

```
git clone https://github.com/marcolaux/openfuel.git
cd openfuel
./build.sh "/path/to/FUEL"
```

On Windows with WSL, a game in `C:\Games\FUEL` is `/mnt/c/Games/FUEL`.

It first says what it will download, about 110 MB, and asks. Then it works for 6 to 15 minutes. At the end you see a table with `done` or `skipped` for each step, then
`Ready.` If it was stopped or a step failed, run the same command again: it goes on where it was.

The result is in the folder `~/openfuel-setup` in your home folder:

1. Copy `openfuel-vita-1.0.1.vpk` to the Vita and install it with VitaShell.
2. Copy the content of `ux0/data/` into `ux0:data/`. That makes `ux0:data/fuel/`, about 4.0 GB.
3. Start FUEL.

Do not pass this folder on: it holds the game's data. The single steps, the version with music and music cut from your own game: [BUILD](BUILD.md#the-steps-of-buildsh).

## 3. Music and films

### The music

**By default you hear the game's original music** from your PC copy. Procedural music is in the larger VPK and plays only when you choose it: **Options > Audio >
MUSIC**.

| MUSIC | Plays |
|---|---|
| ORIGINAL (default) | the music of your PC copy |
| PROCEDURAL | "Tide" in free ride, and in races music that follows the race; only offered where this music is there |
| MY MUSIC | files of yours ([below](#my-music)) |
| ALL | everything there is, drawn by chance: about 30 % of the time the original, the rest procedural music and your files in equal parts, or the one of the two that is there |

**Two versions of every release:** `openfuel-vita-1.0.1-with-music.vpk` with the procedural music (350 MB) and `openfuel-vita-1.0.1.vpk` without it (10 MB); the program is the same, and MY MUSIC is in both.

**To add the music to the small version later,** download the packs, which a release also offers as single files, and copy them to `ux0:data/fuel/MUSIC/` on the memory card. No new VPK is needed: the game looks
for them at its start and whenever the options open. Each works without the others.

| File | Plays | Size |
|---|---|---|
| `freeride_proc.pack` | "Tide", in free ride | 37 MB |
| `race_motor.pack` | "Motor", in races | 126 MB |
| `race_diesel.pack` | "Diesel", in races | 144 MB |
| `race_longroad.pack` | "Long Road", in races | 105 MB |

The music was composed for this project from CC0 recordings ([credits and licence](../data/music/README.md)).

### My Music

The game can play files of yours instead of its music (**Options > Audio > MUSIC**: MY MUSIC, or ALL for a mix with the other music). There are two folders on the memory card:

| Folder | Plays |
|---|---|
| `ux0:data/fuel/mymusic/freeride` | in free ride |
| `ux0:data/fuel/mymusic/race` | in races |

1. Choose MY MUSIC or ALL once: the game makes both folders. You can also make them yourself.
2. Copy your files there, by USB or FTP with VitaShell. For the same music in both places, copy it into both. Folders in them (an album each) are fine, deeper ones are not looked into.
3. Open the Audio page again: under the row it says how many files it has found in each.

The files of a folder play in random order, all of them once before one comes again. Every race begins with a new one, and so does the free ride after it. If one of the folders is empty, the game's
music plays there. With ALL, one file plays to its end, then it is drawn again what comes next. The menu and the loading screens always keep the game's music.

**Your files are louder than the rest?** Much music is. With ALL a row **MY MUSIC VOLUME** is below MUSIC as soon as the game has found files of yours. It makes only your files quieter, from 100 % (as they are, the default) in ten
even steps down to 10 %, and you hear it at once if one is playing. The game's music and the procedural music stay as they are, and so does MY MUSIC alone; MUSIC VOLUME above is for everything together.

![The Audio page with MUSIC on ALL: below it MY MUSIC VOLUME, then the two folders, the formats and the number of files found in each](images/my-music.jpg)

MP3, AAC, M4A (AAC and Apple Lossless), OGG, OPUS, FLAC and WAV work, up to 2,000 files. WMA and bought files with copy protection do not. A file the
game cannot play is left out; if there is none it can play, or too little memory, you hear the game's music.
Inside, see [USER_MUSIC](USER_MUSIC.md).

### The films

The PC game plays an intro at the start and a film at the first visit to the camp of each of its 19 zones. The port plays them at the same
moments, straight from your game's own files, `VIDEOS/720P/*.bik` (0.8 GB). There is nothing
to convert.

Any button skips a film, after its first second and a half. The loudness is that of **Options > Audio**, music. A film that is not there is
skipped: leave out the folder `VIDEOS` if you do not want them.

## 4. The shader programs and Sony's compiler

The PS Vita draws with programs made by Sony's shader compiler, `libshacccg.suprx`. The VPK of a release holds them ready-made (27 MiB), so
your console does not have to compile anything and **you do not need `libshacccg.suprx`.**

They are made from the shader files of the game. If your edition has other ones than the edition they were made from, or if you
built the VPK without them (the development repository does not contain them), the console has to compile them itself. For that
`libshacccg.suprx` is needed: it is Sony's compiler, it is not part of this project, and it comes from your own console. The homebrew app
ShaRKBR33D puts it where it belongs, `ur0:data/libshacccg.suprx`. The start then makes all programs that are
missing, once, and shows how far it is. How long depends on how many files differ: about 50 minutes were measured on a console for the basic
1,584 programs, and there are more than 9,000 variants of them, so a wholly different edition would take hours. You can stop it: the next start goes on.

The game tells you in a system message, in English, French, Spanish, German or Italian:

| Message begins with | Cause | What to do |
|---|---|---|
| "FUEL needs the files of the PC game." | a file of the game is not there; the message names the first one | copy the whole content of the game's folder to `ux0:data/fuel` |
| "The files of the game are one folder too deep." | the folder itself was copied, for example to `ux0:data/fuel/FUEL` | move what is in it to `ux0:data/fuel` |
| "This VPK holds no shader programs." | a VPK of your own without `data/shaders/` | take the VPK of a release, or install `libshacccg.suprx` |
| "This VPK lacks shader programs for your edition of FUEL." | another edition, no compiler | install `libshacccg.suprx`; please report the edition |
| "The console makes the shader programs for your edition of FUEL.", with a bar | another edition, or a VPK without the programs; the compiler is there | nothing to confirm: connect the charger and wait; it happens once |

After the first four the game ends when you confirm.

## 5. First start

Start FUEL from the home screen. You should see the intro film after about 4 seconds (any button skips it), then the title picture
with LOADING, and then the menu of the first camp, which opens by itself: no button is needed. The world behind it appears later. This is the same in a new game.
Measured on a console, seconds after the start:

| | Title picture | Menu | Garage | World behind the menu |
|---|---|---|---|---|
| with the whole intro film | 27 | 33 | 40 | 64 |
| without it | 4 | 10 | 17 | 41 |

A race takes 13 to 19 seconds to load, its restart about 3. Without
`libshacccg.suprx` the first start also looks up once whether every program is there; that takes about two seconds on the console and is
remembered.

![The title picture: the FUEL logo between motorbikes and a buggy, LOADING at the bottom right](images/start-title.jpg)

The table of the buttons is in the [README](../README.md#controls).

In the game, Options and then the controls page show a picture of the console with what every button does. Since 1.0.1 it also names L + START for the camera view.

![The controls page: a PS Vita with a line from each button to what it does, and "L + START: Change camera" at the lower left with a line to both](images/controls-pad.jpg)

### Changing the buttons

Accelerate, brake, handbrake, back to the track, the GPS, the camera view and the map can be put on other buttons: Options, the
controls page, Square. Choose an action, press Cross and then the button you want (a button another action uses is
refused). "Default controls" at the end of the list puts everything back as in the table. The sticks, Start and the
D-pad's left and right stay as they are; its up and down lean as long as nothing else is put on them, and the menus always use the buttons of the table.

### Graphics, language and saves

**Options > Display > Graphics** has two values for races and free ride together: Quality (default) shows more grass, plants, mist and smoke, Performance less of
these for a picture that stays sharper and a little smoother in busy places. It counts at once.

The texts are in your console's language if your installation of the game has it, else in English. Options > Language
chooses another. They are the files in `trtext`; English is `tt01.pc`.

A new game shows the film of its first zone when you first drive out of the camp. If you begin with a race, it comes after the race.

You begin a new game: saves of the PC game cannot be used. Your progress is in `ux0:/data/fuel/saves`; copy that folder
if you want to keep it.

## When something goes wrong

| What you see | Likely cause and what to do |
|---|---|
| `... is not the game: there is no WORLD/USA1.DPC` | point at the folder that holds `FUEL.exe` |
| `the game folder lacks ...` | the installation is incomplete or a different edition; repair it |
| `MISSING` lines before the first step | install what the line names (table in section 2) |
| `Run again with --yes to allow these downloads` | the run had no terminal to ask; add `--yes` |
| a step `failed` | read the last lines on screen and the named log, then run the named command again |
| `the downloaded VitaSDK archive is damaged` | run again; it downloads anew |
| `data/music/... is not the file this version was released with` | the download is incomplete or the file was changed; fetch it again |
| `data/music/... not there: get the music packs of the release` | some of the four packs are missing: fetch them too, or build with `--no-music` |
| No "Tide" but your game's songs in free ride | a pack on the memory card wins over the one in the VPK: delete or replace `ux0:data/fuel/MUSIC/freeride_proc.pack` |
| PROCEDURAL is not offered | there is no pack: you have the small version ([add the music](#the-music)) |
| No films, or one that stops after a few seconds | `ux0:data/fuel/VIDEOS` was not copied, or the memory card reads too slowly; try another card |
| VitaShell refuses the VPK | check that homebrew is enabled; report the error number |
| A system message about shader programs | section 4 |
| At the start a message with a bar, for minutes or hours | the shader programs are being compiled (section 4) |
