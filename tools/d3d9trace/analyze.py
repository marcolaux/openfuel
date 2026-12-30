#!/usr/bin/env python3
"""Tables from a frame's draws.jsonl: `analyze.py FRAME_DIR [category-prefix] [--main]`.

One line per draw: index, pass, triangles, view depth range, world box centre and size,
vertex buffer and start, shader entries, depth/blend/cull state and textures by sampler.
"""
import json
import sys


def center_size(box):
    lo, hi = box
    return [(a + b) / 2 for a, b in zip(lo, hi)], [b - a for a, b in zip(lo, hi)]


def main():
    frame, prefix = sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else ""
    with open(f"{frame}/draws.jsonl") as f:
        for line in f:
            d = json.loads(line)
            if not d["cat"].startswith(prefix):
                continue
            place = ""
            if d.get("world_bbox"):
                c, s = center_size(d["world_bbox"])
                place = "c=(%.1f %.1f %.1f) s=(%.1f %.1f %.1f)" % (*c, *s)
            z = d.get("view_z") or [0, 0]
            rs = d["rs"]
            tex = " ".join(
                f"{t['s']}:{t['name']}={t.get('hash', '')[:8] or 'pass%s' % t.get('written_by_pass')}"
                f"/{t['size'][0]}x{t['size'][1]}" if isinstance(t.get("size"), list) else
                f"{t['s']}:{t['name']}={t.get('hash', '')[:8] or 'pass%s' % t.get('written_by_pass')}/{t.get('size')}"
                for t in d["tex"])
            vb = d["streams"][0]["vb"] if d.get("streams") else "-"
            print(d["i"], "p%d" % d["pass"], d["cat"], d["prims"], "z=%.1f..%.1f" % tuple(z), place,
                  "vb%s+%s" % (vb, d.get("start", "-")), d["vs"], d["ps"],
                  ",".join(f"{k}={v}" for k, v in rs.items()), tex)


if __name__ == "__main__":
    main()
