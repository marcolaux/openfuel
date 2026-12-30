# Vehicle sound

The vehicles sound the way the PC game makes them sound: the same samples, chosen, tuned and mixed by the same rules.
Addresses are those of the PC executable. "Key" is the number of a sound in a vehicle's sound table, "param" a
VehiclePP number.

| Part | File |
| --- | --- |
| Rules of the PC game: which sounds, how loud, which pitch | `src/retail_vehicle_sound.cpp` |
| Samples in memory, loader thread, one driver per vehicle, distance and direction | `src/vehicle_sound.cpp` |
| Sound tables in the archives | `MultiCategoryVehicleBank::GetPlayableVehicleSounds` |
| Mixer | `AudioMixer` in `src/fuel_audio.cpp` |
| Values taken from the simulation | `ReadVehicleSoundInput`; use in the game: `StepVehicleSounds` in `samples/fuel_ingame/main.cpp` |

## Data

- A vehicle's sound table is at the end of the body of its skeleton `Lod_Z` (class `0x73DC6A13`):
  `u32 count; {u32 key, u32 sound}[count]; u32`.
- `Sound_Z` (class `0x329ECCE8`): the resident record has the 14 byte header `u32 name, u32 rate, u32 bytes, u16 flags`
  (1 = 16 bit, 2 = loop, 4 = stereo). The streamed record has the PCM. All vehicle sounds are 16 bit, mono, 44100 Hz.
- All 78 vehicles have a table and every sample in them can be read. Each vehicle has eleven engine loops of its own
  (the convoy truck in `BONUS1.DPC` has five: idle and four with load),
  0.5 to 2.5 MB of PCM; the other sounds are mostly shared.

## Rules

| Sound | Keys | Rule | Address |
| --- | --- | --- | --- |
| Engine | 2-7 (off load), 9-13 (on load) | Six layers over the revs. Pitch and volume come from curves of 100 steps made from params 636-642 (rpm of each loop), 644 (width) and 649 (volume). Layers 2-6 exist with and without load; the share follows the throttle, `1.1 t / (t + 0.1)`, at 5/s. The revs wobble slightly. Quieter with speed, down to 0.75 at 9 m/s | 0x005DBED0, 0x005D98C0, 0x005D9740, 0x005D9CA0 |
| Rev limiter | 93 | Starts again each time the limiter throws the tachometer back | 0x005D9800 |
| Pops | 94-97 | Throttle below param 653, revs above 654 and falling faster than 646; then a pause of 1 to 1.5 times param 645. One of four at random | 0x005D9D60 |
| Rolling | 32-63 | Per wheel on the ground, by its strongest surface: a slow and a fast loop, blended from 4 to 40 m/s. In water 36 and 37, blended from 2 to 20 m/s | 0x005DAD60, table 0x00A06160 |
| Wind | 64 | Speed / 35 m/s | 0x005DAD60 |
| Transmission | 65 | Param 650 times the revs, pitch up to 1.5 | 0x005DAD60 |
| Skidding | 14-30 | Per wheel on the ground, by surface: friction demand / limit above param 634, more with the brake. Pitch rises with the slip above param 635 | 0x005DA7C0, 0x005DA710 |
| Gravel | 76-83 | Skidding on loose ground, about once a second at full strength, one of eight at random | 0x005DAC50 |
| Impacts | 66-70, 72 | When the contact lets go: by the size of the contact vector (above 1, 8 and 100) and its direction in the vehicle. 72 only for vertical ones | 0x005D9F70 |
| Scraping | 71 | Contact vector across the motion | 0x005D9F70 |
| Into water | 75 | Falling into more than 1 m of water faster than 10 m/s | 0x005D9F70 |
| Suspension | 84-89 per wheel, 90 | Springs at their turning point, params 651 and 652 | 0x005DB350 |

- The names `ABSORBER_1` to `ABSORBER_6` next to the suspension (0x005D8A40) are entries of `Vibrations.tsc` for a gamepad that shakes
  (0x004E4530), not parts of the vehicle. The Vita cannot shake.
- Volumes glide at rates that belong to each track (0x005DDFC0, table built in 0x005D8A40).
- The engine of the player gives way to impacts (0.3, back at 1/s), skidding (down to 0.8) and to the air under all wheels
  (0.65); the last two go down at 0.5/s and up at 0.25/s (0x004EAF00, 0x004EB270).
- Other vehicles only have the engine, at 0.8. One that merely follows its path has no throttle and
  `1000 x speed` rpm, times 0.66 until it is at most 6000.
- Distance: full volume up to 50 m, silent from 350 m; a vehicle behind the camera counts three times as far for the
  cut-off. Direction: 0.9 times the sine to the side takes volume from the other ear. No Doppler effect
  (0x00733150, 0x005D8E60, 0x00834630, 0x008346C0).
- Paused game: drivers stand still, volume 0.
- Keys 91, 92 and 98 are in the tables, but nothing in the game starts them; the port does not load them. No trigger was
  found for a horn, a starter or a turbo, and a wreck has no sound of its own.

## Volumes by view

Each group of sounds has a volume, and every group is multiplied by one for all. The game has three sets of these and
picks one every frame by the view (0x00402930 calls 0x004EB0A0): PP 2050 and on in the hood view, PP 2080 and on in
the far view, PP 2020 and on in the near view and with every other camera. The volumes in use glide to the set at
2 a second (0x004EB2A0). The port reads the three sets from the player's `Param/pp001.tsc` (the lines of the PC).

| Offset in the set | Group | Near | Hood | Far |
| --- | --- | --- | --- | --- |
| 0 | all | 1.15 | 1.5 | 0.75 |
| 1 | engine | 0.9 | 1.5 | 0.9 |
| 2 | pops | 0.5 | 0.3 | 0.5 |
| 3 | rolling, wind, transmission | 1.4 | 1.5 | 1.4 |
| 4 | skidding | 1.2 | 1.3 | 1.2 |
| 5 | impacts | 1.15 | 1.1 | 1.15 |
| 6 | rev limiter | 1.0 | 1.0 | 1.0 |
| 7 | suspension | 0.7 | 0.8 | 0.7 |
| 14 | gravel | 0.6 | 0.5 | 0.6 |

The engines of other vehicles follow the set too, as in the game. A track's volume ends at full scale, so in the hood
view many engine loops are at the top and the gain is less than the numbers suggest: in a made-up drive of four
vehicles with their own samples the hood view is 0.2 to 2.4 dB louder than the near one and the far view 1.7 to
3.2 dB quieter (mean level). Peaks above full scale are turned down by the limiter: 0.5 to 19 % of the time in the
near view, 10 to 29 % in the hood view. Not yet heard on the console.

## Memory and time

- The player's engine loops stay PCM; every other sample is held as IMA ADPCM (4.5 bits per sample). Samples are shared
  between vehicles. The player's vehicle needs 0.5-2.5 MB PCM and 1.9-3.2 MB ADPCM. Each other vehicle adds its engine,
  0.15-0.7 MB.
- Samples are read and packed by a thread below the game. A sound whose sample is not there yet stays silent.
- The mixer has 64 voices; the player uses about 8, at most about 20. Nothing is allocated in the audio thread or, while
  the set of vehicles stays the same, in the frame. `SOUND` at the end of the log has memory, mixing time, the time in
  the frame and the longest wait for the mixer.

## How it was checked

- The original driver (0x005D8ED0) ran in an x86 emulator behind the original simulation, on memory taken from the
  running PC game, with a script of throttle, brake, surfaces, water and contacts. The port's driver got the same inputs:
  8 runs, 6 vehicles. Curves equal to 1e-6. Of about 59,000 track values that sound, 109 differ by more than 0.001 and 13
  by more than 0.01, all where the revs fall exactly on a step of the volume curve.
- `tests/retail_vehicle_sound_test.cpp` repeats this with made-up vehicles and results of the original code.
  `tests/vehicle_sound_test.cpp` checks the bank, `tests/fuel_audio_test.cpp` the mixer.
- The same runs were rendered by the port and by a plain mixer in double precision from the original's tracks. In
  the first second the difference is 36 to 52 dB below the signal; later the phases of the loops drift apart, and the
  levels of pieces of 0.1 s differ by 0.12 to 0.18 dB in the median. Single pieces differ by up to 10 dB: the emulator
  let every one-shot sound end after 0.4 s, the port plays it to its end.

The scripts, recordings and WAV files are not in the repository; they are on the development machine under
`~/Projects/vita3k/runs/parity/audio`.

## What differs or is missing

- Pops come from the body of the vehicle, in the original from the ends of the exhausts.
- After a change of vehicle the original keeps curve values of the previous vehicle in steps that the new one does not use.
  The port starts with empty curves.
- Peaks above full scale are turned down by a limiter instead of being cut off. DirectSound itself has none; Windows since
  Vista has one behind it.
- The balance between vehicles and music is the port's own.
- Six-wheeled trucks have four wheels in the simulation, so their per-wheel sounds have four sources.
- A vehicle without a sound table gets a made-up engine loop, and the log says so. That happens with none of the 78.
- The checkpoint sound was a random vehicle sound. It is gone; what the PC game plays there has not been looked up.
