# Music that follows the race

Procedural music for races, written for this port: guitars, bass and drums that listen to the race and sound different every time. **State, 28 December 2026: connected to the game**, under
**Options > Audio > MUSIC**, PROCEDURAL or ALL. Three riffs, Motor, Diesel and Long Road, are packed. The console played Motor and Long Road on 29 December without a missing part; Diesel has not run there. Heard while playing, the music was too quiet; since 30 December it is [as loud as the game's](#loudness), which nobody has heard on the console yet. The finished packs are not in git. They ship with the public
release (decided 28 December 2026), in the VPK with music and as single files, like Tide ([INSTALL](INSTALL.md#the-music)); without them races play the game's own music.

The recordings it is made from and their licences: [data/music](../data/music/README.md). The music of Free Ride ([PROCEDURAL_MUSIC.md](PROCEDURAL_MUSIC.md))
is a player of its own. Both share only the small loops for every sample and the last step, the loudness; `tools/run_host_tests.sh` compares its source with the approved one byte for byte.

## How it works

The console does not compose. A few hundred **evenings** are written in advance, and the game goes through one of them. An evening has eight forms of 32 bars: the first,
six for the middle, and one for the last lap that brings back the tune of the start. For every two bars it says what guitars, bass and drums, and up to three voices of the
tune play **at each of three levels of heat**. All of it are two-bar recordings, played in one go, which many evenings share.

The game says ten times a second how hectic the race is (`RaceHeat`, 0 to 3). At any half bar the player can go one level up or down; into the highest one the drummer leads with
half a bar. While the tune plays the guitars step back, and the held chords give way to the kick.

| In the race | What the music does |
|---|---|
| Loading, flight over the course | the held chord alone |
| Countdown | the drummer counts in; "GO!" falls on beat one, to the sample |
| No countdown, or too late for one | the band begins a moment after the start |
| Start | level 2: a push forward, not yet the peak |
| Nobody near | level 1; alone in front it is easy |
| A rival within 60 m, then within 16 m | rises to level 2 and 3 |
| A place won | one stroke of the whole band on the next beat, at most one in two bars |
| Overturned, or about to be put back | the band breaks off, everything sounds as from behind a wall; back on the wheels it starts again quietly at the next bar line and has to earn its way up |
| Last lap | a roll, then the tune of the start |
| Last 500 m, among the first three | the peak |
| Finish | a last stroke, the band fades within 1.5 s, the held chord stays under results and film |
| Pause and its menus | the band plays on, at level 1 at most; if the countdown stood still, the drummer counts again from the right place |
| Restart | another evening: none of the last 32 comes again |
| Leaving the race | with the black screen, else within 0.8 s |

Half a second of music is always made already. A place won falls on the next beat after it, the finish comes that much later. For a crash the volume goes down at once, until the
band breaks off by itself.

**Nobody else in the race** (`include/fuelgx/race_alone.h`): the clock takes the place of the rival ahead. 20 seconds to spare are as good as nobody near, 3 are a rival beside the car, and a gate that
gives time is a place won. Where the time runs out at the gates, it is that time; where it does not, the best medal that can still be won. In a hunt it is the vehicle that is hunted. Nobody has
heard this rule yet.

**Without laps** the last quarter of the way, 1,500 m at most, is the last lap.

**Which riff:** the number of the race decides, so that a race keeps its own and the next one has another as soon as there are two packs. It is worked out anew each time and never saved: with another number of packs a race may have another riff. A restart keeps the riff and gets another evening.
With MUSIC on ALL no riff comes twice in a row.

## In the game

Packs: `race_motor.pack`, `race_diesel.pack`, `race_longroad.pack`, looked for in `ux0:data/fuel/MUSIC/` and then in the VPK (`app0:music/`; CMake takes them from `FUEL_RACE_MUSIC_DIR`,
by default `data/music/`). `MusicMix::StepRace` decides and opens, `StepRaceMusic` in `samples/fuel_ingame/main.cpp` tells the player about the race. It is closed before anything loads.

Log: `RACE MUSIC: riff .. for race ..` at the beginning, `RACE MUSIC: not started` when the game's own music plays instead, and one line at the end with reads, longest read, latest piece, parts
missed, most at once, memory and processor.

## The pack

`FRM1`, little endian, built by `tools/own_music/racepack.py` and described in `include/fuelgx/race_music.h`: header of 128 bytes, a table of 16 bytes for every recording (place, length, beats
as a bit mask, first beat, and whether these beats swing), the evenings with 7,176 bytes each, then the recordings (32 kHz stereo Xbox ADPCM, each on a boundary of 512 bytes). Header, table and every evening have
a CRC-32. Sizes, counts, numbers and places are checked before anything is used.

| | Motor | Diesel | Long Road |
|---|---|---|---|
| Recordings | 644: 79 of guitars, 146 of bass and drums, 19 of bass alone, 369 lines of the tune, 24 held chords, 7 for special moments | | 513: 87, 131, 24, 236, 28, 7 |
| Evenings | 300 | 300 | 300 |
| Size | 120 MiB: lines 75, guitars, bass and drums 38, chords 4, the rest 1; the evenings 2 | 138 MiB | 100 MiB: lines 51, guitars, bass and drums 41, chords 5, the rest 1; the evenings 2 |

Together 358 MiB. Long Road drags when it is hectic: every second sixteenth comes a third of its length late. Its table says so for each recording, so that the held chords still give way exactly at the kick.

Guitars, bass and drums stay as many however many evenings there are. Without a fixed stock of lines the size would grow without end; with it 100 evenings had 2,122 different tunes of eight bars
among 2,500, and 1,265 among 1,500 when the composer was free. Long Road, with its 236 lines: 2,163 different ones among 3,200.

**Sources: CC0 1.0 only** ([list with commits](../data/music/README.md)). Traced sample by sample for all three: Black And Green Guitars (the Gretsch), FreePats FSBS, Pastabass, Growlybass, Big Rusty Drums, Frankensnare.
Links to the licences are [in this table](../data/music/README.md#licences-of-the-recordings). The held chords, amplifiers, echo and room are worked out by our own programs.

## Loudness

The sum of all parts is turned up by 8.8 dB and kept below full scale by a limiter that looks 4 ms ahead (`src/music_loudness.h`, [how it works](PROCEDURAL_MUSIC.md#as-loud-as-the-games-music)). The packs are unchanged.
Integrated loudness by EBU R 128 (LUFS) of whole races with `tools/race_pack_render.cpp`; crest is the highest peak above the average (RMS), in dB:

| | Before | Now | Loudness range before / now (LU) | Crest before / now |
|---|---:|---:|---:|---:|
| Motor, race 3 / 7 / 12 | -18.0 / -19.9 / -18.5 | -9.3 / -11.1 / -9.7 | 5.4 / 5.2, 6.0 / 6.2, 13.7 / 13.6 | 16.2 / 11.4, 16.5 / 13.3, 16.3 / 12.2 |
| Diesel, race 3 / 7 / 12 | -17.5 / -19.2 / -18.1 | -8.9 / -10.5 / -9.5 | 6.0 / 5.6, 6.4 / 7.1, 14.7 / 14.5 | 17.4 / 10.9, 18.4 / 12.6, 16.9 / 12.0 |
| Long Road, race 3 / 7 / 12 | -18.1 / -20.0 / -18.6 | -9.6 / -11.3 / -9.9 | 5.7 / 5.3, 6.4 / 6.8, 14.0 / 13.7 | 17.4 / 11.8, 17.2 / 13.6, 17.0 / 12.6 |
| The nine race tracks of the game | | -7.6 to -10.0, mean -8.7 | 4.3 to 7.6 | 11.1 to 14.0 |

On average -10.0 now. **Calm and hectic stay apart:** from level 1 to level 3 the reference race rises by 1.5 dB with Motor (before 1.5), 1.7 with Diesel (1.9) and 2.4 with Long Road (2.8). Most of what one hears as
more hectic is more strokes, not more volume. 99 % of the time the limiter changes the volume by less than 1.5 dB. Every change of level comes at the same moment as before.

**Beside engine and effects:** `AudioMixer` limits the sum of everything. With an invented loud engine (-16 dB on average) our music pushes it down by 0.13 to 0.18 dB on average with all volumes full, the game's tracks 1, 4, 7 and 9 by 0.09 to 0.34; at half
music volume, the default, neither does at all.

A count that is told to the music less than half a second before "GO!" made a click, because the band began in the middle of a recording. Now it comes in over 4 ms.

## Memory, card, processor

One allocation of **2.6 MiB**, taken when the race is loaded and given back after it; closed, the player owns nothing. If it cannot be had, or the pack is missing or damaged, `Open` says so,
leaves nothing behind, and the game's own music goes on.

Two threads: one mixes and never touches the card, the other reads, one piece of 63 KiB at a time. A part whose sound is not there leaves within 16 ms without a click and
comes back at the next bar line. A change of level waits half a bar if its sounds are missing.

200 random races with Motor on the Mac (almost nine hours of music, crashes and laps included), with a card of a given speed:

| A read takes | One of 40 takes | Parts missing | Races with one |
|---|---|---|---|
| nothing | | 0 | 0 of 200 |
| up to 60 ms | 1.0 s | 1 | 1 of 200 |
| up to 60 ms | 1.2 s | 14 | 10 of 200 |

While a place is loaded during a drive the card may be slow for longer. Ten reads in a row that take as long as given, about twice a minute, in 40 races:

| Each of the ten | Motor: parts missing | Races with one | Diesel: parts missing | Races with one | Long Road: parts missing | Races with one |
|---|---|---|---|---|---|---|
| 0.2 s | 0 | 0 of 40 | 0 | 0 of 40 | 0 | 0 of 40 |
| 0.25 s | 7 | 5 of 40 | 13 | 11 of 40 | 10 | 5 of 40 |
| 0.3 s | 16 | 10 of 40 | 95 | 23 of 40 | 16 | 7 of 40 |
| 0.4 s | 148 | 31 of 40 | not measured | | not measured | |

One of 40 reads that takes 1.0 s: Diesel 7 parts missing in 200 races, Long Road 8, Motor 1.

Everything is there at least 0.98 s before it is heard when the card is quick. It reads 340 to 370 KiB a second, Long Road up to 420.

**Processor:** on the Mac as much as the Free Ride player (0.72 to 0.80 ms for a second of music, against 0.73 to 0.81), decoding included. That one takes 4.5 % of a core on the console, and this one
3.1 to 3.7 % (29 December, races 20, 57 and one with Long Road): no read failed, no part was missing, the longest read of the card took 1.28 s and still left 0.79 s, and it held 2,658 KiB. On average five recordings sound at once, at most 14.

## Checked

- `tests/race_music_test.cpp`: 600 damaged packs, "GO!" on the beat, no beat missing, no clicks in 60 random races on slow cards, loudness, nothing above the top, a card that stops, pause in the countdown, restarts, memory. Also with the address and undefined behaviour checkers.
- **Against the reference:** `racepack.py motor PACK --check REF.wav` plays the first evening through the reference race in Python, `tools/race_pack_render.cpp PACK OUT.wav --evening 0` with the player of the
  game. All changes of level fall on the same half bar. The first bars of the band were the same to the last bit before the loudness was added; where the tune plays the difference is mostly 10 to 25 dB below the music, most likely because the guitars step back a little differently.
  Four moments are different on purpose: places won and the crash (half a second later) and the roll (the short one, when the long one is not read yet).
- The way of cutting the music was compared blind with the approved race: hardly to be told apart.

## Making it

`tools/own_music/fetch.sh` once (about 3 GB), then `racepack.py motor FOLDER_FOR_TAKES --pack motor.pack 300 390` (about ten minutes, the half hour of Diesel was on a busy Mac; the takes, 640 MB, are kept and used again).
Motor: 126,050,304 bytes. Diesel (`racepack.py diesel ...`): 144,332,800 bytes, 300 evenings. Long Road (`racepack.py longroad ... 300 240`): 105,284,096 bytes, four minutes.
`build/host-tests/race_pack_render motor.pack OUT.wav --race 5` plays a random race, `--many 200 --each 60 --stall 1000` or `--burst 300` measures.

**MUSIC on ALL without the game:** `tools/music_all_render.cpp` drives until every kind of music has followed every other one, then into a race with our music, with the players of the game, and cuts the drive down to these moments. Its header
says what it needs; it has to be linked with the decoders of `tools/build_user_music.sh --host-fast`.
