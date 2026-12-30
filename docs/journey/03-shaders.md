# 3. Shaders

[Contents](README.md) · [Before](02-first-triangle.md) · [Next](04-world.md)

A shader is a small program that the graphics chip runs for every corner of a model and for every pixel. FUEL brings its
shaders as source text, written for Windows, Xbox 360 and PlayStation 3, and asks for them in 2,960 combinations.

The Vita speaks a different dialect, Cg. A translator was written first in Python and then again in C++ so that the Vita
can run it itself; the two were compared until they gave the same text, byte for byte, for all 1,603 different programs.

## Surprises in Sony's compiler

The console's compiler did not do what one would expect in some places. A smallest-value function with a single number as
first argument silently copied that number into all three places. One kind of texture lookup was read as a shadow test.
The translator now rewrites these cases.

## Two large gains on the console

- Compiling takes about a second per program on the Vita, so the compiled programs are kept. Loading 1,584 of them as
  single files from the memory card took 168 seconds; packed into one file, half a second.
- The game's shaders can throw away single pixels (leaves, fences). On the Vita's chip a shader that *can* do that is
  slow even where it throws away nothing: variants without it were 3 to 66 times faster in a test.

Later, the common things (ground, objects, vehicles) got own, shorter shader programs for the Performance setting. At the
first camp that took the graphics time for one view from 55 to 29 milliseconds.

Sources: [shaders](../SHADERS.md), [translator](../TRANSLATOR.md), [design](../DESIGN.md), [progress](../PROGRESS.md).
