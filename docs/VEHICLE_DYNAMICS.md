# Vehicle dynamics

`src/retail_vehicle_dynamics.cpp` is a port of the vehicle step of the PC game. It moves the player's vehicle and the
nearest computer-driven ones. `StepVehiclePhysicsWithSpec` and `StepComputerVehicle` (`src/vehicle_specs.cpp`) feed it
and copy the result into `VehicleState`, which rendering, audio and HUD read. A vehicle without a parameter block does
not move by itself.

## Inputs

| Input | Source |
| --- | --- |
| Tuning values 1..677 | `VehiclePP` block in `Param/VehiclesParam.tsc`, kept raw in `VehicleSpecEntry::retailParams` |
| Wheel positions and radii, hull box | `<dynName>` object (class `0x73DC6A13`) in the category archives, see `ParseVehicleShape` |
| Surface | 18 `SP_*` weights and water depth per wheel from `SampleDriveSurface`, mixed by `MixRetailSurface` |
| Unevenness | `SampleDriveNoise` at each wheel |
| Ground | Triangles of 4 m cells and the plane under the centre of mass, from the terrain callback. A cell whose edges are bent at their middle (cosine up to 0.9997) becomes a fan of up to eight around its middle (`0x0077F510`) |

The sphere order in the `_DYN` objects differs between vehicles, so wheels are assigned by the material name of the sphere
(`DYN_FL`, `DYN_BL`, `DYN_FR`, `DYN_BR`, `DYN_L`, `DYN_R`, table `0x00A6678C`) and drawn at the bones of `0x00A022A0`.

Five vehicles have six wheels. Wheels 4 and 5 use the rear parameters, with these exceptions of the original: their wheel
inertia (`0x00520D40`) and radius (`0x005213C0`) are the front ones, the slip averages (`0x00523AE0`, `0x00523B60`) and the
steering aim leave them out, and the third anti-roll bar (`0x0052C900`) has the front rate and pushes at the hub of wheel 3
when the left side is more compressed.

Sign conventions: the step uses steer > 0 = right and lean > 0 = forward like the original. `VehicleInput` has
steer > 0 = left and pitchInput > 0 = back; the adapter negates both. World axes: `docs/CONVENTIONS_CHECK.md`.

## One frame

1. Pre-step (`0x00526BD0`): steering, gearbox, throttle, ABS, assists, tyre and spring materials per wheel.
2. Integration (`0x006837C0`) in substeps of at most 10 ms. Each substep evaluates forces twice and averages them, then
   resolves hard contacts with at most five impulse passes.
   - Contacts (`0x00722AC0`): tyre spheres, then the hull box (separating axes `0x00765BC0`, clipping `0x007667E0`).
   - Soft contact forces (`0x00721D50`), friction (`0x00720CC0`), body forces (`0x00522830`), drivetrain (`0x005211E0`).
3. Post-step (`0x00529CE0`): roll assist, air control, tachometer, timers.

Details that are easy to get wrong:

- Contact parameter 283/284/285 is the restitution, times how little the contact points along the body's up axis:
  284 against ground and static objects, 285 against vehicles.
- Contacts are solved in the order they were found (wheel, then triangle). Sorting them by depth changes landings.
- A spring at its full travel damps only while closing: the test is `depth >= travel`, and overturned wheels sit exactly
  on that limit.
- For box edges against triangle edges the sign of a dot product that is zero up to rounding decides which end of the
  edge is used. The original drops about half of these contacts at random; the port rounds in the same places.
- The drawn front wheels steer further than the simulated ones at speed (`drawnAxis`, values 295..297).
- Drawn wheel height: rest hub + compression + value 65 + value 64 for the front, 63 for the rear wheels (`0x005CAF40`);
  the rear one comes first in the table. Wheels hung on an axle or arm are then drawn at the anchor of that part
  (`0x006A0200`), which for the big trucks lies 4 to 6 cm lower than the hub.
- The visible wheels have no camber. `0x005CAF40` computes one, but only for the wheel bone; the wheel meshes take the
  angle at `+0xE0` of the rig object, which is 0 for the four vehicles looked at in the running game.
- The simulated track can be wider than the drawn one: the starter buggy's front hubs are at 0.799 m in the physics body
  of the running game and at 0.628 m in the picture.
- The tachometer divides the wheel slip by four on two-wheelers as well.

## How it was checked

The original functions were executed in an x86 emulator from memory dumps of the running game and compared field by field
with the port. The tools, dumps and recordings are outside the repository.

- Four vehicles of different classes, 900 frames of random input per run, state copied from the original each frame,
  tolerance 1e-4 relative: flat ground 0 or 1 frames differ, slopes at most 11.
- Vehicles thrown at flat ground with random attitude (about 1000 frames each): 0, 0, 2 and 20 frames differ. What was
  looked at came from the edge case above. On bumpy ground 13 to 29 differ, where two triangles share the deepest point.
- All 18 surfaces, dry and wet.
- Water: 20 combinations of surface and depth up to 2.5 m for each of four vehicles, 30 frames each, resynchronised; no difference
  in the motion. Deeper than value 580 the water brakes each wheel; with all wheels deeper than 581 the controls are dead and the brakes on.
  The water does not lift the vehicle (`0x00522830` is its only force), with one exception:
- The hovercraft (`MESH_ID_BONUS_OFF_1`, class HYDRO) is the only vehicle with value 631. Its tyre spheres touch a level plane 0.2 m below
  the water as if it were ground (`0x0052DEF0` marks the wheels, `0x00723400` asks `0x0074EE80` with 4), at most 1.5 m deep. This was not
  compared in the emulator, only read and driven: challenge (1979) starts beside a lake 3.2 m deep and could not be finished before.
- Six wheels (a made-up vehicle, no dump of a real one exists): flat ground and slopes, six seeds of 400 to 600 frames, no
  difference above 1e-3 after the start; bumpy ground 18 to 49 of 400 frames, for the same vehicle with four wheels 16 to 22.
- `tests/retail_vehicle_dynamics_test.cpp` runs three made-up vehicles freely for up to 560 frames next to recorded results
  of the original; positions stay within 2 mm. The test sets the rounding mode the game sets (x87 control word `0x067F`,
  rounding down, 53 bit). The game was also seen running with `0x027F` (nearest), which the port uses at run time.

Drive milestones, `MESH_ID_BUGGY_OFF_3`, from (-51231.99, -30271.92) in USA1. Inputs and frame times of three recorded
drives (about 22 frames/s) were replayed in the port on the real ground:

| | PC game | Port |
| --- | --- | --- |
| Full throttle, speed after 2.18 s / 3.99 s | 44.4 / 77.2 km/h | 44.3 / 77.5 |
| Rolling out, 0.6 s / 1.6 s / 3.0 s after release | 44.6 / 34.6 / 23.3 km/h | 44.5 / 34.1 / 23.0 |
| Braking from 3.99 s to standstill | 77.2 km/h, 20.1 m | 77.5 km/h, 20.2 m |
| Full lock, yaw rate after 1.4 s | 98.9 deg/s | 99.5 |
| Reversing after 0.9 s | 20.2 km/h | 20.1 |
| Over the edge of the sand flat at full lock, speed at 5.2 s | 43.3 km/h | 43.6 |

The path of the steering run stays within 0.4 m over 69 m, up to the car drowning in the lake below the edge. With the
recorded state put in before every frame, 3 of the 456 frames of the other two runs end with a velocity that is off by
more than 0.003 m/s (at most 0.007).
In the steering run a few frames are off by up to 0.18 m/s, on the lake bed, where one wheel of the PC car stands 4 cm higher.

Gears and rpm: original and port running side by side for 20 to 50 s on flat tarmac shift at the same moments and show the
same engine, tachometer and display speeds. At full throttle the starter buggy shifts at 11.6, 19.3 and 26.5 m/s; held at
18.4 m/s it stays in second gear at a displayed 5630 rpm. Braking keeps the high gear: from 28 m/s down to 17.5 m/s it is
still in fourth and shows 3020.

`tests/vehicle_specs_test.cpp` repeats the milestones on a plane with one surface mix and wide limits, because the
real ground is not in the repository.

## Surface under the wheels

`Ground::DriveSurface` (`src/retail_ground.cpp`) follows `0x006B76A0`: the material shares of the ground at the nearest
1 m lattice point become 18 `SP_*` weights (`DriveWeights`). The point is the bottom of the tyre as drawn (`0x005C9E80`). More than a metre above the ground counts as tarmac, and so
does the bed below open water. Water depth is the depth below the water level plus what stands in pot holes.

Compared with 136 lattice points cached by the running game: 133 agree within 0.01 in every weight, heights within
0.0003 m. The other three kept the same values through a whole session; they may date from before the area was loaded.
In the three drives, 5,264 of 5,356 recorded wheel samples have the port's weights at the wheel position, the other 92
those of a lattice point less than 0.3 m further.

The original samples per wheel only for the player's vehicle. All others use one mean point, refreshed after 5 m
(`0x005C9E80`).

On loose ground each wheel sinks in by a noise of 0.66 m base size (`0x005300F0`), and the contact normal tilts with its
slope. With it, one of 7,200 emulated frames on flat ground differs by more than 1e-4.

## Computer drivers

Who starts: the vehicles of the mission's `AddMissionParam` list, one opponent for each, in the order `0x006212E0` puts them on
the grid; the player stands in the last place. The grid starts at the middle of the start's `CollisionVol_Z` box.

Their paint: opponent i has paint (i + a number drawn for the race) % 10 of its vehicle (`0x004F07D0`), livery 0. Until 27 December the
port always gave them paints 1 to 7, and paint 1 is plain white for 59 of the 80 vehicles, so the opponent beside the player was white in most
races. Now the first paint changes from race to race (`firstpaint` N keeps one). One of the ten is still white, as in the original.

White because a texture is missing was not seen: none in the 88 different sets of opponents of all 262 events (read on the host), none in
15 race starts in one Vita3K session (after free ride, after another race, the same race again) with the loading threads held back for up to 2 s.
What could cause it was a texture refused for want of memory: it was never tried again, and the note went by address, so it also hit a later vehicle
at the same place. Now the released textures are freed at once and the texture is tried again, then every half second (`failtex` N refuses the
first N, for tests: 32 of 51 materials without a texture at the first picture of CR20, whole in the picture taken right after). At the first
picture of a race the log has a line `OPPONENTS ... WITHOUT TEXTURE n of m materials` with the paints, a line `MEMORY race`, and both
again at pictures 30 and 150 if a texture is still missing.

A driver does not operate a vehicle. It moves a point with a direction along the course (`src/retail_ai_driver.cpp`):

1. `PlanSpeed` (`0x00616ED0`): speed that brings it to the finish at its planned time. The plan is the gold, silver or
   bronze time of the course (easy careers get the slower ones) plus a share that depends on the role in the field
   (`0x00620E30`). Three of the four roles adjust it to the distance to the player.
2. `FollowPath` (`0x00619C40`): the free room on the next 200 m, narrowed by objects and other vehicles, and the line
   through it. See "Going around things".
3. `CurveSpeed`, `ChangeSpeed`, `Steer`, `Move`, `Turn`: motion of the point on the ground, with jumps. The ground
   (`0x0061B810`) is the terrain or, when higher, the first solid object below a point 2 m above the driver: bridges, ramps,
   decks. For the hovercraft the surface of the water counts instead of the bed.
4. `WatchProgress` (`0x0061C970`): below 1 m/s for a second it reverses for two seconds; after four seconds it wants to be
   reset. It is, once out of view or after 15 s: onto the last point of the vehicle's own trail if that is free and beside the
   path, else onto the first free point of the path. It keeps its height, or that of the trail point if higher, so a
   vehicle that fell off a bridge comes back onto it.

At most four vehicles, those nearest to the camera within 150 m (kept to 165 m, five times nearer when out of view), run
the full vehicle step. They chase the point with pedals, steering (`0x005C97D0`) and a helping force (`0x005C9C20`,
`0x00522830`), and are put on it when more than 50 m away. The test driver (`race` of a pose list) has that force as well
(`VehicleInput::pulled`) and is put back by the same rule; a real player never has it. All others are drawn at the point.

### Going around things

`BlockRetailAiPath`, `NarrowPath` (`0x0061A080`, `0x00619D70`, `0x006189B0`, `0x00619210`, `0x0061A9D0`):

- With every new path the driver asks once for the boxes near it whose nodes are in `CollideSEAD`, with one of the flags
  2, 1, 4 or the two for drivers. Trees, bushes, spheres, faces and movable boxes are not among them: the original's
  drivers run into those, and so do the port's.
- A box with `0x04000000` is a way through, such as a ramp, if its X axis points along the course (cosine from 0.7) and a road of
  the types 0 to 3 runs there; elsewhere the driver uses it every other time. Seen from the side it is an obstacle.
- What is in the way takes its width plus 2 m and half the driver's own width from the room.
- Its own width and length are those of all boxes of the shown object `<VEHICLE>_SKEL` together (`0x005CA7A0`, not of the
  `_DYN` object the simulation uses). Compared with the running game for four vehicles: equal to the millimetre.
- Traffic in the free ride looks at vehicles only.
- When its way crosses a node with the user define `IA_BLOCK_ROAD` that the race shows (`0x0055EDD0`, `0x00514170`), the road
  within 10 m of it costs 1,000,000 a metre, so the course leads around it. `USA1.DPC` has 69 of them, two more are in the
  archive of race CR04.

Against the emulator: 1,200 paths with 28,000 blocks; 1,118 paths have the same list within 0.03 m. The others differ in the
order of objects at the same place.

### Free-ride traffic

`src/retail_traffic.cpp`, after `TrafficManipulator_G` (`0x005C3010`). It runs offline; no rule asks for a network game.

- The 4 x 4 cells of 2 km around the camera each have one closed loop of roads, inside a box of 4 x 4 km. Road types above
  5 count, except 13 to 15. The search (`0x006DAFF0`, `0x006DAD40`) takes the longest way back to its start but never looks
  at a junction twice, so its result depends on the order of the roads. A box may have no loop.
- One car per 600 m of loop, 1 to 16, evenly spaced, always 17 m/s, half way between the middle and the right edge.
- A car exists only within 450 m of the camera and within 350 m of the point 225 m ahead of it; at most the five nearest.
  No loop passes the first camp that closely: nothing drives there.
- Type and paint come from the noise of the place, not from chance (`0x005C3D70`, noise `0x00640700`). The noise is
  taken at the loop's 2000 m cell (x plus the car's number, both cut to 16 bits). Above 0.5 the car is
  `MESH_ID_FLOTTE_BIGTRUCK_1`, else `MESH_ID_FLOTTE_JEEP_1`; the paint is ten times the noise, cut off and at most 9.
  So the same car of the same loop is the same vehicle every time. Neither vehicle has paint lines
  (`AddVehicleColor`) in the game files, so in the port the paint number changes nothing that is seen. Video memory is
  unchanged: the same two models are loaded, and a paint is a colour, not a texture.
- When a vehicle is more than 5 m from its place its whole loop waits, then catches up at up to 1.59 times the speed
  (three times when nobody sees it).
- Each of the 72 `AddHubTrafficVehicle` zones has a loop of its own with one special vehicle, which exists within 1000 m and
  shares the five slots. Touching it captures it (`0x005C53B0`). It needs no finished race and drives on afterwards.

The 16 loops around the first camp are the same, road by road, as those read from the running PC game.
- Special vehicles have a colour by their kind, not one of their paint lines: `AddHubTrafficVehicle` (`0x00574FB0`) packs it
  (`0x004ADA20`) and `0x0044AFB0` takes a number beyond the paint lines as `0xRRGGBB`. Trucks for vista points `008000`, liveries
  `000080`, challenges `800000`, Mavericks `808000` (olive). The livery is the first. On the trucks the colour cannot be seen: the picture
  of their only paintable material covers it everywhere.
- The 15 Mavericks have their own model since 27 December 2026 (`maverick_model.h`); before, another vehicle of their class drove in
  one of its own paints. The shared vehicles do not hold it. A thread of its own reads it when the player is within 1500 m of the zone,
  then 128 KiB of textures a picture go to the graphics memory and at last the meshes
  (`MaverickToLoad`), it goes at 2000 m and before a race. The zones are at least 7461 m apart, so there is never more than one. Until it is
  there the vehicle does not appear; it does within 1000 m of the zone. If it cannot be read, one of its class stands in.
- Detail LOD3 like all computer vehicles, 3,000 to 5,300 triangles, 0.7 to 1.2 MiB with textures (the original goes by distance).

- Where a vehicle is on its loop follows from the running time of the game alone: that time modulo the time of one round, times 17 m/s
  (`0x005C4370`, `0x006DE150`). It is the clock behind the hour of the day (`0x004E0CF0`, `DayClock` in `docs/LIGHTING.md`): 0 when the
  program starts, it goes on in races, stands in menus, and a teleport does not set it back. The film of a new zone sets it to 43,200 s. The
  port hands it to the traffic whenever that starts; reference views and automated runs count from 0.
- Nobody sits in the ordinary traffic. `0x005C3D70` passes `0x005C4640` a 1 for a special vehicle and a 0 for a car of a loop, kept in
  vehicle `+0x1A4A`; without it `0x005C8940` makes no driver. The class is not asked: Doppler trucks and Mavericks have a driver, on bikes
  and quads too; ordinary traffic knows only the big truck and the jeep, never a bike or quad.

### Way through a race

`src/retail_race_route.cpp`, after `IAPathBlockManager` (`0x00627590`):

- Gate to gate, from 1 m behind one gate to 1 m before the next, both along the direction the gate faces.
- If both ends have a road within 10 m: the cheapest way over the road network. A metre costs 0.07 to 0.2 on the trails
  made for off-road races (types 0 to 3), 0.67 to 1.1 on other roads, never a river (14). Uphill over 5 % costs 1.25
  times as much, over 15 % 1.5 times.
- Otherwise a straight line with 30 m to either side.
- Room to either side: on the leg the driver is on, `roadHalf` of the road it is on; on later legs that of their first road
  (`0x00624A20`). At a gate the half width of the gate.
- Two ways for every race: one uses the short cuts (roads of type 3), for the other they are banned (cost sets
  `0x00A02DC8`, `0x00A02DE8`). A driver chooses by its role and changes over where the two are within 10 m
  (`0x00617380`, `0x0061DAE0`). Progress and distance to the finish are measured along the way without short cuts, on the
  map, without height.
- Circuits (`0x006255D0` to `0x00626A30`): the 14 races with `SplineGraph_Z` objects run on those curves instead of roads. Every
  gate line has to cross the middle curve and both borders; the way is the middle between the borders, sampled every
  10 m. Against the direction of the start no way is found and the roads are used, as in the original.

A gate faces along the +Z axis of its authored rotation (`0x004F5A10`), for the player and the drivers alike; nothing turns
it round. Some gates therefore face away from the next one (41 in the careers, 93 in the challenges, 18 in the free ride). The player's
test (`0x005C1AD0`) does not care about the side: the way of the frame, made 10 % longer, has to cross the line between
the posts as seen from above. Height does not count and there is no radius. Half widths (`0x004FDEA0`): in a `MISSION_COURSE`
half the span between the authored posts, for start and finish the extent of their `CollisionVol_Z` box (`0x004F8EA0`), whose
middle is also their place; in other missions that of the road under the gate plus 2 m, at least 8 m.

The driver's path is sampled every 5 m and thinned to 10 m. It starts anew when the driver reaches its third piece. Inside
a sharp bend two pieces fit the same place; falling back behind the furthest point reached then selects the later one.
Without that rule drivers circle there for ever.

### How it was checked

- The original route builder was run in the emulator for all 60 courses. Of 1,030 legs over roads the port chooses the
  same roads in 1,022, all 36 straight legs agree, and so do all 1,126 gate widths. In the other eight legs the ways
  differ on a part. The search of the original does not always find the cheapest way; the port's does.
- Driver logic against the emulator: 480 speed plans, 160 paths with up to five other vehicles, sharp bends and random
  progress, 160 steps each of steering, motion and turning per seed, three seeds without a difference.
- Gate directions: host test over 60 career, 190 challenge and 15 free ride courses; the drivers pass every career gate
  the way it faces.
- A recording of the first career race of the PC game (CR1, seven bikes, the player waiting on the grid): the port puts the
  same vehicles within 3 cm of the same places with the same planned times. The drivers stay within 1.5 s of the
  recorded ones, and the room narrows from 8 to 2 m and widens again at the same places. Remaining distances are about
  5 m of 2,490 off throughout. The bikes go down the hillside of that course in both without getting stuck.
- Whole races on the Mac: 525 races, 7 computer drivers each, 900 s at most. It shows how many arrive, not that the original
  does the same: there is nothing to compare with.

  | | arrived of 3,675 | put back |
  |---|---|---|
  | The port's rule for putting back, 60 steps a second (in use) | 3,670 (99.9 %) | 1,079 |
  | The original's rules (`0x0061C970`, `0x00619650`), 60 steps a second | 3,565 (97.0 %) | 4,170 |
  | The original's rules, 30 steps a second | 3,612 (98.3 %) | 2,485 |

  The original's rules are ported in a trial that is not in this repository and not in use: too many drivers stay
  behind. Probably something before them still differs from the original, but that is not proven. With 30 steps the losses are in CR24, CR42, CR48 and `Tutotest2`, plus one driver each in
  four other courses; in each of the four nearly all stop at the same place. What is known:
  - CR42 and CR48: drivers pass a gate off its middle and are still 1 to 6 m short of its line when it counts as missed, five
    steps after their way has passed it (`0x006182B0`). They wait there, and so does everyone within 10 m (`0x0061D280`).
  - CR24 (8,045 m from the start) and `Tutotest2` (at the finish): they stop without a missed gate. Not explained.
  - Compared again and equal: the five steps and the 5 m between the missed and the next gate (`0x006184A0`), and which
    vehicles count for the 10 m (`0x00621930`: the player and all drivers not knocked out).

Cost, counted in instructions on the Mac for one step of 1/60 s with the real ground and objects (it has not been measured
on the Vita):

| | before | now |
|---|---|---|
| Camp drive `bram`, mean / most expensive step | 232,000 / 1,511,000 | 158,000 / 556,000 |
| 720 drives against loose and breakable objects all over the world, mean | 124,000 to 161,000 | 91,000 to 115,000 |
| The same, most expensive of 129,600 steps | 3,358,000 | 1,305,000 |

Three things made the expensive steps, and none of the changes alters a result (all 720 drives end every step in the same
bits; 36 kinds of collisions against the original's code differ in the same frames as before):

- A lattice point of the ground costs 6,500 instructions the first time. The collision asks for lattice points only, but
  their three neighbours were worked out as well.
- The 4 m collision cells were made again for every body in every step. The original looks for a finished cell first
  (`0x0077E850`) and only makes missing ones (`0x0077F510`); so does the port now, for as long as the ground is the same
  (`RetailSurfaceSource::groundId`).
- The rounds over the contacts visited every contact, though four of five could not change anything. A contact that had
  nothing to do is left out until one of its bodies gets an impulse.

Whole races on the Mac, player and all opponents, 230 to 300 s each (`tests/race_cost_test.cpp`; instructions of one step of
1/60 s; the names are the columns of the console's `perf` files). "Dear" is the mean of the 20 dearest half seconds, for `move`
nearly all of them piles of knocked-over barriers. All 72 career races, driven for 240 s each, end in the same bits before and after:

| mean / 99 of 100 below / dear, in thousands | CR57 | CR20 | CR3 |
|---|---|---|---|
| `move` before | 398 / 1,563 / 1,379 | 204 / 575 / 549 | 238 / 900 / 865 |
| `move` now | 337 / 1,144 / 996 | 199 / 558 / 524 | 227 / 736 / 682 |
| `racers` before | 385 / 999 / 511 | 322 / 678 / 487 | 269 / 648 / 402 |
| `racers` now | 321 / 722 / 383 | 266 / 534 / 355 | 233 / 531 / 283 |

- The collision cells had one place for each of 16 x 16 cells, so racers a multiple of 64 m apart threw each other's cells
  out in every step: 57,600 of 62,700 cells made in CR57 had been there before. Now there are four places each, and two for
  the 1 m lattice points, which repeat after 128 m.
- 84 % of the visits to a hard contact end without an impulse. The solver keeps the velocities of both bodies as doubles
  (rounded as if stored after every impulse), asks first whether there is anything to do and visits hard contacts only.
  Clipping a polygon no longer works out every distance twice nor divides whole numbers, which the console has no
  instruction for.
- The ground under a computer driver: the line down through a mesh was searched in balls of 2 m, each against all bounds of
  the mesh (1,243 per step in CR20). What the line can meet at all is now found once. Dense meshes keep an oddity, as the
  drives of CR39 and CR40 depend on it: of each ball only the first 64 triangles count, so a triangle can be missed (28 of
  9,840 random lines).
- A search in the grid of the map asks each node once, by a circle around all its shapes, and no longer compares every find
  with all others (4,500 comparisons per step in CR57).
- What may block a driver is first compared with each piece of its way by distance; the lengths between the gates are worked
  out once per step for all racers.
- Tried and left out, as they saved nothing: the same question in floats beforehand (a contact is asked 1.8 times per
  solution, making the floats costs as much), and upright boxes of the triangles in floats (only 435 tests in a dear step).

## Objects and other vehicles

Buildings, trunks and vehicles are in the same contact list as the ground (`RetailGround::obstacles`), so wheels and hull
treat them like ground triangles: a wheel climbs a kerb-like box, the hull bounces off a wall.

- Static objects have the shapes the game stores with them (`0x0071DD80`): boxes and spheres of the `Lod_Z`, faces of its
  first loaded `Mesh_Z` or `Surface_Z`. Row r of the box matrix is the direction of axis r, its fourth value the centre (`0x00743CE0`).
  The faces index a point list of their own at the end of the mesh (`Mesh_Z` + 0xD4, `int16` in 1/1024 m), not the
  vertices that are drawn. A box or sphere is solid with flag 2, a face with flag 2 and without the flags `0x808` of its material.
  Only nodes with flag `0x08000000` take part, which are the ones in `CollideSEAD`. `CollisionVol_Z`, `RotShape_Z`
  and `Particles_Z` have no shapes: their methods for it return nothing (`0x004DFCA0`, `0x004DFCB0`, `0x004DFCC0`).
  In a file with a `World_Z` what hangs below no world waits to be placed and is not solid. The archives of camps and races have no
  `World_Z`, and all of theirs is placed, whether its top node names a parent or not. Up to version 1.0 the port left out what hangs below a
  top node without one: all 240 objects with the flag in `USA1_REGION_HABILLAGE_CR1`, the ramps of Career Race 1 among them, and 1 to 11
  objects in most other race archives.
- A `Surface_Z` is a set of curved patches (`0x00812120`). Each becomes a grid of 1 to 4 by 1 to 4 cells of two faces
  (`0x00811BC0`, control points `0x0080CE20`; bits 1 to 4 of a patch say which of its edges run backwards). Its material is named through
  a `MaterialAnim_Z`. There are only ten different ones besides the menu's, all in the archives of camps and races: the deck of a bridge over deep water at the tanker (CR8), and
  plates over the joints of bridges, among them those of the viaduct of CR20. The port had no shapes for them until 2026-12-27: all racers
  of CR8 fell into the lake there.
- Boxes with `0x08000000` or `0x04000000` are for the computer drivers only.
- Faces are one-sided like the ground, in the order of the file (`0x00817CF0`); props often store both sides.
  There is no limit on their number; the densest props have 1,900 faces within reach of a vehicle.
- Wheels meet boxes and faces. The hull meets those, spheres and the stem of the nearest tree and bush
  (`0x00785200`, `0x00788AB0`).
- A vehicle has two boxes: the inner one against the world, the outer one, around the wheels, against vehicles. Of two
  that touch, the first of the list counts as the one that hits: its outer box against the wheels and the outer box of
  the other, its wheels against the inner box of the other (`0x00722E60`). The player comes first in the port. No
  friction between vehicles.
- Two vehicles share each impulse by mass and inertia (`0x00720B10`, `0x007204D0`), so vehicles near each other are
  solved together (`StepRetailVehicles`, `VehicleStepBatch`). Damage is scaled by 1 - m / (m + mOther) (`0x0051EE20`).
- A vehicle moved along by its driver only (far traffic) has its mass for the damage and does not give way.
- An object with flag `0x00400000` also has the boxes on the bones of its first part (`0x00884DC0`, `0x007B27F0`). The
  flags of the camps repeat their own boxes there; the buildings and masts that a storm or lightning hits in a race have
  more. The port has them in the rest pose (`AddSkeletonBoxes`); those of scenery that falls move with their bones
  ([WORLD_OBJECTS.md](WORLD_OBJECTS.md), "Scenery that falls"). A mesh placed without a `Lod_Z` has the boxes of its
  header.
- Agent flag `0x20000000`, which `0x0071DD80` leaves out of the static test, means that the agent has a rigid body of its
  own (`0x00682840`, called by `0x0051C240` for `IT_DYNBASE_G`: `IT_DYNOBJ_G`, debris and vehicles). In the port
  `LooseObjects` owns those bodies, see "Things that break or fall over": while it has one, `IsBody` takes the shapes of the
  node out of the obstacles, and once it moved or broke `SetNodeGone` takes them out of the index.
- `RetailVehicleDynamics::touches` reports what was hit; the session plays the sound, throws a driver
  hit by the player or a traffic car off its course for 2 s, braking for 1 s if hit from ahead (traffic 6 and 5 s,
  `0x0051F6C0`) and marks traffic the player touched (`0x005C53B0`).

For sound and tyre traces, in `RetailVehicleDynamics`:

- `hitSlide`, `hitVector` (`0x0051E9E0`): the hit that slid fastest, until `ClearRetailHit`. Tyres with the ground below
  them do not count, nor do bikes and quads touching down upright. `tachoLimited`: the limiter threw the needle back.
- Per wheel: `slip` (velocity of the tread over the ground), `demand / capacity` (above 1 it slides), `weights`,
  `shownCompression` and `lastShownCompression`. `brakePedal`, the pedal that slows down, counts as slip for the traces
  (`0x005DA710`).

In 5,760 emulated frames with 1,724 hits the hit differs in 15 where the motion of the vehicle agrees; both see several contacts
there, of which the original drops some at random. The limiter always agrees, slip and compression wherever the motion does.

Checked against the emulator, each frame started from equal states:

- Wall, kerb, ramp, crate, ball and trunk, 1,800 frames each with a buggy, a bike, a muscle car and a truck: at most
  2 frames per case differ by more than 2e-4.
- Two vehicles thrown at each other, also with the second 2.5 times as heavy, 3,600 frames each: none differ by more than
  1e-3 with the buggy and the bikes, 9 to 21 with the trucks, about 150 with the muscle car. Those traced come from the random
  unevenness of the ground, for which the original has one sequence for all vehicles.

### Things that break or fall over

`clone.tsc` gives the class of an object (`cloneclass <name> <class>`): `IT_DECORDYNMESH_G` breaks, `IT_DYNOBJ_G` is a loose
body. 669 breakable and 522 loose ones stand in the map, nearly all in the archives of camps and races
(`loose_objects.h`).

- A vehicle breaks an object when it hits it faster than parameter 575 (5 m/s for buggies and muscle cars, 10 for bikes,
  3 for trucks); the contact is dropped, so it drives on (`0x0051EDB0`). Below that the object is a wall.
- A loose body only breaks something while it moves away from it at more than 5 m/s: the original has the sign wrong
  (`0x00531C00`).
- The pieces are the objects named in the `UserDefine_Z` of the breakable one. They appear where it stood
  (`0x00515CC0`) and, like every loose body, keep still until something touches them (`0x0070CE10`).
- Mass (`0x00712DE0`): the volume of the solid boxes and spheres times `MASSEVOLUMIQUE` (at least 10, normally 50 kg/m3);
  below 1 m3 always 5 kg/m3.
- Contacts work off their depth at 1.0 per second between loose bodies and the world, 0.5 with a vehicle. Friction 1.0,
  none with a vehicle. Bounce with a vehicle: parameter 285, 286 for the player, times 1 - |normal * up of the vehicle|.
- Air drag `0x005315D0`, `0x005321E0`; shorter steps for small fast bodies `0x0070E5F0`; asleep after 2 s within 0.2 m
  `0x0070B5D0`.
- The end of a mission puts everything back (`0x0062BAA0`). Pieces more than 500 m from the camera are removed
  (`0x00531660`), a body 500 m below its place goes back (`0x00531710`). Props of the generator that were hit are removed at
  500 m too and stay away for a while: docs/PROPS.md, "Being hit".
- The original computes bodies that lie close together as one group (radius plus margin `0x006836F0`, `0x00682A10`): as long
  as one of them moves, all are computed (`0x00685170`). A group at rest is looked at every 0.25 s (`0x00683C22`).
- **Not from the original:** in a group that still moves, the port no longer computes a piece that lies still for 2 s, or
  for 0.5 s if it hardly trembles. It is as good as fixed until something in motion touches it faster than 0.1 m/s. The
  eight pieces of a stand in CR2 (-39006, -27192) cost up to six times a normal step before. In 100 s of eight races the
  vehicles drive exactly as before, except in CR37 from 85 s on, where one touches such a piece.
- When the original lets a body sleep (`0x0070B5D0`): 2 s without moving 0.2 m and with a smoothed motion (m/s + rad/s) below 0.4.
  A distance (probably to the camera) comes in for objects with the flag at 0xEBC; whether loose ones have it is not known.
  Farther than 50 times the radius (50 to 500 m, `0x005317E5`; half of that out of view) the time counts twice, but moving still
  sets it back; nearer and in view the body never sleeps. Nothing there ends the trembling of a piece.
- **Not from the original:** a piece that got less than 0.3 m and 0.3 rad away in 3 s sleeps too, if its smoothed motion is below 2
  (`LooseObjects::LayDownCreeping`). Large pieces lying on one another trembled at 0.05 to 0.3 m/s, just above the limit: at the
  stand of CR57 (40193, -22449) up to 110 s, in 4 of 12 drives. Now 14 s at most. 14 of 20 drives in CR57, CR20 and CR3 end in
  the same state bit for bit; the other 6, all CR57, part where a
  vehicle touches a piece that lies still now (the player's place at the end moves by one at most). Wreckage the tornado throws,
  and what it reaches, is left out.
- **Not from the original, `loosesave` (on; 0: as before, bit for bit):** the pieces of the stands of CR57 (eight plates about 8 m long) made the
  simulation take 15 to 24 ms a picture on the console (e10, at 40150, -22490), of which about 10 to 17 ms were `move`. The original has no
  limit and takes nothing away nearer than 500 m, so all pieces stay, only their steps cost less (`SetRetailLooseSaving`):
  - Fewer contacts: a plate on the ground got a point for every corner of every triangle under it. Four for each direction stay, the deepest
    and those farthest apart (`ThinContacts`), with the world and between loose bodies. Contacts with a vehicle are left alone.
  - The contacts with the world are looked for once in 1/60 s and go along with the body in the second part of the step, below 8 m/s.
    Loose bodies with no vehicle near them go through 1/60 s at once instead of in 0.0100 and 0.0067 s.
  - Groups: upright boxes have to meet, not only the spheres. A plate reached a pile or a vehicle 8 m away.
  - Asleep after 0.5 s within 0.1 m and 0.08 rad if slower than 0.3 m/s. The smoothed motion of the original takes seconds to fade after a
    hard hit. For the same reason one piece now wakes another only if they meet faster than 0.5 m/s. All that touch the woken one still get
    up with it, as their support may be gone, but lie down again after 0.2 s if they have not moved 2 cm.
  - A vehicle that touches no loose body drives the same bits (CR33 over 240 s; in CR9, 12, 56, 57 and 60 up to the first piece). After
    touching one a drive is another one, as with any change there.
  - Measured on the Mac from 16 starts each (`race_cost_test`, thousand instructions for a step, `move`): CR57 99 of 100 below 699 instead of
    989, 999 of 1,000 below 920 instead of 1,469, above 800 in 4 of 1,000 steps instead of 39; CR20 999 of 1,000 below 673 instead of 938. The stand of CR57
    broken on 24 lines: 0.29 instead of 1.52 million contacts, all asleep after 5.6 s at most instead of 8.4 s.
    Not measured on the console yet.
- `RetailWorkDone()` counts the work of the step (bodies, triangles, box tests, contacts, impulses);
  `loose_objects_test` breaks that stand and limits it.
- Limits of the port: 160 bodies, 32 of them moving in a frame. Vehicles are solved first, then the bodies, oldest first;
  the order of the original for objects loaded before the vehicle is an assumption.

Against the emulator: mass, inertia and centre of 8 real objects are equal, free flight within 1e-5. Falls with every frame
started from equal states mostly within 1e-3; the worst, 2.3 m/s, is a corner exactly on the seam of two triangles. Two
bodies against each other: 0 to 9 of 90 frames differ by more than 0.01. Vehicle against body: 6 to 43 of 900.
`tests/loose_objects_test.cpp` drives at 100 objects of each kind on the real map.

Not ported: buoyancy (`0x00711720`), the camera against moved objects.

## Damage, dirt, wreck and reset

Ten body parts carry damage and dirt; the tenth stands for the whole vehicle.

- Each new contact counts (`0x0051EE90`), the worst of the frame damages the parts that face it. Speed above a limit per
  direction times a rate per direction (parameters 586 to 591), divided by the hit points (585). Contacts with the ground
  count above 15 m/s. Scraping and hits also leave dirt.
- Dirt grows with speed above 594 on loose ground; it fades with time, water and rain down to 0.05.
- Wreck (`0x00528E40`): a part at 1 together with more than 584 of damage in one frame, tilted beyond -0.3, sideways
  faster than 599, tilted beyond 627 with a wheel on the ground, or landing after 628 s with more than 629 along or 630
  across the slope. Also a fall of more than 100 m, and half a second with all wheels deeper than 581.
- A wreck has no throttle and full brakes, rolls on with 1 % of the air drag, and its hull has its own friction.
- Trail (`0x00528780`, `0x005283B0`): a point every 10 m, looked at once a second, only while all wheels are on dry, moderate
  ground. Where the vehicle is, else 5 m to its left, else 5 m to its right: the first place that no vehicle and nothing that
  breaks or falls over comes nearer to than the radius of the vehicle plus 2 m (`0x00527BF0`; fixed objects do not count),
  with less than 0.1 m of water and at most 50 m above the ground (`0x005281C0`).
- Way back (`0x00529CE0`, `0x005288D0`): behind a film of 2 s (below), the vehicle is moved after 0.967 s. After a wreck or lying on
  the side: the newest point more than 10 m away. After the reset button, on its release: more than 100 m away; while it is held the film starts again (`0x00528C10`). A wreck
  and the button repair and clean. 50 m below the ground: moved at once.

24 crashes per vehicle against the emulator, set equal before each of the 70 frames: of 28 and 23 hits two each differ, in
hard impacts where the contacts differ too. Drowning, the long fall and the trail follow the decompiled code only.

World edge (`0x0052B4B0`, `0x005280A0`): beyond 65,500 m along x or z the picture takes on a grey tint that is complete at
66,000 m; there the way back starts as after the reset button. No trail points are set in between. The original has no
countdown: the handlers of `KillVolume_G` are empty. "OUT OF AREA" (text 998) is no warning of its own: it is the
name the HUD notice and the menu titles give a place outside every region ([MENUS.md](MENUS.md), "Zone notice"). Races start from the menu: `OfflineMissionVolumeAgent_G` wants nodes with the user define
`ORIGINMISSION`, and the map archives hold none.

Placing (`0x005273B0`): a vehicle put on the ground does not settle. Its body stands above the ground under the centre by
the mean over the wheels of `(T - P) + 0.4 ((M + R) - T)` minus the height of the hub relative to the centre of mass
(`0x005CAE60`; R = 49/50, M = 55/56, T = 71/72, P = 73/74, front and rear exchanged as in the original), turned from
upright onto the ground's normal, at rest. The formula gives the game's own value for six vehicles read from its memory.
`tests/retail_vehicle_dynamics_test.cpp` compares placements with the emulated original.

**The film over the way back** (`RTC/TR_DEATH.DPC`, `put_back_film.h`). `0x0052F370` starts it for the player's vehicle when it is
wrecked (`0x00528E40`), with the reset button (`0x00529CE0`), when it cannot go on (`0x00528C10`) and at the world edge
(`0x0052B4B0`), in races, challenges and the free ride alike; not while it runs already and not after the end of a race.
Thirteen objects fly in from behind the camera over the picture of the game: the six letters of the logo, a black sheet
with their outline, three splashes of dirt, a helmet, a small sign and a turning ring. They have a scene of their own, with the sun of
12:00 at 0.3 (`0x0068F910`, `0x0068FFD0`).

| Film | Message | What happens |
|---|---|---|
| 0.0 s | `0x24`, `0x10D` | its sound (`031E4D34`, 2.2 s); the display goes away |
| 0.967 s | `0x10B`, `0x10E` | the vehicle is moved; from here the world stands still (`0x0053C740`: physics `0x00680F90`, clock of the race `0x00633190`) |
| 1.0 to 1.5 s | `0x0C`, `0x0D` | the covered picture, repeated until nothing has been loading for 0.5 s (`0x0053C770`, `0x009960C0`) |
| 1.51 s | | the film goes on from here (`0x005385A0`) and the world with it |
| 1.533 s | `0x10C` | the display is back |

So the player looks at it for 2 s or longer, but loses 0.967 + 0.49 = 1.46 s of the race, however slow the loading is; the
opponents stand still too. The port does the same (`PutBackClock`, `VehicleRecovery::kDuration`). "Loading" is missing ground and plants
there, and after 6 s it goes on in any case. Film and sound are loaded once at the start and stay, as in the original
(`Levels.tsc`: `AddRTC ALL RTC\TR_DEATH DONTSHUT`), so nothing is read while driving. The light the file names for its nodes (`00D39664`) has
the colours of 12:00 as well and is not used.

*What it costs.* The black sheet has a soft shadow: 18 copies of it, one behind the other over 2.2 m, each a tenth black. At 0.1 to 0.2 s
they have come into view and the sheet itself does not hide them yet: up to 18 layers over nearly the whole picture, 4.8 million pixels
in all, 9 times the display. Later the sheet covers 90 % and more, and the graphics chip leaves out what lies behind it. Pixels of
the shadow that are drawn (reckoned on the host from the file, thousands):

| Film | 0.067 s | 0.1 | 0.133 | 0.167 | 0.2 | 0.233 | 0.267 | 0.3 | 0.4 | 1.0 to 1.5 | 1.8 | 1.833 | 1.867 | 1.9 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| | 1,007 | 2,379 | 4,320 | 4,673 | 4,829 | 3,179 | 1,540 | 897 | 541 | 0 | 4,136 | 4,241 | 4,105 | 2,095 |

The program of the lit world drew them, about 24 ms per million pixels: in CR36 on the console (wave e14, Quality) the chip took 59, 85,
110, 142, 107, 57 and 42 ms for seven pictures in a row, against 28 before. Black stays black in any light, so since 2026-12-29 the
sheet and its shadow go through the program of the 2D, which only gives a colour (`putbackflat` 1, 0: as before; `PutBackLayers`,
`DrawFlatStrip`); the chip then takes at most 49.5 ms there (30 December, `9a7463e5`). They are drawn first, the sheet before its shadow, both tested against the depth; letters and dirt are nearer and follow.
From 1.0 to 1.5 s the film covers the picture completely; the world behind it is drawn all the same.

## In the original without effect

- Wear at high speed on the road (start of `0x00528E40`): it reads column 30 of the surface table, which is 0 for all 18
  surfaces and never written, so the wear is always 0.

Vehicles caught by a storm (state 2: more than 1 s within 50 m, then 4 times gravity upwards) stood here until 2026-12-27. That was wrong:
the tornado of a race puts itself on the list of storms (`0x005BC800`, `0x00A66C08`). The port has it now ([WORLD_OBJECTS.md](WORLD_OBJECTS.md),
"Tornado"; `RetailStorm`, `RetailStormForce`).

## Not ported

- The exact random sequence of the bumps
- One wheel on the bed of a lake stands 4 cm off in one of the recorded drives
- Two small pieces (bottles) in CR2 sink through a slope near (-39335, -26898) and fall until they are removed
- A driver that is drawn at its point only can get stuck: in the challenge `Career Race 81` near (23994, -35467), where the way turns
  back on itself. Its race goes on without it.
- Some obstacles are as wide as the lane of the computer drivers, which then has no free gap (`0x0061A9D0` leaves it as it is): the log
  trailer across the road of CR21 at (-63051, -14), a fixed object of the race's archive (`D8219B86`). They hit it, back off and get round it
  after a while. Nothing in the port differs there; the way round is beside the road, where the arrow signs stand.
- Races: vehicles for missions without a list are not drawn at random; the 10 blocks before the start and the points on the
  road beside a gate (request flag `+0x20`) differ by the 5 m named above; the race texts inside `.DPC` archives carry no
  number of opponents
- Other vehicles as ground for a driver: the original's ray would stop on them, the port looks at objects only
