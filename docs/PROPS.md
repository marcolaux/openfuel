# Generated props (AutoMesh)

The original strews objects of the world archive over the land by the rules in `AutoMesh/AutoMesh.txt` and `AutoMesh/RoadMesh.txt`:
rocks, wrecks, sheds, billboards, whole farms and the fuel barrels. Addresses refer to FUEL.exe.

| File | Task |
|---|---|
| `retail_automesh.{h,cpp}` | Reads the rules (`0x0078A450`), says which prop a cell or a road has (`0x0078B6B0`, `0x0078E2C0`) and at which distance it is shown. No state besides the rules |
| `retail_props.{h,cpp}` | Keeps the list around the viewer in a worker thread, hands it to the streamer, collects barrels |
| `world_streaming.cpp`, "placed objects" | Finds an object by its name, loads its parts and draws them like the nodes of the world |
| `physic_collision.cpp`, `SetPlacedColliders` | The solid parts within 60 m of the car |

## Placement

There are four lists. Small props (radius below 10 m) have cells of 20 m, large ones cells of 50 m, and at most one stands in a cell. Props of
levelled places stand in the middle of the place. Props of `RoadMesh.txt` follow the roads at the `Frequency` of their rule.

- Each cell draws a chain of random numbers, one per rule. **The position of a rule in its list is part of the number**, so a rule whose
  object is not found shifts all the others. This includes the rules for turned pictures (`RotShape_Z`, for example `FX_CourseLoin`, see "Turned pictures").
- A rule applies if its number is not above `Probability` and road distance, slope, climate and biome suit it. One of the rules that apply is drawn.
- Clearings of races and points of interest are those of the plants, with the radius of the prop.
- The radius is that of the merged spheres of the node and its children. The view range is the largest fade distance of the parts x 3.972 + 20 m.
- `TakeStoneColor` tints the prop with twice the colour of the rock in the ground at its place (`gGouraudDefault`).
- An object is looked up first in the library of the world, then in the world itself; the first node with the name counts.
- Small and large props do not stand where a mesa or dunes raise the ground by more than a metre (`DuneRise`; the generator
  0x0078B6B0 asks 0x00789F90, that 0x007A27C0 and 0x007A2310; the metre is 0x009963B8). It holds for every prop that does not belong to a
  levelled place or lay-by, fuel drums and houses too. The port did not ask that until 2026-12-28: west of the Sand Dunes camp it had a board at (3815, 35509) that the PC does not have. In a
  sample of the whole map 292 of 31,343 props go (0.9 %), none is new or another one. Nearly three quarters are small stones and dead wood
  without a solid shape; 53 are solid (granite, fences, fallen trees, skeletons, 3 houses, 2 fuel drums). The solid shapes come from the same list
  (`RefreshPlacedColliders`), so they go with the picture. `propdunes` 0 in `perf.cfg` brings the old state back for a comparison.

## Distance

The ground is a quadtree with leaves of 24 m and more; a leaf splits when the viewer is nearer than 2.0625 times its size. A leaf shows its props
if it is smaller than 100 m (small), 400 m (large, places) or 200 m (roads). Above 30 m the radius must also be at least 3.3 % of the leaf, and the leaf
must lie within the view range; `NoOcclusion` switches both tests off. After that each part has its own detail levels and fade, as every node.

## Turned pictures

Some props are, or have, pictures that turn to the camera (`RotShape_Z`), drawn blended with the program of the lake mist:

| Object | What | Pictures | Fade, near fade |
|---|---|---|---|
| `HerbeHaute01` | tall grass, 1.8 x 5 m | 4 | 20, 0 |
| `FX_CourseLoin` | dust of a race far away, 74 x 68 m | 5 | 400, 300 |
| `FX_IncendieFake01` to `05`, houses and works named `*_FEU` | columns of smoke, up to 600 x 930 m | 1 each | 300 or 400, 200 |

The near fade is in the units of the fade distance: nearer than it x 3.972 m the alpha is multiplied by the cube of the distance's share (`0x008834F0` hands it
to `0x00672950`). So dust is whole from 1191 m on and smoke from 794 m on, and both are gone when one gets there. The port read the number before but did not
use it, also not for four pictures of the map itself with a near fade of 200.

`objauto` 1 lets the same distance follow the load ([CONSOLE_TESTING.md](CONSOLE_TESTING.md), "The parts of objects"; on in Performance and Quality).
`objlod N` (percent of the original's distances, 0 = as `lodscale`; 0 in all modes until the pictures have been looked at) brings only the coarser
parts of all world objects sooner; they fade out where they did. Placed objects load the part of that distance and not the finer one; one that is
loaded already goes when its room is needed, as before. Models of more than 100 m radius keep `lodscale`: the next part of the largest one stands
28 m beside the first. Shadows keep the parts of `lodscale` too, or take the ones in the picture where those are coarser. Counted on the PC along
the cameras of console races in Performance (it gives today's count of the console within 5 %), triangles saved per picture:

| Race | `objlod 35` | `objlod 25` | `objlod 15` | the last part everywhere |
|---|---|---|---|---|
| 57 (34,800 today) | 4,700 | 6,700 | 7,300 | 15,200 |
| 20 (33,500) | 2,200 | 2,700 | 2,900 | 14,500 |
| 3 (14,800) | 700 | 900 | 1,000 | 5,100 |

In Quality 35 saves 5,000 in race 57 and 2,300 in race 20. The last column includes the largest models, the others do not.

An object whose near side (its sphere) is within 20 m keeps the part of `lodscale` (`SelectPart`, world_lod.h). Without this rule 25 saved 8,800 and
5,900, but the deck of the bridge in race 20 changed under the wheels, the pivot of the piece being 40 m away, and the shadow of the pillar on it
nearly went: the fast shaders work out how far a shadow has faded (13 to 17.5 m from the lens) at the corners and cut it at 0 there, so on a triangle
that reaches from behind the lens to 19 m ahead the fading begins far too early. 6 m ahead it takes 70 % of the shadow, on the finer deck 13 %, and
0 % would be right.

**What keeps its look.** The coarser part of some models is seen as another surface. The last part of the fire engines has no specular map, and in
the sun they went dark, though its texture is not darker (proved with the gloss taken off the fine part: the body goes just as dark); the trusses of
the bridge in race 20 went from rust brown to dark green. So a model keeps the part of `lodscale` where the coarser one has lost its gloss, or where
the mean colour of its textures is another by more than 30 % of the brightest channel (`LosesLook`, `KeepLook` in `world_lod.h`; no names: 6 bytes
a part, noted when it is loaded). `keeplook N` is the number of triangles a picture may spend on this, 2,200 in Performance and Quality, 0 (off) in Original. One
piece of the bridge takes 1,665 to 1,949, one cab of a fire engine 1,939 or 2,117: there is no part in between. Nothing changes in full view
because of the room: what is kept stays for as long as it is in view, and what found no room changes where it always has and waits until it is out
of view, or near enough for the finer part anyway. So two models never take turns. Along 800 cameras of a console race each (Quality, all at 35,
before what walls hide is taken out):

| Race | extra triangles a picture | most in a picture | most in the slowest quarter (chip) |
|---|---|---|---|
| 20 | 1,236 | 2,117 | 1,949 |
| 57 | 174 | 2,117 | 2,117 |
| 3 | 118 | 1,939 | 1,939 |
| 1 | 58 | 2,117 | 2,117 |
| 2 | 27 | 2,117 | 2,117 |
| 47 | 44 | 2,117 | 2,117 |

Where more of them stand together than there is room for, the first in the list win: at the start of race 20 all would take about 4,500, and one cab of
a fire engine is dark there at 35. With the rule before it (every model of up to 10 m radius, no limit) single pictures took up to 6,730. Large bridge pieces of this kind were met in race 20 only.

**Left out by size.** `objminpx N` leaves out what has a projected radius of less than N pixels (3 in Performance and Quality, 0 in Original; whole
objects, and pieces of them by themselves). A larger N for everything would take what marks the track, in all fifteen races of the career: with 6 the red
and white barriers come at 153 m (field of view 82 degrees), arrow boards at 104 m, flashing barriers and small arrows at 51 to 61 m, with 3 at twice that.
So `objheavypx N` (6 in Performance and Quality since 29 December, 0 = off in Original) has its own limit for what has 600 triangles or more in the part that would be
drawn. It fades over a quarter above the limit: with 6 from 7.5 to 6 pixels, a car of 2.8 m radius from 117 to 146 m. Such marks have 12 to 584 triangles.
What is more than five times as long as it is high is not touched either: the double guard rail between the lanes of the highways
(10.8 x 1.2 m, 808 triangles, one level) stands in long lines, and from the side at 300 m the line broke up. Counted in the fifteen career
races and 250 challenge courses, these things near a course do reach the limit: the start signs left and right (633 and 731), and four
models without a name in the data: `23c2db83` at the starts (656), `a49d5acc` (712), `8bdfea3e` (1,088), the light buoys along the
container bridge of race 8, and `26ab14e6` (766; flat, so it stays). The buoys and `23c2db83` fade out by themselves at about 190 and
220 m in Performance and Quality, before a limit of 6 is reached.
Shadows are not affected. Counted along the cameras of a console race in Quality, `objheavypx 6` saves 2,300 triangles and 2 draws a picture in race 20 (two
kinds of scrap cars with a single level of 2,242 and 3,507 triangles) and nothing in race 57; the fade gives a part of that back.

A rule by the size on the screen for the choice of the part was tried in the same program and left out: the decks and pillars of the bridge in race 20 are small models
scaled up and stay large, and few triangles were saved there.

Vehicles: opponents, traffic and the Maverick are always drawn with level 3 of 4 (2,500 triangles, 14 draws), and only 3 of 78 vehicles have a fourth; their
drivers with the last of three (330 triangles). There is nothing simpler in the data to choose by distance. `vehminpx N` (tenths of a pixel, 0 = off, off in all
modes) leaves out the ones whose projected radius is smaller, the driver by its own 0.7 m; with 20 a car of 4.4 m goes at about 340 m and its driver at 110 m.
`riderlod N` (0 to 2, 0 in all modes, read when the driver is loaded) is the level of the player's own driver: 4,378, 1,561 or 330 triangles. The player's
vehicle stays at level 1: at level 2 there are no dents in the data (76 of 78 vehicles), and other loose parts (49).

Both distances follow the preset (`lodscale`), and `objview` ends the picture at 300 m in Performance and 600 m in Quality, so Performance shows little of it.
`objfar N` (metres, 0 = off, off in all modes until it is measured on the console) gives what still looks large at that end a view distance of its own: an
object ends where its radius covers fewer than `objfarpx` (8) pixels, at `objview` at the earliest and at N at the latest.
Counted by a host program at places along each race, looking all around (mean number of pictures drawn; at most 67, 20 and 8 of smoke in race 22):

| Race | Original | Quality | Performance |
|---|---|---|---|
| 57 | 5 | 3 | 0 |
| 20 and 3 | 0 | 0 | 0 |
| 22, the most smoke | 39 | 12 | 2.4 |
| 58 | 34 | 10 | 1.6 |
| 24, the most grass | 20 | 6 | 3.4 |

`propcards` 0 in `perf.cfg` or a `set` line leaves them all out, to measure their cost; the line `REFVIEW PROPS` has `cards=drawn/listed`.
They cast no shadow and nothing collides with them. A prop that was hit takes its pictures along.

## Loading

The streamer keeps meshes and textures of props in the same store as those of the world, which go first. A worker thread reads the missing ones, the
nearest first and at most 4 meshes and 512 KiB of textures per job; the update of the sectors (4 times a second) takes them over. A prop is drawn when
all its textures are there. After a jump of the viewer everything is loaded at once. The first camp needs 10 MiB of textures, 6.8 MiB of them for props,
so the budget of `fuel_ingame` is 12 MiB.

**The list of a new place is made beside the loading** (`propsahead` 1; 0: before anything else loads). It only computes, 3.6 to 9 s
on one core of the console, so nothing has to wait for it but the props themselves:

- `RetailProps::Ahead` takes the props of the old place away, starts the list and returns. The next `Update` there waits for it. A
  second `Ahead` for another place or race gives the first list up half way.
- `StreamEventPlace` calls it before the terrain. Archives, terrain, vehicles, ground and plants go on meanwhile. `FinishPlaceProps`, after
  `FillPlace` and still behind the loading picture, waits for the list, loads the meshes and textures and makes the solid props solid.
  So no vehicle moves and no picture is drawn before them. Who loads a place without `FillPlace` gets all of it from `StreamEventPlace`.
- At the start the list begins as soon as the rules are read (`AimPlace` in `loadGround`), for the camp of the save, long before that place
  is loaded.
- The log line `PLACE: props list of ... ms made beside the loading, waited ... ms for it` says what is left of the wait.
- A restart at the same place is no jump and works as before.

**After a jump several threads generate** (`propsthreads` 3, the one of the job counted; 1: as before). They take rows of cells and
roads and only note what the generator says; the thread of the job then puts the list together in the order it always has, so the number
of threads cannot change it (`retail_automesh_test` compares 1 to 4 at eight places). Each thread has its own copy of the generator with its
own ground caches and ends with the list. While driving, one thread is enough.

**A collected barrel** makes the game thread list the parts of the props again, about 3 ms in Vita3K (log line `PROPS: ... barrels
collected, their list put right in ... us`). Taking only the barrel out of the list was tried and saved nothing (4 ms); most likely the time goes into
`SetPlacedParts`. In a race no barrel is collected, so nothing of this runs there. The csv columns `proplist` (the whole step of the
props) and `proptake` (taking a finished list over) show the rest.
The streamer keeps the solid shapes of the props until its next step, up to a quarter of a second, and the car needs less from where it
collects the barrel, so it often hit the barrel that was already gone. `CollectBarrels` therefore names its parts, and
`LooseObjects::Remove` takes them out of the collision world in the same tick. The barrel is collected 4 m from the middle of the car,
or 1.4 m from the corners of its hull where that is more: the hull of some trucks goes 3.9 m forward, and they stood before the barrel
without getting it. Both are choices of the port; how the original does it is not known.

In Vita3K a step of the sectors takes 3 to 5 ms with props, at most 1.7 ms of it for uploads. Single steps of 15 to 40 ms come and go at other places
in each run of the same way, while the other steps with the same work stay short: threads that wait for a busy machine. Not measured on the console.

## Fuel drums

As the original since 27 December 2026. Before, every drum paid 50, and a drum once collected was gone for good, together with all
others whose place fell on the same of 256 bits.

- `IT_Fuel01` is a single drum and pays 100, `IT_Fuel02` is the group and pays 400: `clone.tsc` gives the first the class `IT_DYNCOLLECT1_G`
  (value 100, `0x0051D900`), the second `IT_DYNCOLLECT2_G` (400, `0x0051DAD0`). A group counts as four in the profile (`0x0051D600`).
- With a group the single drums within 5 m of it are taken too, without a second payment. The original only marks them as taken and leaves
  them standing; here they go with it. Hardly ever seen: at most one prop stands in a cell of 20 m.
- "Taken" is a flag of the object in memory (+0xA4), 0 whenever the object is made anew (`0x0051D460`, `0x0051D540`, `0x0051D5B0`). It
  would be made anew after driving away and back, but the drum that was hit is in the list of the 128 circles (see "Being hit"; 1 m,
  `0x00531F20`), and nothing is made there. Only being set down 400 m or more away empties the list (`0x0057E650`, `0x0057EDE0`,
  `0x00640E20`): camp, helicopter, start of a race. A new start of the game begins with an empty one.
- So here: a drum that was taken adds a circle to the same 128 as everything that was hit (see "Being hit").
- The save has the count only, in the 32 bytes that were the bits; version and size are the same. The bits of an old save are counted once.
- The notice shows what was paid and the total, as the page `infofuel` does (`0x004AFD80`); text 5937 ("50 units") is not used by the code.
- Assumed: the original pays on touching. The port takes the drum a little before (see "Loading"). In a race the port takes none; `0x0051D600` does
  not ask for a race, whether drums stand there was not checked.

## Being hit

`0x00778650` makes each part of a queued prop an agent of the clone class of its object (`0x007305E0`), so a prop breaks
or falls over like an object placed in the map (`LooseObjects`, docs/VEHICLE_DYNAMICS.md). What becomes of it, as the original does it
and as here since 27 December 2026 (before, a prop that was hit lay there until a race started or ended):

| Rule | Original | Port |
|---|---|---|
| Every object that is hit, of the map too, leaves a circle of 1 m where it stood; no second one inside a circle; 128 at most, then the oldest goes | `0x00531F20`, called once per object by `0x00531710` | `LooseObjects::touched`, `RetailProps::Hit`, `prop_circles.h` |
| When the generator makes the props of a piece of ground, it leaves out each part that would stand in a circle | `0x00778650` asks `0x00531F90` for every part (`0x00778AEB`) | `RetailProps::Impl::ListOpenParts` |
| A prop that was hit no longer belongs to its ground. It stays, lying or broken, until the camera is more than 500 m from it | `0x00531660` | `LeaveFar`; `LooseObjects::Restore` forgets the body in the same step |
| So whoever comes back finds the place empty | | |
| It stands there again once 128 newer circles have pushed its own out **and** the ground was made anew, which only happens out of reach. Nothing appears before one's eyes | the ring alone makes nothing | `absent`: parts that the ground has but that were not made with it |
| Being set down 400 m or more away (camp, helicopter, start of a race) empties the ring and makes all ground anew | `0x0057E650`, `0x00640E20`, `0x00641680` | `ForgetCircles` |
| Start, restart and end of a race: everything that still exists stands up at its place. The circles stay, so what was already gone stays away if the start is nearer than 400 m | `0x0062BAA0`, `0x00515BE0` | `LooseObjects::Reset` |

The part is taken out of the list before its body is forgotten, and the list is what both the picture and `SetPlacedColliders` use, so
neither is there without the other. The ring is not saved; the original does not save it either.
One thing is left: a prop that falls 500 m below its place is removed there, here it goes back to its place.

## Solid and seen

What a car can run into near it has to be in the picture (`solidseen` 1, 0 as before 27 December). Performance used to break that: `vegdense` 50 left out
about half of the trees and bushes and kept their trunks, and `lodscale` 50 let a small breakable object fade 29 m away. Now, up to 60 m from the car:

- a tree or bush with a solid trunk is drawn whatever `vegdense` says, trees to 120 m, bushes to the end of their reach, their shadows to 60 m;
- a solid object fades no nearer than 60 m, or where the original lets it fade if that is nearer (`SolidFadeScale`);
- a prop is solid only once it can be drawn (`CanBeDrawn`): its mesh is loaded with its textures;
- collision meshes smaller than a hand are left out. Races 17 and 20 have single sheets of 14 x 10 cm, 0.8 m over the ground, with a material that is never drawn.
  Whether the original stops a car there is not known.

`solidcheck` N looks every N pictures at everything solid within 60 m and in view, writes a `SOLID` line for each thing that is not drawn (what, where, how
near, why) and every 100 checks the sums. Checked in Vita3K in Performance and Quality: races CR2, 3, 17, 20, 40 and 58 (forest) and a way through that forest in
free ride. Before, about half of the plants within 60 m were missing in Performance and none in Quality; now none is, and objects are only missing beyond 55 m.
Cost in Performance (draws / triangles a picture):

| View | before | now |
|---|---|---|
| CR58, start / forest | 246 / 111,067; 186 / 76,966 | 247 / 111,134; 196 / 78,401 |
| CR20, start | 364 / 146,977 | 366 / 146,985 |
| CR2, start / forest | 312 / 141,610; 174 / 70,494 | 315 / 141,681; 182 / 71,211 |

The time on the console is not measured yet.

## Checking against the original

`retail_automesh_test` has the positions of the trace. State at the first camp:

- The generator against the code of the original in an emulator, within 1 km: small 3507 of 3515, large 281 of 281, places 8 of 8, roads 787 of 803.
- All 7 props that the trace draws are there, with the same matrices (up to 0.002 m; axes up to 0.0001).
- Two props that the generator would put on race courses are absent in both.
- One prop too many: `FireTower_DYN` at (-50038, -30497), 1219 m east of the camp. The code of the original places it in the emulator too, but the trace
  does not draw it. The reason is not known.

## Not done

- The six names of the rules that the archive does not have (`DebrisToute_Pneu`, `HangarBois03_FEU`, `HangarMetal05_FEU`, `RouteFermee02`,
  `BillboardSupCR10_E`, `BillboardSupCR10_M`) are missing in the original too.
