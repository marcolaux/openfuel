# How FUEL got onto a PS Vita

The story of this port for readers who like to see how such a thing is made. No programming needed. The wrong turns are in.

All of it happened from 20 December 2026 on, with a lot of help from AI coding tools. Pictures are screenshots of the port itself.

1. [A renderer written down again](01-renderer.md)
2. [The first triangle](02-first-triangle.md)
3. [Shaders](03-shaders.md)
4. [The world](04-world.md)
5. [Vehicles](05-vehicles.md)
6. [Menus](06-menus.md)
7. [Sound](07-sound.md)
8. [Holding it against the PC](08-comparison.md)
9. [Speed on the console](09-speed.md)
10. [Now](10-now.md) (to be continued)

## Keeping this current

Whoever changes something a page describes changes the page in the same commit; new events go to [Now](10-now.md), and
when that page grows long, a part of it becomes a chapter of its own. Keep the project website (`../../site/`, including
new history entries in `../../site/posts.md` rebuilt via `python3 tools/build_site.py`) current in the same commit. Every
statement has a source in the repository (the
pages under `docs/`, the history) or in the recorded runs; what cannot be backed is left out. Pictures are screenshots of
the running port in `docs/images/`, at most about 200 KB each.
