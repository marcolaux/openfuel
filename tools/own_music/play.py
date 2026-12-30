"""Plays scores on sampled instruments the way a person would.

A guitar is six strings and a hand, not a keyboard: a string that is struck again stops what it played, a chord is a stroke
that takes 10 to 40 ms, up-strokes are lighter and miss the low strings, no two strokes are alike, and time drifts slowly
instead of scattering evenly. Everything random comes from one seed for each part, so a pack can be made again exactly.
"""
from __future__ import annotations

import re
import zlib
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np
import soundfile as sf
from scipy import signal

RATE = 48000  # Everything is made at this rate and brought to 32 kHz at the end
NOTE = {n: i for i, n in enumerate("c db d eb e f gb g ab a bb b".split())}
NOTE.update({"c#": 1, "d#": 3, "f#": 6, "g#": 8, "a#": 10})


def pitch(name: str) -> int:
    """'e2' = 40, the low string of a guitar."""
    m = re.fullmatch(r"([a-g][b#]?)(-?\d)", name.lower())
    return NOTE[m[1]] + 12 * (int(m[2]) + 1)


# ---------------------------------------------------------------------------------------------------------------------
# Samples
# ---------------------------------------------------------------------------------------------------------------------


@dataclass
class Sample:
    path: Path
    key: int            # The note it was filed under
    layer: int          # 0 soft
    take: int
    data: np.ndarray = field(default=None, repr=False)
    onset: int = 0      # Where the string is struck
    cents: float = 0.0  # Away from the key


def onset(x: np.ndarray) -> int:
    m = np.abs(x if x.ndim == 1 else x.mean(1))
    n = min(len(m), RATE)
    e = signal.lfilter(np.ones(48) / 48, 1, m[:n])
    top = e.max()
    return max(0, int(np.argmax(e > 0.12 * top)) - 48) if top > 0 else 0


def detune(x: np.ndarray, key: int, start: int) -> float:
    """Cents between what sounds and what it should be, from the first partials between 0.15 and 0.9 s."""
    m = x if x.ndim == 1 else x.mean(1)
    seg = m[start + int(0.15 * RATE): start + int(0.9 * RATE)]
    if len(seg) < RATE // 5:
        return 0.0
    n = 1 << 18
    spec = np.abs(np.fft.rfft(seg * np.hanning(len(seg)), n))
    f0 = 440 * 2 ** ((key - 69) / 12)
    got, weight = [], []
    for h in (1, 2, 3):
        lo, hi = (int(f0 * h * 2 ** (c / 1200) * n / RATE) for c in (-70, 70))
        if hi >= len(spec):
            break
        i = lo + int(np.argmax(spec[lo:hi]))
        got.append(1200 * np.log2(i * RATE / n / (f0 * h)))
        weight.append(spec[i])
    c = float(np.average(got, weights=weight))
    return c if abs(c) < 60 else 0.0


def whole(p: Path) -> bool:
    """A few takes were damaged by a line-end conversion before they were published: their length does not match their header."""
    if p.suffix != ".wav":
        return True
    with p.open("rb") as f:
        head = f.read(8)
    return head[:4] == b"RIFF" and abs(int.from_bytes(head[4:8], "little") + 8 - p.stat().st_size) < 2


class Bank:
    """The samples of one way of playing, read when they are first needed."""

    def __init__(self, files, parse, tuned=True):
        self.by_key: dict = {}
        self.tuned = tuned
        for p in sorted(files):
            got = parse(p)
            if got and whole(p):
                key, layer, take = got
                self.by_key.setdefault(key, []).append(Sample(p, key, layer, take))
        if not self.by_key:
            raise SystemExit("no samples found")
        self.keys = np.array(sorted(self.by_key))
        self.layers = 1 + max(s.layer for v in self.by_key.values() for s in v)

    def load(self, s: Sample) -> Sample:
        if s.data is None:
            x, rate = sf.read(s.path, dtype="float32", always_2d=True)
            x = x[:, 0] if x.shape[1] == 1 else x
            if rate != RATE:
                g = np.gcd(rate, RATE)
                x = signal.resample_poly(x, RATE // g, rate // g, axis=0).astype(np.float32)
            s.data, s.onset = x, onset(x)
            s.cents = detune(x, s.key, s.onset) if self.tuned else 0.0
        return s

    def pick(self, key: int, strength: float, rng, last: dict) -> Sample:
        """Of the note itself and its neighbours a semitone away: three times as many takes, none twice in a row."""
        near = [k for k in (key, key, key - 1, key + 1) if k in self.by_key]
        if not near:
            near = [int(self.keys[np.argmin(np.abs(self.keys - key))])]
        k = near[int(rng.integers(len(near)))]
        want = int(np.clip(np.floor(strength * self.layers + rng.normal(0, 0.18)), 0, self.layers - 1))
        there = self.by_key[k]
        layer = min({s.layer for s in there}, key=lambda v: abs(v - want))
        takes = [s for s in there if s.layer == layer and s.path != last.get("path")] or there
        s = takes[int(rng.integers(len(takes)))]
        last["path"] = s.path
        return self.load(s)


# ---------------------------------------------------------------------------------------------------------------------
# A performance
# ---------------------------------------------------------------------------------------------------------------------


@dataclass
class Note:
    beat: float
    key: int
    length: float            # In beats
    strength: float = 0.6    # 0 to 1
    string: int = -1         # -1: found
    way: str = "ord"         # Which bank
    slide: float = 0.0       # Comes from so many semitones away
    bend: float = 0.0        # Goes to so many semitones, over the first third
    vibrato: float = 0.0     # Depth in cents
    shift: float = 0.0       # Seconds, of a stroke
    swell: float = 0.0       # Seconds until it is all there: the volume knob, or a foot on the pedal


@dataclass
class Feel:
    """How a player keeps time."""
    late: float = 0.004      # Behind the beat, seconds
    drift: float = 0.006     # Slow wandering
    scatter: float = 0.003   # From note to note
    swing: float = 0.0       # How late every second sixteenth comes, in parts of a sixteenth
    uneven: float = 0.07     # Of the strength


class Player:
    def __init__(self, bpm: float, seed: str, feel: Feel = Feel()):
        self.bpm, self.feel = bpm, feel
        self.rng = np.random.default_rng(zlib.crc32(seed.encode()))
        n = 4096
        walk = signal.lfilter([1], [1, -0.93], self.rng.normal(0, 1, n))
        self.walk = walk / walk.std()

    def when(self, beat: float) -> float:
        """Seconds. The wandering depends on the place, so that all notes of a stroke wander together."""
        f = self.feel
        sixteenth = 60 / self.bpm / 4
        at = beat * 4
        odd = int(np.floor(at + 1e-6)) % 2 == 1 and abs(at - round(at)) < 0.26
        d = f.late + f.drift * np.interp((beat + 32) * 2, np.arange(len(self.walk)), self.walk)
        return beat * 60 / self.bpm + float(d) + (f.swing * sixteenth if odd else 0.0)


def voice(s: Sample, ratio: np.ndarray | float, frames: int, before: int) -> np.ndarray:
    """The sample from `before` frames ahead of its onset on, played at a ratio that may change on the way."""
    first = max(0, s.onset - before)
    if np.isscalar(ratio):
        at = first + np.arange(frames) * ratio
    else:
        at = first + np.concatenate(([0.0], np.cumsum(ratio[: frames - 1])))
    at = at[at < len(s.data) - 3]
    i = at.astype(int)
    t = (at - i).astype(np.float32)
    i = np.maximum(i, 1)
    a, b, c, d = (s.data[i + k] for k in (-1, 0, 1, 2))  # Four points, third order
    if s.data.ndim == 2:
        t = t[:, None]
    return b + 0.5 * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a)))


class Strings:
    """A guitar or a bass. `tuning`: the open strings from the lowest on."""

    BEFORE = 480    # The pick touches the string before it sounds

    def __init__(self, banks: dict, tuning, release: Bank | None = None, release_gain=0.35, frets=15, way_gain=None):
        self.banks, self.tuning, self.release = banks, list(tuning), release
        self.release_gain, self.frets = release_gain, frets
        self.way_gain = way_gain or {}  # The sets were not recorded at one volume

    def find(self, notes: list) -> None:
        """A string for every note: the one that has been quiet longest among those that reach it, the hand staying put."""
        busy = {i: -1e9 for i in range(len(self.tuning))}
        hand = None
        for n in sorted(notes, key=lambda n: (n.beat, n.key)):
            if n.string < 0:
                can = [i for i, o in enumerate(self.tuning) if 0 <= n.key - o <= self.frets]
                if not can:
                    n.string = 0 if n.key < self.tuning[0] else len(self.tuning) - 1
                else:
                    def cost(i):
                        fret = n.key - self.tuning[i]
                        away = 0 if fret == 0 or hand is None else abs(fret - hand)
                        return (busy[i] > n.beat + 1e-3) * 20 + away + 0.1 * fret
                    n.string = min(can, key=cost)
            fret = n.key - self.tuning[n.string]
            if fret > 0:
                hand = fret if hand is None else 0.7 * hand + 0.3 * fret
            busy[n.string] = n.beat + n.length

    def play(self, notes: list, player: Player, seconds: float) -> np.ndarray:
        self.find(notes)
        rng, f = player.rng, player.feel
        out = np.zeros(int(seconds * RATE) + RATE * 4, dtype=np.float32)
        lane: dict = {}
        plan = []
        for n in sorted(notes, key=lambda n: (n.beat, n.shift)):
            at = player.when(n.beat) + n.shift + rng.normal(0, f.scatter)
            strength = float(np.clip(n.strength * (1 + rng.normal(0, f.uneven)), 0.03, 1.0))
            at -= 0.004 * (strength - 0.5)  # A hard stroke is an early one
            lane.setdefault(n.string, []).append((max(at, 0.0), n, strength))
        for string, line in lane.items():
            line.sort(key=lambda e: e[0])
            for i, (at, n, strength) in enumerate(line):
                stop = player.when(n.beat + n.length) + n.shift
                cut = i + 1 < len(line) and line[i + 1][0] < stop + 0.01
                plan.append((at, line[i + 1][0] if cut else stop, n, strength, cut))
        last: dict = {}
        for at, stop, n, strength, cut in sorted(plan, key=lambda e: e[0]):
            soft = n.way == "hammer" and n.way not in self.banks    # No recording of it: the note without its pick
            bank = self.banks["ord" if soft else n.way]
            s = bank.pick(n.key, strength, rng, last)
            fade = 0.006 if cut else 0.045
            frames = max(int((stop - at + fade) * RATE) + self.BEFORE, 256)
            base = 2 ** ((n.key - s.key - s.cents / 100 + rng.normal(0, 0.025)) / 12)
            ratio = base
            if n.slide or n.bend or n.vibrato:
                t = np.arange(frames) / RATE
                semis = np.zeros(frames)
                if n.slide:
                    semis += n.slide * (1 - np.clip((t - 0.02) / (0.035 * abs(n.slide) + 0.03), 0, 1)) ** 1.5
                if n.bend:
                    u = np.clip((t - 0.06) / max(0.12, (stop - at) / 3), 0, 1)
                    semis += n.bend * u * u * (3 - 2 * u)
                if n.vibrato:
                    rate = 5.0 + rng.normal(0, 0.3)
                    semis += n.vibrato / 100 * np.clip((t - 0.25) / 0.5, 0, 1) * np.sin(2 * np.pi * rate * t)
                ratio = base * 2 ** (semis / 12)
            lead = min(self.BEFORE, s.onset)
            x = voice(s, ratio, frames, lead)
            if lead > 48:
                x[:240] *= np.linspace(0, 1, 240)[: len(x)]   # No edge where the recording is entered
            # Within a layer the strength still counts; the layers themselves already differ in tone and volume
            inside = strength * bank.layers - s.layer
            x = x * 10 ** ((3.5 * (np.clip(inside, 0, 1) - 0.5)) / 20) * self.way_gain.get(n.way, 1.0)
            if soft:
                k = min(lead + int(0.018 * RATE), len(x))
                x[:k] *= np.linspace(0, 1, k) ** 2
            if n.swell:
                k = min(int(n.swell * RATE), len(x))
                x[:k] *= np.sin(np.linspace(0, np.pi / 2, k)) ** 2
                x = x * 1.6
                fade = max(fade, min(0.5, (stop - at) / 3))
            k = min(int(fade * RATE), len(x))
            x[-k:] *= np.cos(np.linspace(0, np.pi / 2, k)) ** 2
            self.add(out, x, int(at * RATE) - lead)
            if self.release and not cut and n.way in ("ord", "hammer") and stop - at < 5:
                r = self.release.pick(n.key, 0.5, rng, last)
                y = r.data[max(0, r.onset - 48):] * self.release_gain * (0.3 + 0.7 * strength) * np.exp(-(stop - at) / 3)
                self.add(out, y, int(stop * RATE))
        return out[: int(seconds * RATE)]

    @staticmethod
    def add(out, x, at):
        a = max(0, -at)
        b = min(len(x), len(out) - at)
        if b > a:
            out[at + a: at + b] += x[a:b]


def strum(beat: float, keys, length: float, strength: float, player: Player, up=False, spread=0.022, strings=None, **more) -> list:
    """A chord as one stroke of the hand. `keys` from the lowest string on, None = not struck."""
    order = [i for i, k in enumerate(keys) if k is not None]
    if up:
        order = order[::-1][: max(2, len(order) - int(player.rng.integers(1, 3)))]
        strength *= 0.82
    spread *= float(np.exp(player.rng.normal(0, 0.25))) * (1.25 - 0.5 * strength)
    notes = []
    for j, i in enumerate(order):
        u = j / max(1, len(order) - 1)
        notes.append(Note(beat, keys[i], length, strength * (0.86 + 0.14 * u), strings[i] if strings else i,
                          shift=spread * (u ** 0.85 - 0.25), **more))
    return notes


class Kit:
    """Drums: every drum has banks by strength; more than one microphone is played together."""

    def __init__(self, drums: dict, choke=()):
        self.drums, self.choke = drums, dict(choke)  # choke: this one ends that one (closed hat, open hat)

    def play(self, hits: list, player: Player, seconds: float) -> dict:
        """hits: (beat, drum, strength[, seconds later]). {microphone: frames x 2}"""
        rng, f = player.rng, player.feel
        out: dict = {}
        last: dict = {}
        timed = sorted((max(0.0, player.when(h[0]) + rng.normal(0, f.scatter) + (h[3] if len(h) > 3 else 0.0)), h[1],
                        float(np.clip(h[2] * (1 + rng.normal(0, f.uneven)), 0.02, 1.0))) for h in hits)
        for i, (at, drum, strength) in enumerate(timed):
            stop = next((t for t, d, _ in timed[i + 1:] if drum in self.choke.get(d, ())), None)
            for mic, x, start in self.drums[drum].take(strength, rng, last.setdefault(drum, {})):
                lead = min(720, start)      # The stick is heard before the drum
                x = x[start - lead:]
                x = np.repeat(x[:, None], 2, 1) if x.ndim == 1 else x
                x = x.copy()
                if lead > 48:
                    x[:240] *= np.linspace(0, 1, 240)[:, None]
                if stop is not None:
                    n = int((stop - at) * RATE)
                    if n + 2400 < len(x):
                        x = x[: n + 2400].copy()
                        x[n:] *= np.linspace(1, 0, 2400)[:, None] ** 2
                bus = out.setdefault(mic, np.zeros((int(seconds * RATE) + RATE * 4, 2), dtype=np.float32))
                Strings.add(bus, x, int(at * RATE) - lead)
        return {m: b[: int(seconds * RATE)] for m, b in out.items()}
