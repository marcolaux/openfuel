# Sound outside the vehicles

What the PC game does, and how the port does it. Addresses are of `FUEL.exe`. Vehicles: `VEHICLE_AUDIO.md`.

## Samples

`SoundBank` (`sound_bank.h`) keeps the samples of vehicles and game in memory as IMA ADPCM (4.5 bits per sample). They
are counted, shared, and read by a thread below the game. A sound whose sample is not there yet stays silent. A stereo
sample plays as two voices, one for each side.

## Menu

Twelve sounds, `DATAS/SHARED.DPC`, names `DB:>SOUNDS>SFX>MENU>%s.WAV` (0x004ECD40). `GameSoundSystem` in `game_sound.h`:

- `PlayMenuSound(MenuSound)` = 0x0055A1E0; repeated calls overlap.
- `PlayMenuSoundOnce` = 0x0055A2A0, does nothing while the sound still plays. `StopMenuSound` = 0x0055A240.

| Button or event | Sound |
|---|---|
| Up, down, left, right | `NavigationOptions` |
| A | `Confirm` |
| B | `Back` |
| Start | `Start` |
| Previous / next tab | `MoveBackward` / `MoveForward` |
| X, Y | none |
| Map of the running game opens or closes | `Gps` |

Source: the button table at 0x00A026E8; a held direction repeats after 0.3 s. A widget can name its own sound instead
(0x0046D380): `Back`, `Confirm`, `NavigationOptions`, `MoveBackward`, `MoveForward`, `Cancel` or `Invalid`.

## Music

`MusicManager` in `game_music.h` picks the file and the sections (0x004E6230 to 0x004E7530), `MusicSequencer` jumps
between them at the markers of the file (0x00844570), `MusicPlayer` reads.

| When | File in `MUSIC` | Order |
|---|---|---|
| Until the first game starts | `MENU` | Whole file, looped |
| Free ride | `freeride` | Sections `1`-`2`, `2`-`3` ... `6`-`7`, starting anywhere, then in turn |
| While the player is moved to a camp or back to the free ride | `TrackLoading` | Whole file, looped |
| Race, from its countdown on | One of the nine of `AddMUSIC` in `GameTsc/Story/Levels.tsc`, at random | `intro`, then by level |

- The music restarts when the player has been moved (new place, race, back to free ride): 0.5 s fade, silence until 1 s
  has gone by, new file. Opening a menu during the game changes nothing. A file that cannot be opened is tried again
  after 15 s.
- `TrackLoading` (0x004E6610: chosen while a teleport is in progress, after the menu's and a race's music) runs from
  0x0057E650, the start of the teleport, to 0x0057DFF0, the arrival, about 1 s after the old music in the original and
  with the black screen's 0.3 s in the port. At the start of the game the menu's music stays, and a move to a race or
  while the procedural music plays has none.
- Levels of a race: 0 `standardvarN`, 1 `actionvarN`, 2 `extremevar1`. N is random, never the same twice in a row; how
  many there are is the first number of `AddMUSIC`. The rules for each kind of race are in `MusicLevel`. They are looked
  at every 0.2 s, 1 s after a change at the earliest. A new level starts at the next bar: four markers further, unless
  that one is called `NOD`. Without a change the next section follows at the end of the last one.
- `track2MixV1` calls its intro `introstart`. The original looks for `intro`, does not find it, and plays the file from
  its beginning. So does the port.

Different from the original:

- Distances to the finish are straight from gate to gate. The original follows the roads.
- "Off the road" is no road within 10 m. The original asks for the distance to the nearest road's middle within 50 m;
  the result is the same.
- Courses the port takes from the world without a race description count as circuit or career race.

A thread of its own reads the file, about half a second ahead (`MusicRing`, 64 KiB). The mixer never waits for the card.

### Gaps in a full race

Measured on the console on 25 and 26 December: in most heavy races the game's own music stopped, up to 5.6 s in race 57
and once 8.9 s. Nearly every gap over 0.2 s begins about 0.5 s after one slow read of the object or sound thread began (the music's
store) and ends with that read (52 gaps compared in ten sessions, `MUSIC GAP` against `IOSUM slow`).

Most likely cause: those threads run 7 to 10 steps below the game. Where all three cores are busy, one of them loses the
processor in the middle of a read and keeps the card, and the music's own read waits behind it, whatever its priority.
Since then every read of the game's data is made at the priority of the music (`card_priority.h`, `cardprio` 1; 0 = as before),
not during the start. The music's reads are timed now too (`music stream`); before, this wait was in no log line.

That is not the whole cause. On 26 December, with it, one read of the music took 12.3 s in race 56 while the car hardly moved and
no other read of the program was slow or on its way: something outside the program held the card, or the card itself paused.

Five tests of race 56 narrowed it down: without vsync, with the log fetched over FTP during play and folders listed on the card,
six gaps of up to 0.6 s (longest read of the music 0.8 s); in the four others, one of them without vsync but with nobody fetching, none. So
as far as tested the gaps come from our own measuring, not from playing. The 12.3 s themselves did not come back.

So the music no longer depends on the card being quick (`music_store.h`, `musicstore` 1; 0 = as before). A thread of its own reads
the file 2 MiB ahead, 16 s at 32 kHz. The store lies beside the C heap (`big_block.h`), also with `musicstore 0`. What it reads follows the sequencer: over the end of a loop to its beginning, and into the
sections that are queued. The thread that feeds the mixer takes everything out of this store. It waits for the card only at the
beginning of a file, after a stall longer than the store, and at a jump that was asked for during one. The last `MUSIC:` line of
the log says how often it waited and the least it had ahead. The generated music (an option, off by default) does not use the store.

With the store, the same test with fetching and listing gave no gap, and never less than 15.9 s ahead. The longest read of the music was
only 0.07 s that time, so the store has not yet had to carry a long stall on the console; in the host test it does.

## World

`WorldSoundSystem` in `world_sound.h`; samples in `WORLD/USA1.DPC`, numbers = keys of the game's sound table. Volumes of
the groups: wind 1, rain 0.8, thunder 0.8, animals 0.2. Speed drowns them: from 1 to 30 m/s down to 0 (wind, animals), 0.5
(rain), 0.7 (thunder). In menus and pause everything is silent.

| Sound | Rule | Address |
|---|---|---|
| Wind 106, 107, 108 | Weak to medium to strong by wind speed / 27 m/s (at least 0.1), moving by 1 per second | 0x004E81E0 |
| Wind 109 | From 2500 m to 4500 m of height on | |
| Insects 115 (day), 116 (night) | Outside the trees, by a noise over the ground; none above 2500 m, in snow, or from 0.1 of rain on | |
| Birds 117-121 | By day below 2000 m where trees stand (density > 0.1), wind up to 0.6, not in a race. Each kind every 1 s to 1 + (5 + 10 x rain) x density s, up to 25 m away on each axis, audible for 50 m | 0x004E7C80 |
| Frogs 122-125 | The same below 1500 m, only in rain and at any hour, audible for 100 m | 0x004E7F00 |
| Rain 104, 105 | Weak and strong, 0.5 together | 0x005E10E0 |
| Storm 103 | From cloud 0.95 on | 0x005E32A0 |
| Thunder 99-102 | With each strike of lightning ([LIGHTING.md](LIGHTING.md)): from cloud 0.95 on, every 0 to 5 s, 850 to 4250 m away | 0x005E32A0, 0x005E2D40 |
| Tornado 127, 129 (small), 126, 128 (big, 128 everywhere) | Full to 500 m, gone at 1000 m | 0x005BF5F0, 0x004D55D0 |
| Helicopter | Full to 200 m, gone at 600 m | 0x005153A0 |
| Falling barns, pylons, trees ([WORLD_OBJECTS.md](WORLD_OBJECTS.md), "Scenery that falls") | At times the clip names, full to 6 m, gone at 140 m times the size of the object | 0x007BC5C0, 0x00733080 |
| Way back onto the track ([VEHICLE_DYNAMICS.md](VEHICLE_DYNAMICS.md), "The film over the way back") | Once, with the start of the film, full volume, not in space | 0x0052F370, `031E4D34` of `RTC/TR_DEATH.DPC` |

Day is 6:30 to 17:30, with an hour of change on either side (0x005B98D0).

Different from the original:

- The map of the wind is not ported. Wind is the port's 2 m/s everywhere, and stronger near a tornado.
- Near a race the original draws the next bird 10000 s ahead. Here birds return after the race.
- Every tornado of a race is a big one (0x005B89E0 makes a "Tornade"); small ones (`IT_TornadoPathMove`, 0x00518DC0) need a path in the
  world, and no archive holds one.

The F14 that flies by (`world_flyby.h`) has the loop 0x4D7889EA, full to 300 m, gone at 1200 m (0x0051A380).

## Fires

The rules `OnIncinerated` of `AutoMesh.txt` place burnt trunks. Four of their objects (`DebrisFeu_Tronc01`, `_Tronc02`,
`_Souche01`, `DebrisFeuTorche`) carry an entry in the table of sounds at the end of their `Lod_Z`: 0xEFE65BEB, a loop, full
to 5 m and gone at 50 m (0x00516CB0, 0x004E9B70). They are the only objects of the world with a sound of their own:
generators, flags and wind turbines have none in the data. The port sounds the four nearest.

## Hit objects

An object that can be knocked over, and a piece of one that broke, is heard when it is hit (0x00531710). The sounds are
in the table at the end of its `Lod_Z`: key 132 for a hit, key 131 for a hard one; an object without them is silent.
Many are, and so are all the pieces of some things. All of them are in `WORLD/USA1.DPC`, 16-bit mono at 44100 Hz.

- What counts is the speed at which a contact parts, not the one at which it closes, with a vehicle, an object of the
  map or another loose body (0x0070CE10 passes it on, 0x00531C00 keeps the largest). The bare ground is no object, so
  an object that lands is silent.
- Above 1 m/s key 132 plays, above 5 m/s key 131; then the object rests 0.5 s. What it gathers meanwhile is heard
  after. It does not start anew while its sound still plays.
- Volume 0.55. The speed raises the pitch: 0.8 + 0.02 x m/s times the sample's rate (0x00732BC0).
- Full to 6 m and gone at 140 m, both times the object's scale (0x00733080).

The port takes the sample with the first hit and holds the last twelve. A hit waits up to 0.5 s for its sample, so the
first of its kind can be late. At most six sound at once. Not heard on the console yet. That the original's distances are
the defaults for these objects, and not numbers of their own, is assumed.

What the tornado throws has a rule of its own (0x005341F0, class `IT_Debris`): it counts the speed at which it closes in, and on
the bare ground too (0x005341B0). The keys are the other way round, 131 above 1 m/s and 132 above 5 m/s, full to 50 m and
gone at 500 m, always at the same pitch. All of its models have a sound, a few for one of the two keys only. The port takes the
velocity before the hit, along the push it got, for the speed of closing in; the spin is left out.

Bolts and rods that fly off a vehicle belong to the same rule but are silent in the original as well: their models have no
sounds (`DATAS/FONTES.DPC`), and they touch nothing (0x00722AC0). The same goes for doors and bumpers that fall off
(0x005CCDD7): no archive of vehicles has a sound with these keys.

Keys 110 to 114 are in the table, but the game never gives them a volume.

## Race

| Sound | When | Address |
|---|---|---|
| 247 | 3, 2, 1 of the countdown | 0x004B3DA0 |
| 248 | Start after the countdown | 0x004B3DA0 |
| 249 | Checkpoint or lap, not the finish; not in race scenarios 11 and 13. The vehicles drop to 0.15 and return by 1 per second | 0x004B36F0 |
| 250, 251 | The view leaves for another place, and arrives | 0x0057E650, 0x0057E0F0 |

Nothing plays for finish, position, won, lost, wrong way, reset or collectibles; all callers of the player at 0x004E9DA0 are
known. 247 and 248 play with the countdown of a race started from the menu (`docs/MENUS.md`).

## Volumes

Three sliders, 16 steps, linear, 8 at first (0x00832960). They are the only volumes above those of the single sounds.
The original has no limiter. The one at the end of `AudioMixer` is ours: DirectSound's mixer clips, and so would we.

The vehicles have one more set of volumes, picked by the view: `VEHICLE_AUDIO.md`, "Volumes by view".

## The dialogue recordings in `MUSIC/DIALOG`

`01.sdx` to `06.sdx` are not messages of FUEL: they hold French and Spanish dialogue of an earlier game of the studio, a few
test lines and short clicks. FUEL never plays them, and the port does not either.

## Procedural free-ride music: an extra of the port, off by default

In Free Ride, `ProceduralMusicPlayer` (`procedural_music.h`) can play clips of `freeride` and `MENU`, put together anew all the
time, instead of the sections in turn. The clips are in `MUSIC/freeride_proc.pack`, which a tool makes from the player's own files.
Everything about it: `docs/PROCEDURAL_MUSIC.md`.

- Option `GameOptionsState::musicChoice`, row 4 of `PageOptionsAudio` (MUSIC: ORIGINAL / PROCEDURAL / MY MUSIC / ALL; ORIGINAL in new saves). `MusicMix`
  (`music_mix.h`) decides which of them plays. MY MUSIC is a player of its own for the player's files (`UserMusicPlayer`, `user_music.h`); the menu, the camp and the
  loading screen keep the game's music. ALL mixes all three; row 5, MY MUSIC VOLUME (`GameOptionsState::mineVolume`), makes the player's files quieter in it.
- With ALL, `MusicManager::SetVaried` keeps a song of `freeride.wav` or a race track from coming twice in a row; the original allows that.
- Original, in the title menu and in races: no thread, no memory, no open file. Races have a player of their own ([RACE_MUSIC.md](RACE_MUSIC.md)).
- While it plays: a thread below the game mixes the clips into a `MusicRing` of `AudioMixer`, 158 KiB; also in the menus opened there. Without the pack
  `freeride.wav` plays.
