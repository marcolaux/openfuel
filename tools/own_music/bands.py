"""The night machines, a second band for races.py. Whatever a writer of idioms.py writes, they play it their way.

Every wave is worked out here, no recording at all: sequences, a pulsing bass, leads that glide, a drum computer in a large hall.
(A third band of double bass, banjo, cellos and scrap iron was tried and left out.)"""
from __future__ import annotations

import re

import numpy as np
from scipy import signal

import postrock
from idioms import ALONE, CRY, HOWL, LOW, NEON, lifted
from play import RATE, Feel
from postrock import Pads, choir, saw, warm, wind
from race import Synth, have
from rigs import _even
from tone import crush, echo, eq, fuzz, level, noise, room, speaker, squeeze, stereo, sweep, tame, tape, tremolo, valve, wow

root = lambda text: re.sub(r"\+[a-g]b?\d", "", text)            # A fifth less: one string

# --- The machines ----------------------------------------------------------------------------------------------------------


class Glide:
    """One key at a time: two saws and a pulse an octave below through a filter that opens with every note. From key to key the pitch slides."""

    def __init__(self, open_=2400.0, attack=0.02, release=0.25, slide=0.06, detune=8.0, hold=0.55, sub=0.12):
        self.open, self.attack, self.release, self.slide, self.detune, self.hold, self.sub = open_, attack, release, slide, detune, hold, sub

    def play(self, line, p, seconds):
        n = int(seconds * RATE)
        f, env, cut = np.full(n, 110.0), np.zeros(n), np.full(n, 200.0)
        line = sorted(line, key=lambda v: v.beat)
        if not line:
            return np.zeros((n, 2), np.float32)
        now = 440 * 2 ** ((line[0].key - 69) / 12)
        for j, v in enumerate(line):
            a = int(max(0, p.when(v.beat)) * RATE)
            end = int(max(0, p.when(line[j + 1].beat)) * RATE) if j + 1 < len(line) else n
            if a >= n or end <= a:
                continue
            t = np.arange(min(end, n) - a) / RATE
            goal, stay = 440 * 2 ** ((v.key - 69) / 12), v.length * 60 / p.bpm
            shake = v.vibrato / 100 * np.sin(2 * np.pi * 5.1 * t) * np.clip((t - 0.35) / 0.6, 0, 1)
            f[a: a + len(t)] = goal * (now / goal) ** np.exp(-t / self.slide) * 2 ** (shake / 12)
            now = goal
            up = env[a - 1] if a else 0.0
            e = up + (v.strength - up) * np.minimum(1, t / self.attack)
            env[a: a + len(t)] = e * np.exp(-np.maximum(0, t - stay) / self.release)
            cut[a: a + len(t)] = 1.5 * f[a: a + len(t)] + self.open * v.strength * (self.hold + (1 - self.hold) * np.exp(-t / 0.35))
        out = []
        for side in (-1, 1):
            y = saw(f * 2 ** (side * self.detune / 1200), 0.3 + 0.2 * side) + 0.5 * saw(f * 2 ** (-side * self.detune * 0.6 / 1200), 0.7)
            sub = saw(f / 2, 0.1) - saw(f / 2, 0.6)
            out.append(lowpass(y + self.sub * sub, cut))
        return (np.stack(out, 1) * env[:, None] * 0.2).astype(np.float32)


def lowpass(x, cut):
    """Two poles twice, the edge moving every 32 frames."""
    y, k = np.asarray(x, float), 32
    for q in (0.6, 1.1):
        state, out = np.zeros(2), np.empty_like(y)
        for i in range(0, len(y), k):
            w = 2 * np.pi * min(cut[i], 12000) / RATE
            al, c = np.sin(w) / (2 * q), np.cos(w)
            b = np.array([(1 - c) / 2, 1 - c, (1 - c) / 2]) / (1 + al)
            out[i: i + k], state = signal.lfilter(b, [1, -2 * c / (1 + al), (1 - al) / (1 + al)], y[i: i + k], zi=state)
        y = out
    return y


def computer(drum, v):
    """One stroke of the drum computer, mono. Everything from sines, squares and noise."""
    t = lambda s: np.arange(int(s * RATE)) / RATE
    hiss = lambda n, *f: eq(noise(f"machine {drum}", (n, 1)).astype(np.float32), *(f or (("high", 200),)))[:, 0]
    fall = lambda t, hi, lo, k: np.sin(2 * np.pi * np.cumsum(lo + (hi - lo) * np.exp(-t / k)) / RATE)
    if drum == "kick":
        x = t(0.5)
        return np.tanh(1.8 * fall(x, 230, 52, 0.03) * np.exp(-x / 0.1)) + 0.4 * hiss(len(x), ("low", 4000)) * np.exp(-x / 0.004)
    if drum in ("snare", "rim"):
        x, big = t(0.42), drum == "rim"
        body = fall(x, 330, 178, 0.02) * np.exp(-x / 0.09)
        gate = np.minimum(1, np.maximum(0, (0.30 - x) / 0.03)) if big else np.exp(-x / 0.09)
        return 0.8 * body + (0.55 if big else 0.45) * hiss(len(x), ("high", 700), ("low", 8000)) * gate * (0.45 + 0.55 * np.exp(-x / 0.07))
    if drum.startswith("tom"):
        x, f = t(0.7), {"tom2": 150, "tom3": 105, "tom4": 74}[drum]
        return np.tanh(1.5 * fall(x, f * 1.9, f, 0.05) * np.exp(-x / 0.22)) + 0.1 * hiss(len(x), ("low", 3000)) * np.exp(-x / 0.03)
    if drum == "side":
        x = t(0.08)
        return (np.sin(2 * np.pi * 1720 * x) + np.sin(2 * np.pi * 2460 * x)) * np.exp(-x / 0.012) * 0.6
    if drum == "bell":
        x = t(0.5)
        return eq((np.sign(np.sin(2 * np.pi * 562 * x)) + np.sign(np.sin(2 * np.pi * 845 * x)))[:, None].astype(np.float32), ("high", 500), ("low", 4200))[:, 0] * np.exp(-x / 0.11) * 0.4
    n, k = {"hat": (0.09, 0.02), "foot": (0.07, 0.014), "open": (0.45, 0.13), "ride": (0.6, 0.16), "crash": (2.4, 0.6)}[drum]
    x = t(n)
    metal = sum(np.sign(np.sin(2 * np.pi * f * x + f)) for f in (2053.0, 3047.0, 3691.0, 4163.0, 5401.0, 6101.0)) / 6
    y = 0.5 * metal + 0.6 * hiss(len(x)) if drum != "ride" else metal + 0.2 * hiss(len(x))
    return eq(y[:, None].astype(np.float32), ("high", 5200), ("high", 5200), ("low", 10500))[:, 0] * np.exp(-x / k)


LOUD = {"kick": 0.62, "snare": 0.7, "rim": 1.2, "side": 0.45, "tom2": 0.7, "tom3": 0.8, "tom4": 0.9, "bell": 0.35, "hat": 0.3, "foot": 0.2, "open": 0.28, "ride": 0.25, "crash": 0.5}
WHERE = {"hat": 0.25, "open": 0.25, "ride": -0.35, "bell": -0.3, "tom2": 0.4, "tom3": 0.0, "tom4": -0.4, "side": 0.2, "crash": 0.1}


def programmed(level_):
    """The computer in a hall with a gate on its snare. It is allowed to be exact; that is what it is."""
    def f(r, text):
        n = int(r.seconds * RATE) + 3 * RATE
        bus = {k: np.zeros((n, 2), np.float32) for k in ("low", "snare", "high")}
        for w in text.split():
            t, k, v = w.split(":")
            v = int(v) / 9
            x = have(f"computer {k}", lambda: (lambda y: y / np.abs(y).max())(computer(k, 1.0)))
            a, p = int((r.piece.bar + int(t) / 12 * 60 / r.piece.bpm) * RATE), (WHERE.get(k, 0.0) + 1) * np.pi / 4
            where = bus["low" if k == "kick" or k.startswith("tom") else "snare" if k in ("snare", "rim") else "high"]
            where[a: a + len(x)] += (np.stack([x * np.cos(p), x * np.sin(p)], 1) * LOUD[k] * v ** 1.5 * 1.4).astype(np.float32)
        hall = eq(squeeze(room(bus["snare"] + bus["low"] * 0.12, "hall of machines", 1.6, 0.01, 4200), -26, 4.0, 0.003, 0.12, 6.0), ("high", 180))
        y = bus["low"] + bus["snare"] + bus["high"] + hall * (0.25, 0.3, 0.36, 0.42)[level_]
        return tame(tape(y + crush(y) * 0.05 * (level_ - 1), 2 + level_), 13)[: int(r.seconds * RATE)]
    return f


STILL = Feel(0, 0, 0.0008, 0, 0.05)
sharp, dull = (lambda: have("mach sharp", lambda: Synth(16.0, 0.16, 5.0, 9.0))), (lambda: have("mach dull", lambda: Synth(8.0, 0.16, 3.0, 7.0)))
key_, siren_ = (lambda: have("mach key", lambda: Glide(4200))), (lambda: have("mach siren", lambda: Glide(7500, 0.03, 0.4, 0.09, 13, 0.75, 0.1)))


def sequence(gain, bright, name):
    """What the guitars would play, from a sequencer: left and right a little apart, through a valve that is too small."""
    def f(r, text):
        y = 0
        for side in (-1, 1):
            tone = sharp() if bright > 0.4 else dull()
            x = r.strings(tone, root(text) if side < 0 else re.sub(r"[a-g]b?\d\+", "", text), f"{name}{side}", up=1, feel=STILL)
            if bright > 0.6:                                # At the top the written octave comes in underneath
                x = x + 0.6 * r.strings(tone, root(text), f"{name} low{side}", feel=STILL)
            y = y + stereo(eq(valve(_even(x), gain, 0.18), ("high", 70), ("bell", 1500, 0.7, 3.0), ("low", 3000 + 4500 * bright)), side * 0.7)
        y = tame(y, 11)
        return y + echo(y, 45 / r.piece.bpm, 0.35, 2600) * 0.22 + room(y, name, 1.2, 0.02, 3000) * 0.12
    return f


def arpeggio(r, text):
    x = r.strings(have("mach glass", lambda: Synth(6.0, 0.07, 1.4, 10.0)), text, "arp", feel=STILL)
    y = wow(stereo(eq(x, ("high", 220), ("low", 4200)), 0.25), 2.0)
    e = echo(y, 45 / r.piece.bpm, 0.5, 2600)
    return y + e * 0.6 + room(y + e * 0.5, "glass", 3.6, 0.03, 3000) * 0.4


def pulse(level_):
    def f(r, text):
        x = r.strings(dull() if level_ < 3 else sharp(), text, "pulse", feel=STILL)
        y = eq(valve(_even(x), 6 + 5 * level_, 0.15), ("high", 32), ("bell", 80, 0.8, 3.0), ("low", 700 + 700 * level_))
        return tame(stereo(y), 10)
    return f


def lead(who, dirt, dark, name, wet=0.45):
    def f(r, text):
        x = r.strings(who(), text.replace("h", ""), name, up=1, feel=Feel(0.004, 0.004, 0.004, 0, 0.08))   # Written for guitars; a machine that low is only a rumble
        y = eq(x, ("high", 90), ("low", dark))
        if dirt:
            y = y * (1 - dirt) * 0.6 / (np.abs(y).max() + 1e-9) + _even(speaker(fuzz(y.mean(1), 26, 0.45, low=80), name, 0.0, 1.5))[:, None] * dirt
        y = wow(tame(eq(y, ("bell", 700, 0.7, -3.0)), 11), 1.8)
        e = echo(y, 45 / r.piece.bpm, 0.5, 2400)
        return y + e * 0.45 + room(y + e * 0.4, "horizon", 4.2, 0.03, 2800, early=0.2) * wet
    return f


def rising(r, text):
    n = float(text.split("*")[1].split("!")[0]) * 60 / r.piece.bpm
    x = r.strings(have("mach brass", lambda: Pads(10, 0.2, 0.4, pulse=0.5)), text, "rising")
    t = np.clip((np.arange(len(x)) / RATE - r.piece.bar) / n, 0, 1)
    return sweep(tremolo(x, r.piece.bpm / 60 * 4, 0.5), 180, 3600, n + r.piece.bar, peak=1.0) * (0.1 + 0.9 * t ** 1.3)[:, None].astype(np.float32)


def struck(r, text):
    """Chords as a stroke of brass."""
    x = r.strings(have("mach hits", lambda: Pads(12, 0.004, 0.25, pulse=0.5, many=5)), text, "struck", feel=STILL)
    y = tame(eq(_even(x[:, 0]) [:, None] * np.array([1, 0.2]) + _even(x[:, 1])[:, None] * np.array([0.2, 1]), ("high", 110), ("bell", 700, 0.7, -1.5), ("low", 5500)).astype(np.float32), 11)
    return y + room(y, "hall of machines", 1.6, 0.01, 3400) * 0.3


def horizon(heat):
    def f(r):
        x = r.strings(have("mach pads", lambda: Pads(13, 0.9, 1.6, pulse=0.35, many=5)), "0:{r2}*7.5!56 0:{p1}*7.5!42 0:{p2}*7.5!42 0:{p3}*7.5!42 0:{p4}*7.5!34", "horizon")
        y = level(warm(x, "horizon", 260, (800, 1500, 2600)[heat - 1], 2 * r.piece.bar), -29)
        return y + level(choir(r.strings(postrock.voices_(), "0:{p1}*7.6!50 0:{p3}*7.6!50 0:{r4}*7.6!34"), "horizon choir", heat - 2), -35) if heat > 1 else y
    return f


def night_air(r):
    x = r.strings(postrock.slow(), "0:{r2}*8!60 0:{f2}*8!40 0:{p1}*8!30")
    return level(warm(x, "night", 180, 600, 2 * r.piece.bar), -30) + level(wind(r, 200, 700, 2 * r.piece.bar), -45)


def switched_on(r):
    y = struck(r.room, "0:{r2}+{f2}+{r3}*3.5!98".format(**r.tones))
    return level(y, -20) + level(programmed(3)(r.room, "0:kick:9 0:crash:9 0:rim:9 0:tom4:9"), -19)


def switched_off(r):
    """Overturned: the current fails, everything slides down."""
    x = r.strings(have("mach fall", lambda: Pads(12, 0.005, 1.2, pulse=0.5)), "0:{r2}*7>-7!95 0:{f2}*7>-9!80", "off")
    return level(sweep(x, 2600, 120, 2 * r.piece.bar, phase=np.pi / 2, peak=0.8), -21) + level(programmed(2)(r.room, "0:kick:9 0:tom4:9 0:crash:7"), -21)


# --- What races.py takes over ----------------------------------------------------------------------------------------------

MACHINE = {
    "riff1": (-22.5, sequence(8, 0.2, "seq one"), 0.9), "riff2": (-19.5, sequence(14, 0.5, "seq two"), 0.9), "riff3": (-18, sequence(22, 0.8, "seq three"), 0.9), "stab3": (-17.5, struck, 1.2), "ring": (-24, arpeggio, 3.0),
    "drums1": (-21.5, programmed(1), 1.6), "drums2": (-18.5, programmed(2), 1.6), "drums3": (-16.5, programmed(3), 1.6), "drums4": (-18.5, programmed(2), 1.4),
    "bass1": (-20.5, pulse(1), 0.5), "bass2": (-19, pulse(2), 0.5), "bass3": (-18, pulse(3), 0.5), "hum": (-23, rising, 0.6),
    NEON: (-20.5, lead(key_, 0.0, 4800, "key", 0.6), 3.0), LOW: (-19, lead(key_, 0.35, 4000, "low key"), 2.6), ALONE: (-22, lead(key_, 0.0, 3600, "far key", 0.7), 3.0),
    CRY: (-19, lead(siren_, 0.25, 5000, "siren"), 2.6), HOWL: (-17.5, lead(siren_, 0.6, 4600, "howl key"), 2.6)}
MACHINE_LAYERS = {"air": (-26, night_air, 5.0), "fall": (-17, switched_off, 3.0), "hit": (-18.5, switched_on, 3.0)} | {f"sky{h}": (to, lifted(horizon(h)), 4.0) for h, to in ((1, -28.5), (2, -26.5), (3, -24.5))}
CRASH = {"synth": lambda r: programmed(2)(r, "0:crash:9")}
