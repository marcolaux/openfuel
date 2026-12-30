# Compiled shader programs

`shadercache.pack` and `shadervariants.pack` (with their list, `index.txt`) are the PS Vita programs the port draws with, compiled ahead of time so
that the console does not have to do it. `./build.sh vpk` checks them against
[release_assets.sha256](../release_assets.sha256) and the version of the program and packs them into the VPK, where the program looks for them
first.

Where they come from: most of them are compiled from the shader source of the PC game FUEL, some wholly from shader source written for this
project. They are not under the
project's licence, as far as they are made from the game's source: that belongs to the game's rights holders (see
[NOTICE](../../NOTICE)).

The folder can be removed. The build still works; the console then compiles the programs itself, which takes hours and
needs `libshacccg.suprx`. With the packs the compiler is not needed (tried on one PS Vita).

They hold the programs of the Performance and Quality settings (1,584 and 6,832, 20.7 MiB), and are made with
`tools/prebuild_shaders.sh` and `tools/make_release_shaders.py` ([docs/SHADERS.md](../../docs/SHADERS.md) 11.11).

The packs are not committed to the development repository; a release contains them.
