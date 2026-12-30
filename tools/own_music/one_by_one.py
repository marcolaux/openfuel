"""What does the cut for the game cost? The approved race with ONE thing changed at a time. one_by_one.py APPROVED.pickle STEMS.pickle OUT_FOLDER motor WHAT

    none     nothing: the approved race itself
    notes    the tune from single notes
    bars     riff, bass, drums and picks bar by bar
    aside    the riff does not step back for the tune
    bare     no tape and no limiter over the finished race
    coded    every recording through the ADPCM of the pack"""
from __future__ import annotations

import pickle
import sys
from pathlib import Path

import numpy as np
import soundfile as sf
from scipy import signal

import cells
import grind
import live
from band import RATE, compose, place, race
from endless import EARLY
from live import loud
from play import pitch
from small import WORD, bars_of, put


def swapped(P, key, x, dry):
    """The same two bars, put together from the takes of cells.py, as loud as before."""
    kind, bar, out = key[0], P.bar, np.zeros_like(x)

    def same(a, seconds):                                   # Never heard in this race, so nobody has recorded it: stays as it was
        i = int(a * RATE)
        return x[i: i + int((EARLY + seconds) * RATE)]

    if kind in P.tune_voices:
        for w in key[1].split():
            m = WORD.fullmatch(w)
            y = dry.get(("note", (kind, pitch(m[2]))))
            if y is None:
                put(out, same(float(m[1]) * bar / 4, float(m[4]) * bar / 4), float(m[1]) * bar / 4)
                continue
            k = int((EARLY + float(m[4]) * bar / 4) * RATE)
            y = y[: k + int(cells.NOTE * RATE)].copy()
            y[k:] *= np.linspace(1, 0, max(0, len(y) - k))[:, None] ** 1.5
            put(out, y, float(m[1]) * bar / 4, (int(m[7]) / 88) ** 1.2)
    else:
        crash = []
        if kind == "ring":
            parts = cells.ring_bars(key[1])
        elif kind.startswith("drums"):
            parts, crash = cells.drum_bars(key[1])
        else:
            parts = bars_of(key[1])
        for i, c in enumerate(parts):
            if c:
                put(out, dry[kind, c] if (kind, c) in dry else same(i * bar, bar), i * bar)
        for t, v in crash:
            put(out, dry["crash", ()], t / 48 * bar, (v / 9) ** 1.2)
    a = slice(int(EARLY * RATE), int((EARLY + 2 * bar) * RATE))
    return out * (loud(x[a]) / loud(out[a]))


def main():
    got, dry = (pickle.loads(Path(p).read_bytes()) for p in sys.argv[1:3])
    folder, word, what = Path(sys.argv[3]), sys.argv[4], sys.argv[5]
    P = grind.character(word)
    s = compose(P, f"{word} evening 1", set())
    notes = place(P, s, word)
    for t, x, a, b in s["phrases"]:
        key = (x.kind, x.text)
        tune = x.kind in P.tune_voices
        if x.kind != "hum" and (what == "notes" and tune or what == "bars" and not tune) and not isinstance(got[key], tuple):
            got[key] = (swapped(P, key, got[key], dry),)
    got = {k: v[0] if isinstance(v, tuple) else v for k, v in got.items()}
    if what == "coded":
        from band import needs
        got = {k: signal.resample_poly(cells.coded(got[k]), 3, 2, axis=0).astype(np.float32) for k in needs(P, s, notes)}
    if what == "bare":
        live.tape, live.tame = (lambda x, d=0: x), (lambda x, t=0: x)
    sf.write(folder / f"{word}-{what}.wav", race(P, s, notes, got, aside=0.0 if what == "aside" else 0.27), 32000)


if __name__ == "__main__":
    main()
