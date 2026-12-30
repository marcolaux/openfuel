# My Music

With MUSIC on MY MUSIC the player's files play in place of the game's music, with ALL in turn with it and the procedural music ([how it is drawn](PROCEDURAL_MUSIC.md#the-option-music-musicmix)). For the player: [INSTALL](INSTALL.md#my-music) "My Music".
This page is about how it works. Code: `include/fuelgx/user_music.h` (what the game calls), `src/user_music*.cpp`, `src/user_music_module/`.

## What it plays

| Ending | What may be in it | Left out |
|---|---|---|
| `.mp3` | MPEG 1, 2 and 2.5 layer 3, constant and variable bit rate | layer 1 and 2 |
| `.aac` | AAC with ADTS heads, also HE-AAC | ADIF |
| `.m4a` | AAC, HE-AAC, ALAC | bought files with copy protection, fragmented files, xHE-AAC, AAC-LD |
| `.ogg`, `.oga`, `.opus` | Vorbis, Opus | FLAC and Speex in Ogg, all but the first part of a chained file |
| `.flac` | 16 and 24 bit | |
| `.wav` | PCM with 8 to 32 bits, float | ADPCM and other compressed ones |

7 to 200 kHz, one to eight channels; what is not 48 kHz and stereo is converted. The ending is only what makes a file a candidate: what is
in it decides. WMA is not supported: it is seldom used today, and its tables would have to be cut down like those of the others.

Folders: `ux0:data/fuel/mymusic/freeride` for free ride and `ux0:data/fuel/mymusic/race` for races, made by the game (`MyMusic` in `music_mix.h`, a player for each, so that each goes on
in its own order; one plays at a time), and the folders in them (one level). At most 2,000 files of each are counted. All are played in random
order, none twice before every other had its turn. There is no list in memory: the order is a permutation that is calculated, and a file's
name is found by going through the folder again.

With ALL the player can make the files quieter (`SetVolume`, [MY MUSIC VOLUME](PROCEDURAL_MUSIC.md#the-option-music-musicmix)); with MY MUSIC they play as they are. The files themselves are not measured.

## How it is built

- **The decoders are a module beside the program,** `user_music.suprx` in the VPK: FFmpeg 7.1.1 (LGPL), decoders alone, no network, no
  protocols, no demuxers. `tools/build_user_music.sh` makes it. `Start` loads it, `Stop` unloads it, so its code and tables take no memory while the
  option is off. FFmpeg's libraries that are linked with the program for the films stay as they were.
- **The readers of the file formats are ours** (`src/user_music_files.cpp`). FFmpeg's keep the index of an M4A and a cover picture in memory; ours read
  the index in small windows from the card and step over everything that is not sound.
- **Two threads:** one reads the card in pieces of 64 KiB and puts whole packets into a store of 320 KiB (8 s at 320 kbit/s, 2 to 3 s of
  FLAC); it gives way to the world's reads (`src/card_priority.h`). The other decodes from the store, converts to 48 kHz and fills the mixer's
  `MusicRing`. It never waits for the card inside a packet.
- **Program and module belong together:** the table between them has a version (`UM_VERSION`). A module from another build does not start; the log
  says `FAIL: user_music.suprx does not start with this program`, and the game's music plays.
- **One file alone:** after `LastFile` the file that is heard plays to its natural end, without a fade and without a sound of the next one,
  and the player gives the music back. The next start goes on behind the file that was heard, also after a stop; none comes twice in a row, also when only broken files lie between.
- **Memory:** 1.2 MiB in all: one block of 0.8 MiB (both objects, the store, and an arena of 272 KiB from which FFmpeg takes all its memory), the
  module with 376 KiB and 64 KiB of stacks. Ordinary files need 21 to 256 KiB of the arena. HE-AAC and more than two channels need up to about
  700 KiB: while such a file plays, a second piece of 480 KiB is there as well (1.7 MiB). If that cannot be had, the file is left out with
  a line in the log and the next one plays. `Start` says no when 1.2 MiB and a rest for the others are not free, and the game's music plays on. Off: nothing.
- **Stacks:** 48 KiB for the decoder, 16 KiB for the reader. The deepest chain of calls in the module takes 15 KiB (Vorbis, building its tables), added up from
  the disassembly, without calls by pointer; in Vita3K the decoder uses 14.9 KiB and the reader 2.2. Both threads measure themselves
  (`src/stack_use.h`) and write it to the log when they end.
- **FFmpeg's tables** (`tools/ffmpeg-music-tables.patch`): those that are only needed for other formats are gone, and what one format needs is
  taken from the arena when a file of it is opened. AAC makes its parts for HE-AAC and 5.1 only when a file has them. Without the patch a single AAC
  file takes more than 1 MiB. FFmpeg's texts for the log are left out, and `src/user_music_module/not_needed.c` stands in for parts of it that
  no audio decoder reaches (pictures, encoders, hardware).

## Files nobody can trust

Damaged, cut off, empty or wrongly named files, giant tags and covers, and an index that does not fit cost a line in the log
(`[mymusic] left out: ...`), and the next file plays. A file with more than 4 MiB of rubbish in a row is given up. When no file is left the
state is `Nothing`, and the game's music comes back.

- `tests/user_music_test.cpp` (in `tools/run_host_tests.sh`): the readers, the order, the resampler and the player with a stand-in for the decoders, and
  thousands of files damaged at random. Also run under the address, undefined behaviour and thread sanitizers.
- `tools/build_user_music.sh --host`, then `tools/check_user_music.sh sound | damaged | play | speed`: the real decoders on the computer, with tones that
  are made there. No music is in the repository.

## What it costs the processor

Milliseconds for one second of music on an Apple M computer, C code alone, resampling included (`check_user_music.sh speed`, 28 December):

| MP3 320 | AAC 320 | HE-AAC v2 | AAC 5.1 | Vorbis q8 | Opus 256 | ALAC | FLAC 16/44 | FLAC 24/96 | WAV |
|---|---|---|---|---|---|---|---|---|---|
| 1.4 | 2.1 | 1.9 | 1.9 | 1.5 | 2.1 | 3.1 | 2.6 | 5.1 | 0.6 |

On a PS Vita (`samples/user_music_probe`, FBUM00001, 28 December), one second of music:

| | MP3 | AAC | HE-AAC v2 | AAC 5.1 | Vorbis | Opus | ALAC | FLAC 16/44 | FLAC 24/96 | WAV |
|---|---|---|---|---|---|---|---|---|---|---|
| decoding, ms | 42 | 25 | 65 | 61 | 30 | 69 | 57 | 19 | 41 | 0 |
| to 48 kHz and stereo, ms | 20 | 20 | 20 | 11 | 20 | 2 | 24 | 22 | 42 | 22 |

After that the step to 48 kHz was rewritten: it had divided twice for each frame, which the Vita has no instruction for, and the filter waited for its own last sum. The sound differs from before by
less than 0.0000004 of full scale. On the console it gained nothing: the probe of the new form (29 December) gives the same times, 20 ms at 44.1 kHz and 43 at 96 kHz.
In the game (build `2054eee2`, 29 December) files of six formats played one after the other in MY MUSIC and in ALL.
The probe loads and unloads the module three times, decodes a tone in every format and writes times and free memory to
`ux0:data/fuelgx/mymusic_probe.txt`.
