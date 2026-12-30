# 4. The world

[Contents](README.md) · [Before](03-shaders.md) · [Next](05-vehicles.md)

FUEL's world is very large and not stored as one model: ground, roads and plants are built from maps and rules while one
drives, and only the surroundings are in memory. The port had to learn those rules.

The first drive in the emulator was on the night of 21 December, the first on a console that afternoon. It looked like
this:

![A vehicle on a road made of dark patches, white ground to the horizon, a green frame as a gate](../images/first-drive.jpg)

White ground, a patchwork road, a flat green frame as a checkpoint: placeholders everywhere, and the game's files only
half understood.

## A world in a mirror

On 22 December the fixed views of the port were compared with the PC version for the first time. The same morning a fix
went in with the line "Fix the mirrored world": the port had been showing the world mirror-imaged. Cameras, steering,
wheel sides, shadows, the display on screen and the maps all had to follow.

## Built the original's way

Stand-ins for the ground were thrown out, and on 22 and 23 December the terrain mesh, its materials, the roads, the
rivers, lakes and puddles, the vegetation and the light were built as the original builds them. One picture of the
result, with the quality setting that exists only for comparing with the PC:

![A buggy at a camp with lorries, banners and hills, seen from behind](../images/world-original.jpg)

At night and at dusk the headlights came later, on 24 December:

![The buggy's headlights on the ground at night, lamps of a camp ahead](../images/night.jpg)

Sources: [progress](../PROGRESS.md), [ground](../GROUND.md), [vegetation](../VEGETATION.md), [lighting](../LIGHTING.md).
