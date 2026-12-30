# After 1.0: additional platforms and new maps

There is no version 1.1 for the PS Vita release: everything for Vita goes into 1.0 (decided 27 December 2026). The ideas below are projects of their own for afterwards under the cross-platform **OpenFUEL** name (`https://github.com/marcolaux/openfuel`).

---

## 0. Additional Platforms (Windows, Linux, macOS, and potentially Nintendo 3DS)

Because the simulation, `.DPC` loaders, terrain/road/vegetation builders, physics (`IT_Dyn_VehicleMove_G`), UI parser and audio mixer are already portable C++17 separated behind `RendererZBase`, OpenFUEL can target additional platforms beyond PlayStation Vita (GXM):

- **Desktop (Windows, Linux, macOS):** native windowing/input + GPU backend (Vulkan / Metal / OpenGL / D3D) implementing `RendererZBase`, removing Vita memory/resolution limits while preserving retail parity and existing host tests.
- **Nintendo 3DS (exploratory):** Citro3D (`PICA200`) fixed-function/shader backend with aggressive geometry/texture streaming budgets scaled to New 3DS memory and 400×240 / 800×240 screen resolution.

---

## 1. Complete New & Additional Map Expansion (Camps, Free Roam, Races & Discoveries)

Build a brand-new standalone open-world map (up to the full `140 x 140 km` `GenWorld_Z` span, or a tighter island/regional map) selectable **alongside** `USA1` as an additional campaign, complete with camps, career & challenge races, AI/traffic, vistas, liveries, Doppler trucks, Mavericks, and fuel barrels.

### Why it fits the engine cleanly
FUEL does not bake static terrain meshes, vegetation instances, or point-to-point AI navmeshes into world archives (and retail already ships secondary standalone worlds such as `WORLD/CHALGE1.DPC` via `AddLevel` / `AddStreamLevel`):
- **Terrain carving & driving surfaces (`src/retail_ground*.cpp`):** Road polylines automatically smooth their longitudinal height profile, carve embankments/ditches, lay road decals, and evaluate all 18 `SP_*` surface grip mixes and puddles.
- **Vegetation (`src/retail_vegetation.cpp`, `docs/VEGETATION.md`):** Trees, bushes, grass tufts, and trunk colliders grow deterministically at runtime from the biome grids, slope, road clearance, and race/POI clearings, reusing existing plant templates from `USA1.DPC` / `SHARED.DPC`.
- **Props, job sites & fuel barrels (`src/retail_automesh.cpp`, `src/retail_props.cpp`, `docs/PROPS.md`):** Automatically scattered across cells, roadsides, and generated lay-bys/job sites (`SiteCandidate`) from plain-text `AutoMesh.txt` / `RoadMesh.txt` rules.
- **AI racing lines (`src/retail_race_route.cpp`):** `IAPathBlockManager` routes AI drivers gate-to-gate directly over the `GwRoad_Z` road and off-road trail (`types 0..3`) network; `SplineGraph_Z` track borders are only needed for closed circuits.

### Offline map compiler (`tools/build_world_dpc`)
We already have verified decoders for every required record (`include/fuelgx/dpc_loader.h`, `world_terrain.h`, `world_scene.h`, `world_streaming.h`, `race_rtc.h`); the offline builder needs the inverse writers:
1. **Landscape & Biomes (`GenWorld_Z` + `Binary_Z`):** Format-6 4x4 dictionary-delta encoder compiling 16-bit height PNG/GeoTIFF + biome/cliff/mesa/plain/site/occlusion masks into the 31 `GenWorld_Z` binary slots, plus lake cell bitmasks and `"GenWorld Colors"` `UserDefine_Z` palette text.
2. **Roads & Trails (`GwRoad_Z`):** Vector curve importer (GeoJSON / OSM / SVG / Blender curves) packing 20-bit quarter-meter `(x, z)` polylines tagged with road types `0..18`.
3. **Camps & Placed Landmarks (`FlatPlace` + `World_Z`):**
   - `0x83`-byte `FlatPlace` terrain-leveling pads under camps and landmarks.
   - `World_Z` + `Node_Z` hierarchy (`DisplaySEAD` / `CollideSEAD` spatial grids, `CAMERA_HUB` / `TARGET_HUB` camp vista poses, `START1` / `END1` spawns) cross-linking existing lodges, tents, flags, smoke emitters, bridges, and textures by `linkId` from `SHARED.DPC` + `USA1.DPC` (with optional custom glTF/OBJ -> `Mesh_Z` import later).
4. **Races, Challenges & Open-World Gameplay (`.tsc` + `trtext`):**
   - Plain-text `EMD_Begin .. EMD_End` courses (or an in-game waypoint recorder) supporting all 7 rule modes (`CareerCheckpoint`, `CircuitRace`, `Raid`, `TimeTrial`, `CheckpointTimer`, `KnockOut`, `SeekAndDestroy`, `HelicoChase`).
   - Companion `hubinfos.tsc` (`SetHubTargetInfos`, `AddHubCareerRaces`, `AddHubCHallengeRaces`, `AddMissionParam`, `AddMissionTime`, `AddMissionFuel`, `AddMissionNeededVehicle`, `AddHubTrafficVehicle`), `poi.tsc` (`AddTypePointOfInterest` for heliports/vistas), and localization IDs.
5. **BigFile & `StreamIndex_Z` Packer (`.DPC`):**
   - 2048-byte sector-aligned `.DPC` block writer + `+0x720` `StreamIndex_Z` table. `.DPC` natively supports `compressedSize = 0` uncompressed object bodies, so `UnPack_Z` RS compression is optional for first builds.

### Runtime support in OpenFUEL (to keep `USA1` intact)
- **World / Expansion Selector:** Menu option to switch between `USA1` and installed custom maps (`WORLD/<MAP>.DPC` + `GameTsc/<MAP>/*.tsc` + custom 2D overview map bitmap).
- **Separate Save Namespace:** Per-map `'FSV1'` profile file (`profile_<map>.sav`) or expansion sub-block so `USA1`'s 19-camp / 216-star / POI bitmasks remain untouched while vehicle ownership can optionally carry over.
