# The player camera of the original

`src/retail_camera.{h,cpp}` is a port of `CameraMove_G::Update` (0x00412E80) with the vehicle views (0x0040A160). It
replaces the guessed spring arm. `StepChaseCamera` (`src/ingame_vehicle.cpp`) feeds it from `RetailVehicleDynamics` and
turns the result into matrices; `StepSessionCamera` (`samples/fuel_ingame/main.cpp`) supplies ground, objects and stick.

## Views

| Number | Name here | Selected | Order of the button |
| --- | --- | --- | --- |
| 5 | `Near` | when a game starts | next is `Hood` |
| 1 | `Hood` | | next is `Far` |
| 4 | `Far` | | next is `Near` |

There is no other view for the player and no look-back: the input code only ever clears the byte that looks like it.

Tuning comes from the vehicle's `VehiclePP` block: 404..406 for the surface shake (frequency and gains) and 33 values from
`407 + 33 * (view - 1)`:

| Row | Meaning |
| --- | --- |
| 0 | distance (hood: forward offset of the eye) |
| 1, 2, 3 | pivot forward, side, height |
| 4 | pivot shift against the tilt of the body |
| 5 | pitch of the arm at rest, degrees |
| 6, 7, 8 | field of view at rest, at speed, with boost |
| 9 | near plane |
| 10 | hood: spring gain; others: share of the ground clearance term |
| 11, 12 | how fast the view swings behind the vehicle with grip / while sliding |
| 13..15 | roll: smoothing in, out, gain |
| 16..19 | fore and aft: in, out, gain accelerating, gain braking |
| 20..23 | up and down: in, out, gain up, gain down |
| 24..26 | sideways: in, out, gain |
| 27..30 | pitch: in, out, gain braking, gain accelerating |
| 31, 32 | no use found in the vehicle views |

Distances are multiplied by 1.5 for vehicles.

## Behaviour

- **Field of view** is the horizontal angle of a 4:3 picture and widens with speed; vertical =
  `2 atan(0.75 tan(h / 2))`, independent of the aspect ratio. Rest 77 -> 61.64 degrees.
- **Smoothing** everywhere is `x += (target - x) * (1 - rate ^ (-30.3 dt))` (0x004100B0), so it does not depend on the
  frame rate. Gaps below 1e-6 close at once.
- **Arm** (0x00409870): stick look, swing behind the vehicle (stronger with speed, weaker while the player looks around),
  trailing of the velocity, length, collision. The view also turns with the mean slope of the ground 15, 30 and 60 m
  ahead, where a water surface counts as ground (0x00402620).
- **Recentring**: the view stays where the stick left it while the vehicle is slower than 1 m/s and swings back one second
  after the stick is released above that.
- **Sway** (accelerating, braking, turning) moves and rolls the pivot, not the arm.
- **Landing** dips the view; **surface shake** needs a wheel on the ground and `bumpHeight` > 0 of the surface.
- **Collision** (0x00406490): a sphere of 1.2 m travels with the eye in up to five steps and is pushed out of solid
  objects of more than 1 m3. The eye also stays above the ground below it.
- **Water** is ground for the camera: the collision ends with "eye at least 0.5 m above the ground below it" and calls the
  height function 0x00402620 for it (0x00409C26), which takes the water over the terrain. So the camera never dips under.
  A vehicle that sinks is wrecked after 0.5 s with every wheel deeper than VPP 581 (or at once below 5 m/s), the picture
  fades out and it is back on the trail 0.967 s later (2 s with the fade in).
- **Cut**: `RetailCameraState::snap` puts everything at rest. `StepChaseCamera` sets it until the vehicle is simulated and
  when the vehicle is suddenly more than 40 m away from the eye.
- **Boost** widens the field of view in the original code; no retail vehicle has it.
- **Camp menu**: the camera stands still at `CAMERA_HUB` looking at `TARGET_HUB`, 85 degrees (4:3) = 69.0 vertical, near 1,
  far 50000. Position and direction of the first camp agree with a retail frame to 1 mm.

## Controls

The original reads a gamepad through DirectInput with a range of +-256 per axis (0x008707A0) and hands on
`min(|value|, 255) / 255` for each half of an axis (0x0083B340, 0x0083B710). There is no curve, and it sets no dead zone. The
camera then ignores its stick up to 0.5 and subtracts 0.5 from the rest (0x00414DD0), so full deflection counts 0.5
(`RetailLookAxis`). Mouse look has its own scale.

| Vita | Action | Compared with the original |
| --- | --- | --- |
| Left stick | steer, lean | linear; 0.20 dead zone for the hardware |
| Right stick | camera | the original's 0.5 threshold, no other dead zone |
| R / Cross, L | throttle, brake | on or off: these Vita buttons are digital, the original accepts any level |
| Square | handbrake | as on the PlayStation 3 |
| Triangle | back to the track | as on the PlayStation 3 |
| Circle | hide / show the 3D GPS | as on the PlayStation 3; the row in Options > Display is the same switch |
| L + Start | next view | |
| Select | the map | the original opens the map |

### All buttons against the PlayStation 3 version

Decided (2026-12-24): Triangle, Square and Circle follow the PlayStation 3 while driving, and (2026-12-27)
that Select and the D-pad do too. Original: `PageOptionsControllerConfigPS3.tsc`. The PC's `Input/input.PC` differs in one
point: it binds the D-pad's left and right beside the stick, but not its up and down to leaning.

| Button | PlayStation 3 | Port |
| --- | --- | --- |
| R, Cross | accelerate (R2), action (Cross) | throttle: the Vita has one pair of shoulder buttons |
| L | brake, reverse (L2) | brake, reverse |
| R1, L1 | menu navigation | the Vita has none; L and R in menus |
| Square, Triangle, Circle | handbrake, respawn, 3D GPS | the same |
| Left stick | steer, lean | steer, lean |
| D-pad | steer, lean | steer, lean |
| Right stick | camera, change view | camera; L + Start changes the view (no R3 on the Vita) |
| Select | map | the map, in free ride and in a race |
| Start | menu | pause menu |

Only in the port: L + Start changes the view. The other shortcuts with L are gone, L is the brake: weather and time of day
are in Options > WEATHER, a custom race is placed from the pause menu of the free ride, the vehicle is changed in the
garage (`MENUS.md`, "The port's own entries"). L + Square (post effects) and L + Triangle (test overlay of the streamed
world) went before: a player who braked and pulled the handbrake switched the post effects off. Triangle and Circle
therefore also work while braking or reversing.

Rumble: the Vita has none.

## Checks

- `tests/retail_camera_test.cpp`: the original code ran in an x86 emulator on a made-up drive with made-up tuning values
  (1120 frames: acceleration, turns, a slide, two jumps, stick look, all views, boost, braking, reversing). The port alone
  stays within 0.4 mm (eye), 0.1 mm (target) and 0.0002 degrees.
- 16 recordings of the original physics and camera together on four retail vehicles (kept outside the repository): 2-4 cm
  over 770 frames of driving and jumping, up to 11 cm in the longest one with object contacts. There the ground heights,
  contacts and random numbers came from the recording. World coordinates have a resolution of 4 mm at that camp.
- 430 frames of a retail capture (parked, 60 mph, a turn with a skid, stop), fed with nothing but the drawn vehicle poses:
  eye 9 mm median, 20 mm mean, 0.2 m at worst in the skid; vertical field of view 0.03 degrees mean, 0.3 at worst. The
  capture has no grip state and no terrain heights, those were estimated from the path of the vehicle.
- `tools/run_refviews.sh` logs `REFVIEW CAMERA` for each pose of a parked vehicle. Against the five parked
  retail cameras the eye is 2.6-3.6 cm too high and within 1 cm sideways, the vertical field of view within 0.01 degrees.
  A parked camera keeps the arm of the frame in which it was placed. On the host, a level body in that frame gives 1 cm or
  less, a nose 0.6 degrees down (the settled pose) 3-4 cm. The body pose of the PC game in that frame is not known.

## Differences

- The original rounds down (FPU control word), the port to nearest. A timer can therefore end one frame apart.
- The port's objects are boxes around props; trees do not stop the camera.
- The random numbers of the surface shake are a different sequence.
