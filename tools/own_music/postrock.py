"""Post-rock for the end of the world: three directions whose chords and tune are composed during the race (endless.py).

    ashroad      126, d      guitars through bass amplifiers, a wide synthesizer behind them, tremolo picking when it gets close
    cathedral    138, c      heavier: a figure in threes on low strings, drums on the toms, a far choir
    signal       112, e      the synthesizer leads: a worn sequence, sirens on the horizon, enormous slow drums

The sounds: every note of a guitar chord has its own amplifier, so that thirds and ninths stay clear through heavy distortion. Pads are
saw waves, five to a note, each a little out of tune and never still. The wind is noise through a slow filter. No recording but the
free instruments of instruments.py."""
import re

import numpy as np

from desert import beat, mallets
from endless import Endless
from lowsun import hollow, kit
from play import RATE, Feel
from race import Synth, bari, four, green, have, hits, tuned, under, wall
from rigs import _even, far_away, fuzz_bass
from tone import echo, eq, fuzz, level, noise, room, speaker, stereo, sweep, tame, valve, wow

STILL = Feel(late=0.0, drift=0.0, scatter=0.0, swing=0.0, uneven=0.0)

# --- Synthesizers -----------------------------------------------------------------------------------------------------


def saw(f, start):
    """A saw wave without the mirror tones a computer adds. f: Hz for every frame."""
    d = f / RATE
    t = (start + np.cumsum(d)) % 1
    y = 2 * t - 1
    a, b = t < d, t > 1 - d
    u = t[a] / d[a]
    y[a] -= 2 * u - u * u - 1
    u = (t[b] - 1) / d[b]
    y[b] -= u * u + 2 * u + 1
    return y


class Pads:
    """A keyboard with five oscillators for every note, spread from left to right, each drifting by itself. Plays a score as a string does."""

    def __init__(self, cents=11, attack=1.0, release=1.6, shake=0.0, pulse=0.0, many=5):
        self.cents, self.attack, self.release, self.shake, self.pulse, self.many = cents, attack, release, shake, pulse, many

    def play(self, line, p, seconds):
        out = np.zeros((int(seconds * RATE), 2), np.float32)
        for n in line:
            a, hold = int(max(0, p.when(n.beat)) * RATE), n.length * 60 / p.bpm
            k = min(int((hold + self.release) * RATE), len(out) - a)
            if k <= 0:
                continue
            t = np.arange(k) / RATE
            up = n.swell or self.attack
            env = np.minimum(1, t / up) ** 1.5 * np.clip(1 - (t - hold) / self.release, 0, 1) ** 1.6
            for v in range(self.many):
                at = (v - (self.many - 1) / 2) / max(1, (self.many - 1) / 2)
                drift = 3 * np.sin(2 * np.pi * p.rng.uniform(0.08, 0.25) * t + p.rng.uniform(0, 6))
                shake = self.shake * np.sin(2 * np.pi * p.rng.uniform(4.6, 5.6) * t + p.rng.uniform(0, 6)) * np.minimum(1, t / 1.5)
                f = 440 * 2 ** ((n.key - 69 + n.slide * np.exp(-t / 0.4) + n.bend * np.minimum(1, t / max(hold, 0.1))) / 12 + (at * self.cents + drift + shake) / 1200)
                y = saw(f, p.rng.uniform())
                if self.pulse:                          # Against itself a moment later: a pulse whose width wanders
                    y = y - saw(f, p.rng.uniform()) * self.pulse
                pan = (at * 0.8 + 1) * np.pi / 4
                out[a: a + k] += (np.stack([y * np.cos(pan), y * np.sin(pan)], 1) * (env * n.strength * 0.1)[:, None]).astype(np.float32)
        return out


pads = lambda: have("pr pads", Pads)
slow = lambda: have("pr slow", lambda: Pads(14, 2.2, 2.4))
voices_ = lambda: have("pr voices", lambda: Pads(16, 1.4, 2.0, shake=16, many=6))
brass = lambda: have("pr brass", lambda: Pads(9, 0.5, 0.8, pulse=0.5))
pluck = lambda: have("pr pluck", lambda: Synth(7.0, 0.11, 1.6, 7.0))


def warm(x, name, lo, hi, seconds, wet=0.8, peak=0.5):
    """An old synthesizer: the filter breathes, the tape under it is worn, and it stands in a very large room."""
    y = wow(sweep(eq(x, ("high", 90)), lo, hi, seconds, peak=peak), 2.6, name)
    return y + room(y, name, 5.0, 0.04, 2800, early=0.2) * wet


def choir(x, name, bright=0.0):
    """The same waves through a throat: far voices that sing no word."""
    y = eq(x, ("high", 170), ("low", 3200 + 800 * bright), ("bell", 420, 2.2, 9.0), ("bell", 760, 2.6, 10.0), ("bell", 1150, 3.0, 7.0), ("bell", 2650, 3.0, 9.0), ("bell", 1800, 1.5, -6.0))
    return far_away(wow(y, 2.0, name), name, 5.5, 1.0, 0.2, 2600)


def wind(r, lo, hi, seconds, phase=0.0):
    n = noise(f"{r.name} wind", (int(r.seconds * RATE), 2)).astype(np.float32)
    return sweep(eq(n, ("high", 150), ("low", 5000)), lo, hi, seconds, phase, peak=2.2)


# --- Guitars through amplifiers that were made for a bass --------------------------------------------------------------


def bass_amp(x, name, gain=30.0, tone=0.4, pan=0.0, air=0.35, size=2.0):
    """Fuzz into a large valve amplifier into eight ten-inch speakers without a tweeter: a thick chest, a growl around 700, no fizz.
    `air`: a second microphone that stands closer, for the stroke of the pick."""
    y = _even(fuzz(x, gain, tone, low=38))
    y = valve(eq(y, ("bell", 700, 0.6, 3.0)), 12, 0.16)
    y = _even(speaker(y, name, -2.5, size))
    y = eq(y, ("bell", 95, 0.8, 2.5), ("bell", 260, 0.7, -1.0), ("bell", 750, 0.7, 3.5), ("low", 4200))
    low = _even(eq(x, ("high", 36), ("low", 170)))
    y = y + np.tanh(low * 2) * 0.22
    if air:
        y = y + eq(_even(speaker(fuzz(x, gain + 4, 0.65), name + " near", 1.0, 1.3)), ("high", 900)) * air
    return stereo(y, pan)


def parts_of(r, text):
    """A chord as so many players, one note each."""
    bars = text.format(**r.tones).split("|")
    most = max(len(m.split("+")) for b in bars for m in re.findall(r":([a-g][^*!<>~@#.]*)", b))
    for k in range(most):
        def one(m):
            notes = m[1].split("+")
            return ":" + (notes[k] if k < len(notes) else "-")
        yield "|".join(" ".join(w for w in re.sub(r":([a-g][^*!<>~@#.]*)", one, b).split() if ":-" not in w) for b in bars)


def many(r, text, name, gain=30, tone=0.4, wide=0.8, air=0.35, who=(wall, green), space=0.10, seconds=1.3):
    """The chord on both sides, two guitars, every note through its own amplifier."""
    y = 0
    for side, g in zip((-1, 1), who):
        for k, line in enumerate(parts_of(r, text)):
            x = r.room.strings(g(), line, f"{name}{side}{k}", spread=0.005)
            y = y + bass_amp(x, f"{name}{side}{k}", gain, tone, side * wide, air) * (1.0, 0.75, 0.6, 0.5)[k]
    return tame(y + room(y, name, seconds, 0.02, 2200) * space, 11)


def strokes(text, every=1 / 6, strong=72, weak=56):
    """Every note of a score picked as fast as the hand can."""
    out = []
    for b in text.split("|"):
        w = []
        for m in re.finditer(r"(-?[\d.]+):([a-g#b\d+]+)\*([\d.]+)", b):
            n = max(1, round(float(m[3]) / every))
            w += [f"{float(m[1]) + i * every:.4f}:{m[2]}*{every * 0.98:.4f}!{strong if i % 3 == 0 else weak}" for i in range(n)]
        out.append(" ".join(w))
    return "|".join(out)


def far_strokes(r, text, name, seconds=5.0, dark=3000, pan=0.0):
    """Tremolo picking on a hill: the strokes melt into one long note that glitters."""
    x = r.room.strings(green(), strokes(text.format(**r.tones)), name)
    y = _even(speaker(fuzz(x, 22, 0.45), name, 0.0, 1.5))
    y = stereo(y, pan)
    return far_away(y + echo(y, 45 / r.piece.bpm, 0.5, 2600) * 0.6, name, seconds, 1.0, 0.22, dark)


# --- One note of the tune ---------------------------------------------------------------------------------------------


def lonely(r, key, beats):
    """The calm voice: a hollow guitar at the edge of breaking up, a tape echo in dotted eighths, and a lot of land."""
    x = r.strings(have("pr lead", hollow), f"0:{key}*{beats}~7!62", feel=STILL)
    y = eq(_even(speaker(valve(_even(x), 16, 0.2), "lonely", 0.0, 1.5)), ("bell", 320, 0.7, 2.0), ("highshelf", 3000, 0.7, 2.0))
    y = stereo(tame(y, 11), -0.12)
    e = echo(y, 45 / r.piece.bpm, 0.52, 2300)
    return wow(y + e * 0.6 + room(y + e * 0.5, "land", 4.5, 0.04, 2800, early=0.2) * 0.55, 1.2)


def bowed(r, key, beats):
    """No stroke: the note comes out of nothing, as if a bow were drawn over the strings."""
    x = r.strings(green(), f"0:{key}*{beats + 0.6}@{min(3.5, beats * 1.5 + 0.8):.1f}~10!70", feel=STILL)
    y = stereo(_even(speaker(fuzz(x, 30, 0.35, 0.1), "bowed", -1.0, 1.6)))
    e = echo(y, 60 / r.piece.bpm, 0.5, 2200)
    return wow(y * 0.8 + e * 0.5 + room(y + e * 0.4, "plain", 5.0, 0.03, 2800, early=0.2) * 0.7, 1.8)


def chest(r, key, beats):
    """The tune on a thick string through the bass amplifier, played by two."""
    y = 0
    for side, who in ((-1, bari), (1, have_body)):
        x = r.strings(who(), f"0:{key}*{beats}<-1~9!90", f"{side}", feel=STILL)
        y = y + bass_amp(x, f"chest{side}", 32, 0.5, side * 0.35, 0.5)
    y = tame(y, 10)
    return y + echo(y, 45 / r.piece.bpm, 0.35, 2200) * 0.28 + room(y, "chest", 2.6, 0.03, 2600) * 0.22


have_body = lambda: have("pr body", tuned("wall", "c2", "g2", "c3", "f3", "a3", "d4"))


def storm(r, key, beats):
    """The tune picked as fast as the hand can, on two guitars, high up and loud: the peak."""
    y = 0
    for side in (-1, 1):
        x = r.strings(green(), strokes(f"0:{key}*{beats}", 1 / 6, 92, 74), f"{side}", feel=Feel(0.004 * (side + 1), 0.002, 0.004, 0, 0.1))
        y = y + stereo(_even(speaker(fuzz(x, 28, 0.55), f"storm{side}", 0.5, 1.4)), side * 0.55)
    e = echo(y, 45 / r.piece.bpm, 0.45, 3000)
    return tame(y + e * 0.4 + room(y + e * 0.4, "storm", 4.0, 0.03, 3600) * 0.45, 11)


def glass(r, key, beats):
    """A keyboard from before the war, on a tape that has lain in the sun."""
    x = r.strings(have("pr glass", lambda: Pads(8, 0.03, 0.7, shake=5, pulse=0.6)), f"0:{key}*{beats}!80", feel=STILL)
    y = wow(eq(x, ("high", 200), ("low", 2600), ("bell", 900, 0.8, 3.0)), 3.0)
    e = echo(y, 45 / r.piece.bpm, 0.5, 2200)
    return y + e * 0.55 + room(y + e * 0.4, "glass", 5.0, 0.03, 2800, early=0.2) * 0.7


def calm_to_storm(calm, calm_gain=0.0, climb=False):
    def sing(w, heat, final):
        """Who has the tune: one alone; then the low guitar, with the lonely one behind; then everybody."""
        if w == "far":
            return 0.0 if heat < 1.45 else None                         # and somebody who bows the same notes, a long way behind
        if w == calm:
            return calm_gain if heat < 1.45 else calm_gain - 4.0 if heat < 2.4 else None
        if w == "chest":
            return -1.0 if 1.45 <= heat < 2.4 else 0.0 if heat >= 2.4 and not climb else None
        if w == "crown":
            return 0.0 if heat >= 2.4 else None                         # At the peak the low guitar goes up an octave
        if w == "high":
            return 0.5 if heat >= 2.4 else -2.0 if final and heat >= 1.8 else None
    return sing


# --- What all three share ---------------------------------------------------------------------------------------------


def fallen(r):
    """Overturned: a blow, a string that slides off the neck, and the wind."""
    x = r.strings(bari(), "0:{r1}*7>-5!95", "fall")
    b = beat(mallets(), r.room, [{"kick": "9..5..3. ........", "tom4": "9..6..4. 3.......", "crash": "7....... ........"}, {}, {}], r.piece.feel, name="canyon wall", dirt=0.4, space=0.6, seconds=2.4, dark=3)
    y = bass_amp(x, "fall", 34, 0.3, air=0)
    return level(b, -20) + level(y, -22) + level(far_away(y, "canyon", 4.0, 1.0, 0.0, 1500), -24)


def struck(r):
    g = many(r, "0:{r2}+{f2}+{r3}+{t3}*4!96", "hit", 36, 0.5)
    return level(g, -20) + level(hits(r.room, [{"kick": "9.......", "crash": "9.......", "rim": "9......."}, {}]), -20) + level(far_away(g, "hit", 5.0, 1.0, 0.0, 2600), -25)


def rolled(r):
    return hits(r.room, [{"kick": "9...9... 9.9.9.9.", "snare": "3.4.5.55 66778899", "tom3": "6...6... 7...8...", "tom4": "....6... ..7...9."}, {}])


def drummer(r, bars, heat):
    if heat < 2:
        return eq(beat(kit() if heat else mallets(), r, bars, r.piece.feel, name="hall", dirt=0.25 + 0.1 * heat, space=0.5 - 0.12 * heat, seconds=1.9, dark=2, push=3), ("highshelf", 3500, 0.7, 5.0))
    y = hits(r, bars)
    return y + room(y, "hall", 1.8, 0.02, 2600) * 0.16


def crash(bars, how="7"):
    return [dict(bars[0], crash=how + "." * 15), *bars[1:]]


def drums(first, second, other, end, high="7"):
    """a and b with and without a cymbal at the start, two ends."""
    return {"a": [first, second], "b": [first, other], "c": crash([first, second], high), "fill1": [first, end], "fill2": [other, end]}


def make(name, bpm, feel, **about):
    P = Endless(name, bpm, feel, **about)
    P.apart = True
    P.layers |= {"fall": (-17, fallen, 3.5), "hit": (-18.5, struck, 4.0), "roll": (-17, rolled, 2.0)}
    P.kit["make"] = drummer
    ALL[name] = P
    return P


ALL = {}
DRUM_LEVEL = (-29, -24.5, -21, -17.5)

# --- Ash Road: d minor, and E flat as the shadow over it ---------------------------------------------------------------


def ash_air(r):
    a = warm(r.strings(slow(), "0:{r2}*8!60 0:{p1}*8!34 0:{p2}*8!40 0:{p3}*8!34 0:{p4}*8!30"), "ash", 260, 900, 2 * r.piece.bar)
    return level(a, -30) + level(wind(r, 260, 1100, 2 * r.piece.bar), -43)


def ash_sky(heat):
    def f(r):
        a = warm(r.strings(pads(), "0:{r2}*7.6!50 0:{p1}*7.6!42 0:{p2}*7.6!42 0:{p3}*7.6!42 0:{p4}*7.6!42" + (" 0:{r4}*7.6!26 0:{f3}*7.6!30" if heat > 1 else "")), "sky", 320, (900, 1700, 3000)[heat - 1], 2 * r.piece.bar)
        y = level(a, -30)
        if heat > 1:
            y = y + level(choir(r.strings(voices_(), "0:{p1}*7.6!50 0:{p3}*7.6!50 0:{r4}*7.6!34"), "ash choir", heat - 2), -34)
        if heat > 2:
            y = y + level(far_strokes(r, "0:{r4}*4 | 0:{f3}*4", "ash hill", pan=0.3), -32)
        return y
    return f


ASH1 = "0:{r1}*2.4!84 2.5:{r1}*.45!58 3:{f1}*.9!66 | 0:{r1}*1.9!78 2:{r2}*.9!64 3:{f1}*.9!62"
ASH2 = "|".join(" ".join(f"{i / 2:g}:{{{'r2' if i == u else 'r1'}}}*.44!{(88, 60, 72, 62, 84, 60, 74, 66)[i]}" for i in range(8)) for u in (5, 7))
ASH3 = "0:{r1}*.24!92 .25:{r1}*.24!64 .5:{r1}*.24!76 .75:{r1}*.24!64 1:{r1}*.24!86 1.25:{r1}*.24!64 1.5:{r2}*.45!80 2:{r1}*.24!90 2.25:{r1}*.24!64 2.5:{r1}*.24!76 2.75:{r1}*.24!64 3:{r1}*.45!84 3.5:{f1}*.45!78"
ASHG1 = "0:{r2}*1.4!64 .5:{f2}*1.4!48 1:{r3}*1.4!56 1.5:{n3}*1.4!50 2:{t3}*1.9!58 2.5:{f2}*1.4!46 3:{r3}*.9!52 | 0:{r2}*1.4!62 .5:{f2}*1.4!48 1:{t3}*1.4!56 1.5:{r3}*1.4!48 2:{n3}*1.9!56 3:{f2}*.9!48"


def picked(text, name, gain=20, wet=0.5):
    """Single strings, one after the other and left ringing, through a bass amplifier that is hardly awake."""
    def f(r):
        x = r.strings(have_body(), text, name)
        y = eq(_even(speaker(valve(_even(x), gain, 0.18), name, -2.0, 1.8)), ("bell", 220, 0.8, 1.5), ("low", 3800))
        y = stereo(tame(y, 11), 0.3)
        return y + echo(y, 45 / r.piece.bpm, 0.45, 2000) * wet + room(y, name, 2.8, 0.03, 2200) * 0.3
    return f


def ash_guitar2(r):
    held = many(r, "0:{r2}+{f2}+{t3}*2.9!88 3:{r2}+{f2}*.9!74 | 0:{r2}+{f2}+{n3}*3.4!84 3.5:{r2}*.4!66", "held", 28, 0.4)
    push = bass_amp(r.strings(bari(), "|".join([" ".join(f"{i / 2:g}:{{r2}}*.3.!{74 if i % 2 == 0 else 58}" for i in range(8))] * 2), "push"), "push", 26, 0.35)
    return level(held, -20) + level(push, -25)


def ash_guitar3(r):
    text = "0:{r2}+{f2}+{r3}+{t3}*.95!96 1:{r2}+{f2}+{r3}+{t3}*.45!80 1.5:{r2}+{f2}+{r3}+{t3}*1.4!92 3:{r2}+{f2}+{r3}+{t3}*.45!82 3.5:{r2}+{f2}+{r3}+{t3}*.45!86"
    loud_ = many(r, text + " | " + text.replace("{t3}", "{n3}"), "ash wall", 34, 0.55, 0.9, 0.55)
    return loud_


HEART = {"kick": "8..5.... ........", "foot": "....4... ....4..."}
ASHROAD = make("ashroad", 126, Feel(late=0.006, drift=0.003, scatter=0.003, swing=0.0, uneven=0.09),
               chords={"d": ("d", "f", "a", "e"), "bb": ("bb", "d", "f", "a"), "f": ("f", "a", "c", "g"), "c": ("c", "e", "g", "d"),
                       "g": ("g", "bb", "d", "a"), "eb": ("eb", "g", "bb", "d"), "a": ("a", "c", "e", "g")},
               plain=[("d", "bb", "f", "c"), ("d", "f", "c", "g"), ("d", "bb", "g", "a"), ("d", "c", "bb", "f"), ("d", "g", "bb", "c"), ("d", "f", "bb", "g")],
               dark=[("g", "d", "bb", "eb"), ("bb", "c", "d", "eb"), ("g", "bb", "c", "eb"), ("bb", "f", "g", "eb"), ("f", "c", "g", "eb")],
               scale="d e f g a bb c", range_=("g3", "f5"), floor="d1", space=0.07, level={"drums": DRUM_LEVEL},
               layers={"air": (-26, ash_air, 5.0), "sky1": (-28.5, ash_sky(1), 4.0), "sky2": (-26, ash_sky(2), 4.0), "sky3": (-24, ash_sky(3), 4.0),
                       "bass1": (-24.5, lambda r: fuzz_bass(r.strings(four(), ASH1), "ash b1", 22, 0.25, 0.2), 0.6),
                       "bass2": (-21, lambda r: fuzz_bass(r.strings(four(), ASH2), "ash b2", 28, 0.55, 0.4), 0.4),
                       "bass3": (-19.5, lambda r: under(r, ASH3 + " | " + ASH3, 0.8, 0.9), 0.4),
                       "guitar0": (-33, picked("0:{r2}*4!50 2:{f2}*4!40 | 0:{t3}*4!44 2:{n3}*3!38", "ash0", 14, 0.7), 3.5),
                       "guitar1": (-27, picked(ASHG1, "ash1", 20), 3.0), "guitar2": (-21.5, ash_guitar2, 1.6), "guitar3": (-18.5, ash_guitar3, 1.8)},
               voices={"calm": (-21.5, lonely, 0, 3.0), "chest": (-19.5, chest, -12, 1.8), "high": (-20, storm, 0, 2.5)},
               kit={0: drums(HEART, HEART, dict(HEART, tom4="........ 5....4.."), dict(HEART, tom3="........ ....4.5."), "4"),
                    1: drums({"kick": "8.....5. ..7.....", "side": "....7... ....7...", "ride": "6.3.5.3. 6.3.5.3.", "snare": "........ .......2"}, {"kick": "8.....5. ..7..5..", "side": "....7... ....7...", "ride": "6.3.5.3. 6.3.5.3.", "snare": ".......2 .2......"},
                             {"kick": "8.....5. ..7.....", "side": "....7... ....7...", "ride": "6.3.5.3. 6.3.5...", "tom4": "........ ......65"}, {"kick": "8.....5. ........", "side": "....7... ........", "snare": "........ 34455667", "ride": "6.3.5... ........", "tom4": "........ ....6..7"}, "6"),
                    2: drums({"kick": "9..5..7. ..9..5..", "rim": "....9... ....9...", "ride": "7.4.6.4. 7.4.6.4.", "snare": "..2....3 .3.2...3"}, {"kick": "9..5..7. ..9..77.", "rim": "....9... ....9...", "ride": "7.4.6.4. 7.4.6.4.", "snare": "..2....3 .3.2...."},
                             {"kick": "9..5..7. ..9..5..", "rim": "....9... ....9...", "ride": "7.4.6.4. 7.4.6...", "tom3": "........ ......7.", "tom4": "........ .......8"}, {"kick": "9..5..7. 9...9...", "rim": "....9... ........", "snare": "........ 5566778.", "tom3": "........ ..6...7.", "tom4": "........ .......9"}, "8"),
                    3: drums({"kick": "9..5..7. 9.7.7.5.", "rim": "....9... ....9...", "crash": "8...7... 8...7...", "open": "..6...6. ..6...6."}, {"kick": "9..5..7. 9.7.7.77", "rim": "....9... ....9..5", "crash": "8...7... 8...7...", "open": "..6...6. ..6...6."},
                             {"kick": "9..5..7. 9.7.7...", "rim": "....9... ....9.77", "crash": "8...7... 8...7...", "tom4": "........ ......88"}, {"kick": "9.7.9.7. 9.9.9.99", "rim": "....9... 6.7.8899", "crash": "8...7... ........", "tom3": "........ .7.7.7.."}, "9")})
ASHROAD.sing = calm_to_storm("calm")

# --- Cathedral: c minor, D flat as the shadow; everything in threes against the four of the bar -----------------------------


def threes(*tones, damp="", strong=88, weak=62):
    """Sixteenths in groups of three, with two pairs at the end of the bar."""
    starts = (0, 3, 6, 9, 12, 14)
    return " ".join(f"{s / 4:g}:{{{t}}}*{(0.7, 0.7, 0.7, 0.7, 0.45, 0.45)[i]}{damp}!{strong if i in (0, 3) else weak + 8 * (i % 2)}" for i, (s, t) in enumerate(zip(starts, tones)))


CATH = threes("r2", "f2", "t3", "f2", "r3", "f2") + " | " + threes("r2", "f2", "n3", "f2", "t3", "r3")
CATHL = threes("r1", "r1", "r1", "r1", "r1", "f1", strong=94, weak=74)


def cath_air(r):
    a = warm(r.strings(slow(), "0:{r2}*8!64 0:{f2}*8!44 0:{p2}*8!30 0:{p4}*8!28"), "cath", 220, 700, 2 * r.piece.bar)
    b = choir(r.strings(voices_(), "0:{p1}*8@30!44 0:{p3}*7@34!40"), "nave")
    return level(a, -30) + level(b, -35) + level(wind(r, 220, 800, 2 * r.piece.bar), -44)


def cath_sky(heat):
    def f(r):
        c = choir(r.strings(voices_(), "0:{p1}*7.6!50 0:{p2}*7.6!44 0:{p3}*7.6!50" + (" 0:{r4}*7.6!44 0:{f3}*7.6!40" if heat > 1 else "")), "cath choir", heat / 2)
        a = warm(r.strings(brass() if heat > 1 else pads(), "0:{r2}*7.4!60 0:{f2}*7.4!50 0:{p2}*7.4!40"), "organ", 240, (700, 1300, 2300)[heat - 1], 2 * r.piece.bar, 0.6)
        y = level(c, -30) + level(a, -31)
        return y + level(far_strokes(r, "0:{t4}*4 | 0:{f3}*4", "cath hill", pan=-0.3), -33) if heat > 2 else y
    return f


def cath_guitar2(r):
    y = 0
    for side, who in ((-1, bari), (1, have_body)):
        y = y + bass_amp(r.strings(who(), CATH, f"{side}"), f"cath{side}", 30, 0.45, side * 0.7, 0.45)
    return tame(y + room(y, "cathedral", 1.8, 0.02, 2200) * 0.12, 11)


def cath_guitar3(r):
    y = cath_guitar2(r)
    w = many(r, "0:{r2}+{f2}+{t3}*1.4!96 1.5:{r2}+{f2}+{t3}*1.4!90 3:{r2}+{f2}+{t3}*.9!92 | 0:{r2}+{f2}+{n3}*1.4!96 1.5:{r2}+{f2}+{n3}*1.4!90 3:{r2}+{f2}*.45!92 3.5:{r2}+{f2}*.45!92", "cath wall", 36, 0.5, 0.95, 0.5)
    return level(w, -18) + level(y, -23)


KNOCK = {"kick": "7....... ........", "tom4": "...4..5. ........", "side": "........ ....3..."}
TOMS = {"kick": "9.....6. ....7...", "tom4": "...6.... .6....5.", "tom3": "........ ....6...", "side": "....6... ........", "foot": "..4...4. ..4...4."}
PRESS = {"kick": "9..7..7. .7..9...", "rim": "....9... ....9...", "tom4": "...7..7. .7....7.", "ride": "6.6.6.6. 6.6.6.6."}
PEAK = {"kick": "9..9..9. .9..9.9.", "rim": "....9... ....9...", "crash": "9..7..7. .7..8.7.", "tom4": "..7..7.. 7..7...."}
CATHEDRAL = make("cathedral", 138, Feel(late=0.004, drift=0.002, scatter=0.002, swing=0.0, uneven=0.08),
                 chords={"c": ("c", "eb", "g", "d"), "ab": ("ab", "c", "eb", "g"), "f": ("f", "ab", "c", "g"), "eb": ("eb", "g", "bb", "f"), "bb": ("bb", "d", "f", "c"),
                         "db": ("db", "f", "ab", "c"), "g": ("g", "bb", "d", "f")},
                 plain=[("c", "c", "ab", "bb"), ("c", "ab", "f", "g"), ("c", "eb", "bb", "f"), ("c", "g", "ab", "eb"), ("c", "ab", "eb", "bb")],
                 dark=[("f", "ab", "c", "db"), ("ab", "bb", "c", "db"), ("f", "c", "ab", "db"), ("ab", "f", "db", "g")],
                 scale="c d eb f g ab bb", range_=("f3", "eb5"), floor="c1", space=0.07, level={"drums": (-28, -23.5, -20.5, -17.5)},
                 layers={"air": (-29, cath_air, 5.0), "sky1": (-28.5, cath_sky(1), 4.0), "sky2": (-26.5, cath_sky(2), 4.0), "sky3": (-24, cath_sky(3), 4.0),
                         "bass1": (-24, lambda r: fuzz_bass(r.strings(four(), "0:{r1}*2.9!84 3:{f1}*.9!62 | 0:{r1}*2.2!78 2.25:{r1}*.7!62 3:{r2}*.9!64"), "cath b1", 24, 0.3, 0.2), 0.6),
                         "bass2": (-20.5, lambda r: fuzz_bass(r.strings(four(), CATHL + " | " + CATHL), "cath b2", 30, 0.6, 0.45), 0.4),
                         "bass3": (-19, lambda r: under(r, CATHL + " | " + CATHL, 0.9, 1.0), 0.4),
                         "guitar0": (-33, picked("0:{r2}*4!50 3:{t3}*3!42 | 2:{n3}*3!40", "cath0", 14, 0.7), 3.5),
                         "guitar1": (-26, picked(CATH.replace("!88", "!70").replace("!62", "!50").replace("!70", "!58"), "cath1", 22, 0.35), 2.6),
                         "guitar2": (-20.5, cath_guitar2, 1.6), "guitar3": (-18.5, cath_guitar3, 1.8)},
                 voices={"calm": (-22, lonely, 0, 3.0), "far": (-29, bowed, 0, 3.0), "chest": (-19, chest, -12, 1.8), "crown": (-19, chest, 0, 1.8), "high": (-20.5, storm, 12, 2.5)},
                 kit={0: drums(KNOCK, dict(KNOCK, tom4="...4..5. ......4."), dict(KNOCK, tom3="........ ...4..5."), dict(KNOCK, tom3="........ ..3.4.5."), "4"),
                      1: drums(TOMS, dict(TOMS, tom3="....4... ....6..5"), dict(TOMS, tom2="........ ......65"), dict(TOMS, tom3="........ .5.66.77", tom4="...6.... 6..6...8"), "6"),
                      2: drums(PRESS, dict(PRESS, snare=".......3 ..3....4"), dict(PRESS, kick="9..7..7. .7..9.77"), {"kick": "9..7..7. 9..9..9.", "rim": "....9... ........", "snare": "........ .66.77.8", "tom4": "...7..7. 8..8..88", "ride": "6.6.6.6. ........"}, "8"),
                      3: drums(PEAK, dict(PEAK, kick="9..9..9. .9..9.99"), dict(PEAK, rim="....9... ....9..6"), {"kick": "9..9..9. 9.9.9999", "rim": "....9... 6.7.8899", "crash": "9..7.... ........", "tom3": "........ .7.7.7.."}, "9")})
CATHEDRAL.sing = calm_to_storm("calm", climb=True)

# --- Last Signal: e minor, F as the shadow; the drums walk at half the speed of the sequence ---------------------------------


def sequence(r, bright, name="seq"):
    """A machine that has gone on playing long after everybody left."""
    order = ("r3", "f3", "n3", "f3", "t4", "f3", "r4", "n3")
    text = "|".join(" ".join(f"{i / 4:g}:{{{order[(i + 3 * b) % 8]}}}*.2!{(80, 40, 52, 44, 66, 40, 58, 46)[i % 8]}" for i in range(16)) for b in range(2))
    x = r.strings(pluck(), text, name)
    y = wow(stereo(eq(x, ("high", 160), ("low", 900 + 2600 * bright)), -0.2), 2.4)
    y = y + echo(y, 45 / r.piece.bpm, 0.5, 1800 + 1500 * bright) * 0.6
    return y + room(y, name, 4.0, 0.03, 2600) * 0.4


def sig_air(r):
    a = warm(r.strings(slow(), "0:{r2}*8!60 0:{f2}*8!40 0:{p1}*8!30 0:{p2}*8!34 0:{p3}*8!34"), "signal", 240, 800, 2 * r.piece.bar)
    n = noise("static", (int(r.seconds * RATE), 2)).astype(np.float32)
    gate = np.repeat((np.random.default_rng(5).uniform(size=len(n) // 1200 + 1) > 0.93), 1200)[: len(n)]
    static = eq(n * np.convolve(gate, np.ones(96) / 96, "same")[:, None], ("high", 1400), ("low", 4200))
    return level(a, -30) + level(sequence(r, 0.05, "far seq"), -37) + level(far_away(static.astype(np.float32), "static", 2.0, 0.6, 0.6, 3000), -48) + level(wind(r, 200, 700, 2 * r.piece.bar), -44)


def siren(r):
    x = r.strings(brass(), "0:{r3}*7@20<-3>1!60 0:{f3}*7@20<-3>1!44")
    return far_away(sweep(x, 300, 1500, 2 * r.piece.bar, peak=1.0), "siren", 6.0, 1.0, 0.0, 1800)


def sig_sky(heat):
    def f(r):
        y = level(sequence(r, (0.25, 0.6, 1.0)[heat - 1]), -30)
        a = r.strings(brass() if heat > 1 else pads(), "0:{r2}*7.4!64 0:{f2}*7.4!46 0:{p1}*7.4!42 0:{p2}*7.4!42 0:{p3}*7.4!42" + (" 0:{r4}*7.4!30" if heat > 2 else ""))
        y = y + level(warm(a, "sig sky", 280, (900, 1600, 2800)[heat - 1], 2 * r.piece.bar), -29)
        return y + level(siren(r), -34) if heat > 1 else y
    return f


def sig_guitar3(r):
    loud_ = many(r, "0:{r2}+{f2}+{r3}+{n3}*2.4!96 2.5:{r2}+{f2}+{r3}+{n3}*1.4!88 | 0:{r2}+{f2}+{r3}+{t3}*2.4!96 2.5:{r2}+{f2}+{r3}*.9!86 3.5:{r2}+{f2}*.45!86", "sig wall", 36, 0.5, 0.95, 0.5)
    run = bass_amp(r.strings(bari(), "|".join([" ".join(f"{i / 4:g}:{{r2}}*.2.!{82 if i % 4 == 0 else 60}" for i in range(16))] * 2), "run"), "run", 30, 0.45)
    return level(loud_, -18) + level(run, -25)


HOLLOW = {"kick": "8....... ........", "tom4": "........ ........", "side": "........ 4......."}
WIDE = {"kick": "9.....5. .....6..", "side": "........ 8.......", "hat": "5.3.4.3. 5.3.4.3.", "tom4": "........ ........"}
GIANT = {"kick": "9.....7. ..7..6..", "rim": "........ 9.......", "ride": "7...6... 7...6...", "snare": "....2..3 ......2.", "foot": "..4...4. ..4...4."}
ENDS = {"kick": "9..7..7. ..7.7.7.", "rim": "........ 9.......", "crash": "8...7... 8...7...", "tom4": "....8..8 ....7.7.", "open": "..5...5. ..5...5."}
SIGNAL = make("signal", 112, Feel(late=0.007, drift=0.003, scatter=0.003, swing=0.0, uneven=0.09),
              chords={"e": ("e", "g", "b", "gb"), "c": ("c", "e", "g", "b"), "a": ("a", "c", "e", "b"), "g": ("g", "b", "d", "a"), "d": ("d", "gb", "a", "e"), "b": ("b", "d", "gb", "a"), "f": ("f", "a", "c", "e")},
              plain=[("e", "c", "g", "d"), ("e", "c", "a", "b"), ("e", "g", "d", "a"), ("e", "a", "c", "d"), ("e", "d", "c", "g")],
              dark=[("a", "e", "c", "f"), ("c", "d", "e", "f"), ("a", "c", "g", "f"), ("c", "g", "a", "f")],
              scale="e gb g a b c d", range_=("a3", "g5"), floor="d1", space=0.08, level={"drums": (-29, -24, -20, -17)},
              layers={"air": (-25.5, sig_air, 5.0), "sky1": (-26.5, sig_sky(1), 4.0), "sky2": (-24.5, sig_sky(2), 4.0), "sky3": (-22.5, sig_sky(3), 4.0),
                      "bass1": (-24, lambda r: fuzz_bass(r.strings(four(), "0:{r1}*3.9!84 | 0:{r1}*2.4!78 2.5:{f1}*1.4!66"), "sig b1", 26, 0.35, 0.2), 0.8),
                      "bass2": (-20.5, lambda r: fuzz_bass(r.strings(four(), "0:{r1}*1.4!90 1.5:{r1}*.9!72 2.5:{r1}*.45!66 3:{r2}*.9!74 | 0:{r1}*1.4!88 1.5:{r1}*.9!70 2.5:{f1}*1.4!76"), "sig b2", 32, 0.65, 0.4), 0.6),
                      "bass3": (-19, lambda r: under(r, "|".join([" ".join(f"{i / 4:g}:{{r1}}*.24!{92 if i % 4 == 0 else 64}" for i in range(16))] * 2), 0.9, 1.1), 0.4),
                      "guitar0": (-34, picked("2:{r2}*4!48 | 0:{n3}*4!40 2:{t3}*3!38", "sig0", 14, 0.8), 3.5),
                      "guitar1": (-27.5, picked("0:{r2}*3!62 1.5:{f2}*2!48 2.5:{r3}*2!52 3.5:{n3}*2!46 | 0:{t3}*3!56 1.5:{r3}*2!46 2.5:{f2}*1.5!48", "sig1", 22, 0.6), 3.0),
                      "guitar2": (-21, lambda r: many(r, "0:{r2}+{f2}+{n3}*3.4!88 3.5:{r2}*.45!66 | 0:{r2}+{f2}+{t3}*2.4!84 2.5:{r2}+{f2}*1.4!76", "sig2", 30, 0.42), 1.8),
                      "guitar3": (-18.5, sig_guitar3, 1.8)},
              voices={"calm": (-21.5, glass, 0, 3.0), "chest": (-19.5, chest, -12, 1.8), "high": (-20, storm, 0, 2.5)},
              kit={0: drums(HOLLOW, dict(HOLLOW, tom4="........ ......5."), dict(HOLLOW, tom4="........ ....4.5."), dict(HOLLOW, tom3="........ ....3.4.", tom4="........ .......5"), "4"),
                   1: drums(WIDE, dict(WIDE, kick="9.....5. ..6..6.."), dict(WIDE, tom4="........ ......65"), dict(WIDE, side="........ 8.......", snare="........ ..334455", tom4="........ ......66"), "6"),
                   2: drums(GIANT, dict(GIANT, kick="9.....7. ..7..77."), dict(GIANT, tom4="........ ....6..7"), {"kick": "9.....7. 9..9..9.", "rim": "........ 9.......", "snare": "........ ..667788", "tom3": "........ ...7..7.", "tom4": "........ .....8.9"}, "8"),
                   3: drums(ENDS, dict(ENDS, kick="9..7..7. ..7.7777"), dict(ENDS, rim="........ 9.....77"), {"kick": "9..7..7. 9.9.9.99", "rim": "........ 9.667899", "crash": "8...7... ........", "tom3": "....7..7 .7.7.7.."}, "9")})
SIGNAL.sing = calm_to_storm("calm")
