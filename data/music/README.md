# Procedural music: "Tide" for free ride, "Motor", "Diesel" and "Long Road" for races

The port plays the original music of your own copy of the game. The packs are in the VPK `...-with-music.vpk` of a release. A release also offers them as single files: for the small VPK copy them to `ux0:data/fuel/MUSIC/` on the memory card; to build a VPK with them, put them into this folder. Then set
**Options > Audio > MUSIC** to PROCEDURAL, or to ALL for a mix with the original music and your own files, and the game puts this music together anew while you drive.

| File | What |
|---|---|
| `freeride_proc.pack` | "Tide", for free ride: 50 short clips of guitars, basses, drums and ambience |
| `race_motor.pack`, `race_diesel.pack`, `race_longroad.pack` | race music that follows the race, one file for each riff ([how](../../docs/RACE_MUSIC.md)) |

`./build.sh` packs them into the VPK when all four are here, after checking them against [release_assets.sha256](../release_assets.sha256) ([how](../../docs/BUILD.md#the-version-with-music)). Without a race pack, races play the game's original music.

## Whose it is

The compositions, the playing and the sound were made for this project: scores written as text, played by a model of a
player's hands through an amplifier, a spring, an echo and a room that are worked out by the project's own code
([tools/own_music](../../tools/own_music)). No sound and no tune of the game or of its songs is in it, and no generated
audio. How it plays: [free ride](../../docs/PROCEDURAL_MUSIC.md), [races](../../docs/RACE_MUSIC.md).

## Recordings it is built from

Single notes and drum strokes from free sample sets, all published under CC0 1.0. Thank you to their makers, Karoryfer Samples and FreePats.

Composed and rendered with [tools/own_music](../../tools/own_music). Contains no audio from the game.

| Set | Used for | Source | Commit |
|---|---|---|---|
| Black And Green Guitars (Karoryfer Samples) | guitars, free ride and races | <https://github.com/sfzinstruments/karoryfer.black-and-green-guitars> | `32c2c7a34` |
| Growlybass (Karoryfer Samples) | bass, free ride and races | <https://github.com/sfzinstruments/karoryfer.growlybass> | `4f483268fc66b5a6d5781d421c0d11b8d08d3fc6` |
| Pastabass (Karoryfer Samples) | low riffs, free ride and races | <https://github.com/sfzinstruments/karoryfer.pastabass> | `90135cd026db5d4fa0fe538240b4203f085f5244` |
| Big Rusty Drums (Karoryfer Samples) | drums, free ride and races | <https://github.com/sfzinstruments/karoryfer.big-rusty-drums> | `f07ce00df34a46b6b08375be56fe116cf15782bc` |
| Electric Guitar FSBS (direct) (FreePats) | riffs, free ride and races | <https://github.com/freepats/electric-guitar-FSBS-direct> | `4c1d54601836c3e1a262b0bb0f3dea0c0a881ad3` |
| Frankensnare (Karoryfer Samples) | snare, races | <https://github.com/sfzinstruments/karoryfer.frankensnare> | `9151c2d79fcbb73c65d63f78918d4ba7abc91a81` |

## Licences of the recordings

Read at the source on 2026-12-25. The exact commits are in `tools/own_music/fetch.sh`.

| What | Used for | Licence of the sounds | Link |
|---|---|---|---|
| Black And Green Guitars (Gretsch, Hofner) | guitars | CC0 1.0 | <https://github.com/sfzinstruments/karoryfer.black-and-green-guitars/blob/main/LICENSE> |
| Growlybass | bass | CC0 1.0 | <https://github.com/sfzinstruments/karoryfer.growlybass/blob/master/LICENSE> |
| Pastabass (Bass VI) | low riffs | CC0 1.0 | <https://github.com/sfzinstruments/karoryfer.pastabass/blob/master/LICENSE> |
| Big Rusty Drums | drums | CC0 1.0 | <https://github.com/sfzinstruments/karoryfer.big-rusty-drums/blob/main/LICENSE> |
| FreePats FSBS direct | riffs, free ride and races | CC0 1.0 | <https://github.com/freepats/electric-guitar-FSBS-direct> |
| Frankensnare | snare, races | CC0 1.0 | <https://github.com/sfzinstruments/karoryfer.frankensnare/blob/main/license> |
| Everything the band `synth` plays | sequences, bass, leads, drum computer | ours, worked out in `tools/own_music/bands.py` | no recordings |
| Amplifier, loudspeaker, spring, echo, room, the race bass | all | ours, worked out in `tools/own_music/tone.py` | no recorded impulse responses, no models of products |

## Making the packs again

`tools/own_music/fetch.sh` fetches the recordings (about 3 GB, goes on where it stopped). Then, with a Python that has numpy, scipy and soundfile,
`python3 tools/own_music/pack.py tide OUT.pack` makes the pack for free ride. The race packs: [RACE_MUSIC](../../docs/RACE_MUSIC.md#making-it).

## Licence of the packs

**CC0 1.0** (<https://creativecommons.org/publicdomain/zero/1.0/>): do with it what you like.

The packs are not committed to the repository: they are too large for it. Without them `./build.sh` makes the version without the procedural music.
