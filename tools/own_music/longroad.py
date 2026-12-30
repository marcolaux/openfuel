"""Long Road (race 1 of races.py, the third race that was chosen) as racepack.py can afford it.

As it was written, 60 evenings need 4,100 recordings of bass and drums and 14,600 lines of the tune. Here every form takes one riff and everything that goes with it: the figure of the drums,
the single strings, the crooked line, where the snare and the kick fall when it burns. Three riffs carry the road, two others what is said against it. The two voices that sing the tune at level 2
are one recording."""
from __future__ import annotations

from dataclasses import replace

import idioms
import live
import races
from idioms import ALONE, CROOKED, CRY, HOWL, LOW, NEON
from races import Character
from tone import db

DUET = "duet"


def duet(r, text):
    """The low guitar and, an octave above and far behind it, the lonely one."""
    def at(voice, words):
        to, make, _ = CROOKED.phrases[voice]
        x = make(r, words)
        i, n = int(r.piece.bar * idioms.RATE), int(2 * r.piece.bar * idioms.RATE)
        return x * (db(to) / live.loud(x[i: i + n]))
    a, b = at(LOW, text), at(ALONE, higher(text)) * db(-5)
    n = min(len(a), len(b))
    return a[:n] + b[:n]


def higher(text):
    """The same line an octave up."""
    out = []
    for w in text.split():
        t, rest = w.split(":")
        k = next(i for i, c in enumerate(rest) if c in "*")
        out.append(f"{t}:{idioms.name(idioms.pitch(rest[:k]) + 12)}{rest[k:]}")
    return " ".join(out)


class Lean(Character):
    def form(self, first=False):
        super().form(first)
        own, second, third, far = self.P.few
        self.road = own if first or self.chance(0.45) else self.pick((second, third))
        self.against = self.pick((far, second))

    def write(self, c, then, i, place, level, push, fill):
        n = self.against if place == 2 else self.road
        self.now = self.other = {1: n, 2: n, 3: n}
        self.comp = self.COMP[n % 7], self.COMP[(n // 2 + 3) % 7]
        self.feet, self.steps = self.FEET[n % 4], n % 2
        return super().write(c, then, i, place, level, push, fill)


def character():
    P = races.character(1)
    keep = vars(P).copy()
    P = replace(P, idiom=Lean, dark=[("f", "ab", "c", "db"), ("ab", "bb", "c", "db")], phrases=P.phrases | {DUET: (-17.7, duet, 3.0)}, leads={1: [[(NEON, -12, 0.3)]], 2: [[(DUET, -12, 0.0)]], 3: [[(HOWL, -12, 0.0)]]})
    for k, v in keep.items():                               # What races.py has added to it
        if k not in P.__dataclass_fields__:
            setattr(P, k, v)
    P.tune_voices, P.deep = {ALONE, NEON, LOW, CRY, HOWL, DUET}, CROOKED.deep | {DUET: 57}
    return P


idioms.ALL["longroad"] = replace(races.BASES["races"], phrases=character().phrases)
for _k, _v in vars(races.BASES["races"]).items():
    if _k not in idioms.ALL["longroad"].__dataclass_fields__:
        setattr(idioms.ALL["longroad"], _k, _v)
