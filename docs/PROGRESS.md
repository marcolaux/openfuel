# Progress, 20 to 29 December 2026

What was reached when, and the console results in short. An entry of the timeline says what was known on its day. What the console measured afterwards is in
["What the console said later"](#what-the-console-said-later), and what it has not measured yet in ["Not measured on the console"](#not-measured-on-the-console).

## Timeline

| When | What | Commit |
|---|---|---|
| 20 Dec 15:25 | Design of the back end, first commit | `84529e8` |
| 20 Dec 16:00 | First triangle and textures in Vita3K | `bb827d2` |
| 20 Dec 19:56 | Drawing with the game's own translated shaders | `0d438db` |
| 20 Dec 23:03 | First 3D models from the game's files | `f6eeba3` |
| 21 Dec 01:28 | First drive in Vita3K (Stage E4a) | `a6f6125` |
| 21 Dec 09:58 | First samples on the console (Wave H1) | `e97e473` |
| 21 Dec 13:45 | First drive on the console (Wave H3) | `95d4d00` |
| 21 Dec 22:58 | Riders, textured world, menus (Stage E9) | `e01e99f` |
| 22 Dec 01:53 | Boot to free ride, 78 vehicles (Stage R1) | `43dabda` |
| 22 Dec 10:40 | Fixed views compared with the PC version | `c5a597b` |
| 22 Dec 11:29 | The world is no longer mirrored | `6008d6a` |
| 22 Dec 11:46 - 12:38 | Light, plants, shadows, vehicle physics and ground of the original | `73118b3`, `269f817`, `38122cd`, `3632b0a`, `8a27c18` |
| 23 Dec 18:42 | Terrain mesh, materials and roads as the original | `f2a1ba1` |
| 23 Dec 21:06 | Race start with the 3-2-1 countdown | `15238a5` |
| 23 Dec 21:18 | Fast shaders for the Performance setting, all shaders built in advance | `544bf15` |
| 23 Dec 21:29 | Trimmed textures give their memory back | `7e05c6e` |
| 23 Dec 22:19 | Race display as the original | `9bfe45c` |
| 23 Dec 22:22 | Race signs with textures and collision | `d44968a` |
| 23 Dec 22:32 | Puddles and rivers as the original builds them | `c3a91ae` |
| 23 Dec 23:21 | Pictures submitted by their own thread, measured exposure | `26e51f7` |
| 23 Dec 23:34 | Loose pieces at rest cost nothing while their pile moves | `42425bd` |
| 23 Dec 23:58 | Faster start: the measured parts add up to about 22 s on the console. On the clock it is 43 s to the menu (measured on 24 Dec) | `3895ef0` |
| 24 Dec 00:07 | Race display built during the countdown | `603841c` |
| 24 Dec 00:11 | Procedural free-ride music as an option, off by default | `6ee1aa4` |
| 24 Dec 00:19 | Cheaper dust and spray in Performance | `6714d36` |
| 24 Dec 00:26 | Faster haze, wheel tracks and drops in Performance | `3f77680` |
| 24 Dec 00:28 | Buttons while driving as in the PS3 version | `479debb` |
| 24 Dec 12:57 | Headlights of the player's vehicle at night | `4c4a8e1` |
| 24 Dec 13:45 | Other vehicles' wheel tracks cost less, whole races at 98 % | `17ccf78` |
| 24 Dec 15:04 - 16:19 | Quality built up from Performance and measured, no picture above 50 ms in two whole races | `77d5ec0`, `450a4e0` |
| 24 Dec 15:48 | Measured brightness of Performance and Quality near Original | `019f308` |
| 24 Dec 16:56 | Profile pages, counters, save version 6 | `1b15c04` |
| 24 Dec evening | Title first, the world loads behind it; MAP tab; result and unlock pages; race editor | `8e284d7`, `6d5c213`, `ec2d585`, `cb9540f` |
| 24 Dec 18:00 - 21:33 | Race start: flight over the grid, helicopter, sound, camera during 3-2-1 | `473b755`, `a561121`, `2b54df8`, `919c8c4` |
| 24 Dec 19:48 | Tutorial pop-ups, save version 7 with a reserve | `22e27aa` |
| 24 Dec 21:45 | GENERATING screen for jumps | `2670b33` |
| 24 Dec 21:54 | Headlights reach 130 m in Performance and light flags, barrels and racers | `964da58` |
| 24 Dec 22:11 | Navigator with the original's badges, arrows and beam | `a592a5a` |
| 24 Dec 22:29 | Low sun: finer shadows near the car in Performance | `7fc7d10` |
| 24 Dec 22:33 | Map: zone outlines, closed zones fogged, won trucks and Mavericks | `f08008e` |
| 24 Dec 22:48 | Tachometer face that fits the engine | `55fc8f7` |
| 24 Dec 23:27 | Pause menu tint of the original in both modes | `1d83ee8` |
| 25 Dec 00:39 | The sun's glint on water only where it can show | `e4f7aa7` |
| 25 Dec 00:46 | Menu pages, controls picture with the Vita's symbols | `7568cb9` |
| 25 Dec 00:49 | Automatic resolution, built and switched off | `75702a1` |
| 25 Dec 12:15 | Faster start; the camp menu keeps its pictures | `fc39202` |
| 25 Dec 12:20 | A PS Vita on the controls page | `cbf272f` |
| 25 Dec 12:55 | Choices of the garage survive QUIT GAME; no grass at the lens in the flights | `e17f8e0` |
| 25 Dec, afternoon | Automatic resolution on (Quality from 27 pictures a second), full mist in Performance, LiveArea from the retail pictures | `65c55e6` |
| 25 Dec, afternoon | Test lists wait for the submit thread; a check for programs no pre-build has | `0eaecae` |
| 25 Dec, afternoon | Menus without LIVE, online and QUIT GAME; every choice in the garage is saved at once | `3f14003` |
| 26 Dec, afternoon | Free ride in Quality and races in Performance by themselves; one option left, Quality in races | `38dc6b5` |
| 26 Dec, afternoon | A stuck car with spinning wheels no longer heaps up skid marks | `f0e4bb8` |
| 26 Dec, afternoon | The largest tables outside the heap, 18 MiB more room | `6f81acc` |
| 26 Dec, afternoon | Warm smoke over the camps, sharper textures of very large objects | `432a7d6` |
| 26 Dec, evening | Grass in the races, smoke out to 200 m | `2c6ae0d` |
| 26 Dec, evening | The red glow of the camp fires; two rounds over all races and camps with 30 MiB of the heap free | `58291e4` |
| 28 Dec | One rule of automatic resolution everywhere: Quality draws smaller as early as Performance, in races, free ride and camps; predicted from the console's runs, not measured | |
| 28 Dec | A fourth size, 640x368 (`resmin 67`), built and off; predicted CR20 on time 94 % against 86 % | |
| 28 Dec | 640x368 is the standard everywhere; console, Quality in races: CR20 72.3 to 81.9 % on time, CR2 97.0 to 98.9 %; Performance CR20 84 to 92 % (old waits; single runs but CR20) | |
| 28 Dec | A detail step under the sizes (`detailstep`, on in Quality): under lasting load objects are drawn in from 600 to 300 m; console, CR20 in Quality: 84.6 to 87.9 and 84.3 to 86.9 % on time | |
| 26 Dec, evening | The sun stays bright behind the smoke of a camp | `8e14891` |
| 27 Dec | Dusk with the sun in open sky nearer to the PC: no glow on near things, a darker upper sky (LIGHTING.md, `hglowthings`, `hglowopen`) | `97d895e` |
| 27 Dec | The buttons of the ride can be changed, on the game's "Custom Config" page | `8953d0fd` |
| 27 Dec | The 45 trophies: announced, listed under PROFILE, the missing conditions counted | `29e52d74` |
| 27 Dec | The game's texts in five languages, the console's or a chosen one | `37ab5876` |
| 27 Dec | Accents in the ride and the menus, the port's own words translated, long trophy lines fit | |
| 27 Dec | Damage one can see: sparks, white and black smoke, dents with scratched paint, parts that swing and fall off, riders that fall off (VEHICLE_EFFECTS.md, section 8); the sparks have the colour of Original in all modes | |
| 27 Dec | Engines and exhaust pipes shake with the engine speed, the fans of the hovercraft turn (VEHICLE_EFFECTS.md) | |
| 27 Dec | A falling rider is stopped by bridges, walls and trees; what the tornado throws is heard when it lands (GAME_AUDIO.md) | |
| 28 Dec | Pages after a race in the order of the original: a challenge has no ranking and a clean fuel page (three texts lay over each other), a lost career race shows ranking and reward (MENUS.md, "Result pages") | |
| 28 Dec | Measured on the Mac: the test driver finishes 74 of the 75 career courses (the last, CR42-Chec-BJ, is not offered by the game) and wins 56 at one difficulty or more. No challenge has a course blocked by the port; in many the clock or an opponent ends it first, and in five raids and four timed ones it had to be set past a tree, a fence, a slope or a gate. One challenge of every kind was played in Vita3K from the start to the save (CONSOLE_TESTING.md, MENUS.md) | |
| 28 Dec | Challenges are as hard as career races on Legend, by the original's code (level 0 for every challenge) and by measurement: the test driver needs 8 to 13 % more time than the opponents in both. Nothing changed. Hunts: the cars never wait, 3 of 19 won with the real physics. Chopper Chase: only the finish counts, 11 of 19 won, "(923)ridge:49:1km" among them (124.3 s of 127) ([MENUS.md](MENUS.md)) | |
| 27 Dec | The hovercraft drives on water, as in the original: the challenge "(1979) dirt road", which forces it, can be finished (VEHICLE_DYNAMICS.md) | |
| 27 Dec | Racers and traffic have the original's dark patches on the ground under them (VEHICLE_EFFECTS.md) | |
| 27 Dec | Vista points have the original's flag: rolled up until found, then it waves. The camera ride there is gone, the original has none | |
| 27 Dec | The 15 Mavericks of the free ride drive their own vehicles in the original's olive paint | |
| 27 Dec | Vultures circle and the wind wheels of the farms turn, near the viewer (WORLD_OBJECTS.md) | |
| 27 Dec | Liveries found by the original's names: 15 vehicles had wrong pictures, two of them plain white (MENUS.md) | |
| 27 Dec | Nobody sits in ordinary traffic, as in the original; the traffic goes by the clock of the game and no longer starts anew (VEHICLE_DYNAMICS.md) | |
| 27 Dec | No ribs on white vehicles in Original (LIGHTING.md, `carbias`), no grey spots of mud on white paint in Performance and Quality (VEHICLE_EFFECTS.md, section 7) | |
| 27 Dec | Soft shadow of the vehicles on every ground, wet ground with the fast shader | |
| 27 Dec | Races cost the processor less, bit for bit the same drives: collision ground with room for a pack strung along the course, contact solver, searches, drivers (VEHICLE_DYNAMICS.md); not on the console yet, where the graphics chip is the larger part (CONSOLE_TESTING.md) | `d092fbf2` |
| 27 Dec | Evening at the camps nearer to the PC: smoke in the shade of a hill is dark, half the golden veil (LIGHTING.md, `smokeshade`, `hglowsun`) | |
| 27 Dec | The wind turns with the place, has gusts and bends the smoke of placed fires (LIGHTING.md, `windturn`) | |
| 27 Dec | Sheets of mist in the heaviest rain (LIGHTING.md, `rainmist`) | |
| 27 Dec | CR57 sends 47 to 95 draws less per picture: what stands behind walls is left out, small parts share draws (WORLD_OBJECTS.md, "Fewer draws"); in CR20 and CR3 it is the pixels, still open (CONSOLE_TESTING.md); on the console `wallcull` cost the processor 3.6 ms, so it is off again (on time 89.3 to 95.6 %) | `5d2eb9af` |
| 27 Dec | Broken pieces that lie on one another no longer tremble for minutes: up to 110 s before, 14 s at most now (VEHICLE_DYNAMICS.md) | `3c604f6a` |
| 27 Dec | The wreck of a livery wears the livery it has in the original; what it brings is another one there too (MENUS.md, "Which livery it wears") | |
| 27 Dec | Vultures and wind wheels move as long as they are drawn, flags within 50 m as before (WORLD_OBJECTS.md) | |
| 27 Dec | Riders by day and dented panels take the short shaders too: about half the work a pixel by estimate, and no more dark patches that Original does not have (VEHICLE_EFFECTS.md) | `edc19c31` |
| 28 Dec | Fog as thin as in the original: burnt forests, CR13 and many races had lain under thick blue fog; storms thicken by the original's rule (LIGHTING.md, `weatherfix`); races with thin fog draw more trees, console to be measured | |
| 28 Dec | Thinner haze over dry land, as in the original: the deserts had up to twice too much (LIGHTING.md, `hazemap`) | |
| 28 Dec | Golden sky and haze in the races: the glow follows the bloom that the original would have there, and the compass no longer covers its source (LIGHTING.md, `hglowbloom`) | |
| 28 Dec | Golden light in the trees towards a high sun in Quality and Performance: the bloom of the original round the sun, from its own formulas (LIGHTING.md, `hglowdaybloom`); time on the console not measured | |
| 29 Dec | The open sky no longer gets that light on top: in `east` it was up to 23 of 255 too bright towards the sun, now within 4 of Original; trees keep their golden green (LIGHTING.md, `hglowdaysky`); not measured on the console | |
| 29 Dec | The glow of the sun no longer jumps by itself: in CR57 it swung by up to 88 of 255, at the first camp by up to 99, a fault of `hglowdaysky` (LIGHTING.md, `hglowskymark`); not measured on the console | |
| 29 Dec | Camps at night are no longer too red in Performance and Quality: the original's night shift as far as blending can do it, without a pass of its own (LIGHTING.md, `nightless`); the bright ground at Mount Rainier at 22:00 was a comparison with the wrong weather; not measured on the console | |
| 28 Dec | Trees, bushes and ground cast into the nearest shadow slice too, as in the original: light and shade on the meadow of CR1. In Quality and Performance the trees and bushes (LIGHTING.md, `landnear`); on the console 0.8 ms in CR1, 2.0 in CR2, nothing in CR20 | |
| 28 Dec | Trees cast only where a shadow can be seen (`shadowmask`, on in Quality and Performance since 29 December) and from the light outwards (`casterorder`, off): the same shadows with 0.44 and 0.22 of the leaf pixels in CR2, by estimate 1.4 and 0.7 ms instead of 3.2; not measured on the console yet (CONSOLE_TESTING.md) | |
| 28 Dec | When a picture has more plants than the buffers hold, a far shadow is left out and no longer every tree (CR2 in Original) (VEGETATION.md) | |
| 28 Dec | Soft shadow on grass in Quality (`grasssoft`) | |
| 28 Dec | The white lines of the camps are no longer pale violet at night: the headlights lit them far beside the beam (VEHICLE_EFFECTS.md, "Headlight beams") | |
| 28 Dec | The headlights are as bright as in Original in Performance and Quality (`headgain` 100 instead of 70; VEHICLE_EFFECTS.md) | |
| 28 Dec | Bushes and grass in the headlights in Quality (`headplants`); 0.5 ms on the console at Crater Lake at 22:00, off in Performance (VEHICLE_EFFECTS.md) | |
| 28 Dec | Lorries and flags in the headlights are no longer yellow when the low sun shines on them (LIGHTING.md) | |
| 28 Dec | Mud and dirt on the screen cost a third to a half less work a pixel by count, with the same look: white paint behind them stays white. They had made CR20 0.95 ms dearer a picture with 5 or more spots; the new form is not measured on the console yet (VEHICLE_EFFECTS.md) | |
| 28 Dec | Each draw can copy only those vertex registers that its program reads (`regmask`, off): in CR57 292 KB a picture instead of 970, same picture; meant to shorten the submit thread, not measured on the console yet (BACKEND.md, "State blocks and uniform upload") | |
| 29 Dec | Several switches can be measured in one drive (`flip` lines of a pose list, `tools/flip_report.py`): two drives instead of a pair of runs for each switch (CONSOLE_TESTING.md, "Several switches in one drive"); not tried on the console yet | |
| 29 Dec | No picture of 160 to 195 ms any more where the glow round the horizon first appears in a race: its targets and programs are made while the game loads; seen twice in race 57 on the console, the cure not measured there yet ([LIGHTING.md](LIGHTING.md), "Horizon glow") | |
| 28 Dec | Ground behind the deck of a bridge can be left out (`landhide`; off again the same evening, because the wait for it slows race 57): in CR20 18,100 triangles a picture on the bridge; on the console 1.7 and 0.9 ms less of the chip's time in the race, 2 ms more on the processor; `wallquick`, `wallsize` and `wallrest` (off) are to take most of that away: in Vita3K the walls cost 0.5 ms instead of 2.9, not measured on the console yet (WORLD_OBJECTS.md, "Fewer draws") | |
| 28 Dec | Shadow map of the first slice in Quality has 512 rows as in Performance (`shadowrows`, was 768): no shadow lost at 11 places, edges move by a few pixels; on the console in CR20 0.8 ms less for the map and 0.35 ms for its soft copy, 0.61 +- 0.35 ms in the whole picture and 1.25 in the slowest 5 % (two runs against four; LIGHTING.md) | |
| 28 Dec | The player's vehicle and driver cast their shadow with a third to a half of their triangles in Performance and Quality (`coarseshadow` 20): same shadow at 21:00 with bikes, quad, buggy and car; on the console 0.7 and 1.4 ms less in CR20, 1.1 in CR3, 0.4 more in CR57 (LIGHTING.md) | |
| 28 Dec | Objects can be tested with their box after their sphere before they are drawn or cast a shadow (`boxcull`, off): in CR20 3,000 triangles a picture less and 1,900 in the shadow map; no clear gain on the console, so it stays off (WORLD_OBJECTS.md, "Fewer draws") | |
| 29 Dec | Great objects are drawn and cast their shadow in pieces (`cutbig` 1 shadow, 2 picture, 3 both; 3 in Performance and Quality, 0 in Original): in CR20 6,700 triangles a picture less in the shadow map and in CR20 and CR57 5,000 to 7,000 in the picture by count; not measured on the console yet (WORLD_OBJECTS.md, "Fewer draws") | |
| 28 Dec | Jumps: while a place is filled behind black, the plants go before the ground (`plantsfirst`); a model of the three cores says 1 to 2 s less per jump, not measured yet | |
| 28 Dec | Start: the records of trees and bushes are read from the card in blocks of 32 KiB (`plantblocks`), 47 reads instead of 599 for the same bytes in memory; the time on the console is not measured yet | |
| 28 Dec | Start: until the garage is there, the thread that reads the ground waits with its reads for those of the vehicles (`garagefirst`); no difference in the emulator, whose disk is fast, and not measured on the console yet | |
| 28 Dec | Start: the water of the first menu picture is made beside sectors, ground and plants (`waterahead`): that picture 0.2 s instead of 3.1 in the emulator, where the water took 2.6 s of it; not measured on the console yet (2.3 s there) | |
| 28 Dec | Start: shader programs of the list that are in no pack no longer hold up everything else. 14 of them had cost the console 6.4 s (`world` 51.6 instead of 45.2 s); they now get 0.3 s, and names there is no program for leave the list. The repaired start is not measured on the console yet | |
| 28 Dec | Only the part of the sky dome in view can be drawn (`skysectors`, off): 1,624 instead of 9,216 triangles from a car, same sky; by estimate 0.35 ms where the picture waits for vertices, not measured on the console yet (LIGHTING.md) | |
| 28 Dec | Triangles of vehicles, riders and objects can be sorted so that the chip works on fewer vertices twice (`triorder`, off): 8 % fewer vertex instructions in CR20 and CR3, 4 % in CR57 by count, same picture; a second switch for the ground (`groundstrips`, off). Not measured on the console yet (WORLD_OBJECTS.md, "Fewer draws") | |
| 28 Dec | The haze of a vehicle and its rider can come from its middle and a slope instead of from every vertex (`carhaze`, off): 5.2, 5.1 and 3.8 million vertex instructions fewer a picture in CR20, CR3 and CR57 by count, by estimate 2.1, 2.0 and 1.5 ms where the picture waits for vertices, not measured ([LIGHTING.md](LIGHTING.md)) | |
| 28 Dec | Riders, flags and banners with four bones can blend the bone matrices first and move each vertex once (`skinblend`, off): 176 of 455 instructions a vertex less, same picture; by count 1.2 million a picture in CR20 and 1.7 in CR3, by estimate 0.5 and 0.7 ms, not measured on the console yet ([WORLD_OBJECTS.md](WORLD_OBJECTS.md), "Fewer draws") | |
| 28 Dec | Fires and large smoke are no longer missing where many small smokes burn (CRATER OF THE MOON in Original and Quality): the largest effects on the picture get the draws, and they come and go within eight pictures (`partplaces`, VEHICLE_EFFECTS.md) | |
| 28 Dec | No props where dunes raise the ground by more than a metre, as in the original: the board west of the Sand Dunes camp is gone, about 0.9 % of all props with it, solid shapes included (`propdunes`, PROPS.md) | |
| 28 Dec | Into a race: a race that gives the player another vehicle loads only that one, a restart none, and a restart keeps the pictures of the result pages. Expected from the logs: 0.9 s less into such a race, about 2 s of 3.9 s at its restart; not measured on the console yet. `JUMPPARTS` in the log says where the time of a jump goes | |
| 28 Dec | Into a race: `plantsahead 1` (off) makes the plants of the new place beside the loading of its sectors. In the emulator 405 to 414 tiles were ready before they were needed and 35 to 37 were made again because the camera stood 35 to 43 m from the expected place; not measured on the console yet. The log also splits the upload of the sectors by kind | |
| 28 Dec | Into a race: the draw lists of the archives look through each group of a prop once, not for every copy, and find equal vertices of shadow casters without memory of their own for each index. The lists are the same byte for byte; in the emulator `lists` fell from 3652 to 981 ms (CR57), 1197 to 448 (CR3), 846 to 336 (CR20). The memory for it is at most 13 KiB in these places and goes back with each archive. `plantsahead` now knows the first camera of a race: no tile is made again. Not measured on the console yet | |
| 28 Dec | "Go free ride" from the Damocles challenge gives the player's own vehicle back, as in the original (0x0062BA30). After every other race the race's vehicle stays, there too | |
| 28 Dec | Three small savings while loading. The console at the start leaves out `Param/VehiclesParam.tsc` (56,000 lines that do nothing there, read again for the vehicles anyway): `console` in the `boot` line fell from 879 to 1031 ms to 234 to 275 in the emulator. The CRCs of the livery names are made once, not for every vehicle. The holes of a texture (`casterholes`) are counted only with the switch on, and never for one without holes: on in Performance and Quality, off in Original. Not measured on the console yet | |
| 28 Dec | Into a race: the meshes of a vehicle are put together with plain tables of vertex numbers instead of a hash map per index. All 78 vehicles in 4 LODs and 12 liveries are the same byte for byte; on the Mac this step takes about half the time. The log line `SECTORS: archives read again` counts what the archives of a place read although it is there already: 32 of 265 textures and 3 of 116 meshes for CR57, 66 ms over all threads in the emulator. Not measured on the console yet | |
| 28 Dec | Strong wind carries leaves, branches and dust as in the original, in thirteen career races and in free ride where the map has wind; before, the port had none of it (`winddust`, [LIGHTING.md](LIGHTING.md), "What the wind carries"). Not measured on the console | |
| 28 Dec | The exhaust throws one thin spark a pipe at a gear change, as in the original, instead of a burst of thick white streaks ([VEHICLE_EFFECTS.md](VEHICLE_EFFECTS.md), "Sparks") | |
| 28 Dec | Weather of the races as in the running PC game, compared for all 262: no downpour and blue haze in CR47, wind of the place in 40 career races, no tornado in CR55 (LIGHTING.md, "Weather of the races") | |
| 28 Dec | Grass as high as in the original on hard ground, up to twice as high as before; the height followed the wrong value of the ground ([VEGETATION.md](VEGETATION.md), "Grass"). Not measured on the console | |
| 28 Dec | Roads by day as bright as in the original in Quality (`groundext`: an interpolator cut the extinction off at 1), with the sun mirrored in the tarmac (`groundgloss`); the bloom round the sun reaches trees at the picture's edge (LIGHTING.md); time on the console not measured | |
| 29 Dec | The blur towards the edges behind the pause menu and the results page, as in the original, in Performance and Quality (`menublur`, [MENUS.md](MENUS.md)); on the console the pause menu and the results page stay at 30 pictures a second with it | |
| 29 Dec | A view distance by size (`objfar`, `objfarpx`; PROPS.md), so that the flags of a camp stay in sight beyond 300 m in Performance. Off in all modes: time on the console not measured | |
| 29 Dec | The game goes straight into the menu: intro, title picture with LOADING, and the menu opens by itself as soon as it is ready, with a fade of 0.3 s. No button is needed. A button held from the intro chooses nothing there. The film for a title nobody touches has no place any more. In the emulator the menu is there 1.1 to 1.3 s after the title; not measured on the console yet | |
| 29 Dec | A new game opens its menu as fast as one with a save; the world loads behind it. The film of the first zone comes when the player first goes into the free ride or back to the camp; the film of any zone that finds no memory comes at the next arrival there; and the tutorial pop-ups work while the world loads. On the console (e11, 29 Dec): title 26.8 s after the launch with the intro film (22.8 s), menu usable at 32.9 s, world there at 63.7 s | |
| 29 Dec | A switch for the far trees Performance leaves out (`treedense`, [VEGETATION.md](VEGETATION.md)), off in all modes: time on the console not measured. Why road lines are too grey in Performance: not the paint but the cut extinction, cured by `groundext 1` (LIGHTING.md). The sky towards the sun is right in races too (CR1 and CR24 against the PC) | |
| 29 Dec | The film of a zone keeps its sound when main memory is short after a race: its threads and its sound port are taken before its pictures, which leave 1 MiB free ([MENUS.md](MENUS.md), "Films"). Seen on the console before: 7 MiB free, one film silent and one not shown. The fix is not yet repeated there | |
| 29 Dec | Knocked-over stands cost the simulation less: fewer contacts, no waking of whole piles by one trembling piece, sooner at rest (`loosesave`, [VEHICLE_DYNAMICS.md](VEHICLE_DYNAMICS.md)). Steps above 800,000 instructions in CR57 on the Mac: 4 of 1,000 instead of 39. Not measured on the console yet | |
| 29 Dec | Three switches on after the console measured them (flip drives in CR57, CR20 and CR3): only the vertex registers a program reads are copied (`regmask`, 0.9 to 1.7 ms less of the processor) and the haze of vehicles comes from their middle (`carhaze`, 0.6 to 1.3 ms less of the chip) in Performance and Quality; roads by day as bright as in Quality in Performance too (`groundext`, no cost found). Numbers: [CONSOLE_TESTING.md](CONSOLE_TESTING.md), "Several switches in one drive". Riders' blended matrix (`skinblend`) stays off. Whole races with the new presets not driven yet | |
| 29 Dec | A switch chooses the placed objects of a view and of the shadow from a small table instead of looking at all 930 (`worldsearch`, on in Performance and Quality, [CONSOLE_TESTING.md](CONSOLE_TESTING.md), "World objects chosen from a small table"): same picture, in Vita3K 0.4 ms less of the processor a picture. Not measured on the console yet | |
| 29 Dec | A switch lets a draw that was asked before take its programs, flags and textures from a table instead of choosing them anew (`drawmemo`, on in Performance and Quality, [CONSOLE_TESTING.md](CONSOLE_TESTING.md), "Draws that were asked before"): 95 % of the draws of CR57. On the console 2.6 ms less of the submit thread there in Quality; a whole race with it and `worldsearch`: 98.4 % of the pictures on time instead of 92 | |
| 29 Dec | A switch lets the worker write the roads of the small map straight into the 2D batch instead of leaving the copy to the game thread (`hudwrite`, on in Performance and Quality, [CONSOLE_TESTING.md](CONSOLE_TESTING.md), "The roads of the small map written once"). Not measured on the console yet | |
| 29 Dec | The batches of world objects take twice the vertices per archive (`batchkb` 4096) and lie in video memory, their lists in a smaller buffer ([WORLD_OBJECTS.md](WORLD_OBJECTS.md), "Batches"): in CR57, CR3 and CR20 7, 2 and 5 draws a picture fewer in Quality, and through twelve races in a row in Vita3K the tightest one (CR1) keeps 17.4 MiB of main memory free instead of 10.2, with 10 MiB less video memory (20 MiB left). Not measured on the console yet | |
| 29 Dec | A switch lets plants and ground bring their tiles up to date before the game waits for the submit thread (`tileahead`, on in Performance and Quality, [CONSOLE_TESTING.md](CONSOLE_TESTING.md), "Tiles before the wait"): on the console 1.5 ms less of the processor in CR57, 1.8 in CR3, 1.2 in CR57 in Quality | |
| 29 Dec | Whole races on the console with everything above (wave e12, `c050a5ad`), pictures on time, two numbers are two runs. Performance: CR57 97.9 / 97.9 %, CR20 96.6 / 96.8, CR3 96.8, CR9 99.6. Quality: CR57 92.1 / 92.4, CR20 92.8 / 91.4. In the slowest second 23.4 to 28.5 pictures | `c050a5ad` |
| 29 Dec | Start and loading on the console (wave e11, `2054eee2`): world of the first camp after 41.1 s, 42.6 without `plantsfirst` or `plantblocks`, the same without `waterahead`; without `garagefirst` 40.6, but the garage comes at 20.0 s instead of 17.4. Race 57 loads in 19.1 s, race 20 in 12.7; a restart takes 3.3 and 2.8 s; a race left is black for 0.3 to 0.7 s | `2054eee2` |
| 29 Dec | Race music and My Music on the console (wave e11): 3.1 to 3.7 % of a core for the race music, no part missing; all six formats of My Music play. Nobody has listened to it there yet | `2054eee2` |
| 29 Dec | Ground behind the deck of the bridge in CR20 is left out by itself where the graphics chip is the limit (`landhide` 3, on in Performance and Quality; WORLD_OBJECTS.md, "Ground behind great things"): replayed on ten races of the console, on in 90 to 95 % of CR20 and next to never in CR57; 1.0 to 1.4 ms of the chip expected there, not driven on the console yet | |
| 29 Dec | Objects behind the deck of the bridge in CR20 can be left out like the ground (`thinghide`, on in Performance and Quality: 1.0 +-0.7 ms less of the chip on the console; WORLD_OBJECTS.md): 3,364 triangles less there on average in Vita3K | |
| 29 Dec | Only the part of the sky dome in view is drawn in Performance (`skysectors` 1): 0.36 +- 0.25 ms of the chip less in CR20, measured on the console in a flip drive; same sky (LIGHTING.md) | |
| 29 Dec | The glow round the horizon is left out where it would add less than one level of 255 (`hglowleast` 10), and its last pass covers only the rows laid over (`hglowrows`): in CR20 and CR3 its passes fall away in about 40 % of the pictures, some 1 ms of the chip each by estimate; not driven on the console yet (LIGHTING.md) | |
| 29 Dec | Halls and containers from 8 m radius on hide the ground and the objects behind them too, before only things of 30 m and more (`wallradius` 8): 4,500 triangles of ground less in CR57 in Vita3K, at most 117 KiB more memory. On the console no gain of the chip and more waiting for the workers, so it is 30 again in all modes (WORLD_OBJECTS.md) | |
| 29 Dec | An opponent that keeps its line in a step no longer works out the narrowed path that nothing reads. Races 57, 20 and 3 on the Mac: the same bits in every step. Not counted on in late pictures: the game waits for the submit thread after the simulation | |
| 29 Dec | `landhide` 3 never came on on the console (wave e13a): the rule took the wait for the display for work of the processor. Mended; the measured race replayed: on in 98 % of the pictures of CR20 Quality, not driven again yet (WORLD_OBJECTS.md) | |
| 29 Dec | The parts of world objects follow a load that lasts (`objauto`, on in Performance and Quality; [CONSOLE_TESTING.md](CONSOLE_TESTING.md), "The parts of objects"): coarser ones from 50 % of the original's distances, from 35 when the picture has been smaller for a while; 25 only on request (`objautoleast`), there a hall in CR57 loses its windows. Models whose coarser part has lost its gloss or has clearly another colour keep the finer one, for up to 2,200 triangles a picture (`keeplook`): without it the fire engines in CR20 turned dark and the trusses of its bridge green. It slides over 8 s a step. Replayed on 13 races of the console: one or two slides in a race, none back. Not driven on the console yet | |
| 29 Dec | The player's vehicle casts its shadow with a coarser level of the game's own data (`carcaster` 3, on in Performance and Quality; [LIGHTING.md](LIGHTING.md)): 2,200 triangles instead of 5,000 to 8,000, 630 KiB less memory on average. Same shadow to the eye on five of six vehicles looked at; on the truck with a low sun some light falls into the cab. Not measured on the console | |
| 29 Dec | A switch lets things of 600 triangles or more fade out at a larger size on the screen than the rest (`objheavypx`, 6 in Performance and Quality; [PROPS.md](PROPS.md), "Left out by size"), so that far scrap cars go and barriers, arrow boards and guard rails stay: 2,300 triangles a picture less in race 20 by a count on the computer. Not measured on the console | |
| 29 Dec | The gaps between ground tiles of two sizes, through which far ground or the sky showed, are closed (`groundedges`, on in all modes, [CONSOLE_TESTING.md](CONSOLE_TESTING.md), "Gaps between tiles of two sizes"): tiles hang a wall from their edge; 227 pixels a picture before, 0 after, for 500 triangles, counted on the Mac. Not measured on the console | |
| 29 Dec | Ground behind hills is looked for in 3 x 3 pieces of a block (`hillpieces` 3, off again: on the console no gain of the chip and 1.5 ms more for the worker; [CONSOLE_TESTING.md](CONSOLE_TESTING.md), "Ground behind hills in pieces"): 3,000 to 8,400 triangles less a picture, counted on the Mac from 124 cameras of the console; the search costs a quarter of what its first version did on top (counted); no block left out can be seen over the ground, but more sky shows through the gaps between tile sizes (`groundedges` closes them). Not measured on the console, not yet seen in the emulator | |
| 29 Dec | Two switches, on in all modes, against the slow seconds of the processor at the start of CR3: `fminf` and `fmaxf` take one comparison instead of the 45 instructions of the C library, for the whole program (`fastmin`), and smoke outside the picture is neither fitted nor drawn (`partsave`, 45 % of the quads there) ([CONSOLE_TESTING.md](CONSOLE_TESTING.md), "The smaller of two numbers in one comparison", "Smoke outside the picture"). Same picture. On the console 0.5 and 0.4 ms of the processor over CR3 | |
| 29 Dec | The other functions of the C library and the divisions were counted at the slow places of CR3, CR20 and CR57. Two places were worth it: the plants look for their tiles without 2,600 divisions a picture (`ringstep`) and the ground without 1,600 (`groundfind`), both on in all modes ([CONSOLE_TESTING.md](CONSOLE_TESTING.md), "Tiles of the plants found without a division" and the entry after it). The thread of the props walks through its cells with `ringstep` too, 5,200 divisions a picture less beside the game. Same tiles and props in the same order. On the console no gain could be shown in CR20 | |
| 29 Dec | The dust of the wind no longer ends in a straight line on the ground ([LIGHTING.md](LIGHTING.md), "What the wind carries"): the processor thins each puff towards the ground, as the original does with the depth of the picture, which the port does not have at that moment. In all modes, no shader changed. Seen gone in CR3 and CR8, Performance and Quality, at 67 %, in part at 100 %. Pixels under the dust at 20 m/s of wind, computed on the Mac: Performance 0.60 screens before, 0.37 to 0.40 after, Quality 0.83 and 0.51 to 0.55. At buildings, bridges and vehicles it still ends hard. `run_host_tests.sh` built `wind_tank_test` but never ran it; now it does. Not measured on the console | |
| 29 Dec | The bed of a lake with opaque water stays away in Performance and Quality (`lakebed` with `lakelid`; [CONSOLE_TESTING.md](CONSOLE_TESTING.md), "The bed of a lake"): it is why CR20 is slowest on its bridge, 19,000 to 24,000 of 57,000 to 61,000 triangles of ground and water there, counted on the Mac; no pixel of it can be seen from 169 cameras. On the console 1.5 ms of the chip over CR20, 2.0 at the bridge | |
| 29 Dec | One row Graphics for races and free ride together, Quality by default, in place of QUALITY IN RACES, with two lines that say what Quality and Performance mean; a save with the old default becomes Quality ([MENUS](MENUS.md)) | |
| 29 Dec | Wheel tracks lie in the vehicle's shadow again in Performance and Quality ([VEHICLE_EFFECTS.md](VEHICLE_EFFECTS.md)): they were drawn without it (`blendshadow 0`) and shone as pale strips beside the wheels, seen in CR3. No shader changed. An older measurement on the console gave the shadow of the tracks 0.2 ms of the chip in CR2; not measured again | |
| 29 Dec | Less green in the light of the sun by day: at the first camp at 18:30 the left side had a green cast (`hglowgreen` 90, on in Performance and Quality; [LIGHTING.md](LIGHTING.md), "No green light"). With `hglowdaymost` 15 the amount on the ground there comes near the original's too (chosen from pictures); the sunlit ground of CR20, CR3 and CR57 loses 2 to 9 of 255 in red and stays more golden than in Original. Switching Graphics in a pause also reads the shader programs of the other choice at once | |
| 29 Dec | The sun behind camp smoke is no longer a hard yellow or magenta disc by day (`suntone` 5; [LIGHTING.md](LIGHTING.md), "The disc without its blue"). Seen in Vita3K, not on the console | |
| 29 Dec | The light of the sun by day no longer jumps between two states in the dark corners of the picture (`hglowundo` 1; [LIGHTING.md](LIGHTING.md), "It no longer jumps between two states there"). Two shader programs changed. Seen in Vita3K, not on the console | |
| 29 Dec | The opaque lake of Performance and Quality has the foam of the original at its shores (`lakefoam`, chosen from pictures; on the console 0.9 to 2.8 ms of the chip where it fills much of the picture; [LIGHTING.md](LIGHTING.md), "Foam at the shores of the cheap lake"): the vertices carry the depth of the water. 16 or 18 instructions more a pixel on tiles with shallow water, and one texture read. It needs two new shader programs | |
| 29 Dec | Flags and trees before a low sun no longer turn green: a strong glow keeps its orange where it is cut (first camp at 21:00: flag 179/168/47 before, 179/122/43 now, Original 162/114/38; LIGHTING.md, `hglowhue`); seen on the console: the area round the flag 185/172/58 before, 185/136/54 now | |
| 29 Dec | The glow at Crater Lake in the morning is no longer far too strong: whether a hill covers the sun is asked of the real ground, not of the height map, which has a hill where the camp lies (8:00: mean error to Original 18.1 before, 9.2 now; LIGHTING.md, `hglowground`); not measured on the console | |
| 29 Dec | The film over the way back onto the track no longer stops the graphics chip: the soft shadow of its black sheet is 18 layers over the whole picture, which the program of the lit world drew (CR36 on the console: up to 142 ms for a picture). It now goes through the plain colour program of the 2D (`putbackflat`, on in all modes; [VEHICLE_DYNAMICS.md](VEHICLE_DYNAMICS.md), "The film over the way back"). Same picture in Vita3K; confirmed on the console on 30 December (below) |
| 29 Dec | The first grass of a race no longer waits for the submit thread: its two buffers took a lock at their first tile, which in CR50 on the console came during the race ("FAIL submit thread: LockVertexBuffer", twice). The buffers of plants and ground are now ready for it from the start ([CONSOLE_TESTING.md](CONSOLE_TESTING.md), "Tiles before the wait"). Both lines come in Vita3K before, none after | |
| 30 Dec | A camp that comes near while driving no longer stops the picture (162 ms in CR5 and 151 in CR13 on the console): the last uncut calls of its upload are cut, moved to the thread that reads it, or gone ([CONSOLE_TESTING.md](CONSOLE_TESTING.md), "An archive in pieces"). In Vita3K the longest call is 1.7 to 2.7 ms instead of 32 to 48, the camp is there a little sooner, with the same content. It never waits more than 30 pictures for a block of memory that does not come, and only its own large pieces take the block kept ready. Confirmed on the console on 30 December (below) | |
| 30 Dec | All 72 career races on the console, the first 90 s of each in Quality: 29.8 pictures a second on average, 99.1 % on time, none below 95 %; the slowest second is 27 or more in 59 races and below 25 in six ([CONSOLE_TESTING.md](CONSOLE_TESTING.md), "All 72 career races") | `eb80b39f` |
| 30 Dec | Two causes of single long pictures in races are taken on: the signs of far gates (25 to 66 ms in CR22, CR38 and CR41 on the console), and the first rain or snow of a race (23 to 60 ms in five races). Details in [CONSOLE_TESTING.md](CONSOLE_TESTING.md), "Single long pictures of wave e14". On the console the first is gone, the second only after a fresh start (below) | |
| 30 Dec | 58 minutes on the console without a new start, 16 races: no crash, no block refused, the last races as fast as the first ([CONSOLE_TESTING.md](CONSOLE_TESTING.md), "Races in a row") | `4464d413` |
| 30 Dec | 16 races of the survey driven again on the console, Quality: the film over the way back and a large camp that comes near no longer stop the picture, no second below 26 pictures ([CONSOLE_TESTING.md](CONSOLE_TESTING.md), "After the repairs") | `9a7463e5` |
| 30 Dec | The option RADIO VOICES is gone: the files it played are not messages of FUEL (GAME_AUDIO.md). The in-game run has 78 checks (79 before; the one removed counted these files) | |
| 30 Dec | Our own music is as loud as the game's: races at -10 LUFS on average instead of -18.7 (the game's race tracks -8.7), Free Ride at -13.5 instead of -16.7 (`freeride.wav` -15.1), with a limiter that looks 4 ms ahead; the packs are unchanged ([PROCEDURAL_MUSIC.md](PROCEDURAL_MUSIC.md#as-loud-as-the-games-music), [RACE_MUSIC.md](RACE_MUSIC.md#loudness)). Played on the console the same day and found right by ear; what it costs there is not measured | `e3a1a5a1` |

## What the console said later

For entries above that end with "not measured on the console". Details: [CONSOLE_TESTING.md](CONSOLE_TESTING.md). Milliseconds a picture, new less old; of 29 December where no other date is given.

| What | On the console |
|---|---|
| `regmask` | 0.9 to 1.7 ms less of the processor in CR57, CR3 and CR20 |
| `carhaze` | 0.6 to 1.3 ms less of the chip there |
| `tileahead` | 1.2 to 1.8 ms less of the processor in CR57 and CR3 |
| `drawmemo` | 2.6 ms less of the submit thread, 2.1 of the processor in CR57 in Quality |
| `worldsearch` | 1.1 ms less of the processor in CR57 in Quality |
| `lakebed` | 1.5 ms less of the chip in CR20 |
| `thinghide` | 1.0 +-0.7 ms less of the chip in CR20 |
| `hglowleast` | 0.7 ms less of the chip in CR20, 0.6 in CR3 |
| `fastmin`, `partsave` | 0.5 and 0.4 ms less of the processor in CR3 |
| `skysectors` | 0.4 ms less of the chip in CR20 in Performance |
| `skinblend` | 0.4 ms less of the chip in CR3, nothing in CR57 and CR20; off |
| `landhide` 3 | works: used in 98 % of the pictures of CR20, 71 % in CR3, 35 % in CR57 (Quality) |
| `objauto` | works: one slide in each of the three races |
| `lakefoam` | costs 0.9 to 2.8 ms of the chip where it is in view |
| `hglowdaybloom` | costs 1.7 ms of the chip in CR24, 0.3 to 0.8 in CR56 (Performance) |
| `hglowrows`, `ringstep`, `groundfind`, `objheavypx`, `batchvideo`, `hglowground`, `hglowdaysky`, `casterorder`, `groundext` | no difference shown |
| `hillpieces` 3, `wallradius` 8 | no gain, more work for the workers; off |
| `shadowmask` | the wait for the plants' worker and the pictures of 163 to 195 ms are gone |
| `gpuspare` | the cause is confirmed: a new block of 2 MiB of main memory takes 21 ms to over a second, now beside the game |
| `campslices` | holds in CR54 (longest call 3.7 ms); for the two large camps of CR5 and CR13 since the repair of 30 December: longest call 20.4 and 5.0 ms instead of 128 and 138, longest picture of the race 59 and 53 ms instead of 162 and 151 (`9a7463e5`) |
| `putbackflat` | the chip takes at most 49.5 ms a picture under the film in CR36 and 44.0 in CR61, instead of 142 and 122 (`9a7463e5`, 30 December) |
| signs of far gates | gone from the long pictures of CR22: longest 53 ms instead of 71 (`4464d413`, 30 December) |
| first rain or snow in small steps | only while video memory has room: CR28 51 ms instead of 78 after a fresh start, but one picture of 63 ms in a long session (`4464d413`, 30 December) |
| `leavecamps`, `leavefirst` | 16 races in one session of 58 minutes, no block refused (`4464d413`, 30 December) |
| first grass, the lock of its buffers | the line "FAIL submit thread" is gone in CR31, 33, 39, 42, 50 and 51 (`9a7463e5`, 30 December) |
| sound of a zone's film after a race | there, by the log |
| start straight into the menu, the shorter start | menu after 10 s, world after 41 without the film; a race loads in 13 to 19 s, a restart takes about 3 |

## Not measured on the console

- **To look at:** camps at 22:00 (`nightless`), the sun disc behind smoke and the steady light by day (`suntone`, `hglowundo`), Crater Lake in the morning in motion, the tornado, the scenery that
  falls in races 9, 36 and 54, the sand storm and the wind's dust from close by.
- **To measure:** the film over the way back in CR68 (`putbackflat`; no put-back there in the drive of 30 December), a session of several hours (the arena of the heap still grew a little after 58 minutes), a ride at 22:00 with today's build, loading times of the races with the
  final build, Performance in more races than CR57, CR20, CR2 and CR13, and whether a jump to the first camp shows the two long pictures the test had there (0.8 and 2.25 s; [CONSOLE_TESTING.md](CONSOLE_TESTING.md), "Races in a row").
- **Driven in whole races, but not measured alone:** `cutbig`, `carcaster`, `hudwrite`, `groundedges`, `loosesave`, `winddust`, `farshade`, `fartrees`, `groundrock`, `groundgloss`.
- **Off, never measured:** `treedense`, `objfar`, `plantsahead` (its pairs so far compared nothing).
- **To listen to:** the new loudness of the procedural music beside the game's, and My Music; Diesel has not run on the console at all.
- **The guide's way:** the whole game folder over USB with VitaShell on an empty card, and the small VPK without any music pack.

## Console, evening of 23 December

PCH-2000 at 444/222/222/166 MHz, which the game sets itself. Older numbers: `CONSOLE_TESTING.md`, "Wave H4 Results"; how to measure: the
same page, "Next hardware wave: open checks".

**Fast shaders** (Performance, mean GPU time): own programs for ground, objects and vehicles with a soft shadow, then a shorter fade
between the ground layers.

| View | Before | New shaders | Shorter fade |
|---|---|---|---|
| `west` | 54.9 ms | 36.2 ms | 29.2 ms |
| crates | 52.5 ms | 33.1 ms | 27.4 ms |

**Test drives without vsync** (Performance, median frame time). "Final" has the own dust shader, the distant forest and the faint mist.
These drives hardly move and advance the game by 1/60 s per frame: good for comparing builds, no proof of 30 fps.

| | Before (`801bc96`) | Fast shaders | Final |
|---|---|---|---|
| Race | 47.9 ms | 29.6 ms | 28.5 ms |
| Camp | 52.0 ms | 25.9 ms | 24.9 ms |
| Fast drive | 47.7 ms | 31.1 ms | 29.7 ms |
| Off the route | 46.8 ms | 24.9 ms | 25.7 ms |
| Free drive | 55.8 ms | 29.1 ms | 27.6 ms |

**In real time with vsync** (Performance, `pace` 2): share of pictures shown for exactly two blanks, that is 30 a second. Goal: 99 %, none
over 100 ms.

| Run (`runs/console/perf_h4/`) | Road | Camp | First 15 s of a race |
|---|---|---|---|
| `packed1`, 22:04 | 99.8 % | 99.6 % | 98.4 % |
| `n_pace2a`, 22:13 | 99.9 % | 99.8 % | 98.4 % |

Road and camp each have one picture of 250 to 330 ms, so the second half of the goal is not met there. The race start misses the 99 %.
A whole race has not been proven on the console.

**Settings compared** (`switch1`, 21:40, changing the quality in the running game): Performance 33.4 ms, Balanced 63 to 76 ms, Original 153
to 172 ms a frame. A change takes 2 to 7 s; the first change to Balanced took 95 s and the first to Original 14 s.

**Delay from the pad to the screen:** about 100 ms with `pace` 2.

**Starting the game** takes about 62 s on the console, 45.6 s of it for the terrain from `USA1.DPC`. Goal: under 15 s.

## Console, night of 24 December: whole races

In real time with vsync, Performance, 444 MHz, from the start to the finish. Details, slow places and method: `CONSOLE_TESTING.md`.

| | CR1, `67768bd` | CR2, `67768bd` | CR2, `c91c045` (cheaper dust) |
|---|---|---|---|
| Pictures at 33.3 ms (23 Dec, `e72b28f`: CR1 89.4 %, CR2 54.3 %) | **99.2 %** | 93.6 % | **94.8 %** |
| at 50 ms | 22 | 385 | 287 |
| longer | 2 of 66.7 ms | none | 1 of 66.7 ms, 1 of about 117 ms |
| GPU median / 95 % | 31.8 / 35.1 ms | 33.4 / 39.3 ms | 32.7 / 39.3 ms |
| CPU median / 95 % | 22.7 / 29.4 ms | 24.5 / 31.6 ms | 23.0 / 29.6 ms |

- Goal: 98 % at 33.3 ms, the rest at 50 ms. CR1 meets it except for two pictures, CR2 does not yet.
- The slow pictures of CR2 have many wheel tracks on the ground (1,591 against 896 on average) and a water splash on the screen (its copy
  of the picture costs about 1.7 ms). The number of vehicles nearby makes no difference.
- The cheaper dust halved the number of dust pieces but gained only 0.4 ms at the median and nothing in the slow pictures. The opponents race
  differently every time, so two whole races compare only roughly.
- Not explained: the picture of about 117 ms (97.7 s; the game itself ran only 26 ms), and every 15th picture is about 3 ms slower on the GPU
  right before a 4.6 ms streaming step of the game.
- The race display costs 0.3 to 0.4 ms, at most 1.7 ms in the first pictures.
- Heap peak 145,312 of 163,840 KiB. Delay from the pad to the screen 86 ms (CR1) and 98.5 ms (CR2).

**The three graphics modes**, same build (`c91c045`), mean time of a picture. Pictures side by side with the PC:
`~/Projects/vita3k/runs/console/perf_h4/sheets/modes_now.png`.

| View | Performance | Balanced | Original |
|---|---|---|---|
| `west`, day | 33.2 ms | 71.6 ms | 172 ms |
| `east`, day | 33.6 ms | 59.6 ms | 149 ms |
| `spawn` | 33.6 ms | 60.5 ms | 157 ms |
| `west`, 22:00 | 33.4 ms | 73.9 ms | 172 ms |
| CR1, 6 s after the start | 33.5 ms | 89.1 ms | 211 ms |
| CR2, 6 s after the start | 34.0 ms | 86.8 ms | 285 ms |

## Console, 24 December: whole races, later builds

In real time with vsync, share of the pictures at 33.3 ms. Goal in Performance: 98 %, the rest at 50 ms.

| Build | CR1 | CR2 | |
|---|---|---|---|
| `c2392d9` | 99.5 / 99.8 % | 98.3 / 98.1 % | share met; four longer pictures in about 18,300 |
| `472debb` | 99.4 % | **97.6 / 97.3 / 97.1 %** | CR2 misses the goal |
| `472debb`, `dustoct 1` | - | 97.6 % | does not help, stays 0 |
| `f77001d`, Quality | - | 82 to 83 % | never above 50 ms but for single pictures |
| `f77001d`, Quality at a fixed 75 % size | - | 99.6 % | GPU 35.5 -> 29.3 ms |

As average pictures a second in CR2, calculated from these shares: Performance 29.6, Quality 27.6, Quality at 75 % 29.9.

- **Why CR2 got slower:** not explained by one cause. About 0.17 ms at the median came before `f77001d`, 0.76 ms at the 95 % mark after it. The water glint
  was thought to be half of that, but the last run does not confirm it (`e4f7aa7`, 5,000 pictures each, `waterglint` 0 / 1 / 2 / 0 again): median
  30.72 / 30.68 / 30.77 / 30.72 ms, 95 % 37.12 / 37.49 / 37.68 / 37.29 ms. Without the glint the 95 % mark is as high as before. Also ruled out: the
  river, the splash, the HUD, premultiplied colours, video memory. The way to the goal is automatic resolution, not more searching.
- **Water in view** (`535201b` -> `472debb`, GPU): river 0.20 -> 2.98 ms, puddle 5.34 -> 6.72 ms, lake 0.61 -> 1.02 ms by day. The cheaper glint
  is in `e4f7aa7`; the river stays as it is, a cheaper one is visibly worse.
- **HUD** in CR2: 0.83 ms of GPU time.
- **Start** (`8e284d7`): title after 6 to 7 s, camp after 55 to 57 s. **Jumps** (`f77001d`): race 17.4 s, camp 9.5 s, heliport 14.5 s, of which 3.8 to
  5.2 s with a standing picture after the load.
- **Generated music** (`472debb`, option on): 4.5 % of a core; 139 underruns in each of two drives (repair below).
- **Fourth core:** gave our threads no time at all. Not used, no plugin needed.

## Tried, checked and measured since 25 December

What is open now: "Known faults and gaps" below.

Tried and dropped: bloom from the picture before, a sun card, sun glow and fog colour through the scattering constants (they do not reach the PC look).
A glow round the horizon and a golden haze round a low sun (25 December, night): set C was chosen (docs/LIGHTING.md, "Horizon glow"); on in Performance and Quality since 26 December, only where the sun is low (`hglowauto`).

Early check of `1d83ee8` in Vita3K, stopped part way: one run of 32 minutes of game time without a crash. It is no endurance proof, the script lost its way.
Heap over eight rounds of camp and race in Performance (25 December) levels off: 111.8 to 116.4 MiB in the first round, then flat; largest free block 25.5 to
28.6 MiB. Quality the same over five rounds: 111.9 to 116.3 MiB, then flat, 121.6 at most of 160; largest free block 25.3 or more. Changing the mode in the
camp, while driving and during a race works and is kept after a restart. All in the emulator.

Many places in one session (26 December). A tour of career races ended the game after 5 to 25 places: the C heap (160 MiB) was full. Every texture kept a
second copy there after it had gone to the graphics memory (about 36 MB), and the old place was let go only after part of the new one was loaded; what
was left between made the heap grow from place to place. Now a texture leaves the heap when it is uploaded and the old place goes first. All 72 career
races and 19 camps, twice in one session, in Vita3K (KiB):

| | in use | heap size | highest | free user memory, least | result |
|---|---|---|---|---|---|
| before, Performance, fifth race of the tour | 131,724 | 153,392 | 160,156 | - | ended at CR6 |
| Performance, round 1 / round 2 | up to 99,474 / 102,125 | up to 127,408 / 135,952 | 137,456 / 144,768 | 8,192 | complete |
| Quality, round 1 / round 2 | up to 99,509 / 102,135 | up to 125,240 / 134,852 | 134,988 / 142,760 | 8,192 | complete |

The highest value comes at CR10 of the second round and stays. In seven rounds of twelve places the memory in use at a place is the same each time. On the
console (26 December, `7a099fb`, Performance) 40 places in one session, 33 races and 7 jumps, ended without a crash or a refused request: at most 134,392 KiB of the
heap, 12,288 KiB of user memory free at the least.

By the afternoon of 26 December the heap held about 4.5 MiB more at every place than in that tour: the music store (2 MiB), the programs of the used-shader
list (about 2) and, only in measuring runs, a larger buffer of the speed meter (about 0.9). `archahead` adds about 2 MiB at the highest moment. The points of the roads
(9.7 MiB), the height grid (7.0) and the music store (2) now lie in the contiguous main memory, which nothing used (`bigblocks` 1). The same tour, two rounds
with the preset changing by itself, in Vita3K (KiB); the console has not run it yet:

| | heap size at the end | highest, round 1 / round 2 | contiguous memory free |
|---|---|---|---|
| before (`38dc6b5`, without `archahead`) | 141,472 | 146,548 / 152,012 | 26,624 |
| now, with `archahead` | 124,540 | 128,832 / 134,852 | 6,144 |

Work of the game thread in races (26 December). On the console the heaviest races missed 30 pictures a second because of it (CR58: 78.5 % in time). The
largest part had no name in the tables before: smoke far out of sight, simulated in every picture (CR58 8.0 ms, CR7 0.4). It now stands still until one comes
near. The poses of the drivers take less work and are computed on another thread. Same build, switches off and on, in Vita3K, whose times say nothing about
the console's (ms of the game thread a picture, without the wait for the screen, median / longest of 395):

| | off | on |
|---|---|---|
| CR58 | 10.5 / 15.8 | 5.8 / 7.9 |
| CR56 | 7.0 / 11.1 | 5.8 / 8.0 |
| CR3 | 7.5 / 10.2 | 6.2 / 8.2 |

On the console (26 December, `93ac78c`, Performance, automatic resolution, 600 pictures from the start; two launches with the order turned round for CR58, 56, 3):
share within 33.3 ms before (`8ed8803`) / switches off / on, and the processor's median off -> on:

| | before | off | on | processor, ms |
|---|---|---|---|---|
| CR58 | 78.5 % | 93.3, 93.0 % | 99.7, 99.0 % | 36 -> 21 |
| CR56 | 90.7 % | 96.2, 98.7 % | 99.7, 99.3 % | 35 -> 21 |
| CR3 | 95.8 % | 94.8, 95.5 % | 96.7, 96.5 % | 34 -> 24 |
| CR57 | 96.0 % | - | 98.7 % | 32 (on) |
| CR20 | 96.2 % | - | 96.5 % | 21 (on) |
| CR48 | 99.3 % | - | 99.3 % | 21 (on) |
| CR7 | 99.5 % | - | 99.8 % | 22 (on) |

CR3 and CR20 miss the goal of 98 % still. The first CR3 of a launch had one picture of 137 to 167 ms; 75 and 120 ms of them were
reads of shader programs. Quality on the same build: CR58 86.5 %, CR56 96.2 %, CR3 82.5 %, CR57 86.1 %; in CR58 the smoke took 10.4 ms there. The others are at
the limit of the graphics chip (33.6 to 36.4 ms at 75 % size).

**26 December, checked in Vita3K first.** Five changes, each with a switch:

- `soundfirst`: the sounds are worked out before the game waits for the submit thread, not after it.
- `mapjob`: the roads of the small map are made on the worker. The race display's own part fell from 0.7-0.8 to 0.3 ms in Vita3K.
- `usedshaders`: the shader programs of earlier launches are read while the game loads, not in the race. In Vita3K, three races used 195
  programs; in the second launch no picture of these races read one.
- `partview`: smoke out of view moves in steps of up to 0.2 s, now in Quality too. Its part in CR58 Quality fell from 4.7 to 2.1 ms in Vita3K.
- `beamrect`: with a smaller world, its depth is written back only in the tiles under the light beams, not over the whole screen. The pass
  onto the display took 2.0-2.3 ms on the console without a beam and 4.0-4.7 ms with one; `beamrect` saves 0.1 to 0.3 ms of it there.

Time, speed and distance of the races are the same with the switches on and off.

**Shadow casters without holes** (`castersolid`). In CR20 the shadow map took 6 ms of the console's GPU time from picture 375 on. Since `d6fd741`
every caster of a streamed archive (camps, race places) took the dear shader program that looks for holes in the texture; now only those
with holes do. Triangles in the shadow map per picture, Performance, in Vita3K:

| Place | With the test, before | after | Without the test, before | after |
|---|---|---|---|---|
| CR20, pictures 375 to 600 | 9,381 | 5,384 | 19,698 | 23,883 |
| CR57 | 3,433 | 508 | 18,626 | 21,953 |
| CR3 | 1,574 | 790 | 23,753 | 24,827 |
| CR56 | 1,135 | 465 | 24,070 | 24,816 |
| Camp, view `west` | 2,000 | 594 | 11,742 | 13,305 |

On the console CR20 went from 96.2 to 97.5 % of the pictures in time (shadow map 6.1 to 5.0 ms in the pictures 375 to 600); in Quality the
shadow map of CR3 fell from 5.1-5.6 to 3.2 ms. What is left with the test in CR20 are plants and the grandstand with its wire mesh.

**What the shadow map costs in CR20** (`casterskip`, off; `casterholes` 45 in Performance and Quality). `casterskip` is for
diagnosis and works while the game runs: 1 = the tested casters of streamed archives are not drawn, 2 = the plants, 3 = both, 4 = every
caster without the alpha test. `casterholes N` (read when an archive is loaded): a caster whose texture has at least N percent holes
casts no shadow. In Vita3K at CR20's picture 600, 1 takes away all 5,200 tested triangles and 2 none (the plants cast next to nothing
there), and `casterholes 70` takes away 100 to 250 of them; how many pixels those cover only the console can say. In fixed views along the
course, 70 shows no difference apart from the HUD; 45 loses a thin line of shadow on the bridge road.
On the console (71b2999, 1139 pictures of CR20 with the suspension bridge, on time / GPU / shadow map): 90.3 to 90.6 % / 34.9 / 4.5 ms
before; `casterskip 1` 95.7 % / 34.0 / 2.7 ms; `casterskip 4` 94.5 % / 34.2 / 3.5 ms; **`casterholes 45` 95.6 % / 34.0 / 3.0 ms**, with the
shadows of the plants kept. The mode is read when an archive is loaded: what was loaded before a change of the graphics mode keeps the old way.

**The dust's hitches in CR56** (`framesets`), checked in Vita3K, not on the console yet. On the console 57 to 133 pictures of a drive
were late, exactly three apart, each with about 25 ms in the dust. Dust, wheel tracks, drops on the screen and the tornado wrote into two buffers
in turn, but the GPU may still read three pictures. So every lock took new memory, and with little room left the game asked the system for a
block of 2 MiB and gave it back, over and over. Now there are three buffers. Per picture, 600 pictures of each race:

| | CR56 | CR57 | CR20 |
|---|---|---|---|
| Locks that took new memory, two buffers | 3.0 | 3.0 | 2.0 |
| the same, three buffers | 0 | 0 | 0 |

Vita3K had room enough in the blocks there, so it did not show the hitches themselves (1 new block in 1,800 pictures with two buffers, 0 with three).

**Loading times, 26 December.** On the console 3.6 to 7 s of every jump and of the start went into the
list of the props, on one core and before anything else. `propsahead` 1 makes it beside the archives, the ground and the plants
([PROPS](PROPS.md), "Loading"). In Vita3K the wait for it fell from 2.2-3.9 s to 0 in all but one jump, with the same props.
`propsthreads` 3 makes it in three threads; the list is the same, and on the Mac it takes a third of the time. On the console the start fell from
56.6 to 53.6 s, and a jump is clear after 4.0 to 6.2 s (`25705db`).

**What a player waits for, 27 December** (console logs of the builds before 580f2618, seconds):

| Wait | s | what it is |
|---|---|---|
| program start to the title | 4.2 to 6.5 | the shader programs 2.5 to 4.8 |
| title to the menu, START pressed at once | 6 to 7 | card and processor in turn: courses 2.6, vehicle archives 1.1 |
| title to the garage | about 13 | streamer 1.6, vehicles of the others 3.3, the own vehicle and rider 2 |
| title to the first camp | about 46 | heights and roads 4.5, plants 4.4, ground 3.9, sectors 10.1, plants and ground around the player 5.1 |
| camp to a race, camp to camp | 8.7 to 15.3 | sectors 4 to 10, plants and ground 2.7 to 5 |
| restart of a race | 3.3 to 4.5 | plants and ground |
| race back to the free ride | 3.2 | the vehicles of the free ride, read again |

Nearly all of it ran in one thread, so the card waited for the processor and the other way round. First step: textures that lie unpacked in the archives
are read without the large mips that were cut off afterwards; a place is read and unpacked by three threads; the ground is made beside the plants; heights
and roads are read beside the vehicles; textures are written to the uncached memory in whole squares. Counted on the Mac, with the same meshes and
textures in the end, KiB read:

| | before | now |
|---|---|---|
| sectors of the camp at the start | 45,853 | 32,230 |
| sectors of the race CR57 | 28,000 | 18,172 |
| sectors of the race CR20 | 22,800 | 17,065 |
| vehicles of the free ride | 18,642 | 14,192 |

Second step: the plant index is read beside the vehicles, and the effects, menu pictures and used shader programs beside
the ground. The vehicles of the free ride are read while the results of a race are shown (about 5 MiB of heap, only then; a new race drops them), and
the list of the used shader programs is read once. In the emulator a race left on the results page is black for 0.16 s, 0.03 of it for the vehicles.
Left through the pause menu they are read from the moment the question whether to leave the race opens, while the race stands still. If the race goes on after
all, they are dropped without a wait: the thread ends the one vehicle it is at.

The times on the console: [CONSOLE_TESTING](CONSOLE_TESTING.md), "Shorter waits".

**A shader program first needed in a race no longer stops the picture, 28 December.** On the console such pictures took 0.45 to 2.6 s when the program lay in a
file of its own, 6 ms from a pack. It is now read beside the pictures ([SHADERS](SHADERS.md) 11.11). With a card as slow as that simulated in Vita3K, 40 programs
of CR3 and CR20 cost no picture more than 1.0 ms. On the console (survey of 30 December, `eb80b39f`) ten of the 72 races read one or two programs that were not on the list; the longest read took 8.8 ms in CR18.

**One choice for the graphics, 29 December.** Graphics on the display page: Quality, the default, or Performance, for races and free ride together
([MENUS](MENUS.md)). What follows was the rule before it.

**The preset goes with the place, 26 December.** Free ride and camps run in Quality, races in Performance; the option
QUALITY IN RACES is off by default ([MENUS](MENUS.md)). The jump into a race takes 3.75 s until it is loaded, against 3.65 s in fixed Performance and 3.59 s in
fixed Quality; 28 ms of it are the shader programs the other preset has used before. The other jumps take as long as before. A race left on the spot is black for
0.25 to 0.26 s, 0.23 of it for the vehicles of the free ride. On the console (`25705db`, played with the buttons, profile untouched) the preset changes as
meant at every step. There the race start is clear after 13.0 to 14.1 s, with or without a change of the preset, a race left on the spot is black for
3.2 s (0.3 to 0.7 s since the vehicles are read ahead, 29 December), nearly all of it for the vehicles and the programs, and no program was missing. Six rounds of camp, race and free ride hold the same memory at the same place each time (heap in use
91,800 KiB in the race, 94,800 in the camp; graphics memory in the camp 157,689 KiB from the third round on).

The races end at the same place, time and speed. Of what the picture shows of the world, next to nothing stands wholly behind a hill in CR58,
56, 3, 57 and 20 (median 0 to 3 draws, no vehicle), so a test for it would not pay.

Known faults and gaps:

- **Speed:** in Quality 64 of the 72 career races reach the goal of 98 % on time in their first 90 s; under it are CR60 (95.3), CR3 (95.7), CR20 (96.8), CR2, 15, 29 and 30 (97.4) and CR19 (97.9; `eb80b39f`, 30 December). In Performance CR20 has 98.9 and CR57 99.6 %.
- **Single long pictures** of 71 to 85 ms in CR22, 28, 38 and 59, seen once each in the same survey. The signs of far gates (CR22, CR38) are repaired, measured in CR22. The first rain or snow (CR28) is repaired only after a fresh start: in a longer session one picture can still take about 60 ms, because the buffers then go to main memory. CR59 is not explained, nor are four pictures of the long session: CR60 100 ms (`sound`), CR7 92 (`dust`, not the rain), CR28 83 (`stream`), CR9 59 (`water`) ([CONSOLE_TESTING.md](CONSOLE_TESTING.md), "Single long pictures of wave e14").
- **Low sun:** in `west` at 18:00 Performance has less golden glow than Original. Not solved.
- **Performance:** the flags of the camp beyond 300 m in `west` missing (`objview`; back with `objfar 600`, which is off), half of the trees and bushes (`vegdense`; the far trees back with `treedense 100`, off); roads were too dark by day, painted lines included, until 29 December (`groundext`). Closed, seen in
  Vita3K on 29 December with the exposure settled by `tools/emulator_exposure.py`: the white markings (`west`, mean of a patch of marking and ground 154/148/132, Original 158/149/128, PC 168/160/139)
  and the distant trees (`north`, `east`). The sky in `east`, too bright towards the sun until 29 December, is within 4 of
  Original (`hglowdaysky`); ground and water towards the sun are 7 to 20 too light in the day glow. 01:00 about twice as bright as Original in Vita3K only (on the console within 1.5 of 255).
- **Quality** (the old Balanced, built anew from Performance): with automatic resolution 29.5 pictures a second in two whole races on the console, 97 and 98 % at 30 (without: 83 and 93 %).
  It needs no plugin ([CONSOLE_TESTING.md](CONSOLE_TESTING.md)). The heap has room on the console since textures left it (above): 92,780 of 163,840 KiB at the peak in CR57 (`eb80b39f`), 156,868 before.
- **Original on the console:** a rectangular hole in the lake (`east`, `spawn`); at the start of CR2 all trees and bushes are missing. Vita3K shows
  them three seconds later in the same race. Causes unknown.
- **All modes on the console:** the camp at 22:00 was not lit as on the PC; in Vita3K it is now (LIGHTING.md, `nightless`), the console has to show it. The coarse square patches on the lake came from texture coordinates
  too large for the console's interpolator; removed on 2026-12-27 (`wateruv`, [LIGHTING.md](LIGHTING.md) "Patches"); gone on the console, seen on 29 December.
- **Loading a race** takes 13 to 19 seconds on the console (race 20 and race 57, 29 December); filling the place with plants and ground takes about 4 of them.
- **Vita3K only:** the pale patches of the ground at the Sand Dunes camp are missing when looking west; the console shows them. Judge the ground
  on pictures of the console.
- The ground has the original's bare, cracked soil between the grass since 2026-12-28; it was missing on the whole map ([GROUND.md](GROUND.md),
  "Bare soil"). Burnt ground is as bright as in the original since then; it was too dark ("Burnt soil"). The lay-bys beside the
  roads are trodden earth again instead of meadow ("Lay-bys"). Not measured on the console.
- **Performance and Quality:** hills and large buildings shade what lies behind them since 2026-12-27 (`farshade`,
  [LIGHTING.md](LIGHTING.md)), and so do trees with leaves (`fartrees`), as soft patches. Not measured on the console.
  Vehicles in that shade lose their shine as well (`paintshade`), their paint mirrors the hills near by after a jump (`cubeagain`), and as in the original there are no shadows from 21:30 to 6:30 (`shadowhours`),
  which gives the camps at 22:00 their red-brown light. Dark places can turn bluish at night as in the original (`nightshift`, 2026-12-28), but that is off in Performance and Quality, where it costs 1.3 to 3.2 ms on the console. Since 29 December they take the red out of dark places by blending instead (`nightless`), within a level or two of the PC. In Quality
  steep slopes keep their fine rock up to 139 m instead of dark patches (`groundrock`), not measured on the console. Such slopes are still darker than on the PC.
  The vehicles' shadow is soft on every ground since 2026-12-27 (`softwide`, [LIGHTING.md](LIGHTING.md));
  on the console the pass takes 0.9 to 1.1 ms in races ([CONSOLE_TESTING.md](CONSOLE_TESTING.md)).
- The camp smoke and the glow of the fires are near the original since `smoketone` 2 and `glowtone` 2 ([VEHICLE_EFFECTS.md](VEHICLE_EFFECTS.md)),
  the camp smoke seen on the console on 29 December (CRATER OF THE MOON).
  The tornado has the original's shape, way and force since 2026-12-27 (`tornadolook`, [WORLD_OBJECTS.md](WORLD_OBJECTS.md)), not seen on the console.
  Only Career Races 21, 36 and 55 have one, as in the original; the three challenges called "tornado race" no longer do.
  The sand storm of CR54 is built after the original since 2026-12-26 ([WORLD_OBJECTS.md](WORLD_OBJECTS.md)).
- After a wreck on a bridge the vehicle comes back onto the bridge since 2026-12-27 (`PlaceVehicleOn`). Before, it was put on the ground under
  it: in Career Race 3 on the bed of the lake, where it was wrecked again.
- The upload of a camp that comes near while driving is spread over many pictures since 2026-12-29, 5 km before the
  camp (`campslices`), and a block of graphics memory is made ahead (`gpuspare`). Before, single pictures took 30 to 70 ms longer on the
  console ([CONSOLE_TESTING.md](CONSOLE_TESTING.md), "An archive in pieces"). It works for CR54; two larger camps (CR5, CR13) stopped the picture for about 0.15 s until 30 December, repaired and confirmed on the console.
- Race after race no longer runs out of graphics memory since 2026-12-29: at a jump everything released is free before the new place is read, and the camps left
  behind go when less than 48 MiB are free then (`leavecamps`, `leavefirst`). The original keeps them. All 72 career races in a row in Vita3K in
  Performance and Quality without a refused block ([CONSOLE_TESTING.md](CONSOLE_TESTING.md), "Races in a row"). On the console 16 races in 58 minutes, nothing refused (`4464d413`, 30 December).
- Career races admit only the vehicles the original admits since 2026-12-27; before, road vehicles could start in 33 races for country
  vehicles ([MENUS.md](MENUS.md)).
- Scenery falls since 2026-12-27 in the races 9, 36 and 54 as in the original ([WORLD_OBJECTS.md](WORLD_OBJECTS.md), "Scenery that falls"), not seen on the
  console yet.
- The way back onto the track shows the original's film (the letters of the logo and dirt fly in and cover the picture) since 2026-12-27, before it was
  black ([VEHICLE_DYNAMICS.md](VEHICLE_DYNAMICS.md), "The film over the way back"). It costs 1.46 s of a race as in the original, before 2 s. Not seen on
  the console yet.
- Films: played since 2026-12-27 as in the original ([MENUS.md](MENUS.md), "Films"), straight from the game's own files; measured on the console, three of them.
- The ramps and the scenery of Career Race 1 are solid since 2026-12-31, and a few objects of most other races
  ([VEHICLE_DYNAMICS.md](VEHICLE_DYNAMICS.md)). Version 1.0 lets the car through, 1.0.1 has the repair. Checked on the host and in Vita3K, not on the console yet.
- Objects of the kind `Surface_Z` are solid since 2026-12-27, as in the original ([VEHICLE_DYNAMICS.md](VEHICLE_DYNAMICS.md)): the deck of the
  bridge at the tanker (Career Race 8, everybody fell through it into the lake) and the plates over the joints of some bridges (Career Race
  20). They are also drawn between their right corners now.
- Map: no gap here. The original's small map hides nothing: its fog of war is in the exe but never switched on ([MENUS.md](MENUS.md)).
- What each part still lacks is in its own page, under "Missing" where there is such a section.
