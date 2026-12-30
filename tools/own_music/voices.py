"""On paper: what a race of small.py asks of the console, for several ways of cutting it. voices.py motor [EVENINGS]

    pieces   as small.py has it: riff, bass, drums, picks and tunes apart, single notes played faster or slower
    bars     riff and bass in one recording, drums and picks in whole bars, air and sky in one, every note stored at its own pitch
    band     as bars, and riff, bass and drums of a bar in one recording
    full     as band, and the picks of a bar in it too: what is left beside it is the tune, the sky and now and then a crash
Every layer that sounds counts from its first stroke to the end of its tail."""
from __future__ import annotations

import sys

import numpy as np

import grind
from band import compose
from small import BYTES, WORD, bars_of, channels, halves_of, near
from play import pitch

TAIL = dict(riff=0.4, bass=0.25, drums=0.9, crash=2.2, tune=0.45, ring=0.45, wide=0.8)
TIGHT = TAIL | dict(drums=0.5, crash=1.6)


def events(P, s, way):
    """(begin, end, channels, played at another speed, key of the recording, its whole seconds)"""
    bar, beat, out, line = P.bar, P.bar / 4, {}, {}
    T = TAIL if way == "pieces" else TIGHT
    song, picks = [], []

    def add(t, end, whole, ch, key, other=False):
        out.setdefault((round(t, 2), key), (t, end, ch, other, key, whole))

    for t, x, a, b in s["phrases"]:
        kind = x.kind
        if kind == "hum":
            add(t, b + 0.5, 2 * bar + 0.5, 2, ("hum", x.text))
        elif kind.startswith(("riff", "bass", "drums")):
            layer = kind[:-1]
            if way == "pieces":
                n = 4 if layer == "drums" else 2
                cells, crash = halves_of(x.text) if layer == "drums" else (bars_of(x.text), [])
                src = kind if layer == "drums" else layer + ("3" if kind == "riff3" else "2")
                for i, c in enumerate(cells):
                    u, v = max(a, t + i * 2 * bar / n), min(b, t + (i + 1) * 2 * bar / n)
                    if c and v > u + 0.01:
                        add(u, v + T[layer], 2 * bar / n + T[layer], channels((kind,)), (src, c))
                for c, _ in crash:
                    if a - 0.01 <= t + c / 12 * beat < b:
                        add(t + c / 12 * beat, t + c / 12 * beat + T["crash"], T["crash"], 2, ("crash",))
            else:
                cells = bars_of(x.text) if layer != "drums" else None
                if layer == "drums":
                    h, crash = halves_of(x.text)
                    cells = [(tuple(h[0]), tuple(h[1])), (tuple(h[2]), tuple(h[3]))]
                for i, c in enumerate(cells):
                    u, v = max(a, t + i * bar), min(b, t + (i + 1) * bar)
                    if any(c) and v > u + 0.01:
                        line.setdefault((round(u, 2), round(v, 2)), {})[layer] = (kind[-1], c)
                if layer == "drums":
                    for c, _ in crash:
                        if a - 0.01 <= t + c / 12 * beat < b:
                            add(t + c / 12 * beat, t + c / 12 * beat + T["crash"], T["crash"], 2, ("crash",))
        elif kind == "ring" and way != "pieces":
            for i in range(2):
                u, v = max(a, t + i * bar), min(b, t + (i + 1) * bar)
                words = tuple(w for w in x.text.split() if i * 4 <= float(w.split(":")[0]) < i * 4 + 4)
                if way == "full" and v > u + 0.01 and words:
                    picks.append((round(u, 2), round(v, 2), (i, words, x.gain)))
                elif v > u + 0.01 and words:
                    add(u, v + T["ring"], bar + T["ring"], 2, ("ring", i, words))
        else:
            for w in x.text.split():
                m = WORD.fullmatch(w)
                u, key = t + float(m[1]) * beat, pitch(m[2])
                if a - 0.01 <= u < b - 0.01:
                    if kind == "ring":
                        add(u, u + 2 * beat + 1.4, 2 * beat + 1.4, 2, (kind, near(key)[0]), near(key)[1] != 0)
                    else:
                        note = near(key)[0] if way == "pieces" else key
                        song.append((u, u + float(m[4]) * beat + T["tune"], 4 * beat + 1.4, 2, (kind, note), way == "pieces" and near(key)[1] != 0))
    for u, end, whole, ch, key, other in song:
        add(u, end, whole, ch, key, other)
    for u, v, x in picks:
        if (u, v) in line:
            line[u, v]["ring"] = x
    for (u, v), cell in line.items():
        if way in ("band", "full"):
            add(u, v + T["drums"], bar + T["drums"], 2, ("band", tuple(sorted(cell.items()))))
        else:
            if "riff" in cell or "bass" in cell:
                add(u, v + T["riff"], bar + T["riff"], 2, ("body", cell.get("riff"), cell.get("bass")))
            if "drums" in cell:
                add(u, v + T["drums"], bar + T["drums"], 2, ("drums", cell["drums"]))
    for a, d, c in s["beds"]:
        add(a, a + d + T["wide"], 2 * bar + 3.5, 2, ("sky", c))
        if way == "pieces":
            add(a, a + d + T["wide"], 2 * bar + 3.5, 2, ("air",))
    return list(out.values())


def main():
    word, evenings = sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 10
    P = grind.character(word)
    races = [compose(P, f"{word} evening {e}", set()) for e in range(1, evenings + 1)]
    grid = np.arange(8, 154, 0.05)
    for way in ("pieces", "bars", "band", "full"):
        many, chan, other, begin, close, store, reads, hold = [], [], [], [], [], {}, [], []
        for s in races:
            E = events(P, s, way)
            a, b, c, o = (np.array([e[i] for e in E], float) for i in range(4))
            on = (a[None] <= grid[:, None]) & (grid[:, None] < b[None])
            many.append(on.sum(1)), chan.append(on @ c), other.append(on @ o)
            begin.append(((a[None] >= grid[:, None]) & (a[None] < grid[:, None] + 1)).sum(1))
            close.append(((a[None] >= grid[:, None]) & (a[None] < grid[:, None] + 0.03)).sum(1))
            reads.append((b - a) @ (c * BYTES) / 154)
            size = np.array([e[5] for e in E]) * c * BYTES
            held = (a[None] - 2 * P.bar <= grid[:, None]) & (grid[:, None] < b[None])   # Read whole, two bars before it is heard, once for each recording
            keys = {k: i for i, k in enumerate({e[4] for e in E})}
            who = np.array([keys[e[4]] for e in E])
            total = np.zeros(len(grid))
            for i in range(len(keys)):
                j = who == i
                total += held[:, j].any(1) * size[j].max()
            hold.append(total)
            store |= {e[4]: e[5] * e[2] * BYTES for e in E}
        many, chan, other, begin, close, hold = (np.concatenate(v) for v in (many, chan, other, begin, close, hold))
        f = lambda v: f"mean {v.mean():.1f}, 95 % {np.percentile(v, 95):.0f}, most {v.max():.0f}"
        print(f"{way:7s} at once: {f(many)} | channels: {f(chan)} | other speed: most {other.max():.0f} | begin in a second: {f(begin)}, in one moment {close.max()}")
        print(f"        played {np.mean(reads) / 1000:.0f} KB/s | held if every piece is read whole two bars ahead: {hold.mean() / 2**20:.2f} MiB, most {hold.max() / 2**20:.2f} | recordings for {evenings} evenings: {len(store)}, {sum(store.values()) / 2**20:.0f} MiB")
        kinds = {}
        for k, v in store.items():
            kinds.setdefault(k[0], [0, 0]); kinds[k[0]][0] += 1; kinds[k[0]][1] += v / 2**20
        print("        " + ", ".join(f"{k} {n} ({m:.1f})" for k, (n, m) in sorted(kinds.items(), key=lambda q: -q[1][1])))


if __name__ == "__main__":
    main()
