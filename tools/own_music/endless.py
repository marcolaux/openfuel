"""Race music that is composed while the race goes on: no tune comes twice.

    endless.py DIRECTION OUT_FOLDER [SEED ...] [--again LAYER,LAYER]      (postrock.py) one simulated race for every seed

Nothing here is a loop of a song. What is recorded are bricks of two bars, one for each layer, heat and chord, and single notes of the
guitars that carry the tune, each with its own echo and room. While the race goes on `Composer` chooses the chords, phrase by phrase, and
writes the tune over them; `live.plan` says which layers play. A tune one can remember comes from a motif: a rhythm and a shape of two
bars that is stated, answered, carried on and closed, comes back changed, and gives way to a new one after a minute or so."""
from __future__ import annotations

import sys
import zlib
from dataclasses import dataclass, field
from multiprocessing import get_context
from pathlib import Path

import numpy as np

import live
from live import END, RATE, loud
from play import pitch
from score import Piece, Room
from tone import db

NAMES = "c db d eb e f gb g ab a bb b".split()
FULL = (0.5, 1.5, 3.5)          # Lengths in beats in which every note is recorded, to be chosen by the length wanted


def name(k):
    return f"{NAMES[k % 12]}{k // 12 - 1}"


@dataclass
class Endless(Piece):
    """A direction. `chords`: name -> (root, third, fifth, colour) as names of notes without octave."""
    chords: dict = field(default_factory=dict)
    plain: list = field(default_factory=list)       # Rows of four chords, two bars each: for what is stated
    dark: list = field(default_factory=list)        # and for what goes against it
    scale: str = ""
    range_: tuple = ("a3", "f5")                    # Of the tune, as the high guitar plays it
    floor: str = "c1"                               # The lowest root
    layers: dict = field(default_factory=dict)      # layer -> (level, make(r, chord), tail in seconds)
    kit: dict = field(default_factory=dict)         # heat -> {"a": two bars, "b": ..., "fill": ...}, make
    voices: dict = field(default_factory=dict)      # voice -> (level, make(r, key, beats), semitones from the tune, tail)
    level: dict = field(default_factory=dict)
    space: float = 0.10

    def tones(self, c):
        """The notes of a chord by name, for scores: r1 r2 r3 the root in three octaves, f the fifth, t the third, n the colour;
        p1 to p4 the four of them close together in the middle, as a keyboard player would take them."""
        root, third, fifth, colour = self.chords[c]
        lo = pitch(self.floor)
        r1 = lo + (NAMES.index(root) - lo) % 12
        up = lambda n, base: base + (NAMES.index(n) - base) % 12
        out = {}
        for i in range(4):
            out |= {f"r{i + 1}": r1 + 12 * i, f"f{i + 1}": up(fifth, r1) + 12 * i, f"t{i + 1}": up(third, r1) + 12 * i, f"n{i + 1}": up(colour, r1) + 12 * i}
        for i, k in enumerate(sorted(up(n, pitch("e3")) for n in (root, third, fifth, colour))):
            out[f"p{i + 1}"] = k
        return {k: name(v) for k, v in out.items()}


class Brick:
    """A room with a chord in it: its scores say {r2} where the root is meant."""

    def __init__(self, room, tones):
        self.room, self.tones, self.piece, self.name, self.seconds = room, tones, room.piece, room.name, room.seconds

    def strings(self, instrument, text, seed="", **more):
        return self.room.strings(instrument, text.format(**self.tones), seed, **more)

    def drums(self, *a, **k):
        return self.room.drums(*a, **k)


# --- The bricks -------------------------------------------------------------------------------------------------------

EARLY = 0.02        # A stroke may come a little before its bar


def cut(x, a, seconds, tail):
    y = x[int(a * RATE):][: int((seconds + tail) * RATE)].copy()
    k = min(int(tail * 0.7 * RATE), len(y))
    y[-k:] *= np.cos(np.linspace(0, np.pi / 2, k))[:, None] ** 2
    y[:240] *= np.linspace(0, 1, 240)[:, None]
    return y.astype(np.float32)


def brick(job):
    import postrock
    P = postrock.ALL[job[0]]
    kind, what = job[1], job[2]
    label = f"{kind} {what}"
    if kind in P.layers:
        to, make, tail = P.layers[kind]
        x = make(Brick(Room(P, label, P.bar * 3 + tail + 0.5), P.tones(what)))
        a, n = P.bar, 2 * P.bar
    elif kind.startswith("drums"):
        heat = int(kind[-1])
        bars, make = P.kit[heat][what], P.kit["make"]
        tail = 2.5
        x = make(Room(P, ("act " if heat > 1 else "") + label, P.bar * 3 + tail + 0.5), bars, heat)
        a, n, to = P.bar, 2 * P.bar, P.level["drums"][heat]
    else:
        to, make, _, tail = P.voices[kind]
        key, beats = what.split("*")
        n = float(beats) * P.bar / 4
        x = make(Room(P, label, P.bar + n + tail + 0.5), name(int(key)), float(beats))
        a = P.bar
    i = int(a * RATE)
    if kind in P.voices:
        w = x[i: i + int(0.35 * RATE)]
        x = x * (db(to) / (float(np.sqrt((w ** 2).mean())) + 1e-9))
    else:
        x = x * (db(to) / loud(x[i: i + int(n * RATE)]))
    return (kind, what), cut(x, a - EARLY, n + EARLY, tail)


# --- The composer -----------------------------------------------------------------------------------------------------

HALF = [(1.5, .5), (1, 1), (.5, .5, 1), (1, .5, .5), (.5, 1.5), (2,)]          # Rhythms are put together from half bars
WHOLE = [(1.5, 1.5, 1), (3, .5, .5), (1, .5, 1.5, 1), (2.5, .5, 1), (.5, 1.5, 1.5, .5), (1.5, 1, 1.5), (3, 1)]
REST = [(3, 1), (4,), (2.5, 1.5), (3, .5, .5), (2, 2), (1.5, 2.5), (2, 1, 1), (2, 1.5, .5), (3.5, .5), (1, 3)]
CLOSE = [(4,), (3, 1), (2, 2)]


@dataclass
class Tone:
    beat: float
    key: int
    length: float
    strength: float


class Composer:
    """Chooses chords and writes the tune, a phrase of eight bars at a time. Small enough for the console: a few hundred additions."""

    def __init__(self, P, seed, seen=None, hook=False):
        self.P, self.rng = P, np.random.default_rng(zlib.crc32(f"{P.name} {seed}".encode()))
        lo, hi = map(pitch, P.range_)
        pcs = {NAMES.index(n) for n in P.scale.split()}
        self.steps = [k for k in range(lo, hi + 1) if k % 12 in pcs]
        self.seen = set() if seen is None else seen        # Tunes already played; kept from race to race, none of them comes again
        self.old, self.phrase, self.last, self.rows = [], 0, None, []
        self.used = set()       # Places of the motif already heard in this form: another one is a little better
        self.recall = None      # A motif that has to come back in the next form
        self.head = None        # With `hook`: the rhythm of the first bar, one for the whole race, whatever notes it carries
        self.hook = hook

    def pick(self, options):
        return options[int(self.rng.integers(len(options)))]

    def motif(self):
        """A rhythm of two bars and a way through the scale. Its first bar has at least three strokes, or nobody would know it again."""
        while True:
            first = self.pick(WHOLE) if self.rng.uniform() < 0.35 else self.pick(HALF) + self.pick(HALF)
            if not 3 <= len(first) <= 5:
                continue
            if getattr(self.P, "quick", False) and min(first) > 0.5:
                continue                                        # Nothing but long notes sounds like a hymn
            if self.hook:
                first = self.head = self.head or first
            rhythm = first, self.pick(REST)
            n = len(rhythm[0]) + len(rhythm[1])
            way, leap = [0], 0
            for _ in range(n - 1):
                s = int(self.pick((-2, -1, -1, 1, 1, 2, -1, 1, 3, 4, -3)))
                if abs(s) >= 3:
                    leap += 1
                elif leap and abs(way[-1] - way[-2]) >= 3 and s * (way[-1] - way[-2]) > 0:
                    s = -s                                      # After a leap back into it
                way.append(way[-1] + s)
            span = max(way) - min(way)
            if n >= 4 and 1 <= leap <= 2 and 3 <= span <= 6 and len(set(way)) >= 4 and way.count(max(way)) == 1:
                return rhythm, way

    def fits(self, key, chord):
        """0 in the chord, 1 its colour, 2 strange to it, 3 a semitone above one of its notes."""
        root, third, fifth, colour = (NAMES.index(n) for n in self.P.chords[chord])
        k = key % 12
        if k in (root, third, fifth):
            return 0
        if k == colour:
            return 1
        return 3 if (k - 1) % 12 in (root, third, fifth) else 2

    def set_on(self, chord, rhythm, way, last, high, avoid):
        """The motif moved to where it sits best on the chord."""
        best = None
        lengths = [*rhythm[0], *rhythm[1]]
        starts = np.concatenate(([0], np.cumsum(lengths)[:-1]))
        for base in range(len(self.steps)):
            at = [base + w for w in way[: len(lengths)]]
            if min(at) < 0 or max(at) >= len(self.steps):
                continue
            keys = [self.bent(self.steps[i], chord) for i in at]
            cost = self.rng.uniform(0, 1.5)
            for b, d, k in zip(starts, lengths, keys):
                heavy = (3 if b % 4 == 0 else 1.2 if b % 2 == 0 else 0.4) + (1.5 if d >= 1.5 else 0)
                cost += heavy * (0, 0.6, 2.6, 4.0)[self.fits(k, chord)]
            cost += 3.0 * (self.fits(keys[0], chord) > 1)       # The first note says which chord it is
            if last is not None:
                j = abs(keys[0] - last)
                cost += 0.25 * j + (4 if j > 9 else 0) + (40 if j > 12 else 0) + (0.8 if j == 0 else 0)
            cost += 0.2 * max(0, abs(np.mean(keys) - high) - 2)
            cost += 3.0 * (tuple(keys) in avoid) + 1.4 * (tuple(keys) in self.used)
            if best is None or cost < best[0]:
                best = cost, keys
        if best is None:                                        # Wider than the range (once in some hundred evenings): the same line with smaller steps
            return self.set_on(chord, rhythm, [round(w * 0.8) for w in way], last, high, avoid)
        keys = best[1]
        if self.fits(keys[-1], chord) > 1 and lengths[-1] >= 1.5:       # A long last note comes to rest
            near = [k for k in range(keys[-1] - 3, keys[-1] + 4) if self.fits(k, chord) == 0]
            keys[-1] = min(near, key=lambda k: abs(k - keys[-1]))
        return [Tone(b, k, d, 0.9 if b % 4 == 0 else 0.78 if d >= 1 else 0.66) for b, d, k in zip(starts, lengths, keys)]

    def bent(self, key, chord):
        """The scale gives way where a chord has the note beside it: e becomes e flat over E flat."""
        k = key % 12
        tones = {NAMES.index(n) for n in self.P.chords[chord]}
        if k not in tones and (k - 1) % 12 == NAMES.index(self.P.chords[chord][0]) and (k - 1) % 12 not in {NAMES.index(n) for n in self.P.scale.split()}:
            return key - 1
        if k not in tones and (k + 1) % 12 in tones and (k + 1) % 12 not in {NAMES.index(n) for n in self.P.scale.split()}:
            return key + 1                                      # and d becomes d sharp over B seventh
        return key

    def next(self):
        """Eight bars: four chords and the tune over them. Four phrases belong together: said, said again otherwise, against it, home."""
        place = self.phrase % 4
        if place == 0:
            back = self.old and self.rng.uniform() < 0.3 and len(self.old) > 1
            self.now = self.recall or (self.old[0] if back else self.motif())
            self.recall = None
            self.old.append(self.now)
            self.used = set()
            rows = [r for r in self.P.plain if r not in self.rows[-2:]] or self.P.plain
            a, b = self.pick(rows), self.pick(self.P.plain)
            self.rows += [a, self.pick(self.P.dark)]
            self.form = [a, a if self.rng.uniform() < 0.5 else b, self.rows[-1], (*a[:3], a[0])]
        chords = self.form[place]
        rhythm, way = self.now
        lo, hi = self.steps[0], self.steps[-1]
        high = lo + (hi - lo) * (0.42, 0.5, 0.72, 0.55)[place]
        for tries in range(60):                                         # A short tune over chords it had before may have no other way left
            tune, last, used = [], self.last, set()
            for i, c in enumerate(chords):
                r, w = rhythm, list(way)
                if place == 2:                                          # Against it: the head alone, climbing
                    r = (rhythm[0], rhythm[0] if i % 2 == 0 else (4,))
                    w = way[: len(r[0])] + [k + 1 for k in way[: len(r[1])]]
                elif i == 1:                                            # The answer: the same rhythm, the tail goes the other way
                    k = len(rhythm[0])
                    w = way[:k] + [2 * way[k - 1] - v for v in way[k:]]
                if i == 3:
                    r = (r[0] if self.rng.uniform() < 0.6 else self.pick(CLOSE), CLOSE[0] if place == 3 else self.pick(CLOSE[:2]))
                w = (w + [w[-1] + int(self.pick((-1, 1))) * (j + 1) for j in range(8)])[: len(r[0]) + len(r[1])]
                part = self.set_on(c, r, w, last, high + (2 * i if place == 2 else 0), used)
                if i == 3 and place == 3:                               # Home is the first note of the key
                    root = NAMES.index(self.P.chords[c][0])
                    part[-1].key = min((k for k in self.steps if k % 12 == root), key=lambda k: abs(k - part[-1].key))
                used.add(tuple(t.key for t in part))
                last = part[-1].key
                tune += [Tone(t.beat + 8 * i, t.key, t.length, t.strength) for t in part]
            print_ = tuple((t.beat, t.key) for t in tune)
            if print_ not in self.seen:
                break
        self.seen.add(print_)
        self.last, self.phrase = last, self.phrase + 1
        self.used |= used
        return chords, tune, place

    def second(self, key, chord):
        """Another player below the tune: the nearest note of the chord that is at least a third away."""
        return next(k for k in range(key - 3, key - 12, -1) if self.fits(k, chord) == 0)


# --- The race ---------------------------------------------------------------------------------------------------------


def put(out, x, at, gain=1.0):
    a = max(0, -at)
    b = min(len(x), len(out) - at)
    if b > a:
        out[at + a: at + b] += x[a:b] * gain


def race(P, got, seed):
    names = [k for k in P.layers if k[-1].isdigit() or k == "air"] + [f"drums{h}" for h in range(4)]
    p = live.plan(P, names, ("roll",), early=True)
    n, rng = int(END * RATE), np.random.default_rng(zlib.crc32(f"{P.name} hands {seed}".encode()))
    pre = int(EARLY * RATE)
    slots = int(END / (2 * P.bar)) + 1
    who, chords, tune, said = Composer(P, seed), [], [], []
    while len(chords) < slots:
        at = len(chords) * 2 * P.bar
        c, t, place = who.next()
        said.append((at, ("said", "said again", "against it", "home")[place], c, " ".join(name(v.key) for v in t)))
        tune += [(8 * len(chords) + v.beat, v, c[int(v.beat // 8)]) for v in t]
        chords += c
    heat = lambda s: float(p["heats"][min(len(p["heats"]) - 1, int(max(0, s) * 10))])
    here = lambda i: int(i * 2 * P.bar * RATE) - pre
    lines = {}
    for h in range(4):                                                  # The drummer: two figures, never a third time the same, a fill at the end
        fills = sorted(k for k in P.kit[h] if k.startswith("fill"))
        plain = sorted(k for k in P.kit[h] if not k.startswith("fill"))
        lines[h] = [str(rng.choice(fills)) if i % 4 == 3 else plain[int(rng.integers(len(plain)))] for i in range(slots)]

    def stem(k):
        out = np.zeros((n, 2), np.float32)
        for i in range(slots):
            put(out, got[(k, lines[int(k[-1])][i] if k.startswith("drums") else chords[i])], here(i))
        return out

    def one(k, at):
        return got[(k, chords[min(slots - 1, int((at / RATE + 0.05) / (2 * P.bar)))])][pre:]
    band = np.zeros((n, 2), np.float32)
    dead = [(66.0, 71.5)]
    sung = 0
    for beat, v, c in tune:
        s = beat * P.bar / 4
        if s < 2.0 or s > 153.5 or any(a <= s < b for a, b in dead):
            continue
        h, seen = heat(s), live.seen(s)
        final = seen.lap == seen.laps and seen.going
        if h < 0.8 and (beat % 16 >= 8 or v.length < 1) and beat % 8 >= 4:
            continue                                                    # Far from everybody: only beginnings, and time to listen after them
        parts = []
        for w, (_, _, shift, _) in P.voices.items():
            g = P.sing(w, h, final)
            if g is not None:
                parts.append((w, v.key + shift, g))
                if final and w == "high":
                    parts.append((w, who.second(v.key, c) + shift, g - 3.5))
        for w, key, g in parts:
            long_ = min(FULL, key=lambda f: abs(np.log(f / v.length)))
            x = got.get((w, f"{key}*{long_}"))
            if x is None:
                continue
            put(band, x, int((s + P.feel.late + rng.normal(0, 0.005)) * RATE) - pre, db(g + 7 * (v.strength - 0.85) + rng.normal(0, 0.5)))
            sung += 1
    y = live.mix(p, stem, one, band, P.space)
    log = p["log"] + [(a, heat(a), f"      {w}: {'-'.join(c)}: {t}") for a, w, c, t in said]
    return y, log, sung


def jobs(P):
    out = [(P.name, k, c) for k in P.layers for c in P.chords]
    out += [(P.name, f"drums{h}", v) for h in range(4) for v in P.kit[h]]
    keys = sorted({q for k in Composer(P, 0).steps for q in (k, k - 1, k + 1)})
    return out + [(P.name, v, f"{k + s}*{f}") for v, (_, _, s, _) in P.voices.items() for k in keys for f in FULL]


def main():
    import pickle
    import soundfile as sf
    import postrock
    args = sys.argv[1:]
    again = args.pop(args.index("--again") + 1).split(",") if "--again" in args else None
    args = [a for a in args if a != "--again"]
    P, folder = postrock.ALL[args[0]], Path(args[1])
    folder.mkdir(parents=True, exist_ok=True)
    keep = folder / f"{P.name}.pickle"
    got = pickle.loads(keep.read_bytes()) if again is not None and keep.exists() else {}
    todo = [j for j in jobs(P) if (j[1], j[2]) not in got or j[1] in again or f"{j[1]}:{j[2]}" in again]
    with get_context("fork").Pool(4, maxtasksperchild=30) as pool:
        got.update(pool.imap_unordered(brick, todo, chunksize=2))
    keep.write_bytes(pickle.dumps(got, protocol=5))
    size = sum(len(x) for x in got.values()) / RATE
    print(P.name, len(got), "bricks and notes,", f"{size:.0f} s")
    for seed in args[2:] or ["1"]:
        y, log, sung = race(P, got, seed)
        sf.write(folder / f"race-{P.name}-{seed}.wav", y, 32000)
        (folder / f"race-{P.name}-{seed}.txt").write_text("\n".join(f"{a:6.1f} s  heat {h:.1f}  {w}" for a, h, w in sorted(log, key=lambda v: v[0])) + "\n")
        print("  race", seed, sung, "notes of the tune")


if __name__ == "__main__":
    main()
