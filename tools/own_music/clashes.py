"""Notes that rub: a semitone or a minor ninth between two notes that sound together for half a beat or longer, over everything
that plays at one time.   clashes.py DIRECTION"""
import importlib
import sys

import score
from play import NOTE

NAMES = {}
for n, k in NOTE.items():
    NAMES.setdefault(k, n)


def name(k):
    return NAMES[k % 12] + str(k // 12 - 1)


def lines_of(d):
    """{clip: its notes}, from the scores alone."""
    out = {}
    plain, played = score.notes, []

    def listen(text, p, **k):
        got = plain(text, p, **k)
        played.extend((n.beat, n.key, n.length, n.strength, n.way) for n in got)
        return got
    score.notes = listen
    for c, about in d.P.clips.items():
        if about["layer"] != score.DRUMS:
            played.clear()
            d.P.sound(c)
            out[c] = list(played)
    score.notes = plain
    return out


def main():
    d = importlib.import_module(sys.argv[1])
    lines = lines_of(d)
    seen = {}
    every = []
    show = getattr(d, "SHOW", None)
    if show is None:  # Everything over one drone: what the engine may put together, all from bar 1
        show = [(c, 0) for c in lines]
    for c, bar, *_ in show:
        c = c.split("#")[0]
        for b, k, l, v, way in lines.get(c, []):
            every.append((bar * 4 + b, k, 0.3 if way == "stac" else l, c))
    for i, (b, k, l, c) in enumerate(every):
        for b2, k2, l2, c2 in every[i + 1:]:
            both = min(b + l, b2 + l2) - max(b, b2)
            if not hasattr(d, "SHOW") and (d.P.clips[c]["layer"] == d.P.clips[c2]["layer"]) != (c == c2):
                continue
            if both >= 0.5 and abs(k - k2) in (1, 13):
                at = max(b, b2)
                seen.setdefault((c, c2, name(k), name(k2)), []).append((round(at / 4 + 1, 2), round(both, 1)))
    for key, v in sorted(seen.items(), key=lambda q: -sum(x[1] for x in q[1])):
        print("  %s / %s: %s against %s" % key, "at bar", ", ".join(f"{a} ({n} beats)" for a, n in sorted(set(v))[:4]))
    print(sys.argv[1], len(seen), "kinds of rubbing notes")


if __name__ == "__main__":
    main()
