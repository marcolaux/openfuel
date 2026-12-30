# D3D9 trace analyzer (`tools/d3d9trace`)

Reads an apitrace capture of the retail PC game and reports, per frame, what the game submits: passes, draws, shader
names, constants by name, textures and camera. Only the source is in git; captures and every output stay outside
(`~/Projects/vita3k/runs/`), because they contain retail data.

## Build and run

```sh
tools/d3d9trace/build.sh /path/outside/git/d3d9trace        # clang++, Homebrew snappy
python3 tools/d3d9trace/shader_names.py CACHE_DIR SHADERLIB NAMES.tsv   # shader hash -> source file, entry, defines
d3d9trace scan   TRACE NAMES.tsv frames.tsv                 # one line per frame: camera, draw counts (~14 s)
d3d9trace report TRACE NAMES.tsv OUTDIR name=frame ...      # reports of chosen frames
d3d9trace mesh   TRACE NAMES.tsv OUT.csv frame draw         # vertices and indices of one draw
d3d9trace meshes TRACE NAMES.tsv OUT.txt frame CATEGORY     # the same for all draws of a category
python3 tools/d3d9trace/analyze.py OUTDIR/south water       # one line per draw of a category
```

Pictures of the intermediate targets come from `d3dretrace` (Windows apitrace, headless in CrossOver):

```sh
python3 tools/d3d9trace/render_targets.py calls OUTDIR calls.txt
d3dretrace --headless -b -m --call-nos -s SNAPSHOTS/s -S @calls.txt TRACE
python3 tools/d3d9trace/render_targets.py collect OUTDIR SNAPSHOTS      # -> OUTDIR/<frame>/targets/
```

## Output

- `<frame>/frame.md`: passes in order with target size and format, clears, viewport, draws and triangles per category.
- `<frame>/draws.jsonl`: one object per draw with shaders, textures, render states that differ from the D3D9 default,
  vertex layout, named constants, and bounds computed by running the vertex shader over the draw's vertices.
- `<frame>/constants.md`, `camera.json`, `events.jsonl`; shared `textures/<hash>.png|.dds` and `shaders/<id>.asm`.

## Things to know

- Matrices are rows for column vectors. `WORLD_MAT` is camera relative: world position = `WORLD_MAT * v + eye`.
- Shadow draws have no `world_bbox`; the shadow camera position is not a shader constant.
- Constants are listed when the shader's constant table declares them. Unused parts of an array may hold stale values.
- Target pictures: d3dretrace writes the RGBA16F targets clamped to 0..1 and sRGB encoded, the single channel R32F
  targets clamped and linear. The 8 bit targets are exact.
- Only calls the game uses are supported; an unhandled call is printed by the tool.
