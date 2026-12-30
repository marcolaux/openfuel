# Moving visuals of vehicles

Dust, splashes, skid marks, driver, exhaust, lamps, debris, visible damage and what lands on the screen. All rules and numbers come from the PC program
(addresses below) and its data. `PP n` is number n of a vehicle's `VehiclePP` block in `Param/VehiclesParam.tsc`.

| Part | Code | Test |
|---|---|---|
| Dust, splashes, dirt, skid marks, exhaust | `vehicle_effects.{h,cpp}`, drawing in `vehicle_effects_gxm.cpp` | `vehicle_effects_test` |
| Mud, water and dirt on the screen | `screen_effects.{h,cpp}`, drawing in `screen_effects_gxm.cpp` | `screen_effects_test` |
| Driver | `pilot_motion.{h,cpp}` (rules), `pilot_pose.{h,cpp}` (clips and bones), `pilot_vehicle_stream.cpp` (loading) | `pilot_motion_test` |
| Debris of a hard hit | `vehicle_debris.{h,cpp}`; the trigger is `Stepper::NoteSlide` in `retail_vehicle_dynamics.cpp` | `vehicle_debris_test`, `vehicle_specs_test` |
| Sparks | `vehicle_sparks.{h,cpp}`, drawing in `vehicle_effects_gxm.cpp` | `vehicle_sparks_test` |
| Dark patches under other vehicles | `vehicle_patches.{h,cpp}`, drawing in `vehicle_effects_gxm.cpp` | `vehicle_patches_test` |
| Smoke of damage, dents | `vehicle_damage.{h,cpp}` (rules), `pilot_vehicle_stream.cpp` (vertex stream), `world_streaming.cpp` (smoke) | `vehicle_damage_test` |
| Loose and fallen parts | `vehicle_loose.{h,cpp}`, drawn in `ingame_vehicle.cpp` | `vehicle_loose_test` |
| Rider falling off | `pilot_fall.{h,cpp}`, drawn in `pilot_vehicle_stream.cpp` | `pilot_fall_test` |
| The wreck a livery is found at | `livery_wreck.{h,cpp}`, see [MENUS](MENUS.md) "Compass, finds and notices" | `livery_wreck_test` |
| Steering wheel, lamp and pipe names | `vehicle_rig.{h,cpp}` | `ingame_vehicle_test` |

## 1. Dust, splashes, dirt

- Each wheel has emitters (0x005CEB60, 0x005CE530). Starting one (0x005F0A90) turns all its parts on; the 18 surface
  weights under the wheel then turn off those the ground does not give. The colour is that of the blended ground.
- State of a wheel: rolling, rolling with slip, standing with slip, standing. Slip is
  `max(0, demand/capacity + 2 k brake - k)` with `k` = PP 634 (0x005DA710); the brake term is 0 below 2 m/s.
- The player's smoke is 0x005EEFC0. PP 671 to 676 scale smoke, dirt and water. The class `SpecialEffectsWaterEmitter_G`
  (0x005EE5C0) is never created.
- Drawn ahead: a particle has the values (size, speed, life, colour) that were drawn when the one before it was born
  (0x004C56E0). What 0x005CEB60 sets anew each frame is exempt; `Setup::fresh` lists it per kind.
- One particle per distance driven, also while the wheel only rolls out. A wheel that spins on the spot emits by time:
  the first after 1 s, then every .03 to .08 s. A tread slower than .05 m/s counts as standing (0x00520510).
- Parts are switched by the motion of the frame before.
- Contact point (0x005CAF40): below the drawn wheel, after the vehicle moved. Its height follows the spring with
  2^(-t/.033 s) (0x004100B0), a front wheel's direction follows the steering with 1.3^(-30.3 t) (0x00529CE0). Smoke
  comes from r/2 behind it, dirt from r/2 above that.
- The speed of the contact point is v - ω × r. The minus is the original's (0x005CC370).
- Emitter time runs four times as fast as the clock (0x005F0B50).
- Axle dust and all wheel particles of other vehicles are drawn by `sfx.vhl:vh_bboard_soft_static`: half size at most
  2.5 m before growing, gone from 80 to 90 % of the life, gone from 2 m to 1.25 m before the camera, not drawn below
  1 % alpha. The player's wheel particles do not have these limits.
- Curves over a particle's life u: 1 (0x004BEAE0), 1-u (0x004BEAB0), (1-u)² (0x005F4810), bell (0x005F47C0),
  .75u+.25 (0x005D2FD0), its root (0x005EDAD0), √u (0x005F4840).

## 2. Skid marks

- A mark grows while the slip lasts (0x005F0EF0). Points are .5 m apart (0x005DF0D0); after a gap of 4 m or 32 points
  a new mark starts and the picture runs on (0x005EEC30). Half width is tyre width (PP 51/52) × .8, the picture repeats
  every 3.3 m. The colour is that of the ground, the depth is the wheel load.
- The first point comes one frame after the mark starts, the second shows once there are more than three. The picture of
  the next mark starts at the length plus the value three points before the end (0x005DF240).
- Marks have no life time. One fades over 5 s when it is more than 200 m away or its wheel has more than 30
  (0x005F41F0, 0x005EEBA0).
- Ours: of the marks a wheel heaps up on the spot (middles within 2 m, none reaching further than 2.5 m) only the newest
  two stay, the others fade over 5 s. A stuck car with spinning wheels laid 3,300 triangles over the same patch, which
  cost 17 ms of GPU time on the console (33 -> 50 ms, 26 December). With the limit
  (`eb2fcff`, Quality) two drives that repeat exactly gained: the first camp at 22:00 28.7 -> 29.5 pictures a second (at most
  424 triangles instead of 1,660), the forest camp 25.7 -> 27.8 (688 instead of 947).
- Marks look lighter than the ground inside the car's dark box, because the original's decal shader does not take that
  box into account.

## 3. Driver

- 47 states choose the clips (0x005D46B0) from steering, pedals, gear, speed, wheel contact, hits, landing and rank.
  Three layers are mixed: body, additional movement, gesture (0x005D42A0, 0x005D3B40). 11 driver classes have their own
  clips; the class is the last column of `AddVehicleInfo`. All 253 clips are loaded (2.6 MiB).
- Turning needs more than 95 % steering. Tucking down needs 85 % of the top speed.
- Gestures when a place is won or lost: another vehicle within 25 m, 1 s pause between two (0x005C2370).
- The upper body also turns with the forces (0x005D5800).
- Steering wheel, handlebar and fork turn 1:1 with the front wheels (0x006A0200).
- The poses of a picture's drivers are computed on a frame worker while the picture is built (`PilotSkinSet`, `riderjob`); the
  game thread takes over any that nobody has begun. The player's pose is used for the shadow and the picture.

## 4. Exhaust

- Pipes are the boxes `SFX_EXHAUST1..16`, or else the bones `SPINE`, `SPINE1..10` (0x005CF170). All 78 vehicles have
  some.
- Smoke only below 15 m/s: a puff every .05 to .1 s, thinner with speed, larger with throttle (PP 52) (0x005CF2D0).
  Drawn ahead like dust, never mirrored. The first puff of a new pipe has size 0.
- Flame strength is the square of the larger of backfire (0x005D9D60; PP 645, 646, 653, 654) and
  `clamp(20 (speed share - .9)) × clamp(50 compression)`. The speed share is the player's, for all vehicles
  (0x00423380). Yellow, blue above 95 % of the top speed. Three crossed
  sheets (0x005EDB20).

## 5. Lamps

- Glow sheets in front of the lamps are separate materials (0x005CC780): `LIGHT_STOP` shows above 10 % brake,
  `LIGHT_BACK` in reverse gear. Their light is 5 times the authored one, brake red is 25 and position red 6
  (0x0069DA00, 0x006A0138, 0x006A014B). All 78 vehicles have brake lamps, 39 have reversing lamps.
  The lit rear lamp is pure red as on the PC. It looked pinker (36/24 against 0/0 in green and blue) only because the
  emulator screenshot was in the display's colours (`tools/to_srgb.py` converts them).
- `LIGHT_POSITION` and `LIGHT_HEAD` burn with the headlights. Those go by the clock alone, for every vehicle: off from
  6:30 to 17:30 (0x005CBDE0, 0x005B98D0). Sheets have opacity 0.9 at night and 1 by day; the port keeps brake and
  reversing sheets at 1 all day.
- The original lights the brake lamps by the vehicle's own pedal (above .1, 0x005CD8F0). Computer vehicles that are only moved
  along their path (all but the nearest four) have no pedal in the port: theirs are lit when they lose more than 2 m/s² and go
  out below .5 m/s² (ours; before, they kept the last pedal of the time they were near).

### Headlight beams

The original draws the two lamps of the player's vehicle as deferred omni lights (`omni.phl`, two screen quads) into
`sLightBuffer`. Trace at 22:00 and 01:00: range 250 m, full up to 5 m, cone 15 / 45 degrees, colour (1, 0.86, 0.49)
times 20, the beams 17 degrees down and 10 outwards. Positions: the centres of the two sides of the vehicle's
`LIGHT_HEAD` sheets. `tests/headlights_test.cpp` compares the constants with the trace's.

We have no depth or view-space normals before the main scene, so the geometry in the beams is drawn a second time into a
light target (`include/fuelgx/headlights.h`, `src/gxm_headlights.cpp`) and one fragment program adds up both lamps. The
shaders of the main scene read that target as `sLightBuffer`. By day there is no pass and the buffer is black, as before.

Differences: triangle normals instead of the G-buffer's; vegetation and water are not drawn into the pass and read the
light of what lies behind them; alpha-tested world meshes are lit as solid; only the player's vehicle has beams (the
trace shows no other moving vehicle at night, so whether the original gives them any is open). Mission scripts that
force the lights have not been looked for.

The cheaper ground tiers (`ground1bump`, `groundnobump`) put 0 in the light buffer's place.

The fast pairs (`src/fast_shaders`, `fastshade` 1 and 2, the Performance and Quality presets) have no light buffer. At
night (the same clock rule) their vertex programs take the two lamps as one, with range, falloff and cone of `omni.phl`
(`head_vp.inc`; ground cells near the camera are 1 m), and multiply the colour or extinction they hand on by
`1 + lamps / light of the night at this vertex` (sky by the vertex normal and the ground's occlusion, plus moon or low
sun). The factor also multiplies what the lamps do not light, so for objects the emissive part of the material and the
gloss of the sun count as light too (`fuel_ratio_mesh` in `mesh_vp.inc`, since 2026-12-28): without them flags and lorries
in the low sun were yellow. The pixel programs are then the day's. Three exceptions, all on the ground:

- within `kHeadlightNear` (25 m) of the lamps, the lamps' direction in the plane of the normal map goes to the pixels in
  two free channels of the texture coordinate, and the light there is multiplied by `1 + dot(normal.xz, uv.zw)`: the
  relief shows in the beam. It fades to nothing towards 25 m, so the two forms meet without an edge (the same view with
  every block drawn in the near form differs by 0.1 of 255 on average);
- painted ground (with a decal) multiplies its extinction by 16 in the pixel program, since a colour interpolator ends
  at 1;
- blended meshes near the lamps, that is the white lines of the camps, take the cone per pixel (`FUEL_HEAD_PIXEL` in `mesh_vp.inc` and
  `mesh_fp.inc`, `fuel_beam` in `head_vp.inc`; since 2026-12-28). Their triangles are metres long, and with the cone at the corners alone the
  beam ran sideways along the line and made it pale violet at night. Brightest fifth in the middle of the line, first camp facing west,
  PC / before / now: 01:00 75/69/212, 184/162/240, 86/80/234; 22:00 131/67/41, 180/113/68, 149/81/51. Right beside the car the PC is still
  lighter (01:00 146/134/227 against 94/85/219): it has two lamps turned 10 degrees outwards, we have one. The rest of the lamps' light
  stays at the corners. Not measured on the console.

Skinned meshes (riders, flags, banners, barrels) take the fast pair too, built from `scat_skin.vhl`: at night because the
translated shaders got no light with the light pass off, by day (since 2026-12-27) because those cost about twice as much a pixel
(estimated from the length of the programs). The same goes for body panels whose only normal map is that of the damage
(`bAddNormalLocal`). `fastshade 31` instead of 63 draws both as before.

The beam fades out over the last three tenths of `headrange` (Performance and Quality 130 m: with 80 m a house at about
60 to 90 m on the road at 22:00 stayed dark, which Original lights; in that view 130 gives the same picture as no
limit). With `headcull` 1 (on) only draws whose bounding sphere
reaches the pyramid of the two cones take a night form at all (ground per block, world objects per submesh or object,
other vehicles; the player's vehicle and driver are behind the lamps). `headcull` 0 is left for comparison. The
reference views log the number of draws (`REFVIEW HEADCULL`).

Against the form before (the lamps' light added per pixel to every draw at night), at `west` and on the road at 22:00
and 01:00 the pictures are close. What differs: a cast shadow of the moon or the low sun now dims the beam too; objects
have no relief in the beam; far objects in an occluded corner get less of it. Wheel tracks get no light, plants only in Quality (`headplants`, below).
The beam's light can be scaled with `headgain`: 100 % since 2026-12-28, 70 before. The 70 dated from the time when the exposure did not
darken for the beam and lorries and flags took too much of its light. Ground ahead of the car, left (22:00, Quality, with the exposure the meter
settles at, which 100 lowers by 1 to 3 %):

| | PC | Original | 70 | 100 |
|---|---|---|---|---|
| Crater Lake | 103/68/36 | 87/55/29 | 73/46/25 | 82/56/31 |
| first camp west | 39/28/17 | 34/24/14 | 33/24/16 | 39/30/18 |
| first camp north-east | 28/22/13 | 25/19/12 | 19/15/11 | 24/19/13 |
| Sand Dunes | 95/55/25 | 87/49/21 | 79/45/21 | 91/55/26 |
| Mount Rainier | 47/30/16 | 64/44/24 | 56/37/21 | 64/44/26 |
| first camp west, 01:00 | 34/33/57 | 29/28/51 | 28/28/55 | 35/35/59 |

**Plants in the beam (`headplants`, 2026-12-28, on in Quality, off in Performance).** On the console it costs 0.5 ms at Crater Lake at 22:00, and
the tufts in the beam are visible. Without it bushes and grass before the car stay dark at night in Performance and
Quality; on the PC and in Original they take the lamps' light. With 1 it is worked out per vertex (`plants_vp.inc`, the normal that `vh_base`
bends towards the viewer) and added to the sun's, as `ground_rotshape.phl` adds its light buffer. By day, and for plants outside the beam, the
programs stay the same; the pixel program is the day's in the beam too. Plants inside and outside the beam are drawn apart: 2 draws more
in the three views below. Vita3K, 22:00, Quality, off / on:

| Crater Lake | PC | Original | off | on |
|---|---|---|---|---|
| bush left of the way | 60/32/16 | 72/39/19 | 64/33/18 | 85/48/25 |
| bush right of it | 81/49/23 | 63/37/17 | 53/29/16 | 65/40/20 |
| grass in front, right | 65/44/21 | 53/37/18 | 38/23/12 | 59/42/21 |

At the first camp facing west the difference is hardly to be seen, at 22:00 and at 01:00. These numbers are from
before Vita3K had the mip bias in the fast programs ([SHADERS.md](SHADERS.md)): the tufts looked like pale lumps there. With it they are
blades as in Original, and the mean stays the same (62/44/22).

Cost: 280 instead of 221 instructions a vertex. Plant triangles in the beam of all in view: Crater Lake 13,011 of 18,281 in Quality, 3,162 of 5,850
in Performance; first camp west 2,365 of 4,163. CR20 after 15 s has 17,540 in Quality and 3,624 in Performance; it runs at 19:20,
without lamps. Three triangles of grass have five vertices, so Crater Lake is about 1.3 million instructions more a picture in Quality and 0.3
in Performance, and CR20 at night, with every plant in the beam, 1.7 and 0.4: by a rough rule (3.5 million a millisecond) 0.4 and 0.1 ms, 0.5
and 0.1 ms. Not measured on the console, therefore off.

(Later, 2026-12-29: most of what follows was the weather. The pictures had clear weather, the PC that of the place; LIGHTING.md, "The ground at Mount Rainier".) At Mount Rainier the ground is brighter than on the PC in Original too. Whatever the lamps light (the way, the lorries, the trucks) is on the PC darker by
the same factor of about 0.7 (before the tone curve), and the PC has extra light on the side of the sunset: sky, rock and
ground on the left are 1.5 times as bright as ours, on the right hardly. So its exposure seems to have darkened for light that we lack. It is
not the hour: from 21:45 to 22:00 the lamps against the sky are off by the same 2.3. Which light it is (haze, glow, weather) is not
known; that needs a trace of the PC there. The relief of the ground in the beam shows in Vita3K as on the
console since 28 December ([SHADERS.md](SHADERS.md), "Mip LOD bias in the pixel shader"). Draws without a fast pair (rain on the ground,
water) read the black buffer. With `fastshade` on ground and objects the pass is left out, and the light target and its
programs are not made.

**At dusk the beams are too strong** (2026-12-25). At 21:00 the PC's pictures of the camp match ours with `headlights 0`,
in Performance and in Original, while at 22:00 they match with the lamps on. With the sun up the sky holds the exposure
down and the PC's lamps hardly show; why ours show more is not known (no trace of 21:00). `headdusk N` (percent, default
100 = unchanged) is the share of the lamps' light while the sun is above the horizon, fading to all of it as it sets; night
is untouched. Mean of the lit lorries or houses in Vita3K, R G B, for 0 / 15 / 30:

| view | PC | Performance | Original |
|---|---|---|---|
| `dusk_west` | 81 49 25 | 62 39 21 / 73 49 26 / 82 57 30 | 86 52 26 / 98 63 32 / 108 73 38 |
| `dusk_spawn` | 45 31 19 | 46 33 22 / 49 35 24 / 51 38 25 | 43 30 19 / 45 32 21 / 48 35 23 |

With all of the lamps (100) `dusk_west` is 118 91 52 in Performance and 145 111 62 in Original. Candidate: `headdusk 25`
for Performance and Quality, 0 for Original. The exposure of Performance is Vita3K's estimate, so judge it on the console.
Since 2026-12-26 both presets set 25, as part of the low-sun look (docs/LIGHTING.md, "Horizon glow").

**`headdusk 0` everywhere since 2026-12-27.** The camps looked too bright at 21:00: a pool of light before the car and
lorries lit from the front. On the PC the lamps are switched on at that hour but the beam lights
nothing until the sun is almost down. Original in Vita3K, four camps at 21:00, mean distance to the PC in brightness: lorries 57
with the beam, 10 without; ground ahead 67 and 10; whole picture 6 and 1. Where the original leaves the beam out was not
found in its code. PC pictures of the first camp to the west (27 December) show when: nothing at 21:30, at 21:45 the lorries 50 to 60
brighter (of 255), and the same amount until 22:05. The code agrees: from 21:30 to 6:30 the original draws the headlights' light pass instead of
the shadow pass (0x006408A0, flags 0x80000 and 0x20000; LIGHTING.md, "Shadows only from 6:30 to 21:30"). So it now fades in between 21:30 and 21:45. The rear lamp is dark until 22:00 and
then burns, as in the port.

Tunables: `headlights` (0 off, 2 pass even if nothing reads it), `headres` (1, 2 or 4: resolution of the light target),
`headrange` (metres; 0 as far as the light reaches, about 190).

The two light programs are not game shaders; the prebuild run (`tools/prebuild_shaders.sh`) creates them by calling
`PrepareHeadlights`, so that they are in the packed cache.

### White patches under the car (fixed 2026-12-24)

The patches in the `spawn` view were not snow but the camp's painted ground: blended world meshes of shader 0, drawn by
`world_scene.cpp` without the car's occlusion box. Those draws now take the box when their bounds touch it. Performance
and Quality also switch shadows off for blended draws (`blendshadow 0`), so a draw with the box keeps its shadow.

The shadow on the patches is coarser in Performance (one shadow read) than in Original.

**Low sun on the car** (21:00): the stepped light on the buggy's exhaust and body in Performance was not the car's own
shadow but a world object's, cast from far away: its coarse caster (`casterlod 400`) left parts lit that Original has in
shadow. `casterlod0 200` takes finer casters in slice 0 while the sun stands below 25 degrees (3.7 to 3.8 thousand more
triangles a frame at the camp views; nothing by day; GPU cost not measured on the console). Still different at 21:00:
hard one-read edges, and blended parts of a vehicle (spare wheel and load of the sedan, vehicle 56) stay lit because
Performance draws them without shadow (`blendshadow 0`); `blendshadow 1` matches Original there.
`blendshadow 2` shadows the blended parts of the player's vehicle only and leaves every other blended draw as with 0
(same programs as with 1, nothing new to prebuild). It also changes the noon view (the sedan's load and sill are lit
with 0). Default stays 0 until the console has measured it
(`~/Projects/vita3k/runs/console/look_blendshadow/cfg/blendshadow.txt`).

## 6. Debris of a hard hit

- Player's vehicle only. When a contact moves faster than 5 m/s against the obstacle, `min(20, speed / 2)` pieces are
  thrown from that point, at most once a second (0x0051E9E0). Tyres on the ground and a bike or quad that lands upright
  do not count.
- Pieces (0x0052EE60): `IT_DYN_GrosBoulon`, `IT_DYN_GrosseTige`, `IT_DYN_PetiteTige`, `IT_DYN_PetitePlaque` from
  `DATAS/FONTES.DPC`. The kind is a rounded random number, so the big bolt is half as frequent as the others and one
  throw in eight gives nothing.
- Speed: up 3 to 12 m/s, sideways up to 6 m/s on each axis. Spin follows from it: `(vx - vz, vy, vx + vz)` rad/s.
- They only fall and spin: no collision, no drag. They sink through the ground, as in the original (flag +0xEB2,
  0x00722AC0), and go after 1.6 to 2.1 s (0x00533EC0).

## 7. Mud, water and dirt on the screen

All of it comes from the player's vehicle (0x005FD390, 0x005FD270) and is drawn over the finished picture in this order.
Positions run from -1 to 1, sizes are half the edge, 1 = half the height of the screen. Mud and water stay for 4 s and
fade evenly.

| | Mud | Splash | Drops | Dirt |
|---|---|---|---|---|
| Address | 0x005FFF30 | 0x00600D10 | 0x00600A40 | 0x005FFA70, 0x005FF8B0 |
| When | a wheel smokes, from 3 m/s | a wheel is deeper than 1 cm in water, from 3 m/s | wetness above .05 | dirt on the front part above .1 |
| Every | .7 to 1 s | .1 to .5 s | 0 to .05 (15 (1 - wetness) + 1) s | stays |
| Size | .3 to .5 | .3 to .6 | .01 to .03 | four strips along the edges |
| Place | x evenly, y from -1 up to .7 abs(x) - .7 | the same; wheels 0 and 1 to the left, 2 and 3 to the right | more towards the edges | fixed |
| Picture (`SHARED.DPC`) | `FX_SCREEN_TERRE01` to `03` | `FX_SCREEN_SPLASH01` | a quarter of `FX_SCREEN_SPLASH02` | `FX_SCREEN_DIRT01` |
| Shader | `ph_screenmud` | `ph_screenwater` | `ph_screenwater` | `ph_screendirt` |

- Water moves (0x00600F70): with `s` = clamp(.5 speed, 0, 1) outwards at `.05 s²` and vertically at `.05 s - .05` per second.
- Splash and drops in Performance and Quality (`directbb`): they bend the finished picture and have a pixel program
  of their own (`IsSplash`, `gxm_shader_build.cpp`), without a second tone curve and never darker than 60 % of the
  pixel they cover: over light water the refracted dark tyre came out as black shards. Original is unchanged.
- Mud and dirt in Performance and Quality (`screenmud 1`): the original blends them in linear light, where sunlit white paint is
  far above 1 and stays white behind mud. The picture of these modes has white cut to 1, so mud left soft grey spots on white
  vehicles. The pixel programs (`IsScreenMud`, form `kVarScreen`) now read the last finished picture, take their own share out of
  it and lift what lies above .83 back towards white; dark and middle tones are as before. White paint behind mud, darkest
  hundredth: 20 of 255 levels before, 6 now, 4 in Original. `screenmud 0` is the old form, `-1` draws none.
  Price on the console (CR20 in Performance at 75 %, `screenmud 1` against `0`, one race each): 0.95 ms of the chip's time a picture
  with 5 or more spots on the screen (the four strips of dirt count as 4), nothing measurable with fewer, 0.43 ms on average.
  Since 2026-12-28 the same formula is written shorter, compiled 11 instructions instead of 25 for mud and 24 instead of 36 for dirt
  (12 and 23 without the repair). Mud takes one colour for all its pictures, whose own colour hardly varies (35 of 255, spread
  2.5). On the console the shorter form costs nothing measurable (wave e8, 2026-12-28).
- Dirt: alpha = 2 dirt, colour = 3 times a colour that moves by a tenth per frame towards the smoke of the wheels (0x005EEFC0).

## 8. Visible damage

The rules of damage are in [VEHICLE_DYNAMICS.md](VEHICLE_DYNAMICS.md). `damageshow N` shows at least N % (for pictures, the
damage itself stays).

### Sparks (0x005D07F0)

- Player's vehicle: while a contact slides at 10 m/s or more (0x00996494), 20 a frame at that point, ahead or upwards at 10 m/s,
  against the way it slides. From the exhaust pipes of the simulated vehicles (0x005CF2D0): one a pipe at a gear
  change with more than .4 throttle, and now and then above 95 % of the top speed.
- A spark of a contact is a streak of 5 cm width with colour (15, 15, 8), life .1 to .3 s, falling at 5 m/s², fading with the fourth root of
  the life left. Bitmap `0x5218D400` (material `FX_SPARKLE`), additive.
- A spark of a pipe has its own emitter (0x005FC500, +0x14) with the same bitmap: 6 to 10 mm wide, 6 to 10 cm long, colour (10, 10, 4),
  life .7 to 1 s, falling at 9.81 m/s². Until 2026-12-28 the port threw a full burst of contact sparks there, thick white bars around
  the vehicle at every gear change.
- They are drawn additively (`SRCALPHA, ONE`), as light far brighter than white. Performance and Quality tone the colour in the pixel
  program; there the opacity counts before the curve (form `kVarScreen` of the dust program, `BlendMode::Screen`), as for the mist
  cards ([WORLD_OBJECTS.md](WORLD_OBJECTS.md)). Before, the colour was cut to white first and the sparks were faint and grey. `cardscreen=0`
  switches this form off for both.
- Port: one quad each instead of a strip of four points. `sparks` is the number per 1/60 s of a contact: 10 in Performance, 14 in Quality, 20
  in Original, 0 = none; at most 12 times as many alive, 256 in all. Exhausts farther than 60 m from the camera give none.

### Smoke (0x005CFDA0)

- By the worst of the ten parts: from .6 white smoke (`FX_CAR_Damage01`, 5 pictures a second, 2 s, at most 16), from .85 black
  (`FX_CAR_Damage03`, 10 a second, 2.5 s, at most 25). There is no flame in either. Place: the box `SFX_FIRE1`.
- Port: `dmgsmoke` vehicles smoke at once, the player first, then the nearest: 2 in Performance, 3 in Quality, 4 in Original,
  0 = none. The emitters stay in memory, nothing is loaded while driving.
- Performance and Quality draw it with an area of its own: `dmgarea` 240 = 240,000 pixels in
  Performance, 350 in Quality (0 = no limit, Original), for all vehicles together. Below 240 next to nothing of the plume was left. By the
  console's 0.2 to 0.3 ms for 90,000 pixels of camp smoke that is about 0.5 to 0.8 ms and 0.8 to 1.2 ms, only near a badly damaged vehicle; not measured yet. It shared `partarea` with the camp smoke at first, and the camp's fire went out behind a
  smoking car. What is too much is drawn a little smaller (not below .85), then the largest puffs fade out, which are those right in
  front of the camera, and the others get up to three times denser (`FitVehicleSmoke`). So the view is less covered than in the original, where the smoke of a badly damaged car drifts over the camera.
- In front of a sky brighter than white it is blended as `smoketone` 2 blends bright smoke (below), with the sky as bright as it is: blended
  after the tone curve, black smoke made a grey patch in the evening sky.

### Dents and scratched paint (0x005C7760)

- The dentable mesh of a vehicle (one, only in its nearest level of detail) carries an authored offset for 40 to 5,400 points, up
  to .5 m. A ball for each damaged part grows with the damage; the points inside move by their offset.
- The vertex program adds the offset (`TargetMorph`, `c[125].x` is the share) and marks moved vertices, for which the pixel program
  takes the scratched half of the paint and normal map.
- Port: the player's vehicle only, because the others are drawn in the farthest level of detail, whose meshes have no offsets. The
  offsets are a second vertex stream, made twice when the vehicle is loaded (45 to 230 KB each). The step works out which points are dented,
  at most every sixth step; the picture writes them into the buffer that is not drawn, at the earliest four pictures after the last
  change, so the display chip never reads a buffer that is being written. No further draw call. `dents 0` turns them off.
- Bent wheels: the code (0x006A2480) needs a box `DYN_DAMAGE` on a wheel. None of the 73 vehicles has one, so it never happens.

### Loose parts (0x005CC780, 0x006A2480)

- 37 parts on 17 vehicles hang on a point: doors, bumpers, side panels, mirrors, lamps, mud flaps (`V:DYN:n ... POINT= BOX= GRAVITY= SPRING=
  DAMPING=` in the skeleton, `DYN:n` in the part's line). 27 more such lines have no part that names them.
- Every time a damaged part changes by more than .01, each ball of damage that reaches the box `DYN_DAMAGE` of a part adds its damage
  times radius / distance. Above 1.6 the part comes loose, above 30 in all a loose part falls off. `AUTOSTART` parts (four flaps) are always loose. A
  repair puts everything back.
- A loose part is a point with gravity, spring and damping that stays behind when the vehicle moves and is held in its box; the part
  turns about its own origin towards that point.
- Port: player's vehicle only (the parts of the others are not separate in their level of detail). No further draw calls. The fallen part is a box that
  bounces and slides on the ground only (ours; the original hands it to its loose objects) and stays there until the vehicle is repaired. The
  shadow keeps the part. An axis about which the point could spin the part is left out (round lamps on two vehicles). `looseparts 0` turns it
  off; 2 loosens all parts and 3 drops them, for pictures.

### Shaking engines and turning fans (0x005CC780, 0x005C4980)

- 49 parts on 40 vehicles (engines, exhaust pipes, fenders) carry `V:DYN:n "Name" RPM[=degrees]`: they turn about their own origin and the
  long axis by 2 x degrees x cos(phase) x (.25 + .75 x throttle). The phase runs .01 radians per second and rpm: 3000 rpm are 4.8 shakes
  a second. Without a number, or with one that cannot be read (`0,3` with a comma, once), it is 1.2 degrees (0x009DD3CC). Most have .1 to .7.
- `TPM[=factor]` turns a part by .002 x factor radians per second and rpm, the other way in reverse. Only the three fans of the hovercraft
  `MESH_ID_BONUS_OFF_1` have it (factors 4, 1 and 2).
- Port: the player's vehicle only, for the reason given above. No further draw calls. `engineshake 0` turns both off.
- `LIMB=` (a part that lies on two points, 0x006A0200) stands in one line of one vehicle, for a spare wheel that vehicle does not have.
  Nothing in the game shows it, so the port leaves it out.

### The rider falls off (0x00528E40, 0x005C8B30)

- When a vehicle becomes a wreck and its parameter 655 is above .5 (15 bikes, 12 quads and `MESH_ID_BONUS_OFF_1`), the rider becomes ten
  bodies with four kinds of joint that start with the vehicle's speed. The vehicle is put back .97 s after the wreck, and the rider with it.
- Port: 13 points (shoulders, hips, head, elbows, hands, knees, feet) held at their distances, knees that bend one way only, friction on the
  terrain, pushed out of the vehicle's box. So the limbs do not move as in the original, which was read and not run beside it. Three riders fall
  at once, one place is kept for the player's; a fourth stays in the saddle. No further draw calls, no memory taken while
  driving. `riderfall 0` turns it off; 2 lets the player's rider go above 43 km/h, for pictures.
- Bridges, walls, trees and other objects stop the rider as well, by the collision shapes the vehicles use (`FindSessionObstacles`, at most
  24 near the rider); bushes give way. The points move at 30 m/s and more, so their way since the last step is tested, not only where they
  are. `riderwalls` 40 is how many metres from the camera this is done, for the player's rider always; 0 = only the ground stops them.
  The other vehicles that are fully simulated do not stop a rider.

### Dark patches under other vehicles (0x005D8420, 0x005D86B0)

- Racers and traffic have a soft black quad on the ground (`FakeShadows_G` 0x00509630, material `FAKESHADOW`, bitmap `0x4E0FD356`, black with a
  soft edge in its opacity). The player's own vehicle has none (flag +0x1A48).
- Whole vehicle, to 200 m: half sizes .8 x the distance between the wheels across and along; two wheels: .75 of the body across, half
  as long, opacity .6. It needs one of the two left wheels on the ground.
- Each wheel, to 20 m: half sizes one tyre width across (PP 51, 52) and 1.6 x the radius along (PP 49, 50), opacity .5.
- Both fade in within a third of a second, are gone at once, and keep 1 - fog, at least .2. Each corner is drawn 5 to 20 cm towards the eye, so that
  uneven ground does not cover it.
- Port: one draw call for all of them with the program of the wheel tracks, below the tracks; no new shader program. The places of
  the wheels are those of the rest pose on the ground under the vehicle, not each wheel's own contact. `carpatches` is the reach in metres: 60
  in Performance, 120 in Quality, 200 in Original, 0 = none.

### Vehicles far from the player

The original also simulates only the nearest four within 150 m; the others follow their path. They get no sparks, smoke or dust here.
Dust for them was weighed and left out: at the start of CR2 the loose pieces of the near vehicles alone cover 5.6 screens and are cut to 1.5 to 2
(`fxarea`), and from 40 m on a vehicle keeps at most 3 pieces in one, so dust from farther away would only push out nearer dust.

## How it was checked

- Rider falling off: 45,000 checks on the host (lengths, knees, ground, box). In Vita3K a bike and a quad at full throttle
  from the first camp: 20 falls in 13 drives, most of them in the lake where one sees little; one bike hit a barrier at 45 mph and its rider
  went over it (seen in pictures).
- Sparks, smoke, dents: read from the code and the data; there is no PC picture with damage. Looked at in Vita3K at 50, 70, 85 and 100 %
  on two vehicles and in a scrape at 90 km/h. Loose parts: all 37 swung on the host for 10 s; doors open in a turn and fall off in Vita3K.

- Driver: the original functions ran in an x86 emulator next to the port, 11 classes, 404,250 frames, no difference in
  layers, gestures, phases, weights and times. Not covered: "waiting" (not compared), the upper body (0x005D5800, read
  only), race results (states 38 and 39, never reached in the runs).
- Debris: the original's flight was run in the x86 emulator (constant sideways speed and spin, 9.81 m/s² down, through
  the ground). Five pieces found in a memory image follow the spin rule exactly and lie within 10 cm of the computed path.
- Exhaust: 0x005D9D60, 0x005CF2D0 and both emitters (0x004C53B0, 0x005EDB20) ran next to the port, 5 vehicles, nine
  runs of 300 to 500 frames: backfires, puffs, flame corners, texture coordinates and colours are equal within .001 (corners .002 m). Only
  the first puff differs, because the memory images start with a used emitter. The place of the pipes was given.
- Lamps: read from the code, looked at on three vehicles while braking. There is no PC picture with lit lamps, and the
  reversing lamps have not been seen in a picture.
- Dust, splashes, dirt: 0x005CAF40, 0x005CE530, 0x005CEB60, 0x005DA710 and the emitters ran next to the port with the
  same wheels, ground, wetness and random numbers. Scripted driving on 5 surfaces, as player and as other vehicle: number,
  place, speed, life, size, turn, colour and alpha of all births are equal within .001. Random driving (12 runs of 400
  frames, a buggy and a bike): equal within .004, except places by up to .015 m, a few births one frame early or late,
  and slightly different directions on bikes (see below).
- Skid marks: 3 vehicles, 300 frames each, up to 34,832 vertices a run. Marks start and end in the same frames with the
  same points; place, colour, depth and normal are equal. Tangents differ in the first two or three frames of a mark.
- Mud, water and dirt on the screen: the original's functions ran next to the port, 3 vehicles, 2,500 to 4,000 frames each with changing speed,
  wetness, depth, dirt and dust, up to 120 pictures at once: place, size, turn, colour, alpha and texture coordinates are
  equal within .002; a drop came or went one frame apart once per run. In the D3D9 trace (frame 16521) five mud splats and a
  splash have sizes and places within these ranges. Which of the pictures is drawn by lot was not compared.
- The size limit and the fading are read from the shader and its constants in the D3D9 trace, not run.

- PC picture "drive" (D3D9 trace, frames 16380 to 16521): full throttle from the start of the first camp, 58 mph after
  5.5 s, then the buggy hits the stranded boat, turns right, flies over it and lands hard with slipping wheels. That landing is
  the dust in the picture; steady driving at 47 mph raises less. The port on the same drive (`time 10.8887`,
  `drive X -51232 -30270 0.0 7.0 1 0 99 0`, first run after a start, later ones find the boat pushed away) hits the boat
  at the same place and ends at 49 mph with the same view and dust at both rear wheels. Revs differ: 2,600 on the PC, about 4,700 here.

## Differences from the original

- Fixed pools: 768 particles (when full, the player's replace those of others), 192 skid marks (the oldest goes).
  At most 32 flames and 160 pictures on the screen.
- Computer vehicles without the full simulation (all but the nearest four within 150 m) have no dust, marks, exhaust, sparks or
  reversing lamps.
- The speed of the contact point includes the sideways offset of the drawn wheel (up to .23 m), the original leaves it
  out: less than .03 m/s.

## Missing

| What | Address | Note |
|---|---|---|
| Headlights with position lamps and headlamps | 0x0069E020, 0x0069DF30 | lights named `V:HEADLIGHT` |

## Sun on world particles (camp smoke)

World particle draws set the node's matrix; the renderer turns the sun and sky directions into the node's space when
the draw is submitted (`LocalizeLight` in `src/gxm_uniforms.cpp`). That is what a PC trace holds for the `scat_part`
draws. Commit 048009f turned them a second time in `world_particles.cpp` and made the camp smoke far too bright; it is
reverted. When comparing light constants with a trace, compare what is submitted, not what the caller wrote.

## Emissive light of world particles (the red glow of the camp smoke)

`scat_part.vhl` passes the emissive light to the pixel shader in `COLOR0`. D3D9 (shader model 3) does not clamp that
interpolator; the Vita clamps it to 0..1. The red signal smoke's emissive is about (4.2, 1.4, 0.85) in a PC trace,
which arrived as (1, 1, 0.85): grey-white smoke. Both translators now move this one value to `TEXCOORD9` (rule in
`emit_struct`). `sfx.h` passes the wheel dust's `skylight` in `COLOR0` too and gets the same rule: it is the light of the
dust's shadowed side (`lerp(skylight, sunlight, shadow)`), so clamped, dust in shadow lost light, mostly blue at night.
The PC traces hold no wheel dust draw to compare with; the rule rests on the shader and the traced `DSKY_COLOR`
(0.54, 0.65, 4.15 at 22:00). Performance draws dust with its own shader, which does not read the value.
Plants and grass (`ground_rotshape`) are the third case, see [VEGETATION.md](VEGETATION.md), "Colour above 1".

At `west` the PC trace holds two `scat_part` draws (the near node: one additive, one alpha blended). The port's
Original also draws the two nodes about 100 m away; why the PC does not is unknown.

## Camp smoke in Performance and Quality (port's own, not in the original)

- World particles are drawn out to `partdist` 200 m (fading from 150 m; 80 m until 26 December: on the console 200 cost
  no picture in CR2, 99.7 against 99.6 %, and CR57, 99.4 against 98.6 %), at most `partquads` 6 quads of an emitter of
  smoke (fewer, denser) and about `partarea` 90 = 90,000 pixels in one picture (160 until the console showed 0.7 to 0.9 ms for it;
  90 costs 0.2 to 0.3 and loses the faint grey column above the red smoke): emitters that do not fit are drawn
  smaller and denser (not below 0.4, a glow not below 0.1), then faded.
- In every mode a picture has room for 48 effects with 448 quads (`SharePlaces`): since 28 December the largest on the picture get it,
  before that the first ones of the list. At CRATER OF THE MOON the small smokes of the burnt forest took it all, and the fire at the tower
  was missing in Original and Quality. An effect that finds or loses its place comes or goes within eight pictures (up to 64 effects and 512
  quads for that time), and one without a place must be 25 % larger than one with a place to take it. The original has no such limit: one
  pool that grows to 32,000 particles (0x007D39C0), all of them drawn. `partplaces` 0 takes the first of the list as before, for a
  comparison on the console; `partleft` in the lines REFVIEW CATS counts the effects in view without a place.
- Additive glows (material flag 0x1000) keep all their quads in every mode: their brightness is their number.
- Smoke beside the picture or behind the camera moves in steps of up to 0.2 s in place of one a picture (`partview` 1, Performance
  and Quality; `WorldParticlesNearView`, with a margin of 5 m). The picture that shows it again makes up for the rest first.
- Smoke that nobody can see is not simulated (`partsleep` 1, `StepWorldParticlesInSight`): beyond `partdist` + 40 m it stands
  still, and coming nearer it makes up for up to ten seconds, at most twelve steps of 0.2 s a picture, before the place
  where it is drawn; after a jump at once. In race CR58 there are 243 such places, of which 190 were moved in every picture
  (8.0 ms of the console's game thread, 26 December, `laps 1`; CR7 0.4). Quality and Original draw without `partdist`: this rule changes nothing there.
- `src/fast_shaders/parts_*` (fastshade bit 4): one texture read, no shadow reads, tone curve in the
  shader. A glow gets a linear 0.55 share of each quad instead of the curve; with the curve on every quad, the sum of
  twenty quads is yellow-white.
- **Smoke brighter than white, first form** (`smoketone` 1, 2026-12-26, replaced by 2 below; `include/fuelgx/smoke_tone.h`). The original blends smoke in its HDR
  picture and applies the tone curve to the sum. Sunlit camp smoke is there up to four times as bright as white in red and nearly
  transparent. Drawn straight to the display (`directbb` 1) every quad was cut to white first: the big warm cloud of Crater Lake by day was missing. The CPU knows all of that light (material, sun, sky, haze, mean of the texture), so it now
  gives such quads the colour and alpha that blend after the curve as the original does before it. No shader changed, no quad is added.
  One alpha for three colours cannot fit every background: the fit is made for the whole pile of quads that lie over each other, against
  a dark, a middle and a light background and a bright sky. Smoke not brighter than white and additive glows stay as they were.
  Crater Lake by day in Quality, middle of the cloud, same exposure (Vita3K, sRGB): before 118/110/80, now 170/154/117, with `directbb 0`
  189/151/92. So it is still a little less orange than it should be. The fire's yellow foot is a glow, see below.
  The fit has a closed form (43 ns a quad on the Mac, a search over 13 alphas 244; the test compares both). Quads fitted in a picture
  (`smoketoned` of `PERFCOUNT`, Vita3K): 75 at Crater Lake by day, 29 at the first camp at 21:00, 3 at 22:00, 0 on average in CR56 and CR58.
  At night (first camp at 22:00, Crater Lake at 21:00) the switch changes next to nothing.
- **Dim glows, first form** (`glowtone` 1, 2026-12-26, replaced by 2 below; `GlowGain`). The share of 0.55 suits a bright pile of glow quads. The curve is 1.85 steep for dim
  light, so a dim glow came out up to 3.4 times too dark: at 21:00 the red glow of the fire at Crater Lake was missing. The CPU now adds up the
  light of an emitter's pile and raises its colour to what adding before the curve gives, never below the old share. All three colours get the same
  factor, from the brightest one; with one for each, bright red flames turned white. No shader changed.
  Fire at 21:00 (Quality, same exposure, Vita3K, sRGB; before, now, `directbb 0`): Crater Lake 81/49/24, 101/52/28, 94/47/23; Mount Rainier
  134/76/41, 160/82/45, 189/99/51. First camp at 22:00: 168/69/32, 191/80/37, 191/80/40.
- **A share of its own for every colour** (`smoketone` 2 and `glowtone` 2, since 2026-12-27; `ScreenSmoke`, `ScreenGlow`, `BlendMode::Smoke`).
  The picture gets `light x (1 - picture) + picture x (1 - cover)` (factors INVDESTCOLOR, INVSRCALPHA). So each colour lets through
  `1 - cover - its light`: smoke that is very bright in red covers the red behind it and leaves the blue. Plain premultiplied blending
  (`light + picture x (1 - cover)`), planned at first, was calculated to be no better than `smoketone` 1 for bright smoke, because its
  slope is the same for all colours. Light and cover are fitted on the CPU for the whole pile (least squares over backgrounds up to the sky
  behind that emitter), then shared out to the quads.
  - An emitter with nothing brighter than white keeps the old blending and program; that is already right to a few levels. Between 1 and 1.25
    the fit goes over from the old look to the new one.
  - Glows use the same blending with no cover. Each quad's light goes by the curve at the light that lies round it (up to 32 places an
    emitter), in every colour. One value for the whole emitter, as calculated first, made the thin upper end of a fire far too bright.
  - The pixel program is shorter than the old one: the curve is worked out on the CPU. The cover travels in the fraction of the corner's
    register (`kSmokeCoverUnit`), so the vertex keeps its 44 bytes.
  - The foot of the fire at Crater Lake looked too bright with it (21:00: 168/94/44, PC 106/45/24). That is the scene behind the fire, which
    lay in the headlight beam and lacks the far shadow. With `headdusk 0` and `shadowslices 4` the foot is 106/44/24 (`glowtone` 1
    83/39/21) and the glow above it 99/42/24 (84/37/22, PC 109/46/27); by day 159/99/64 (139/103/75, PC 132/87/56).
  - Two new programs, the pixel and the vertex half of `scat_part` with `FUEL_PREMULTIPLIED`. The old pair stays in use for dim smoke.
  - CPU: 61 ns a quad on the Mac (`ToneSmoke` 44), 52 ns an emitter. The console is not measured.
  - Measured in Quality at the same exposure (Vita3K, sRGB, mean of 3 pictures because the fire flickers; PC pictures brought to 544 lines):

    | Place | PC | value 1 | value 2 | `directbb 0` |
    |---|---|---|---|---|
    | Crater Lake by day, middle of the cloud | 212/137/84 | 182/136/98 | 225/152/92 | 220/144/86 |
    | the same, upper cloud | 191/163/113 | 147/139/104 | 181/153/102 | 174/144/94 |
    | Crater Lake 21:00, red glow | 109/46/27 | 103/54/29 | 129/60/31 | 92/46/23 |
    | First camp 21:00, smoke | 210/161/63 | 161/116/60 | 179/126/53 | 209/145/65 |
    | First camp 21:00, red glow | 224/127/61 | 178/101/52 | 208/112/46 | 232/133/55 |
    | First camp 22:00, red glow | 212/109/59 | 184/78/36 | 199/96/52 | 215/106/57 |
    | First camp 22:00, foot of the fire | 247/156/92 | 223/103/52 | 228/127/75 | 242/138/80 |

    Not better: the glow at Crater Lake at 21:00 is now a little too strong (in another run of 5 pictures 109/58/30), and the ground beside that
    fire is lighter than on the PC with either value.
  - The start flares of CR56 (Performance) are nearly transparent before the bright sky and red-orange before the dark trees, as with
    `directbb 0`; value 1 drew an opaque orange cloud before the sky (214/168/138, now 211/190/174, `directbb 0` 214/197/177).

Measured at `west` (Vita3K, quads' rectangles clipped to the screen; the values move with the particles): Original
123 to 127 quads / 800 to 1,080 kpx; Performance 27 or 28 quads / 130 to 171 kpx (before: none). Close to the camp
Original reaches 2 to 7.5 million pixels, Performance stays at 160,000: the glow is weaker at 17 m and only a small
lamp at 4 m. GPU time on the console is not measured yet (`runs/console/perf_h4/cfg/campsmoke.txt`).

## Cost in Performance (port's own, not in the original)

Loose pieces (dust, stones, spray) cost by the area they cover, and the opponents throw most of them. In Performance
only; Original draws everything as before.

- A computer vehicle throws fewer, larger pieces the farther it is (from 8 m, at most 3 in one at 40 m), no stones or
  spray beyond 25 m, and nothing new when it is behind the camera and more than 12 m away (`fxlod 0` turns this off).
- One picture's loose pieces cover at most `fxarea` 150 = 1.5 screens: the player's own count first and stay whole,
  the others' farthest fade out (over 0.3 screens, so nothing pops). They keep at least 0.4 screens.
- No loose piece that stays in the world is drawn larger than `fxsize` 170 pixels half edge (player's near dust).

Measured at the start of CR2 (Vita3K, 18 s, sum of the quads' rectangles on screen): peak 5.6 -> 2.0 screens,
usual 3 -> 1.6. CR1 was below 1.7 before. Console GPU time is measured by the performance side.
- The other vehicles' wheel tracks on soft ground are lit as flat ground: diffuse map and shadow, no normal map, no
  highlight (`trackcheap 0` turns this off). The player's tracks and marks that touched tarmac are unchanged.
  Both keep the vehicle's shadow although `blendshadow 0` takes it from everything else that is blended: until 29 December that switch
  took it from the tracks too, and they lay pale in the shadow. The black patches under other vehicles go without.
  Measurements: [CONSOLE_TESTING.md](CONSOLE_TESTING.md).

## Octagon dust (`dustoct`)

0 (default): squares. 1 and 2: the smoke and axle dust puffs are octagons (the other pieces keep their squares; 8
vertices and 6 triangles for every piece then). The puffs' pictures (atlas `0x34D30850`, 128x128 cells) are not quite
empty in the corners:

| `dustoct` | corner kept (part of a half edge) | area less | largest alpha cut off (of 255) | mean |
|---|---|---|---|---|
| 1 | 0.5 | 12.5 % | 5 | 0.2 |
| 2 | 0.414 (regular) | 17.2 % | 23 | 0.8 |

Console cost not measured yet.

## Navigator: arrows beside the compass (not yet compared with the PC)

The original's compass, beams and arrows belong to `Navigator3dHUD` (vtable 0x009A55BC, `Navigator3DArrows.cpp`).

- Element rectangle: 90 % of the screen, the compass line 3.5 % of the screen height at its top (0x004BF680); scale
  0.9 x width / 1280.
- 0x004C0A40: while the player's objective is on the compass it gets its icon; more than 10 px x scale beyond either
  screen edge (0x004C10C0), or behind the camera (side by the cross product), an arrow entry instead (types 0x12 left,
  0x13 right).
- 0x004C1BF0 draws one to three squares of 24 px x scale with `FX_GPS_ARROW` (material 0x41C7296E, 256x128 DXT5,
  mip chain), 1.1 sizes apart, alpha 1 / 0.7 / 0.4 from the outermost, one step every 0.1 s; the right end mirrors
  the picture. Each square shows the whole picture (0x0060ACF0, 0x0060B490). Tint: numbers 2..4 of `Param/pp001.tsc`
  (block 0x00A6749C, filled by 0x0066B3B0) = 189, 19, 3, divided by 510: dark red. Port: `HudNavArrows`, `HudNavSide`, drawn in `DrawHudCompass`; the "3D GPS" option turns them off.
- No new shader program (the 2D picture program), texture loaded with the other HUD sprites, at most 6 small quads.

Open:

- No PC picture or trace of the arrows: nav1.trace holds only the compass and one beam.
- The route chevrons over the road are in [INTERFACE.md](INTERFACE.md), "GPS route".
- The compass beam (`FX_NAVIGATOR3D_LINE`, material 0x300BFF2A) was already the original picture and shape.
