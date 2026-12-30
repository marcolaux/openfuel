"""Race music of our own.   race.py overheat OUT.wav [PREVIEW.wav]

The game plays a race track by its markers (docs/GAME_AUDIO.md): `intro`, then `standardvarN`, `actionvarN` or `extremevar1` as the race
goes, each with its `...end`, and between them a marker every two beats at which it may leave. A track of this file has the same markers,
so the game needs no change; those in the middle of a line are called `NOD`, so that it leaves at the end of one. Every section is a circle:
what rings over its end is at its beginning, so any may follow any.

Against Desert: faster, louder, guitars with gaps over drums and bass that run on, a second bass from an oscillator, a snare that cracks, kicks in sixteenths."""
from __future__ import annotations

import re
import struct
import sys
from concurrent.futures import ProcessPoolExecutor
from multiprocessing import get_context

import numpy as np
from scipy import signal

from desert import beat, black, green
from instruments import HOME, Drum, gretsch, jazz_bass, note_files, rusty, six
from play import RATE, Bank, Feel, Kit, Strings, pitch
from rigs import _even, far_away, fuzz_bass, stack
from score import Piece, Room
from tone import backwards, crush, db, echo, eq, fuzz, noise, room, speaker, squeeze, stereo, sweep, tame, tape, wow

OUT_RATE = 32000
_kept = {}


def have(name, make):
    if name not in _kept:
        _kept[name] = make()
    return _kept[name]


def solid() -> Strings:
    """A solid-body guitar straight from the pickup (FreePats FSBS), damped strokes from the Gretsch."""
    def parse(p):
        m = re.fullmatch(r"([A-G]#?\d)_s\d(_soft)?_(\d+)\.wav", p.name)
        return m and (pitch(m[1]), 0 if m[2] else 1, int(m[3]))
    d = HOME / "electric-guitar-FSBS-direct/samples/bridge"
    stac = note_files(HOME / "karoryfer.black-and-green-guitars/Samples/green/stac", r"staccato_(?P<note>[a-g]b?\d)_rr(?P<take>\d)\.wav", -1)
    return Strings({"ord": Bank(d.glob("*.wav"), parse), "stac": stac}, [pitch(n) for n in ("d2", "a2", "d3", "g3", "b3", "e4")], None, 0.0, way_gain={"stac": 0.33})


class Synth:
    """An oscillator with a filter that falls after every stroke. Plays a line as a string does, so scores need not know."""

    def __init__(self, open_=9.0, fall=0.09, floor=2.5, detune=9.0):
        self.open, self.fall, self.floor, self.detune = open_, fall, floor, detune

    def play(self, line, p, seconds):
        out = np.zeros(int(seconds * RATE), np.float32)
        for n in sorted(line, key=lambda v: v.beat):
            a = int(p.when(n.beat) * RATE)
            k = int(n.length * 60 / p.bpm * RATE)
            if a >= len(out) or a < 0:
                continue
            k = min(k + 480, len(out) - a)
            t = np.arange(k) / RATE
            f = 440 * 2 ** ((n.key - 69) / 12) * 2 ** ((n.slide * np.exp(-t / 0.03) + n.bend * np.minimum(1, t / max(1e-3, k / RATE))) / 12)
            cut = f * (self.floor + self.open * (0.4 + n.strength) * np.exp(-t / self.fall))
            y = np.zeros(k)
            for cents in (-self.detune, self.detune):
                ph = 2 * np.pi * np.cumsum(f * 2 ** (cents / 1200)) / RATE + p.rng.uniform(0, 1)
                for h in range(1, 33):
                    y += np.sin(h * ph) / h / np.sqrt(1 + (h * f / cut) ** 6)
            y = y + 1.2 * np.sin(2 * np.pi * np.cumsum(f) / RATE)
            env = np.minimum(1, t / 0.002) * np.clip((k - np.arange(k)) / 480, 0, 1)
            out[a: a + k] += (y * env * (0.35 + 0.65 * n.strength) * 0.2).astype(np.float32)
        return out


def hard_kit() -> Kit:
    """The large kit, with another snare: 14 inch, tight (Frankensnare)."""
    k = rusty("stick", 0.0)
    f = HOME / "karoryfer.frankensnare/Samples"
    mics = {"snare": ("top", 1.0), "far": ("oh", 0.9)}
    k.drums["snare"] = Drum(f / "14a_basic", mics, 1.0, pitch_=1.0)
    k.drums["rim"] = Drum(f / "14a_rimshot", mics, 1.15, pitch_=1.0)
    return k


bari = lambda: have("bari", lambda: six("spaghetti", [pitch(n) for n in ("d1", "a1", "d2", "g2", "b2", "e3")]))
wall = lambda: have("solid", solid)
hard = lambda: have("hard", hard_kit)
saw = lambda: have("saw", Synth)
four = lambda: have("four", lambda: jazz_bass([pitch(n) for n in ("c1", "g1", "c2", "f2")]))
TIGHT = Feel(late=0.004, drift=0.0015, scatter=0.0015, swing=0.0, uneven=0.06)


def tuned(which, *low):
    """The same guitars with another tuning: tuned("wall", "c2", "g2", ...)."""
    make = {"wall": solid, "green": gretsch, "bari": lambda: six("spaghetti")}[which]

    def built():
        g = make()
        g.tuning = [pitch(n) for n in low]
        return g
    return lambda: have(which + " ".join(low), built)


def riff(r, text, name, gain=40, much=0.8, low=None, sides=None, middle=None, tone=0.8, octave=0.0, starve=0.0, thick=0.0):
    """A damped Bass VI in the middle and the wall at both sides: a solid body left, a hollow one right. `thick`: the Bass VI once more
    through a cabinet made for a bass, dark and wide, as in Low Sun.
    `low`: what the one in the middle plays if it is not the same line, such as damped strokes under chords."""
    way = apart(r)
    y = _even(stack(r.strings((middle or bari)(), re.sub(r"\+[a-g]b?\d", "", low or text), "low"), f"{name} low", 0.0, 34, 0.45, 0.05, clean_low=0.15)) * 0.8
    for side, who in zip((-1, 1), sides or (wall, green)):
        def one(line, k):
            return stack(r.strings(who(), line, f"side{side}", spread=0.006), f"{name}{side}{k}", side * 0.9, gain + (way["gain"] if way else 0), tone, 0.06, octave=octave, starve=starve, clean_low=0)
        if way and "+" in text:     # Two notes through one fuzz grind against each other; each gets its own
            z = one(re.sub(r"\+[a-g]b?\d", "", text), "") + 0.8 * one(re.sub(r"[a-g]b?\d\+", "", text), "fifth")
        else:
            z = one(text, "")
        y = y + _even(eq(z, ("high", 85), ("bell", 160, 0.8, 3.0), ("bell", 420, 0.7, 1.5), ("bell", 2600, 0.6, 1.0))) * much
    if thick:
        x = r.strings((middle or bari)(), re.sub(r"\+[a-g]b?\d", "", text), "thick", spread=0.006)
        y = y + stereo(eq(_even(speaker(fuzz(x, 30, 0.25, low=48), f"{name} thick", -4.0, 1.9)), ("bell", 210, 0.8, 3.0), ("bell", 460, 0.7, 4.0), ("low", 3000))) * thick
    return tame(y, 10)


def ghost(r, text, name="ghost", dark=2400):
    """A guitar that feeds back on the other side of the valley, and its shadow, which comes before it."""
    x = r.strings(have("lead", green), text, name)
    y = eq(_even(speaker(fuzz(x, 38, 0.3, 0.15), name, -2.0, 1.6)), ("low", 3600))
    y = wow(stereo(y), 2.2)
    return tame(far_away(y, name, 3.5, 1.0, 0.25, dark, 0.5, 90 / r.piece.bpm) + backwards(y, name + " back", 2.2, dark * 0.8) * 0.5, 11)


def under(r, text, dirt=1.0, own=0.0):
    """The oscillator bass; `own`: beside it a player with four strings and a fuzz box, who is never quite as exact."""
    x = r.strings(saw(), text, "synth")
    low = _even(eq(x, ("low", 150)))
    torn = _even(eq(speaker(fuzz(x, 34, 0.6, low=50), "synth", 1.0, 1.6), ("high", 140), ("low", 6000)))
    y = stereo(tame(squeeze(low * 1.2 + torn * 0.6 * dirt, -20, 3.0, 0.004, 0.08, 2.0), 8))
    if own:
        z = fuzz_bass(r.strings(four(), text, "four"), "four", 26, 0.5, 0.4)
        y = y + z * (own * playing(y) / playing(z))
    return y


def scream(r, text, name="scream"):
    x = r.strings(have("lead", green), text, name)
    y = stack(x, name, 0.0, 36, 0.6, 0.08, octave=0.35, clean_low=0)
    return tame(y + echo(y, 60 / r.piece.bpm * 0.75, 0.45, 3200) * 0.45, 11)


def chop(x, r, bar, pattern):
    """The hand on the switch: what is '.' is cut out, a sixteenth each. A figure repeats the slice of the first of its kind."""
    x = x.copy()
    s = r.piece.bar / 16 * RATE
    base = (bar + 1) * r.piece.bar * RATE
    keep = {}
    for i, c in enumerate(pattern.replace(" ", "")):
        a, b = int(base + i * s), int(base + (i + 1) * s)
        g = np.minimum(1, np.minimum(np.arange(b - a), np.arange(b - a)[::-1]) / 96)[:, None]
        if c == ".":
            x[a:b] *= 0
        elif c != "=":
            keep.setdefault(c, x[a:b].copy())
            m = min(b - a, len(keep[c]))
            x[a: a + m] = keep[c][:m] * g[:m]
    return x


def rise(r, bars_from, bars, name="rise"):
    """Air that is let into a pipe before the next section."""
    n = np.zeros((int(r.seconds * RATE), 2), np.float32)
    a, k = int((bars_from + 1) * r.piece.bar * RATE), int(bars * r.piece.bar * RATE)
    t = np.linspace(0, 1, k)
    y = noise(name, (k, 2)).astype(np.float32)
    f, tt, Z = signal.stft(y.T, RATE, nperseg=1024)
    c = 300 * 2 ** (4.6 * np.interp(tt, np.linspace(0, tt[-1], k)[::997], t[::997]))
    Z = Z * np.exp(-((np.log2(np.maximum(f, 20)[:, None] / c[None])) / 0.5) ** 2)
    _, y = signal.istft(Z, RATE, nperseg=1024)
    n[a: a + k] = (y.T[:k] / (np.abs(y).max() + 1e-9) * (t ** 2)[:, None])
    return n * 0.5


def playing(x):
    """The level of a part where it plays. Its rests do not count, or a guitar that comes in late would be blown up."""
    n = RATE // 10
    p = (x[: len(x) // n * n] ** 2).reshape(-1, n, x.shape[1]).mean((1, 2))
    return float(np.sqrt(p[p > p.max() * 1e-3].mean())) + 1e-9


def mix(r, guitar=None, bass=None, drums=None, lead=None, more=None, g=(0.0, 0.0, 0.0, 0.0), bright=0.0):
    way = apart(r)
    if way:
        g = tuple(a + b for a, b in zip(g, way["g"]))
        bright += way["bright"]
    y = np.zeros((int(r.seconds * RATE), 2), np.float32)
    if bass is not None and drums is not None:
        kick = np.abs(eq(drums.mean(1), ("low", 90))).astype(np.float32)
        kick = signal.lfilter([1 / 480], [1, -(1 - 1 / 480)], signal.lfilter(np.ones(240) / 240, 1, kick))
        k = min(len(bass), len(kick))
        bass = bass[:k] * (1 - 0.45 * np.clip(kick[:k] / (np.percentile(kick, 97) + 1e-9), 0, 1))[:, None]
    for x, to in ((guitar, -17.5 + g[0]), (bass, -21 + g[1]), (drums, -17 + g[2]), (lead, -23 + g[3])):
        if x is not None:
            k = min(len(x), len(y))
            y[:k] += x[:k] * (db(to) / playing(x))
    if more is not None:
        y[: len(more)] += more[: len(y)] * 0.25
    y = eq(y, ("high", 32), ("bell", 62, 1.0, -4.0), ("bell", 125, 0.8, 4.5), ("bell", 290, 0.7, 2.5), ("bell", 2200, 0.6, -2.5), ("highshelf", 5000, 0.7, 1.5 + bright), ("bell", 3200, 0.6, bright))
    y = squeeze(y, -18, 2.5, 0.012, 0.12, 2.0)
    return tame(tape(y * db(3), way["tape"] if way else 5), 9)


METAL = ("open", "sizzle", "ride", "crash", "hat")
# How the driving sections are mixed, and the calm ones of the tracks that say so (`P.apart = True`); None = as Overheat's calm sections
APART = dict(dirt=0.6, push=5, metal=-4.0, g=(2.0, -3.0, -1.5, 0.0), tape=3, bright=3.0, gain=6)
CALM = dict(APART, bright=1.0, gain=3)


def apart(r):
    return APART if r.name[:3] in ("act", "ext") else CALM if getattr(r.piece, "apart", False) else None


def hits(r, bars, dirt=0.9, push=7):
    """The kit, and the same kit once more through a broken channel, for the hiss and the crack between the strokes. Where the cymbals
    never rest they get a way of their own round all the dirt: torn together with the drums they became one rushing noise."""
    a = apart(r)
    if not a:
        y = beat(hard(), r, bars, r.piece.feel, name="hangar", dirt=dirt, space=0.2, seconds=0.6, push=push)
        return tame(y + eq(crush(y, 20.0, 180, 9000), ("high", 900)) * 0.3, 12)
    skins, metal = ([{k: v for k, v in b.items() if (k in METAL) == m} for b in bars] for m in (False, True))
    y = beat(hard(), r, skins, r.piece.feel, name="hangar", dirt=a["dirt"], space=0.2, seconds=0.6, push=a["push"])
    y = tame(y + eq(crush(y, 20.0, 180, 9000), ("high", 900)) * 0.25, 12)
    if not any(metal):
        return y
    z = eq(beat(hard(), r, metal, r.piece.feel, name="hangar", dirt=0.0, space=0.1, seconds=0.5, push=1.5), ("high", 350))
    return y + z * (playing(y) / playing(z) * db(a["metal"] - 6))


# --- Writing for it -------------------------------------------------------------------------------------------------


def power(n):
    """A fifth on this note."""
    k = pitch(n) + 7
    return f"{n}+{'c db d eb e f gb g ab a bb b'.split()[k % 12]}{k // 12 - 1}"


def sixteenths(*bars, damp=".", w0="d2", hit=90, ghost=58):
    """'d2 x x f2 _ ...': a note strikes, x is its root damped and quieter, _ holds, - is a rest; D2 = a fifth on d2."""
    out = []
    for b in bars:
        words, last = [], w0
        w = b.split()
        for i, k in enumerate(w):
            if k in "-_":
                continue
            if k != "x":
                last = k
            hold = 1
            while i + hold < len(w) and w[i + hold] == "_":
                hold += 1
            note = power(last.lower()) if last[0].isupper() and k != "x" else last.lower()
            words.append(f"{i / 4:g}:{note}*{0.25 * hold - 0.01:.2f}{damp if k == 'x' else ''}!{ghost if k == 'x' else hit}")
        out.append(" ".join(words))
    return "|".join(out)


def chords(*bars, last=True):
    """'d2:6 d2:2 f2:4 eb2:4': fifths with their lengths in sixteenths. Returns the wall, which holds them and damps the last
    sixteenth of the long ones, and the strokes that run on under them without a gap: the root rings where the chord comes, then the damped hand."""
    wall_, under_ = [], []
    for b in bars:
        at, w, u = 0, [], []
        for word in b.split():
            n, k = word.split(":")
            k = int(k)
            if n != "-":
                cut = last and k >= 4
                w.append(f"{at / 4:g}:{power(n)}*{(k - cut) / 4 - 0.02:.2f}!{94 if k > 2 else 84}")
                if cut:
                    w.append(f"{(at + k - 1) / 4:g}:{n}*.2.!70")
                u.append(f"{at / 4:g}:{n}*.24!92")
                u += [f"{(at + i) / 4:g}:{n}*.2.!{76 if i % 2 == 0 else 60}" for i in range(1, k)]
            at += k
        assert at == 16, b
        wall_.append(" ".join(w))
        under_.append(" ".join(u))
    return "|".join(wall_), "|".join(under_)


def pump(*bars):
    """'d1:8 f1:4 -:4': a bass that strikes every sixteenth, - is a rest."""
    return sixteenths(*(" ".join(" ".join([n] * int(k)) for n, k in (w.split(":") for w in b.split())) for b in bars), damp="")


BREAK = {"kick": "9..7.... ..9..7..", "rim": "....9... ....9...", "snare": ".......4 .4.....3", "hat": "7.5.7.5. 7.5.7.5."}
BREAK2 = {"kick": "9..7..6. ..9..7..", "rim": "....9... ....9...", "snare": "..3....4 .4....34", "hat": "7.5.7.5. 7.5.7...", "open": "........ ......7."}
FILL = {"kick": "9..7.... 9...9...", "rim": "....9... 9..9..99", "snare": "........ .56.56..", "hat": "7.5.7.5. ........"}
DRIVE = {"kick": "9..5..7. 9..5..7.", "rim": "....9... ....9...", "open": "8.6.8.6. 8.6.8.6.", "sizzle": "8...7... 8...7..."}
DRIVE2 = {"kick": "9..5..7. 9.557.55", "rim": "....9... ....9..4", "open": "8.6.8.6. 8.6.8.6.", "sizzle": "8...7... 8...7..."}
LAST = {"kick": "9.668.66 99999999", "rim": "....9... 6.7.8.99", "open": "8...7... ........", "tom3": "........ 7.7.7.7."}
STOMP = {"kick": "9.9.7777 ..9.6666", "rim": "........ 9.......", "crash": "8....... ........", "open": "....7... 7...7..."}


def lead_in(d, k="8"):
    return dict(d, crash=k + "." * 15)


def turn(d):
    """The same bar, whose last beat leads on: the cymbals make room for the snare and the low drums."""
    d = {k: v.replace(" ", "") for k, v in d.items()}
    d = {k: v[:12] + ("...." if k in METAL or k in ("rim", "snare") else v[12:]) for k, v in d.items()}
    return dict(d, snare=d.get("snare", "." * 12)[:12] + "5.68", tom3="." * 12 + ".7..", tom4="." * 14 + "7.")


def eight(a, b, end, mid=None):
    """Two lines of four bars. The game leaves a section only at the end of a line, and there the drums say so."""
    return [lead_in(a), b, a, mid or turn(b), lead_in(a, "6"), b, a, end]


LOUD = {"int": -13.5, "sta": -12.0, "act": -10.8, "ext": -10.3}     # The originals: -15, -12.2, -11.2, -10.8


def track(name):
    import importlib
    return importlib.import_module(name).P


def section(job):
    """Exactly its bars; what rings on after the end comes back at the beginning, what comes early at the end."""
    name = job[1]
    P = track(job[0])
    c = P.clips[name]
    x = c["make"](Room(P, name, P.bar * (c["bars"] + 1) + 2.0))
    a, n, k, e = round(P.bar * RATE), round(P.bar * c["bars"] * RATE), int(1.6 * RATE), int(0.012 * RATE)
    y = x[a: a + n].copy()
    if name != "intro":
        tail = x[a + n: a + n + k]
        y[: len(tail)] += tail * np.linspace(1, 0, len(tail))[:, None] ** 2
        y[-e:] += x[a - e: a] * np.linspace(0, 1, e)[:, None]
    y = signal.resample_poly(y, 2, 3, axis=0)
    y = y * (db(LOUD[name[:3]]) / np.sqrt(np.mean(y ** 2)))
    return np.tanh(y * 1.05) / 1.05 if np.abs(y).max() > 0.9 else y


def write(path, x, cues):
    """16 bit stereo with markers and their names, as the game's own files."""
    pcm = (np.clip(x, -0.98, 0.98) * 32767).astype("<i2").tobytes()
    cue = struct.pack("<I", len(cues)) + b"".join(struct.pack("<II4sIII", i + 1, f, b"data", 0, 0, f) for i, (f, _) in enumerate(cues))
    adtl = b"adtl"
    for i, (_, n) in enumerate(cues):
        d = struct.pack("<I", i + 1) + n.encode() + b"\0"
        adtl += b"labl" + struct.pack("<I", len(d)) + d + b"\0" * (len(d) & 1)
    body = b"WAVE" + b"fmt " + struct.pack("<IHHIIHH", 16, 1, 2, OUT_RATE, OUT_RATE * 4, 4, 16)
    for k, d in ((b"data", pcm), (b"cue ", cue), (b"LIST", adtl)):
        body += k + struct.pack("<I", len(d)) + d
    open(path, "wb").write(b"RIFF" + struct.pack("<I", len(body)) + body)


def main():
    out = sys.argv[2]
    P = track(sys.argv[1])
    names = list(P.clips)
    with ProcessPoolExecutor(4, mp_context=get_context("fork")) as pool:
        got = dict(zip(names, pool.map(section, [(sys.argv[1], n) for n in names])))
    gap = np.zeros((OUT_RATE, 2), np.float32)
    x, cues, at = [gap], [], len(gap)
    for n in names:
        steps = P.clips[n]["bars"] * 2
        # The game changes at the fourth marker, two bars on, unless that one is called NOD; then at the next fourth: the end of the line
        cues += [(at + round(i * len(got[n]) / steps), n if i == 0 else "NOD" if i % 8 == 4 else f"m{i}") for i in range(steps)] + [(at + len(got[n]), n + "end")]
        x += [got[n], gap]
        at += len(got[n]) + len(gap)
    write(out, np.concatenate(x), cues)
    print(out, f"{at / OUT_RATE:.0f} s,", len(cues), "markers")
    if len(sys.argv) > 3:
        s, a = ([n for n in names if n.startswith(k)] for k in ("sta", "act"))
        order = ["intro", *s, *a, "extremevar1", a[0]]
        write(sys.argv[3], np.concatenate([got[n] for n in order]), [])


if __name__ == "__main__":
    main()
