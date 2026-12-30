"""Scores as text, and clips made from them.

Notes:   "0:d2 .5:a2*4!40 | 1:f4<-1~12"      beat:note, bars parted by |
         +  notes struck together     *n length in beats      !n strength in per cent     <n slides in from n semitones
         >n bends by n semitones      ~n vibrato in cents     .  damped                   h hammered on
         u  an up-stroke              @n swells in, n tenths of a second                  #n on string n
Drums:   {"kick": "9.....5. ..8....."}       one figure for each sixteenth, 1 to 9; blanks and | do not count
"""
from __future__ import annotations

import re
from dataclasses import dataclass, field, replace

import numpy as np

from play import RATE, Feel, Note, Player, pitch, strum

PAD, HARMONY, BASS, DRUMS = range(4)
PRE, TAIL = 0.25, 1.75      # Seconds of real sound before the first bar and after the last one, as in the pack
TOKEN = re.compile(r"(-?[\d.]+):([a-g#b\d+]+)((?:[*!<>~@#]-?[\d.]*\d|[.hu])*)$")


def notes(text: str, player: Player, length=4.0, strength=0.55, way="ord", up=0, spread=0.022) -> list:
    out = []
    for bar, part in enumerate(text.split("|")):
        for word in part.split():
            m = TOKEN.match(word)
            if not m:
                raise SystemExit(f"cannot read {word!r}")
            beat = bar * 4 + float(m[1])
            opt = dict(re.findall(r"([*!<>~@#])(-?[\d.]*\d)", m[3]))
            flags = re.sub(r"[*!<>~@#]-?[\d.]*\d", "", m[3])
            keys = [pitch(n) + 12 * up for n in m[2].split("+")]
            more = {"way": "stac" if "." in flags else "hammer" if "h" in flags else way}
            for sign, name, scale in (("<", "slide", 1), (">", "bend", 1), ("~", "vibrato", 1), ("@", "swell", 0.1)):
                if sign in opt:
                    more[name] = float(opt[sign]) * scale
            n = float(opt.get("*", length))
            v = float(opt.get("!", strength * 100)) / 100
            if len(keys) == 1:
                out.append(Note(beat, keys[0], n, v, int(opt.get("#", -1)), **more))
            else:
                out += strum(beat, keys, n, v, player, up="u" in flags, spread=spread, **more)
    return out


def grid(lines: dict, times=1, **late) -> list:
    """`late`: seconds a drum comes after the others, such as snare=0.008."""
    out = []
    for drum, text in lines.items():
        text = re.sub(r"[\s|]", "", text)
        for i, c in enumerate(text * times):
            if c != ".":
                out.append((i / 4, drum, int(c) / 9, late.get(drum, 0.0)))
    return out


@dataclass
class Piece:
    """One way the music can go: a tempo, a key, a feel, and its clips."""
    name: str
    bpm: float
    feel: Feel = field(default_factory=Feel)
    clips: dict = field(default_factory=dict)
    done: dict = field(default_factory=dict)

    @property
    def bar(self):
        return 4 * 60 / self.bpm

    def clip(self, layer, bars, **about):
        def add(f):
            self.clips[f.__name__] = {"layer": layer, "bars": bars, "make": f, **about}
            return f
        return add

    def player(self, seed, feel=Feel()):
        return Player(self.bpm, f"{self.name} {seed}", feel)

    def sound(self, name) -> np.ndarray:
        """Stereo, 48 kHz, from PRE ahead of the first bar to TAIL after the last one."""
        if name not in self.done:
            c = self.clips[name.split("#")[0]]   # "mule#2": the same notes, played another time
            whole = self.bar * (c["bars"] + 1) + TAIL
            x = c["make"](Room(self, name, whole))
            a = int((self.bar - PRE) * RATE)
            x = x[a:].copy()
            k = int(0.2 * RATE)
            x[:k] *= np.linspace(0, 1, k)[:, None] ** 2
            k = int(1.0 * RATE)
            x[-k:] *= np.cos(np.linspace(0, np.pi / 2, k))[:, None] ** 2
            self.done[name] = x
        return self.done[name]


    def circle(self, name) -> np.ndarray:
        """A bed that runs into itself: played twice round, the second round cut out, its end led into its beginning."""
        c = self.clips[name]
        once = c["bars"] * self.bar
        x = c["make"](Room(self, name, self.bar + 2 * once, c["bars"]))
        a, n, k = int((self.bar + once) * RATE), int(round(once * RATE)), int(1.5 * RATE)
        y = x[a: a + n].copy()
        u = np.linspace(0, np.pi / 2, k)[:, None]
        y[-k:] = y[-k:] * np.cos(u) + x[a - k: a] * np.sin(u)
        return y


@dataclass
class Room:
    """What a clip is made in: the notes start one bar in, so that the first one can come early."""
    piece: Piece
    name: str
    seconds: float
    again: int = 0      # Bars after which everything comes once more

    def strings(self, instrument, text, seed="", feel=None, **more) -> np.ndarray:
        p = self.piece.player(f"{self.name}{seed}", feel or self.piece.feel)
        line = self.later(notes(text, p, **more))
        if self.again:
            line += [replace(n, beat=n.beat + 4 * self.again) for n in line]
        return instrument.play(line, p, self.seconds)

    def drums(self, kit, hits, feel=Feel()) -> dict:
        p = self.piece.player(self.name, feel)
        return kit.play([(h[0] + 4, *h[1:]) for h in hits], p, self.seconds)

    @staticmethod
    def later(line):
        for n in line:
            n.beat += 4
        return line


LEVEL = {PAD: -29.0, HARMONY: -21.0, BASS: -20.5, DRUMS: -22.0}  # As in the present pack


def arrange(piece: Piece, plan: list, seconds: float, fade=1.0) -> np.ndarray:
    """plan: (clip, bar[, dB[, fade in s[, bars]]]). The clips are only added up, as the engine does."""
    from tone import level
    out = np.zeros((int(seconds * RATE), 2), dtype=np.float32)
    for name, bar, *more in plan:
        x = level(piece.sound(name), LEVEL[piece.clips[name.split("#")[0]]["layer"]]) * 10 ** ((more[0] if more else 0) / 20)
        if len(more) > 1:
            k = int(more[1] * RATE)
            x = x.copy()
            x[:k] *= np.sin(np.linspace(0, np.pi / 2, k))[:, None]
        if len(more) > 2:
            n, k = int((more[2] * piece.bar + PRE) * RATE), int(0.6 * RATE)
            x = x[: n + k].copy()
            x[n:] *= np.cos(np.linspace(0, np.pi / 2, len(x) - n))[:, None]
        at = int((bar * piece.bar + 0.5 - PRE) * RATE)
        n = min(len(x), len(out) - at)
        if n > 0:
            out[at: at + n] += x[:n]
    k = int(3.0 * RATE)
    out[-k:] *= np.cos(np.linspace(0, np.pi / 2, k))[:, None] ** 2
    return out
