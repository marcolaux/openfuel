# Procedural Free-Ride music

An extra of the port, off by default (**Options > Audio > MUSIC**, `GameOptionsState::musicChoice`). In Free Ride it plays the game's own music put
together anew all the time: guitars, bass and drums of `MUSIC/freeride.wav` and of the menu song `MUSIC/MENU.wav` (UNKLE,
"Burn My Shadow", see the credits of the game, TT 14003), chosen by where and how the player drives. It does not repeat.

While off, in the title menu and in races it owns no memory, no thread and no open file. In a menu opened during free ride and in
the camp it plays on, as the original music does.

**The clips are retail audio.** They are made on the player's computer from the player's copy of the game. The pack, the
separated songs and everything rendered from them never go into git, a `.vpk` or a public place; the tools refuse to write
into a git checkout. One of the two songs is a licensed recording.

## Two packs

The game plays the pack at `ux0:data/fuel/MUSIC/freeride_proc.pack` if there is one, else the one in the VPK (`app0:music/`); the engine is the same for both.

| Pack | What is in it | How it gets there |
|---|---|---|
| **Tide** | composed for this project from CC0 recordings ([recordings and licences](../data/music/README.md)) | a release brings it, in the VPK with music and as a file of its own |
| Cut from the game | the two songs on the player's copy, described on this page | `./build.sh music --from-game` |

The race music has packs of its own ([RACE_MUSIC.md](RACE_MUSIC.md)). They ship with the public release, like Tide
(decided 28 December 2026): Motor, Diesel and Long Road. Licence: CC0 1.0 as for Tide.

This page describes the pack cut from the game and the engine that plays either one. What it says about "retail audio" is
about that pack only.

## What the two songs are made of

| | `freeride.wav` | `MENU.wav` |
|---|---|---|
| Tempo | 118.622 (ACID chunk of the file) | 97.000 (shift between repeated bars) |
| First bars | The cue markers `1` to `7`; section 5 is 45.5 bars long | 20.097 s is bar 8 |
| Tonic | A, bass on A, E, F#, C and G | A, bass on A |
| Form | Loops of 1, 2 or 4 bars that enter and leave in groups of 4 | Groups of 8 |
| Guitars alone | 5-21 s, 104-134 s, 420-509 s, 570-585 s, 618-641 s | 0-19 s, 139-168 s |
| Voice | None | Ian Astbury, 40-79 s, 99-155 s, 168-176 s, 208-250 s, 272-293 s |

What follows from that:

- One grid for each song, and no stretching: the tempos are 22 % apart. Clips of the two never meet; a bed without a beat
  leads from one to the other.
- Whoever changes something does it on a bar line, mostly every four bars.
- The singer stays out. Cut to pieces he would be the first thing one notices.

The first version (`FPM1`, 23 December 2026) sounded robotic. It assumed 60 beats a minute, started clips up to 16 ms off,
played two drones of different chords at once and used synthesized guitars. Nothing of it is left.

## The clips: `tools/build_procedural_music.py`

```bash
python3 tools/build_procedural_music.py [--stage-vita3k]
```

Gets its Python packages with `uv`. The first run separates the two songs with Demucs (`htdemucs_ft`, about four minutes, kept
in `~/Projects/vita3k/runs/procedural-music/stems`), later ones take ten seconds. Result: `freeride_proc.pack`, 55 clips,
26 minutes, 40.4 MiB, and `freeride_proc.names` for the logs of the renderer. `--wavs DIR` writes every clip as a WAV, `--report
FILE` which clips fit together.

| Layer | Clips | Taken from |
|---|---|---|
| Pad ("bed") | 7 | A passage laid over itself in pieces of 3 s, six at a time, of which only a root and its fifth are left (E B or A E); a loop of 24 s without a seam |
| Harmony | 21 | The file as it is where the guitars play alone, otherwise the file minus drums and bass (and the voice) |
| Bass | 13 | Separated, mono |
| Drums | 14 | Separated, mono if nothing is at the sides |

The list `CLIPS` in the script says which bars. A clip has a quarter of a second before its first bar for the crossfade, and
1.75 s after the last one if it can stand alone, so that it can ring out. `cut` means that the song goes on with something else
there. **Do not put a passage with a single loud event (a crash, a fill) into a short clip:** it comes back with every round.

Which clips may sound together is worked out from their notes: the share of semitones between them, bar by bar, must not be
above what the band itself plays together. No exceptions: the build stops if a guitar has fewer than two beds.

For two guitars the same bits say whether one may **follow** the other: the notes of both, averaged over their length, must be
alike (cosine 0.905 or more), or the song itself goes from one to the other. A guitar with fewer than two such neighbours gets
its nearest two. If both can be alone, the last four bars of the old one must also go with the first four of the new one, because
they are heard together.

A guitar that can be alone is evened out: single hits far above the rest would jump out of a quiet mix. In `embers` and `smoke`
the band stops in the last bar (the singer comes in there); an earlier bar takes its place (`fill`), otherwise every round has a
hole and a bang.

Until the afternoon of 24 December 2026 it was different, and in a parked piece one heard at once that the clips did not
belong together: every guitar got three beds even if they clashed, the beds held all chords of their passage at the same
time, nothing looked at what followed what (an F after an F sharp), and a rest could cut a phrase off after four bars.
`river_bend` and `piano` left the list for the same reason: they are bridges that need what the song has around them.

### File `FPM2`, version 4, little endian

Header, 32 bytes: magic `FPM2`, u16 version 4 (2 had no rule for what follows, 3 none for the overlap), u16 clips (up to 128), u32 rate, u32 size of the file, u32 CRC-32 of the
directory, u32 x 2 length of a bar of each song in 1/256 frame, 4 bytes free. Then 48 bytes for each clip (`ProceduralClip` in
`procedural_music.h`): u32 CRC-32 of the name, u8 layer, u8 channels, u8 song, u8 energy, u16 mood, u16 gain / 256, u32 offset,
u32 bytes, u32 frames, u32 frame of the first bar, u16 bars, u16 flags, 128 bits "fits clip n". Flags: 1 can play alone, 2 cut from
the file as it is, 4 belongs to its moods and is hardly ever taken elsewhere (not used by this pack). Sound: Xbox IMA ADPCM, 32 kHz.

## The option MUSIC: `MusicMix`

| MUSIC | Free Ride | Races |
|---|---|---|
| ORIGINAL (default) | the game's own | the game's own |
| PROCEDURAL | this music | [the music for races](RACE_MUSIC.md) |
| MY MUSIC | the files in `mymusic/freeride`, in random order ([USER_MUSIC](USER_MUSIC.md)) | the files in `mymusic/race`; every race begins with a new one, and so does the free ride after it |
| ALL (the last value) | everything there is, by chance | one draw for every race and every restart |

**Which values there are** (`include/fuelgx/music_packs.h`). Every release comes with and without the packs (decided 28 December 2026); the program is the same. At its start and whenever the options open the game looks for packs in
`ux0:data/fuel/MUSIC/` and `app0:music/`, by the names of the files alone. Without any, PROCEDURAL is not offered. If it is stored, ORIGINAL is shown and played, and the save keeps PROCEDURAL until the player changes
the row, so it is back together with the packs. Where only the pack for one place is missing, the original plays there. The log line is `MUSIC PACKS`.

**ALL** mixes the original, the packs and the player's files. The shares of the playing time are in one table, `kMusicShares` in `include/fuelgx/music_choice.h`:

| There is, besides the original | Original | Procedural | Files of the player |
|---|---|---|---|
| packs and files | 30 % | 35 % | 35 % |
| packs only | 30 % | 70 % | |
| files only | 30 % | | 70 % |
| neither | 100 % | | |

Every new piece is drawn by itself, whatever came before. So two of a kind in a row happen as well as five. An original or procedural piece is meant to last three to six minutes (drawn too); a file of the player plays once, to its end.
So that long files do not take more than their share, the chance of a kind is its share divided by the mean length of its pieces so far. A race is one draw with the shares as they are, and keeps to one kind. Whatever interrupts the music (a race, a jump, a film) ends the piece.

- **From this music to a song.** From 75 s before its time is up the piece waits for a rest, in which only the held sound is left, and fades within 4 s. From its full time
  on it also takes a place without drums and bass. If neither comes within three minutes, it fades over 12 s. Then a second of quiet, then the song or the file. If the next draw is
  procedural again, it simply goes on.
- **From a song to this music or a file.** The song plays to its end; the piece ends with the song whose end is nearest to its time. If the next draw is original, the next song follows.
- **Changing the option** while something plays: 2.5 s of fading, then the other one. Changing it back within that time stops the fade.
- **MY MUSIC.** What plays fades within 2.5 s, then the first file begins. On the way to another place the file fades with the picture and gives its memory back before anything loads. No file
  that can be played, or an error: the game's own music in that place, until the option is chosen anew; the other folder is not affected. While the row stands on MY MUSIC or ALL, the Audio page names the
  folders, the formats and how many files are in each; the game makes the folders when the option is chosen. With ALL a folder without a file that can be played is left out of the draw.
- **MY MUSIC VOLUME** (decided 29 December 2026: a setting, no fixed correction and no measuring of the files). Music on sale is often mastered louder than the game's and ours. The row makes the player's files quieter, only
  with ALL and only downwards, so nothing can clip that did not before. It is shown only with ALL and if there is a file in one of the folders. The steps are about 2 dB each, so that they sound even (`kMineVolumes` in `music_choice.h`):

  | MY MUSIC VOLUME | 100 % | 80 % | 63 % | 50 % | 40 % | 32 % | 25 % | 20 % | 16 % | 13 % | 10 % |
  |---|---|---|---|---|---|---|---|---|---|---|---|
  | dB | 0 | −1.9 | −4.0 | −6.0 | −8.0 | −9.9 | −12.0 | −14.0 | −15.9 | −17.7 | −20.0 |

  A change is heard at once, also with the options open: `UserMusicPlayer::SetVolume` glides there, a quarter of a second at most for the whole range, and the mixer from block to block, so it does not click.
- **One player at a time.** The next file and the music for races wait until the last file has given back its memory and its decoders. If that takes longer than a second, a song of the game bridges it.
- **No pack, or a damaged one:** the game's own music, with every choice. The pack is looked for again when ORIGINAL has been chosen in between.

Saved in two bits: `0x80` of `ext[12]` alone is PROCEDURAL (what older versions saved as ON), with `0x80` of `ext[17]` it is ALL, and the second one alone is MY MUSIC. Versions before this one do not read the second bit:
they play PROCEDURAL for ALL and the original for MY MUSIC. MY MUSIC VOLUME is one byte of what version 7 keeps in reserve (after the places seen on the compass), the place in the table: 0, as in every older save, is 100 %. Older
versions of the port with version 7 ignore the byte and keep it. The log line `MUSIC MIX` names every new piece.

On the Mac, 10,000 pieces drawn for each case, original / procedural / files: packs only 30.0 / 70.0 / 0 %, with races and jumps in between 29.1 / 70.9 / 0; packs and files of four minutes 29.8 / 35.7 / 34.5, files of half a minute 31.1 / 34.6 / 34.4,
of 25 minutes 30.0 / 34.6 / 35.4; files only 29.0 / 0 / 71.0; damaged files only 30.0 / 70.0 / 0. 72 hours with Tide and an
invented drive (standing, 54 and 126 km/h at most): 203 of 208 ends came in a rest. The longest silence in two hours of changes between the real players was 1.2 s. Test: `tests/music_mix_test.cpp`.

## The arranger: `ProceduralMusicPlayer`

- **Arc.** 28 to 44 bars, one after the other without a gap in the beat: calm, building up, the height at about 60 %, letting go.
  Pad, guitar, band and the brightness of the guitars follow it. On the road three of four arcs after a loud one begin with four
  bars of guitar alone, then the quiet drums, the bass, and everything only from 40 % on.
- **Song.** One to four arcs of Free Ride, one or two of Burn My Shadow (while parked one of 24 bars). In the last four bars the band
  leaves, the guitar fades, the bed of the next song is there already, and its guitar grows out of that on the next line.
  A pack of our own (its clips carry `kProcClipPlace`) takes twelve bars for it on the road: calmer drums, then no bass and a guitar that can
  be alone, then only the bed.
- **Level.** What the drive asks for: parked = guitars and bed; from 12.6 km/h drums; from 43 km/h bass; from 94 km/h
  everything, with the louder clips. The arc may hold it back for a while. It climbs one step at a time; when the car stops the
  band fades within a bar.
- **From one guitar to the next.** While parked a guitar plays its phrase, at most twice; under its last four bars the next one
  comes up over two. One time in four it is after a breath of four bars with the bed. On the road the old one has one bar to go.
- **Choice.** By chance among the clips that fit, more often those that suit time of day, height, trees and weather, hardly ever
  one heard in the last minutes. A guitar has to go with the one before it, also after a rest. A clip stays 8 to 32 bars and goes round if it is shorter.
- **Sound.** Beds and guitars lose some treble by night, in rain and at the calm end of an arc (1.5 to 10.5 kHz). A small room takes up what a phrase
  leaves behind.

Every clip starts on the exact sample. The same seed and the same drive give the same piece.

Cost: 158 KiB of heap in one piece, 2 to 4 clips decoded at a time (at most 9), a thread 5 below the game's priority. The first
measurement on the console (8e284d7, 24 December 2026) was 5.6 to 9.7 % of a core, typically 7 %; the goal is 3 %. Since then the loops that run for every sample are in
`src/procedural_mix.h` (NEON, four values at a time; ADPCM from a table), a read from the card is one call instead of two, and clips
with one channel are read half as often. The sound is the same to the last bit: 33 pieces, nearly all 10 to 15 minutes long, over all drives of the
offline tool, with and without NEON, both compiled without fused multiply-add. On the console (472debb, 25 December 2026): 2.96 to 6.58 %, mean 4.5 %, which is accepted as long
as the frame rate does not suffer. 4.5 % are 0.72 ms for 512 frames (16 ms), and that is what the second `PROCMUSIC` line gives for clips and mixing
together (0.71 and 0.78 ms). The `card` part of that line (1.2 to 1.6 ms) is nearly all waiting, during which others compute: reading further ahead would not
make it cheaper.

### As loud as the game's music

Until 30 December 2026 our music was much quieter than the game's: races 8 to 11 dB below its race tracks. The recordings leave room for whatever may sound together, and nothing made up for it. Now the last
step of both players (`src/music_loudness.h`, for races and for Free Ride) turns the sum up by a fixed amount, 8.8 dB in races and 3.2 dB in Free Ride. The packs are unchanged.

What would go over the top is turned down before it is heard: the step looks 4 ms ahead, takes the gain back without a jump, returns fast after a single stroke and slowly after a loud passage. The tips of
strokes above 70 % of full scale are bent by up to 2 dB instead, so that a drum does not press the guitars down. Nothing comes out above 97 % (-0.3 dB). The music is 4 ms later than before; in a race that is
taken off when it is planned, so "GO!" stays on beat one.

Integrated loudness by EBU R 128 (LUFS), 240 s of each drive with Tide, one seed; crest is the highest peak above the average (RMS), in dB:

| | Before | Now | Loudness range before / now (LU) | Crest before / now |
|---|---:|---:|---:|---:|
| tour | -16.6 | -13.4 | 6.2 / 6.2 | 17.1 / 15.1 |
| cruise | -16.8 | -13.6 | 6.0 / 6.0 | 17.2 / 15.3 |
| sprint | -16.5 | -13.3 | 6.1 / 6.0 | 17.1 / 14.9 |
| parked | -16.9 | -13.7 | 4.5 / 4.5 | 15.7 / 15.2 |
| night | -16.6 | -13.4 | 5.1 / 5.0 | 17.2 / 15.1 |
| the pack cut from the game's songs, tour | -15.5 | -12.3 | 6.4 / 6.4 | 15.4 / 13.9 |
| `freeride.wav` / `MENU.wav` | -15.1 / -10.3 | | 10.2 / 13.8 | 17.4 / 13.0 |

The aim is a little above the average of `freeride.wav`, because its loud passages lie there. The limiter has next to nothing to do in Free Ride: 99 % of the time it changes the volume by 0.2 dB or less. The races are in
[RACE_MUSIC.md](RACE_MUSIC.md#loudness). Cost on the Mac: 0.03 ms more for a second of music that takes about 0.8 ms, so about 4 % of the player's share, and 1.1 KiB; not measured on the console.

A race, a camp or a teleport: the music fades out with the picture (0.3 s) and the player is closed when the screen is black, before
anything loads. It is out of the mixer before its thread is waited for. When it begins, it is heard once a quarter of a second is
there; should its thread get no time nevertheless, the mixer fades it out and in again once (`MusicRing::SetReserve`) instead of
stuttering. The `MUSIC` line counts missing pieces (256 frames, 5.3 ms), and how many of them were of this music.

**The gap after a jump (472debb).** Both runs on the console missed 139 pieces, 0.74 s. Most likely all at one place: after a jump the music begins
behind the black screen, and in the next frame the game waits 1.27 s for the ground of the new place, which three threads build (6 below
the game). The music was 7 below, so all three cores were taken, and its ring holds 0.51 s. A stall of 1.2 s in the test gives about the same
number. Now it is 5 below, above the threads for ground, roads and plants. Every gap has its own log line when it is over:
`MUSIC GAP n: at … ms for … ms, HEARD | volume at zero, then it went on | until the music was ended; what the game was doing …`.
Silence before the first frame and silence that is meant are no gaps. The third `PROCMUSIC` line says how near it came to one: the
least left in the ring, the longest read, the longest time without a core.

If the pack is missing, broken or of an older version, `freeride.wav` plays as without the option.

## Hearing it without the game: `tools/procedural_music.sh`

```bash
tools/procedural_music.sh --play                                  # five minutes of an invented drive
tools/procedural_music.sh --drive parked --seed 7 --seconds 600 --play
tools/procedural_music.sh --drive storm --review
```

The same C++ code as in the game, 60 times faster than it plays. Drives: `tour` (stand, road, woods, stand by night, storm),
`parked`, `cruise`, `sprint`, `night`, `storm`, `restless` (stops and starts all the time). Another seed is another piece. The
WAV and a `.tsv` with the time of every clip land in `~/Projects/vita3k/runs/procedural-music/renders`.

`--review`, or `tools/procedural_music_review.py FILE...`, measures renders next to the two songs and draws a picture of each.
Values of 24 December 2026:

| | Free Ride | Burn My Shadow | Three tours of 30 min |
|---|---:|---:|---:|
| Loudness, 10 / 50 / 90 % (dBFS) | -23 / -18 / -14 | -25 / -12 / -10 | -24 / -18 / -16 |
| Middle of the spectrum (Hz) | 445 | 588 | 465 to 496 |
| Semitones at the same time, median | 0.70 | 0.67 | 0.61 to 0.64 |
| Level steps above 12 dB, per minute | 0.2 | 1.0 | 0.1 to 0.2 |
| Silences per minute | 0.09 | 0.4 | 0 |
| Same clips at the same bars again | | | 1 to 3 % of the time |

Two more numbers from a model that compares sounds (CLAP, `laion/clap-htsat-unfused`, not part of the tools), 10 s windows:

| | Free Ride | Burn My Shadow | First version | This one |
|---|---:|---:|---:|---:|
| Nearest places in the two songs (1 = the same) | 0.90 | 0.89 | 0.76 | 0.87 to 0.93, parked 0.86 to 0.89 |
| "Live band" minus "robotic" | +0.26 | +0.08 | +0.05 | +0.16 to +0.21 |

These numbers do not say whether it is beautiful. That takes ears.

## Into the game

```bash
python3 tools/stage_game_data.py --only-procedural-music                        # Vita3K
python3 tools/stage_game_data.py --only-procedural-music --vita "$VITA_HOST"   # The console, over FTP
```

Target: `ux0:/data/fuel/MUSIC/freeride_proc.pack`, 42,366,464 bytes (40.4 MiB). `--e9`, `--retail` and `--full` include it,
`--no-procedural-music` leaves it out. **An older pack on a card has to be replaced** (`--force`), it is not opened.

Option: Options > Audio, last row, MUSIC (see above).
`StepJump` closes the player before a race loads. The log line `PROCMUSIC` says what it is doing.

Test: `tests/procedural_music_test.cpp` (off costs nothing, broken packs, only clips that fit, beats on the grid over all changes,
no hole and no sudden step, the loudness and nothing above the top, the decoder against the one of `fuel_audio`, a thread without time, nothing left behind).
