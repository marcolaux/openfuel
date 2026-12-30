"""Every race its own character, from one set of recordings.

    races.py OUT_FOLDER RACE ...  [--play N] [--again VOICE,VOICE]     one simulated race for every race number, played for the Nth time

The number of a race decides what belongs to it and never changes: the mood, the speed of the tape (key and tempo together, as when a tape runs
slower or faster; nothing is recorded again for it), the scale and the rows of chords, its own riff and three others, the drummer's figures, the
rhythm its tunes begin with, the wide layers, how large the land is, and what the band does when it gets hectic. The tune itself and the order of
everything else are drawn anew each time the race is driven."""
from __future__ import annotations

import pickle
import sys
import zlib
from dataclasses import dataclass, replace
from functools import partial
from multiprocessing import get_context
from pathlib import Path

import numpy as np

import idioms
import postrock
from band import Hit, Phrase, compose, needs, place, race, stroke
from endless import HALF, NAMES, WHOLE
from idioms import ALONE, CROOKED, CRY, HOWL, LOW, NEON, Blues, Crooked, Math, Road, lifted
from live import RATE

# --- Scales over the same c, and chords in them ---------------------------------------------------------------------------

CHORDS = CROOKED.chords | {
    "c-": ("c", "eb", "g", "bb"), "db": ("db", "f", "ab", "c"), "bb-": ("bb", "db", "f", "ab"), "c7": ("c", "eb", "g", "bb"), "f7": ("f", "a", "c", "eb"),
    "g-": ("g", "bb", "d", "f"), "C": ("c", "e", "g", "bb")}
AEOLIAN, PHRYGIAN, DORIAN, HIJAZ = "c d eb f g ab bb", "c db eb f g ab bb", "c d eb f g a bb", "c db e f g ab bb"


@dataclass
class Mood:
    title: str
    tape: tuple                 # Semitones; the first race of a mood gets the first one
    scale: str
    plain: list
    dark: list
    ask: tuple
    tell: tuple
    rolls: tuple                # The drummer when nobody is near, two figures of a bar ...
    rocks: tuple                # ... and when somebody is
    hectic: str                 # line, math, twice, thunder, train
    leads: dict
    sky: str
    space: float = 0.07
    ends: tuple = Crooked.ENDS
    ring: bool = False          # Single strings ringing all the time and not only against the tune
    shuffle: bool = False
    band: str = "races"         # Who plays it: races (the fuzz of idioms.py) or synth (bands.py)
    drawn: int = 0              # The first race of this kind is drawn from this number, not its own: two of them as they were chosen


FINALE = [[(HOWL, -12, 0.0)]]
MOODS = [
    Mood("Long Road", (0, 1, -1), AEOLIAN, CROOKED.plain, CROOKED.dark, Crooked.ASK, Crooked.TELL, Crooked.ROLLS, Crooked.ROCKS, "line", CROOKED.leads, "cath"),
    Mood("Sinking Sand", (-3, -2, -4), PHRYGIAN,
         [("c-", "c-", "db", "c-"), ("c-", "bb-", "db", "c-"), ("c-", "eb", "db", "bb-"), ("c-", "c-", "f", "db")], [("f", "db", "c-", "bb-"), ("bb-", "db", "c-", "db")],
         ("0^ _ _ _ _ _ _ _ _ _ - - 2^ _ 0^ _", "0^ _ _ _ _ _ 2^ _ 0^ _ _ _ _ _ - -", "0^ _ _ - 0^ _ _ _ _ _ _ _ 3^ _ 2^ _", "0^ _ _ _ _ _ _ _ 5^ _ _ _ 3^ _ 2^ _", "0^ _ - - - - 0 2 3^ _ _ _ 2^ _ _ _"),
         ("0^ _ _ _ _ _ _ _ - - - - - - - -", "3^ _ _ _ 2^ _ _ _ 0^ _ _ _ _ _ - -", "5^ _ _ _ _ _ 3^ _ 2^ _ _ _ _ _ - -", "0^ _ _ _ 7 _ 5 _ 3 _ 2 _ 0 _ - -"),
         ({"kick": "9......5 ..7.....", "rim": "........ 8.......", "ride": "7...5... 7...5...", "snare": "........ ......3."}, {"kick": "9......6 .....6..", "rim": "........ 8.......", "ride": "7...5... 7...5.5.", "tom4": "........ .......4"}),
         ({"kick": "9......7 ..9..6..", "rim": "........ 9.......", "open": "8...8... 8...8...", "tom4": "........ ....5..7"}, {"kick": "9..7...7 ..9.....", "rim": "........ 9.......", "open": "8...8... 8...8...", "snare": "........ .....4.6"}),
         "twice", {1: [[(LOW, -12, -1.0)], [(NEON, -12, 1.0)]], 2: [[(LOW, -12, 0.5)], [(LOW, -12, 0.0), (CRY, -12, -3.0)]], 3: FINALE}, "ash", 0.12),
    Mood("Dust Devil", (2, 3, 1), DORIAN,
         [("c7", "c7", "f7", "c7"), ("c7", "eb", "bb", "f7"), ("c7", "bb", "f7", "g-"), ("c7", "f7", "c7", "bb")], [("eb", "f7", "g-", "bb"), ("bb", "f7", "eb", "g-")],
         ("0 x x 0 x x 3 _ 0 x x 0 4 _ 3 _", "0^ _ x x 0^ _ x x 0^ _ x x 3 _ 4 _", "0 x x 0 x x 0 x x 0 7 _ 5 _ 4 _", "0^ _ x 0 x 3 _ x 0^ _ x 0 x 4 _ x", "0 x 0 x x 5 _ x 0 x 0 x x 6 _ x"),
         ("0 x x 0 x x 5 _ 4 _ 3 _ 0 _ - -", "3^ _ x x 4^ _ x x 5^ _ _ _ - - - -", "0^ _ x x 0^ _ x x 7 _ 5 _ 4 3 0 _", "0 x x 0 x x 8 _ 7 _ 5 _ - - 3 4"),
         ({"kick": "9..6..7. 9..6....", "rim": "....8... ....8...", "hat": "7.4.7.4. 7.4.7.4.", "snare": ".....2.. .2.....3"}, {"kick": "9..6..7. ..9.....", "rim": "....8... ....8...", "hat": "7.4.7.4. 7.4.7.4.", "snare": "..2..... .......3"}),
         ({"kick": "9..79..7 9..79...", "rim": "....9... ....9...", "open": "7...7... 7...7...", "hat": "..5...5. ..5...5."}, {"kick": "9..79..7 ..79..7.", "rim": "....9... ....9...", "open": "7...7... 7...7...", "hat": "..5...5. ..5...5.", "snare": "......3. .4.....4"}),
         "math", {1: [[(NEON, -12, 0.5)], [(LOW, -12, -3.0)]], 2: [[(LOW, -12, 0.0), (ALONE, 0, -5.0)], [(CRY, -12, 0.5)]], 3: FINALE}, "cath", 0.05),
    Mood("Cold Night", (-1, 0, -2), AEOLIAN,
         [("c", "c", "ab", "eb"), ("c", "eb", "ab", "bb"), ("c", "g", "ab", "f"), ("c", "f", "ab", "g")], [("ab", "eb", "f", "g"), ("f", "ab", "eb", "bb")],
         ("0 _ x x 0 _ x x 0 _ x x 0 _ x x", "0 _ - - 7 _ - - 5 _ - - 3 _ 4 _", "0 x x 0 x x 0 x x 0 x x 0 x 3 _", "0 _ _ x 5 _ _ x 3 _ _ x 5 _ _ x", "0 _ x x 0 _ x 3 _ _ x x 5 _ 4 _"),
         ("0 _ x x 0 _ x x 5 _ 4 _ 3 _ _ _", "3 _ - - 5 _ - - 7 _ _ _ - - - -", "0 x x 0 x x 0 x 3 _ 4 _ 5 _ - -", "0 _ _ x 7 _ _ x 5 _ _ _ - - - -"),
         ({"kick": "8.....6. 8.......", "side": "....8... ....8...", "hat": "6.4.6.4. 6.4.6.4."}, {"kick": "8.....6. 8..5....", "side": "....8... ....8..4", "hat": "6.4.6.4. 6.4.6.4."}),
         ({"kick": "9.....8. 9..7..8.", "rim": "....9... ....9...", "ride": "7.5.7.5. 7.5.7.5."}, {"kick": "9.....8. ..97..8.", "rim": "....9... ....9...", "ride": "7.5.7.5. 7.5.7.5.", "snare": "..3....3 .3......"}),
         "line", {1: [[(NEON, -12, 1.5)]], 2: [[(NEON, -12, 2.0), (LOW, -12, -3.0)], [(LOW, -12, 0.0)]], 3: FINALE}, "sig", 0.15, ring=True),
    Mood("Goods Train", (1, 2, 0), DORIAN,
         [("c7", "c7", "f7", "c7"), ("c7", "f7", "c7", "g-"), ("c7", "eb", "f7", "c7"), ("c7", "bb", "f7", "c7")], [("f7", "c7", "eb", "g-"), ("f7", "bb", "eb", "f7")],
         (), (), (), (), "train", {1: [[(LOW, -12, -1.0)], [(NEON, -12, 0.5)]], 2: [[(CRY, -12, 1.0)], [(LOW, -12, 0.0), (ALONE, 0, -6.0)]], 3: FINALE}, "ash", 0.06, shuffle=True),
    Mood("Canyon Drums", (-2, -3, 2), HIJAZ,
         [("C", "C", "db", "C"), ("C", "db", "bb-", "C"), ("C", "f", "db", "C"), ("C", "bb-", "f", "db")], [("f", "bb-", "db", "C"), ("db", "f", "bb-", "db")],
         ("0^ _ _ _ - - - - - - - - 2 _ 3 _", "0 _ 2 _ 3 _ _ _ - - - - - - 2 _", "0^ _ - 0^ _ - - - 3 _ 2 _ 0 _ - -", "5 _ 4 _ 3 _ 2 _ 0^ _ _ _ - - - -", "0^ _ _ - - - 0 2 3 _ 2 _ 0 _ _ _"),
         ("0^ _ _ _ - - - - - - - - - - - -", "3 _ _ _ 2 _ _ _ 0^ _ _ _ - - - -", "5 _ _ 4 _ _ 3 _ 2 _ _ _ 0 _ - -", "0^ _ - - 2^ _ _ _ 0^ _ _ _ - - - -"),
         ({"kick": "9....... 7.....6.", "tom4": "..6..7.. ..6..7..", "tom3": "......5. ....6...", "side": "....5... ....5..."}, {"kick": "9....... 7..6....", "tom4": "..6..7.. .....7..", "tom3": "......5. ..5.6..5", "side": "....5... ....5..."}),
         ({"kick": "9..7..7. 9..7....", "tom4": "..7..8.. ..7..8..", "tom3": "....6..6 ......7.", "rim": "........ ....9...", "ride": "7...7... 7...7..."}, {"kick": "9..7..7. 9.....7.", "tom4": "..7..8.. .7...8..", "tom3": "....6..6 ..6...6.", "rim": "........ ....9...", "ride": "7...7... 7...7..."}),
         "thunder", {1: [[(CRY, -12, 0.0)], [(NEON, -12, 0.5)]], 2: [[(CRY, -12, 1.0), (LOW, -12, -4.0)], [(LOW, -12, 0.0)]], 3: FINALE}, "ash", 0.16),
    Mood("Neon Dust", (0, 1, -1), AEOLIAN,
         [("c", "c", "ab", "bb"), ("c", "ab", "eb", "bb"), ("c", "f", "ab", "g"), ("c", "eb", "f", "ab")], [("ab", "bb", "c", "db"), ("f", "ab", "bb", "g")],
         ("0 0 8 0 0 0 7 0 0 0 8 0 5 0 7 0", "0 0 0 8 0 0 0 7 0 0 0 5 0 0 3 4", "0 0 5 0 7 0 0 5 0 0 5 0 8 0 7 0", "0 8 0 8 0 7 0 7 0 5 0 5 0 3 0 3", "0 0 8 0 0 7 0 0 5 0 0 3 0 0 4 0"),
         ("0 0 8 0 0 0 7 0 3 0 3 0 4 0 4 0", "0 0 0 8 0 0 0 7 5 5 5 5 4 4 3 3", "3 3 8 3 3 3 7 3 4 4 8 4 5 4 7 4", "0 0 8 0 0 0 7 0 0 0 5 _ - - 3 4"),
         ({"kick": "8...8... 8...8...", "side": "....7... ....7...", "hat": "..6...6. ..6...6."}, {"kick": "8...8... 8...8.5.", "side": "....7... ....7...", "hat": "4.6.4.6. 4.6.4.6."}),
         ({"kick": "9...9... 9...9...", "rim": "....9... ....9...", "hat": "5.4.5.4. 5.4.5.4.", "open": "..7...7. ..7...7."}, {"kick": "9...9..6 9...9...", "rim": "....9... ....9...", "hat": "5.4.5.4. 5.4.5.4.", "open": "..7...7. ..7...7.", "tom3": "........ ......67"}),
         "line", {1: [[(NEON, -12, 1.0)], [(NEON, 0, 0.0)]], 2: [[(LOW, 0, 0.0)], [(CRY, 0, -1.0)]], 3: FINALE}, "synth", 0.10, ring=True, band="synth", drawn=9),
    Mood("Red Storm", (-3, -2, -4), PHRYGIAN,
         [("c-", "c-", "db", "c-"), ("c-", "db", "bb-", "c-"), ("c-", "ab", "f", "db"), ("c-", "c-", "bb-", "db")], [("f", "db", "ab", "bb-"), ("db", "c-", "bb-", "db")],
         ("0 _ x x 0 _ x x 0 _ x x 2 _ 0 _", "0^ _ _ _ _ _ 0 0 2 _ 0 0 3 _ 2 _", "0 x 0 x x 0 x 0 x x 0 x 3 _ 2 _", "0^ _ _ _ - - 5 _ 4 _ 3 _ 2 _ 0 _", "0 _ 0 x 2 _ 2 x 3 _ 3 x 2 _ 2 x"),
         ("0 _ x x 0 _ x x 5 _ 3 _ 2 _ _ _", "3^ _ _ _ _ _ _ _ 2^ _ _ _ _ _ - -", "0^ _ _ _ _ _ 0 0 0^ _ _ _ - - - -", "5 _ 5 x 3 _ 3 x 2 _ 2 x 0 _ _ _"),
         ({"kick": "9......6 ........", "rim": "........ 7.......", "hat": "6..5..5. 6..5..5."}, {"kick": "9......6 ..6.....", "rim": "........ 7.......", "hat": "6..5..5. 6..5.555"}),
         ({"kick": "9..7...7 ..9.....", "rim": "........ 9.......", "hat": "6.56.56. 6.56.56.", "tom4": "........ ....7..8"}, {"kick": "9..7...7 ..9..7..", "rim": "........ 9.......", "hat": "6.56.56. 6.56.56.", "open": "......7. ......7."}),
         "math", {1: [[(LOW, 0, -1.0)], [(NEON, -12, 1.0)]], 2: [[(CRY, 0, 0.0)], [(LOW, 0, 0.5)]], 3: FINALE}, "synth", 0.14, band="synth", drawn=10)]


class Character(Crooked, Blues):
    """Plays a mood. What belongs to the race comes from `P.few` and `P.mood`, everything else from the evening."""
    THUNDER = ((3, 3, 3, 3, 4), (3, 3, 4, 3, 3), (3, 5, 3, 5), (5, 3, 5, 3))

    def __init__(self, P, rng):
        m = P.mood
        self.ASK, self.TELL, self.ROLLS, self.ROCKS, self.ENDS, self.triplets = m.ask, m.tell, m.rolls, m.rocks, m.ends, m.shuffle
        super().__init__(P, rng)

    def form(self, first=False):
        self.own = dict.fromkeys((1, 2, 3), self.P.few[0])
        super().form(first)
        few = self.P.few
        self.now = {v: few[0] if first or self.chance(0.4) else self.pick(few) for v in (1, 2, 3)}
        self.other = {v: self.pick(few[1:]) for v in (1, 2, 3)}

    def degree(self, c, d):
        if d not in "26":
            return super().degree(c, d)
        root = NAMES.index(self.P.chords[c][0])
        up = sorted((NAMES.index(n) - root) % 12 for n in self.P.scale.split())
        return next((k for k in up if (0 < k if d == "2" else 7 < k)), 2 if d == "2" else 9)

    def by_hand(self, n, c):
        a, b = len(self.ASK), len(self.TELL)
        words = (self.ASK[n % a] + " " + self.TELL[(n // a + n) % b]).split()
        root = self.low(c) + 12
        scale = {NAMES.index(k) for k in self.P.scale.split()} | {NAMES.index(k) for k in self.P.chords[c]}
        tone, notes = {"0": "R", "8": "O"}, []
        for k, v in enumerate(words):
            if v in "_-":
                continue
            m = next((j for j in range(k + 1, 32) if words[j] != "_"), 32) - k
            if v == "x":
                notes.append((3 * k, "R", 3, 62, "x", root))
                continue
            key = root + self.degree(c, tone.get(v[0], v[0]))
            notes.append((3 * k, v[0], 3 * m, 92 if k % 16 == 0 else 82 if k % 4 == 0 else 74, "P" if v[-1] == "^" and (key + 7) % 12 in scale else "", key))
        return notes

    def write(self, c, then, i, place, level, push, fill):
        m = self.P.mood
        if m.shuffle:
            self.riff = partial(Blues.riff, self)
            return Blues.write(self, c, then, i, place, level, push, fill)
        if level < 3:
            out = Crooked.write(self, c, then, i, place, level, push, fill)
            if m.ring and place != 2:
                out.append(Phrase("ring", self.arpeggio(c, self.now[1], 6, 5 if self.now[1] % 3 else 3), -1.0))
            return out
        if m.hectic == "math":
            self.riff = partial(Math.riff, self)
            return Math.write(self, c, then, i, place, level, push, fill)
        if m.hectic == "twice":
            self.riff = partial(Math.riff, self)
            return Road.write(self, c, then, i, place, level, push, fill)
        if m.hectic == "thunder":
            return self.thunder(c, i, place, fill)
        return Crooked.write(self, c, then, i, place, level, push, fill)

    def thunder(self, c, i, place, fill):
        """Everybody is a drum: threes and fives on the toms, the guitars strike only where a group begins."""
        out, d = [], lambda t, k, s: out.append(Hit(t, k, None, strength=s))
        groups = self.THUNDER[(self.other if place == 2 else self.now)[3] % 4] * 2
        low, notes, t = self.low(c), [], 0
        way = ("R", "R", "2", "3", "2") if i % 2 == 0 else ("5", "4", "3", "2", "R")
        for g, n in enumerate(groups):
            tone = way[g % len(groups[: len(groups) // 2]) % 5]
            key = low + 12 + self.degree(c, tone)
            notes.append((3 * t, tone, 3 * min(n, 3) - 1, 94 if g == 0 else 86, "P" if tone == "R" else "", key))
            notes += [(3 * (t + j), "R", 3, 58, "x", low + 12) for j in range(3, n)]
            out.append(Hit(3 * t, "bass3", key - 12, 0.7, 0.95))
            d(3 * t, "kick", 1.0), d(3 * t, "crash" if g in (0, len(groups) // 2) else "bell", 0.75)
            for j in range(1, n):
                d(3 * (t + j), "tom3" if j == 1 else "tom4", 0.72 if j == n - 1 else 0.55)
            t += n
        out.append(Phrase("riff3", self.text(notes), 0.5))
        for b in range(8):
            d(12 * b, "ride", 0.8)
            if b % 4 == 3:
                d(12 * b, "rim", 1.0)
        if fill:
            self.fill(out, 72)
        return out


# --- From the number of a race to its character ----------------------------------------------------------------------------

import bands  # noqa: E402  (needs the voices of idioms.py)

SKIES = {"cath": postrock.ALL["cathedral"], "ash": postrock.ALL["ashroad"], "sig": postrock.ALL["signal"]}
BASE = replace(CROOKED, name="races", chords=CHORDS, idiom=Character)
BASE.apart, BASE.tune_voices, BASE.layers = True, CROOKED.tune_voices, {}
for word, old in SKIES.items():
    for k, (to, make, tail) in old.layers.items():
        if k in ("air", "sky1", "sky2", "sky3", "fall", "hit"):
            BASE.layers[f"{k}@{word}"] = (to - 1.5, lifted(make), tail) if k.startswith("sky") else (to, make, tail)
idioms.ALL["races"] = BASE
BASES = {"races": BASE}
for word, phrases, layers in (("synth", bands.MACHINE, bands.MACHINE_LAYERS),):
    B = replace(BASE, name=word, bpm=CROOKED.bpm + 6, phrases=phrases, layers={f"{k}@{word}": v for k, v in layers.items()}, feel=replace(CROOKED.feel, swing=0.0))
    B.apart, B.tune_voices, B.crash = True, CROOKED.tune_voices, bands.CRASH[word]
    idioms.ALL[word] = BASES[word] = B


def heads():
    """All rhythms a tune may begin with: three to five strokes, one of them quick."""
    return sorted({h for h in [*WHOLE, *(a + b for a in HALF for b in HALF)] if 3 <= len(h) <= 5 and min(h) <= 0.5})


def character(number):
    """What belongs to race `number` (from 1) for good."""
    m = MOODS[(number - 1) % len(MOODS)]
    drawn = m.drawn if m.drawn and number <= len(MOODS) else number
    rng = np.random.default_rng(zlib.crc32(f"race {drawn}".encode()))
    tape = m.tape[(number - 1) // len(MOODS) % len(m.tape)]
    speed = 2 ** (tape / 12)
    rows = [m.plain[i] for i in rng.permutation(len(m.plain))[:3]]
    own_band = BASES[m.band]
    P = replace(own_band, bpm=own_band.bpm * speed, scale=m.scale, plain=rows, dark=[m.dark[i] for i in rng.permutation(len(m.dark))], leads=m.leads,
                space=m.space, late_eighth=2 / 3 if m.shuffle else 0.5)
    P.apart, P.tune_voices, P.speed, P.sky, P.mood, P.tape = True, CROOKED.tune_voices, speed, m.sky, m, tape
    lap, place_ = divmod(number - 1, len(MOODS))
    own = (lap * 5 + (m.drawn or place_ + 1)) % 16           # Dealt out, not drawn: 48 races of a mood pass before speed and riff come together again
    P.few = own, *(int(v) for v in rng.permutation([k for k in range(16) if k != own])[:3])
    options = heads()
    P.head = options[int(rng.integers(len(options)))]
    P.layers = {k.split("@")[0]: v for k, v in own_band.layers.items() if k.endswith("@" + m.sky)}
    return P


def main():
    args = sys.argv[1:]
    take = lambda k, d: args.pop(args.index(k) + 1) if k in args else d
    again, evening = take("--again", "").split(","), take("--play", "1")
    args = [a for a in args if not a.startswith("--")]
    folder = Path(args[0])
    folder.mkdir(parents=True, exist_ok=True)
    every, seen = {}, set()
    for number in map(int, args[1:]):
        P = character(number)
        s = compose(P, f"race {number} evening {evening}", seen)
        every.setdefault(P.name, {})[number] = P, s, place(P, s, str(number))
    for word, plans in every.items():
        play(word, plans, folder, again)


def play(word, plans, folder, again):
    import soundfile as sf
    keep = folder / f"{word}.pickle"
    got = pickle.loads(keep.read_bytes()) if keep.exists() else {}
    got = {k: v for k, v in got.items() if k[0].split("@")[0] not in again}
    todo = sorted(set().union(*(needs(P, s, n) for P, s, n in plans.values())) - set(got))
    if todo:
        try:
            with get_context("fork").Pool(4, maxtasksperchild=60) as pool:
                for k, x in pool.imap_unordered(stroke, [(word, *j) for j in todo], chunksize=4):
                    got[k] = x
        finally:                                            # What is done is not done twice
            keep.write_bytes(pickle.dumps(got, protocol=5))
    print(word, len(todo), "new,", len(got), "recordings,", f"{sum(len(x) for x in got.values()) / RATE / 60:.0f} min")
    for number, (P, s, notes) in plans.items():
        bus = race(P, s, notes, got, True)
        print(f"race {number} {P.mood.title}: {P.bpm:.0f} bpm, tape {P.tape:+d}, riffs {P.few}, tunes begin {P.head}")
        for title, a, b in (("start", 8, 20), ("wheel", 52, 66), ("last", 130, 153)):
            print(f"   {title:8s}" + " ".join(f"{k} {20 * np.log10(np.sqrt((x[int(a * RATE): int(b * RATE)] ** 2).mean()) + 1e-6):6.1f}" for k, x in bus.items()))
        sf.write(folder / f"race-{number}.wav", race(P, s, notes, got), 32000)


if __name__ == "__main__":
    import races        # As a module, so that the workers find the same one
    races.main()
