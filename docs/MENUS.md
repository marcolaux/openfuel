# Menus

The interface of the original game, drawn from its own data. Done: main and camp menu, pause menu, garage, options. The other pages
still have the port's old look, see "Missing". The HUD of the free ride is not part of this (`docs/INTERFACE.md`).

## Where it comes from

| What | Source |
|---|---|
| Pages, places, colours, groups, start entry | `GameTsc/Interface/InterfacesInfosPacked.tsc`, a script with 146 pages (`CreatePage`, `AddMenuItemImage`, `AddMenuItemLabelTT`, `AddMenuItemButtonTT`, ...), laid out for 1280 x 720 |
| Texts | `TT_...` numbers in the text files; the pages name them by number |
| Pictures | materials of `SHARED.DPC`, found by the checksum of their name; animated ones from their `MaterialAnim_Z` |
| Fonts | the two of `SHARED.DPC`: first = headings, last = small |
| Garage preview | `Param/pp001.tsc`, lines `PP 62`-`73` and `PP 300`-`314` |
| Races, challenges, vehicles, prices, liveries, paints | the same tables that the race and the vehicles use |

## Parts of the program

| File | Task |
|---|---|
| `menu_script` | reads the script and the texts |
| `menu_screens` | the flow: which pages a screen consists of, selection, keys, pop-ups, events. No drawing, runs on the host |
| `menu_options` | the pages of the options tab, part of `menu_screens` |
| `menu_game_data` | fills lists from career, profile and vehicles |
| `menu_map`, `menu_map_data`, `menu_map_page` | the MAP tab: its arithmetic, its data, its page (part of `menu_screens`) |
| `menu_draw` | loads the materials of the open screen, draws, frees them again |
| `menu_stage` | vehicle or driver beside the garage menu |
| `game_menu` | the four above in one object; the game opens it, passes the pad on and carries out the events |

One general interpreter reads all pages. Only what the original does in code (filling lists, showing and hiding entries) is code
here as well.

## Flow

```
title --Start--> camp menu --Back--> driving --Start--> pause menu
camp menu: CAREER > race > difficulty > (garage, if the race needs another vehicle) > race
           CHALLENGES > challenge > text > (garage) > race
           CHANGE CAMP > camp, SAVE
garage:    DRIVER > head, chest, legs, skin > type > livery;  VEHICLE > buy / use;  LIVERY;  PAINTWORK
options:   CONTROLS > configuration, settings;  DISPLAY;  AUDIO;  BONUS CODES > keyboard > result;  CREDITS
pause:     free ride: the entries of the camp menu;  race: CONTINUE, RESTART, GO OFFLINE FREE RIDE
```

L and R change the tab. In a race the garage and the race editor are closed.

## Start

`faststart 1` (default; 0 = everything is loaded before the first picture). Not in the automated check and the reference views: they
load everything first. What does not need each other is read by a second thread at the same time (`startbeside`, `terrainbeside`; order in
`load_turn.h`): heights, roads and plant index beside the vehicles (their reads of the card wait for those of the vehicles, `garagefirst`), effects and shader programs beside the ground.

| Step | Main thread (loads, 4 priorities below the game) | Thread `fuelgx_start` (pad and pictures, about 30 a second) |
|---|---|---|
| 1 | renderer, shaders, fonts, texts, title picture | - |
| 2 | courses, vehicle tables, career, save, menu, sound: `menu_ready` | title: `WORLD/MENU.DPC`, picture 0xFB2DDC70, with LOADING (TT 300) at the bottom right; no button is asked for. At `menu_ready` it fades into the menu in 0.3 s. A new game does the same; its first film comes later, see "Films" |
| 3 | vehicle and driver models: `garage_ready` | camp menu over the loading art in the menu's orange; garage pages show the loading picture until then |
| 4 | terrain, plants, ground, effects, then the last camp of the save and what its first camera sees, its water in a second thread (`waterahead`) | the whole menu works, see below |
| 5 | `world`: takes the pictures over; the art behind the menu fades into the world in 0.5 s, once ground and plants are there | has ended |

The menu opens by itself (decided 2026-12-29); the original waits for START at the title (TT 1218). A button held from skipping the intro
does nothing in it until it is let go. START there would leave the camp, so the first START after the start does nothing unless the menu was
used before (`FirstStart`); lists with `press START` at the title still run. No way leads back to the title.

What the player does before `world`:

| Choice | What happens |
|---|---|
| garage, options, map, profile | at once; a weather or quality chosen now reaches the world when it is there |
| race editor | loading picture (its points lie on the roads of the world; `MenuData` gives no roads while loading), L / R / Circle leave it |
| leave the camp, race, challenge, another camp, heliport | loading picture; the loader goes to that place (a race also gets its computer vehicles), then the choice is carried out as in the running game |
| tutorial pop-ups (START YOUR ENGINES, garage, map, the two before the first race) | over the page as in the running game; one still open at `world` stays open. The race is chosen when they are read |
| save (also the one made when the menu opens) | written at `garage_ready`; until then the profile keeps its own vehicle |
| START + SELECT in a test run | the program ends at once; if a save waits, right after it is written |

A menu page that is to work while loading must not ask the terrain, the streamer or the player's vehicle
(`IngameSession::starting`; `load_turn::Active()` is also true in every jump), and hands what changes the world to the main loop as a menu event.

- **Where it starts:** the camp of the saved event; a new game, event 0 or an unknown event: Offshore Shack ("YellowStone").
- **The turn** (`load_turn.h`): the textures, buffers, programs and the GPU belong to one thread at a time. The functions that make, lock or
  free them take the turn themselves, so code that loads needs nothing. Drawing takes it for a whole picture. `load_turn::Require` logs
  `FAIL start: ... without the turn` when something draws or changes the render state without it. No submit thread while loading.
- **The save** is not written before profile, career and garage are complete (`HoldProfileSaves`).
- 2D quads that belong behind the vehicle or driver of the garage: `DrawOverlayBackdrop` (`gxm_targets.h`).
- The menu is open when `ActivatePlayableEvent` brings the first place, so nothing on that way may free its pictures: the pages
  after a race have pictures of their own (`resultsDraw_`), which `GameMenu::CloseResults` frees. A menu, HUD or tutorial quad whose picture
  is not loaded gives `FAIL menu: ... quads not drawn` once in the log (`MenuDraw::Stats::lost`).
- START + SELECT, while it loads or later, leaves only a test run (a play or reference list, or `console_run.flag`). In a
  player's game the two held together do nothing (`QuitPair`); the PS button is the way out.
- **Jumps in the game** (a race, a retry, a camp, a teleport): not the picture of the start but the screen of the PC's
  `loading_generating*.png`: black, the FUEL logo over the whole screen, one line of the player's statistics at the lower
  left, GENERATING (text 665, the start has 300 LOADING) with moving dots at the lower right. The same thread draws it
  while the jump loads, and the game while the new place fills in. A load shorter than 0.25 s stays black (a restart of
  the same race). Runs without a normal start (automated check, reference views) stay black.
  - Logo: the original looks up `FUEL_POCHOIR_LOAD` (0x00503860); that is material 0x786077E6 of `DATAS/SHARED.DPC`, its
    bitmap 0x9D261105 (1024x512, DXT1, 256 KiB, already masked on black). `FUEL_POCHOIR_LOAD_ALPHA` (the bare stencil)
    drives an effect of the original that the port does not have.
  - Statistics (0x005011B0): one of seven at random, none twice before all were shown, a new one every 4 s; format
    `%s : %0.1f %s`. Peak speed (741), longest jump (742), time in the air (743), distance in free ride (746), in races
    (747), on road (749), off road (750), in miles or kilometres as the option says.
- When the world arrives behind the open menu, the menu gets new data (`MenuScreens::Update`). What the player has set only in the menu stays: the
  vehicle for a race already chosen and the options of the open page.
- **The new place** is filled while the loading picture is shown (`FillPlace`: all ground and plants around the next camera), in the start and in
  every jump, so that the first picture only draws. Leaving the camp is such a jump as well: the player's camera sees other ground than the
  menu's. Only the first ground update of it is one that must finish (`FillNow`): such an update asks for coarse tiles in place of the finest, so
  repeating it never ends. It gives up when nothing new came for 1.5 s.
  `plantsahead` 1 (off, not measured on the console): in a jump the plants begin as soon as the terrain is there, around the first camera of the
  race (behind the player's place on the grid, `ExpectedEye`) or the middle of the camp, while sectors, vehicles and pages load. `FillPlace` takes them over and makes the few tiles that the
  camera sees beyond that. Log: `PLANTS AHEAD` (tiles, time, wait, tiles made after it), `PLACE` (what filling took), `SECTORS` (objects and textures of the place, card and computing), `JUMPCLOCK` (the jump as a whole).
- A choice made while loading becomes a jump only after the thread of the start has ended (`StartScreen::Run` refuses a second one and logs
  `FAIL`); the loading picture then stays without a black screen in between.

## How the original does it (FUEL.exe)

| Address | What |
|---|---|
| 0x0046E650 | the modes camp, free ride, career race, challenge race and their entries |
| 0x0046F080, 0x0046F330, 0x004701A0 | tab icons: size and dark backing of the selected one; no backing on sub-pages |
| 0x0046F4D0 | menu at the lower left: entries stack up from the bottom at the places of `TemplateLeftMenu` |
| 0x0046C020, 0x0046B970, 0x0046BC60 | difficulty page. A row shows its stars when it has been won already (grey) or lies at or above the chosen difficulty: the stars follow the selection. Opens on the next better medal, without a medal on ROOKIE. The selection stops at both ends |
| 0x00473EA0 | strip of vehicles, liveries, paints: focused picture 1.3 times as large, texts 1.2 times (0x0049CC0B) |
| 0x00480560, 0x00480EE0, 0x004FE2D0 | race type and vehicle type of the information box |
| 0x004C0260 | a challenge becomes known within 5 km of its start, in its zone with the camp visited |
| 0x004D0DF0, 0x004D1020, 0x004D1110 | preview of the vehicle: place, start, loading |
| 0x004D04D0, 0x004D0720, 0x004D0AD0 | preview of the driver |
| 0x0068FFD0, 0x004CFEC0, 0x00678610 | light of the preview: 11:00, 0.3 of the normal light, then `PP 64` and `PP 65`. The garage is a world of its own; its light keeps the white base colours of the constructor, not the colours of the free ride |
| 0x0040FB70 | how things glide to their place: 1 - 1.1^(-30.303 dt) of the way per step |

Garage preview: size and turning centre come from the object `<VEHICLE>_DYN` (bounding sphere, mean of the wheel spheres), not from
the model. Distance = radius / `PP 67`. One turn takes 2 pi seconds. The preview is drawn on the finished picture, so exposure and
tint of the game do not touch it (`SetOverlayScene`). With directbb=1 that picture still holds the depth of the world, so the
preview takes the nearest part of the depth range (`kMenuStageDepthShare`); the game's camera is set again after it.

Open: which cube it reflects. The port uses the fixed one of `SHARED.DPC`. In the code the renderer would draw a cube of the
world first (0x00757C20, on black), unless the world's flag at +0xC says otherwise (0x00752530); where the garage sets that flag was not found.
All five PC pictures show a blue sky with clouds on the bonnet of the Psychotic Fox during a yellow sunset, which fits the fixed cube only.

The picture behind the menus is the game's own view: the camera of the camp (`CAMERA_HUB` to `TARGET_HUB`), or the driving camera in a
pause, tinted, darkened at the edges and slightly blurred from the middle (0.005).

**The blur towards the edges in Performance and Quality (`menublur`, 2026-12-29).** The original reads the picture eight times on the
way to the middle, at most 27 pixels in the lower corners. The pass that tints the picture behind a menu (`menutint`) has that picture as a
texture already, so it can do the blur too, without another copy or pass (`kHdrMenuGradeBlur`, `menu_blur.h`). Four reads instead of eight,
each between two of the original's with the weight of both, and only in the tiles round the middle, 61 % of the screen; in the
rest the way is at most 4 pixels and one read stays. By estimate 1 ms of the graphics chip, only while a menu, the results page or a
pop-up is open; nothing while driving. On in both: the console showed no measurable time
(29 December, pause menu and results page, 30 pictures a second with and without). With the night shift of every pixel (`nightshift`) the picture stays sharp. Original has the original's pass.

A pause has no camera of its own in the original: the mode switch of `CameraMove_G::Update` knows the count, the finish,
a crash and the map, and the menu shows the driving camera where it stopped (the PC captures `freeride_hud` and
`pause_menu`, six seconds apart, have the same framing). The other angles in PC captures of single pages are views the
player had turned the camera to before pausing.

The tint of a menu moves each pixel 0.7 of the way to its own luminance times (2.0, 0.8, 0.0). The passes of Original do that
in the tone curve. `directbb=1` grades the finished picture with a blend, which can only multiply each channel, and that turned
orange red. In Performance and Quality (tunable `menutint`) the scene therefore ends once behind a menu, the picture goes into the spare
display buffer and is drawn back through the original's formula. A framebuffer read is no way there: `SceShaccCg` has
the words `__nativecolor` and `FRAGCOLOR` in its file, but refused them in every place and order tried (2026-12-28).

The world behind a menu stands (tunable `menustill`, 1; 0: drawn in every picture, as before; `menu_still.h`). The port's
own: the game is paused there anyway, and drawing the world under a 3D vehicle or driver gave only 20 pictures a second on
the console. It applies to every page of a pause, in a free ride and in a race, and in a camp only to the pages that show
a vehicle or the driver (the world behind the camp's other pages keeps moving). Race results and tutorial pop-ups over
the game are not touched, nor is anything under a loading or fade picture.

- The world is drawn a last time into the full size surfaces of `autores`, which are idle under a menu, and then that
  surface is enlarged 1:1 in every picture. No copy is made and Performance and Quality need no new memory (2 MB colour,
  2.1 MB depth; with water in view the second colour block of 2 MB is taken too, as a splash does under `autores`).
- It is kept before grade, tint and horizon glow, which are laid over it in every picture by the same passes as before:
  nothing jumps when it freezes or goes on. Wind, water and clouds go on from where they stopped.
- It is taken again, after some live pictures, when the view, the place, the vehicle, its livery or paint, the driver, the
  weather, the time of day or an option that shows in the world changes under the menu. It waits for the ground and the
  plants to be there, 90 pictures at most.
- Not queued while it stands (in the emulator, standing in a free ride: 158 world draws of 84 k triangles, and the items
  queued for a picture fall from 320 to 142 with the garage shown; CPU time to queue it 3.2 to 1.5 ms). On the console
  the garage in free ride went from 23.6 to 30.4 pictures a second (build `4d21495`).
- A scripted run draws its world in every picture unless `perf.cfg` or the line of its list sets `menustill`.

The rpm dial has four faces (page `compteur`, `COMPTEUR02`..`05`: ending at 5, 7, 8 and 9 with the red zone painted on),
chosen by the engine's maximum (<= 5000, <= 7000, <= 8000, above; `0x004B0BC0`). The needle sweeps from -100 to +80
degrees up to that maximum (`0x004B1260`).

The clock stands while a menu is open, in the camp as in the pause; a camp shows 20:00, as in the original ([LIGHTING.md](LIGHTING.md), "The clock"). A change of the weather still blends over.

The controls page shows a PS Vita in place of the page's pad and lines: the port's own drawing (`DrawMenuVita`, one
480 x 276 texture made when the page is first drawn, the pad symbols over its four buttons; `BuildPadFace`). The lines
and where the labels end are one table (`kMenuVitaLines`). The labels are the original's texts; the d-pad steers and leans
("Steer/Lean", as the stick), and carries the action a player has put on its up or down; with both given away only the
first word stays. `tools/menu_preview.sh ...
show=4,7,0 lang=tt02` draws the page with another language's texts.
EDIT, DELETE and TRY RACE are dim while no race
exists. In the list of camps the one you are in is drawn like the others; choosing it says so.

## Options

| Address | What |
|---|---|
| 0x004918B0, 0x004924F0 | which page |
| 0x00492670, 0x00492B70, 0x00492F20 | rows of controller settings, display, audio. The rows stop at both ends; left and right take effect at once |
| 0x00492AE0, 0x00492EB0, 0x00492F00 | undo. Back always asks, even when nothing has changed; YES takes everything back, NO stays |
| 0x004957C0, 0x00495880 | volumes from 0 to 16 |
| 0x0077A3B0 | brightness from 0.5 to 2 |
| 0x00404C90, 0x00414DD0 | camera axes |
| 0x00495CA0 | titles, buttons, help |
| 0x00494A40, 0x00494D40 | what has a bonus code, in this order: vehicles, their liveries, those of the driver |
| 0x00493320, 0x00493580, 0x00493730 | keyboard (eight digits at most), comparison, unlocking |
| 0x004934F0, 0x004938D0 | credits: texts 14001 to 14625, only the accept button leaves them |

RACE INFOS shows time, distance and checkpoints, RANKING INFOS the place, GPS MAP the 3D arrows, SPEED METER the dial.

Of the port: the row MUSIC: ORIGINAL / PROCEDURAL / MY MUSIC / ALL
(`GameOptionsState::musicChoice`, bits `0x80` of `ext[12]` and `ext[17]`, `docs/PROCEDURAL_MUSIC.md`) at the end of the audio page (ORIGINAL in a new or
older profile; what was PROCEDURAL MUSIC: ON is PROCEDURAL; without a pack PROCEDURAL is left out and a stored one is shown as ORIGINAL; while MY MUSIC or ALL is chosen two lines under the row name the two folders, the formats and the number of files found in each).
With ALL and at least one file found, the row MY MUSIC VOLUME: 100 to 10 % (`GameOptionsState::mineVolume`, a place in `kMineVolumes`, one byte of the reserve of version 7, after the places seen on the compass; `RowsShown`) is between MUSIC and the two lines,
which move down for it. The two rows of the original stay where the original has them. Bit `0x10` of `ext[12]` is reserved: ignored
when read, written as 0. And the row Graphics: Quality / Performance below the brightness of the display page
(`GameOptionsState::performance`, Quality in a new save; since 29 December, before QUALITY IN RACES: OFF / ON). While it is selected, two lines on a dark band under the last row say what each value
means (`AddQualityHint`). The page is full with its eight rows, so all of them stand one row higher than in the original, whatever is selected. The value lies in bits 5-6 of the
option flags (`ext[12]`): 1 is Quality, 3 Performance. 0 and 2 come from older saves and are Quality too: 0 was the default that nobody had chosen, 2 Original.
A version from before reads 3 as its option off, races in Performance.

The preset is this choice (`tune::PresetOfOption`), in races, free ride and camps alike: Quality is `quality 1`, Performance `quality 0`; the numbers
of a set are only in `tunable.h`. `UsePreset` in `fuel_ingame` sets it once the profile is read, before anything of the world is loaded, and at once when the row changes, in the pause of a race
and of a free ride too: grass, trees and mist come or go from one picture to the next.

**From a race to free ride on the spot** (result page or pause menu): behind a short black screen of its own (`BlackJump::onSpot`) where the light, the vehicle or a film changes with it: 0.3 s out, the change, 0.3 s in,
without loading picture and jump sounds; the music goes on. It waits for ground and plants for 20 pictures at most, what is far may follow. The game stands
until the picture is clear. The log says how long it was black and why (`RACE LEFT: black for ... ms`): 0.3 to 0.7 s on the
console (2026-12-29). It was 3.2 s before the vehicles of the free ride were read ahead (`vehiclesahead`). Where nothing of that changes the game goes on at once.

Every change writes a line `GRAPHICS: ... preset 1 -> 0` to the log. It also reads the shader programs of the other choice at once, behind the menu. A `set quality N` in `perf.cfg` holds everywhere, and the row then changes nothing. Automated
runs and reference views stay at Original (`quality 2`), which is no choice of the menu; a scripted normal start (`start`) does as a player's game. Vibration is only stored,
the PS Vita has no motor. The picture of the pad names what the buttons do ("Changing the buttons" below). The old switches for bloom, camera distance, controls card and
dialog volume have no row in the original and are gone; the camera distance is still on L + Start.

## Changing the buttons

The original's page `PageOptionsControllerConfigChange` ("Custom Config": texts 241 and 242, the pad page's bar 484)
is reached with Square from the picture of the pad. The PC build's code at about 0x4CC650 to 0x4CDB00 makes one row for
every action of its action map (texts from 15700), takes the next key pressed, and refuses one that has an action
already (text 15560). The port does the same with the buttons the Vita has:

- Seven actions of the ride: accelerate (R or Cross), brake (L), handbrake (Square), back to the track (Triangle), GPS
  (Circle), camera view (L + Start, or one button once chosen) and Map (Select).
- They can be put on Cross, Circle, Square, Triangle, L, R, Select and the D-pad's up and down. Start, left and right and
  the sticks are not offered, and the menus do not look at the table, so no choice can keep a player inside a menu.
- Start cancels while the page waits for a button. "Default controls" at the end of the list restores the table above.
- The D-pad's up and down lean the rider as the left stick does, as long as no action has them.
- The choice is kept in `ux0:/data/fuel/saves/controls.cfg`, not in the profile. A damaged or incomplete file means the
  defaults. A file from before Map could be chosen still loads: Select goes to the map (and leaves the old default's
  "back to the track"), or, where the player had given Select to an action, Map has no button until one is chosen.
- The original's other actions (boost, the map's and the menus' own) are not in the port, so its three lists
  (General, Map, Menu) are one here.

## Camp pop-ups

- Choosing another camp in the camp list asks "Are you sure you want to go there?" (text 911; 0x0047E460: the camp one is
  in says 910 instead). The map's camps travel at once, as before (0x00482B60).
- Driving into a camp opens it, as in the camp list: the screen turns black, the vehicle stands at the camp's arrival
  spot and the camp menu is there. There is no button and no speed to it. The area is the camp's `HUB_BOUNDARIES` ring (one
  `Spline_Z` of 4 segments for all 19, about 27 m across, 34 m from the arrival spot) inside the camp's 40 m trigger box
  (0x00577BF0, then 0x00481B60 with the ring as a polygon). It opens once: again only after driving out. Arriving, leaving
  the camp and every other move never open one. Not during a race.
- The camp of a zone that is still closed takes you to its spot all the same and shows "To enter this zone, you need to
  collect more stars!" (text 4000; 0x00481D70). The box stands alone over the ride (`ShowAlone`): the game stands still
  and the HUD is off, with no camp menu, camp name, bottom bar or help line under it. OK, Circle or START closes it and
  the free ride goes on at the spot.
  As read in the original: state 199 (0x0047DA10) pauses the game (`Pause`, 0x004C8CE0), turns the HUD off, takes away
  the tab header and draws the box page with one Continue entry (0x0047FC40, 0x004CE460). The confirm button or the entry
  closes it (0x004CE400), the pause button too if more than one tab is open (0x0046EC70); closing is the "leave the camp"
  move (0x0047F060, command `TLP` to the camp's `END1` spot). The port moves to the spot before the box, as before. Not
  settled from the code: whether the original darkens the picture behind it; the port darkens it as under its other
  pop-ups.
- It is the one question or notice that comes up out of the ride, apart from the hints (already alone). All others are
  asked from a menu page and stay over it; what the original draws under those is not settled.
- The first time the camp of an open zone is reached, driven into or chosen in the list, the film of the zone plays
  (0x00481E40, `ArrivalFilm`); then the camp is there at 8:00. Without the film files it is there at once.
- Text 403 ("This vehicle is not available yet.") is in the pop-up script but the game never shows it: its name is not in
  `FUEL.exe`, the garage (0x0047C1E0) knows only buy, too expensive and Damocles, and locked vehicles are not listed.

## Trophies

`GameTsc/Story/Trophy.tsc` holds 45 (names in texts 1701 to 1745, what each asks in 1754 to 1798). The game has no page
for them: the consoles showed them in their own menus. The port adds PROFILE > TROPHIES, laid out like the collection:
the name, under it what it asks, in orange once won; `Hide` in the script shows "??????" until then. A won one is announced
by a line in the ride, and a profile that had earned many before they were counted gets one line for all. They are kept in
the profile's field of save version 3, so the save format is unchanged.

Counted: stars, challenges, gold in one race, a race created, vehicles and one of each type, liveries, rider gear (as the
profile pages count them), vista points, fuel drums, free-ride distance, jump, fall, tricks, heliport flights, a zone
opened, a ride from camp to camp without a teleport on the way, and a career race won without a wreck or without the 3D
GPS. The three online ones (ids 42 to 44) are listed as "Online only" and never won. The platinum trophy of the consoles
(text 1700) is not in the script and not listed.

Fuel: the three trophies ask for 1, 100 and 500 oil drums (texts 1782 to 1784). The count is the profile's drums taken,
a group counting as four as in the original (0x0051D600); taken drums come back, so 500 can be reached.

Vehicles, liveries and gear are counted the way the profile pages count them, which gathers the data of the whole menu.
That is done only where the data is gathered anyway (the pause menu, a camp, a purchase, a bonus code) and behind the black
of a jump after a won race, never in the picture of the ride or of the finish. Such a trophy can therefore be told a little
later: a livery or a Maverick found in free ride counts when a menu is opened next.

A description longer than its bar is pressed together to fit.

Differences: the original's own tests are in code that was not traced; where the text leaves a doubt the port reads it
simply (a camp counts within 60 m, a fall from the highest point in the air to the landing).

## Languages

`trtext/tt01.pc` is American English, `tt10.pc` British, `tt02` French, `tt03` Spanish, `tt04` German, `tt05` Italian. The
PC's installer chose one; the port takes the console's language, else English, and Options has the entry "Language"
(shown when two files or more are there) that goes through automatic and every file that was copied. The change counts at
once. The choice is kept in `ux0:/data/fuel/saves/language.cfg`. Automated runs and reference views read `tt01.pc`.

The lines of the ride are drawn with the font of the game, which has the accented letters: the texts keep them as
Latin-1. A few letters are missing in the menus' big font (Italian i and o with grave, the degree sign, some accented
capitals). Such a letter is the bare one with the accent cut from a letter of the same font that has it, as a second
picture on top; no new shader and nothing to prepare for each frame.

The words the port added ("Trophies", "Trophy won", "Auto", "Save Race", the finds of the ride, the d-pad on the
controls page) are in English, French, Spanish, German and Italian (`src/port_words.cpp`), after the file that is read.

A button that has no action loses its line on the picture of the console. At the lower left of the picture stands the one thing done with two buttons, "L + START: Change camera"
(1.0.1, `ITEM_ID_PORT_PAIR`), with a line from each that meet under the screen (`kMenuVitaPairBit`). "Change camera" is the port's own word, here and in the list of the
buttons; the original says "Change view" (text 1257). Label and lines go when the camera view has a button of its own, which is then named at that button.

## The port's own entries

L is the brake, so what used to be on L and a second button is in the menus (L + Start, the camera view, stays):

| Was | Now |
|---|---|
| L + D-pad | Options > WEATHER: the rows Weather (the seven sets of `WeatherPreset`) and Daytime (steps of 1 h 30). A chosen weather brings its hour, as before. Takes effect at once; Back takes it back. Not kept in the profile's options |
| L + Circle | pause menu of the free ride: CREATE RACE, then SAVE RACE (CANCEL RACE with fewer than two checkpoints). Cross drops a checkpoint and Triangle takes it back, also while braking. Not in a camp's menu or in a race |
| L + R | the garage (Garage > VEHICLE), as in the original. It offers owned vehicles only and what can be bought, not every vehicle like the shortcut did |

The Damocles (`MESH_ID_BONUS_ROAD_3`) is for one challenge only, "TTCsaltlake" of The White Flats (0x00479130). Chosen anywhere else the garage
refuses it with text 5981; before that challenge it is taken for the race and not stored as the player's vehicle. The port also never puts
the player into it by itself for another race, and a save that has it as the current vehicle starts in another owned one.

The WEATHER page is made from `PageOptionsControllerSettings` (its first two rows), the two list entries are copies of their neighbours, and the left
lists got a sixth place above the original's five. Texts 1014 and 826, 816, the names of the weather 1004-1006, 1009 and 1022; "Golden Hour",
"Night", "Save Race" and "Cancel Race" are the port's own, in English like the rest of its own rows.

## Rules taken from the original

- A new profile owns the vehicles with the rule ALWAYS: Sludgeray and Psychotic Fox.
- A vehicle is listed when its zone is open, or it is ALWAYS, or it is owned; black until owned.
- Livery and paint belong to each vehicle, not to the player.
- Pictures of the liveries: each of the 75 vehicles has a `MaterialObj_Z` with the name of its game object (0x0067A7F0) and in it
  `LIVERY_<number>_LOD<1..3>` (0x006A2A00), 9 liveries, 12 on the two vehicles that have a fourth set for a code. The links stand in the
  order of the CRCs of these names (bisection, 0x007B79B0). Up to 27 December 2026 the port went by the numbers in the names of the
  picture files, which do not fit in 16 vehicles: 15 had wrong pictures, `SUV_OFF_5` and `MUSCLE_OFF_2` were plain white.
- A camp opens with the number of stars in the sixth value of `SetHubTargetInfos`.
- Driver liveries come from winning the race that names them.
- Medals: 0 legend, 1 expert, 2 rookie.
- A bonus code gives a vehicle for nothing, or a livery. The Warrior has three liveries marked `CHEAT NONE`; no code that unlocks them was found, they stay closed.

## Own choices

- A held direction repeats after 0.4 s, then every 0.12 s.
- Another vehicle in the strip is loaded when the selection has rested for 0.3 s: each one is 3 to 4 MB.
- Choosing a camp starts that camp and opens its menu.
- Buttons: the pad symbols of the game's own font, with the PS Vita's names.
- No QUIT GAME: a game on the PS Vita is closed with the PS button (decided 2026-12-25). Every choice is saved at once instead ("Profile").
- The button LIVE at the upper right (page `PageTopLive`) is left out: it led to Xbox LIVE, which the port does not have (decided 2026-12-25).

## Cost

Emulator, not the console. Script and texts: 230 KB for the whole run. Per screen: textures 518-868 KB, 12-29 materials, 48-324 quads, 5-9 ms
to load. Per frame: 5-23 us for the flow, 39-205 us to build, 89-584 us to draw. Preview: 8-42 draws; a vehicle that is not the player's needs about 4 MB of
heap and 80-100 ms once. Everything of a screen is freed when it is left.

## How to check

- `tests/menu_test.cpp`: reader, data, flow, preview camera, with made-up data.
- `tools/menu_preview.sh`: draws a page on the Mac.
- `tools/run_refviews.sh -p LIST OUT`, lines of the list:
  - `screen <name> <mode> <tab> <view> <selection> [popup]` opens one page (numbers of `MenuMode`, `MenuTab`, `MenuView`, `MenuPopup`), logs its cost.
  - `profile <fuel> <stars>` for the following pages.
  - `play`: the rest of the list plays the game from the title on: `press <button>`, `wait <frames>`, `gas <frames>`, `stick <x> <y> [frames]`, `snap <name>`
    (`samples/fuel_ingame/pad_script.h`). Every step logs where the game is.
  - `start` as the first line: the same from a normal start on, while the game loads (`world` waits for it). `start saved`: from
    `refview_profile.sav` instead of a new game. `start tutorials`: with the pop-ups. `start views`: a normal start, then the usual commands of a list.
    A `start` list removes its own `refview_profile.sav` when it ends (the player's `profile.sav` is never touched), so only `.bak` is
    left there; `start saved` then loads that one. A missing `refview_profile.sav` after a run is therefore no fault.
    The emulator loads the world in 8 s, the console takes much longer: `set startslow <seconds>` makes the start wait after `garage_ready`,
    so that a list can go through the menu before the world is there.
- `tools/check_fuel_ingame.py`: garage picture of the automated run; every page and pop-up is drawn once and no material may be missing.
- PC pictures: `~/Projects/vita3k/runs/pc-reference/menus/`.

## Films

What the original does (FUEL.exe) and the port with it (`include/fuelgx/film_rules.h`, `src/film_player.cpp`, `PlayFilm` in
`samples/fuel_ingame/main.cpp`):

| Film | When | In the port |
|---|---|---|
| `Intro`, 22 s | once the legal text closes, before the title (0x0058F9D0) | before the title and before anything is loaded |
| one per zone, 7 to 47 s | on arrival, after the loading and before the camp menu, when the camp has not been visited (0x00481E40); afterwards it counts as visited and three challenges are revealed. The name is that of the camp with `_` for spaces | the same, on the black end of a jump. It can wait, see "Owed films" below |
| `VIDGMPL`, 64 s | 17 s without input at the title (0x0058A920), again and again | not played: the title only stands while the menu loads |

- **Skipping** (0x0073AA90): any button from 0.25 s on is remembered and acted on after 1.5 s. The picture fades to black within a second, the sound
  goes on until then. A film that ends by itself does not fade.
- **Sound:** the music stops at once and starts anew afterwards. Loudness: the music option. Only `VIDGMPL` has a track per language
  (English, French, Spanish, German, Italian; `LangDef.tsc`); the port decodes the one of the language.
- **Owed films** (`OwedFilms`, one rule for all zones): from the first visit of its camp on a zone owes its film, and it plays on the next arrival in
  that zone, in the free ride or at the camp, on the black end of the jump, never before a race. Mostly that is the first visit itself. If there is
  no memory for it, or its file is there but does not open (`FilmStart::NotNow`), it stays owed until the next arrival, one try each time;
  several zones can owe one at once. Shown, skipped, or no whole film there: settled. Driving over the border of a zone is no arrival.
  An owed film that would have no sound because there is no memory, thread or port for it waits for the next arrival too; the intro plays without.
  Test: `set filmfail <n>`, so many films after the intro find no memory; `filmmute <n>`, no thread for their sound.
- **The first zone in a new game** (decided 2026-12-29): the menu opens as fast as with a save, so its film cannot come before it, and while the world
  loads it would stutter. So it is owed as well and plays on the way from the camp into the free ride, to the heliport or back to the camp. A
  race chosen first starts without it; it then comes on the black screen between the race and the free ride or the camp.
- **A race in a zone whose camp was never visited** (a challenge learned from a truck) marks the camp as visited, so the zone owes its film from
  then on, and it comes on the way from the race into the free ride (`OweZoneFilm` in `ActivatePlayableEvent`).
- **Owed films and the save:** the visited mark of a camp also opens CAREER and CHALLENGES in the pause menu of its zone, and the marks of career
  races, liveries, vista points and new challenges on the compass. A zone saved as not visited would miss these after a restart until the player came
  to its camp. So the mark is left out only for the zone the next game begins in (`VisitedToSave`): that game visits the camp before its menu opens, and
  shows the film on the first arrival. Any other zone is saved as visited, and its film is owed only until the game is closed. Open camps, the map,
  heliports, statistics and trophies do not look at the mark. All saves in the game go through `WriteProfile`.
- **"Seen"** is the visited mark of the camp, which was saved already. Whoever has visited a camp in an older save does not see its film.
- **Not used:** `Intro_PS3.bik`.
- **Files:** the game's own `VIDEOS/720P/<name>.bik`, straight from the copied game. A missing or broken one, or a program built without FFmpeg
  (`tools/build_ffmpeg_vita.sh`), costs a line in the log, and the game goes on.
- **Playing one** (`src/bink_pipeline.cpp`, `src/film_player.cpp`): 1280x720, 30 pictures a second, one key picture at the start, so
  every picture has to be decoded, and jumping ahead is not possible. A picture needs the one before it only 15 lines around each block; so three
  threads decode three pictures at once, each a few rows behind the one before (`tools/ffmpeg-bink-rows.patch`, which also does the block transforms
  with NEON). A reader decodes the sound as soon as it is read and keeps up to 2.7 s of sound and 64 pictures' data ahead. The sound is
  the clock and never waits for a picture. Late pictures are left out; if the decoder is more than 1.5 s behind the sound, the film ends, and no other plays
  until the game is started again (`film_clock.h`). After a suspend the file is opened again where it was. Memory: 1.35 MiB of main memory a picture, seven or as many as there
  is room for, at least five; 0.5 MiB for the stacks of its five threads, 3 MiB of graphics memory, up to 6 MiB of the heap for packets. The threads and the sound port
  come first, the pictures take what is left and leave 1 MiB free when five fit beside it. Before, the pictures came first: with 7 MiB free after a race the console had
  no stack left for the sound thread (a silent film) or for a decoder thread (no film). A missing thread or port writes a `FAIL film` line with its error code.
  `set filmroom <KiB>` leaves the films after the intro only so much main memory. `tools/check_bink.sh` compares every picture with the ffmpeg of the computer: all
  22 films of the reference install are the same bit by bit, and three threads take 2.4 times less than one there.
  Of FFmpeg's audio transforms only those in float with up to 4096 samples are built, the longest Bink has; the tables of the others took 16.8 MB of
  the program's memory all the time, and the first race ran out of it. Should a film ask for a longer one, it plays without sound and the log says so.
  On the console a picture takes 12 to 20 ms with three threads and 16 to 27 with two, of the 33 there are ([CONSOLE_TESTING](CONSOLE_TESTING.md),
  "Films"). It stays at three: nothing else is loaded during a film, and the sound was never late.
- **In `perf.cfg`:** `films` 0 none, 1 in a player's game (default; the automated checks and scripted starts never wait for one), 2 in scripted starts
  too, 3 as 2 and every film in a row after the intro. `filmpress` 2500 presses a button 2.5 s into each film of a script. `filmspeed` 200 measures at the start how fast 200 pictures of three
  films decode.

## Race display

Checkpoints or distance and time at the top left, the ranking list at the top right. Both are pages of
`InterfacesInfosPacked.tsc`; the port draws them through the menu interpreter (`race_display.cpp`).

- **Box** (`MissionInfo*Race`, filled by 0x004B4640, jump table 0x004B4BC0 by scenario): 1 and 7 distance and time,
  2 checkpoints and time, 3 checkpoints and opponents, 4 distance and time limit, 5 checkpoints and time limit, 6 and 8
  laps and time, 11 distance, 13 objective and time limit. Formats: texts 1305, 1313, 1315 (km), 1319 (mi, when the
  speed option says mph). The time limit is drawn in the item's second colour (red) under 5 s (0x004B4E00).
- **Ranking** (`classement`, 0x004B95B0): row 1 the leader, then the one in front of the player, the player (orange) and
  the one behind. The player's row shows what is still to go (0x005C21A0, along the course), the others how far they
  are from the player, "-" in front and "+" behind. Names run through their box as on the PC.
- **Place**: the items are anchored to the edges of the screen (vertical anchor 3, 0x0049C0A0).
- **Names**: the opponents draw theirs from texts 1500 to 1573 (0x00620C20); the player's row has the console's user
  name where the PC has the profile name.
- **Cost**: quads are kept and built again only for items whose text changed (the time: every frame) and for the names.
  The pages and their five small textures are loaded once.
- Not checked against the code: the two numbers under "OPPONENTS" of a knock-out race (taken as opponents still in
  the race over opponents at the start).

Cost: every item's quads are kept and built again only when its text or state changes; texts are set every second
picture, the scrolling names are only shifted and cut to their box, distances and ranking are measured four times a
second, and each texture is one draw.

The compass strip and the 3D arrows: Circle hides and shows both, as on the original's pad ("Hide/Show 3D GPS",
TT 1246, `PageOptionsControllerConfigPS3.tsc`; W on the keyboard). The original has one byte for the button and the "GPS"
row of Options > Display; the port keeps two settings (that row and a "Hide/Show 3D GPS" row), and Circle sets both.
With "GPS: No" free ride keeps the compass and a race does not (`docs/INTERFACE.md`, "GPS route"). A button that left a menu does nothing in the ride until it was let go
(`DrivePad`).

## Race start

A race started from the menu counts down (state 4 of 0x00633190): 3 s, "3", "2", "1" for one second each, then "GO!" (text 5907)
while the first two seconds run (0x004B4180, 0x004B3DA0), with sounds 247 and 248. Only the tutorial races have neither (byte +0x20A
of the race). The vehicle is held, the race display appears with "GO!". The letters are those of the heading font; their height
(capitals 75 px of 720), place and shadow (8 px) are read off the PC picture, not from the code.

**The flight before it** (race state 3, 0x006328C0; 0x00632C10 starts it). After at least 1 s in state 2, while the race loads,
the original plays `RTC/TELEPORT_HELICO.DPC` at the player's place on the grid, turned to its heading: 16.67 s, five shots
(cuts at 0, 3, 5.67, 8.33 and 12.33 s), the last one coming down to 6.6 m behind and 2.8 m above the place. Its angles are
horizontal ones of a 4:3 picture; `EvaluateRtcCamera` makes vertical ones of them, once (0x006663C0: 0.75 tan(angle/2)). Until
2026-12-27 the port did it twice (50.8 instead of 64.7 degrees), here and in the flight to a heliport: the sun was out of the picture. The race display is off. The race's own RTC names play no part offline (the object at +0x288
of the race manager and the 25 s limit belong to the online start). The port does the same for races the player starts from a
menu (`RtcCutsceneKind::RaceStart`); Cross or Start skips it. Automated runs and play lists have none. A test list shows it with
`flight <name> [s]` after `gate <race> 0`, and the heliport's after `gate 0 0`.

**Sound** (`src/race_flight_sound.cpp`). The file has two sounds of its own, and its events say when: `9435370f` (18 s,
44.1 kHz stereo) from the start, `f1b3892b` (1.1 s, mono) at 12.27 s, and the long one is stopped at 16.67 s. Both are
read by the sound bank in pieces from their place in the file (it has no stream index) and packed to ADPCM: 0.9 MiB while
the flight is held, gone with it, also when it is skipped. The loop the port plays for the helicopter of a helicopter race
(`1144ea5d`, 0x005153A0) belongs to the object of that race, not to the flight.

**Helicopter, ropes and vehicle** (`src/race_flight.cpp`). The same file has a tandem-rotor transport helicopter (8716
vertices, two rotor discs, textures) and animates two nodes: the helicopter (`db92cd3d`, three times its model, 38 m up,
hovering at 23 m, leaving after 12.3 s) and the player's vehicle (`6565e0c9`), which hangs under it from 31 m and is down
on its place by 13.2 s. The animation keys may start shortly before 0: key times are signed. The meshes are loaded for the
flight only (0.76 MiB of heap while they are; the heap's high-water mark does not move). The flight to a heliport, chosen
on the map, is the same one at the heliport, turned to the vehicle's heading.

**Dust under the helicopter.** A node of the file (`49ec0e5f`, 11.9 m behind the player's place) gets
message 0x20 at 0 s and message 0x21 at 15 s, both with the name of an effect of `USA1.DPC` (`4ee0b306`, Particles_Z `0d09da6c`: 64
puffs a second, 18 m/s along the ground at first): start and stop. The node is three times its size, but only its place and direction count
(0x00677C20, as for falling scenery): the ring of dust is 16 m wide to each side, as on the PC. `EvaluateFlightEffect` reads that from the file. The effect is made at
the start like the smokes of damaged vehicles, so nothing is loaded for it. When it stops or the flight is skipped, what is in the air
drifts off. In Performance the usual limits for particles hold.

The ropes are four strips of the helicopter's own skin (material `9a565ffe`): the upper ends on the hull, each lower end on
a bone chain of its own. As the model has them they are 5.4 m long, enough for the 7 m the vehicle hangs at first. From
6 s to 11 s the file winches it down to 19 m: the node `88427c88` goes with the vehicle while it hangs and back up after it
is let go. No longer rope was found in the file (meshes, nodes, clip), and no line of `FUEL.exe` that names these nodes.
**The port's own:** it moves the lower ends of the four strips to the upper corners of the vehicle under that node, so
they are as long as the winch needs and draw back up with it. Geometry, material and draw call are the file's.

The rotors turn as the file's `Animation_Z` (`ba33ccc9`) says: evenly, 436.332 rad in 16.667 s (250 turns a minute), one
against the other, about axles 1.707 m before and 1.787 m behind the model's origin. `race_rtc_test` compares the port's
numbers with the clip. The light beams under the hull (mesh `8ddc3228`, additive) are for
the night: the file's message 0x10F hides them when the share of the day is 0.8 or more (0x00538A30), from 6:18 to 17:42.

**The swing.** The original copies place and rotation of the node to the vehicle in every picture (0x005148A0), so it swings as the file says: up to 5
degrees about the upright axis, 2 to the side, 0.8 m sideways. Over the last metre the port turns it into the slope it stands on. The ropes hang still
while they hold it; after that the clip's bones let them swing, by up to 0.33 m at the lower end. Until the winch has drawn them in, the
port's longer ropes take a growing share of that.

Not as in the original:
- How the PC picture looks while the vehicle is winched down is not known: there is no capture of it.

**The camera of 3, 2, 1** (`src/race_count_camera.cpp`; camera mode 8 of 0x00402930, code 0x0040AE0C..0x0040B3A1). One
shot per number, around the player's vehicle (`A` its forward axis, `L` its left side, `U` world up; `t` = seconds into
the number, metres):

| number | eye | angle (4:3) |
|---|---|---|
| 3 | 50 A - (5 - 3t) L + U | 30 |
| 2 | -10 A - (5 - 3t) L + 3.5 U | 40 |
| 1 | 5 A + (5 - 3t) L + 0.5 U | 50 |

All look at 2 A + 0.5 U, rolled by 0.3 rad (the horizon rises to the right), the eye at least 0.5 m above the ground.
In the last 0.2 s of 3 and of 2 the camera swings into the next shot (eased, position and angle). The radial blur has the
length 0.05, up to 0.15 in the middle of a swing. At "GO!" the player's view is back at once. The port shows it for races
the player starts; play lists count under the player's view. The blur is the pass of the speed blur, so presets without
it (tunable `radialblur`, Performance) show the shots sharp. The list command `count <name> [s]` captures them.

The eye of "3" stands 50 m out along the vehicle's axis, so a tilt of 0.01 rad moves it by half a metre. The game stands
still during the flight over the start, and a bike that had not yet sunk into its springs lifted the eye to 2.2 m.
`SettleOnGrid` runs 30 steps with the brake held before the count; the eye is then about 1 m up, as in `race_count3`.

Not as in the original: in the PC pictures of "3" and "1" the hill behind the start is not drawn and the sky shows instead.
The trees on it are missing too, and in "1" a far mountain shows where it should stand. Probably its tiles were not made yet: the original
makes them in background jobs (0x007F9070), and these shots are the first that look back. Not proven; the port waits for the ground and keeps the hill.
Shots "2" and "1" agree with `race_count2/1` otherwise.

The world along the path: every shot stays within 40 m of the grid. Terrain follows the vehicle, ground tiles and plants
follow the drawing camera, and the black screen of the jump stays until the first frame lacks none.

## Map

### How the original does it (FUEL.exe)

- `InGamePausePageMap_G.cpp` (0x00482000..0x00485000): input 0x004827B0, accept 0x00482B60, button help 0x00483270,
  zoom target 0x00482E50 / 0x00482EB0 / 0x004838D0.
- `MapHUD.cpp`: draw 0x004A1770, zoom input 0x004AC3D0, icon sizes 0x004ACB40 (`ITEM_ID_MAP_ELEMENT_SIZE1..4` of the
  page `Map_Cache`, the second times 1.2), world to screen 0x004696D0. Icon materials: table at 0x00A05570. The camps
  are drawn with `MAP_EVENT_ICON`, the cursor with `MAP_TARGET_ICON`.
- `MapHUD_ClipMapSystem.cpp` 0x004AE7D0: the picture of the map is made of materials `CLIPMAPS_<n>` in
  `DATAS/SHARED.DPC`, 512x512 DXT5. Five levels of 1, 4, 16, 64 and 256 tiles from 378, 379, 383, 399, 463, row major, north
  (-Z) at the top, covering -70000..70000 m.
- `Param/pp001.tsc`: PP 320 = 140000 (overview, metres from top to bottom of the frame), PP 321..339 = the same for the
  19 zones, PP 340 = 1500 (closest).
- Pages: `Map_Cache` (frame), `Map` (zone name, picture `INT_PICTURE_EVENT_<zone+1>`, arrows), `Map_MetaInfos` (counts),
  `Map_locked_hub`, `Map_unlocked_hub` (text of the zone, when zoomed), `Map_selection_career / challenge / livery /
  vista / heliport`. Button help: `TT_METAMAP_*` at the overview, `TT_MAP_<thing>_(NO_)TARGET` on a thing.
- Accept (element type byte +0x1C): camp: `TeleportToHub` unless one is in it; heliport: helicopter flight
  (`TELEPORT_HELICO`); race, challenge and the like: GPS target (0x004CAA90), not within 50 m of the player. The second
  button sets the GPS target at the cursor.
- In a race the page shows the player and the objectives only (pop-up "Use your map!").

### In the port

Controls: D-pad left / right: zone. D-pad up / down or right stick: zoom. Left stick: cursor. Cross: what the help bar
says. Square: GPS target set / removed. No touch.

Memory: at most 12 tiles at a time (3.1 MB at the most, 64 KB at the overview) plus about 0.1 MB of icons and the zone's
picture, loaded when the tab opens and freed when it is left. While moving, one tile a frame; the coarser one stays under
it until then.

Zones and what stands in them:

- **Borders**: the regions of `GenWorld_Z` in `USA1.DPC` (19 polygons given as loose edges, each with a hub's name), set
  when the menu opens (`MapSetZoneOutline`). The outlines measured off `map_top.png` (`menu_map.cpp`) remain for a world
  without them and for the host tests.
- Closed zones are darkened by 0.45, open ones not at all (in `map_locked_zone` the open zone is as bright unselected as
  selected). The original has no fog of war, on neither map (2026-12-27). The code of one is in the exe
  (`MapHUD_FogOfWar.cpp`): a tree of squares over +-70 km, 547 m at the finest drawn, painted grey (.16). It was never meant to open by driving either:
  a race start (0x0062C1E0) opens a circle round start, finish and gates (half the diagonal of their box + 1000 m), the
  end of the race closes all (0x0054BEE0), and nothing of it is saved (`SaveFogOfWar` only answers true). But the function that creates the tree
  (0x004AEC40) and the one that draws it (0x004AEE50) are called from nowhere: no call, jump or pointer in the whole
  exe. The tree's pointer (HUD + 0x198C) stays null, and every other fog function stops at it. No script of the
  game names the commands, and the small map of the PC pictures (first camp) shows no grey. The port draws it the same.
- Vista points and liveries show once found, and in grey (`MAP_..._DISABLE_ICON`) once spotted or revealed by a caught truck.
- A race's trucks and Maverick show once that race is won (0x00574CB0) until they are caught, where they drive
  (`Traffic::ZonePlace`: a zone's loop is searched when first asked for, one a frame). Icons `MAP_DOPPLER_VISTAPOINT_ICON`
  (green), `MAP_DOPPLER_LIVERY_ICON` (blue), `MAP_DOPPLER_RACE_ICON` (red, challenges), `MAP_BONUS_CAR_ICON` (Maverick;
  inferred from the names). Below 70 km, as the other points.
- In a race the map shows the player and the gates still to come (`MAP_CHECKPOINT_ICON`, `MAP_FINISH_ICON`), no camps.
  Which of them the original draws is not verified (`race_pause_map` has them all under the player's arrow).
- The frame's rectangle stands with the anchored pictures around it, 36 units below the place in the script; the grey
  around the world in it.

Own choices or assumptions: what shows from which zoom on (below 70 km); speed of cursor and zoom; the player's arrow
blinks outside races, and is not drawn under the large camp
icon (`map_top`, `map_zone`, `map_zoom`); the GPS target is drawn with `MAP_CHECKPOINT_ICON`; every heliport of an open zone can be flown to;
world records are not known ("--:--").

Finds (heliports, vista points, liveries, Doppler trucks, Mavericks) pay no fuel (decided 2026-12-27; before, the port gave
250 to 500). Only fuel drums and races pay. No payment was found in the original either. Searched in `FUEL.exe`: the
writers of profile +0x408 (the cheats at 0x0044E020 and by script, the fuel drum's 100 at 0x00631110 from pickup type 5
of 0x004ED0A0, 0x00631140 without callers) and the discovery functions (0x004ED0A0 type 3, 0x004FCB60), which add none.
Where a race's fuel is paid was not found either, so a payment by the same way cannot be excluded.

## Compass, finds and notices

### What the compass marks

Original: 0x004C0260 fills the compass every picture; `src/compass_marks.cpp` does the same for the port. Everything goes by the
zone the player is in and by 5000 m on the map; outside the zones there is no mark at all.

| Mark | When | Icon | Beam |
|---|---|---|---|
| Career race | of the zone one is in, its camp visited (0x0057A100) | `MAP_CAREER_NONE_ICON`, once won `_BRONZE_`, `_SILVER_`, `_GOLD_` | orange |
| Challenge | of the zone one is in, once known | `MAP_CHALLENGE_NONE_ICON`, once won `_GOLD_` | orange |
| Livery, vista point | spotted and not found, the camp of the zone one is in visited; near a border those of the next zone too | `MAP_LIVERY_ICON`, `MAP_VISTAPOINT_ICON` | blue, green |
| Doppler truck | its race won, not caught, within 1000 m | `MAP_DOPPLER_VISTAPOINT_ICON`, `_LIVERY_`, `_RACE_` | that of what it reveals |
| Maverick | the same | `MAP_BONUS_CAR_ICON` | violet |

- Career races are the list at +0x214 of a zone (0x00579540, marks 0 to 3 by the medal at +0x120), challenges the one at +0x21c
  (0x005799B0, mark 4 won, 5 not).
- Colours of the beams: `Param/pp001.tsc`, PP 2 (races), 5 (liveries), 11 (vista points), 17 (Mavericks), three numbers each.
- Trucks come from 0x005C5690, which lists those within 1000 m; there they exist as vehicles. The original looks one up in the table
  of the zone the player is in by its number there, near a border that is another truck. The port always asks for the truck itself.
- Heliports are on the map only, in the original too.
- The small map shows the same marks as the compass. Whether the original's does was not followed.
- **Spotted** and found are two steps. A livery or vista point is spotted when it comes onto the compass: at most 5000 m away,
  within the width of the strip, and the camp of the zone the player is in visited (+0x248). From then on it is on the map, grey
  until it is found. A challenge becomes known the same way, but only in its own zone, and near is enough: it need not be in front
  (0x004C0150). A caught truck reveals all of its kind in its zone at once (0x005C53B0), without a notice.
- A camp is visited when one goes to it in the menu (0x00481CD0). That also makes the first three challenges of the zone known
  (0x0057A240). Up to 27 December 2026 the port made all within 5 km of the camp known.
- Save: 48 bytes at the front of what version 7 kept free, a bit per vista point (16 bytes) and livery (32). The version stays 7: old
  saves have zeros there and load as before, and an older build of version 7 writes the bytes back as it read them. What was found
  before stays found; what had been found needs no "spotted".
- **Found** (`CompassMarks::AtPlace`, `NearWreck`, `TouchesWreck`): a vista point at less than 4 m on the map, the height does not
  count (0x004ED0A0: squared distance under 16); a livery by touching its wreck, which then disappears, the vehicle drives through it
  (0x0051F6C0, 0x004FCB60). The original takes the contact from its physics; the port compares the outer box of the vehicle with the
  box around the wreck. A heliport counts as found at 4 m too, without a notice as in the original, which only sets a flag there; the voice
  over the radio is the port's. At a vista point a flag starts to wave ([WORLD_OBJECTS.md](WORLD_OBJECTS.md)); up to 27 December 2026 the port
  also rode the camera around with black bars, which the original does not do. Neither a zone nor a visited camp is needed. Up to 27 December 2026 it was 30 m, 28 m and 22 m.
- **The wreck** is the vehicle the livery is for, in one of its liveries and its first paint, smashed (`src/livery_wreck.cpp`, 0x004ED2D0,
  0x004ED6E0, number of the vehicle from 0x005756E0). Ten blows of 1.6 m reach fall around its middle, each as hard as damage 2: eight in a circle
  of 1 m, one 1 m above, one in the middle (`kWreckBlow`). They go through the same function as crashes (0x006A2480), so the dents,
  the scratched paint and the parts that hang or have fallen off are those of [VEHICLE_EFFECTS](VEHICLE_EFFECTS.md). A small car is dented all
  over, a large truck stands above most of it.
- **Which livery it wears.** `AddVehicleLivery` gives each vehicle the numbers 1 (there from the start), 2 and 3 (to be found), 4 by a code
  for two vehicles. In the garage such a number is a set of three liveries, `3 * (number - 1)` onwards (0x0047AA40; the set is found by the
  name `<vehicle>_<number>`, 0x00569DB0). For the wreck the original hands the number itself to the function that wants a livery counted
  from 0 (0x005758EC stores it, 0x004ED72B passes it to 0x006A2C30). So the wreck of number 2 wears `LIVERY_03` and brings `LIVERY_04` to `06`, the one of number 3
  wears `LIVERY_04` and brings `07` to `09`: **what one gets is not what one saw, in the original too.** The port does the same
  (`WreckLivery`); up to 27 December 2026 it was one livery off. Only the picture depends on it: finds, garage, map and counters go by the
  entry in the list, opponents always wear `LIVERY_01` (0x004F07D0), so saves are not touched.
- It stands as things do in the original (0x004FBF10): no heading of its own, at the height of the ground, leaning with it. The normal comes
  from the heights one metre to each side (0x0064E130, `SampleMarkerNormal`), the turn is the shortest one from "up" (0x006443A0,
  `AxesOnGround`). Its contact box is that of the vehicle and leans too. The port puts the tyres on the ground; the original puts the origin
  of the model there, which for a few vehicles is up to 35 cm off.
- One wreck is in memory at a time, the nearest (`ChooseLiveryWreck`; no two are nearer to each other than 454 m). A thread reads it from
  500 m on, the simple model (LOD 3) first; the full one follows at 160 m and is drawn from 40 m on. Only the full one has dents and
  loose parts. Where these lie is worked out in the thread as well. Its textures are made 128 KiB a picture, then the
  meshes in one picture. It is freed at 600 m (the full model at 220 m), when it is found, and in races. The original has all within 1000 m.
- Memory over all 74 vehicles: simple model 0.5 to 1.3 MB, full model 1.7 to 2.8 MB, at most 3.7 MB together; draws: 7 to 22 and 15 to 56.
  Longest step in Vita3K: 1 to 6 ms, once 23 ms.
- Without room (`HeapHasRoom`, or less than the reserve of `gxm_texture.cpp` left in both memories) or without a file, the rusty car
  `CarcasseLivery_DYN00` to `08` (`clone.tsc`) stands there, up to 400 m away, beyond 150 m its body only. The log says so: `[wreck] livery N: no
  simple model (no room), the rusty car stands there`. A second wreck in sight is the rusty car too.
- Cost: every place (about 670) is listed when the world loads. A picture looks at 48 of them for near ones and goes through the
  near ones only; the search for finds compares two distances per place. After a jump all are looked at in one picture, 19 us on the
  Mac. The 1 to 2.5 ms the log shows as the longest of the first 600 pictures is the emulator translating the code when it runs for
  the first time: the same full look repeated in the next five pictures took 17 to 19 us each. The console has no such step.
- **Hunts**: in free ride trucks and Mavericks keep a timetable of 61 km/h (17 m/s, 0x009DC064) and drive faster only to catch up
  with it, 96 km/h at most in the runs below. The slowest vehicle of the game reaches 130 km/h (VPP 619), as does the slower of the two one starts with. In the
  emulator, driven with gas, brake and wheel only (`hunt`), a truck was caught after 22.7 s and a Maverick after 27.4 s, both from
  over 100 m behind. In the 19 hunts of the challenges the cars plan for the mission's time like every other opponent: 108 to 167 km/h on
  average over 5 to 20 km of road. They do not wait for the player. Near the player (100 m behind them, 35 m ahead) 0x00617000 takes 0.6 of
  the player's top speed, of its speed or the planned speed, whichever is the **largest** (0x004101E0). Each challenge prescribes one vehicle, of
  148 to 212 km/h, in "(2178)tarmac curves:4:14km" one of 170 km/h against 167 km/h on average. A point that goes straight at the cars at 160 km/h
  catches all of them in 19 to 127 s in every hunt (`tests/challenge_rules_test.cpp`, contact at 4 m).
  In the original nothing slows them for the player either: only the drivers of the kind "chaser" (2) look at how far behind the player is
  (0x00617380), the hunted ones are kind 3 (0x00620E30). They make no mistakes of their own: no random number is used in the drivers'
  code (0x00616D70 to 0x0061E540). What holds them up is the timetable, the speed table for curves (0x0061DCF0), and near the player the real
  physics with trees and slopes. The timetable ends 3 to 49 s after the time limit in 18 of the 19, so they do not wait at a finish line.
  With the real physics, on the Mac (2026-12-28): a driver that follows the course like the computer's own and turns on a car from 35 m on wins
  3 of the 19 ("(2607)smuggling:3:4km" 66 s, "(2001)road:2:5km" 121 s, "(2108)canyon:9:2km" 128 s) and catches at least one car in 6 more.
  One that only drives after the nearest car wins none, it falls behind in the curves. A person has not yet played one.

### Notices

The original queues them (0x004B05C0) and shows one after the other for 5 s, half a second of it fading in and half a second fading out
(0x004AFB20, 0x004AFE00). A caught truck or Maverick does not wait, it takes the place of the panel that is up (0x004AFA70). The port
does the same (`src/find_notices.cpp`) with the pages of InterfacesInfosPacked.tsc, in the language of the game:

| Notice | Page | Words |
|---|---|---|
| Challenge, livery, vista point spotted | `NewChallengeDetected`, `NewLiveryDetected`, `NewVistaPointDetected` | 5922, 5920, 5921 |
| Livery found | `NewLiveryDiscovered` | 5924 with the vehicle's name |
| Vista point found | `NewVistaPointDiscovered` | 5926; the original names no place either |
| Maverick caught | `BANDEAU_DOPPLER_BONUS_CAR` | 5953 with the vehicle's name |
| Truck caught | `BANDEAU_DOPPLER_LIVERY`, `_VISTAPT`, `_CHALLENGE` | 5948, 5947, 5946 |
| Fuel drum | `infofuel` | 803 and what it paid, 5938 and what one has |
| Trophy won | the port's own, the panel of the fuel | "TROPHY WON" and its name |

Of each page only the items marked visible are used; the pages also hold a wide banner that the game never switches on. Trucks and
Mavericks that come onto the compass have no panel in the original, only their tutorial pop-up; the texts 5916 to 5919 for it are unused.
The game stands still under a tutorial, and so does the notice; it also waits for the end of a camera ride. A race that starts clears the queue. The pages and their pictures
are loaded with the menu and stay; a ride loads and allocates nothing.

## Zone notice

The two lines above the minimap (`boussole.tsc` `HUB_NAME` / `STATUS`, HUD `0x004A54B0`, `src/zone_notice.cpp`).

- Name: the region of `GenWorld_Z` that holds the player (`0x004A7F40`; 19 polygons, each with the name of a hub of
  `hubinfos.tsc`, whose uid is the text id). Outside all of them "OUT OF AREA" (998).
- Second line: "IN OFFLINE FREE RIDE" (958), "IN CAREER RACE" (960), "In challenge" (5988), an edited race 5996.
- Shown when either changes: 3 s, then 1 s of fading. While outside every region it stays. In a race the time runs
  from the start of the count, with the HUD hidden, so at the start signal only the fading second is left.
- The island has no other warning: no wrong-way or off-track text exists in the game's texts. Past 65,500 m the
  world-edge tint and way back apply ([VEHICLE_DYNAMICS.md](VEHICLE_DYNAMICS.md)). "GETTING BACK ON TRACK" (texts
  2921 to 2923) is a tutorial pop-up.
- Differences: the original's free-ride line comes 5 s after a race is left; the port's with the start of free ride.
  The online lines (959, 997) are unused.

## Tutorial pop-ups

The original has 16 (builder 0x0056D900, "show" 0x0056E420, a record of 28 bytes per type whose first byte says "seen"). Each
comes once per profile, with one to four pages, on the page `tutorial` of InterfacesInfosPacked.tsc: round picture, title,
text, OK. The game stands still under it, in the menu's colours and without the race display. Table and input:
`src/tutorials.cpp`; the save keeps one bit per type (version 7, four bytes before the course records; a version 6 save
loads with none seen).

| Type | Title | Comes in the original | In the port |
|---|---|---|---|
| 11 | START YOUR ENGINES | camp menu opens (0x0046EE69) | camp menu, first page |
| 12 | GARAGE | garage opens (0x00478373) | garage tab |
| 13 | USE YOUR MAP | map opens (0x00482480) | map tab |
| 14, 15 | BACK ON TRACK, SMART GPS | "Start the race" (0x004787C1) | the same; the race starts after them |
| 0 | FREE RIDE | first free ride (0x0056E3DA) | the same |
| 1, 2, 3 | CHALLENGE, LIVERY, VISTA POINT | one is spotted (0x004C0260) | the same, a livery or vista point also on finding one |
| 6 | FUEL DRUM | on taking one | the same |
| 4, 5 | DOPPLER TRUCK, MAVERICK | one is on the compass (0x004C0875) | the same |
| 7, 8, 9, 10 | what a caught truck or Maverick gives | on catching it | the same |

The button named in a text is the Vita's (`STR_MENU_START`, `STR_RESPAWN` = Triangle). Accept turns the page. Play lists and
measurements see none; a list with the line `tutorials [mask]` before `play` gets them (the mask asks for more in free ride,
bit n = type n).

## Profile

The tab PROFILE: GENERAL INFO, COLLECTION, COMPLETION (page `Profile`). Code: `src/menu_profile.cpp` (pages, input,
lines), `src/menu_profile_data.cpp` (values), `src/profile_stats.cpp` (counters).

Pages of `InterfacesInfosPacked.tsc`:

- `PageProfileArrows`: left/right and up/down.
- `PageProfileGeneral` (list box GENERAL 700, PROGRESSION 703, VEHICLES 713, RECORDS 740, DISTANCE STATISTICS 744,
  TRIVIAL 776, ONLINE 717) plus one of `PageProfileGeneral_{General,Progression,Vehicles,Records,DStatistics,Trivia,
  Online}`.
- `PageProfileCollection` (VEHICLES 713, VISTA POINT 123, DRIVER 102) with the line templates
  `PageProfileCollectionSubtitleInfo` and `PageProfileCollectionLineInfo`.
- `PageProfileCompletion` (CAREER RACES 125, CHALLENGES 111) with `PageProfileCompletionHubNameLine` and
  `PageProfileCompletionRaceNameLine`.

Lines are copies of a template, stacked from `ITEM_ID_RECT_DYN_LINE_START` with its height (36). A line that is not
selectable is the dim one; the script gives it its own colours and material.

### What FUEL.exe puts into them

Titles and help texts 0x004977C0. All values at once 0x00497920.

| Value | Function | Rule in the original | In the port |
|---|---|---|---|
| FUEL, time played | 0x0049A130 | stats +0xac, a timer in ms, `%d h %d min` (TT 5997) | counter, all the time the game runs |
| Zones unlocked | 0x0049A200, 0x00577E90 | unlocked zones / all | stars against the zone |
| Career races finished, with gold | 0x00577ED0, 0x00577FA0 | race +0x10c; medal +0x120 = 0 | saved records (see assumptions) |
| Career stars | 0x00578030 | stars / 3 per race | same |
| Challenges cleared | 0x005780B0 | medal +0x120 != 3 | saved records |
| Vista points | 0x00578180 | visited bytes of the zones | saved bits |
| Driver gear | 0x0049A200 | pieces owned / all | unlocked driver liveries |
| Doppler trucks, Mavericks | 0x00578220, 0x005782D0 | found / all | saved bits |
| Vehicles owned | 0x0049A3D0, 0x0056A180 | owned / valid entries: 02/74 on a new game | 75 minus the one with bonus liveries only |
| Liveries owned | 0x00569CD0, 0x00569D40 | all of type != 3 (code only): 02/222 | hubinfos ALWAYS + POI = 222 |
| Favorite vehicle | 0x0056A700 | the largest value of a float per vehicle | metres driven (assumption) |
| Peak speed, jump, air time | 0x0049A4E0 | stats +0xa4, +0x70, +0xa0; `%d m`, `%d s` | counters |
| Distances (5 lines) | 0x0049A690 | km and metres, `%d.%03d km` / `mi` (TT 1315, 1319) | counters |
| Heliports used, fuel drums | 0x0049AC20 | profile +0x3460, +0x3c4 | jumps by helicopter, drums taken, a group counts as four (docs/PROPS.md) |
| Online | 0x0049AC80 | stats +0x8c, +0x90 | 0 |

No page of the profile shows a percentage.

- Vehicle collection 0x00497A50: the vehicles the garage offers (0x0047A7D0 keeps those with byte 0 set), each with its
  liveries of type != 3: livery name and zone, both `??????` when not owned.
- Vista points 0x00497EC0: per zone; name = the text whose number is the second value of the `poi.tsc` line, else
  `??????`.
- Driver 0x00498280: per unlocked zone the races that award gear: gear name and race.
- Career 0x00498700, challenges 0x00498C50: per zone; names only in an unlocked zone; bright when a medal is there; medal
  icon and 3 - medal stars.
- Left/right goes through the groups and round. A list shows six lines (0x00497320); up/down moves it by one while more
  than six remain (0x00496B59 to 0x00496CD2).

### Counters and save version 6

The save is written to `profile.sav.new` and flushed to the card (`sceIoSyncByFd`), then the one before is renamed to
`profile.sav.bak` and the new one to `profile.sav`. The console's rename is not used to replace a file (the old one is removed
first), so between the two renames there is no `profile.sav`: a game closed or a battery empty just there leaves the whole new
save as `.new`, and the next start takes it and puts it in place. A half-written `.new` fails its checksum and is never taken.
`.bak` is loaded when neither can be read, and a broken `profile.sav` never takes its place. The test cuts the writing and the
reading after every single step (`TestProfileSaveCutAnywhere`, `tests/ingame_hud_menu_test.cpp`).

Every save of the game is written by the save thread (`SavePlayerProfileLater`), so the flush costs the ride no picture. One
asked for while another is written waits, and a newer one takes its place: the newest always ends up on the card. The game
waits for it before a reading and before it ends by itself (closing it from the LiveArea cannot be waited for, hence the
above). The console logs each save: `[fuelgx] SAVE profile.sav thread=save bytes=.. ms=.. flush=..`.

`controls.cfg` and `language.cfg` are written the same way (`include/fuelgx/safe_file.h`), without a `.bak`.
A save that cannot be read (damaged, or written by a newer build) is put
aside as `profile.sav.unreadable`. Builds before this one know no version 6 and start a new game over it: copy the save away before
an older build runs.

`ProfileStats` follows the version 5 block: time played, distance free ride / race / road / off road, peak speed,
helicopter jumps, metres per vehicle. A version 1 to 5 save loads as before; the new counters start at 0, so there the
split distances add up to less than the total (which was counted before). Longest jump and air time were saved before but
only taken over at the end of a race; now every step. The profile is also saved when a menu is opened, so that the
counters outlast the game.
And after a camp change, a heliport flight and every confirmed choice in the garage (`MenuEventWritesProfile`): vehicle,
livery, paintwork, driver. FUEL.exe asks for a save (`SaveGameData`) from the "yes" of the quit question (0x004CE7D0) and at
the end of its teleport (0x00632C10); no such request was found for the garage pages. The port has no QUIT GAME, the PS
button closes it without a word to the program, so nothing chosen may wait for a later write.

The profile is written (always the whole file, the one before stays as `profile.sav.bak`): at START on the title, when the
first camp is there, when the pause menu opens, SAVE, a purchase, a choice in the garage, options that are kept, a bonus code, a race
of the editor stored, placed or deleted, a tutorial read, the GPS switched, a fuel barrel, a discovered place, vehicle or
Doppler truck, the end of a race, a camp change, a flight. Not at once: distances and counters since the last write, and the camera
view (L + Start).

### Assumptions and differences

- Favorite vehicle: what the original adds up in 0x0056A700 is not traced. Before any distance, the vehicle in use.
- "Vehicles owned" leaves out MESH_ID_SUV_OFF_2 (bonus liveries only); that this is the 75th is inferred from the 74.
- A race is finished when its record has a completion or a star.
- A livery that is spotted, or that a caught truck told of, shows its name and zone dim before it is found (0x00497A50).
- Medal icons are the pictures of the race lists; the original tints one picture.
- The race type picture of a completion line is not drawn (none is seen on the PC).
- Road or off road is taken at the vehicle's position, also in the air.
- Pictures: the pages have no picture per vehicle or place, only bars and arrows (0.45 MiB as in the file, about the
  same as the other menu pages), loaded and freed with the page like all menu pictures.

## Race editor

### How the original does it (FUEL.exe)

- `InGamePausePageEditor_G.cpp` (0x00474000..0x00479000), `EditorHUD.cpp`. Pages `Editor` (create, edit, delete,
  try), `EditorRacesList` (ten slots, five at a time), `EditorMapInfos` (points used, estimated length), popups in
  `PopUpHelp` (texts `TT_PAGE_EDITOR_*`). Text 5955: at most ten races.
- Button help of the map (0x00475940): `TT_EDITOR_NO_CHECKPOINT_FROM_CREATEMODE` / `_EDITMODE` without a point,
  `TT_EDITOR_DROP_POINT` with a selected one, `TT_EDITOR_MAX_CHECKPOINT` at 32, else `TT_EDITOR_MIDDLE_HELP`.
- Finish (0x00475D80): the length is whole kilometres, `trunc((m + 500) / 1000)`; over 150 is invalid, as is a single
  point, and no point in an existing race. A new race without a point is left without a question. Miles are those
  kilometres times 0.621371, cut off (0x004772C0): the limit shows as 93.
- Points can only be set on roads (the ticker says so); the editor's map draws them in white. A point goes on the
  nearest road of any type but 14 (gulch), and not within 30 m of a junction (0x00464AC0, 0x006D1DE0, 0x006D19F0).
- Estimated length (0x004608A0): from each point to the next the road path is searched (from the nearest road, 0x006D8E20
  and 0x006D95E0) and its length taken; the straight line only where that fails.
- Which roads the map draws (0x0049F9B0, 0x004AC3D0): a zoom level from the view's height (up to 9500: 0, above: 1,
  above 13500: 2, above 20500: 3, from 35500: 4); a road type is drawn below its level in the table set up at 0x006F24A0:
  types 0 to 5, 13 to 16 and 20 below 1, 6 to 9 below 2, 10 and 11 below 3, 12 and 17 to 19 below 4.

### The port

`menu_editor*.cpp`; rules in `menu_editor.cpp` (host tests). Cross sets a point on the nearest drawn road within 18 design
units of the cursor. The rest follows the original's map handler (0x004651F0): Square removes the carried point, else the
one under the cursor, else the last; Triangle takes a point up, it follows the cursor and Triangle puts it down again, Cross
does nothing meanwhile; a point set on the start goes exactly there, one set on another point is refused. A point is hit
within 2 % of the view's height (the original's 0.02; which measure it multiplies is assumed). Circle finishes, or gives a
carried point back its place (the port's choice). The roads come from the network of the loaded world (`menu_editor_roads.cpp`), joined and simplified, the types of the
zoom level as above (taking the original's view height for the port's metres of view is inferred; type 12's lines lie on
the white ones of the PC capture). The length is searched along the roads, 64 road pieces a frame, a leg counting
straight until found; Circle searches the rest at once before it checks the 150 km. The search is the navigator's
(`gps_route.cpp`), its memory freed after each leg.

Differences and assumptions:

- Create lists the slots first and takes a free one. Which pages the original shows there is not verified.
- A new race is a run from start to finish with five opponents at 13:00, clear. A race saved by the port's earlier editor
  keeps its rules, laps, opponents and weather; those can no longer be changed in the menu.
- Dropping checkpoints while driving (the port's own row in the camp) is unchanged.

## Missing

- Online play. Its tab, the seventh icon, is left out and the row closes up (`RemoveOnlineIcon`; decided 2026-12-25); the online
  group of the profile shows 0.
- Notes for the race flow, read in the code, nothing built yet: 0x004B5ED0 chooses the page after a race (state at +0xD6C); 0x004B7830 won
  (0x00577D70 chooses career, challenge, tutorial, edited race), 0x004B7B60 ranking, 0x004B7C70 and 0x004B4220 reward,
  0x004B7630 fuel. The reward page lists three amounts of fuel (legend, expert, rookie; race entry +0x94) and adds up those with the
  flag at +0x11B and without the one at +0x143, with one star for each; probably the difficulties won for the first time. Who sets the flags and
  who pays the fuel (profile +0x408) is still to be found.
- Vista and livery trucks: what they reveal is known (`IsVistaKnown`, `IsLiveryKnown`, 0x0057A390 / 0x0057A060), the
  map page does not draw it yet.
- Result tags (0x00564560, the original applying its unlock rules) can make a mission known too. No rule in the game's
  data that targets a single challenge was found; not traced further.
- Career: number of entrants of the races in `WORLD/USA1.DPC` = listed opponents + 1 is an assumption.

## Race end

`src/race_end.cpp`, `StepRaceEnding` in `samples/fuel_ingame/main.cpp`. The race manager of the original has eight states (names from
0x004FF640); the last two are 6 "ending won" and 7 "ending lost". 0x006300C0 tests the end in state 5 (running) and
changes the state in the same picture; there is no other step in between.

| Step | Original (`FUEL.exe`) | Port until 1.0 | Port now |
|---|---|---|---|
| Finish line, or race lost | 0 s: race display off, state 6 or 7, reward recorded, saved when won (0x006300C0, 0x00632C10, 0x00630C50) | same; saved after every finish, not when the race failed | unchanged |
| Text on the picture ("finish", place), slow motion, wait | none found | none | none |
| Page of the result | opens in the same picture and fades in over 1 s, with the tint behind it (0x00632F89, 0x004B6050) | lost: at once, without fading. Won: after 3 s of film | at once, fades in over 1 s |
| The world | goes on (states 6 and 7 step every picture, 0x00632570) | stands still, sounds off | goes on, with its sounds |
| Player's vehicle | full brake, no throttle until it stands (0x0052F4C0 in 0x00523E90 and by it 0x00524160); no computer driver takes over | frozen, also in the middle of a jump | brakes |
| Wreck after the finish | not put back on the track (0x0052F370) | - | not put back until the race is left; a way back that already runs at the finish ends, and Accept waits for it (the original blocks the start only) |
| Driver | gesture of the place 1 to 3, or of a loser (0x0062F770) | set, but never seen moving | moves; the loser's only after a finish, not when the race failed |
| Camera | mode 9 (0x00402930): the game's camera computes nothing, `RTC/VI_BIKE.DPC` shows the picture, won and lost, for every vehicle | the film only when won, for 3 s, with black bars; else the last view | the film, no bars |
| Leaving to free ride | `KillMission 1` (0x0062BAA0): film off, the player stays where it is, no black screen; the tint fades out over 1 s | on the spot, or black when the graphics preset changes | same as before, the tint fades out |

**The film** is the only `VI_*` file of the game, offline and online; `Levels.tsc` loads it for all levels and lets the player
move meanwhile. It is put once where the player's vehicle is at the finish, turned to its heading only (message 0xE9 of
the file, 0x00535260, 0x00644ED0), and does not follow it: the vehicle rolls out of the middle. The camera starts 9.8 m ahead on the
left at 1.7 m, rises to 15.6 m until 4.67 s and circles there, looking level over the land and not down at the vehicle, one turn in 30 s, at a horizontal angle of 85 degrees (4:3). At
34.67 s it goes on from 4.67 s, without end (messages 0x0D and 0x0C, 0x00729B30).

**Won, lost, out of time, knocked out, laps, challenges** all go through these two states; only the page differs ("Result pages").
The conditions are two lists, for won and for lost, that 0x0062CFF0 fills by scenario; all delays in them are 0. The accept button counts
from the first picture on, except while the film of a wreck (`TR_DEATH`) loads or plays (0x004BB710, asked by each page: 0x004BA896 and on); the port does the same
(`RaceResults::Step`).

**Paid and saved once.** Result, reward and save belong to the step of the finish, before the first picture of the ending.
What follows (`StepRaceEnding`) steps no race rules, no stunts and no statistics, so leaving at any time or switching off loses nothing and adds nothing.
A race that failed (out of time, knocked out) writes no save, as in the original: closing the game on its page loses what came after the last save.

Not read, or not as in the original:
- Whether the player can still steer while the page is open. The port holds the wheel straight.
- What the opponents do after the end. In the port they drive on by their usual rules. The helicopter of a Chopper Chase stands still in the
  air with its rotors turning, as in the original (0x006202C0 moves it only while the race runs).
- 0x005C8C30, called in every picture of the ending and at each new start (probably puts a thrown-off driver back), and the 5 s that
  `KillMission` writes to +0x1AE8 of the object from 0x0049E980.
- Voices at the end: the original's were not looked for. The original names two music
  states, `MISSION_VICTORY` and `MISSION_LOOSE` (0x00456670); what they play was not followed.
- "Restart" and "quit" of the pause menu do not pass through the two states: they run `RestartMission` (0x0062E650) and `KillMission`. Their
  black screens and times were not read. The original keeps race time and place running during the ending; the port shows
  those of the finish.
- The camera of the film is not kept above the ground, as in the original: on a steep slope it can dip into it.
- Seen in the PC game (a won race, 27 December): page and camera as described; at speed the vehicle leaves the picture 0.3 to 0.5 s after the cut,
  standing still after about 2 s. A lost race and the loop at 34.67 s were not seen.
- The PC's page also has a radial blur at the edges: the pass of the speed blur with the length of the menus (0.005). Performance
  and Quality have it in the pass that tints the picture behind a menu (`menublur`, "The picture behind the menus" above).

**The film passes through things.** The camera has no test against the ground or objects (0x00535260 puts the film at the vehicle's
place and turns it by its heading, nothing else). At a finish below a gantry, as in "The Leap of Faith", it goes through the
steel: that is the original's.

**Nothing is loaded at the finish.** On the console the picture of the finish took about 200 ms (27 December). In it were: the
lists of the whole menu (for a few names of the page), the scripts of four pages read from the card, the pictures of the page (about 3.4 ms
each), and three file steps of the save. Now `PrepareRaceResults` does the reading while the race loads: it books a win in a copy of the profile,
goes through all pages of a win and of a loss as the player would, and loads what they show. The finish itself books the real
result, fills the pages and draws them; turning a page and "what next" load nothing either. What was not foreseen is still loaded when
it is first shown. The pictures stay until the race is left.

The save is made in the step of the finish, in memory, and written by a thread (`SavePlayerProfileLater`). A later save waits behind it,
every reading waits for it, and so does the end of the program. Only closing the game with the PS button within the few milliseconds of the writing
could lose it; the file before then stays whole, as with every save.

Restarting the race keeps them too: only a picture that is missing is read then, the pages with their times are always made at the finish.

Log: `RESULTS READY` at the start of a race (pictures, how many were read now, memory, time), `FINISHCLOCK` when the page has faded in (the picture of the
finish and its parts, the longest picture of the fade, pictures loaded late, time of the writing).

## Result pages

`src/race_results.cpp` fills the pages of the original and draws them after a race; which ones the table below says. Buttons: Cross
accepts (free ride) and turns the pages, Square or Circle goes back to the camp, Triangle starts the race again.

| End | Pages |
|---|---|
| Career race won | won, ranking, reward, unlocks, what next |
| Career race lost | lost, ranking, reward (nothing lit, medals won before in grey), what next |
| Challenge won | won, fuel (only when it pays now), what next: no ranking |
| Challenge lost | lost, what next |
| Edited race | won or lost, what next |

Until 28 December the port showed a ranking and the race's panel for a challenge, wrote "You won %d unit(s) of fuel." into the fuel page, so that
three texts lay over each other, and left out ranking and reward of a lost career race.

What `FUEL.exe` does:

- The phase number is at +0xD6C of the result object, set in 0x006308AD from the state of the race (+0x48: 6 won, 7 lost) and
  its kind (0x00577D70: 1 career, 2 challenge, 3 edited). Won: 6 career, 8 challenge, 0xA edited. Lost: 7, 9, 0xB. 0x00630856 sets
  0x23 / 0x24 when byte +0x3B8 is set (online). 0x004B7830 draws the won page (6, 8, 0xA), 0x004B82C0 the lost one (7, 9, 0xB).
- Phases advance in 0x004BA590 (jump table 0x004BB584), each on the accept button: 6 -> 0x11 and 7 -> 0x12 (ranking,
  filled by 0x004B1C50) -> 0xF / 0x10 (reward, 0x004B4220) -> unlock pages (0x13 to 0x19) -> 0x1C "what next".
  8 -> 0x1A when the challenge pays now (byte +0x50, set by 0x00630CA0), else 0x1C; 0x1A -> 0x1C; 9 -> 0x1C.
- The numbers of the pages are their order in `InterfacesInfosPacked.tsc`: ranking 0x6C and reward 0x6D over `end_race_infos` (0x6B, 0x004B7A70);
  0x1A draws `EndRaceFuelChallengeReward` (0x79) over the paint alone (0x004B68B0). 0x004B7630 fills it: "+%d" and the fuel of the player.
- "What next" (0x004BB000): accept runs `KillMission 1` (free ride), cancel `TeleportToHub` (camp), the third button
  restarts the mission.
- The pages are in `InterfacesInfosPacked.tsc`: `CareerRaceYouWin2` / `Lose2`, `ChallengeYouWin2` / `Lose2`,
  `race_ranking_win`, `race_reward`, `EndRaceFuelChallengeReward`, the `EndRace_*2` pages, `EndRace_WhatNext2`, with `endrace_tache_tribal` and
  `end_race_infos`. Not yet seen beside the PC.

### Rewards (`RecordRaceResult`)

From `FUEL.exe` (result dispatch 0x00630C50 by 0x00577D70: 1 career, 2 challenge):

- Career (0x00630DD0): each race has one "won" flag per difficulty (+0x11B legend, +0x11C expert, +0x11D rookie) and
  the best medal (+0x120). A win on a difficulty sets its flag and the flags below it that are not yet set; each new
  flag pays one star and the fuel of that difficulty (`AddMissionFuel`), up to 99999999. A first win on Legend pays all
  three, a repeat pays nothing.
- Challenge (0x00630CA0): the first fuel amount, once. No stars.
- A lost or cancelled race pays nothing.

The profile keeps the flags as the highest difficulty won (`careerStarsEarned`; the flags are always the lowest ones)
and `medal` for a challenge, so a reload or a repeat cannot pay twice. It is saved when the race ends. Camps and
vehicles open by the number of stars, so they need no record of their own.

### Who wins a challenge

The original fills one list for won and one for lost by the scenario of the race (0x0062CFF0).

| Scenario | Won | Lost |
|---|---|---|
| 1, 2, 6, 7, 8, 9 (sprint, circuit, raid) | over the finish and first | over the finish after somebody else |
| 3 Knock-out | the same | the same, or knocked out |
| 4, 5 time trial, checkpoint race | over the finish | the time is over |
| 11 Chopper Chase | the player is over the finish | the helicopter is there first |
| 13 hunt | everybody caught: touched once each (0x0062FBC0; until 27 December 2026 6.5 m were enough) | the time is over |

- Against opponents the time does not count. Until 27 December 2026 the port also gave the win for a time medal, up to 1.6 times the
  mission's time and in last place. What a save has won stays won.
- Chopper Chase: the way of the player has the checkpoints ticked off from the start, only the finish counts (0x0062E650). The
  helicopter has the first place of the starting grid, the player the second (0x006211A0). How far the two are apart is
  worked out (0x0062FCC0) but no rule asks for it; until 27 December 2026 the port lost the race at 185 m.
  So one may leave the helicopter's way. On the Mac the test driver wins 4 of the 19 along the checkpoints and 11 if it may look for a way of its
  own to the finish that is not too steep. "(923)ridge:49:1km" is one of these: its second checkpoint is on a slope of 50 degrees, which only the
  helicopter has to reach; around it, over 4.5 km without being put back once, the truck is at the finish after 124.3 s of 127.
- The helicopter (0x00620080, 0x00620460, 0x00620670) flies from checkpoint to checkpoint, on to the next at 40 m, and plans to be at the
  finish when the first time of `AddMissionTime` is over: speed = straight way to the finish / time left. While the player is less than
  150 m behind it, or ahead, it flies twice as fast, but not in the last 500 m. So it always arrives when the time is over (all 19 courses,
  `tests/race_rtc_test.cpp`), and the race is won by being faster than that time. The code also halves the speed or takes a fifth when the
  player is far behind, and limits it to 10 to 40 m/s near the finish; neither has an effect, because the base speed is put back afterwards.
  Its height (0x00620530, 0x00620670, `StepHelicopterHeight`): it starts 3 m over the ground and goes for 28 m over the ground here or 2 s
  ahead, whichever is higher; at most 10 m/s up and down, only 2 m/s up in the first 500 m from the start. Until 27 December 2026 it flew
  straight from checkpoint to checkpoint, partly through the hills.
- What is seen of it: `IT_HELICO`, a `Lod_Z` of `USA1.DPC` that 0x004F07D0 asks for by name: a small helicopter, not the transport
  helicopter of the flights, without ropes or load. Two parts (1210 and 664 vertices), a skeleton and one clip of 1/3 s, which turns the main
  and the tail rotor once and makes the model 1.3 times as large. The world streamer draws it like the signs of the race
  (`MovedObjects::Piece::flies`, docs/WORLD_OBJECTS.md); 121 KiB of meshes and 234 KiB of textures, only during such a race. Nothing hits it:
  0x004FB980 takes the collision bit from its node. It is seen up to 1000 m, also in Performance, where ordinary objects end at 300 m.
- How it moves in the air (0x00620370, 0x00620980, `SwayHelicopter`): it sways by up to 1 m to each of two sides of its way, and rocks by
  0.2 rad (cosine, 1.5 rad/s), a little more when it climbs or sinks. The turn is about the X axis of the map, so it nods on the way north or
  south and rolls on the way east or west. A bank for curves is worked out in the original but never used. Left out: the original needs two
  or three pictures to follow each turn. Until 27 December 2026 the port had a stand-in of boxes here that never appeared.
- Time limit: `EMD_SetTimer` of the course, unless `AddMissionTime` has a fourth number, which replaces it (0x005761E0, `ApplyMissionTimes`).
  It has one for all time trials and hunts and for 27 of the 38 checkpoint races, `NONE` everywhere else. Until 27 December 2026 the port did
  not read it; 47 limits changed with it.
- Vehicles of a race: `AddMissionNeededVehicle` names one, or words for its kind and its class (0x00576570). The original knows three kinds,
  `OFF`, `ROAD` and `ALL` (0x0056A6A0), and a vehicle must have one of the kinds named. `OFF_ALL` is therefore country vehicles and those for
  both, not road vehicles. Until 27 December 2026 the port read `ALL` as "any" and admitted too many vehicles to 42 of the 75 career races,
  11 instead of 5 to CR55. `NONE` admits everything.
- Opponents of a challenge plan by the mission's first time: the challenge page and the restart pass difficulty 0 (0x0047EFB0, 0x0049B0A0),
  only a career race passes the menu's (0x0047EEE0). `OpponentPlanOf`. Until 27 December 2026 the port took the difficulty of the last
  career race, for which a challenge has no time.
- **Challenges are as hard as career races on Legend, and that is the original.** The page, the restart and the two other places that start a
  challenge (0x00465BE0, 0x00465FC0) all hand over 0 as the third number of `TTMN` (ECX is cleared before 0x004CAC00). It is kept at +0x3E8 of
  the race and used for the opponents in 0x00617AA0: it picks the time (mission +0x80 + 4 * number) and how much a driver holds back near the
  player (0x00616D70: depth 0.1 + 0.05 * number, rate 1 / (0.85 - 0.1 * number)). 0 is the shortest time and the least holding back, the same as
  Legend in a career race. Nothing else depends on the kind of event; the mission's +0x8C and +0x90 are stored but the plan never reads them.
  Catching up is the same as in the career: the one to three "chasers" take up to 10 % more time while the player is behind them and up to 15 % less when
  they are behind and not in the first three; the others keep the timetable, so somebody always arrives at the mission's time.
  The port does all this; nothing was changed. Measured on the Mac with the same driver, each vehicle's best drive, its time over the opponents' time:

  | | Career, Legend | Challenges |
  |---|---|---|
  | Checkpoint race | 1.10 (168 pairs of race and vehicle, 8 races won) | 1.08 (17, none) |
  | Circuit | 1.10 (81, 4) | 1.12 (19, none) |
  | Raid | 1.13 (34, none) | 1.09 (25, none) |

  On Expert the career gives 1.05 to 1.07, on Rookie 1.00 to 1.05. The 56 career races this driver wins are mostly wins on Rookie, with a choice of vehicles;
  a challenge has one level and one vehicle. To win a challenge this driver would have to be 7 to 11 % faster. It is no measure of a person.
- `tests/challenge_rules_test.cpp` drives all 190 challenges to the end (`challenge_rules_test table` prints them). With 160 km/h on the
  road 178 are won, the rest with the fastest vehicle the challenge admits, two of them only straight across country. "TTCsaltlake" is
  for the dragster it asks for (269 km/h on average).

Assumed, not read in the code:
- An edited race pays nothing (the dispatch has a third branch, 0x006310D0, which was not followed).
- No PC pictures of the pages exist: the layout is what the page script says. Vehicles that are not at the finish show dashes instead of a time.

No stunt pays fuel, in a race or in free ride, and none is written on the screen: the draw slot of the original's stunt
HUD is empty (0x004C6670), its helper 0x004C7820 is never called, and "Jump %d m" and its like are only filled in by an
uncalled routine with random numbers (0x004C7C00). The port counts jumps, wheelies, drifts and top speed for the profile
and the trophies, and writes nothing. No write of the profile's fuel found in `FUEL.exe` comes from one (they are the race results, the fuel drums, +100 for a
pickup, bonus codes). The port's amounts are gone.

### Unlock pages (`ListRaceUnlocks`)

One page each, after the reward, turned with accept, in this order (phase, page, what brings it up):

| Phase | Page | When |
|---|---|---|
| 0x1B | `EndRaceNewVehiclesUnlocked` | the new stars put more vehicles on sale |
| 0x13 | `EndRace_Event_Unlocked2` | camps opened; up to four names and the map of that step, `<n>A` under a pulsing `<n>B` (0x004B63A0, 0x004B64E0) |
| 0x14 | `EndRace_PilotLivery_Unlocked2` | the race awards driver gear (`AddPilotLivery ... "<race>"`) |
| 0x15 | `EndRace_LiveryDoppler_Unlocked2` | the race has a `Radar_VehicleLivery` truck (`AddHubTrafficVehicle ... <race>`) |
| 0x16 | `EndRace_VistaDoppler_Unlocked2` | ... a `Radar_VistaPoint` truck |
| 0x17 | `EndRace_ChallengeDoppler_Unlocked2` | ... a `Radar_Challenge` truck |
| 0x18 | `EndRace_Maverick_Unlocked2` | ... a `Vehicle` (Maverick) |
| 0x19 | `EndRace_BonusCar_Unlocked2` | the race gives a vehicle (`AddVehicleUnlock <mesh> -1 "<race>"`) |

- Read in the code: the order of the phases, the items each fill writes, the four categories of the trucks (0x00574CB0),
  gear and bonus vehicle also after a challenge (0x00630CA0), trucks only after a career race. Which page goes with a
  truck phase follows from the order of the pages in the script.
- Gear and trucks show on the first win of the race. The bonus vehicle is given on a win while the player does not own
  it (that is new in the port: it was never given before), so a save that had already won the race gets it on the next
  win. Nothing new is saved.
- The number of the map is the count of star steps reached; the original counts the times camps opened (profile +0x346C),
  which differs only if one win passes two steps.
- The trucks and Mavericks themselves drive in the port without a won race, as `VEHICLE_DYNAMICS.md` says of the
  original; the map shows them only after that race ("Map").

### Ways out of a race

Free ride (from the pages or the pause menu) is `KillMission 1`: the race goes and the player stays where it ended, in
the vehicle of the race. One race is the exception in the original: before "TTCsaltlake" (the Damocles) the garage notes the player's own vehicle
(0x004786E0, +0x33C4), and `KillMission 1` puts it back under the player (0x0062BA30 by 0x0047BE40). The port does the same since 28 December, behind the
short black screen; until then the player kept the Damocles in free ride. Only "back to camp" teleports (`TeleportToHub`). The port also stops the vehicle, if it
still rolls after the finish ("Race end"). A vehicle that a race forced on the player goes with the next camp or race, and
the profile keeps the player's own. Which one a race gives is decided from the table of the vehicles (`include/fuelgx/race_vehicle.h`), so only
that one is loaded, and none at a restart. Until 28 December the player's own was loaded first every time, about 0.9 s on the console.

Play scripts can start any race or challenge by its name with `event <name>`, drive it to its end with `autodrive <frames> [km/h]` (for the gold time or
for that speed on average), have the other racers plan for a speed of one's choice with `rivals <km/h>`, and chase a truck, a Maverick or the cars of a hunt with `hunt <frames>` (`samples/fuel_ingame/pad_script.h`).
