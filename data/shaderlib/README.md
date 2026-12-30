# Shader tables

The game on the PS Vita reads these two tables next to the shader source files of your own copy of FUEL. They say
which programs to build from those files. They hold no shader code: only file names, function names, names of
switches and numbers.

| File | Lines | One line is |
|---|---|---|
| `requests.tsv` | 2,960 | `VS` or `PS`, shader file, function, switches: one program to compile |
| `techniques.tsv` | 17,093 | a drawing variant of the renderer: shader number, kind, flags, vertex layout and, per pass, the pair of lines of `requests.tsv` |

Where they come from: the PC program builds this list itself when it starts. The function that does so was run in an
x86 emulator, outside this repository (with the decompilation of
[widberg/FUELDecompilation](https://github.com/widberg/FUELDecompilation)), and its output written down; switches that the
game's shader files never test were dropped. `tools/stage_shader_data.py` turns the raw lists into these two files.

They are facts taken from the game's program, not the authors' own text. The compiled
programs themselves are not here: they are compiled on
your console, by Sony's compiler, from your copy of the game.
