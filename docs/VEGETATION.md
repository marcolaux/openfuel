# Vegetation

`src/retail_vegetation.cpp` grows the same trees, bushes and tufts of grass as FUEL.exe, `src/retail_vegetation_gxm.cpp`
keeps the tiles around the viewer in vertex buffers and draws them with the original `ground_rotshape` shaders.
Nothing is stored in the archives: every plant follows from its lattice point, the noise table and the world grids.

The original runs the x87 unit with rounding down, so every float to int conversion is a floor and stored floats are
rounded towards minus infinity. Both decide which cell a point falls into.

## Trees and bushes

One candidate per point of a 20 m lattice, moved by a noise byte (1.2 m steps). It grows when (`0x00783D60`)

1. the smooth ground is not steeper than 30 degrees and, for trees, noise < density (grid 7 and a 500 m fractal);
2. the nearest smoothed road is farther than the clearance of its type; on the embankment the slope must be below 45 degrees;
3. there is no gulch, heap or early flat place (`0x007831E0`), lake (levels of `0x006FFDD0`), field, clearing box, race or point of interest (below);
4. the cliff share **at that point** is at most 0.1. The 2 m cliff lattice of the drawn ground gives wrong answers here.

It stands on the nearest node of the 1 m ground lattice. The type is drawn from the scripts of the GenWorld LOD groups
by eight biome values, cached per 20 m cell as in the original.

### Races and points of interest

The plant generator asks `0x00557650`, which tests the clearing boxes (`0x006404A0`) and two more lists. A plant counts as a circle of 5 m.

- **Races** (`0x004F8A80`): start, finish and gates of `miss_official.tsc`, `missChallenge.tsc` and the MISSION_COURSE nodes of the
  world. The free radius is `((n + 1) / 2 + 1) * 10 + w` around start and finish (n opponents, from `AddMissionParam`) and
  `25 + w` around a gate; w is the half width of the road the point lies on (`0x006D1D70`), or 20 m beside a road.
  The original looks races up in a grid of 156.25 m cells (origin -5000 m), filled while n still has the value of the race definition,
  so a plant inside the circle but across a cell border can remain. Three bushes at the first camp do.
- **Points of interest** (`0x004ED9E0`): 25 m around each entry of `poi.tsc`. From the code only, none is near the captured views.

## Grass

One candidate per square metre (`0x007DD910`), with the ground record of the nearest 1 m node: it grows where the turf share is
above 0.3. The climate selects among three neighbouring ones of the eight cells of the atlas (GenWorld material slot 40), a tuft is up to
twice as high on hard ground (`stony`, `+0x234` of the surface, byte `0x4A` of the ground record), the roots have the
ground colour and the blades the soil colour. A tuft is a card of five vertices.

## Drawing

| What | Range | Tile | Shadow slices |
|---|---|---|---|
| Near meshes of trees and bushes | 0 - 147.5 m | 80 m | all |
| Grass (shader 0x28) | 0 - 58.5 m | 16 m | none |
| Bush cards | 132.5 - 275 m | 80 m | all |
| Tree cards | 132.5 - 1250 m | 160 m | all |

The slices are those of the code (0x00A05280, see [LIGHTING.md](LIGHTING.md), "Land in the nearest slice"). Until 2026-12-28 slice 0 had no plants and slice 1 no cards.

A picture has room for 128 K indices and 96 batches, shadows included. The picture itself is filled first, then the slices from near to far; what does not
fit is left out batch by batch. Before 2026-12-28 the shadows came first and a view that did not fit was dropped whole: in Original CR2 lost every tree at 450 m.

One draw per tile kind, texture and fade range. Tiles come from one worker thread, nearest first; after a jump of more than 300 m
the main thread waits for all of them.

In the heliport flight and the race start flight, grass tiles within 4 m of the lens are left out while the lens is less than 4 m
above their highest tuft (`WorldCullView::clearLens`): tufts there showed as dark shards in the sky (seen in Original and Quality;
Performance drew no grass until 26 December; since then half the reach and half the tufts). Not checked whether the PC shows them.

Trunks are solid but do not break (`0x00785200`): `CollectTrunks()` hands them to the vehicle step as boxes that push sideways
only (`docs/VEHICLE_DYNAMICS.md`). Performance draws half of the trees and bushes (`vegdense` 50), but near the car every one with a solid
trunk ([PROPS](PROPS.md), "Solid and seen").

`treedense N` (percent, 0 = as `vegdense`, off in all modes, not measured on the console) brings back trees of the main view only; bushes and shadows keep
`vegdense`. As solid trees near the car are drawn anyway, it adds the far ones, two triangles each. It is what one misses most against the PC: half of the dead trees on the
ridge of CR24 and of the conifers of CR38 (in CR57 too, against Original: there is no PC picture). The numbers are in [CONSOLE_TESTING](CONSOLE_TESTING.md), "Nearer to the PC".

## Checking against the original

`tools/vegetation_dump.cpp` writes the plants, their vertices and the grass around a point on the host; `d3d9trace meshes`
(see [TRACE_TOOL.md](TRACE_TOOL.md)) writes the vertices the game drew. State at the first camp:

- grass: 11562 of 11562 tufts of the four captured views at the same place with the same corners and colours (nearly all have
  the smallest size there, so these views say nothing about the height; CR47, about 120 m after the start, does);
- no tree or bush too many in the four captured views (16 before the rule for races);
- trees and bushes: 22423 of 22485 vertices. 58 of the rest belong to 15 plants whose type depends on the order in which the original
  happened to ask for them. The other 4 are one bush at (-51514.0, -30100.0): it stands 46.2 m from the fourth gate of CR3-Yell-CT, whose node is
  5.29 m from a road with a half width of 5.0 m, so the rule gives 25 + 20 + 5 = 50 m. Why the original grows it is not known;
- 3100 of 3102 trees that the original code, run in an emulator, places within 1.2 km.

The rocks, wrecks, signs and houses the original strews by rules are in [PROPS.md](PROPS.md).

## Load time at startup

The game logs `startup ms(read ms, reads, size): ...` (one entry per part) and `startup terrain ms: ...`.
Console numbers only; Vita3K is about ten times faster and says nothing about the time on the Vita.

| part (ms)        | build 41b5141 | 79da22c | 51f72e3 |
|------------------|--------------:|--------:|--------:|
| shared           |           260 |     341 |     335 |
| courses + spawns |   1387 + 2089 |    2577 |    2576 |
| streamer         |          1835 |    1306 |    1306 |
| pilot            |           933 |     927 |     928 |
| terrain          |         45618 |    8380 |    4402 |
| vegetation index |          1556 |    1104 |    1108 |
| vegetation       |          4722 |    3157 |    3165 |
| props            |             - |     201 |     198 |
| ground           |          3437 |    3409 |    3408 |
| wrecks           |            76 |      79 |      77 |

The parts of 51f72e3 sum to 17.5 s. Shader loading (about 4.8 s, measured by the performance work) comes on top.
The goal is a usable menu below 15 s; what the menu does not need may load behind it, without a longer wait on
entering the world.

What made the difference:

- The terrain takes only the records it reads from the big blocks of USA1.DPC and does not walk the streamed part
  (no archive holds a terrain record there). A read-ahead over that walk had read most of 660 MB (45.6 s).
- Courses and hub spawns come from one walk; the read window reads 128 KiB only while a walk runs on.
- Road points are decoded once. The landscape (maps, flats, lakes) is computed on a second thread while the roads are
  read and parsed (console: landscape 990 ms, roads 2553 ms, side by side).
- A streamed record whose body is wanted is read in one piece. Not timed on the console; in Vita3K it lowers the
  pilot part from 98 to 54 reads but vegetation only from 649 to 632.

Open, in this order:

1. The vegetation part's small reads (console: 2.2 s of reading for 649 reads and 6.7 MB). Most are not streamed
   records. First step: log `io_meter::reads` between `VegetationWorld::Load` and `LoadTextures` in
   `RetailVegetationRenderer::Init`, then find the call site that reads record by record.
2. Ground (3.4 s, 1.9 s of it reading 21 MB in 33 reads).
3. Courses + spawns (2.6 s), streamer (1.3 s), vegetation index (1.1 s): several of them walk the same blocks.
4. Only then a cache file the game writes on its first start (key: size and date of the archives).

## Colour above 1

`ground_rotshape.vhl` hands twice the ground's colour times the extinction to the pixel shader in `COLOR0`. On red desert soil the
red of it goes above 1. D3D9 does not clamp that, the Vita does, so in Original the dry grass and bushes of the Grand Canyon
were grey-green instead of straw brown (red to green of a tuft: PC 2.06, port 1.22) until 2026-12-27. Both translators now pass it in
`TEXCOORD9` ([SHADERS.md](SHADERS.md)). Performance and Quality use a program of their own that multiplies in the vertex stage; they
were right before.
