"""One race from small pieces, as the game would have to play it. small.py OUT_FOLDER motor [--count EVENINGS]

grind.py records two bars at a time, one recording for every line, chord, level and tune: a quarter of an hour for one race. Here everything is put together from
    riff, bass   single bars; the quiet version is the loud one through a closed filter
    drums        half bars without cymbal crashes; the crash is one recording for itself
    tunes, picks single notes, one for every three semitones, played a little faster or slower for the notes between
    sky          one wide chord, minor and major, at two pitches; less heat is a closed filter and less volume
    air, fall, hit   one each
The composition stays the same to the note, so that the two versions can be compared by ear."""
from __future__ import annotations

import pickle
import re
import sys
from multiprocessing import get_context
from pathlib import Path

import numpy as np

import band
import grind
import idioms
from band import RATE, Room, compose, cut, needs, place
from endless import EARLY, Brick, name
from fractions import Fraction
from live import loud
from play import pitch
from scipy import signal
from tone import db, eq

BYTES = 32000 * 36 // 64                                    # A second of one channel in the pack (Xbox IMA ADPCM)
STEP = 3                                                    # Semitones from one recorded note to the next
WORD = re.compile(r"([\d.]+):([a-g]b?\d)(\+[a-g]b?\d)?\*(\d+(?:\.\d+)?)(\.?)(.*)!(\d+)(h?)")
SOURCE = {"riff1": "riff2", "bass1": "bass2", "bass3": "bass2"}     # What is the same recording, played otherwise
SHARED = ("note", "sky", "once")                            # Belongs to all races of the band


def bars_of(text):
    """A line of two bars as two single bars, on the grid."""
    out = [[], []]
    for w in text.split():
        t, key, fifth, m, dot, _, v, _ = WORD.fullmatch(w).groups()
        k = round(float(t) * 4)
        out[k // 16].append((k % 16, key, fifth or "", round(float(m), 2), dot, int(v)))
    return [tuple(x) for x in out]


def halves_of(text):
    out, crash = [[] for _ in range(4)], []
    for w in text.split():
        t, k, v = w.split(":")
        t = int(t)
        crash.append((t, int(v))) if k == "crash" else out[t // 24].append((t % 24, k, int(v)))
    return [tuple(x) for x in out], crash


def near(key, low=0):
    """The recorded note for a key, and how many semitones are missing."""
    base = (key + 1) // STEP * STEP
    return base, key - base


def pieces(P, key):
    """What has to be recorded for one recording of band.py."""
    kind, text = key
    if kind == "drum":
        return {("crash", "crash")} if text.startswith("crash") else {("stroke", text)}
    if "@" in kind:
        k = kind.split("@")[0]
        return {("once", k)} if not k.startswith("sky") else {("sky",) + chord(P, text)[:2]}
    if kind.startswith(("riff", "bass")):
        return {(SOURCE.get(kind, kind), b) for b in bars_of(text) if b}
    if kind.startswith("drums"):
        h, crash = halves_of(text)
        return {(kind, x) for x in h if x} | ({("crash", "crash")} if crash else set())
    if kind == "hum":
        return {("hum", text)}
    return {("note", kind, near(pitch(WORD.fullmatch(w)[2]))[0]) for w in text.split()}


def chord(P, c):
    root, third = (idioms.NAMES.index(n) for n in P.chords[c][:2])
    minor = (third - root) % 12 == 3
    base = min((2, 8), key=lambda b: abs((root - b + 6) % 12 - 6))
    return minor, base, (root - base + 6) % 12 - 6


def record(job):
    """One piece: (key, sound). Starts EARLY before its first beat."""
    word, p = job
    P, bar = idioms.ALL[word], idioms.ALL[word].bar
    kind = p[0]
    if kind == "crash":
        return p, band.blow(P, "crash", 3, 0)
    if kind == "stroke":
        d, f, take = p[1].split("/")
        return p, band.blow(P, d, int(f), take)
    if kind == "once" or kind == "sky":
        k = p[1] if kind == "once" else "sky3"
        to, make, tail = P.layers[f"{k}@cath"]
        if kind == "sky":
            root = idioms.NAMES[p[2]]
            up = lambda n: idioms.NAMES[(p[2] + n) % 12]
            P.chords["one"] = (root, up(3 if p[1] else 4), up(7), up(10 if p[1] else 11))
        x = make(Brick(Room(P, f"small {p}", bar * 3.6 + tail + 0.5), P.tones("one" if kind == "sky" else P.plain[0][0])))
        a = int(bar * RATE)
        x = x * (db(to) / loud(x[a: a + int(2 * bar * RATE)]))
        return p, cut(x, bar - EARLY, (2.5 if kind == "sky" else 2.0) * bar + EARLY, tail)
    if kind == "note":
        to, make, tail = P.phrases[p[1]]
        beats, way = (2.0, "!66") if p[1] == "ring" else (4.0, "<-1~17!88")
        x = make(Room(P, f"small {p}", bar * 2 + tail + 0.6), f"0:{name(p[2])}*{beats}{way}")
        return p, cut(x, bar - EARLY, beats * bar / 4 + EARLY, min(tail, 1.4)) / (np.abs(x).max() + 1e-9)
    to, make, tail = P.phrases[kind]
    if kind == "hum":
        text, n = p[1], 2 * bar
    elif kind.startswith("drums"):
        text, n = " ".join(f"{t}:{k}:{v}" for t, k, v in p[1]), bar / 2
        tail = 0.9
    else:
        text, n = " ".join(f"{t / 4 + (0.018 * np.sin(5.1 * t) if t else 0):.3f}:{k}{f}*{m}{d}!{v}" for t, k, f, m, d, v in p[1]), bar
        tail = 0.45 if kind.startswith("riff") else 0.25
    x = make(Room(P, f"small {p}", bar + n + tail + 0.6), text)
    return p, cut(x, bar - EARLY, n + EARLY, tail)


def stretch(x, semis):
    if not semis:
        return x
    r = Fraction(2 ** (-semis / 12)).limit_denominator(48)
    return signal.resample_poly(x, r.numerator, r.denominator, axis=0).astype(np.float32)


def put(out, x, t, g=1.0):
    a = int(round(t * RATE))
    if a < 0:
        x, a = x[-a:], 0
    n = min(len(x), len(out) - a)
    if n > 0:
        out[a: a + n] += x[:n] * g


def together(P, key, got):
    """What band.py calls one recording, from pieces."""
    kind, text = key
    bar, beat = P.bar, P.bar / 4
    if kind == "drum":
        d, f, _ = text.split("/")
        return got["crash", "crash"] * db(16 * np.log10(band.FORCE[int(f)])) if d == "crash" else got["stroke", text]
    if "@" in kind:
        k = kind.split("@")[0]
        if not k.startswith("sky"):
            return got["once", k]
        minor, base, semis = chord(P, text)
        x = stretch(got["sky", minor, base], semis)
        heat = int(k[3])
        return x if heat == 3 else eq(x, ("low", (0, 900, 1900)[heat])).astype(np.float32) * db((0, -3.5, -2.0)[heat])
    to, _, tail = P.phrases[kind]
    out = np.zeros((int((2 * bar + EARLY + tail) * RATE), 2), np.float32)
    if kind == "hum":
        put(out, got[key], 0)
    elif kind.startswith(("riff", "bass")):
        for i, b in enumerate(bars_of(text)):
            if b:
                put(out, got[SOURCE.get(kind, kind), b], i * bar)
        if kind[-1] == "1":
            out = eq(out, ("low", 1900 if kind == "riff1" else 500)).astype(np.float32)
    elif kind.startswith("drums"):
        h, crash = halves_of(text)
        for i, x in enumerate(h):
            if x:
                put(out, got[kind, x], i * bar / 2)
    else:
        for w in text.split():
            t, note, _, m, _, _, v, _ = WORD.fullmatch(w).groups()
            base, semis = near(pitch(note))
            x = stretch(got["note", kind, base], semis)
            stop = int((EARLY + float(m) * beat + 0.02) * RATE)
            if kind != "ring" and stop < len(x):            # The next note takes over the string; what hangs in the room stays a moment
                x = x[: stop + int(0.45 * RATE)].copy()
                x[stop:] *= np.linspace(1, 0, len(x) - stop)[:, None] ** 2
            put(out, x, float(t) * beat, (int(v) / 88) ** 1.2)
    a = int(EARLY * RATE)
    out *= db(to) / loud(out[a: a + int(2 * bar * RATE)])
    if kind.startswith("drums"):
        for t, v in crash:
            put(out, got["crash", "crash"], t / 12 * beat, (v / 9) ** 1.5)
    return out


def channels(p):
    return 1 if p[0].startswith("bass") else 2


def weigh(got, title):
    row = {}
    for p, x in got.items():
        k = "shared" if p[0] in SHARED or p[0] in ("crash", "stroke") else "own"
        row.setdefault((k, p[0]), [0, 0.0, 0]) 
        r = row[k, p[0]]
        r[0], r[1], r[2] = r[0] + 1, r[1] + len(x) / RATE, r[2] + len(x) / RATE * BYTES * channels(p)
    print(title)
    for k in ("own", "shared"):
        v = {b: r for (a, b), r in row.items() if a == k}
        print(f"  {k}: {sum(r[2] for r in v.values()) / 1e6:.1f} MB, {sum(r[1] for r in v.values()):.0f} s:", ", ".join(f"{b} {r[0]} ({r[1]:.0f} s)" for b, r in sorted(v.items(), key=lambda q: -q[1][2])))


def main():
    import soundfile as sf
    args = sys.argv[1:]
    evenings = int(args.pop(args.index("--count") + 1)) if "--count" in args else 0
    folder, word = Path(args[0]), args[1]
    folder.mkdir(parents=True, exist_ok=True)
    P = grind.character(word)
    if evenings:                                            # On paper: what other evenings would need on top
        want = set()
        for e in range(1, evenings + 1):
            s = compose(P, f"{word} evening {e}", set())
            for k in needs(P, s, place(P, s, word)):
                want |= pieces(P, k)
            if e in (1, 2, 5, 10, 20, evenings):
                c = {}
                for p in want:
                    c[p[0]] = c.get(p[0], 0) + 1
                print(e, "evenings", len(want), "pieces", c)
        return
    s = compose(P, f"{word} evening 1", set())
    notes = place(P, s, word)
    want = needs(P, s, notes)
    small = set().union(*(pieces(P, k) for k in want))
    with get_context("fork").Pool(4) as pool:
        got = dict(pool.imap_unordered(record, [(word, p) for p in sorted(small, key=repr)], chunksize=2))
    for p in got:                                           # A bass is one string in the middle
        if channels(p) == 1:
            got[p] = np.repeat(got[p].mean(1, keepdims=True), 2, 1)
    (folder / f"{word}-small.pickle").write_bytes(pickle.dumps(got, protocol=5))
    weigh(got, f"{word}: {len(got)} pieces instead of {len(want)} recordings")
    whole = {k: together(P, k, got) for k in want}
    sf.write(folder / f"race-{word}-small.wav", band.race(P, s, notes, whole), 32000)


if __name__ == "__main__":
    import small
    small.main()
