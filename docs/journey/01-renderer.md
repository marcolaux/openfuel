# 1. A renderer written down again

[Contents](README.md) · [Next](02-first-triangle.md)

FUEL exists as a program for Windows, the Xbox 360 and the PlayStation 3. Its makers never released the source code, and
there is no version for the PS Vita. A port therefore cannot be a matter of compiling the game again: someone has to
write a new program that understands the game's files and behaves like the original.

The starting point was a separate piece of work on the PC program: its part that draws with Direct3D 9, the "renderer",
had been written down as C++ again, function by function, until its behaviour was known. That is a small part of the
whole. The game has 33,259 functions in 4.5 million bytes of machine code, and source existed for 2,954 of them, 4.7% of
the bytes.

This project began on 20 December 2026 with the question how the same renderer would look on the Vita's graphics
interface, GXM. The engine asks its renderer for 86 things (draw this, set that); the port implements the same list.

So the port is not the original program moved over. The engine around the renderer, the vehicle physics, the menus and
much more were written new for it, following what the PC program and its files show.

Sources: [design](../DESIGN.md), [renderer back end](../BACKEND.md).
