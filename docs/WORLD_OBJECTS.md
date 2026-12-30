# Placed world objects

How the port decides which placed objects (lodge, docks, signs, banners, fences, camp props, effects) are drawn, and with
what state. Sources: the D3D9 trace of the first camp, the archive data and the retail code addresses named below. Host
tests: `tests/world_scene_test.cpp`, `tests/world_lod_test.cpp`, `tests/world_particles_test.cpp`,
`tests/world_skin_test.cpp`, `tests/falling_scenery_test.cpp`, `tests/dpc_mesh_test.cpp`.

## Which nodes are shown (`ResolveNodeConditions`, `NodeIsShown`)

A node may have a `UserDefine_Z` text. Retail reads two kinds of it to hide nodes:

| Text | Retail code | Rule |
|---|---|---|
| `CONDITION_OBJECT` + `DEFAULTHIDE` | 0x00512DA0, 0x00513010, hide 0x00513ED0 / 0x00513FD0 | hidden; `UNHIDE_M_RUNNING CR<n>-...` shows it while career race n runs |
| `CONDITION_OBJECT SONS` | same | the rule also covers all descendants; without `SONS` only the node itself |
| `EditRaceCheck` below a `MISSION_COURSE` with `EditRacePoppingCheckpoint` | 0x004F4DB0, 0x004F73B0 | lamps of a checkpoint (`CHECKPOINT_FLAG_LIGHT`), hidden with their subtree; those of the next gate are shown while the race runs |

A hidden node is out of the retail scene (0x0065EED0), so it has no draw, no shadow and no collider. The result is
`WorldNode::shownInRace`: 0 always, -1 never, n only in career race n. The race number comes from
`StreamingBudget::activeCareerRaceNumber`.

Check against the trace, sub-archive objects within 260 m in view: 31 of 34 shown mesh nodes have a matching draw, 0 of 12
hidden ones. The leafy trees above the first camp are hidden nodes as well (`CONDITION_OBJECT SONS`, no unhide text); the
trace has no vegetation draw closer than 9 m to any of them.

Popping checkpoints: ten courses of USA1.DPC (CR1, 3, 8, 15, 20, 27, 30, 35, 42, 66) have them. From the countdown on the
original shows exactly one, number `gates passed % (checkpoints + 1)` in the order of the sons of the course: the next one
after each gate, none on the way to the finish, the first again in the next lap, none after the race (0x0062BC9B).
`WorldNode::shownAtGate` has the number and `Usa1SectorStreamer::SetRaceGate` the next gate. All of them are loaded while the
race runs. They have no collision shapes. The flags and the smoke of a checkpoint are other nodes without this rule: they stay.

## Moving objects of the free world

Agent classes with code that moves a node, and what the shipped data places of them:

| Object | Agent | Placed | Port |
|---|---|---|---|
| F14 | F14Move_G, 0x00519DD0 to 0x0051A6D8 | 1 node | `world_flyby.h` |
| Bird `Oiseau` | IT_BIRD_G, 0x0051A8E0 to 0x0051B079 (circles the camera, 200 m, 10 m/s) | none, only a template | not there either |
| Bush `BroussailleQuiTourne` | ROLLING_BUSH_G, 0x005158C0 (wind) | none, only a template | not there either |
| Barns, pylons, dead trees, a fire tower and a wind wheel that fall | IT_ANIMATED, started by `EvenementVolAgent_G` 0x005708B0 | 14 places in the races 9, 36 and 54 | `falling_scenery.h`, below |
| Wind wheels and turbines that turn | `AnimatedAgent_Z`, 0x007301D0 | races 6, 7, 9, 11 and 54 | `world_skin.h`, as the flags |
| Helicopter `IT_HELICO` of a Chopper Chase | IT_HelicoMove, 0x005153A0; placed by 0x004F07D0 | by the race | drawn like the signs of a race, docs/MENUS.md |
| Tornados | races and scripts | - | with the races |

F14: 45 s after loading, then 900 s after each flight (PP80), it flies 2400 m in a straight line at 250 m/s (PP81), in a
random direction, through the point 300 m ahead of the camera. It aims at 80 m (PP82) above the ground half a second ahead
and turns to where it moves. Between the flights its node is hidden; the data has it at the origin of the map. In the port it
has no collider while it flies.

## Materials that are never drawn

Material flag 0x80 (`kMaterialNotDrawn`): retail skips the group (0x00835BCE, 0x00873005). The flat red and blue sheets on
the dock roof are such groups. Collision still uses them.

## Maps and technique types

Placed objects are drawn with technique variants 6 and 7. `SceneMaterialBits` keeps the maps (material +0x44) and the
technique type (`flags & 0x1F`) that these variants have: normal, specular and occlusion maps, car types 0x11-0x14 and type
0x18. Checking against variant 2, which has none of the types and no normal maps, dropped them. In the trace 91 of 217
static mesh draws of the north view use a normal map.

Types 0x12 and 0x18 do not occur within 400 m of the first camp (219 draw groups, all type 0). Elsewhere 876 and 187 draw
groups have them; no picture of one has been compared yet.

Shadow casters use feature mask 1: the caster techniques of static meshes accept nothing else, so an object with a specular
or normal map cast no shadow before.

Batching of the casters (`GxmWorldCasterMesh`, `GxmWorldCasterClass`): `ph_shadow` reads only the alpha of the diffuse map, so
groups with a map that is nowhere below 0.5 (`BitmapIsSolid`) are drawn without material and alpha test, one draw per object
and cull mode. Parts up to 512 vertices are also copied, transformed, into one buffer per archive (at most 48k vertices =
1.7 MiB) and are one draw for all objects; alpha tested ones share a draw when diffuse map and texture matrix are the same.
View `west`, placed objects per slice: 63 / 149 / 446 / 409 draws before, 39 / 78 / 220 / 231 after, same shadow atlas.

Open: the fence group 01f967ad (4 pieces, `4a512bfb`) north of the first camp has no draw in the trace. Its nodes have no
hide rule, it is not drawn elsewhere, and retail does not test objects against the ground (see "What is drawn"). It is
behind the hill edge.

## Object header

`Object_Z` data starts with the bounding sphere (4 floats at 0x00), then the box; the geometry type is at 0x58. The
constructor 0x00672440 has the same order. Check on 229 meshes: with the sphere at 0x00 every vertex is inside it, with the
sphere at 0x10 in none.

## Distance

Lod and fade: `world_lod.h`. Inside the 20 m fade band the material opacity of the draw is scaled and the draw is blended,
for the world archives and for the `USA1.DPC` nodes.

## Fewer draws (port's own, 2026-12-27)

**Behind walls** (`wallcull`, off since the console measured it; `occlusion.h`). On the console
it took the processor 3.6 ms a picture in CR57 (`p:worldqueue`) and saved the chip nothing that could be seen: without it 95.6 % of the
pictures are on time instead of 89.3. The large solid triangles of what stands in view are drawn into a small picture of
distances, 160 x 90 cells. An object, a part of one, an opponent or a car in traffic that lies behind them in every cell it touches is not drawn. The original has a
test for this and no data for it (below). A gap between two walls narrower than a cell, about 6 pixels, can be missed: in the test 2 lines of sight in
100,000. The walls are picked while an archive loads, so it must be 1 in `perf.cfg`, before the race is loaded.

**Ground behind great things** (`landhide`, 3 in Performance and Quality since 2026-12-29: only where the chip needs it, see the end of this part; `great_walls.h`). At 22 of 28 places of a lap of CR20,
seen with the cameras of the race, the deck of the bridge hides 4,600 to 37,800 of the ground's triangles, 18,100 on average (2026-12-28, Vita3K).
The graphics chip leaves out hidden pixels by itself; what is saved is their vertices, by estimate about 1.1 ms a picture on the bridge (0.6
to 1.7): the console's runs with and without ground, compared at those places. Measured in CR20 since: 1.7 and 0.9 ms less in the race (CONSOLE_TESTING.md). With `landhide 1` the large solid triangles of things of
30 m radius or more (`wallradius`; up to 1024 a part; with 64 a deck has holes) are drawn into a picture of distances of their own, and blocks of the
ground fully behind them are left out. Water, shadows, the reflection cube and objects are not touched. The
main thread only collects those things; the ground's worker draws them before anything else of its own. On the bridge the game thread
then waits for it, 3.3 ms on average (0.02 without; 2026-12-28). `wallquick 1` (on in Performance and Quality) divides once per edge of a triangle instead of once
per edge and row: in Vita3K the walls take 1.8 ms instead of 3.1 at 25 places of the bridge (of 3.1: 0.7 to place the triangles, 2.0 for the
rows, 0.5 for the cells), with the same cells and the same 5,299 hidden blocks. `wallsize 100` (0: all) leaves out triangles whose area is under 0.01 of the square of their
distance: of 1,528 collected triangles at those 25 places 74 are drawn instead of 402 and 5,223 blocks stay hidden; at 24 places of CR57 57 instead of 786, 4,299 of 6,142
blocks. `wallrest 1`: after ten pictures in which the walls hid fewer than 12 blocks only every eighth picture looks for them. In whole stretches
of CR57 the walls hide as much ground as in CR20, so this rule does not switch them off there; the size does the saving. The blocks of the ground are asked by the cell of their middle first and
then by four cells at a time, with the same answers: 40 % less of that time on the Mac. What lies before the near plane hides nothing. It must be 1 while a place
is loaded; after that it can be switched. Performance and Quality have the same value, so what a jump or the option in the pause changes has no effect on it;
what was loaded in Original (scripted lists with `set quality=`) has no walls and draws all its ground. The log line `REFVIEW BEHIND` counts what was left out.

**Only by need (`landhide 3`, `WallNeed`, 2026-12-29).** 1 hides always, 2 loads the walls and does not use them, 3 uses them while all of this holds:
the automatic resolution is at its smallest size, the chip's time is above 32 ms and the processor's under 26, both smoothed over 30 pictures. It begins after
60 such pictures in a row and ends after 90 in which the processor is above 29 ms, or the chip below 30 at a larger size. Without times (a scripted list
without `autores`, Original) it stays off. The console's races of wave e12, replayed through this rule: used in 90 to 95 % of the pictures of CR20 with 1 to 3
changes a race, 17 % in CR3, 0 to 4 % in CR57, 0 in CR9. Driven there in wave e14 (Quality): 98 % in CR20, 71 % in CR3, 35 % in CR57. What a change does to the picture: at 8 places of CR20's bridge, at a standstill, 266 blocks on
average were left out, and .02 to .3 % of the pixels differ, most of them by 1 of 255, single ones by up to 20, never more than 6 of them (over 2 levels) next to each other; no ground is missing.
Probably the changed order of the tiles. Loading: triangles are now read only of things that are large enough, 33 ms instead of 171 for the start, CR20 and
CR57 together in Vita3K, with the same walls. The log line `LANDHIDE` has the share of pictures, the changes and the times the rule was given.
Until 29 December, noon, the rule never came on on the console: the wait for the display was measured on the submit thread, which hardly waits, so the processor seemed busy for the whole 34 ms.
Now the game thread's wait is taken off, as in the csv (`picture_time.h`; `tests/picture_time_test.cpp` feeds the rule with 400 pictures of the console). The same build's race replayed with the right time: on in 6,721 of 6,841 pictures, one change.

**How large a thing has to be (`wallradius`, 30 in all modes; 8 was tried on 2026-12-29 and brought nothing on the console).** Metres of radius, no less than 8. CR57 has halls and containers that were
too small for 30. `wallload` (0) keeps the triangles from a smaller radius on than `wallradius` uses, so that a drive can switch between 30 and 8.
Vita3K, Performance, `landhide 1`, the first 2,400 pictures of a race, 30 -> 8 m (single drives, so small differences mean nothing):

| | CR57 | CR20 |
|---|---|---|
| things collected in a picture | 5.7 -> 28.3 | 5.1 -> 13.2 |
| their triangles | 3,364 -> 4,002 | 1,426 -> 1,812 |
| ground drawn, triangles | 39,500 -> 35,000 | 37,600 -> 36,800 |
| objects left out (`behind`) | 11.1 -> 11.8 | 14.7 -> 11.0 |
| memory of the triangles, at most | 254 -> 371 KiB | 180 -> 203 KiB |
| collecting, game thread (Mac) | .047 -> .074 ms | .027 -> .045 ms |
| drawing the walls, ground's worker (Mac) | .53 -> .68 ms | .62 -> .65 ms |

`wallsize 25` instead of 100 with it takes the ground of CR57 down to 30,000, but the walls then take 1.5 ms and come too late for the objects (`behind` 2.5 in CR57, .6 in CR20), so it stays at 100.
At 28 places of CR57, CR20, CR3 and CR9 the picture with 8 differs from the one with 30 no more than two with 30 differ.

**Objects behind the same walls (`thinghide`, on in Performance and Quality since 2026-12-29; console, CR20 in Quality: `gpu` -1.0 +-0.7 ms).** With 1, objects are asked too whether they lie behind the great things, in the small picture of the
walls that the ground's worker draws for `landhide` anyway (`WorldView::Walls`); it needs `landhide` to be loaded (1 to 3). The picture is not waited for: if it is not
ready when the objects are sorted, all of them are drawn. Vita3K, CR20 in Performance, one drive of 3,600 pictures with and without: on and around the bridge 3,364 triangles,
5,225 vertices and 8 draws less on average, but objects were left out in 43 % of the pictures only, the picture of the walls being late in the others (on a loaded Mac). It costs
about 0.25 ms of the processor there. The csv column `behind` counts the objects left out.

**Boxes after spheres** (`boxcull`, off: 1, 2 and 3 gave no clear gain on the console, 2026-12-28; 1 casters of the shadow map, 2 the picture, 3 both; `BoxInView` in
`world_lod.h`). Whether an object is in view was asked with a sphere around it only, far too big for long, flat and thin ones: a piece of
CR20 with 4,698 triangles went into the shadow map again and again without reaching it. Now what passes the sphere is asked once more
with its box, half a metre larger all around for wind and soft edges. Skinned objects keep the sphere, for their boxes are those of
the rest pose. Vita3K, 8 places a race, triangles left out on average in the picture / the shadow map: CR20 3,000 / 1,900 (up to 7,400 / 4,700),
CR3 700 / 0, CR57 600 / 200; draws 2 to 4 fewer. Nothing in the pictures is missing.

**Great draws in pieces** (`cutbig`, 3 in Performance and Quality, 0 in Original, 2026-12-29; on the console driven in whole races, its own gain not measured; `mesh_pieces.h`, `tests/mesh_pieces_test.cpp`). An object that surrounds the car passes
every sphere and box, however little of it is near: the piece of CR20 above still casts with all its 4,698 triangles in two thirds of the places with `boxcull`. So the triangles of a draw
of 200 or more that is at least 40 m long in the world (that piece is a mesh of 24 m placed at 110 times its size) are sorted while the archive is read: halved along the longest side until a piece has at most 96 triangles or is 20 m
long, each with its box. They stay in the draw's own index list, so the vertices, the materials and the video memory are the same. A picture draws the pieces whose box is in view; fewer than 200 triangles
between two of them are drawn along, and a draw becomes four at most. Blended draws, skins and cards stay whole, and so does what the map itself streams: none of it is that large. `triorder` goes first, and within a piece its order
stays. With 1 the shadow casters use the pieces, with 2 the picture, with 3 both; 4 cuts and draws everything (to switch between 4 and 5, 6 or 7 in one drive). In the picture
a piece is also asked whether it lies behind the walls, where `thinghide` or `wallcull` have some. It must be on while a place is loaded.
Counted on the computer at 30 places each: casters of the map CR20 10,430 triangles -> 3,730, CR57 3,870 -> 3,050, CR3 2,180 -> 1,810, with 0 to 3 draws less.
Vita3K, three places of CR20: 8,774, 5,850 and 4,698 less, CR57 0 to 3,027 (four draws more there), a camp and free ride 284; the pictures differ no more than two equal runs do.
The picture, counted with walls from 8 m on: CR57 26,600 triangles of objects -> 21,600, CR20 29,600 -> 22,700, CR3 19,500 -> 17,000, for about as many draws, and 70 to 200 boxes to ask. Vita3K, triangles less without
`thinghide` / with it: CR57 5,838, 1,297, 2,147 / 7,882, 1,297, 5,316, CR20 3,711, 4,730, 712 / 4,824, 4,819, 712, a camp 913, free ride 1,280; up to 7 draws less, 4 more at most. Same pictures.
Vertices are shared less across the edges of the pieces: a cut draw works on 17 % more of them for the same triangles (with 4 for nothing). Memory: 28 bytes a piece, twice or, for solid casters, three times (241 pieces in the archive of CR20, 514 in the largest of the four seen), and 43 KiB for each archive with
pieces: about 60 KiB for CR20, all of it main memory taken while the archive is read or uploaded, no video memory. The log line `[cut]` has the numbers and the time. After a start or a jump the game's own thread cuts, behind the black screen; the archives of a region while driving are cut by the thread that reads ahead:
30 to 110 ms for an archive in Vita3K on a loaded Mac, 1 ms of the Mac's own.

**Order of the triangles** (`triorder`, off, not measured on the console; `triangle_order.h`, `mesh_order.h`, `tests/mesh_order_test.cpp`). The chip
keeps the last vertices it has worked on; how many is not known. With 1 the lists of loaded meshes are sorted so that neighbours come
one after the other (Forsyth 2006, no fixed cache size), with 2 the vertices of the world's meshes are numbered in that order too. Blended lists and those
that would gain less than a tenth stay as they are. The sorting comes after the collision mesh and the bones are made, so the physics sees nothing of it.
Vertices worked on in the main picture, Vita3K, driven races, 16 kept:

| | CR20 | CR3 | CR57 |
|---|---|---|---|
| placed objects | 47,292 -> 45,451 | 26,955 -> 26,774 | 46,056 -> 44,753 |
| opponents' vehicles | 25,620 -> 24,309 | 25,572 -> 25,057 | 24,021 -> 23,633 |
| player's vehicle | 21,670 -> 19,235 | 18,363 -> 14,662 | 15,938 -> 13,039 |
| riders | 5,930 -> 3,317 | 8,125 -> 5,415 | - |

The files of the game are in good order for the world and in a poor one for riders. Most vertices of an object belong to one or two triangles only,
because the edges of its texture and normals split them; no order helps there. Pictures of 15 places are the same but for what moves. No memory stays in use;
while a scene is sorted it takes about 0.3 MiB. Time: `[order]` in the log.

**Riders: one blended matrix** (`skinblend`, off; on the console 0.4 ms less of the chip in CR3, nothing to be seen in CR20 and CR57; `kBlendMatrices` in `gxm_shader_build.cpp`). The original's program for
four bones takes the place, the normal and the tangent of a vertex through four matrices each and adds up the results. The sum of the four matrices, taken
once, gives the same. The rows for directions are always the same numbers as those for the place, so one sum serves both. Instructions per vertex of a rider
with shadow map: 455 -> 279, with `carhaze` 355 -> 191. On all 449,550 vertices of the driver on 75 vehicles (`tests/pilot_vehicle_stream_test.cpp`) the
place differs by at most 0.0000006 m. It serves every mesh with four bones, flags and banners too. Vertices with one bone stay as they are.

**Strips of the ground** (`groundstrips`, off, read when the ground starts). The triangles of a ground block of 6 x 6 cells lie row by row, which needs 14 kept
vertices. With 1 a block is two halves of 3 cells, which needs 8. Vertices of the ground in CR20 (22,371 different ones): 40,296 -> 30,927 if the chip keeps 12, 27,025 -> 30,888
if it keeps 16, 26,969 -> 24,555 if it keeps 32. So it is worth having only if the console says so, and what it says tells how many the chip keeps.

**Batches** (`batchkb`, 4096 KiB per archive, 2048 until 2026-12-29). Opaque parts with the same material, three or more in an archive, are copied into one buffer in
their place in the world; those in view are one draw. Not all fit. Until 2026-12-27 the memory (1 MiB) went to them in the order of the
file, and in CR57 the hundreds of small ones came too late. Now the cheapest saved draw comes first (`ChooseBatches`). Vertices
and the lists of what is in view lie in video memory while 16 MiB of it stay free (`batchvideo` 1). When it is shorter, an archive gets no more
than 2048 KiB and what finds no room goes to main memory. The lists of the last twelve uses must stay as they are, because the chip may still
read them. They had twelve times the room of the longest possible list, 1.4 times the vertices again. Now they lie one behind the other in
a buffer of four times that list (`batch_ring.h`); if a list finds no room, a larger buffer follows (`batch lists: from ... to ...` in the
log). `batchvideo` 0 is the old form. Both are read while an archive loads. In Vita3K, Quality, 1,500 pictures each, old form with 2048 -> new form with 4096:
CR57 211 -> 204 draws, CR3 403 -> 401, CR20 407 -> 402; main memory in use 3.4 and 5.9 MiB less in CR57 and CR3, the same in CR20; video memory
0.4 to 5 MiB more. The world looks the same in 23 views of the three races. A part that touches the player's car is drawn on its own, since only
then it gets the shade under the car.

## Streaming: what is loaded where (`SelectWorldRefs`, `Usa1SectorStreamer`)

- Archives behind a `WorldRef_Z` (`0x0057CE60`): the references with object flag `0x00800000` are the 23 `USA1_REGION_*`
  archives (camps, dressings). Sorted by the distance from the player's vehicle to their centre, all but the nearest two are
  dropped; those two are loaded once they are at most 5000 m away, and a loaded one stays while it is among the two.
- The `USA1_CR*` and `USA1_RESETCOURSE_*` archives belong to races (`0x00513630`): the user define of the reference
  (`CONDITION_OBJECT`, `STREAM_M_TELEPORT CR<n>-...`, `UNSTREAM_M_END CR<n>-...`) loads them exactly while race n runs,
  wherever the player is. The number in the file name is not always n: `USA1_CR13_F08CE022` is race 11,
  `USA1_CR16_77D44FEB` race 67, `USA1_RESETCOURSE` race 45. In free roam none is loaded.
- Ordinary nodes are found through the DisplaySEAD and tested against a frustum that ends 1000 m in front of the camera
  (view `+0x72C`, `0x0053C400`), whatever their own fade distance.
- Nodes with flag `0x800` (`0x0065C250`) are not in the DisplaySEAD but in a list of the world that is drawn up to the far
  plane; only their own fade distance limits them. USA1 has 113 of them: bridges, towers, walls, ships.
- What is drawn: the main view (`0x00758C70`, `0x00752BF0`) collects the nodes of the DisplaySEAD cells within 1000 m
  (`0x007FD670`), tests the bounding sphere against the six planes (`0x00821620`) and leaves the rest to the fade distance
  and the Lod. There is no minimum size and nothing is hidden behind the ground. The engine has occluders (`Occluder_Z`, bit
  test `0x007FDCC0` on node `+0x4C`), but no archive of the game holds one, so the test never runs. `AGW_Occlusion`
  (`0x00772800`) is a shading factor of a point, not a visibility test. So the camp behind the hill at hub B (-28168, 46500,
  yaw 0) costs its draws in retail too: 417 of the 423 placed draws there are behind the ground.
- About 5200 nodes with objects stand at the origin outside of the world: a library of prefabs, not missing objects.

`world_streaming_test` (`TestMapCoverage`) streams 263 places (camps, all archives, a grid over the land) with the budgets
of the game and fails when something is not there that these rules demand. The largest archive set takes 27.3 MiB (race 1).
The bridges are in the CollideSEAD, so they are solid once their meshes and surfaces are loaded.

### Textures of very large objects (`bigtex`, port's own, since 2026-12-26)

Diffuse maps of placed objects are cut to 256 pixels a side when an archive is read, others to 128. On the dam at Mount Rainier, whose
two maps have 1024 in the archive, that is a blur. Objects with a radius of at least `bigtex` 100 metres (dam, tanker, stadium, bridges)
now keep 512 (`LargeObjectTextures`); 0 turns it off; read when an archive is loaded. The largest object comes first, and all loaded
archives together may take at most 1 MiB more (`kLargeTextureBytes`); what does not fit stays at 256, also when room comes free later.

Counted over all archives of the map (host): 41 textures want 512. The dam takes 256 KiB more, the usual large place 540 to 900. Only
near Yellowstone two such archives are loaded together; they want 1,920 KiB and get at most 1,024. The log line `large textures:` tells
it for each archive. The original has the full 1024.

## Flags: objects with bones and a clip (`world_skin.h`)

`DRAPEAU_SKIN` (camp flags) and `CHECKPOINT_FLAG_LEFT` / `_RIGHT` (`02` too) are `Lod_Z` -> `Skin_Z` parts. Where the data is:

| Data | Place |
|---|---|
| Skeleton | second link of the `Skin_Z` object header; the skeleton link of the `Lod_Z` is 0. Its material table names the materials of the draw groups |
| Bone name, parent | `Skel_Z` record +0xF4, +0xE8; rest pose in model space at +0xA4 |
| Clip | first map of the `Lod_Z` body: `{index, Animation_Z}` |
| Bones of a draw group | `Skin_Z` section: up to 21 names; a slot left out keeps the bone of the section before |

The skin matrix is `inverse(rest) * pose`. The clip also holds the size: it scales the pole bone by 2, which is why the flags
were half as large when they were drawn in the rest pose. Check: at clip time 0 the matrices are those of the trace (scale 2,
translations 0.011 and 0.333 / 0.525).

Retail code: these objects get the agent `BaseSharingPlayAnimAgent_G` (0x00541AB0) by name (0x005433C0).

Which flags move, in the trace: those at 21 m and 23 m do, each with its own phase; those at 73 m and more stand still. The
code that decides this was not found. The port runs the clip of a flag (`IsFlagName`, the names of that class) up to `kFlagClipDistance` = 50 m,
stops it where it is beyond that, and delays the start by a time that depends on the place; clips of more than 6 s start on the way instead.
All of this is assumed. The rotors of the
helicopter of a Chopper Chase turn at any distance: 0x004FB980 wakes its agent when it places it, those of the signs sleep.

A clip has one of two key formats: angles, sizes and moves as curves (Hermite), or turns as quaternions. `world_animation.h` reads
both (13 and 23 of the 36 in `USA1.DPC`), with the switches that hide parts and the messages for sound and dust. A bone's rest
pose can have a size of its own (0.08 for the pieces of the fire tower): its inverse has to take that out again.

All 26 objects of the map with a clip have a rig and move since 2026-12-27. The last two were the vultures that circle over dry land
(`Vautours` of `AutoMesh.txt`, Lod `7d191ea0`: 33.3 s, turns as quaternions; the nearest to the first camp is 1 km east of it at
-50240, -30340) and the wind wheel beside farm houses (`Ferme01`, `Ferme02_GROUP`, `MaisonBois01`, `04`, `05`, `08`, Lod `7e787c5c`:
6.67 s, curves). Neither has a class of its own in `clone.tsc` or the exe.

**Everything but flags plays as long as it is drawn** (since 27 December 2026; before, all stopped at 50 m). What the exe says about an
object without a class of its own (`BaseAgent_G`, 0x004313A0): its clip starts when the object gets its node, round and round, at normal
speed (0x00667430, 0x00667A00); it is worked out in every picture, since the time between two is 0 from the start (0x0064F100, 0x007BC0A0);
and no distance is asked on the way. Of the places that put objects to sleep (0x00668190), the ones read ask for a distance once only, for the
`PROCEDURAL_1` things strewn around the camera (0x004FA680); not all were read. Not found either: whether objects of `AutoMesh.txt` get such an agent.
Vultures are drawn up to 68 m, wind wheels up to 814 m (2006 m at `Ferme02_GROUP`).

Cost: 4 bones each, 0.3 us on the Mac for a picture of one object. Sampled over the map (every sixteenth square kilometre, then nine dense places
in full), at most 6 wind wheels and 2 vultures are in one view: 2.5 us, twice that with the shadow. The console is slower by a factor
that was not measured for this code; at 50 times it would be a quarter of a millisecond. So none of them skips a picture.

### The signs at vista points (`vista_signs.h`, since 2026-12-27)

| | Original | Port |
|---|---|---|
| Which | `IT_DISCOVERY` of `USA1.DPC`: a post of 12 m with a red FUEL flag, 362 triangles, 5 bones, two clips | the same model |
| Where | every vista point within 1000 m on the map (`0x004ED2D0`), on the ground, upright, not turned (`0x004FBF10`); in a race too | the same |
| Not found yet | clip 0: the flag hangs rolled up and does not move | the same |
| Found | clip `0x14F`: it waves, 1.33 s, at any distance (`0x00667430`, `0x00667750`) | the same; changes at once, the original takes 0.1 s |
| Near | a found one thins out below 20 m, to a tenth at 2 m (`0x00996154`, `0x00996158`, `0x0099648C`) | the same |
| Solid | no (`0x004FB980` with its third argument 0 takes the flag `0x08000000` off the node) | no |
| Light, sound | none | none |

- Finding a vista point only sets its flag, shows the notice and saves (`0x004ED0A0`). The ride of the camera with black bars, which the
  port had made up, is gone.
- **Heliports show nothing, in the original too.** `0x004ED2D0` asks for a `CAMIONHUB_RESPAWN` there, but no archive of the game has an object
  of that name, and the search (`0x00730820`, `0x00679F60`) returns none.
- Cost: loaded only while a sign is within reach, like the signs of a race; three textures, together under 150 KB, one draw of five groups.

## Scenery that falls (`falling_scenery.h`)

**What starts it.** `clone.tsc` gives twelve objects the class `IT_ANIMATED` (0x00517F40). They have two clips: number 0, in which they
stand, and number 334, in which they fall. A race archive has invisible boxes with the word `STARTANIMATED`; when the player's vehicle comes
into one, every such object directly below the box starts, once (0x00570AE0, 0x00518170). Opponents do not start it, nor does
it happen online (0x0062AC00). In the port: `ExtractFallingPlaces` finds the boxes, `FallingScenery::Step` tests them.

| Race | What falls |
|---|---|
| 9 | five dead trees and a pylon hit by lightning, they burn on; a fire tower |
| 36 | two pylons, two barns |
| 54 | a pylon, an old wind wheel, a barn in the sand storm |

The free ride has none. In race 21 a trailer, a barn and two pylons and in race 61 two pylons are placed, but no box starts them; in
race 9 a second barn has a box without the word. They stand still in the original, too.

**Before, during, after.** An object stands still at the start of clip 0 until its box is entered (0x007BCD40, 0x00668190). It falls once; then the wreckage stays
as it lies (the wind wheel's stump goes on turning, its last clip loops: 0x007BC3D0) until the race starts again (`RESET_M_START`, 0x00517F80).
The boxes on its bones move with them and are solid all the time, before and after (flag `0x00400000`, 0x007B27F0); boxes of
the object itself stay (`PhysicWorldIndex::SetMovingBoxes`).

**The bolt** is no effect but a mesh of the object (pylon, dead trees, fire tower) on a bone of its own (`8CABD145`), which waits under the ground
at a third of its size. At the pylon the clip makes it 62 m high, with a pylon of 35 m, from 0.033 to 0.133 s, and has it back in the
ground at 0.167 s. It does not turn to the camera, and it begins where the mesh ends: flat, below the clouds. Its material is additive, five times lit with
a light of 3 of its own, so all but its edges is white. The only pictures with a small bolt between the legs are the two or three in which it grows and shrinks.
Performance leaves blended parts of the world out from 100 m on (`blendfar`), but not the bolt while its object falls (`IsFalling`).
Performance leaves blended parts of the world out from some distance on (`blendfar`), but not the bolt while its object falls.

**Dust and fire** (message 0x20 of the clip, 0x004EE870): an effect at a bone, at its place and turn but not its size
(0x00677C20). The same effect at the same bone again only begins anew. It ends after three times the length of its emitter,
30 s (0x004EF150). The white splinters over the barns are the original's: its texture for them is plain white. **Sound** (message 0x24,
0x007BC5C0): full up to 6 m, gone at 140 m times the size of the object. Both are kept loaded from the start of the race, so nothing is read while driving.

**Cost.** All 40 clips of the map take 194 KB, about 100 of them for falling. In Vita3K a race's scenery takes 0.15 to 0.2 ms a step while it
falls, dust included; an object that stands or lies costs a comparison. Not measured on the console.

To look at it: line `fall <s>` of the reference views (after `gate 9 0`), all of the race so long after their start; below 0 they stand.

## Mist cards and glows (`retail_decals.h`)

The mist over the lake south of the first camp is `RotShape_Z` billboards, one draw per quad. Their constants (slot 18,
c125..c127) share registers with the bone palette (slot 19, c125..c250), and the higher slot wins. `EnqueueRetailRotShape`
therefore releases the overlapping slots first; without that, a skinned object queued before them (a flag) moves the cards
away. `WorldDrawStats::billboardInstancesQueued` counts only cards whose own constants reach the shader
(`SlotReachesShader`). Checks: `billboards=` of the reference views (`tools/run_refviews.sh` fails when it is 0 in `south`),
`world_billboards` of the in-game run, and `tests/uniform_layout_test.cpp`.

The retail cards are additive (`SRCALPHA, ONE`) in linear light, under the tone curve. `directbb=1` tones in every pixel
shader, and adding toned values blows the mist out to a white patch. There the additive cards take a variant of
`scat_rotshape ph_base` (`kVarScreen`) that multiplies by the alpha before the curve, and `BlendMode::Screen`
(`INVDESTCOLOR, ONE`): picture + card x (1 - picture). `cardscreen=0` draws them as before. Original does not use it.

The number at +0x9C of a RotShape is its near fade: 0x008834F0 hands it to 0x00672950, as for a mesh. Four sets of the map
have one (200); they thin out as the camera comes near. The cards of the props use the same path
([PROPS.md](PROPS.md), "Turned pictures").

## Particle effects (`world_particles.h`)

`Particles_Z` holds the camp smoke, fire, sparks and dust. Parser: `ParseParticlesPayload`.

| Part | Retail code |
|---|---|
| Emission | 0x007D2FA0 |
| Step | 0x007D2560 |
| Draw, `scat_part.vhl` / `scat_part.phl`, vertex declaration 8 | 0x00841660 |

One draw per emitter, blended, no depth write. The vertex shader turns each quad to the camera; the corner is an index into
`C_USER0..3`. At most 512 quads and 48 draws per frame.

The vertices are in world space, but the light direction is in the space of the node, as for every other object. The shader
takes its y as the amount of sun, so a tilted node gets less sun: the glow at the red barrels of the first camp gets none
(trace: `DLIGHT_DIR.y` = -0.069) and only its emissive colour and the sky light remain.

Differences from retail:
- Collision (0x400) is not ported. The wind is (emitter flag 0x4000, 0x007D2FA0, `wind::Bend`): from 2 m/s on it pushes the direction of new
  particles by (.3 to 1.3) x (wind - 2, at most 14) and makes them up to 2.6 times as fast; the cone widens by the same factor. `windturn 0` leaves it out.
- A new effect is simulated for 10 s when its place is loaded, so that it does not start from nothing in view. This is an
  assumption of the port; retail loads places from farther away.

Check against the trace (triangles per emitter): camp smoke 44 + 40, port 42-44 + 40. Fire 24 / 8 / 18, port 58 / 6-8 /
18-20 when settled. The trace frame was taken shortly after a teleport, which starts the effects from empty: a port effect
started from empty has 22-26 / 8 / 20 triangles after 4.0-4.5 s, and its smoke column then ends at the same height as in the
trace (794-797 m against 794-795 m). Retail simulates effects outside the view too (0x00717BE0 only tests the hidden flag).

The red smoke at the Sand Dunes camp looked weaker than on the PC in one picture. Four pictures of the same place one after the other (2026-12-28,
Original) run from weaker to about as strong as on the PC: it is the moment, no rule is missing.

## Sand storm (`stormlook`, on as standard since 2026-12-26)

Code: `include/fuelgx/sand_storm.h` (shape, fades and fog), `ExtractSandStormPlaces` (places), `BuildGxmSandStorm` and
`DrawSandStorm` in `src/weather_daylight.cpp`. With `stormlook 0` the port draws its own invention instead: an open sheet of
sand, always 260 m ahead of the vehicle, with made-up pictures and storm clouds.

Read from `FUEL.exe`, `Param/pp001.tsc` (PP) and the archives:

- `SpecialEffectsSandMesh_G` (draw 0x005EA5F0, shape 0x005EA870), managed by `SpecialEffectsSandTank_G` (0x005ECB20).
  It belongs to nodes with the property `SAND` below a node with `STARTFX` (0x005C0710), not to the weather. Of all 150
  archives only that of CR54 has any: four, each with its own start box on the route.
- The wall is closed: 60 points round (PP 5381, the last on the first) and 8 up (5380), 180 m high (5389), the foot 20 m in
  the ground (5390), at 0.8 times half the box of the node, bulged by .15 (5382, 5383). It is 1.3 to 1.6 km across; the
  route of CR54 goes through all four.
- It stands still. A place on a spline is worked out in every step (`TIME`, 0x005C08B0), but the matrix handed to the wall
  is that of the start.
- Colour: mean ground colour under the foot times 1.5 t (5388), so dark at the foot. Material `FX_SANDSTORM01` of
  `SHARED.DPC`, blended: a white 256 x 64 picture whose alpha goes from 4 % at the top to full in the lower half, and
  1024 x 256 normals, taken twice.
- PP 5384 to 5386: the picture 5 times round, 1.1 up, moving .01 a second; 5394 to 5396: normals 4 and .6, moving -.05.
- Edges: `ph_sandstorm` fades by the angle between the wall and the view, so the sides of the ring melt away. Only the
  outer side is drawn (render flags 0x9D). All walls together fade with the distance to the nearest: whole from 100 m, gone
  at 10 m and inside (5397 to 5399).
- Near and inside a wall the air is thick with fog, not with grains: the fog of the weather (`Fog amount`) is at least 0 at
  250 m, rising to 1 at 20 m and inside (5392, 5393; written at 0x005ED57D, taken as a minimum in 0x005BBA30). So the
  view closes in while the wall fades. The colour is that of the game's own scattering: a sand-coloured sky where the sun
  comes through, blue-grey over the ground. Nothing else makes it sandy. All readers of the fog amount were looked at: the
  scattering (0x006409D0), the dust and smoke of the vehicles (times 1 - fog, at least .2; 0x005D86B0, 0x005D8420),
  the super cell clouds (0x005E3110, 0x005E3B20) and the size of the sky dome (1 - .75 fog, 0x007E2690). Sun, ambient,
  sky colour and exposure follow the hour and the clouds only (0x006408A0). The smaller dome changes no colour: worked out
  with the port's formula, the sky differs by less than .01 % at any fog amount.
- `SpecialEffectsSandTank_G` also makes 2,048 flying grains (`vh_sand`, a box of 17 m round the camera, one fixed bright
  colour), but every update ends by setting the number to draw to 0 (0x005ED58A, 0x005ED5A2) and the drawing loop skips
  a count of 0 (0x005F6E90). They are never seen, so the port has none.

Assumed: that the storm begins when the player's vehicle enters the start box.

Different in the port: a wall comes up in 2 s when its storm begins, our addition (`FadeIn`; in the original it is there at
once, wall 4 only 330 m ahead). The fog near a wall is the original's since 2026-12-28: the air thickens with the fourth power of the amount
(LIGHTING.md, "How thick the fog is"), gently at 250 m and quickly at the end. Until then the port took its root, which would have
turned the desert dark within 2 m, and softened that with curves of its own (`weatherfix 0`). The dust of the vehicles is not thinned by the fog. Heights and colours
of the foot are read once, when the race loads, where the original renews one point per picture; no alpha test; no smoke
at the foot of the wall (0x005EAE40). Cost: 0.5 MB of textures and
buffers made while CR54 loads, none in other races and nothing new while driving; one draw per wall, 826 triangles. The fog
draws nothing: it only changes the constants of the scattering, which every material works out anyway.

**Tornado.** A race has one when a weather text of its line `AddMissionParam` in `GameTsc/Story/hubinfos.tsc` says `TOR`
(0x005759C0): CR21 and CR36. CR55 has only a bit of `EMD_SetWeatherScenario`, which does nothing (LIGHTING.md, "Weather of the races"); the port showed a tornado there until 2026-12-28. CR9 has wind and clouds, and scenery that lightning strikes at seven places ("Scenery
that falls"). CR72 has snow. The port follows the weather too; `stormlook 0` brings back its own choice by name, with a tornado in CR9, CR72 and three challenges.

*Way* (0x00631BD0, 0x005B89E0, 0x005BE880): the big tornado ("Tornade", a `MotherTornadoAgent_G`) stands 300 m ahead of the start and
100 m to the side, the side to which the finish lies, and goes in a straight line at 25 m/s to the same place 300 m beyond the finish,
over whatever is in between. Three challenges are called `tornado race` (2505, 2511, 2723); their weather has no `TOR`, so the
original has none there: the starter of a race (0x00631BD0) looks at the weather of the race only. The name comes from a list of kinds of
course (0x00A01430) that is only used to write names (0x004F40F0). The port showed one until 2026-12-27.

*Shape* (`include/fuelgx/tornado.h`; numbers 0x005E6860, funnel 0x005E82D0, clouds 0x005E5E40, dust 0x005E8CA0; sizes are Param 5210 to
5265 of `pp001.tsc`): a funnel of 32 rings of 16 points, 60 m in radius at the foot and 460 m under the clouds. The clouds are 600 m over
its foot or 200 m over the camera, whichever is higher, and follow slowly; the funnel ends 250 m inside them. Its middle line is a
cubic curve: upright at the foot, the top going round 280 m from it once in two minutes, with a new bend every 5 s. Over it lie two flat
round discs of cloud, 12 km wide at +500 m and 4 km at +200 m, turning at 0.2 and 0.3 radians a second: they make the dark sky of these
races. At the foot 200 quads of dust circle 30 to 120 m from the middle.

*Turning.* Everything turns the same way: from +x to +z, clockwise seen from above. Force 0x00681540, dust 0x005E78D0 (angle falls), clouds
0x005E5E40 (falls), points of the funnel 0x005E7850 (rises from +x to +z, and the picture on it moves to larger u). The port's funnel was
mirrored until 2026-12-27, so its picture ran against the dust.

*What it does* (0x005BEA80, only while the player is within 2 km):

| What | Numbers | Original |
|---|---|---|
| Force on every vehicle and every object that has been moved | 30,000 N within 50 m (level distance) plus the body's radius, at its centre; at most 150 m/s². With n from the foot to the body, t = 1 - 0.25 height / 50 (0..1), k = 1 - 1.2 t: k n + 0.25 to the side + 0.15 up. So inwards near the ground, outwards above 33 m | 0x006810A0, 0x00681540, 0x00522830, 0x005315D0, 0x00710E30 |
| Takes a vehicle | More than 1 s within 50 m: it counts as wrecked and rises with 4 times its weight against gravity, until it is put back on its trail and repaired as after every wreck. The player too | 0x00528E40, 0x0052F370 |
| Lifts the opponents' drivers | Within 50 m: speed over the ground kept, 15 m/s² upwards, 5 rad/s round, damage 1 a second on all parts, dirt 0.5. Down again they stand and wait to be put back on the course | 0x0061E080, 0x00420020 |
| Breaks what can break | Within 50 m of its foot, player within 200 m. The pieces stand until something touches them | 0x00516570, 0x00515CC0 |
| Throws things | One every 1 to 2 s, player within 500 m: 9 stones, boards and beams, 6 trees, a car, a horse trailer. Small ones start 50 m from the foot and are whirled round with 100 m/s². Trees and large pieces fly at the player with 20 m/s. The car falls from 150 m ahead of the player, the trailer comes from the side. Car and trailer always hit vehicles, trees and large pieces when the player is within 250 m, the rest never. Gone after 5 to 10 s, large ones within 100 m after 30 s | 0x005BD590, 0x005BD430, 0x00533B50, 0x00533EC0 |
| Sound | [GAME_AUDIO.md](GAME_AUDIO.md) | 0x005BF5F0 |

*The original does not:* shake the camera because of it; use its camera that circles a storm (mode 0xB of 0x0040A160: nothing asks for
it, 0x00412FE0 only gets 5, 6 and 12); show the second funnel at the player (+0x39C is never set); tear standing objects or untouched
pieces loose (`IT_DYNOBJ_G`: 0x0070DC20 passes over what is still frozen). Small tornadoes come only from placed objects (0x00518DC0), and
no archive holds one. Not followed: planks at the foot (`FX_TornadeBaseBois`, 0x005EA0A0).

*Port* (`tornadolook` 1, read when a race loads; 0: the port's shape from before): the same with the original's pictures and programs
(`tornado.vhl/.phl`, passes 35, 37 and 38), and the same numbers for what it does. What differs:

- 32 quads of dust in Quality, 16 in Performance, 64 in Original, each as dense as those it stands for (`tornadodust`). Performance has
  the large disc of cloud alone.
- Dust and funnel come up from the ground over 15 m (`tornadoedge`, metres, 0: cut off hard). The original fades its dust by the
  depth behind it over 50 m; here the quads are cut at the ground and fade by the alpha of their points, without reading depth. The
  ground is looked up at four places 75 m from the foot, one in every step.
- It breaks one object every 0.1 s instead of all at once, and only while fewer than 96 bodies lie about, 48 in Performance (`tornadobreak`).
- Of each light model one piece flies at a time; pieces in all at most 17 in Original, 6 in Quality, 3 in Performance, without the trailer
  (`tornadothings`). Trees are chosen where trunks stand within 20 m of the foot; what the original's list 0x00A66870 holds is not known. The
  density of trees is that around the camera, not at the foot.
- After the finish it has no hold on anybody (`tornadoforce` 0: never).

`tornadolook 2` puts a tornado 900 m ahead of the start of every race, to look at it, a larger number as many metres ahead.

*Can the races still be won?* The tornado closes none of its three races, but the opponents' own driver does not win all of them, with it or
without it. `tests/challenge_rules_test.cpp` looks in two ways:

- A point on the course at a steady 160 km/h, no vehicle, career races against the plan of the highest difficulty: wins all three, with the
  tornado and without it; it is never taken.
- `challenge_rules_test drivers`: the opponents' driver in a simulated vehicle, in every vehicle that is admitted, at every difficulty, on
  gravel everywhere and without the objects of the map, planned for 90 % of the opponents' time. Races won, of so many:

| Race, difficulty 0 / 1 / 2 | with the tornado | without it |
|---|---|---|
| CR21 (2 vehicles) | 1 / 0 / 1 of 2 | 1 / 0 / 1 of 2 |
| CR36 (6 vehicles) | 0 / 0 / 0 of 6 | 0 / 0 / 0 of 6 |
| CR55 (5 vehicles) | 0 / 0 / 0 of 5 | 0 / 0 / 0 of 5 |

With the vehicles the race admits the tornado changes nobody's win. In CR36 it lifts 8 opponents and took the player's vehicle in 11 of 18 drives.

On the real ground, with the objects of the map and on the roads' own surfaces, the same driver wins CR36 at all three difficulties (193, 177 and
171 s, `BIKE_ROAD_5`) and CR21 at difficulty 0 (253 s). CR55 it does not win: 178, 168 and 166 s against a gold time of 153 s for
the highest difficulty. The three challenges called "tornado race" have no tornado: it wins 2723 (74 of 76 s), and not 2511 (138 s for 5.1 km of
road) nor the hunt 2505. Times, opponents and vehicles there are those of the data ([MENUS.md](MENUS.md)); this driver is about 8 % slower than the gold
times on the whole, so a loss says that it is slow, not that the race cannot be won.

*Cost* (emulator; the time on the console is not measured). Funnel one draw, 512 points; dust one draw, 12 points a quad instead of 4: 192 in
Performance, 384 in Quality, 768 in Original. Wreckage: one draw for every material of a piece in sight and again in every shadow map it
stands in, not one for all: with the tornado in view 3 draws more in Performance, 9 in Original. Its models take 617 KiB of main memory in
Performance and 1,097 KiB in Quality and Original, loaded with the race, no video memory. No new shader program, no pass over the whole picture.

## The objects at the gates of a race

Courses from the archives (0x004F4DB0): the parser clears the byte at +0 and gives every checkpoint type 0, so the race
code (0x004F73B0) creates nothing. It only shows and hides the popping checkpoints. Flags and finish line are nodes.

Courses from `.tsc` (`src/race_signs.cpp`; the signs are added to the world streamer, `SetAddedObjects`, and with them the helicopter
of a Chopper Chase):

- `EMD_SetCheckpoint x y z qx qy qz qw [type]` (0x005512C0): the rotation is read as an exponential map from the first
  three numbers. Without a type it is 2 for scenario 7 and 8, else 1.
- Type 1 has `CHECKPOINT_FLAG_RIGHT` / `_LEFT`, type 2 `_RIGHT02` / `_LEFT02`. At the next gate every type but 0 and 4
  also has two `CHECKPOINT_FLAG_LIGHT`. RIGHT is at -X of the gate's rotation, LEFT at +X, half the road width
  (0x004FDEA0) away but at least 8 m (`PP 360`), 0.3 m below the ground height.
- Start: `MISSIONSTARTLEFT` (+X), `MISSIONSTARTMIDDLE`, `MISSIONSTARTRIGHT` (-X), turned by 180 degrees, at least 20 m
  wide. The finish has LEFT, RIGHT and `MISSIONFINISHMIDDLE`, only without laps (`EMD_SetNbLoop 0`) and if it is not at
  the start. `EMD_HideStartEnd` (0x00552230): no start and no finish. In free ride the start signs of the races within
  1000 m stand (0x004F83D0).
- The original creates them from the object's name, and the port draws the `Lod_Z` of that name. They are solid where
  the model has collision shapes: the flags do, the lamps and the gantry between the start flags do not.

The courses the port makes from roads (not in the original) get start and finish signs; their checkpoints have no type,
so no flags.
