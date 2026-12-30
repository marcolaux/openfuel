# Lighting of the scene

The light, sky, haze, exposure and shadows of the port follow the PC game. Sources: the D3D9 trace of the first camp (seven
frames), the retail shader sources and the retail code addresses named below. Host tests: `tests/retail_light_test.cpp`,
`tests/retail_shadow_test.cpp`.

## Light of a frame (`retail_light.h`)

`EvaluateRetailLight` turns game hour, weather, camera and lowest ground height into one `RetailLight`.

| Part | Retail code | Rule |
|---|---|---|
| Sun path | 0x00780920 | 06:00 - 22:00 is the day half circle (11.25 degrees per hour), the night uses the other half |
| Light direction | 0x00780920 | y = max(\|y\|, .05), then + (0, .25, 0), normalised; also at night |
| Sky direction | same | .3 x horizontal part of the light + up |
| Sun, ambient, sky colour | 0x00781F50, 0x00782080, 0x00782200 | from the transmittance 0x00781D70 |
| Scattering constants | 0x006409D0, 0x007816C0, 0x007813D0 | vertex registers c6 - c16 |
| Lowest ground | 0x0077A240 | 5 x 5 points, 1000 m apart, on the bare height map (0x00445570: no relief, cliffs, roads or places) |

Drawing code calls `UploadRetailLight(r, CurrentRetailLight())` and uses `RetailSceneVariant()` as technique variant. The
queue turns the directions and the eye into object space for every item (`gxm_uniforms.cpp`), as retail does; no other code
writes state blocks 4, 14 and 15.

The sky is a 96 x 48 dome of 45 km radius with inscatter per vertex, plus the sun quad. There is no separate fog.

**Only the part of the dome in view** (`skysectors` 1, on in Performance since 2026-12-29: on the console 0.36 +-0.25 ms less of the chip's time in CR20, nothing found in CR57 and CR3; off in Quality, where nothing was found either, and in Original; `sky_patches.h`, `tests/sky_patches_test.cpp`).
The dome was drawn whole in every picture and in every face of the reflection cube: 9,216 triangles and 9,312 vertices, of which about 80 %
lie outside the picture in a race. Now its index list lies there a second time in 24 sectors of 4 slices and two bands (above and below 30
degrees), and only what is in view is drawn, in one to four runs. Corners and triangles are the same, so the sky is too. From a car
1,624 triangles and 1,050 vertices in 1.26 draws on average (test, level view of 55 degrees). Vita3K, 13 views at 19:30 in all directions,
straight up and from above with 95 degrees: 4,400 to 7,600 triangles a picture less, 0 to 3 draws more, and no difference beyond that of two runs with
the same setting (flags, smoke). Memory: 54 KiB for the second list. By estimate 0.35 ms where the picture waits for vertices.

**The sun behind smoke** (`suntone`, since 2026-12-26, since 2026-12-29 with 5, see below; `EnqueueSunThroughSmoke`, `SunColorThroughSmoke`). In the original the disc is many
times brighter than white and stays white behind thin smoke. With `directbb` 1 it is cut to white first, and each quad of smoke then took
light from it: at Sand Dunes at 21:00 it had nearly the colour of the sky. The CPU now adds up the camp smoke in front of the disc, and the
sun quad is drawn once more just before the nearest of it, with the light that comes through (another `gDLight.Color`, same program, depth
tested). Only with smoke there, not for the moon, and not under clouds, where no direct light comes through. It costs one quad of about
80 x 80 pixels. Disc at 21:00 (Vita3K at the console's exposure, sRGB): before 242/217/128, now 246/246/127, sky beside it 243/233/97;
`directbb 0` 234/234/128, PC 235/235/176. See-through things without depth between the nearest of that smoke and the sun are covered by the disc.
`suntone` 2 (since 2026-12-27) lets thin smoke take nothing from the disc (`SunThroughThinSmoke`: all of it down to two thirds, then in
proportion). At Sand Dunes at 21:00 about 0.7 comes through the smoke. The sky beside the disc has the PC's colour there, but the PC's disc is as pale as ours without
smoke. That is taken from this one picture; the reason is not known, because the original's trace has the sun before the smoke, once. Disc (Vita3K, sRGB, mean of 3
pictures): `suntone` 1 245/245/133, 2 245/245/185, `directbb 0` 231/231/132, PC 235/235/175; brighter than the sky left and right of it: 16 and 26, now 23 and 34,
PC 28 and 34. The redder the sun, the more of the smoke's own colour stays (`SunGreenToRed`: factor 1.5 at 21:00, falling evenly to 1.15
at 21:42; with 1.5 at every hour the disc was a flat pure yellow at 21:36). Disc through the evening, at the exposures at which the skies agree
(`directexpfix` 1000, 563, 397, 280, 214; there are no PC pictures of the other hours):

| | 20:30 | 21:00 | 21:18 | 21:36 | 21:50 |
|---|---|---|---|---|---|
| `suntone` 1 | 225/209/193 | 245/245/135 | 249/248/52 | 251/198/43 | 161/69/27 |
| 1.5 at every hour | 226/210/193 | 245/245/185 | 249/248/66 | 252/242/17 | 162/92/14 |
| `suntone` 2 | 225/208/193 | 245/245/184 | 247/246/62 | 251/219/34 | 168/82/21 |
| `directbb 0` | 182/182/180 | 230/231/129 | 241/238/46 | 248/218/13 | 164/85/13 |

**The disc without its blue** (`suntone` 3, since 2026-12-29). With `suntone` 1 and 2 the disc behind smoke was a hard yellow oval in a white sky (CR57 at 18:30 in Quality), and
with some clouds magenta. The colour handed to the sun's program was worked out as if the air in front of the disc did not change with it. But `scatteringfinish()` colours the air with the same light, towards the
sun all of it: a colour that fell below zero took the air's blue away as well. Now the air is reckoned with (`SunColorThroughSmoke`, `withAir`), on the CPU, with no other shader. By calculation light clouds
were enough for it at every hour, a clear sky only from about 20:30 on, and there weakly; without smoke in front of the sun there was no fault. It is as old as `suntone`, and has nothing to do with the glow.
The factor of `suntone` 2 for thin smoke is not needed any more: 3 is the plain calculation, and 4 the same with that factor. Disc, and sky beside it (Vita3K, sRGB, one picture each):

| | `suntone` 2 | `suntone` 3 | sky beside it | Original |
|---|---|---|---|---|
| CR57 18:30, weather of the place | 221/221/4 | 221/221/221 | 213/213/213 | 221/221/166, sky 213/212/191 |
| Sand Dunes 21:00 | 245/237/230 | 245/237/211 | 235/199/77 | `directbb 0` 231/231/170, sky 223/200/70 |

`suntone` 5 (default) is 3 with one thing more: the second disc is drawn only as far as disc and sky differ once both are cut to white (`SunStandsOut`: nothing below 4 % in every colour, all of it from 20 %).
At CR57 both are white, so it stood there as a hard white coin; now the smoke covers it. The quad cannot be made transparent, so in between its colour goes over to that of the smoke; a test runs the clock from 18:00 to 21:00 and allows no jump.

With some clouds at CR57 the disc was 221/4/220 and is 221/221/193 (measured with `suntone` 4), the sky beside it 213/213/180.

While driving past, the colour of the disc stays the same from picture to picture (Vita3K, 21:18). The sum on the CPU takes about 0.1 us a picture on the Mac, plus a few operations a quad.

**Known difference: camp smoke in front of a sky brighter than white is reddish, not yellow** (found 2026-12-29, left as it is). The original blends the smoke before the light is cut to white: behind it the sky
is up to twice as bright as white, so the smoke hardly darkens it and takes mostly its blue, a pale yellow. With `directbb` 1 the smoke is blended after the cut. `BlendMode::Smoke` adds nothing to a white
background and darkens it by one share for all three colours, so it cannot turn white yellow. Middle of the smoke at CR57 (Vita3K, Quality, sRGB):

| | here | Original |
|---|---|---|
| 18:30, sky brighter than white | 206/193/191 | 224/221/187 |
| 12:00, sky darker than white | 193/138/116 | 199/145/115 |

Fitting camp smoke to the full brightness of the sky, as vehicle smoke is (`SmokeBehind`, `bright`), changed no pixel there and brought nothing at the first camp (mean distance to Original 15.9 before, 15.8 after), so it was taken out again.
A repair would need another way of blending, with a changed program.

`gDLight.Ambient.w` (block 14 + 0x3C) scales the ambient and sky terms: 1 for the world, .666 for the player car and driver
(measured in the trace; the code that computes it was not found). Pass it as the third argument of `UploadRetailLight`.

Reflections (`sGlobalCube`, `retail_sky_cube.h`) come from a 128 x 128 x 6 F16x4 cube around the camera. As in the retail
trace one face is drawn per frame, in turn and also while standing still: the sky dome without the sun, then the ground
without shadows, water or objects (projection 90 degrees, near 1). The brushed lines on metal and the tones of the lake
are this ground picture. Retail draws 215 - 481 calls for a side face; ours takes a coarser selection of the ground tiles
(`kCubeSplit`) with the 100 m textures alone beyond the nearest tiles. The faces wait while tiles are missing. The menu has
no ground renderer and shows a 32 x 32 x 6 cube computed on the CPU: the sky formula over flat ground of assumed albedo.

Vita3K samples a cube that was drawn as a render target as if it had one face. In its shader mode (`SHADERS.md` 11.4) the
target is a 2D strip of the faces and the pixel shaders look it up as such; without that mode reflections are wrong there.

## Water (`retail_water.h`)

The lake is retail's `ph_water_lake` / `vh_water_lake` with the constants of 0x00642150: two layers of one normal map
(scales .2 and -.12, scroll (0, -.12) and (-.01, .2567) per second), LOD bias -1, point mip selection, no anisotropy. All
traced views use the same shader, textures, constants and states.

**Vertex colour (0x007FBC10, 0x007FD280).** It sets how blue and bright deep water is. With the node's water colour and
its near ground colour packed to bytes:

| Vertex | rgb | alpha |
|---|---|---|
| Wet (more than 1 cm below the water) | (water + ground) x 64 / 255, cut off | 40 |
| Dry corner of a shore cell | water x 128 / 255 | 0 |

The rule gives 99.8 % of 2806 traced wet vertices and all 129 dry ones to the byte. The alpha is the opacity of the water
in the shader (`1 - exp(-depth x .1 x .69 x alpha)`). A CPU evaluation of the retail shaders with these inputs matches the
traced HDR picture to .01; with the water colour alone and a depth dependent alpha (the port before) the deep lake comes
out (+.11, +.31, +.37) too high. The third case of 0x007FBC10 (full colour, alpha 10) occurs at no lake vertex of the
camp. It is the pothole water (next paragraph).

**Meshes and kinds (0x007F9B50, 0x007FBC10).** A tile of the ground gets up to three meshes on the 24 x 24 lattice: lake
and sea (shader id 0x13), rivers (0x14) and puddles (0x16). A triangle is drawn when one of its corners is wet, and is
river water when the gulch makes more than 99 % of the water there. Rivers and puddles exist on tiles smaller than 160 m
(cells of 1, 2 and 4 m); farther out river water is part of the lake mesh. A puddle point lies `holes - 0.05` m above the
ground, `holes` cut to 1/64 (the same value drives physics, 0x005C6790), and is wet from 1 cm on: colour of the near ground,
alpha 10; a dry corner has half that colour and alpha 0. The port's ground gives the traced puddle vertices to 3 mm and
one colour step. `ph_water_puddle` fades out at 200 m and `ph_water_river` at 500 m; both have no foam. No trace holds a
river draw, so the river picture rests on the shader and the builder. In a 800 m square round the camp there are 38 puddle
patches (349 m2), no river; the nearest river with water is 707 m away, at (-51884, -30544).

**Cheap puddle (no scene copy).** The lake's cheap form covers what is behind it, which a puddle must not. Its cheap form
(`gxm_shader_build.cpp`, tier 3) blends over the ground: the same fog, Fresnel and distance fade, a fixed depth of 9 cm
that is longer along a flat line of sight, and the vertex alpha for the edge. No refraction. Rivers take the same form
with up to 40 cm: opaque, their shallow shores were dark slabs with straight edges. A river also needs the real depth,
or a sheet a few millimetres above the ground is as thick as in the middle (a grey patch with straight edges beside the
car at the river pose). When all water is cheap (`directbb` or `waterfar=1`), the worker that builds the tiles puts
`depth / 40 cm` into the vertex alpha (the constant 40/255 times that; `RetailWaterSurface`). It costs no extra look at
the ground: the depth is what the water level comes from.

**A sunk vehicle (2026-12-24).** The original has no under-water look: no shader, pass or fog of its own, and the camera
never goes below the surface (`RETAIL_CAMERA.md`, "Water"). It tips down after the sinking vehicle and sees it and the bed
through the ordinary water. The cheap lake is opaque, so the screen was bare water, grey by day and black at night. While
every wheel is deeper than VPP 581 (`RetailVehicleState::flooded`), the cheap lake takes a see-through form (water tier 2):
blended over the bed with Fresnel plus a fog along `16 / eye.y`, matched by eye to the Original picture of the same drive.
It costs nothing otherwise. Console cost not measured.

**Ripples** differ from the PC picture only by resolution. At 960 x 544 the normal map is read one mip level coarser than
in the 1800 x 1169 reference: the glints of a low sun are weaker (spawn view: HDR mean 7 % lower, specular term a third)
and the lines look more broken. The emulator's HDR picture matches the CPU evaluation at 960 x 544 with bias -1. Vita3K
ignores the sampler's LOD bias; without the shader variant of `SHADERS.md` the streaks are about twice as long there.

**Patches on the console (2026-12-27).** In all modes the console drew the ripples as blocks with hard edges, about 9 pixels wide and 1 to 4 high.
The original's texture coordinates are the world position times .2 and -.12: at the first camp, 51 km west and 30 km north of the middle of the
map, more than 10,000 repeats from zero. The console interpolates `uv / w` with too few digits for that. In the picture `east` (looking along
the x axis, focal length 456 pixels) the edges lie at multiples of 8.9 pixels in every row from 162 to 188, near and far alike, and .2 / 456 per
pixel makes 8.906 pixels exactly one step of 1/256. Vita3K computes with full floats and shows none of it. Both layers repeat after 25 m (5 and
3 times), so each tile now counts from the multiple of 25 m nearest to its middle, and the scroll is sent without its whole repeats
(`RetailWaterLocalUv`, `RetailWaterLocalScroll`). The ripples stay where they were; no program, draw or vertex is added and the pixels cost the
same. `wateruv 0` is the old way. Seen on the console on 2026-12-29 (lake, Quality): blocky patches with 0, none with 1. Only a river's own drift (a quarter repeat per second, added in the
program) still grows with the time played: 900 repeats after an hour. The hole in Original has another cause (below).

**Lake against the trace (spawn, south, east; 2026-12-23).** Sun, sky, scattering, `C_WATER1..3` and `gWater.Settings0..3`
of the port's draw equal the trace; the six faces of the port's cube agree with the PC's to a few percent. The HDR lake
without mist cards is 2 - 11 % below the PC's render target after its water draws (at 544 lines the normal map is read one
mip level coarser, see Ripples). The picture on the screen can differ by more, both ways: that comes after the lake draw.
Mist and bloom lie over the lake. Compare HDR pictures (`show 1 0.25`, `set mistoff=2`), not screen colours, when judging
the water.

**Exposure against the trace (spawn, east, south; 2026-12-23).** The measuring is right: the port's steps applied to the PC's own HDR
picture give .171, .200 and .243 (trace .173, .200, .247), and `SCREENLUM`, the limits, the old weight, the log clamp and the luminance
weights equal the trace. The differences come from the picture. With the PC's marking pixels and car region put into the
port's HDR picture, spawn gives .170 (PC .170), east .198 (PC .199) and south .242 (PC .243), all on a crop as wide as the PC picture. East in
Vita3K is higher because the white marking is missing there (the console draws it). In spawn the port is brighter under and
behind the car (geometric mean 1.55 times; the car body 1.06), which lowers the exposure by 5 %. The values .204 / .258 /
.268 noted earlier were wrong: screenshots of the Vita3K window carry the display's colour profile and have to be converted
to sRGB before numbers are read from them, above all from `show 2`, whose green and blue channels are not the exposure.

**Performance preset.** `cubedetail=0` leaves the cube without ground: the lake then reflects the bright horizon sky and is
flat and tan. `cubeevery=0` draws the faces only once, so ground in the cube costs no GPU time per frame; with
`cubedetail=100` the lake is dark and rippled again. `waterlod=2` looks the same as the full mesh. `waterfar=1` (one normal
fetch, cube, scattering; about 120 instead of 220 - 250 pixel instructions, no scene copy) looks the same in the camp
views but has no foam, soft shore or refraction. With `directbb=1` there is no scene copy, so the water always takes this
cheap shader.

**Foam at the shores of the cheap lake (`lakefoam`, 2026-12-29; on in Performance and Quality; console, standing, Quality at 75 %: chip +0.9 ms along the first camp's shore, +1.2 at the pond of CR3, +2.8 at the camp's lake from above, processor 0).** The original's foam ("Ecume") needs the
depth of the water along the line of sight, which it reads from the depth of the picture; the opaque lake has none. With `lakefoam 1` the
vertices of the lake carry the depth of the water in their alpha (`RetailLakeDepths`: -2 to 5.6 m, below zero where the ground is above the
water, so that the shore lies between a dry and a wet corner), and the shader divides it by the slope of the line of sight. From there on it is
the original's formula: all foam below half a metre, none from 5.5 m on. In the first half metre the original fades into the ground behind;
here the water stays opaque, with foam up to its edge (fading into the ground's colour left a flat stripe without the ground's texture). Only tiles with shallow water take
the program with foam (key bit 27: 18 or 16 instructions more than 120 or 136, and one texture read); values above 1 limit it to so many metres.
Rivers, the lid and the bed (`LakeCells`) are as before. Against Original: the edge is hard, and where the bed falls away steeply from the eye the foam is wider, because the shader takes the bed for level.

**Sun glints in the cheap form (2026-12-24).** The cheap lake, river and puddle shaders have the original's specular
term (`Settings3`: stretch of the normal, intensity) from one normal layer, without the shadow and with `t^4`,
`t = saturate(35 d - 34)`, in place of `pow(d, 140)`; in a puddle a glint also raises the cover. Without it rivers and
puddles were flat and dark beside Original. Console cost not measured (`runs/console/perf_h4/cfg/waterglint.txt`).

**`waterlod 2` and rivers.** It used 8 x 8 tiles from level 2 up, which put a river of a few metres under the ground in
Performance. It now coarsens far away only (12 x 12, split near the camera): river pose 98 -> 252 triangles (full
mesh 1,476), lake at spawn 862 -> 2,156 (37,362).

**Splash drops.** Their hard edges and dark parts are the original's: `ph_screenwater` steps the mask and shows the
picture up to 240 pixels aside, and the same drops look the same in Original.

**Lake hole on the console (open).** A block with edges on 32 pixel boundaries (GPU tiles) shows the ground instead of water
with the Original preset, also with the 32 MiB parameter buffer, so a partial render does not explain it. At water depth 0 the
full shader outputs exactly the scene copy behind the water, and the port reads that depth from the live depth surface, which
the water also writes (the PC reads a pre-pass depth without water). To separate the causes on the console: `waterfar=1` (cheap
water: no scene split, no copy, no depth read), `waterdbg=2` (`sZBuffer` reads a far value), `waterdbg=1` (water without depth
test and write). Not run on the console yet.

**Car in water.** The original draws the whole car before the water (scene copy and depth test hold it), while the depth
the water reads for its fog, foam and soft edge comes from the pre-pass, which holds the body and the driver but no wheels
or suspension arms. The port's water reads the depth buffer, so for a car in water these parts are drawn twice: without
depth write before the water, for the refraction, and again after it.

## Picture chain (`gxm_postfx.h`)

The scene is linear HDR (F16x4, 960 x 544). After the last 3D draw:

1. 128 x 128 copy, log luminance (.3 / .59 / .11), averaged down to one value.
2. Exposure = clamp(SCREENLUM / (1.5 exp(average)), lowest, highest), moved in log space, old weight .94^(30 dt).
3. Bloom input 128 x 128, 11 tap blur, two diagonal star passes. The scene is shrunk to 128 x 128 by taking single
   pixels, as in the original, and the log luminance is taken from those. An average made the exposure 10 - 19 % too low and the
   bloom a third of retail's. The exposure covers the whole picture, so a 16:9 screen gives about 3 % less than the 1.54:1 PC trace.
4. x = colour x exposure, v = x + x^2 + x^3 + x^4, out = v / (1 + v); blue shift at night, menu tint, vignette texture.
5. Radial blur while driving.

`Config::show` / pose file command `show <0..4> <scale>` displays scene, exposure, bloom or the shadow atlas (scale 50 or
so, slice 0 on top).

### Mist in Performance (2026-12-24; on since 2026-12-25)

Console, GPU median: up to 0.9 ms by day in the first camp, nothing measurable at dusk or in CR2
(`runs/console/d25/sheets/mist.png`). Both switches below are in the Performance table; Quality draws the archive's mist.

- `mistfull 1`: all cards of the mist sets (Performance draws one per set, `mistoff 1`), without the alpha-test discard and
  without the shadow lookup. A set is 3 or 4 cards; the two in view at the first camp cover about 0.25 million pixels.
- `mistgain N`: opacity of the upright mist cards in percent (0 = 100; 130 suggested, estimated between the renders at 100 and 200: the horizon east of the camp
  then about meets the PC, south stays darker). The card program takes no material
  opacity, only the texture's alpha times `gGouraudDefault.w`, so the value goes there, and with `mistfull` the fade at the
  draw distance does too (written to the material it has no effect).
- The PC's orange glow at dusk does not come from the scattering constants: taking green and blue from the sunward lobe
  (`C_BETA_DASH_2`, green to about 60 % and blue to 30 %) moved the strip above the horizon by 1 level of 255 and the
  open sky beside it by up to 11 in blue, far from the PC.

### The hard line on the ground into a low sun (2026-12-25)

At the end of CR2 (race weather, sun low ahead) dark ground meets bright hazy ground along a sharp line. It is the
silhouette of a small crest, not a seam: along the view ray from the finish camera the terrain rises to 699.8 at 12 m and
drops behind it, so about 15 m of ground are hidden and what shows above the crest already stands deep in the haze. The
crest projects to row 222; the line is at 218 - 227. The same line, in the same shape, is there with the translated ground
programs (`fastshade=0`), with full ground detail (`groundlod=0 groundsplit=100 groundfade=100 farview=0`) and with
Original. It is gone with `hazescale=0` and with the camera 3 m higher, which looks behind the crest. No fix in the ground
programs exists. `hazescale=50` makes the day sky bluer than the PC's and leaves a step, and near-ground haze would take
the dark foreground with it, so neither was built. The glow below softens the line but does not remove it: added light
cannot take out a step (luminance above and below, of 255: 94/19 without, 106/35 at `hglow 60`, 117/50 at 120).

### Horizon glow (2026-12-25; on in Performance and Quality since 2026-12-26)

Both presets set the chosen look (`kLook` in `tunable.h`, one switch `kLowSunLook`): `hglow 120`, C's values below but `hglowsun 180`,
`hglowevery 3`, `hglowauto 1`, `partarea 240` in Performance (the smoke of races and camps covers more: was 90; Quality
keeps no limit) and `headdusk 0` (the lamps light nothing while the sun is up; 25 until 27 December). Original has none of it. On the console,
races with it (`hglowevery 3`, safety net off) had 0 to 1 % fewer pictures on time and a GPU median .3 to .9 ms higher.

`hglow N` (strength in percent, 0 = off) adds the light of the bright sky round the horizon to the pictures of
`directbb=1` (Performance and Quality): a bloom that also spills down over the far ground and over the edges of what
stands against the sky.

- Source: the picture before, from the display buffer, **only above the horizon**, so painted road lines, lit markings and
  signs on the ground are none. 16 taps into 128 x 72; what the glow itself added there is taken out first (inverse of the
  screen blend), then what is brighter than `hglowlevel` percent of white (55, by luminance) is kept. What a 2D shape of
  that picture covered (HUD, markers, messages; 32 x 18 cells, noted per shape) is no source either.
- Blur: 3 x 3 gauss into 32 x 18, then both widths into 128 x 72. The blur divides by the share of source texels, which
  carries the sky's colour over the edge of the ground and fills the holes of the HUD; it never gets brighter than its
  sources.
- Reach (`horizon_glow.h`, follows pitch and roll): above the horizon `hglowband` (22, percent of the screen's height;
  taller with a low sun), below it `hglowspill` (12), full in the inner half of each.
- On and under the horizon (from 30 pixels above it) the spill adds at most `hglowspillmost` (30, percent) to the
  brightest channel, along a soft limit (`glow::SpillLimit`), and with a low sun in one golden hue. Cutting each channel at
  the sky's limit instead turned the ground at the end of CR2 olive in the middle with a red rim, and lit what stands
  across the horizon. The sky above keeps its colour and its limit of .6.
- With the sun high, `hglowday` (percent of the strength) and `hglowsky` (percent of that above the horizon) keep the day
  from getting brighter; with a low sun both count in full.
- `hglownear N` (metres, 0 = everywhere): the spill on the ground begins N metres from the camera. Without it the spill went
  by the distance below the horizon on the screen alone, so a crest 30 to 60 m ahead got as much as far ground and the rider
  turned tan (start of CR68, 08:42). Only the spill is held back: with the sun at the edge of a hill (`dusk_west`) the
  flag, the lorries and the crane have the golden haze on the PC too. For the sun in open sky see `hglowthings` below. The compose pass writes into alpha how much of a
  pixel is spill; the glow is then added in two draws in the world's own scene, all the rest everywhere and the spill
  depth-tested at N metres (together exactly the one draw for what is farther). Nothing is read back. With a smaller world
  (`autores`) the world's depth is stored and written back by the enlarging quad (checked at `resstep=75`). Water in the view
  changes nothing. Drops on the lens (splash effect) start the display scene anew without the world's depth (from the code,
  not looked at in a picture): for those frames the spill reaches near things again, as in the CR68 picture without the limit.
- Screened over the picture after the grade and before the HUD, only in the rows of its reach, at most .6 in the sky.
- None at night (fades with the sun's height, 0 below the horizon), behind menus, on loading pictures, and in the first
  picture after a jump of the camera (15 m or 25 degrees).
- The exposure meter takes the glow out of the pixels it reads, so it does not drive the exposure. Vita3K shows the CPU no
  picture, so this part has only its host test.
- Its five targets and the pixel programs are made in the first picture after the glow is switched on (`MakeGlowAhead`; the log says
  "glow made ahead"), so while the game loads. Until 2026-12-29 the first picture that showed the glow made them: twice at the same spot of
  race 57 (console, wave e9, frames 513 and 506) the submit thread stood for 178 and 156 ms.
- Costs three small scenes and the adds over 28 to 46 % of the screen's rows (28 to 37 in most views, 41 at
  `dusk_west`, 46 at the end of CR2). Programs: `fuelgx_hdr_15` - `_22` (pixel halves), so the release's shader packs have
  to be made again. The pre-build makes all of them whatever the settings (`postfx::CreatePrograms`, called by
  `PrebuildShaders`), and their names go into `shadervariants.pack`. A normal start with the compiler builds each at its
  first use.

#### Cost on the console, and the cheaper switches (2026-12-26; not measured yet)

C as of commit 3e553b7, Performance, no vsync, full size, GPU / CPU median ms: camp by day 33.2 / 20.2 off, 37.5 / 22.1
with it; `dusk_west` 34.8 / 22.1 and 39.6 / 24.1; end of CR2 24.5 / 17.9 and 28.7 / 19.6. The bright pass alone is about
4 to 4.4 ms by notification time (scene times overlap), the add about 1, the wide blur .3; the spill's near limit and the
rows below the horizon together are 1.3 to 1.6 of it. In heavy races with automatic resolution the share of pictures
within 33.3 ms fell far (CR58 78 to 28 %), the CPU median rising 3 to 5 ms. What the main thread spends it on has not been
found: its other parts (simulation, racers, movement) are slower by about the same factor.

Switches, each off or neutral at its default unless said:

| switch | what it does |
|---|---|
| `hglowhigh` (52) | none with the sun higher than this (percent of the direction's y), faded over the .07 before: no passes by day. 0: no limit |
| `hglowadd` (1) | one texture read above where spill may lie, two cheap draws below it. 0: the two draws over the whole band |
| `hglowsrcrows` (1) | the bright pass only over the rows above the horizon; the same result |
| `hglowevery` (1) | 2: bright and blur in one picture, compose in the next; 3: one small scene per picture. In between the last result is moved with the view |
| `hglowtaps` (16) | 4: a quarter of the reads of the picture |
| `hglowsrc` (0) | to tell costs apart: 1 reads the picture two back (no waiting on the last one), 2 reads none (no glow) |
| `hgloworder` (0) | 1: the small scenes run behind the display scene, from the picture just drawn |
| `hglowauto` (1) | the safety net below. Set 0 for measurements |
| `hglowleast` (0; 10 in Performance and Quality) | tenths of a level of 255: where the glow would add less than this everywhere, its passes are left out ("Not where it adds nothing"). 0: always drawn |
| `hglowrows` (1) | the compose pass only over the rows that are laid over the picture, the rest of its target black; the same result |

**Not where it adds nothing** (`hglowleast 10`, `glow::Worth`, 2026-12-29). Away from a low sun the glow has a strength of about .09 instead of 2.2, and the sky
there is mostly too dark to be a source: its passes cost the same and nothing is seen of them. One column of the sky is asked per picture (three heights, five columns
over the width of the view, `glow::SkySources`) with the original's own sky colour, tone curve included. If the strength times the brightest of them is under one level of 255, the glow
is not drawn; it comes back from 1.5 levels on, or with a strength of .2, where bright things before the sky count too. What is eased goes on
meanwhile, and the first picture after it makes all its small scenes anew, so no old glow is shown. After a cut, a jump or a restart it is drawn until the
whole sky was asked. Pictures without passes do not count for the safety net. Vita3K, Performance, the first 2,400 pictures of a race, net off:

| race | glow drawn before | now | changes |
|---|---|---|---|
| CR20 | 100 % | 59 % | 4 |
| CR3 | 100 % | 59 % | 8 |
| CR57 (sun too high for it in many places) | 43 % | 31 % | 11 |
| CR9 (pale sky) | 100 % | 94 % | 2 |

At 26 places of these races in Performance and 17 in Quality up to 0.3 % more of the pixels differ than between two runs with the same setting, nearly all by one level, 3 at most.
With `hglowrows` 0 and 1 no more differ than between two runs.
No pulse in CR3, sixteen pictures in a row round the moment it leaves and round the one it comes back: the sky changes from picture to picture as much as in the same stretch
driven with `hglowleast 0`, by a third of a level in the middle.
The log line `GLOW <what>` has the shares: drawn, left out, taken out by the net (of the pictures in which the sun allows a glow).

**Safety net** (`glow::Relief`, host test). The glow leaves over 1 s when more than a tenth of the pictures (running mean
over about 3 s) were late and a smaller picture cannot help: sizes fixed, already at 75 %, or the GPU under 33 ms (the CPU
is the limit). No passes then. Late: the display callback showed the picture more than `pace` blanks after the one before
(`fuelgx_device_late_pictures`), and the GPU or the CPU needed at least 32 ms for one of the last four (the CPU without its wait for
the display, `picture_time.h`; until 29 December the wait was counted too with `submitahead`. Fourteen races of the console replayed: the glow leaves and returns as often as before); without that it is a
hitch the glow did not cause. (Without vsync: longer than 35 ms. The first form used that time always. On the console the time between two
pictures swings by 5 ms and more while all are shown on time, so the glow left 5 s after the start of every race and never came
back, in CR2 with 99.6 % on time too.) The log says `glow leaves` and `glow back`. It comes back over 2 s when at most 2 % of the pictures of 6 s were late. If
it has to leave again within 30 s, that time doubles, up to 48 s. A race start or another place, a jump of the camera and a
gap of over 400 ms (a load) start the net over: the glow is in and nothing is judged for 5 s. Scripted runs keep the glow
unless they set `hglowauto`. `hglowautotest N` (emulator only) feeds the rule N late pictures instead of the real times, to
film the fade.

The rule fed with the console's times of `744b989` (C with `hglowevery 3`, 1200 pictures a race; computed on the Mac, the
rule itself has not run on the console):

| race | late pictures | glow in | left |
|---|---|---|---|
| CR2, CR68 | 1.5 to 3 % | all the time | never |
| CR3 | 5 % | all the time | never (without the 32 ms condition once, at the hitches of picture 570) |
| CR20 (bridge from picture 600: 20 %) | 13 % | until picture 635, then out | once |
| CR57 | 8 to 10 % | 76 % of the time | twice (one of them near the end), back once |

**Checked (Vita3K, 2026-12-26).** Off: 79/79 and 0 shader misses in all three presets; the reference views of
Performance and Quality differ from the state before by at most .4 levels of 255 on average, those of Original by
at most 1.3 (waving flags, fire, a road stripe; the glow runs no code there). On, new defaults: 79/79 and 0 misses in
Performance and Quality; `dusk_west`, the end of CR2 and CR68 match the chosen C. A drive with the safety net fed late
pictures (`hglowautotest 60`) fades out and back in without a step. Not checked: the film with `hgloworder 1`.

**Exposure.** The meter took the glow out of HUD pixels too, which lie over it: dark parts of dials and boxes counted as
black and raised the exposure (console, end of CR2: +10 %). It now leaves the cells with 2D shapes as they are, and takes
the spill out only where a pixel can have got it (`hglowmeter`, 1). Vita3K shows the CPU no picture: checked by host test
and a simulation over screenshots only.

#### Thick air round a low sun (`hglowhdr`, `hglowsun`, both 0 = off)

The picture is cut at white, so the HDR sun cannot be read back: inverting the tone curve gives one and the same value for
the sun and for a white sign. The extra weight is given by place instead, only with the sun low (full up to a height of
.25 of the direction to it, none from .45) and in front of the camera. Both need `hglow`.

- `hglowhdr` (tenths; 50 = six times): what is near white, above the horizon and near the sun weighs more, tinted golden.
- `hglowsun` (percent, up to 1000): a golden veil, as bright as the sky at the sun, so a hill in front of the sun takes it
  away.
- `hglowveilsize` (75, radius in percent of the screen's height), `hglowveilflat` (0 = falls off steeply from the sun,
  100 = evenly), `hglowveilmost` (percent, 0 = none; the most the veil may be: an open sun makes several times the air of
  one behind a hill).
- The reach above the horizon grows, the wide blur widens, and the bloom is tinted towards golden. No further pass.

**Stronger light through the hill at `dusk_west` (C, chosen on 2026-12-25).** The PC's golden light lies
over the dark hill right of the FUEL flag and in a lit smoke column. Against the candidate below:

- veil (A): `hglowsun 360, hglowveilsize 110, hglowveilflat 30, hglowveilmost 60, hglowspillmost 22`. Same blended rows
  and passes; one `lerp` and one `min` in the 128 x 72 compose.
- smoke (B): `partarea 240` instead of 160. It brings back most of the column (partly lit by the glow itself) and does not
  light the hill. Particle pixels covered at `dusk_west`: 135 k at 160, 239 k at 240, 413 k at 400, 915 k without limits.
  The smoke's shader is the original's and has no light from behind; a warmer tint of the smoke against the low sun made
  no difference that could be told from the frame-to-frame noise, so there is none.
- both (C): A with `partarea 240`, plus `hglownear 30` and `hglowveilground 20` (the veil below the horizon, percent of
  that above it; 100 = as above).

Mean R G B (Vita3K; a repeated render differs by up to about 8 levels, the smoke moves):

| picture | round the sun | hill right of the flag | camp |
|---|---|---|---|
| candidate without `hglownear` | 228 191 97 | 68 50 24 | 93 65 34 |
| A | 226 199 106 | 90 63 27 | 103 72 38 |
| B | 233 195 98 | 70 51 25 | 95 68 36 |
| C | 231 195 99 | 83 59 26 (92 64 27 in a second render) | 87 61 32 |
| PC | 239 211 97 | 96 66 30 | 82 49 25 |

The veil has no depth of its own: it lights the camp's lorries as well as the hill behind them. C's wider veil also lay on
the near ground (CR2: up to 18 levels brighter than the candidate); `hglowveilground 20` takes that back to 2 levels and
leaves the hill, which is above the horizon. C with it: round the sun 231 195 98, hill 88 62 27, camp 90 63 33, the FUEL flag
in front of the sun has its haze as in the candidate. Without `hglowveilmost` the sky at the end of CR2 turned yellow-olive.

At the end of CR2 `hglownear 30` alone makes the ground just under the horizon at most 4 levels darker than without it.

Checked with C (Vita3K): 79/79 `fuel_ingame` checks and 0 shader misses in Performance and Quality; CR41, CR46, CR68, the
end of CR2, `dusk_spawn`, the race start, `south` and a lake under a low sun show no harm; with everything off the reference
views of the three presets are as before.

**Near things before an open sun (`hglowthings` 60, since 2026-12-27; 0 = as before).** At Sand Dunes at 21:00 the glow lay over the
flags, the crane and the lorries; the PC shows them dark. At the first camp the sun stands on the edge of a hill, and there the PC's flag
is golden (its cloth 136/98/43, with the glow 141/81/40, without 57/42/31). So nothing nearer than `hglowthings` metres gets any of
the glow, times how open the sun is: `glow::SunBehindGround` asks the map's ground at 24 places towards the sun which part of its
height is covered (first camp .92, Sand Dunes 0), `glow::OpenSun` makes 1 to 0 of it between .4 and .8, evened out over about .7 s. The
limit moves with it, so nothing jumps. The draws are those of `hglownear` with another depth: no new program, no further draw. Mean brightness (Vita3K, Quality,
console's exposure, `headdusk 0`):

| Sand Dunes 21:00 | PC | `hglowthings` 0 | 60 | `hglow 0` | `directbb 0` |
|---|---|---|---|---|---|
| lorry behind the fire | 37 | 89 | 35 | 31 | 26 |
| crane | 75 | 90 | 56 | 45 | 62 |
| large lorry | 20 | 44 | 28 | 28 | 25 |
| flag | 25 | 81 | 26 | 24 | 24 |
| ground | 79 | 95 | 89 | 89 | 103 |
| sky, upper edge | 109 | 166 | 165 | 127 | 127 |

First camp at 21:00: flag 98 before, 97 now, hill 51 and 54. The upper sky at Sand Dunes was still much
brighter than the PC's; the next paragraph takes care of it.

**The sky round an open sun (`hglowopen` 10, since 2026-12-27; 100 = as before).** Percent of the whole glow, veil included, that is left
with the sun in open sky (`glow::OpenSun`, the same slow change). Vita3K, Quality, exposure .0563, Sand Dunes at 21:00, red/green/blue:

| Place in the sky | PC | 50 | 25 | 10 | 0 |
|---|---|---|---|---|---|
| beside the sun, left | 228/209/71 | 243/219/87 | 240/220/86 | 235/209/81 | 228/209/80 |
| beside the sun, right | 235/196/62 | 240/196/75 | 239/198/77 | 227/181/68 | 222/180/68 |
| middle | 229/179/56 | 249/212/72 | 245/203/67 | 237/192/62 | 239/196/61 |
| upper edge, middle | 146/105/36 | 197/145/49 | 186/136/46 | 173/125/44 | 167/122/42 |
| mean error of seven places | | 18.6 | 16.0 | 11.6 | 11.0 |

At 100 the error was 25.7, the Original chain has 10.2. 10 and not 0, because 0 gains little above and takes more from the sky beside the
sun. What is left at the upper edge is not the glow: the Original chain has it too. The first camp, whose sun is behind a hill, keeps
its glow.

**The bloom of the original by day (`hglowbloom` 45, since 2026-12-28; 0 = as before).** In the races the PC has a golden sky and golden haze
over the edge of the ground. It is the bloom of the original: with `bloom 0` its picture of CR1 looks like Performance. The bloom
begins at 231 of 255 on the screen, for each channel by itself (`glow::OriginalBloom`: 4 x 3.0 x .3, threshold 5, scale .2), so how much
there is of it depends on the sky and the exposure: red and green, no blue, in CR1; next to none at Sand Dunes at 21:00.
`hglowopen` alone took most of it away in both. So the sky's colour in three directions of the view (`RetailScatter`, 1/8 above
the horizon), times the exposure of the original, gives the bloom that the original would have there, and `glow::BloomShare` how much of the
full glow it is worth. That much of the glow stays with the sun in open sky, the near things get it, its colour goes towards that
bloom's, and on and under the horizon it may add up to `hglowbloom` percent. All of it is evened out over about .7 s. Two more things go with
it: from a hilltop the band begins at the skyline, not at the level horizon (`glow::Skyline`: 24 heights of the map in one of three
directions a picture), and a cell of the screen counts as covered by the HUD only from an eighth of its area on (`glow::Cover`): the thin
lines of the compass had taken the sky of every race out of the glow's source.

Vita3K, Performance, the console's settled exposure, mean change of the upper three eighths of the picture (red/green/blue):

| CR1 flight | CR1 grid | CR1 150 m on | CR2 grid | CR2 450 m on | Sand Dunes 21:00 | first camp 21:00 |
|---|---|---|---|---|---|---|
| +13/+11/0 | +3/+2/0 | +2/+3/-3 | +1/0/0 | 0 | +10/+6/+2 | +3/+2/-2 |

Quality is within 2 levels of that in CR1 150 m on and at Sand Dunes. In CR2 450 m on no sky is bright enough to be a source. The cost: no new program, pass or target. The processor makes three scatter
values and 24 heights a picture (not to be seen among 5 to 9 ms in Vita3K). On the GPU the same draws reach more pixels, because near
things get the glow too; the whole glow cost .3 to .9 ms on the console, and this can only be a part of that. Not measured there yet.

**The bloom round a high sun (`hglowdaybloom` 100, since 2026-12-28; percent of the original's, 0 = as before).** At CR13 (10:41) the PC has warm yellow-green
light in the trees below the sun; Quality and Performance had dark blue-green trees. One switch at a time, at the same place (Vita3K, mean R/G/B of 255):

| | trees below the sun | trees on the left | sky near the sun |
|---|---|---|---|
| Original | 118/131/116 | 85/90/74 | 229/230/225 |
| Original, `bloom 0` | 71/89/98 | 48/57/58 | 219/221/217 |
| Original, `treecard 30` (flat trees from 30 m) | 124/137/121 | 71/75/62 | 229/230/225 |
| Original, `hazereach 3`, `fastshade 63`, `radialblur 0`, one at a time | 118/131/116 | 84-85/89-90/74 | 229/230/225 |
| Quality at the exposure of Original (.146) | 77/95/102 | 38/47/48 | 220/221/221 |
| Quality, `directbb 0, bloom 2` | 123/137/120 | 73/78/63 | 229/230/225 |
| **Quality, `hglowdaybloom 100`** | 116/125/114 | 49/56/51 | 238/238/230 |

So it is the bloom: not the trees' shader, the haze on them, the tone curve or the exposure. The glow stands in for it, but it ended at a sun
height of `hglowhigh`, and in the shape made for a low sun it gave 2 levels. The original's bloom (`show 3`) is a lobe round the sun. `glow::FitSunLobe`
takes it from the original's own formulas: `RetailScatter` and `OriginalBloom` at 15 places of the sky in view give its radius, and what the bright pass makes
of the same sky (tone curve, vignette, eighth power) gives the gain of each channel. The 1.4 is the original's too (the blur once, two star passes at .2).
Two numbers are not from the original: the second blur reaches 14 of 128 texels sideways where the star passes reach 39 (nine taps show steps beyond that), and
a gain ends at 6. No new program, pass or target: constants of the three small scenes.

It counts by day only (`glow::LowSun`, all of it from a sun height of .45 on), so dusk and CR1 stay as they were. Where the original has next to no bloom in view, or the sun is
behind the camera, no pass runs. After 16 s of a race, trees on the left in CR56: 99/102/91 before, 108/107/91 now, Original 112/103/79. CR24 straight into the sun: within 3 levels of Original.
Later the same day two things were put right. The source was taken from the finished picture, darkened by its vignette; the original takes its bloom before that and darkens the result.
At CR56 (16 s into the race) the sun stands at the dark left edge, so the trees there got nothing: 1/1 (R/G) of light where Original has 82/58. Now the bright pass undoes the vignette
(`exposure::UndoVignette`) and the result is darkened by it: 57 to 60/29 to 31, and the trees are golden. And the blurs reach 30 of 128 texels sideways, not 14, with as many samples: three one after
the other, each about twice as wide as the one before, show no steps. Upright they stay closer (11), or the car below the sky turns yellow (56/52/39 instead of Original's 39/38/31). That limit is set by
measurement, not taken from the original. CR13 now: trees below the sun 107/117/111, on the left 56/61/53, sky 237/237/229, car 39/38/33. The 116/125/114 in the table came partly from
a gain that was too high, because the darkened corners counted as weak sources. What is left: what stands to the side of the sun gets less than in the original.
On the console (2026-12-29, Performance) it costs 1.65 ms of GPU time in CR24, with 99.4 % of the pictures still on time, and 0.3 to 0.8 ms in CR56. New is that day views towards the sun have the glow at all, over the upper 51 to
67 % of the picture's rows; the whole glow cost .3 to .9 ms of GPU time in races with a low sun, over fewer rows.

**The open sky keeps its own light (`hglowdaysky` 100, since 2026-12-29, both presets; 0 = as before).** With the day glow the sky towards the sun was too bright: at the first camp (`east`, 10:22)
192 at the right edge where Original has 169. The original adds its bloom to the light, then come the tone curve and the vignette, so a white sky takes nothing, not even in the dark corners. Our glow is laid
over the finished picture, where the vignette has made room for it. `glow::SkyRoom` works out from the original's formulas how much of the glow the sky in view has room for: mostly nothing by day, all with a low sun.
The sky writes no depth, so a draw at the far end of the depth range meets it alone and one behind that everything else. What stands before the sky gets the whole glow, and where the
vignette leaves v of a picture c it becomes c + g (v - c): hills white with haze stay as they are, too.

**It must not jump (`hglowskymark` 1, since 2026-12-29; 0 = as before).** The bright pass takes the glow out of the picture before. At first it took the whole of it out everywhere, though the sky had got only a share: the
stronger the glow, the darker the sky looked to the pass and the weaker the next glow, then the other way round. With the sun at the edge of the picture (CR57, step 4600 of the scripted drive) a standing picture swung by
88 of 255 (Performance and Quality; Original has no glow), and on the drive the light changed every three pictures. The first camp by day (`east`) swung by 57 and `west` at 18:00 by 99. Taking out only the share everywhere is no way either, as mist would then light itself. So the draws of the glow write into the alpha of the picture, which nothing else reads there, where the sky's
share was laid (1) and where all of it (0), and the bright pass takes out what is there. In standing pictures of CR57 at most 8 are left, and that is the slow start of the glow (.7 s); at the camp 2. The look is the same: means of six pictures of `east`, CR13 and `west` at
18:00 differ by 5 of 255 at most, and by 4 on the sky. The values "now" of the trees in the table below are such means; at first single pictures stood there. `tests/horizon_glow_test.cpp` has the swing in small.
With 0 the darker sky is put into the gains (`glow::LessGlow`), with half of the bloom as a measured number; with 1 nothing of that is needed.

**No green light (`hglowgreen` 90, since 2026-12-29, both presets; 0 = as before).** At the first camp to the west at 18:30 the left side had a green cast. The gains of `FitSunLobe` are fitted to the sky of the original's formulas, which is yellow there
(255/248/195). The sky in the picture has clouds and haze and is whiter and greener, and the eighth power of the bright pass makes a green light of that. `glow::NoGreener` holds what a white sky gives to at most .9 as much green as red, as bright as before.
Where the original's own bloom ahead is itself about as green as red (from .9 on, all of it at 1; for example CR13 at 10:41, .30/.33/.05) there is no limit. Light added at the foot of the flag: before 38/43/19, now 41/42/20, Original 18/19/11. The hills
melt into the sky as before (within 1 level).

That takes the hue, not the amount: about twice as much light lies on the ground there as in the original, so it still looks olive. `hglowdaymost` (15 in Performance and Quality since the evening of 2026-12-29, chosen from pictures; 0 is off; percent) is the most that the day glow adds to the ground, where `hglowbloom` 45 counts else. With 15 the foot gets
23/24/11, and the golden ground under the sun 13/11/5 instead of 14/13/6.

**It no longer jumps between two states there** (`hglowundo` 1, since 2026-12-29). In a standing picture at that place (`stilltime 1`) the glow had two results and could change between them with nothing else changed. In the dark
corners `kHdrGlowCorner` allows for the vignette, but the bright pass took the glow out as if there were none; hazy hills then counted as too dark, and the next glow was weaker. Now `kHdrGlowBright` and `kHdrGlowBright4` take it out
as it was laid on: picture = glow + before x (1 - glow / v), with v what the vignette leaves. No program and no texture read more; two programs changed. Vita3K, Quality, first camp at 18:30, with `hglowdaymost` 15:

| | before | now |
|---|---|---|
| added at the foot of the flag, standing picture | 23/24/11 or 21/22/12 | 25/26/11, five pictures the same |
| step in brightness at the hazy ridge (9.1 without glow) | 4.3 or 5.8 | 3.0 |
| camera back at the same angle, largest difference of a block of 16 x 16 pixels | 24.6 | 2.8 |

The hills melt into the sky a little more than before. Added in the dark left corner of the sky: 10/8/5 or 8/6/4 before, 15/11/6 now. The same in Performance. At 21:00 no block changes by a level. Turning by single degrees (21 pictures, 18:30 and 21:00) shows no step at 18:30; at 21:00 the light near the sun ripples by up to 3.7 levels a degree, as before. CR20, CR57 and Sand Dunes stay within a level, at CR3 (18:00) one flag gets 11 levels
brighter. Laying the glow on without the vignette had stopped it too, but the hills then stood out bright against the sky.

**Red things before a low sun stay red (`hglowhue` 100, since 2026-12-29; percent, both presets; 0 = as before).** At the first camp at 21:00 the left flag was olive-green on the console. The evening glow is orange there and stronger than
the most it may add (.6). `kHdrGlowCompose` cut each channel by itself: red and green both ended at .6, the orange turned yellow, and yellow light on a dark red flag is green. Now all three are cut by the brightest one, and the light keeps
its hue. It counts only where the glow reaches that limit. One changed program, no new one, no texture read more. Vita3K, Quality, at the console's exposure:

| | console before | Vita3K before | now | Original |
|---|---|---|---|---|
| first camp 21:00 (.124), left flag | 179/169/48 | 179/168/47 | 179/122/43 | 162/114/38 |
| Crater Lake 8:00 (.071), trees before the sun | | 186/178/76 | 186/146/70 | 197/139/72 |
| Sand Dunes 21:00 (.056), flag | 35/10/7 | 35/10/7 | 35/10/7 | 35/9/6 |
| Sand Dunes 21:00, sky left of the sun | 145/105/44 | 143/103/43 | 143/103/43 | 113/83/36 |

With the emulator's estimated exposure (.103 at Sand Dunes) the flag there is lime green, on the console it never was: look at glow only at the console's exposure (`tools/emulator_exposure.py`). A second limit, no more green than in the
original's own bloom, was tried and left out: it turned the golden sky at Sand Dunes pink (143/86/43).

**The ground before the sun as it is (`hglowground` 1, since 2026-12-29, both presets; 0 = as before).** At Crater Lake in the morning the glow was far too strong: flag 161/90/40 at 8:00, Original 58/31/27. `glow::SunBehindGround` asked the bare height map,
which knows no hollows or plateaus of places. The camp lies 22 m below the map there, so the camera counted as inside a hill, the sun was never open, and `hglowthings` and `hglowopen` did nothing. Now `glow::GroundBeforeSun` asks the real ground
(`SampleMarkerHeight`): two of the 24 places a picture, all of them after a jump of the camera. No shader changed; time on the console not measured. Vita3K, Quality, at the console's exposure (`tools/emulator_exposure.py`):

| | sun covered by ground, before / now | open sun, before / now | mean error to Original without glow / before / now |
|---|---|---|---|
| Crater Lake 7:00 | all / .2 | 0 / 1 | 5.9 / 14.8 / 6.6 |
| Crater Lake 7:30 | all / .2 | 0 / 1 | 6.0 / 21.0 / 10.7 |
| Crater Lake 8:00 | all / .4 | 0 / 1 | 7.3 / 18.1 / 9.2 |
| Mount Rainier 21:00 | all / all | 0 / 0 | 19.4 / 19.7 / 19.7 |
| first camp 7:30 | .60 / .60 | .49 / .49 | 3.4 / 15.7 / 15.7 |
| first camp 21:00 | .92 / .92 | 0 / 0 | 8.7 / 13.3 / 13.3 |
| Sand Dunes 21:00 | 0 / .1 | 1 / 1 | 6.5 / 7.4 / 7.4 |

At one place each of CR13, CR56 and CR24 and two of CR20 the glow has the same strength as before. Known difference: at the first camp at 7:30 a hill 3 km away covers half of the sun's height, the sun counts as half open, and the glow is still too strong.

Vita3K, exposure held fixed, mean of 255:

| | Original | before | now |
|---|---|---|---|
| `east`, Performance, sky left / middle / right | 187 / 224 / 169 | 190 / 235 / 192 | 185 / 227 / 170 |
| `east`, trees towards the sun, Performance | 184/193/182 | 179/186/174 | 178/182/174 |
| the same in Quality | | 157/166/156 | 156/163/156 |
| CR13, Quality, sky near the sun | 229/230/225 | 237/237/228 | 227/227/223 |
| CR13, Quality, trees below the sun | 118/131/116 | 107/118/111 | 109/118/112 |
| `west` at 18:00, Performance, sky on the left | 159/159/158 | 193/194/179 | 158/159/158 |

At 21:00 nothing changes. Between about 18:30 and 20:00 the sky gets a growing share. What is left: in `east` the ground and the water towards the sun are lighter than before and further from Original
(ground 143/145/113, before 136/137/110, Original 127/125/106; water 104, 95, 92). Two new small programs (`kHdrGlowSky`, `kHdrGlowCorner`) and one changed (`kHdrGlowCompose`); no pass or target more. The glow covers the
same pixels in two draws instead of one, and a picture drawn smaller keeps its depth when it is enlarged. Not measured on the console.

**Roads by day (`groundext`, `groundgloss`, 2026-12-28; both 1 in Quality, in Performance only `groundext` since 2026-12-29, Original has them anyway).** At CR13 the road was up to a quarter darker than in Original. With the inputs of both
programs drawn side by side, one differed: the extinction. `scatteringfinish()` multiplies it by the root of its own length, so near the camera it is up to 1.32, and the short ground shader handed it
over in a colour interpolator, which ends at 1. Only ground with a decal takes that way (roads, tarmac, trodden places), and only by day; at night a sixteenth was handed over already. `groundext 1` hands
over half. `groundgloss 1` adds the sun mirrored in the ground (`ground.phl`: specular x sun x (reflection . sun)^15), worked out per vertex with the map's own strength: tarmac has it, sand, snow, salt
and grass do not. Mean R/G/B far, in the middle and near the car, towards the sun at 10:41, at Original's exposure (Vita3K):

| | Original | both 0 | both 1 |
|---|---|---|---|
| CR13, tarmac | 173/171/144, 154/156/131, 163/163/137 | 149/148/123, 119/122/103, 119/121/101 | 167/166/139, 148/151/127, 165/165/138 |
| CR20, trodden earth | 125/122/104, 152/148/123, 152/147/125 | 121/119/101, 142/138/114, 145/140/118 | 128/125/106, 149/144/120, 152/147/124 |
| CR3, trodden earth | 172/168/142, 153/151/127, 151/149/125 | 160/157/132, 147/146/123, 147/145/123 | 173/169/143, 155/153/129, 155/152/129 |
| Mount Rainier (snow), salt, dunes, snow in the shade, CR56 (grass) | | as with both 1 | within 12 levels of Original, as before |

The gloss alone gives 19 levels near the car at CR13 and nothing at CR20 and CR3. `gloss::Shown` (ground_gloss.h) says for each picture how much of it a view can show and fades it to 0 before
the plain programs take over: with the sun behind the camera the road is the same (no pixel by more than 2 levels). The plain ones serve a third of all directions with the sun at 5 degrees, 23 % at 20, none from 45 on. In rain the
sky's mirror image is laid over the ground with its gloss, as in the original. There is no gloss with the four reads of `softshadow` without `softwide`, which leave no interpolator for it, and none with the headlights on.
120 new programs of .23 MiB, the same for both presets, and in the pack with both switches 0 too: `groundext` 1 pixel instruction more, `groundgloss` 2 to 6 on top (24 to 74 in all) and 15 to 38 for a
vertex. Performance had the same fault in its roads and takes `groundext` too since 2026-12-29: on the console three races show no cost ([CONSOLE_TESTING.md](CONSOLE_TESTING.md), "Several switches in one drive"). The cost of `groundgloss` is not measured.

**The painted lines of roads (2026-12-29).** They looked too grey in Performance until `groundext` went on there the same day; the paint, its texture, the wear and the fog are right. It is the cut extinction above, which darkens line and tarmac alike. Mean R/G/B, line and tarmac beside it, each mode at its own
settled exposure (Vita3K), weather of the place:

| | PC | Original | Quality | Performance before | Performance now (`groundext 1`) |
|---|---|---|---|---|---|
| CR38 near, line | 222/198/67 | 217/193/63 | 226/196/68 | 206/172/55 | 222/191/64 |
| tarmac | 130/132/107 | 141/144/118 | 127/131/108 | 104/108/89 | 119/123/101 |
| CR38 ahead, line | 241/228/113 | 232/216/109 | 235/211/100 | 215/187/86 | 231/205/96 |
| tarmac | 139/143/118 | 130/134/110 | 117/121/100 | 101/104/86 | 112/116/96 |
| CR30 near, line | 163/157/89 | 173/167/94 | 169/163/93 | 152/148/89 | 168/162/92 |
| tarmac | 68/86/99 | 65/79/89 | 66/79/89 | 59/71/83 | 65/78/88 |
| CR13, tarmac | 137/140/116 | 144/147/123 | 130/133/112 | 112/115/97 | 124/128/107 |

What still lacks at CR38 with `groundext 1` and in Quality is mostly exposure, no fault of the road: in the same picture the sky and the sand beside the road are darker than in Original too (linear, Quality 13 and 8 to 15 %,
Performance 19 and 18 to 22 %; the tarmac 20 and 27 %). At night `groundext` changes nothing: CR38 near, line 90/22/2 in Original, 90/23/2 in Quality, 83/21/2 in Performance. There is no PC picture of road lines at night. The markings of the camps
(`west` by day, at 22:00 and at 01:00) are within 8 of the PC in both modes.

**With weather** (Vita3K, Quality, settled exposure; mean difference from the Original chain over the upper part of the picture, of 255; the PC
has no pictures of these): Sand Dunes 21:00 with some clouds 14.8 before, 5.5 now; overcast 3.5 and 3.4, by day 4.2 and 4.6; rain at
Crater Lake 21:00 2.8 and 2.3, by day 1.9 and 1.9. "Before" is `smoketone 1, glowtone 1, suntone 1, hglowthings 0, hglowopen 100, farshade 0`.

**The exposure at the camps, checked on 2026-12-27.** An earlier note here gave .097 for the PC at Mount Rainier at 21:00. That rested on one patch of
ground; five patches give .097 to .119, about .113. The console's meter says .1265, 12 % more. The PC's pictures obey the same rule as the port's meter
(log mean against the wanted value, eight pictures), so nothing was changed in it. The smoke was too bright because it was
not in the shade (`smokeshade`). First camp: by day about .137 on the PC, .1325 on the console. Sand Dunes 21:00: .055 to .059 and .0565. Its
estimate, .0804, is 40 % higher because it is made from the light alone and does not know the picture; the picture is bright and
pushes the meter to its lower limit, in the original too. The estimate counts only before the first picture, behind menus and in Vita3K.
The smoke at the first camp by day has the colours of the Original chain (99/88/71, PC 115/99/78); the hill behind it is what is darker (88/84/64, PC 123/114/82).

**The veil halved (`hglowsun` 180, was 360; 2026-12-27).** C was chosen on pictures of Vita3K with its estimate of .0804. The console exposes the first
camp at 21:00 with .1117, and there the veil is not 1.4 but over twice as strong. Vita3K, Quality, at the console's exposure:

| First camp 21:00 | PC | 360 at .0804, as chosen | 360 | 180 | without glow |
|---|---|---|---|---|---|
| hill right of the smoke | 79/56/26 | 55/37/17 | 131/84/30 | 92/62/26 | 60/41/22 |
| flag before the sun | 159/118/54 | 154/84/43 | 181/149/66 | 182/134/63 | 80/60/46 |
| right flag | 81/49/32 | 52/35/23 | 114/74/36 | 88/58/32 | 56/39/30 |
| smoke | 221/171/74 | 188/131/57 | 240/186/85 | 237/177/80 | 221/158/73 |
| sky, left | 134/126/62 | 158/123/49 | 190/163/70 | 180/156/67 | 163/145/63 |

The rest in the sky is there without the glow too. Sand Dunes and Crater Lake do not change by more than 7 levels. The price: at Mount Rainier the wall left of
the smoke loses 25 levels (79 to 54, PC 129; most of that was the smoke's cycle, see `smokeshade` below). A lower cap (`hglowveilmost` 20) gives the same picture in both places.

**The cheaper set, if C costs too much on the console (the first candidate, called so in the tables):** `hglow 120, hglowhdr 50,
hglowsun 140, hglowday 70, hglowsky 20, hglowspill 12,
hglowspillmost 30`, `hglownear 30` (added for CR68), with `partarea 160` (Performance; Quality already draws all the
smoke) and `headdusk` (VEHICLE_EFFECTS.md, "Headlight beams").

Where it does not reach the PC (Vita3K, mean luminance of the strip at the horizon / of the whole picture, of 255):

| view | without | candidate | PC |
|---|---|---|---|
| `dusk_west` | 88 / 65 | 82 / 64 | 75 / 68 |
| `dusk_spawn` | 73 / 63 | 71 / 62 | 57 / 59 |
| `south` | 110 / 87 | 116 / 89 | 110 / 100 |
| `east` | 105 / 83 | 109 / 84 | 92 / 98 |

The PC's dense orange plume over the camp is not there, and the air is more yellow than the PC's. By day the soft edge is
faint, and the strip at the horizon is past the PC's (at `east` already without the glow) while the whole picture stays
under it. At the end of CR2 some spill still lies over what stands across the horizon (the car's roll bar; there is no
depth to tell it apart), and the silhouettes under the sun are soft in the golden air.

What Performance lacks against Original at `dusk_west` (mean change of the sky round the sun / of the camp, levels of 255):
the HDR bloom +15 +8 -1 / +13 +6 +1; the camp smoke, which `partdist 80, partquads 6, partarea 90` (then) thin, +20 +18 +5 /
+2 +2 +1 (with `partarea 160` alone about half of that); the mist cards under 4; the rest of Original's chain about
+7 0 +3 / +12 +12 +9.

Console lines to measure, glow and smoke apart: `hglow 120`; `hglow 120` + `hglowhdr 50` + `hglowsun 140`;
`partarea 160`; `hglownear 30` (the band is added twice, the second draw only beyond 30 m).

Measured lists take only the last `set` line before a view: put a variant in one line, the rest in `perf.cfg`.

Checked in Vita3K with everything off: the reference views of Original, Performance and Quality differ from those of the
first glow commit by at most .5 levels of 255 on average. With the candidate: 79/79 `fuel_ingame` checks and 0 shader
misses in Performance and Quality; no halo of the HUD boxes; 22:00 and 01:00 as without it but for the smoke; the same look
with `resstep=75`; the camp menu over the game and back leaves no smear; a picture every third step of a drive into the
dusk sun shows no jump of its own (largest change between two pictures 12.0 of 255 with, 11.9 without). Flicker at full
frame rate, jumps of the camera in play and roll were not watched (host test only).

## Mood against the PC (`tools/mood_measure.py`, 2026-12-27)

Six camps (first camp, Mount Rainier, Crater Lake, Sand Dunes, Grand Canyon, Salt Lake) by day, at 21:00 and at 22:00, PC
against port with the same camera. `tools/mood_measure.py -o OUTDIR` (about 3 minutes, slot 4) writes `table.md`, `table.csv`
and a sheet per picture; the regions are in `tools/mood_regions.txt`. PC pictures stay outside git (`runs/mood11/pc`,
`runs/pc-reference`).

**What to trust.** Two runs of the same build differ by at most 0.4 levels of 255 in the whole picture and 3 in the camp
fire; two PC pictures of the same view by 0.3 and 9. The emulator's Quality exposure is a model: against console pictures of
the same camps (build `58291e4`, 7 pictures) Vita3K is 15 levels too bright by day and 24 at 21:00 (ground in light +27 and
+37). At 22:00 it matched in the one picture there is (first camp, +1). Original computes its exposure from the picture and
is closer to the PC (whole picture +2 by day, +11 at 21:00, 0 at 22:00). Performance was not measured. The painted markings
at Sand Dunes facing west can be missing in Vita3K.

**Largest differences** (port minus PC, levels of 255):

1. **At 21:00 the camp lorries are lit where the PC has them in shade**: console +37 (3 camps), Original +63, Vita3K
   Quality +61 (6 camps). At Mount Rainier the ground too (console +29, warmth +41; the far shadow below).
2. **At 22:00 the camp fire and its smoke were weak** when this was measured (first camp: fire -79, smoke -24, lorries -24). Since the changes to smoke
   and glow they are near the PC; at the exposure expected then (first camp .0398, Mount Rainier .0345, Crater Lake .0231,
   Sand Dunes .0198; the console later gave .0382, .0250, .0201 and .0198), PC / port: first camp smoke 155/61/23 / 151/66/27, fire 139/67/36 / 152/75/42,
   lorries 100/60/31 / 85/52/27, ground 45/30/18 / 41/27/16; Mount Rainier smoke 152/70/37 / 163/87/55, lorries 83/49/24 / 90/62/35; Sand Dunes
   ground 58/31/14 / 46/24/10, sky at the left 55/18/4 / 80/27/6; Crater Lake ground 64/38/20 / 62/40/23.
3. **Smoke and fire are less orange by day and at 21:00**: warmth (red minus blue) console -18 / -24 by day, -16 / -10 at
   21:00; Original -4 by day.

## The exposure of `directbb=1` (`picture_exposure.h`)

Without the passes above, the CPU reads 64 pixels of a finished picture per frame, takes the tone curve, vignette and tint
out again and applies step 2. It came out too high, by two thirds at the first camp (2026-12-24). The cause was not the
mist that `mistoff 1` leaves out (5 % in Original):

- The compass, map and dials were left out. Under them are bright sky and the start markings.
- A channel at white counted as the least light that gives white. It now counts as t = 6 (`kClippedLight`).

Measured in Vita3K: the exposure of Original from `show 2`, the meter run offline on screenshots. Its own values for the
old meter are within 15 % of those logged on the console. Exposure over Original's:

| view | spawn | east | north | west | drive | night | CR1 | CR2 |
|---|---|---|---|---|---|---|---|---|
| before | 1.66 | 1.25 | 1.07 | 1.18 | 1.21 | 1.38 | 0.87 | 1.09 |
| now | 1.10 | 0.94 | 0.97 | 1.07 | 0.97 | 1.13 | 0.80 | 1.03 |

CR1 looked low here only because the offline meter counted the HUD too bright; see the next part.

**White beside colour (`exppartly` 1, 2026-12-28).** Performance and Quality came out darker than Original by day in CR1. Two causes:

- *In the port:* the 6 of a white channel also counted where only red, or red and green, are white: yellow light on grass, orange sky,
  11 % of the picture in CR1. The light of such a channel is only a little above white: geometric mean 1.1 to 2.9 in unclipped
  pictures of four races and six camps. It now counts 1.5 (`kPartlyClippedLight`); all three white still count 6. `exppartly 0` is the
  old way. The CPU does this for the same 64 pixels: no GPU cost, no new shader program.
- *In the comparison only:* `tools/emulator_exposure.py` worked on one dark picture. There the HUD is as bright as ever while the world is
  dark, so it counted as a light ten times too strong, and every value came out up to 11 % low, most in races. The tool now takes a
  dark and a bright picture of each view and tells the HUD by its not following the exposure.

Exposure x 10000, Original read with `show 2`, the others from the tool:

| view | Original | tool before | port before | port now | now / Original |
|---|---|---|---|---|---|
| CR1 | 1953 | 1541 | 1740 | 1898 | 0.97 |
| CR3 | 824 | 812 | 856 | 859 | 1.04 |
| CR20 | 1035 | 913 | 965 | 971 | 0.94 |
| first camp by day | 1312 | 1185 | 1238 | 1276 | 0.97 |
| Crater Lake by day | 1041 | 966 | 966 | 966 | 0.93 |
| first camp 21:00 | 1271 | 1067 | 1144 | 1214 | 0.96 |
| Crater Lake 21:00 | 612 | 568 | 570 | 573 | 0.94 |
| Grand Canyon 21:00 | 694 | 645 | 656 | 671 | 0.97 |

The other camps by day and at 21:00 stand at the lower limit and do not move. At 22:00 and 01:00 nothing changes, and all views are within 4 % of
Original but Crater Lake at 01:00 (0.87). These numbers replace higher ones of the same day: in the bright picture of the tool, white near the
edges of the screen was not known as white. The tool now takes the bright picture only where the dark one has less than 16 of 255.

**The console agrees with the tool** (build `0e096dfc`, Quality, value x 10000, `exppartly` 0 / 1):

| view | console | tool |
|---|---|---|
| free ride where CR1 stands, 7:46 | 1980 / 2178 | 1933 / 2113 |
| first camp west 21:00 | 1142 / 1232 | 1144 / 1214 |
| first camp west by day | 1285 / 1337 | 1238 / 1276 |

**With the ground of `68d74135` (bare soil, burnt ground, snow) and Original's tree shadows (`landnear` 3).** Original's own meter agrees with the unclipped picture
of its scene (`show 1`) within 3 % where the HUD is hidden (`hudparts 65535`). Exposure over Original's, Performance / Quality:

| CR1 | CR2 | CR3 | Rainier 21:00 | Valley 2 | Crater of the Moon |
|---|---|---|---|---|---|
| 0.60 / - | 0.74 / 0.74 | 1.05 / 1.07 | 1.04 / 1.00 | 1.02 / 1.00 | 0.91 / 0.98 |

Mount Rainier was 1.31 before the slope became white. What was left in CR1 and CR2 was not the meter: the shadows of the trees near the car were missing, so
the scene was brighter and the meter went down. The table is without them (`landnear 0`). With `landnear 1`, now the default, Performance has 0.95 in CR1 and 0.99 in CR2; CR3, CR20, the first camp and Crater Lake
stay between 0.93 and 1.08. All of these views, Valley 2 and Crater of the Moon too, were taken in clear weather (`time H 0`) or the weather of the race, not in
that of the place; the modes compare with one another, not with a PC picture.

Red/green/blue in Vita3K, Performance, PC / Original / before / now: meadow left of the rider in CR1 80/66/36, 85/66/30, 77/62/30, 82/66/32;
ground at the first camp by day 143/138/115, 144/139/115, 139/136/116, 141/138/119, at 21:00 122/90/58, 118/86/56, 113/86/55, 116/89/57.
The whole picture there at 21:00 gets too bright, by the sky: 86/64/36, 86/63/35, 87/66/37, 92/70/39. The console has not measured this yet.

The values of the console in the table further down were measured with the old meter and compared with the old tool.

**The estimate at night (Vita3K only, 2026-12-24).** Vita3K shows estimate x 1.28. Against Original's exposure (read
with `show 2`, times 0.60 to be comparable):

| view | 22:00 spawn | 22:00 west | 01:00 spawn | 01:00 west | 21:00 spawn | 21:00 west |
|---|---|---|---|---|---|---|
| Vita3K / Original | 1.36 | 1.10 | 2.48 | 1.75 | 1.17 | 0.98 |

So the twice too bright 01:00 pictures of Performance and Quality in Vita3K are the estimate: with `set directexpfix=337`
(spawn, the value times 10000) the mean colour there equals Original's. Judge night brightness in Vita3K only with
`directexpfix`.

Checked again the same day: at 01:00 `directexpfix=360` at `spawn` gives a mean colour of 18,18,48 (Original 17,17,44,
PC 17,16,45). The console's values are .036 (`spawn`) and .053 (`west`). A drive does not settle the exposure in
Vita3K: there is no picture to read (with surface sync on neither, [BUILD.md](BUILD.md)), so it stays at the estimate. A refview drive can give pictures in motion:
`set film=N` adds one every N steps (`<name>_000` and on).

**The console's exposure in Vita3K** (`tools/emulator_exposure.py`, 2026-12-27). The estimate is up to 1.8 times too high (Sand Dunes at 21:00:
.103, console .056), so raw pictures of Performance and Quality are too bright by day and at 21:00. The tool runs the port's own meter over the screenshots
of a first run, each view dark and (since 2026-12-28) bright, with the vignette taken out (the port logs its table as `VIGNETTE`), and writes the pose list with the settled
`directexpfix` of every view. Against the console (value x 10000):

| view | tool | console | estimate x 1.28 |
|---|---|---|---|
| Sand Dunes 21:00 | 562 | 563 | 1029 |
| Crater Lake 21:00 | 581 | 577 | 1029 |
| Crater Lake 10:41 | 966 | 998 | 1236 |
| first camp west 21:00 | 1080 | 1132 | 1029 |
| first camp west 22:00 | 398 | 412 | 428 |
| first camp 22:00 (`b5411fba`) | 376 | 382 | 428 |
| Mount Rainier 22:00 | 247 | 250 | 428 |
| Crater Lake 22:00 | 198 | 201 | 428 |
| Sand Dunes 22:00 | 198 | 198 | 428 |
| Mount Rainier 21:00 | 1265 | 1354 | 1029 |

The factor 1.28 stays: over all logs of the console the exposure is 0.5 to 3.5 times the estimate, at 22:00 alone 0.6 to 1.2 times, by the place. The estimate
knows only the light, so another factor would only move the error. Compare night pictures with the tool's values.

562 at 21:00 and 966 at 10:41 are the original's lower limit for the exposure at that hour, where bright places end up whatever the meter reads:
Sand Dunes proves little about the tool. The first camp facing west at 21:00 was drawn with 803 until 2026-12-27, a value of
`spawn`: whole picture 69/49/26, console 87/65/37, PC 87/64/36.

**Wet ground at night (2026-12-27, 28): no fault of the wet ground and none of the hue.** It looked twice too bright and purple in
Performance at 22:30 in the rain, at `spawn`, but so did the sky and a dry night: the emulator's estimate again (.0586, the tool gives .0262).
With the tool's values blue over red is that of Original. Dark ground stayed up to 1.7 times too bright in the west of the first camp, because
the original's night shift was missing; `nightshift` (next section) brings it.

For a day the scale of the exposure was .55 instead of .60 at night: the short tone curve starts with a slope of 1.85 x .60 = 1.11, the
original's with 1, and in the dark part they meet at .55 to .57. With the night shift every one of these views became darker than the PC's
that way, so it is .60 at all hours again. All with `nightshift 1`, Performance, mean of the picture, and in brackets the mean difference per pixel
from the PC (the pictures do not lie exactly on each other, so it never gets near 0):

| view | PC | Original | .60 (now) | .55 |
|---|---|---|---|---|
| 22:00 spawn | 28/17/13 | 27/16/13 (8.9) | 28/17/15 (9.6) | 26/16/14 (9.1) |
| 22:00 west | 42/22/12 | 39/21/12 (13.7) | 39/20/12 (14.5) | 36/19/11 (14.7) |
| 01:00 spawn | 17/17/45 | 17/16/44 (11.6) | 17/17/46 (12.1) | 16/16/43 (11.7) |
| 01:00 west | 24/21/47 | 23/20/46 (17.0) | 21/19/46 (18.1) | 19/18/43 (18.2) |
| 01:00 rain, west | | 19/18/41 | 18/18/43 | 16/16/40 |
| 01:00 rain, Crater Lake | | 20/18/33 | 18/17/33 | 16/15/30 |

Wet ground right of the car at 01:00: 7/9/28 (Original 5/7/24), at Crater Lake 11/12/37 (9/10/34). There is no PC picture of the rain at night.

**Against the console (2026-12-28, 01:00 in the rain, before the night shift).** Its exposure is right: .0513 at the first camp facing west and
.0396 at Crater Lake, by Original's own passes .0518 and .0405; at the same exposure Vita3K shows the first camp within a level of the console. The
blue of sky and mist is the original's (sky 27/26/41 against 24/23/37, mist 17/22/79 against 17/20/72). The violet of the white line was the headlights
([VEHICLE_EFFECTS.md](VEHICLE_EFFECTS.md), "Headlight beams").

Tried and dropped: the night shift as one factor on the light of wet ground, worked out on the processor. Most of the light there is mist in front of the
ground, so it did little at the first camp, too much at Crater Lake, and turned the ground in the headlights greenish.

### The night shift of every pixel (`nightshift` 1, 2026-12-28)

At 22:00 dark ground and tyres were red-brown on the console where the PC has them nearly grey. Sun, sky and haze have the same values in both. What was
missing in Performance and Quality is a step of the original's tone mapping (`ph_tonemapping` in `fx.phl`): with l the luminance of the pixel's light, it goes
towards l x (.4, .5, 1) by (1 - min(1, w l))^2. w is 10 by day, where nothing is that dark, and .5 at night, where every pixel below 2 changes: dark
places turn bluish, fire and sky stay. Before, only one factor for the whole picture was possible (`directshift`, off), which took the colour of lit things too.

The shift needs the finished pixel, and the compiler has no way to read the one underneath. So while w is below 5 the world always goes through the surface of
`autores`, at full size too, and the quad that brings it to the screen does the shift. By day nothing changes. The meter takes the shift out again
(`exposure::WithoutNight`), so the exposure is the same. Programs: `fuelgx_hdr_24_o3_fs.cg` (quad), `_25_` (with depth), `_26_` (behind a menu).

22:00 with the console's exposure, red/green/blue:

| | PC | console before | port now (Vita3K) | Original (Vita3K) |
|---|---|---|---|---|
| first camp, ground | 15/9/8 | 21/11/6 | 15/10/9 | |
| first camp, tyre | 5/4/5 | 8/5/4 | 4/4/5 | |
| Mount Rainier, ground right | 28/13/8 | 44/21/12 | 43/20/12 | 38/18/10 |
| Mount Rainier, tyre | 4/3/3 | 7/4/3 | 4/3/4 | 3/2/3 |
| Crater Lake, ground | 48/21/11 | 46/20/11 | 45/20/11 | 48/21/11 |
| Crater Lake, tyre | 14/5/3 | 19/6/3 | 15/6/4 | 14/5/3 |
| Crater Lake, fire | 200/93/53 | 146/60/35 | 172/72/42 | 163/63/36 |
| Sand Dunes, ground | 50/20/9 | 51/22/10 | 50/21/10 | 50/21/9 |
| Sand Dunes, smoke | 228/97/28 | 187/84/27 | 191/88/30 | 222/88/26 |

At Crater Lake and Sand Dunes the exposure is at the original's lower limit for the hour, so the console being darker than the older estimates is right: the
ground there agrees with the PC. The ground at Mount Rainier was brighter than on the PC in Original too, so it is not the fast path (cause further down). Fire
and smoke change from moment to moment (cycle of 10 s), one picture each decides nothing.

**Lorries and flags in the headlights (2026-12-28).** At Crater Lake they were too yellow in Performance and Quality. The fast programs multiply the light
already there by one factor per vertex (`fuel_ratio_mesh` in `mesh_vp.inc`) in place of adding the lamps' colour, and that factor counted only a quarter
of the low red sun, and neither the material's emissive part nor the gloss of the sun. It counts all of them now. The gloss is taken over paint of
medium brightness, since a vertex does not know the texture; meshes with a cube map leave it out. Mean of a part of the picture at 22:00, `directexpfix=201`:

| | PC | Original | `fastshade 0` | before | now |
|---|---|---|---|---|---|
| bus | 154/75/28 | 141/70/26 | 149/74/29 | 192/126/25 | 135/63/24 |
| its roof | 192/109/42 | 191/108/42 | 194/110/45 | 233/167/40 | 169/84/36 |
| flag on the right | 78/38/19 | 83/40/20 | 82/41/21 | 98/48/19 | 78/37/19 |
| lorry on the right | 55/25/11 | 59/27/11 | 62/30/12 | 66/28/10 | 53/23/10 |

Measured with `headgain 70`; at 100 (now the default) the bus has 139/73/29, the flag 80/41/22 and the lorry 56/26/11.

Only the vertex programs of the night grew. Not measured on the console.

24 of them (`scat_skin.vhl`, `vh_blend4`, with a shadow map: skinned meshes with four bones between 17:30 and 21:30, when there are both lamps and cast
shadows) did not fit the registers any more at the compiler's level 3, which only the console uses. They are made at level 2 from the same
text, so the look is the same (`CompileVariant`).

**Off in Performance and Quality since 2026-12-28** (preset table), on in Original: too dear. Measured on the console in Quality, standing, at 22:00, both
sides at the same size, first camp / Crater Lake: +1.3 / +1.7 ms with the world at 75 %, +3.0 / +3.2 ms at full size. With `autores` Crater Lake runs mostly at 75 %
with the shift and at 87 % without. At a smaller size (`autores` below 100) only a few instructions are added; at full size the way over the surface comes on
top. The first console pictures (2026-12-28, `autores 0, renderscale 75`, first camp and Crater Lake at 22:00) gave 8.4 and 10.6 ms, but those with the shift were
drawn at 960x544 and those without at 720x408: `renderscale` shrinks only the direct path. For a fair pair use `resstep 75` in place of `renderscale`.

**What blending can do of it (`nightless` 100 in Performance and Quality, since 2026-12-29; percent, 0 = as before).** Near black the shift changes a pixel of luminance l by
l (1 - w l)^2 (k - hue): for everything darker than 1 / w that is much the same few levels, and above it nothing. So one colour is taken away from every pixel, less where it is bright:
p - less (1 - p). The quad that lays the vignette over every picture does it on the way, by its blend state (`kHdrGradeNight`); with a smaller world it is one subtraction in the quad that
enlarges it, and the same behind menus. `exposure::NightLess` gives the colour, .11 / w x (hue - k). The .11 and the hue of the dark places (`NightHue`, from the light of sun and sky) are fitted to
pictures at 22:00 and 1:00; at 23:00, which was not in the fit, they are within a level of the best colour in red and green and two in blue. The meter puts the colour back. By day nothing changes, and with `nightshift 1` it is off.
What it cannot do is add: the level or two of blue that dark places get at 22:00 are missing.

Vita3K, weather of the place, exposures of the tool, sRGB. Mean of the picture without the HUD's corners / mean of its darkest third:

| view | PC | Original | before | now | exact (`nightshift 1`) |
|---|---|---|---|---|---|
| first camp west 22:00, Quality | 51/24/11, 10/6/6 | 47/22/11, 8/5/6 | 49/23/10, 13/6/4 | 44/22/10, 8/5/4 | 45/22/11, 8/5/6 |
| first camp spawn 22:00, Quality | 29/16/12, 9/5/6 | 28/15/12, 8/5/6 | 31/16/12, 13/6/5 | 27/16/12, 9/6/5 | 28/16/13, 8/5/6 |
| Mount Rainier 22:00, Quality | 48/22/10, 14/6/4 | 47/22/10, 14/6/4 | 47/23/11, 17/7/4 | 45/22/11, 14/6/4 | 46/22/11, 14/6/5 |
| Crater Lake 22:00, Performance | 52/22/10, 15/8/5 | 48/21/9, 14/7/5 | 47/21/10, 16/7/4 | 46/21/10, 14/6/4 | |
| Sand Dunes 22:00, Performance | 72/25/8, 27/10/5 | 67/24/7, 27/10/5 | 66/25/8, 27/10/4 | 65/25/8, 25/9/4 | |
| first camp west 1:00, Quality | 31/25/56, 6/6/18 | | 27/24/58, 6/6/24 | 24/22/53, 5/5/18 | 25/23/53, 5/5/15 |

Programs: new `kHdrGradeNight`; changed `kHdrUpscale`, `kHdrUpscaleDepth`, `kHdrMenuGrade`, `kHdrMenuGradeBlur`. No pass, target or texture read more. Not measured on the console.

**The ground at Mount Rainier at 22:00 is not too bright any more** (2026-12-29). It was measured in clear weather (`time 22` in a list) and before the slope beside the camp had its snow; the PC has the
weather of the place, thin cloud and a trace of snow, so its background is lighter and the meter turns down. Ground in front / at the lower right, sRGB: PC 37/18/8, 19/8/5; Original in clear weather
40/21/10, 22/9/5, in the weather of the place 39/20/10, 21/9/5; Quality before 39/18/9, 26/10/5, now 36/17/9, 23/10/5. Neither light nor ground was wrong. The snow at the right stays lighter than on
the PC in Original (54/29/14 against 43/25/12), in Quality it is 45/22/12.

**With and without it** (2026-12-28, Vita3K, Performance, weather of the place, exposures of `tools/emulator_exposure.py`). Mean of the picture without the
HUD's corners / mean of the places that are the darkest third in Original:

| view | PC | Original | with | without | without, scale .55 |
|---|---|---|---|---|---|
| 21:00 spawn | 68/49/34 | 67/48/34, 22/15/10 | 68/50/36, 26/18/12 | 68/50/36, 26/18/12 | 64/46/33, 24/16/11 |
| 21:00 west | 82/58/32 | 78/55/31, 20/13/9 | 83/61/32, 23/16/10 | 84/62/32, 24/16/10 | 78/56/29, 21/15/9 |
| 21:00 Crater Lake | | 75/46/24, 26/15/9 | 73/45/25, 34/20/12 | 73/45/25, 35/20/12 | 68/42/23, 32/19/11 |
| 22:00 spawn | 26/14/11 | 25/14/11, 6/4/5 | 26/15/12, 7/5/5 | 29/16/11, 12/6/4 | 27/15/10, 11/5/3 |
| 22:00 west | 38/20/12 | 36/19/11, 4/3/4 | 32/18/11, 5/3/4 | 37/19/10, 9/4/3 | 33/17/9, 8/4/2 |
| 22:00 Crater Lake | 42/20/11 | 39/19/10, 11/5/3 | 39/19/11, 12/6/4 | 40/20/11, 15/6/3 | 37/18/10, 14/6/3 |
| 01:00 spawn | 14/15/43 | 14/14/42, 4/4/12 | 14/14/40, 4/4/13 | 15/15/44, 5/5/19 | 14/14/41, 5/5/18 |
| 01:00 west | 24/21/45 | 23/20/44, 3/4/11 | 20/19/42, 4/4/12 | 22/20/48, 5/5/20 | 20/18/45, 5/5/18 |
| 01:00 Crater Lake | | 24/20/47, 4/4/10 | 22/18/43, 5/5/12 | 23/19/44, 6/5/15 | 20/17/41, 5/5/14 |
| 04:00 spawn | | 15/15/47, 3/3/10 | 14/14/42, 3/3/9 | 15/14/46, 4/4/15 | 14/13/42, 4/4/14 |
| 04:00 west | | 22/19/40, 4/4/12 | 22/18/38, 5/5/13 | 24/20/44, 6/6/20 | 21/18/40, 6/6/19 |
| 04:00 Crater Lake | | 25/20/46, 4/3/9 | 24/19/44, 5/5/13 | 25/20/45, 6/5/15 | 22/18/42, 5/5/14 |

At 21:00 it makes no difference. At 22:00 dark places are red-brown without it, up to twice as red as Original, in the camps more than at Crater Lake. At 01:00 and
04:00 the light is blue already: without the shift nothing bluish is missing, dark places are even lighter and bluer than in Original. The scale .60 stays
right on both paths: .55 makes the dark places only a level or so darker, does not change their colour, and leaves most pictures darker than Original. There is no PC
picture of 04:00, nor of Crater Lake at 21:00 and 01:00.

**Tried and dropped: a tint of the light instead** (2026-12-28). At 22:00 the light of every pixel was taken apart, from pictures with half the sky light and half the
low light. The sky's light is blue already (blue over red 2.4); the red comes from the low directional light (3.25/.72/.11), which casts no shadows at that hour, so it
reaches the dark places too. Dark and lit places have the same two lights in much the same shares, and constants cannot tell them apart. Worked out for every
strength of sun and sky per channel (mean red of the darkest third at spawn / west / Crater Lake, Original 6/4/10, without a tint 12/9/16): with the lit places
kept within 10 % the best is 11/8/14; the one that reaches 7/4/10 halves the red of the lit ones at spawn (96 to 48).

**What else leaves the direct path in Performance and Quality** (the world straight into the display buffer, one scene):

| what | when | extra |
|---|---|---|
| `autores` below full size | the GPU is too slow for 960x544 | world in its own surface and one enlarging quad; far fewer pixels in return |
| night shift | `nightshift 1` and `gBlueShift.w` below 5 (night) | the same at full size too |
| the kept picture behind a menu (`menustill`) | the one picture in which a page opens | after that the kept world is shown by one quad, cheaper than the world |
| tint behind a menu (`menutint`) | a menu with a tint, no kept picture | the scene ends once, one full-screen copy |
| splash on the lens | while water splashes on the screen | the scene ends once, one full-screen copy; drops beside a splash use the same copy |

Not among them: rain drops and mud on the lens (they bend the last picture), the glow (small passes of its own from an earlier picture), smoke, mist
and sandstorm. Heat haze, bloom and radial blur are not drawn there.

### Painted markings of the camp (2026-12-24)

The markings are blended world meshes, not ground. With `directbb=1` they were white-grey by day and yellow-green at
21:00 where Original shows cream and pink: each draw is toned and cut at 1 before the blend mixes it with the ground, so
the brightest channel, red, was lost first. Blended meshes of the fast object pair now multiply by their alpha before
the curve and blend premultiplied (`premultiply`, on): one multiply per pixel, no texture read. At the console's exposure
(`directexpfix` 998 by day, 803 at 21:00, `spawn`) the markings are sRGB 238/225/188 by day (Original 223/209/179) and
202/153/103 at 21:00 (Original 204/163/111); before, 192/190/167 by day.

The yellow-green sky near the low sun (`dusk_west`, 21:00) is no shading fault. In open sky Performance and Original
agree (170,143,76 and 174,147,77). Part of the green against the PC was the screenshot: as sRGB, Original is 185,147,63
there against the PC's 194,171,76, so redder than the PC, and Performance 169,160,89. The orange next to the sun is the camp's smoke and glow, which Performance thins
(`partdist`, `partarea`, `partquads`). Turning the sky, haze, mist, far view, cube map or blended-mesh settings back to
those of Original does not change it.

## Shadows (`retail_shadow.h`)

Four slices in one column, split at 17.5 / 77.5 / 315 / 1600 m, each the bounding box of its part of the view frustum in
light space (slices 1 - 3 plus 5 %). Slice 0 is drawn every frame, one of 1 - 3 in turn; the others keep their picture and
matrix. Only the redrawn rectangles are cleared, so the atlas colour must survive between frames. Shadow removes sun light
only. The port uses 512 instead of 1024 texels per slice (same texels per screen pixel) and scales the bias with it.

Any enqueue function becomes a caster function when it is called between `BeginRetailShadowSlice` and `EndRetailShadows`
with the returned `WorldCullView`: the queue replaces the state of each item. As in the original, alpha blended meshes cast
(no blending, depth write on, alpha test and `clip(a - .5)`): in the trace every one inside a redrawn slice does. Additive
materials (flag 0x1000) draw nothing under pass override 7; billboards and particles never appear in a slice. Flag 0x2000 was
not seen in the trace; the original code does not exclude it, so it casts.

**Bias of vehicles (`carbias`, 2026-12-27).** A caster moves away from the light by `ADDBIAS / cos²`. The nine reads of the original
program reach 1.5 texels, for which a flat face needs up to 1.06 texels of `ADDBIAS`; the original has 3.9 cm for texels of about
3.5 cm. The port's texels are twice that, but vehicles had the unscaled 3.9 cm so that thin parts keep their own shadow: white decks and
fenders showed even ribs in Original, which turned with the light and were gone without the shadow map. They were a fault, no
surface; the PC pictures have none. `carbias` is the percentage: 160 in Original (no ribs, exhaust as before; at 200 the shadow
under the truck's deck breaks up), 100 in Performance and Quality, whose single read and soft copy show no ribs.

**Shadows only from 6:30 to 21:30 (`shadowhours` 1, 2026-12-27).** The original asks the clock, not the sun: 0x00640830 compares the hour with 23400 s
(6:30) and 77400 s (21:30), 0x006408A0 sets flag 0x20000 of the daylight by it, 0x00666660 copies that to +0x110, and 0x00758C70 calls the
shadow pass (0x007566B0) only with it. At the other hours flag 0x80000 switches on the light pass of the headlights, which is why their beams begin
at 21:30 (VEHICLE_EFFECTS.md). The switch is hard, as here (`RetailShadowHour`). The trace at 22:00 agrees: no shadow pass, sun colour 3.296/.731/.022.

The port had drawn them from 6:00 to 22:00, as long as the sun stood above the horizon (`RetailLight::day`). At 22:00 sharp it still does, by a hair, and
is deep red; the shade map then took that red light from nearly everything, and only the grey-green of the sky was left. This was the wrong colour
of the camps at 22:00, not the ground's own colour, the ambient or the tone curve. The far shade and with it `smokeshade` go by the same hours now.
From 21:30 to 22:00 and from 6:00 to 6:30 the shadow pass is saved. `shadowhours 0` is the old way. Vita3K, Quality, exposure settled, PC / before / now:

| 22:00 | PC | before | now |
|---|---|---|---|
| Mount Rainier, snow at the right | 61/32/17 | 49/34/24 | 68/32/18 |
| Mount Rainier, slope at the side | 28/13/7 | 28/19/14 | 34/17/10 |
| Mount Rainier, ground in front | 25/11/6 | 21/14/11 | 28/13/8 |
| Mount Rainier, middle | 57/38/21 | 65/61/45 | 81/57/33 |
| Crater Lake, side | 48/21/11 | 28/18/12 | 44/20/10 |
| Crater Lake, ground in front | 28/12/6 | 23/12/7 | 28/12/6 |
| Sand Dunes, right | 56/26/13 | 41/20/11 | 48/21/11 |
| first camp, ground in front | 7/4/4 | 14/7/4 | 13/7/4 |

A moment after 22:00 the light is the violet one of the moon. That is a state of its own, in the original too.

### Land in the nearest slice (`landnear`; 2026-12-28)

On the PC long shadows of trees lie over the meadow of CR1; the port had none within 17.5 m. It drew neither ground nor plants into slice 0,
and trees beyond the near meshes not into slice 1. That rule came from captures at open camps and on roads, where no tree stood in the 21 to 33 m
of slice 0. The code has a mask per slice (0x00A05280, set at 0x007566B0, read at 0x00779440; a bit for each of 26 kinds of land):
0x00BE01FB for slices 0 and 1, 0x00B001FB for 2 and 3. So whatever casts far away casts near by too. Grass (kind 2) casts nowhere. The
captures do have ground in slice 0, 6,600 to 13,000 triangles.

`landnear`, bits: 1 plants, 2 ground. Original has 3. With it its picture of CR1, 150 m on, has the PC's pattern of light and shade, and through the
exposure the golden edge of the hill and the yellow flags too. Performance and Quality have 1 since 2026-12-28 (0 before): the shadows of the
trees near the car, for 5 draws and 800 triangles more in the shadow map in CR1, 10 and 1,900 in CR2 (Vita3K), and not one pixel more in the picture; not
measured on the console. Bit 2 is not for them: the soft shadow (`softwide`) counts heights above the ground and takes no ground.
In Vita3K take the pictures with the exposure for the shadows: the meter goes from .199 to .315 in CR1, from .508 to .678 in CR2, 450 m; Original
has .331 and .687. With the old value the sunlit patches look too dark. At equal exposure they are as bright as with the programs of the original (111/90/44 against 117/95/46).

Ground left of the rider or car, Vita3K, each at its own exposure, red/green/blue:

| | PC | Original | Performance, 0 | Performance, 1 | Quality, 1 |
|---|---|---|---|---|---|
| CR1, mean | 80/66/36 | 92/76/40 | 79/63/31 | 75/63/36 | 70/60/35 |
| CR1, brightest tenth | 152/125/59 | 166/138/66 | 111/89/43 | 143/118/60 | 136/112/57 |
| CR1, darkest tenth | 32/28/19 | 36/32/21 | 48/38/19 | 33/29/20 | 34/30/21 |
| CR2, mean | 80/53/29 | 89/63/34 | 113/73/33 | 82/60/34 | 80/59/32 |

CR3, CR20, the first camp by day and at 21:00 and Mount Rainier by day change their exposure by 1 % at most.

### Shade of hills and large buildings (`far_shade.h`, `farshade`; 2026-12-27)

On the PC the hill in the west and the dam shade the whole camp at Mount Rainier at 21:00. The port showed it in full sun, because
Performance and Quality draw one slice of the shadow map (17.5 m).

**The original** has no light of its own for a hidden sun: it is the shadow map alone. Four slices end at 17.5, 77.5, 315 and 1600 m of
view depth (0x00A05240); the light's camera stands 10 km up the light, so that everything on the way casts. The caster passes go over
the slices at 0x00756960 and 0x00758640, the world is walked at 0x00752BF0. The last slice fades out from 957.5 to 1600 m
(`hlsl_shadow.h`). Shadow takes sun light only and leaves a tenth of it. The light never stands lower than about 17 degrees. What casts
in which slice is in the section above.

**The port** draws no more slices: with `shadowslices 4` the fast ground is lost, and the car and the ground round it stay lit. Instead the processor
keeps a map round the camera: over each point the height above which the sun is seen. So a car in the valley, the top of a tree and the wall
of the dam each get the light of their own height.

- One square of 3072 m in cells of 8 m: a texture of 384 x 384 half floats, 288 KiB, four in turn. A coarse one of 4096 m in cells of 32 m, for the
  processor alone, brings in what stands beyond it.
- One sweep away from the sun: the height over a cell is that of the ground or the shade one cell nearer to the sun, less what the light
  climbs on the way. The heights are those of the drawn ground tiles, 6 + 2 rows per picture.
- Large solid objects (5 m high, 16 m wide and more) come from the collision index, as far as they stand on the ground. Masts and roofs in the
  air throw no far shade. The cells an object fills are kept from map to map.
- A new map starts when the camera is 24 m from the middle, or when the light, the ground tiles or the objects have changed. The sweep has a thread of its own
  below the game. After a jump (64 m from one picture to the next, or another hour chosen) the map is made at once.
- While driving no picture waits for it, unless it is 768 m or 8 degrees of sun behind (`ShadeMapUseless`), and 60 pictures lie between two
  maps. In a full race on the console the thread had no time for up to 12 s, and at 256 m the picture waited 130 to 320 ms for it, once or twice
  a lap in Career Race 57 (2026-12-27).
- The vertex halves of the fast ground, objects, plants and tracks read it (`shade_vp.inc`, a texture read in the vertex program) and
  shorten the sun's vector; the pixel halves are as before. What has no such vertex half (paint with a cube map, drivers) gets a darker
  colour of the sun by the place of the object (`gxm::PrepareSunShare`).
- **Paint in the shade (`paintshade` 1, 2026-12-27; 0: only the sun's colour, as before).** At Mount Rainier at 21:00 frame and exhaust of the car shone
  yellow. The far shade reached paint only through the sun's colour, but in the original's shadow (`scat_mesh.phl`) the highlight is gone too, gloss is
  halved and the mirrored sky keeps .67. Now an object wholly in the shade (light left below 1/16) gets the constants of the shadow map
  set so that every point lies in shadow, and the unchanged shader does the rest, exactly as under a roof. On the way into the shade the gloss is
  dimmed by the same amount (`GlossInShade`), and the object's own shadow fades. This holds for every vehicle, by its own place, and costs
  the GPU nothing: no shader, draw or texture read more.
- **The reflection without the hill (`cubeagain` 1, 2026-12-27; 0 as before).** One plate of the car stayed orange: it mirrored open evening sky where the
  PC mirrors the hill. Performance and Quality draw the six faces of the reflection cube once after a jump or a clear change of light
  (`cubeevery 0`), and right after a jump coarse ground tiles stand in for those still being made; they have no hill near by. The faces are now drawn
  a second time when the tiles that belong there are ready (`CubeFinished`, at most 900 pictures later). That is six small faces once after a jump. The plate,
  PC / before / now: 96/65/46 / 225/221/102 / 89/60/40 at 21:00, 38/14/4 / 114/34/9 / 46/18/8 at 22:00. Still so: while driving the cube is not renewed, so paint goes on mirroring the place of the last jump.
- Trees (`fartrees`) have a second channel of the texture (576 KiB instead of 288, four in turn). Each one is a cone whose shade is written straight into the
  map; a sweep would wash out what is two cells wide. The cone hides as much as the tree's far card: `CrownOfCard` counts the solid texels when the
  textures are loaded. Cards covered by less than 23.5 % are bare or burnt trunks and throw none, nor do trees under 10 m. Their shade comes in
  from 17.5 to 27.5 m of view depth; nearer, the shadow map has them (`landnear 1`).
- What stands less than 10 m towards the sun is left to the shadow map. The edge is soft over about 5 m of height. Nothing at night, and nothing with
  the light above 72 degrees. Original has four slices and `farshade` 0.

Cost in Vita3K: no draw and no triangle more. Standing at Mount Rainier the picture takes the processor 5.75 ms with it and 5.76 without (five
pictures each, in turns). While a map is being made the first form (4 m cells) took 0.1 to 0.35 ms per picture of the game thread; the present one was
not timed there. The thread needs 17 to 19 ms per map, up to 50 with objects it has not seen (one map in at least 65 pictures). After a jump 34 to 73 ms once. The vertex programs grow by about 30 instructions (ground 195 to 224, objects 183 to
216). A first form with two squares in the texture took 50: the compiler works on two floats per instruction, and the choice between the squares was the
dearest part. A branch there made Vita3K lose outputs. **The console has not been measured.**

Trees at Crater Lake, 21:00 (`headdusk 0`, `directexpfix 600`; luminance PC / without / with / Original): crane lorry 32 / 47 / 37 / 39, left lorry
31 / 71 / 51 / 30, lorry in the east, in the sun, 58 / 63 / 63 / 60. No hill stands in the way there: it is trees 30 to 48 m high, 80 m to the west.
With 4700 trees in reach the sweep's thread takes 62 to 85 ms, at the first camp (1000) 33 ms. The trees in the pictures were still 2 m wider than now.

Open: the narrow strip of sun between the pillars of the dam is missing. A cell of 8 m holds one height, "in the sun above this"; light that comes through
below something needs a second one: twice the texture and one more read per vertex in every fast vertex program.

**Smoke in the shade (`smokeshade` 1, since 2026-12-27; goes with `farshade`, so Original is as before).** `scat_part.phl` of the original gives
smoke the shadow map: in the shade a tenth of the sun is left and all of the sky. The port's fast smoke left that out, so the camp smoke at Mount
Rainier shone at 21:00 although the camp lies behind the dam. Now every quad asks the shade map on the processor (`FarShade::Lit`,
`LightLeftInShade`) and its colour is dimmed by it; no shader is changed. Shadows of the nearest objects (slice 0) still do not reach smoke. Vita3K,
Quality, Mount Rainier 21:00, exposure .1265 as on the console, red/green/blue:

| | PC | `smokeshade` 0 | 1 | Original |
|---|---|---|---|---|
| smoke | 170/97/58 | 230/144/87 | 154/90/61 | 136/77/49 |
| fire | 231/135/87 | 247/177/115 | 237/126/86 | 228/147/85 |
| lorries | 78/51/35 | 92/59/39 | 82/54/38 | |
| wall of the dam, left of the smoke | 129/85/54 | 120/57/24 | 62/41/25 | 62/37/23 |

**The wall is dark because of its ground texture, not of the light** (found on 2026-12-27; by day too: 45, PC 114). Beyond some distance the ground has only
the three textures that repeat every 100 m, and on slopes that is a rock with strong relief; this wall happens to lie in a dark patch of it. The original
shows its fine 5 m materials over it up to 114 to 138 m, Performance and Quality only to 40 to 48 m (`groundlod 1`, `groundsplit 70`,
`groundfade 30`), and the wall lies beyond. Tried without cost and dropped: taking the patches out through the colours of the vertices.

**Rock keeps its fine materials (`groundrock`, 1 in Quality, 0 in Performance; 2026-12-28).** Full ground detail everywhere (`groundsplit 100, groundlod 0`)
costs the console at least 1.1 ms (33.7 to 34.9 ms GPU, taken with vsync, so a lower limit). The rule is narrower: only blocks (a sixteenth of a tile) with
rock on a slope, in tiles of 48 and 96 m, keep the 5 m materials, to the end of the 96 m tiles (125 to 139 m, nearly the original's distance). Tiles and their
vertices stay as they are, so nothing can tear, and near a block without rock both textures are turf. Up to 125 m nothing is drawn twice. In Vita3K at
10:42, red/green/blue of the wall:

| | PC | before | `groundrock` | full detail |
|---|---|---|---|---|
| wall | 114/99/82 | 44/34/27 | 64/50/38 | 70/55/43 |
| triangles of the ground | | 15,912 | 16,272 | 31,464 |
| draws of the ground | | 42 | 69 | 69 |

The dark patches are gone. The wall stays darker than on the PC, with full detail too and in Original (71/55/41); the smoke in front changes in a cycle
of 10 s and explains only a part. The rest is open. The time on the console is not measured; the 27 draws remain.

The first
camp and the pictures by day do not change. The processor's time for the question per quad is not measured on the console.

**A first try: shadow of objects on themselves beyond 17.5 m (`farslice`, off; 2026-12-27).** By day the inner parts of the camp's lorries are lit where
the PC has them dark, for Performance and Quality draw slice 0 alone. The fast shaders read one slice, and which one is decided by the constants of the
vertex half. `farslice 8` redraws slice 1 (to 77.5 m) every 8th picture, with objects and cars but neither ground nor plants, and gives its constants to
objects and ground blocks that lie completely beyond slice 0. No new shader. Vita3K, Quality, off to on: 6 to 10 draws and 3800 to 5800 triangles more.
Luminance at Crater Lake by day, PC / off / on: lorry by the fire 54 / 71 / 63, right edge 28 / 54 / 26, the large lorry 39 / 60 / 56. Before it can be
switched on: the console's time (more pixels read the shadow map), pictures in motion (the slice is up to 8 pictures old), and the
border at 17.5 m on objects that reach across it.

**Soft shadow of the vehicles (2026-12-27, Performance and Quality; 0.9 to 1.1 ms for the pass in races on the console:
[CONSOLE_TESTING.md](CONSOLE_TESTING.md)).** The shadow under the car had steps: four reads half a texel apart on dry ground, one read
on painted ground, decks, wheel tracks and all wet ground, and a low sun stretched the texels. Now, each part with its own tunable
(0 is the old way, Original has all at 0):

- `shadowgrid 42`: texels of at least 42 mm of ground that lie still while the camera moves, so the edges do not swim. The slice has to
  hold the whole view up to 17.5 m, 34 to 52 m across at speed, so its 512 columns are really 73 to 107 mm wide in races.
- `shadowrows` (512; Quality had 768 until 2026-12-28, no shadow lost at 11 places in CR20, CR2 and three camps at 21:00;
  console, CR20, two runs with 512 against four with 768, 50 places: map -0.8 ms, soft copy -0.35 ms, but the whole picture only
  -0.61 +- 0.35 ms, its slowest 5 % -1.25 ms; see "What the shadow map saves" in [CONSOLE_TESTING.md](CONSOLE_TESTING.md)): the rows the slice may take. Up to 1024 were in use at first, nearly always all of them:
  texels three times finer along the light than across it, twice the pixels in the shadow map and in the copy, and nothing to see for it.
- `coarseshadow` (20 in Performance and Quality since 2026-12-28, 0 in Original; console: CR20 -0.7 and -1.4 ms, CR3 -1.1, CR57 +0.4): the player's vehicle and driver cast with fewer triangles
  (`coarse_mesh.h`, `coarse_shadow.cpp`). In a race they are up to 19,400 of the casters' triangles in every picture; opponents cast with
  their coarsest mesh anyway. The value is how many millimetres the surface may move. Vertices, bones and draws stay, there is only
  a second index list: triangles that no light from above meets first go, then edges are drawn together (Garland and Heckbert). Each
  bone is taken alone, and what turns or bends (wheels, driver) is judged from all sides, so nothing opens in motion. It is made in the
  background after loading (0.3 to 2.2 s in Vita3K); until then the full mesh casts. Six vehicles: 12,600 to 16,100 triangles become 3,300 to
  7,900, the driver 4,378 become 1,726. At 21:00 in Quality and Performance three bikes, a quad, a buggy and a muscle car keep their
  shadow, handlebars, cages and that on their own bodies included; edges move by a few pixels. The value has to be above 0 when the vehicle
  is loaded; after that 0 and 20 switch at once. It is the same in Performance and Quality, so a change between them needs nothing new.
- `carcaster N` (3 in Performance and Quality since 2026-12-29, 0 in Original; not measured on the console): the player's vehicle casts with level N (2 or 3) of the game's own data.
  Every vehicle has a second copy of itself in one piece for its shadow only, so far from the finest level: 13,300 triangles and 790 KiB on
  average, 5,000 to 8,000 of them drawn after `coarseshadow`. From level 3 it is 2,200 triangles and 159 KiB, and `coarseshadow` has nothing to do for the
  vehicle (it still has for the driver). Level 3 is what opponents cast with. Read when the vehicle is loaded.
- `softwide 1`: after the shadow map one small scene (256 x half of the rows used) writes a copy at half the size, "soft shadow",
  256 x 512 F16x4, 1 MB: the share covered (x), and that times the height of the caster above the ground in metres (y)
  (`postfx::SoftenShadow`). The shaders read it once, filtered (`src/fast_shaders/soft_fp.inc`): shadow = min(x, 2 (y - z x)), z the
  point's own height. On the ground and on the deck under the car that is the covered share; the second half counts on what stands
  higher and on a deck farther away, which is in the map itself.
  Before (de48ceb1) it was a comparison with the mean square of the height, 10 instructions more for the same picture.
- `softview 1`: the copy is written only where the camera can see, a polygon (`RetailShadowOutline`), 0.57 of the slice on average.
- The ground for these heights is the plane under the car, from its physics (`groundY`, `groundNormal`; 2.2 m under the camera when
  that is far from the car). Within 2.5 m of the car nothing counts that is not 8 cm above it, farther away the limit falls to 3 m
  below it (`RetailShadowFloor`): the casters' bias pushes faces edge-on to the light down, and beside a low part of the car such a texel
  made a hard bright patch.
- `softmarks 4`: who reads the copy besides the ground and the tracks. 1: painted ground next to the car, 2: solid objects
  next to it, 3: all objects of the world that begin within the reach of the shadows (17.5 m), for the opponents on a deck, 4: vehicles and riders
  themselves, dented ones too (no jagged dark patches on tyres and exhaust).
- `shadowmask` (1 in Quality and Performance since 2026-12-29, because without it `landnear 1` made the game wait 0.7 ms for the plants in race 57; with it that wait and the pictures of 163 to 195 ms were gone on the console, 2026-12-29): casters only where a shadow can be seen (`RetailShadowMask`). Of the slice's rectangle
  the camera sees the outline of `softview`, and of that only what lies above the lowest ground within 32 m (less 2 m): below it is nothing that could be in
  the shade. In CR2 this is 0.41 of the slice on average. The depth outside starts as near to the light as can be, so every caster fails the depth test there
  and its texture is not read. The same outline, as planes along the light, leaves out objects, plants and whole tiles of plants whose shadow
  falls beside it. The shadows in the picture stay as they are: five views of CR1 and CR2 without wind are the same with and without. (To compare,
  start `RetailShadowGrid` anew for each view; the texels it keeps from the view before move the shadows' edges.)
- `casterorder` (0: no gain found on the console in CR57, CR20 and CR3, 2026-12-29): trees and bushes go into the map from the light outwards, by plant within a draw and
  by the mean of each draw. What stands behind leaves already drawn then fails the depth test. The map is the same in any order.
- `shadowregion 1`: the scene of the shadow map loads and stores only the rows in use, not all 2048.
- Wet ground (wetness above `drywet`) takes the fast ground shader as well, with the sky's reflection in it. Before it fell back to
  the full shader: one hard read, and beyond the first metres ground without texture.

Instructions of the pixel programs, one hard read / de48ceb1 / now: ground 35 / 49 / 39 (54 with the four reads), with the car's box
44 / 57 / 46 (61); with a decal, de48ceb1 / now, 52 / 42 (58); objects 37 / 52 / 41, next to the car 40 / 54 / 43; tyres 72 / 87 / 76. Every one of
them has one read of a shadow map; the old ground had four. On the console it costs 1.3 ms at its worst place, the deck of CR3, all in the
objects that read the copy ([CONSOLE_TESTING.md](CONSOLE_TESTING.md)).

Tried and dropped: the copy only where casters stand (in races one large object's sphere covers all of it); nine reads with a B-spline (soft, but 117 instructions), a rotated pattern of four (blotchy), the mean height of
the four texels instead of the highest (bright holes, from the same bias). Still with one hard read: grass, bushes and trees.
`grasssoft 1` (on in Quality since 2026-12-28, off in Performance, where it is not measured; only with `softwide`; 2: bushes and trees too) lets grass read the blurred copy: 42 instructions instead of 38, five
programs more (four pixel halves, one vertex half), always in the list of the prebuilt ones. In a picture of CR58 grass covers up to a fifth of the screen; expected 0.15 ms there, 0.3 ms with the full
grass of Quality. The console's pairs in Quality disagree: 0.7 to 2 ms in CR58 (the plain runs drifted too), about 0 in the next wave.
`farslice` does not go together with `softwide`: the copy holds slice 0 alone.

In emulator mode objects with a reflection now take their fast pair as well (the cube map as a strip), as on the console; before, Vita3K showed them
with the full shader.

**Puddles, looked at with this (2026-12-27).** The straight edges of "water" in CR47 were the full shader's plain wet ground, not water. The
real puddles of Performance and Quality have a smoother outline than the original, whose shader reads how deep the water is; the cheap one
cannot. Tried: the depth in the vertex alpha. The outline became harder, not closer, so it was dropped.

## Weather of the races (`race_weather.h`)

Read in the original; test over all 72 races and 190 challenges: `tests/race_weather_test.cpp` (`--table` prints them).

- **Texts** (0x005759C0). `AddMissionParam` in `hubinfos.tsc` has a weather for the start and one for the finish, `C#30_R#0_W#40` with the fog
  behind it. `C` cloud, `R` rain, `S` snow, `W` wind (1 is 27 m/s), `G` wetness of the ground, in percent; no text of the game has a
  `G`. `SUN` is cloud, rain, snow and wind 0, `TOR` in the first text a tornado. The fog goes from 0 to 1, -1 leaves it open.
- **An amount counts only with both ends given** (0x00575E2C). CR47 says rain only at the finish, so it has the rain of the place, about .2.
- **The bits of `EMD_SetWeatherScenario` count for nothing.** The scripts of the races have them (rain, cloud, no wind, tornado), and 0x00631BD0
  would read them, but the command only returns 1 in the shipped game (0x00551F50). In the memory of the running game they are 0 for all 265 races,
  and its amounts are those of `--table` for all 262 with a line (28 December). Until then the port obeyed them: CR47 lay in a downpour with
  thick blue haze, 40 career races had no wind, and CR55 had a tornado.
- **What stays open** comes from the weather maps of the world, by the place (below); fog is then at least 0.4 of the rain or snow. In the
  career that is the clouds of CR5, CR10 and CR11, the rain of 40 races and the wind of 41.
- **Wetness** of the ground is the amount of rain (0x005B9668). How much grip goes, up to the value of the preset
  `RainStorm`, is our own.

**On the way** (0x00632250). In a race both go from the values of the start to those of the finish, by the square of the straight way from
the start as a share of that to the finish, up to 1. Half of the straight way is a quarter of the change, and driving back takes the weather
back, but not the hour. Snow keeps the amount of the start. A circuit, whose finish is its start, keeps the weather of the start; so does
the race film after the finish. 45 career races name two hours, up to 2 h 40 apart;
five of them are circuits.

**The headlights** go on at 17:30 and off at 6:30 as in the original. With `headdusk 0` their beams light nothing while the sun is up and come in
between 21:30 and 21:45, as on the PC (VEHICLE_EFFECTS.md); with more they fade over six minutes of the clock at the switch (`HeadlightSwitchShare`, our own). The light itself moves without steps except at 6:00 and 22:00, where sun and moon change sides: 25 to 41 % at
once on the ground and on walls, in the original's rules too (0x00780920). Of the races only one challenge passes 22:00 and one raid 6:00.

A weather chosen in Options > WEATHER stays in place of all this, its hour too. The race editor's weather and hour stand still. Free ride has the weather of the place;
until 1.0 camps had one of four presets by their number, and races one of seven by a scrambled number.

## The weather maps (`SampleWeatherMaps`)

Five grids of `USA1.DPC` like the height map (0x005B89E0): slot 21 wind (0x006B4BB0), 22 fog (0x005B9E50), 23 rain and snow (0x005BA530),
24 clouds (0x005BAC10); 16, humidity (0x004573E0), is not used. They stand still in time and go by the place of the camera. By its height
what falls is rain up to 2300 m, none from 2700 m on; snow is full from 2700 m to 6000 m.
Fog, rain and snow, and clouds count as (map - .1) x 1.25, 0..1 (0x005BA459, 0x005BAB39, 0x005BB219); wind and humidity as they are.

- Free ride takes everything from them, a race what its texts and bits leave open. One lookup in each of the four per frame; no steps while
  driving: anywhere on the map an amount changes by at most 0.006 in 2 m.
- Most of the land is dry: rain above 0.3 on 3 % of it. There is some fog on 20 % and more than .3 on 2 %; clouds are full on 4 %.
  Of the 39 career races with open rain most stay dry; most of all falls in CR28 (1.0 half way), CR44 (0.83), CR68 (0.63),
  CR43 (0.53 at the start) and CR21 (0.40); no race with open snow gets any.
- `weathermap 0` takes clear weather in their place. In pose lists `time <hour> 7` gives the weather of the place, `time <hour>` stays clear.
- **Wind** (`weather_wind.h`, `windturn` 1; 0: one steady direction as before). Its direction goes by the place of the vehicle (0x005B8330): each corner of
  a grid of 1000 m has an angle of its own, and between them it turns evenly. The original cuts places to whole numbers towards 0, which makes
  the wind jump at the borders of cells west and north of the middle of the world; the port rounds down. A tornado adds a tenth of a wind around
  itself, up to 27 m/s, less with the distance up to 3000 m. **Gusts** (0x005B8680): in every step of 1/60 s without one, one begins with a chance of
  .4 %; it multiplies the wind by .5 to 1.8 for 1 to 5 s and never beyond 27 m/s (Param 5460 to 5466). Rain, snow, mist and smoke take this wind;
  the sound goes by the strength without gusts. The weathers under Options > WEATHER keep their steady breeze.
  The map has wind in small patches only, up to about .25 (7 m/s); the first camp, Mount Rainier, Crater Lake and Sand Dunes have none, so their
  smoke rises straight as before. 13 career races order 25 to 100 % (CR2, 3, 8, 9, 15, 21, 32, 36, 41, 50, 54, 65, 67).

### How thick the fog is (`weatherfix`; 2026-12-28)

With the weather of the place the port laid thick blue fog over the burnt forest of Valley 2 and even over the start of CR13, and the picture turned
dark. The PC shows next to none there. The amounts were right in kind; three steps on their way to the haze were wrong or missing:

- **The curve.** The air near the ground (C_SCATTERCONSTANTS2.y) is .7 + 500 x fog^4. 0x006409D0 puts fog^8 where the fog was, for the light of the
  clouds, and then takes the root of that value, not of the fog (0x00640AB3). The port had read it as the root of the fog. Running the
  machine code of the function gives the same numbers (`TestFogAir` in `tests/retail_light_test.cpp`).

  | fog | .03 | .09 | .17 | .4 | .5 | .8 | 1 |
  |---|---|---|---|---|---|---|---|
  | original, port now | 0.7 | 0.7 | 1.1 | 13.5 | 32 | 206 | 501 |
  | port before | 92 | 151 | 208 | 317 | 354 | 448 | 501 |

- **The map** begins at a tenth (above): the lay-by of Valley 2 has .09 and not .17, the start of CR13 none.
- **Rain and snow** bring fog of at least half their amount to the haze (0x005BBEE6). The amount that dust, smoke and lightning read is not raised.

Nothing in the original waits or fades: the amounts are those of the camera's place in every picture, in free ride and, where the race says nothing, in
races. `time <hour> 7` in a list sets the same state as free ride.

What follows: fog of .1 to .3, which many races order, is hardly to be seen; CR9 (.8), CR27 (.7), CR30 (.65), CR42 (.6) and CR72 (.9) stay foggy. Three
hundredths of a thing's own colour come through at 9.5 km with a fog of .1, 3.4 km with .4, 930 m with .6, 320 m with .8; before it was 405, 210, 171 and
151 m. Performance leaves out plants behind that (`hazereach`), so in races with thin fog it draws again the trees that the old fog hid:
after 16 s of the race 3,529 plant triangles became 5,625 in CR56, 3,375 became 4,925 in CR47, 3,112 became 4,130 in CR30 and 3,357 became 3,525 in CR24, with one
or two draws more. The console has not measured it yet. No other shader and no work more a vertex or pixel. `weatherfix 0` is the picture before.

Mean colour of the whole picture at 10:41 with the weather of the place (Vita3K; Quality and Performance with the exposure of `emulator_exposure.py`):

| place | PC | before (Original) | Original | Quality | Performance |
|---|---|---|---|---|---|
| lay-by, Valley 2 | 91/81/65 | 75/80/82 | 82/75/66 | 80/74/66 | 81/76/67 |
| Valley 2 | 89/77/64 | 67/68/74 | 83/73/64 | 85/75/67 | 84/74/66 |
| Crater of the Moon | 110/97/81 | 84/86/88 | 104/91/78 | 102/90/78 | 102/90/76 |
| Mountain 2 | 83/78/63 | 67/72/81 | 80/75/61 | 80/76/63 | 81/76/63 |
| CR13 | 107/108/93 | 88/95/97 | 106/107/94 | 89/92/84 | 90/93/85 |
| CR38 | 102/104/88 | 101/100/83 | 99/101/85 | 94/97/83 | 94/97/83 |

Near and in the storms of CR54 the pictures at 60 m and inside are as before. The meter needed no change: it had turned the picture down for the bright fog.

## Falling snow (`snow_tank.cpp`)

The original's (`SpecialEffectsSnowTank_G`, 0x005DFBD0): 12,000 flakes x amount, in a box of 34 m that goes with the camera, moved by
`snow.vhl:vh_snow` alone and drawn with `sfx.phl:ph_sfxBase`. It falls wherever the weather has snow; no roof, tunnel or menu stops it, in
the original neither. `snowflakes` N draws fewer (12000; read when it first snows), `fxoff 8` none. In the career it snows in CR27 and CR72,
in free ride above 2300 m where the map has it. Param 5010 to 5017 describe
large puffs of snow over the ground, but the original never shows them: its emitter (0x005DFBD0) waits for a command that nothing gives (slot 0x20,
0x004C56E0), 0x005E0240 only moves puffs that exist, and nothing reads 5018, 5020 to 5022, 5024 and 5025.

## Falling rain (`rain_tank.cpp`)

The original's, wherever and as long as the weather has rain; no roof, tunnel or menu stops it, in the original neither.

- **Drops** (`SpecialEffectsRainTank_G`, 0x005E1CB0): 12,288 x amount, 6 m long, 6 to 8 cm wide, a tenth opaque, in a box of 60 m whose middle is
  40 m ahead of the camera. They fall 3 half boxes a second and lean with 0.3 of the wind and against a tenth of the vehicle's smoothed
  velocity, together at most 5. Moved by `rain.vhl:vh_rain` alone, from a buffer filled once; picture 50 of `FX_ATLAS_0`.
- **Splashes** (`SpecialEffectsSplashTank_G`, 0x005E10E0): 1024 x amount, 16 cm, 16 pictures in 0.25 s (`FX_SPLASH`, `vh_splash`), 0.2 m above the
  terrain within 20 m of the vehicle to each side. Up to 32 a step go to the next of 3072 places; one farther than 20 m from the vehicle is chosen anew.
  On a bridge they lie on the ground below, as in the original.
- **Both** are drawn with `sfx.phl:ph_sfxBase`, which lights nothing: at night the drops are as bright as by day before the exposure, and the
  beams of the headlights do not show on them.
- **Our own:** the pictures of the splashes are spread evenly for any amount; the original's of light rain are all at about the same one.
- `raindrops` N and `rainsplashes` N draw fewer (12288 and 1024, read when it first rains), `fxoff 8` none. All modes draw the full number until
  the console has been measured.
- **Mist** (0x005E1920, 0x005E1CB0; Param 5050 to 5063): at a full amount of rain only every .2 to 3 s four puffs begin around the vehicle, 28 to
  42 m away and 25 m up. They grow from 20 to 80 m and more, fall with 12 to 16 m/s and the wind, and fade in and out in 1 to 1.8 s, at most three
  tenths opaque: sheets of rain that sweep through the picture. Picture 0x2E of `FX_ATLAS_0`, `sfx.vhl:vh_billboard` and
  `sfx.phl:ph_billboard` (pass 30), unlit like the drops. `rainmist` N: puffs at once, 4 in Original, 2 in Quality, 0 (none) in Performance.
  With the original's values they are faint: at -17361/56641 they take 3 to 6 of about 96 levels from the sky at 14:00 and at most 3 at 23:00.

## What the wind carries (`wind_tank.cpp`)

The original's, from the wind of the place or the race with its gusts and nothing else. Before 28 December the port had none of it.

- **How much** (0x005BBCB0): x is the wind over 27 m/s (Param 5460). Below .3 leaves alone, x / .3 of them. From .3 to .6 branches too, (x - .3) / .7 of
  them, and that much fewer leaves. From .6 on branches alone, (x - .6) x 2.5 of them: in the original too they begin again at none there.
- **Leaves** (`SpecialEffectsWindTank_G`, 0x005E4560 to 0x005E4A30; Param 5270 to 5276): 256 of 0.3 m, **branches and rubbish**
  (`SpecialEffectsTornadoDebris_G`, 0x005E71A0 to 0x005E7590; Param 5500 to 5506): 512 of 0.5 m. Both lie in a box of 140 m whose middle is 70 m
  ahead of the camera, moved by `wind.vhl:vh_wind` and `vh_debris` from one buffer filled once, passes 25 and 26. They go along the wind at a pace that follows
  the player's speed, not the wind's: leaves 6 to 42 m/s, branches 210 to 420. Leaves thin out from 35 m above the ground on.
- **Dust** (0x005E4D00; Param 5400 to 5419), above 10 m/s of wind: every .8 to 1.5 s and more 4 to 12 puffs of 14 to 24 m, a tenth to a fifth opaque, that
  live 2 s and pass the camera halfway, 10 m ahead and up to 30 m to the side. Picture 0x2F of `FX_ATLAS_0`, pass 12 (`ph_soft_large`): the
  original makes a puff thicker the farther the picture behind it is, full from 50 m on (`sfxGetAlphaValueForSoftParticle` with 1 / 50), so it is gone where it
  meets something.
- **That fade in the port:** the program reads the depth of the scene, which is still in the tiles while the port draws the dust. A smaller
  picture gets far everywhere, and at 100 % memory holds nothing of this picture (in Vita3K it acted like far, too), so until 29 December a puff was as thick at the ground as above it and ended there in a line (first
  seen in CR3). Now `FillWindDust` does it for the ground and the program always gets far: each puff is cut into 5 columns of up to 4 pieces that begin
  where the puff meets the ground, at nothing, and have the original's thickness where the ground seen through them is 0, 5, 18 and 50 m behind. What lies under
  the ground and the empty corners of the picture are no longer drawn. No shader changed. The heights come from a lattice of 2 to 16 m at fixed
  places, which `retail_ground.h` keeps: about 3 new ones a picture, at most about 100 when a gust brings all its puffs at once (counted on the Mac). **Left:** only
  the ground counts, so the dust still ends hard at a building, a bridge or a vehicle that stands in it.
- `winddust` N: one puff in place of N, as thick as they together; 1 in Original, 2 in Quality, 3 in Performance, 0 none. `fxoff 8` draws nothing of it.

Thirteen career races order a wind of a quarter or more: CR2, 3, 8, 9, 15, 21, 32, 36, 41, 50, 54, 65 and 67. Not measured on the console.

## Lightning (`lightning.cpp`)

The original's (`SpecialEffectsSuperCell_G`, 0x005E32A0), wherever and as long as the clouds are full (amount 0.95 or more, on the map .86): in CR3, CR9, CR11, CR15,
CR33, CR36, CR59, CR64, CR65 and CR72, some of them only towards the finish, and in free ride where the map of the clouds has it.

- **Strikes** come every 0 to 5 s (Param 5231). Each makes two bolts (0x005E2D40), 850 to 4250 m from the camera on any side, from the land there to
  600 m above the camera, 0.9 times as wide as high. One kind of bolt in four stays inside the clouds and is not drawn.
- **A bolt** is one of the first three pictures of `ECLAIR01` (the original never picks the fourth), added to the picture for 0.5 to 1.2 s, the last
  0.3 s fading. Fog takes the blurred form of the picture. Hills hide it. `sfx.vhl:vh_lightning` and `sfx.phl:ph_lightning`, pass 23.
- **The flash:** white over the whole picture, display included, for one picture, when the last bolt of the strike is ahead and nearer than 3 km.
  0.45 x (1 - distance / 3000), which the way the original draws rectangles squares: a tenth at most.
- **Thunder** starts in the same moment at the place of the last bolt, as in the original: no delay for the distance. The strikes are made in one place,
  for picture and sound.
- **Cost:** nothing without a strike. While a bolt ahead is alive one draw of up to 16 quads a bolt, cut to what is lit in the picture (a fifth to four
  fifths of its area); the flash is one full-screen rectangle in one picture. 350 KB of texture and 16 KB of vertices for each of three sets, loaded at the start.
- `lightning` 0: only thunder; 1 (standard); 2: no flash; 3: the flash stays, for pictures. `fxoff 4` also leaves it out.
- **Differs:** in the original the bolts, those inside the clouds too, light up single clouds near them (`vh_cloud`); the port has no such clouds.
  No picture of lightning on the PC was at hand to compare with.

## The haze of a vehicle from its middle (`carhaze`; 2026-12-28)

`object_haze.h`, `tests/object_haze_test.cpp`; 4 in Performance and Quality since 2026-12-29, measured on the console: 0.6 to 1.3 ms less of the chip for about 0.4 ms of the processor. Original has 0. More than half of the 190 to 220 instructions of a
vehicle's vertex are the haze between it and the camera (`scatteringbase`). In place of that the fast shaders can take six rows of constants per
vehicle: extinction and in-scattering as an affine function of the place, from the haze at the vehicle's middle and its slope along
three axes. All parts and the rider share them, so no seams appear between body, wheels, glass and rider. One value without
a slope would save 20 instructions more and be about twice as far off in clear air.

- **The number is the largest error allowed**, in steps of 255 on the screen after the tone curve at the exposure of the picture. It is estimated
  for every vehicle in every picture, at the middle, the six sides and the eight corners of its box. A vehicle above it keeps the formula.
- **No going to and fro:** a vehicle takes the constants below three quarters of the limit and keeps them up to the limit.
- **Fog:** the air is so thick there (half of the light after 40 m with fog 0.15) that near vehicles are always above the limit, far ones are not.
- Parts that came off keep the formula: they lie somewhere else.

## Thinner haze over dry land (`hazemap`; 2026-12-28)

The haze has two parts, one of them by the humidity of the place: C_SCATTERCONSTANTS of index 8 is 5 x (humidity + 1) (0x00640ADC). Humidity
is twice the map of slot 2 at the camera (0x004DDE20), clamped to 0..1, and at least the rain and the snow (0x005BBF62 to 0x005BBFB7). The port took 1
everywhere, the value of the first camp. 38 % of the map lies below a half: the map has 0.00 at the salt lake and the Sand Dunes, 0.11 at the Grand Canyon,
and 0.85 to 1.00 at Crater Lake, Mount Rainier, CR1 and CR2, where nothing changes. In the driest land this part of the haze was twice too thick.
One sees it in the sky only: a little darker by day (Sand Dunes 105/101/97 before, 98/96/96 now), and at 21:00 the sun over the Sand Dunes is a clear
disc again, as on the PC; the ground stays the same. `hazemap 0` is the haze as before. No other shader and no more work for the graphics.

## The clock (`DayClock`)

- **Speed** (0x005B89E0): 8:00 at the start of the game plus the running time x 96 (`Param/pp001.tsc`, 371). A day is 15 minutes, 5 minutes are
  8 hours, the night from 22:00 to 6:00 lasts 5 minutes. The factor was also read from the running PC game; it was not timed on the screen.
- **When it runs.** The running time is added up once per picture in 0x005573F0, unless the program is paused (byte 4 of the game's object, set
  by 0x0068AD70 among others: films, change of level). So it stands in the pause menu and while loading, and goes on in a race, which hides it behind its own hour.
- **Set again.** The menu of a camp shows 20:00 (a PC picture of the first camp agrees with the port at 20:00, not at 8:00) and gives the time back when it closes (0x0046ABD0, 0x0046AC80); the film of a new zone
  sets the running time to 43,200 s, 8:00 again (0x00481E40), in the port the first arrival at its camp. The loops of the traffic go by the
  same running time (`docs/VEHICLE_DYNAMICS.md`). The save has no clock: it begins at 8:00 with every start.
- **Port.** `dayclock` 0 stands at 13:30 as before, 1 (default) runs when somebody plays, 2 in play lists too; automated runs and reference views
  have none. `camphour -1` shows a camp at the hour of the clock. A race that is left goes back to the clock's hour behind a short black screen.

## Not ported

The mist on the way in CR2: on the PC it comes and goes at the same spot (four pictures, 2026-12-28). What draws it is not known;
`SandTornado` (0x005EBAE0) looks like it, but nothing calls it.

The presets of `weather_daylight.cpp` (Options > WEATHER, race editor) have
amounts of our own except for `Clear`, the weather of the trace.
The speed law of the radial blur is a line through one traced sample.
