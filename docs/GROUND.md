# Ground: exactness and tile buffer

The generator (`src/retail_ground*.cpp`) follows the functions of the game named in its comments. This page holds what is
known to differ, and how the tiles share their vertex buffer.

## Heights compared with the PC version

Vertices of six frames of the Direct3D trace around the camp (`spawn`, `south`, `west`, `north`, `east`, `drive`) against
the vertices of our tiles: 80 places differ by more than 2 cm, all on roads, most by less than 5 cm. The rest agrees within
about 1 cm.

| Where | Difference | Cause |
|---|---|---|
| (-51472, -30368), (-51464, -30404), (-51520, -30240) and their neighbours | 0.06 - 0.20 m | Order in which roads were loaded. A road takes its shoulder from the widest one looked at before it, newest first. The game loads squares of 500 m around the camera from high to low z, then x; we use the order of a fresh load, which explains 1072 of 1075 lines there. Roads loaded later, while driving, come first in the game, so its heights depend on the way taken. The function of the game itself, run on a fresh load, gives our heights at these places. |
| (-51285, -30299) | 0.04 m | The same function of the game gives both heights, depending on where the camera came from. |
| other places on roads, e.g. (-51784, -30464) | up to 0.05 m | Our base height is 0.3 mm higher on average (spread 0.8 mm): the FPU of the game rounds down at every store. Roads keep their height every 2 m in whole centimetres, and beyond the end of a segment that step is continued. |

Compared with the functions of the game directly (2 m lattice points within 1.2 km of the camp), 11 of 1074 roads have a
stretch with another height profile, by up to 1.0 m along the road and 0.26 m on the ground. The largest is the path at
(-51116, -31436). The cause is not known: single samples of the ground under them differ. None shows in the trace.

Beyond +-70 km the maps are mirrored. For z the game copies one value over the whole row while it does so; so do we.

## Tile buffer

All tiles share one buffer of 393,210 vertices (`src/retail_ground_pool.h`, 27 MiB). Need along the 5 km tour, at most:

| | tiles in view | with look-ahead | with the reflection cube |
|---|---|---|---|
| Original | 76 % | 90 % | 98 % |
| Balanced | 42 % | 46 % | 53 % |
| Performance (`groundsplit` 50 / 70) | 32 / 35 % | 36 / 40 % | no cube |

Measured before the walls between tiles of two sizes (`groundedges`), which add 3 %. In Original the buffer was nearly full already: in the
host test's drive of 10 km 32 finished tiles are turned away at first (none before) and come later; no place is ever without ground.

If there is no room for a finished tile, others give way in this order: out of use, for the look-ahead, for the reflection,
waiting for their neighbours (the farthest first). A tile drawn in the last frame never does, and it stands in, however
many levels finer or coarser it is, until the tile that belongs there has room. The finished tile waits for the GPU to be
done with those that gave way. Tiles are generated 200 m beyond the view distance. `tests/retail_ground_test.cpp` drives
through this with the real buffer and with far too small ones and checks that every place in view has exactly one tile.

The run log has `ground_hole_frames` (frames with a place without ground, must be 0), `ground_waiting_max` (tiles waiting
for the GPU), `ground_dropped_max` (tiles or parts thrown away), `ground_cut_max` (of these, parts missing in the picture
because the draw list of the frame was full, must be 0) and `ground_vertices_max`. On the tour of Original up to 4 tiles in
one frame find no room; all of them were for the look-ahead, for the reflection or no longer needed, and are generated
again when there is room.

A face of the reflection cube that does not fit into the index buffer of the frame keeps its old picture and is tried again
in the next frame. This happens right after a jump, while finer tiles stand in for those of the cube.

## Snow on steep slopes

Snow goes by the height and slope of the **map**, not of the finished ground: 0x004DE750 hands 0x004DE850 the normal at +0xE0 and the
height at +0x190 of the point, which 0x006B9A40 fills from the map (0x006AC460). The finished normal is at +0xC0. Until 2026-12-28
the port took the finished height and normal, so every step and bump of a snowy hill lost its snow and showed dark rock: the slope at the left of
the Mount Rainier camp, light grey on the PC. The other layers were checked too; they already used the right normal.

There is no snow below about 2500 m, so nothing changes at the camps at the Grand Canyon, Salt Lake, Crater Lake, Sand Dunes and Yellowstone or at the
start of CR2 (host program, 1.2 km square each). At Mount Rainier the mean snow of the steep places (more than 41 degrees) goes from .15 to .75. Over the whole map (a point every 310 m, 18,427 of them above
2500 m) it goes from .07 to .43 on the steep ones and from .815 to .844 on all.

Mount Rainier 22:00, Original in Vita3K, same base, R/G/B (sRGB). The camera is a little different on the PC:

| | PC | before | now |
|---|---|---|---|
| slope at the left | 42/22/11 | 26/14/8 | 36/24/15 |
| slope and rock above it | 34/18/10 | 19/10/6 | 22/15/10 |
| snow at the right | 51/31/18 | 33/16/10 | 43/21/13 |
| ground in front | 35/17/11 | 40/21/14 | 38/19/12 |

The brighter slope also turns the exposure down, which is why the ground in front gets darker, as on the PC.

## Cracked clay of the dry plains

Material layer 24 (0x006BB670) is the share of map 18 (plain) less the road. The original takes it off all other layers and
draws it itself, bitmap `e26f85e1`, without a second variant. Until 2026-12-27 the port only took it off, so pebbles lay on
the salt lake and in the canyon where the original has smooth, cracked plates.

## Bare soil

Until 2026-12-28 the port had no layers 0 and 1. They are the bare soil between the tufts, on every meadow and in every desert: dry
earth with cracks, bitmap `ebb815d6` (0) and `1324a21f` (1). The weight is made at 0x006BBB67 as `(1 - grass) * rest`, where `grass *
rest` is layer 30, and split between 0 and 1 by the same noise as the other pairs (0x006BBD16). The decompiler loses these two stores, so
they were missing here; only fields (0x006BBBCB), where the soil goes to layer 10, had them. The other layers took the share, in
proportion, so the ground had too many pebbles and too much grass and moss.

This is also what the dark cracks round the car at the Grand Canyon camp are, which had been taken for a wrong bitmap in one session
of the PC game: they were there again in a fresh session.

Found by reading the memory of the running PC game: it keeps 160 x 160 ground points round the car with their four layers and weights
(world + 0x4F4 + 0x4498 + 0x436D8, records of 0x50 bytes, layers at +0x3E, weights at +0x3A), and the groups of triangles with their three
layers (world + 0x5B1F4, records of 0xBC bytes, layers at +0xB2). At the ISLANDS camp 18.6 % of 5953 points were equal before, 99.8 % are
now. Four of them are in `tests/world_terrain_test.cpp`.

Groups of triangles per tile (24 and 48 m tiles, small groups dissolved): Grand Canyon 7.8 before, 4.7 now; Salt Lake 2.1 and 3.2; Sand
Dunes 4.0 and 4.9; ISLANDS 8.8 and 9.4; the start of race CR2 8.2 and 8.0. The bitmaps were in memory before.

### Burnt soil

Where the dark map (slot 13) is set, the soil is mixed towards `(0.2 - sum) * 0.75 + sum` (0x006B9F40). `sum` is red + green + blue: the
three weights at 0x00A066F0 are 1. Until 2026-12-28 the port took red alone, and burnt ground was too dark: 0.18 where the PC has 0.25.
At the VALLEY 2 camp the colour of 18,346 points was off by 0.074 on average before, 0.0015 now. The map is above 0.3 on 14 % of the
world and above 0.5 on 9 %; of the 19 camps it touches VALLEY 2 and CRATER OF THE MOON, and a little BOYSEN CANYON.

### Lay-bys

Beside large roads the game levels places of its own (0x00799910; `GroundField::SiteCandidate`). A new place (0x0074CB50) starts with
1.0 for bare earth (+0x84) and 1.0 for dirt (+0x90): trodden earth with some patches of grass. Until 2026-12-28 the port started both with
0, so meadow and tufts grew over the lay-bys. The other starting values agree: strength 1 (+0x80, then 0.8 except for kind 1), +0x94,
+0x98 and +0x9C 0, no height map (+0xA0 = 0xFFFF), priority 0x80 (+0xA3), not round (+0xA5), potholes (+0xA6, off for kind 1), +0xA7 and
+0xA8 0. The segments of ditches and heaps next to it (0x0074CF90, 0x0074CE00) start with no values, those of roads (0x006F15F0) with open
ends.

Trees and bushes kept off these places before (0x007831E0, 0x0079A850). Grass follows the turf of the ground, so it was wrong and is right
now. Ground points equal to the PC, before and now: 84.7 and 98.3 % beside VALLEY 2 at (-35553, -2044), 89.5 and 99.4 % on race CR13 at
(-3830, -4205), 87.3 and 98.7 % on race CR38 at (49235, 6725). The courses of the 64 career races pass 1,488 such places within 25 m; on
364 of them more than 30 % of the area loses its tufts.
