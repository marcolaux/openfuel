# 2. The first triangle

[Contents](README.md) · [Before](01-renderer.md) · [Next](03-shaders.md)

On 20 December, about half an hour after the first commit, the Vita emulator Vita3K showed this:

![A coloured triangle and two checkerboard squares on a dark background](../images/first-triangle.jpg)

It looks like nothing, and it proves a lot: the graphics chip is set up, textures work, one picture can be drawn into
another, and Sony's shader compiler on the Vita accepts programs written for this project. That compiler is a file,
`libshacccg.suprx`, which belongs to the console's owner and is not part of the project.

The same program ran on a real PS Vita the next morning, with the same colours to the pixel.

A few hours after the triangle came the first 3D models read from the game's own files. Here on the console the next day:

![A blue motorbike and a yellow question mark on a dark blue background](../images/first-model.jpg)

Sources: [build notes](../BUILD.md), [console testing](../CONSOLE_TESTING.md), [progress](../PROGRESS.md).
