"""Five directions for band.py. The atmosphere, the chords and the way a tune is made are those of postrock.py; new are riffs that are
played in one go through amplifiers made for a bass, and for each direction another way to go wild when the race does.

    ashroad      126, d      math rock: riffs in fives, sevens and nines against a drummer who holds the four, sudden stops
    cathedral    138, c      blues: a shuffle like a goods train, riffs in triplets, stops
    shadow       108, c      Long Shadow (directions.py) with a tune and a sky: a riff that rolls from the first moment, then twice as many strokes
    crooked      108, c      Long Shadow, riffs by hand, the tune played in one go; wheel to wheel cymbal and bass run at twice the speed, crooked jazz
    signal       112, e      slow jazz from the end of the world: a cymbal that swings, a bass that walks; then fours over threes on the toms

`write` returns two bars for one level of the race. A riff comes from a shelf of SHELF patterns for each level, put together by rules from a
number, so that they can be recorded once; which ones a race takes from it, over which chords and in which order, is drawn while it runs. One
riff is the riff of the race: it is there at the start and comes back."""
from dataclasses import fields

import numpy as np

import postrock
from band import BEAT, METAL, SLOT, Band, Hit, Phrase
from endless import NAMES, name
from lowsun import body, cab, deep, hollow, kit as old_kit, one_riff
from play import RATE, Feel, pitch
from postrock import STILL, bass_amp, chest, glass, have_body, level, lonely, picked, storm, warm
from race import bari, four, green, hard_kit, have, playing, riff, scream, tuned, under
from rigs import _even, far_away, fuzz_bass, heavy, stack
from tone import crush, echo, eq, fuzz, room, speaker, spring, stereo, tame, tremolo, valve, wow

SHELF = 16

# --- Guitars -----------------------------------------------------------------------------------------------------------


def roll_on(r, text):
    """Two players, one line, dark and thick: the sound of Low Sun and Long Shadow."""
    return eq(one_riff(r, text, "roll on", 27), ("high", 70), ("bell", 1300, 0.7, 2.0))


def flat_out(r, text):
    """The same two, and the wall at both sides."""
    y = riff(r, text, "flat out", 35, tone=0.55, thick=0.8)
    return eq(y + eq(one_riff(r, text, "flat out deep", 30), ("high", 80)) * 0.8, ("high", 95), ("bell", 300, 0.8, -1.5))


SIDES = tuple(tuned(w, "c2", "g2", "c3", "f3", "a3", "d4") for w in ("wall", "green"))      # As in directions.py
DEEP = tuned("bari", "c1", "g1", "c2", "f2", "a2", "d3")


def shoulder(r, text):
    return riff(r, text, "shoulder", 34, tone=0.5, thick=0.9, sides=SIDES, middle=DEEP)


def uphill(r, text):
    return riff(r, text, "uphill", 38, tone=0.7, thick=0.8, sides=SIDES, middle=DEEP)


def strings_ringing(wet):
    return lambda r, text: picked(text, "ringing", 17, wet)(r)


def burn(r, key, beats, take):
    """The tune through two bass amplifiers, a finger that leans on the string, a tape echo and a lot of land."""
    y = 0
    for side, who in ((-1, have_body), (1, green)):
        x = r.strings(who(), f"0:{key}*{beats}{'<-1' if take else ''}~{11 if beats > 1.2 else 0}!92", f"{side}", feel=STILL)
        y = y + stereo(eq(_even(cab(x, f"burn{side}", 28, 0.42, 4600)), ("high", 130), ("bell", 1500, 0.8, 2.0)), side * 0.35)
    y = tame(y, 10)
    e = echo(y, 45 / r.piece.bpm, 0.4, 2300)
    return y + e * 0.34 + room(y + e * 0.4, "land", 3.6, 0.03, 2700, early=0.3) * 0.3


def noir(r, key, beats, take):
    """A low guitar whose loudness trembles, in an empty bar with a broken neon sign."""
    x = r.strings(bari(), f"0:{key}*{beats}<-1~10!76", feel=STILL)
    y = tremolo(eq(_even(speaker(valve(_even(x), 17, 0.2), "noir", 1.0, 1.5)), ("bell", 1500, 0.8, 3.0)), r.piece.bpm / 60 * 3, 0.55)
    y = stereo(tame(y, 11), -0.1)
    e = echo(y, 45 / r.piece.bpm, 0.45, 2200)
    return y + spring(y.mean(1), "tank") * 0.3 + e * 0.4 + room(y + e * 0.4, "bar", 3.6, 0.03, 2600, early=0.3) * 0.4


def feedback(r, key, beats, take):
    """The guitar leans on its amplifier, and slowly the octave takes over."""
    up = name(pitch(key) + 12)
    x = r.strings(green(), f"0:{key}*{beats}@25~8!80 0:{up}*{beats}@60~14!80", feel=STILL)
    y = stereo(_even(speaker(fuzz(x, 36, 0.4, 0.2), "feedback", -1.0, 1.6)))
    return far_away(wow(y, 2.0), "feedback", 4.0, 0.9, 0.3, 2800)


def chug(r, key, beats, take):
    x = r.strings(bari(), f"0:{key}*{beats}.!{(90, 80, 86)[take]}", feel=STILL)
    y = bass_amp(x, "chug", 28, 0.4, 0, 0.5)
    return tame(y + room(y, "chug", 0.5, 0.006, 3000) * 0.1, 10)


# The tune in one go: `sing` writes it as a hand would play it, these are the amplifiers

def cry(r, text):
    """The lead of Long Shadow: one string that howls, its octave in the fuzz. Without the nose (500 to 1000 Hz), which makes a horn of it."""
    y = scream(r, text, "cry")
    return eq(y, ("bell", 720, 0.7, -6.0), ("bell", 3200, 0.8, -2.5), ("highshelf", 5000, 0.7, -3.0)) + room(y, "cry land", 3.4, 0.03, 2400, early=0.3) * 0.24


def low_cry(r, text):
    """The tune on thick strings, by two: cabinets made for a bass below, a guitar loudspeaker with teeth above. Without the nose."""
    y = 0
    for side, who in ((-1, deep), (1, body)):
        x = r.strings(who(), text, f"low{side}")
        y = y + stereo(cab(x, f"low{side}", 30, 0.4, 4200), side * 0.4) * 0.7
        y = y + stack(x, f"low top{side}", side * 0.55, 36, 0.7, 0.06, clean_low=0)
    y = eq(y, ("bell", 700, 0.7, -6.5), ("bell", 1900, 0.7, 2.5))
    y = tame(y, 10)
    return y + echo(y, 45 / r.piece.bpm, 0.35, 2200) * 0.28 + room(y, "low land", 2.6, 0.03, 2500) * 0.2


def hum(r, text):
    """An amplifier that is turned up while one low fifth rings: nothing but strings, magnets and a loudspeaker."""
    y = one_riff(r, text, "hum", 34, 0.6)
    n, a = float(text.split("*")[1].split("!")[0]) * 60 / r.piece.bpm, r.piece.bar
    t = np.clip((np.arange(len(y)) / RATE - a) / n, 0, 1)
    return tremolo(y * (0.12 + 0.88 * t ** 1.4)[:, None].astype(np.float32), r.piece.bpm / 60 * 2, 0.35)


def crooked(r, text):
    """The uphill amplifiers for quick notes: the mud and the glare taken out, so that every note is a note."""
    return eq(uphill(r, text), ("bell", 330, 0.8, -4.0), ("bell", 3000, 0.7, -2.0), ("highshelf", 6000, 0.7, -3.0), ("bell", 720, 0.8, -3.0))


def stabs(r, text):
    """Chords thrown in from the side: fifths, as fat as the riff of the road, so that they do not turn into funk."""
    return eq(riff(r, text, "stab", 36, tone=0.45, thick=1.0, sides=SIDES, middle=DEEP), ("bell", 330, 0.8, -3.0), ("bell", 3000, 0.7, -2.5))


def alone(r, text):
    """A hollow guitar at the edge of breaking up, a tape echo and a lot of land."""
    x = r.strings(hollow(), text, "alone")
    y = eq(_even(speaker(valve(_even(x), 18, 0.2), "alone", 0.0, 1.5)), ("bell", 320, 0.7, 2.0), ("highshelf", 3000, 0.7, 2.0))
    y = stereo(tame(y, 11), -0.12)
    e = echo(y, 45 / r.piece.bpm, 0.52, 2300)
    return wow(y + e * 0.55 + room(y + e * 0.5, "land", 4.5, 0.04, 2800, early=0.2) * 0.5, 1.2)


def neon(r, text):
    """The low guitar whose loudness trembles, in an empty bar."""
    x = r.strings(deep(), text, "neon")
    y = tremolo(eq(_even(speaker(valve(_even(x), 18, 0.2), "neon", 1.0, 1.5)), ("bell", 1500, 0.8, 3.0)), r.piece.bpm / 60 * 3, 0.5)
    y = stereo(tame(y, 11), -0.1)
    e = echo(y, 45 / r.piece.bpm, 0.45, 2200)
    return y + spring(y.mean(1), "tank") * 0.28 + e * 0.4 + room(y + e * 0.4, "bar", 3.6, 0.03, 2600, early=0.3) * 0.38


def drummer(level):
    """Two bars of the kit in one room. Softly from the old kit with its loose skins, loud as in race.py: skins torn, metal kept out of the dirt."""
    def f(r, text):
        blows = [(int(t) / BEAT, k, int(v) / 9, 0.010 if k in ("snare", "rim") else 0.0) for t, k, v in (w.split(":") for w in text.split())]
        def rig(kit_, which, **how):
            return heavy(r.drums(kit_, [b for b in blows if (b[1] in METAL) in which], r.piece.feel), **how)
        if level < 3:
            return eq(rig(old_kit(), (True, False), name="garage", dirt=0.2 + 0.08 * level, space=0.3, seconds=1.0, dark=2, push=3 + level), ("highshelf", 3500, 0.7, 4.0))
        y = rig(have("hard", hard_kit), (False,), name="hangar", dirt=0.7, space=0.2, seconds=0.6, push=6)
        y = tame(y + eq(crush(y, 20.0, 180, 9000), ("high", 900)) * 0.2, 12)
        if any(b[1] in METAL for b in blows):
            z = eq(rig(have("hard", hard_kit), (True,), name="hangar", dirt=0.0, space=0.1, seconds=0.5, push=1.5), ("high", 350))
            y = y + z * (playing(y) / playing(z) * 10 ** (-10 / 20))
        return y
    return f


def loose(r, text):
    """The drummer alone, before the last lap: heavy hands, small strokes before the big ones, everything a little early or late, in a garage."""
    blows = []
    for t, k, v in (w.split(":") for w in text.split()):
        b, v = int(t) / BEAT, int(v) / 9
        blows.append((b, k, v, 0.004))
        if v > 0.7 and k in ("snare", "tom3", "tom4") and b > 0.1:
            blows.append((b - 0.05, k, v * 0.4, 0.0))
    y = heavy(r.drums(have("hard", hard_kit), sorted(blows), Feel(0.008, 0.012, 0.011, 0.25, 0.2)), "garage", dirt=0.9, space=0.42, seconds=1.1, dark=1.5, push=6)
    return tame(y, 12)


def bassist(level):
    def f(r, text):
        if level == 3:
            return under(r, text, 0.7, 1.2)
        return fuzz_bass(r.strings(four(), text), f"id b{level}", 21 + 4 * level, 0.15 + 0.18 * level, 0.1 + 0.14 * level)
    return f


def bass(dirt):
    def f(r, key, beats, take):
        return fuzz_bass(r.strings(four(), f"0:{key}*{beats}!92", feel=STILL), "id bass", 22 + 12 * dirt, 0.15 + 0.6 * dirt, 0.2 + 0.25 * dirt)
    return f


# --- Writing for the rhythm section --------------------------------------------------------------------------------------


class Writer:
    triplets = False
    RIFFS = {2: "riff2", 3: "riff3"}

    def __init__(self, P, rng):
        self.P, self.rng = P, rng
        self.own = {v: int(rng.integers(SHELF)) for v in (1, 2, 3)}         # The riffs of this race
        self.form(True)

    def pick(self, options):
        return options[int(self.rng.integers(len(options)))]

    def chance(self, p):
        return self.rng.uniform() < p

    def form(self, first=False):
        """Which patterns the next four phrases use: the one of the race at the start and on the last lap, and half of the time."""
        self.now = {v: self.own[v] if first or self.chance(0.4) else int(self.rng.integers(SHELF)) for v in (1, 2, 3)}
        self.other = {v: int(self.rng.integers(SHELF)) for v in (1, 2, 3)}

    # Notes -----------------------------------------------------------------------------------------------------------
    def low(self, c):
        """The root for a bass: c1 to b1."""
        k = pitch(self.P.tones(c)["r1"])
        return k - 12 if k >= 36 else k

    def degree(self, c, d):
        """Semitones above the root: R 3 4 5 7 as the chord and the scale have them, O the octave, T the third above it, x the scale note below."""
        root, third, fifth, colour = (NAMES.index(n) for n in self.P.chords[c])
        up = lambda k: (k - root) % 12
        scale = {up(NAMES.index(n)) for n in self.P.scale.split()}
        own = {up(k) for k in (third, fifth, colour)}
        seventh = next((k for k in (10, 11) if k in own), next((k for k in (10, 9, 11) if k in scale), 10))
        fourth = 5 if 5 in scale else up(third)
        return {"R": 0, "3": up(third), "4": fourth, "5": up(fifth), "7": seventh, "O": 12, "T": 12 + up(third), "x": -2 if 10 in scale else 0}[d]

    def played(self, c, notes, tail=0.0):
        """A score for the guitars. notes: (tick, tone, ticks, strength, how): how is P for a fifth on it, x for damped, '' for one string."""
        root = self.low(c) + 12
        out = []
        for t, tone, n, s, how in notes:
            k = root + self.degree(c, tone)
            who = name(k) + ("+" + name(k + 7) if how == "P" and tone in "R" else "")
            beats = 0.2 if how == "x" else max(0.2, n / BEAT - 0.03 + tail)
            out.append(f"{t / BEAT:.3f}:{who}*{beats:.2f}{'.' if how == 'x' else ''}!{int(s)}")
        return " ".join(out)

    def howl(self, line):
        """What is left of the tune when everything burns: one or two notes in a bar, each held until the next, slid into from far below."""
        best = {}
        for b, k, n, s in line:
            h = 0 if b < 4 else int(b // 2)                 # One in the first bar, two in the second
            if h not in best or n > best[h][2]:
                best[h] = b, k, n, s
        kept = [best[h] for h in sorted(best)]
        kept = [x for i, x in enumerate(kept) if i == 0 or x[1] != kept[i - 1][1]]
        out = []
        for i, (b, k, n, s) in enumerate(kept):
            n = (kept[i + 1][0] if i + 1 < len(kept) else 8) - b
            far = k - kept[i - 1][1] if i else 5
            out.append(f"{b:.3f}:{name(k)}*{n * 0.95:.2f}<-{min(4, max(1, abs(far)))}~14!{88 if n >= 2 else 84}")
        return " ".join(out)

    def sing(self, line):
        """The tune as a hand plays it. line: (beat, key, beats, strength). Long notes shake and are leant into, quick neighbours are
        hammered on, after a leap the finger slides, and every note reaches the next."""
        out = []
        for j, (b, k, n, s) in enumerate(line):
            before = line[j - 1] if j else None
            gap = line[j + 1][0] - b if j + 1 < len(line) else 8 - b
            n = min(max(n, 0.3), gap)
            far = abs(k - before[1]) if before else 9
            how = ""
            if before and b - before[0] <= 0.55 and 0 < far <= 2:
                how = "h"
            elif n >= 1.4 or far >= 5:
                how = "<-2" if n >= 1.4 and far >= 3 else "<-1"
            out.append(f"{b:.3f}:{name(k)}*{n * 0.98:.2f}{how if how != 'h' else ''}{'~17' if n >= 1.4 else ''}!{round(100 * s)}{'h' if how == 'h' else ''}")
        return " ".join(out)

    # Drums -----------------------------------------------------------------------------------------------------------
    def ticks(self, start, end=SLOT):
        """Where a fill may strike: sixteenths, or triplets."""
        return range(start, end, 4 if self.triplets else 3)

    def fill(self, out, start, strong=1.0):
        """The end of a line: what the drummer did stops, and he runs down the toms. The last backbeat is always there."""
        out[:] = [h for h in out if isinstance(h, Phrase) or h.what is not None or h.tick < start]
        ticks = list(self.ticks(start))
        rng = np.random.default_rng(int(self.rng.integers(5)))      # One of five
        kinds = (("snare", "tom3", "tom4"), ("snare", "snare", "tom4"), ("tom3", "tom4", "tom4"), ("snare", "tom2", "tom3"))[int(rng.integers(4))]
        for i, t in enumerate(ticks):
            u = i / len(ticks)
            if t == 84:
                out.append(Hit(t, "rim", None, strength=0.95 * strong))
            elif rng.uniform() < 0.84 or i == 0:
                out.append(Hit(t, kinds[int(u * 3)], None, strength=strong * (0.5 + 0.45 * u) * (1.0 if t % BEAT == 0 else 0.86)))
            if t % BEAT == 0:
                out.append(Hit(t, "kick", None, strength=0.7 * strong))

    def roll(self, k, of):
        """Half a bar into the last lap; k: how many of them have gone before."""
        return [Hit(t, "snare" if t % 12 or k == 0 else "tom4", None, strength=min(1.0, 0.5 + 0.2 * k + 0.018 * t)) for t in self.ticks(0, 24)] + [Hit(t, "kick", None, strength=0.85) for t in (0, 12)]

    def countdown(self, c, left):
        """Engines are running: a pulse that grows, a guitar about to feed back, then four strokes of the sticks and a run."""
        out, low = [], self.low(c) + 12
        step = 4 if self.triplets else 3
        for t in range(0, SLOT, step * 2 if left > 1 else step):
            u = (t + SLOT * (2 - min(left, 2))) / (2 * SLOT)
            out.append(Hit(t, "chug", low, 0.25, (0.45 + 0.5 * u) * (1 if t % BEAT == 0 else 0.8), 0.0, -7 + 7 * u))
            if t % BEAT == 0:
                out.append(Hit(t, "tom4" if t % 24 else "kick", None, strength=0.35 + 0.45 * u))
        if left == 1:
            out.append(Hit(0, "feedback", low + 24, 8, 0.8))
            out += [Hit(48 + 12 * i, "side", None, strength=0.9) for i in range(4)]
            for i, t in enumerate(range(72, SLOT, step)):
                out.append(Hit(t, "snare", None, strength=0.45 + 0.07 * i))
            out.append(Hit(84, "deep", self.low(c), 1, 0.9))
        return out

    def arpeggio(self, c, n, step, lay):
        """Single strings left ringing; the figure is `lay` notes long and wanders against the bar."""
        rng = np.random.default_rng(1000 + n)
        k = self.P.tones(c)
        pool = [k[x] for x in ("r2", "f2", "r3", "n3", "t3", "f3")]
        way = [0]
        while len(way) < lay:
            j = int(rng.integers(1, len(pool)))
            if j != way[-1]:
                way.append(j)
        out = []
        for i, t in enumerate(range(0, SLOT, step)):
            if i % 16 in (15,) or (i % lay == lay - 1 and n % 2):
                continue
            out.append(f"{t / BEAT:.3f}:{pool[way[i % lay]]}*{1.5 if i % lay else 2.2}!{66 if i % lay == 0 else 52 + 6 * (i % 2)}")
        return " ".join(out)


class Math(Writer):
    """Groups of five, seven or nine sixteenths that fill two bars of four and always meet the one again."""
    WILD = [(7, 7, 7, 7, 4), (5, 5, 5, 5, 5, 7), (7, 5, 7, 5, 8), (9, 9, 9, 5), (7, 7, 10, 8), (7, 9, 7, 9), (5, 7, 5, 7, 8), (6, 5, 6, 5, 6, 4)]
    DRIVE = [(8, 8, 8, 8), (6, 10, 6, 10), (6, 6, 4, 6, 6, 4), (10, 6, 8, 8), (8, 8, 6, 6, 4), (6, 10, 8, 8)]
    # P a fifth, a and b the two notes that lead somewhere, r the root alone, x damped, _ held, - nothing
    FIGURES = {4: ("P__-", "a_b_", "P_r_"), 5: ("P_xa_", "P_-a_", "P_a_-"), 6: ("P__xa_", "P_xP_-", "P_-a_b"), 7: ("P_xP_a_", "P__-a_b", "P_xra_-"),
               8: ("P__xP_a_", "P___a_b_", "P_xP__--"), 9: ("P_xP_xa_b", "P__-P_a_-"), 10: ("P__xP_a_b_", "P____-a_b_", "P_xP_xa_--")}
    PAIRS = ("34", "54", "75", "O7", "57", "43", "7O", "T7")

    def riff(self, level, n):
        """Pattern n of the shelf: (groups, notes with tones instead of keys). The same number is always the same riff."""
        rng = np.random.default_rng(100 * level + n)
        pick = lambda o: o[int(rng.integers(len(o)))]
        groups = pick(self.DRIVE if level == 2 else self.WILD)
        shapes, pairs = {}, [pick(self.PAIRS), pick(self.PAIRS)]
        notes, t = [], 0
        for g, size in enumerate(groups):
            f = shapes.setdefault(size, pick(self.FIGURES[size]))
            a, b = pairs[g % 2 if level == 2 else int(g >= len(groups) - 2)]
            i = 0
            while i < size:
                k = i + 1
                while k < size and f[k] == "_":
                    k += 1
                if f[i] != "-":
                    tone = {"P": "R", "r": "R", "x": "R", "a": a, "b": b}[f[i]]
                    notes.append((3 * (t + i), tone, 3 * (k - i), 92 if i == 0 else 64 if f[i] == "x" else 80, f[i] if f[i] in "Px" else ""))
                i = k
            t += size
        return groups, notes

    def write(self, c, then, i, place, level, push, fill):
        out, d = [], lambda t, k, s: out.append(Hit(t, k, None, strength=s))
        low = self.low(c)
        if level == 1:
            out.append(Phrase("ring", self.arpeggio(c, self.now[1], 6, 5 if self.now[1] % 3 else 3)))
            for t in range(0, SLOT, 6):
                out.append(Hit(t, "bass1", low + (12 if t in (30, 78) else 0), 0.5, 0.88 if t % 24 == 0 else 0.7))
                d(t, "hat", 0.8 if t % 12 == 0 else 0.5)
            for b in range(2):
                for t, s in ((0, .9), (15, .55), (30, .8)):
                    d(48 * b + t, "kick", s)
                d(48 * b + 12, "rim", 0.55)
                d(48 * b + 36, "rim", 0.6)
                if push > 0.2:
                    d(48 * b + 21, "snare", 0.25), d(48 * b + 45, "snare", 0.3)
            if fill:
                self.fill(out, 72, 0.8)
            return out
        n = self.other[level] if place == 2 else self.now[level]
        groups, notes = self.riff(level, n)
        text = self.played(c, notes)
        stop = level == 3 and fill and place in (1, 3)              # Everybody stops, and the drummer runs into the next line
        out.append(Phrase(self.RIFFS[level], text, 1.2, 73 if stop else SLOT))
        starts = np.cumsum((0, *groups))[:-1] * 3
        for t, tone, m, s, how in notes:
            if stop and t > 72:
                break
            if how != "x":
                k = low + (self.degree(c, tone) if tone in "R57" else 0)
                out.append(Hit(t, "bass3" if level == 3 else "bass2", k, max(0.25, m / BEAT), 0.92 if t in starts else 0.78))
            elif level == 2:
                out.append(Hit(t, "bass2", low, 0.25, 0.66))
        for g, t in enumerate(starts):
            d(int(t), "kick", 0.95)
            if level == 3:
                d(int(t), "crash" if g % 2 == 0 else "bell", 0.8 if g == 0 else 0.6)
                inner = [u for u, tone, m, s, how in notes if t < u < t + 3 * groups[g] and how == "" and tone != "R"]
                if inner:
                    d(int(inner[0]), "rim", 0.95)
                for u, *_, how in notes:
                    if t < u < t + 3 * groups[g] and how == "P":
                        d(int(u), "kick", 0.8)
        for b in range(8):                                  # Whoever counts along finds the four on the cymbal
            if level == 3:
                d(12 * b, "ride", 0.9)
                d(12 * b + 6, "open" if b % 2 else "ride", 0.5)
            else:
                d(12 * b, "hat" if push < 0.5 else "ride", 0.85), d(12 * b + 6, "hat" if push < 0.5 else "open", 0.6)
                if b % 2:
                    d(12 * b, "rim", 0.92)
                if push > 0.3 and b % 4 == 2:
                    d(12 * b + 9, "snare", 0.32)
        if level == 2 and place != 1:
            out.append(Phrase("ring", self.arpeggio(c, self.now[1], 6, 5 if self.now[1] % 3 else 3), -3.0))
        if i == 0:
            d(0, "crash", 0.85)
        if stop:
            out[:] = [h for h in out if isinstance(h, Phrase) or h.tick <= 72]
        if fill:
            self.fill(out, 84 if stop else 72)
        return out


class Blues(Writer):
    """Everything in triplets. A riff of one bar is a question, its second bar has another end."""
    triplets = True
    MASKS = ("X.xxX.x.", "X.x.xxX.", "XxX.x.x.", "X..xX.xx", "X.xxx...", "X.X.xxx.", "Xx.xX...", "X.xx.xx.")

    @staticmethod
    def at(k):
        return k // 2 * 12 + (8 if k % 2 else 0)

    def riff(self, level, n):
        rng = np.random.default_rng(500 + 100 * level + n)
        pick = lambda o: o[int(rng.integers(len(o)))]
        order, a, b = "R3457O", pick(self.MASKS), pick(self.MASKS)
        masks = [a, a[:4] + b[4:]]
        notes, line = [], {}
        for bar, mask in enumerate(masks):
            p = 0
            for k, m in enumerate(mask):
                if m == ".":
                    continue
                if m == "X":
                    p, tone, how = 0, "R", "P"
                elif bar and k < 4:
                    tone, how = line[k], ""                 # The question is asked again in the same words
                    p = order.index(tone)
                else:
                    p = min(5, max(1, p + int(pick((1, 1, 2, -1, 3)))))
                    tone, how = order[p], ""
                line.setdefault(k, tone)
                end = next((j for j in range(k + 1, 8) if mask[j] != "."), 8)
                hold = min(self.at(end) if end < 8 else 48, self.at(k) + (16 if m == "X" else 12)) - self.at(k)
                notes.append((48 * bar + self.at(k), tone, hold, 92 if m == "X" else 78, how))
        if level == 3:                                      # Between them the hand lies on the strings
            there = [(t, t + n_) for t, _, n_, *_ in notes]
            notes += [(t, "R", 4, 62, "x") for t in range(0, SLOT, 4) if t % 12 and not any(a_ <= t < b_ for a_, b_ in there)]
        return None, sorted(notes)

    def form(self, first=False):
        super().form(first)
        self.boogie = self.pick((("R", "R", "5", "5", "7", "7", "5", "5"), ("R", "3", "5", "7", "O", "7", "5", "3"), ("R", "R", "3", "4", "5", "5", "7", "5"), ("R", "O", "7", "5", "R", "O", "5", "4")))
        self.stops = self.chance(0.6)
        self.feet = self.pick(((0, 8, 12, 20, 24, 32, 36, 44), (0, 4, 8, 24, 28, 32, 44), (0, 8, 20, 24, 32, 44), (0, 16, 20, 24, 40, 44)))

    def write(self, c, then, i, place, level, push, fill):
        out, d = [], lambda t, k, s: out.append(Hit(t, k, None, strength=s))
        low = self.low(c)
        if level == 1:                                      # The train: the snare runs, the bass walks
            out.append(Phrase("ring", self.arpeggio(c, self.now[1], 8, 4 if self.now[1] % 2 else 5)))
            for k in range(16):
                t = self.at(k)
                d(t, "snare", (0.34 if k % 2 == 0 else 0.24) if k % 4 != 2 else 0.6)
                if k % 2 == 0:
                    d(t, "kick", 0.75 if k % 4 == 0 else 0.5)
                    d(t, "foot", 0.7 if k % 4 == 2 else 0.3)
                    out.append(Hit(t, "bass1", low + self.degree(c, self.boogie[k // 2]), 1, 0.85 if k % 8 == 0 else 0.72))
                elif push > 0.3 and k % 4 == 3:
                    out.append(Hit(t, "bass1", low, 0.25, 0.55))
            if fill:
                self.fill(out, 72, 0.8)
            return out
        stop = level == 3 and self.stops and place in (1, 3) and i == 2         # The old trick: one blow, and the tune is alone
        _, notes = self.riff(level, self.other[level] if place == 2 else self.now[level])
        out.append(Phrase(self.RIFFS[level], self.played(c, notes), 1.2, 14 if stop else SLOT))
        if stop:
            for t in (0, 48):
                d(t, "kick", 1.0), d(t, "crash", 0.85), d(t, "rim", 0.9)
                out.append(Hit(t, "bass3", low, 1, 0.95))
            for t in range(12, SLOT, 12):
                d(t, "foot", 0.8)
            for t in (80, 84, 88, 92):
                d(t, "snare", 0.4 + 0.012 * (t - 60))
            return out
        for t, tone, m, s, how in notes:
            if how != "x":
                out.append(Hit(t, "bass3" if level == 3 else "bass2", low + self.degree(c, tone), max(0.25, min(1.0, m / BEAT)), 0.9 if how == "P" else 0.78))
        for b in range(8):
            t = 12 * b
            d(t, "crash" if level == 3 and b % 2 == 0 else "ride" if level == 3 or push > 0.5 else "hat", 0.62 if level == 3 else 0.85)
            d(t + 8, "open" if level == 3 else "hat", 0.6)
            if b % 2:
                d(t, "rim", 0.92)
            if level == 2 or b % 2 == 0:
                d(t + 4, "snare", 0.26)
            if level == 2 and b % 2 == 0:
                d(t, "kick", 0.9)
            if level == 2 and b % 4 in (1, 3):
                d(t + 8, "kick", 0.75)
        if level == 3:
            for b in range(2):
                for t in self.feet:
                    d(48 * b + t, "kick", 0.95 if t % 12 == 0 else 0.72)
            if place == 2:                                  # Against it: the toms roll underneath
                for t in range(0, SLOT, 4):
                    if t % 24 != 12:
                        d(t, "tom4" if t % 12 == 0 else "tom3", 0.62 if t % 12 == 0 else 0.45)
        elif place != 1:
            out.append(Phrase("ring", self.arpeggio(c, self.now[1], 8, 4 if self.now[1] % 2 else 5), -3.0))
        if i == 0:
            d(0, "crash", 0.85)
        if fill:
            self.fill(out, 72)
        return out


class Jazz(Blues):
    """The cymbal swings and the bass walks, slowly and in the dark. When it burns, everything comes in fours over the threes."""
    MASKS = ("X...x.x.", "X..xx...", "X...X.xx", "X.x..x..", "X....xx.", "X..xX...")
    COMP = ((20, 44), (8, 32), (32, 44), (8, 20, 44), (16, 40))

    def form(self, first=False):
        super().form(first)
        self.comp = [self.pick(self.COMP), self.pick(self.COMP)]

    def walk(self, c, then):
        """A note for every beat: the root, notes of the chord on the strong ones, and from close by into the next root."""
        lo, goal = self.low(c), self.low(then)
        chord = {NAMES.index(x) for x in self.P.chords[c]}
        scale = {NAMES.index(n) for n in self.P.scale.split()}
        pcs = chord | {k for k in scale if (k - 1) % 12 not in chord and (k + 1) % 12 not in chord - scale}
        steps = [k for k in range(min(lo, goal) - 3, lo + 17) if k % 12 in pcs]
        into = [k for k in (goal - 2, goal - 1, goal + 1, goal + 2) if k % 12 in scale | chord] or [goal - 1]
        best = None
        for _ in range(60):
            w = [lo]
            for j in range(1, 7):
                near = [k for k in steps if 0 < abs(k - w[-1]) <= 5 and (j % 2 or k % 12 in chord)] or [lo + 12 if w[-1] != lo + 12 else lo]
                w.append(self.pick(near))
            w.append(self.pick(into))
            cost = 2 * max(0, abs(w[7] - w[6]) - 4) + sum(abs(a - b) > 4 for a, b in zip(w, w[1:])) + 2 * (8 - len(set(w))) + self.rng.uniform()
            if best is None or cost < best[0]:
                best = cost, w
        return [max(24, k) for k in best[1]]

    def write(self, c, then, i, place, level, push, fill):
        out, d = [], lambda t, k, s: out.append(Hit(t, k, None, strength=s))
        low = self.low(c)
        line = self.walk(c, then)
        if level < 3:
            for b in range(8):                              # ding, ding-a
                d(12 * b, "ride", 0.9 if b % 2 else 0.78)
                if b % 2:
                    d(12 * b + 8, "ride", 0.6), d(12 * b, "foot", 0.9)
            for b in range(2):
                for t in self.comp[b]:
                    d(48 * b + t, "snare", 0.32 if level == 1 else 0.42)
            for k, key in enumerate(line):
                out.append(Hit(12 * k, "bass1" if level == 1 else "bass2", key, 1, 0.86 if k % 4 == 0 else 0.74))
        if level == 1:
            for b in range(2):
                d(48 * b, "kick", 0.75), d(48 * b + 32, "kick", 0.5), d(48 * b + 12, "side", 0.6), d(48 * b + 36, "side", 0.75)
            if place != 1:
                out.append(Phrase("ring", self.arpeggio(c, self.now[1], 12, 3 if self.now[1] % 2 else 5), 0.0))
            if fill:
                self.fill(out, 84, 0.75)
            return out
        n = self.other[level] if place == 2 else self.now[level]
        _, notes = self.riff(level, n)
        if level == 2:
            out.append(Phrase("riff2", self.played(c, notes), 1.2))
            for b in range(2):
                d(48 * b, "kick", 0.95), d(48 * b + 20, "kick", 0.75), d(48 * b + 32, "kick", 0.85)
                d(48 * b + 12, "rim", 0.9), d(48 * b + 36, "rim", 0.95)
            if push > 0.4:
                for t in range(4, SLOT, 12):
                    d(t, "snare", 0.25)
        else:                                               # Six blows of four triplets each over the eight beats
            strong = [(t, "R" if t % 48 == 0 else "R5437O"[(n + t // 16) % 6], 12, 94, "P" if t % 48 == 0 or (n + t // 16) % 6 == 0 else "") for t in range(0, SLOT, 16)]
            damped = [(t, "R", 4, 66 if t % 12 else 74, "x") for t in range(0, SLOT, 4) if t % 16 == 12]
            out.append(Phrase("riff3", self.played(c, sorted(strong + damped)), 1.2))
            for t, tone, *_ in strong:
                out.append(Hit(t, "bass3", low + (self.degree(c, tone) if tone in "R5" else 0), 0.75, 0.94))
                out.append(Hit(t + 12, "bass3", low, 0.25, 0.72))
                d(t, "kick", 0.95), d(t, "crash" if t % 48 == 0 else "bell", 0.72)
                d(t + 4, "tom3", 0.36), d(t + 8, "tom4", 0.46), d(t + 12, "tom4", 0.34)
            for b in range(8):
                d(12 * b, "ride", 0.85)
                if b % 2:
                    d(12 * b, "rim", 0.95)
                    d(12 * b + 8, "snare", 0.4)
        if i == 0:
            d(0, "crash", 0.85)
        if fill:
            self.fill(out, 72)
        return out


class Road(Math):
    """Low Sun on wheels: a riff that rolls from the first moment. When it burns, the drummer strikes twice as often and the bars break up."""
    DRIVE = [(8, 8, 8, 8), (6, 10, 6, 10), (10, 6, 8, 8), (6, 10, 8, 8), (8, 8, 6, 10), (10, 6, 10, 6)]
    PAIRS = ("34", "4x", "54", "75", "57", "43", "7O")

    def write(self, c, then, i, place, level, push, fill):
        out, d = [], lambda t, k, s: out.append(Hit(t, k, None, strength=s))
        low = self.low(c)
        groups, notes = self.riff(3 if level == 3 else 2, self.other[level] if place == 2 else self.now[level])
        if level == 1:                                      # The same riff with half of its words
            notes = [v for v in notes if v[4] == "P" or v[0] % 48 >= 36]
        stop = level == 3 and fill and place in (1, 3)
        out.append(Phrase(f"riff{level}", self.played(c, notes), 0.0, 73 if stop else SLOT))
        starts = [int(v) for v in np.cumsum((0, *groups))[:-1] * 3]
        for t, tone, m, s, how in notes:
            if stop and t > 72:
                break
            if how != "x" or level == 2:
                out.append(Hit(t, f"bass{level}", low + (self.degree(c, tone) if tone in "R57x4" and how != "x" else 0), max(0.25, m / BEAT), (0.92 if t in starts else 0.78) if how != "x" else 0.62))
        for b in range(2):
            o = 48 * b
            if level < 3:
                for t, s in ((0, 1.0), (18, 0.75), (30, 1.0 if level == 2 else 0.9), (33, 0.55)) + (((42, 0.75),) if level == 2 else ()):
                    d(o + t, "kick", s)
                for t in (12, 36):
                    d(o + t, "rim", 1.0 if level == 2 else 0.86)
                for t, s in ((21, 0.32), (27, 0.42), (45, 0.3)):
                    d(o + t, "snare", s)
                for t in range(0, 48, 6):
                    d(o + t, "open" if level == 2 and t % 12 == 0 and push > 0.4 else "ride", 0.78 if t % 12 == 0 else 0.45)
            else:
                for t in range(0, 48, 6):
                    d(o + t, "open" if t % 24 == 0 else "ride", 0.85 if t % 12 == 0 else 0.6)
                for t in (6, 18, 30, 42):
                    d(o + t, "rim", 0.97)
                for t in (0, 12, 24, 36):
                    d(o + t, "kick", 1.0)
        if level == 3:
            for t in starts:
                d(t, "crash" if t in (0, 48) else "bell", 0.8), d(t, "kick", 1.0)
        if i == 0:
            d(0, "crash", 0.85)
        if stop:
            out[:] = [h for h in out if isinstance(h, Phrase) or h.tick <= 72]
        if place == 2 and level < 3:
            out.append(Phrase("ring", self.arpeggio(c, self.now[1], 6, 5 if self.now[1] % 3 else 3), -2.0))
        if fill:
            self.fill(out, 84 if stop else 72, 0.85 if level == 1 else 1.0)
        return out


def row(text):
    """A drum figure of sixteenths as in score.py, as (tick, strength)."""
    return [(3 * i, int(v) / 9) for i, v in enumerate(text.replace(" ", "")) if v != "."]


class Crooked(Road):
    """Long Shadow until somebody is beside you. Then cymbal and bass run at twice the speed, and everybody plays one crooked line."""
    # The riffs of the road, by hand. A digit is a note of the scale over the root (8 the octave), ^ a fifth on it, x damped, _ held
    ASK = ("0^ _ _ x 0^ _ 3^ _ _ _ x x 4^ _ 3^ _", "0^ _ - 0 3 _ - - 4 _ _ 3 _ 0 - -", "0^ _ _ _ _ _ _ _ - - - - 3 _ 4 _", "0^ _ x 0 _ x 7 _ 0^ _ x x 3 _ 4 _",
           "0^ _ _ x x 0 3 _ 0^ _ _ - 5 _ 4 _", "0 x 0 x 0^ _ _ - 7 _ 5 _ 4 _ 3 _", "0^ _ - 0^ _ - 4 _ 3 _ - - 0 _ x x", "0^ _ _ _ 5 _ _ 4 _ _ 3 _ - - 0 _")
    TELL = ("5^ _ _ _ 4^ _ _ _ x x 3^ _ - - - -", "0^ _ - 0 3 _ - - 7 _ _ 5 _ 4 _ -", "5 _ 4 _ 3 _ _ _ - - - - - - - -", "5 _ 7 _ 8 _ _ _ - - - - - - x x",
            "0^ _ _ x 0^ _ _ _ 5^ _ _ _ - - x x", "4^ _ _ - 4^ _ _ - 7 _ _ _ 4 _ - -", "3^ _ _ _ 4^ _ _ _ 5^ _ _ - - - - -", "0^ _ 7 _ 5 _ 4 _ 3 _ 0 _ - - x x")
    ROLLS = {"kick": "9.....7. ..95....", "rim": "....8... ....8...", "snare": ".......3 .4.....2", "ride": "7.4.7.4. 7.4.7.4."}, {"kick": "9..5..7. ..9..5..", "rim": "....8... ....8...", "snare": "..2....3 .4.2...3", "ride": "7.4.7.4. 7.4.7.4."}
    ROCKS = {"kick": "9..5..7. ..95..7.", "rim": "....9... ....9...", "snare": "..3....4 .4.3...4", "open": "7...7... 7...7...", "ride": "..5...5. ..5...5."}, {"kick": "9..5..7. .59..77.", "rim": "....9... ....9...", "snare": "..3....4 .4.3...4", "open": "7...7... 7...7...", "ride": "..5...5. ..5...5."}
    ENDS = {"kick": "9.....7. ........", "rim": "....8... ........", "ride": "7.4.7... ........", "tom2": "........ .56..6..", "tom3": "........ ...7..7.", "tom4": "........ ....8..8"}, {"kick": "9..5..7. 9..9....", "rim": "....9... ........", "snare": "........ 6.67....", "open": "7...7... ........", "tom3": "........ ....77..", "tom4": "........ ......88"}
    RUNS = (((0, 5), (9, 4), (17, 7), (27, 3)), ((1, 6), (10, 3), (16, 5), (24, 6)), ((0, 3), (5, 6), (16, 3), (21, 8)), ((0, 7), (11, 3), (17, 4), (25, 5)))
    COMP = ((4, 22), (10, 24), (4, 16, 34), (10, 28, 46), (0, 10), (16, 40), (6, 22, 34))
    FEET = ((0, 16, 30), (0, 10, 28), (0, 22, 28), (0, 10, 34))

    def by_hand(self, n, c):
        """Riff n of the road: a question and one of the answers."""
        root = self.low(c) + 12
        scale = {NAMES.index(k) for k in self.P.scale.split()} | {NAMES.index(k) for k in self.P.chords[c]}
        tone = {"0": "R", "3": "3", "4": "4", "5": "5", "7": "7", "8": "O"}
        words, notes = (self.ASK[n % 8] + " " + self.TELL[(n * 3 + n // 8) % 8]).split(), []
        for k, v in enumerate(words):
            if v in "_-":
                continue
            m = next((j for j in range(k + 1, 32) if words[j] != "_"), 32) - k
            if v == "x":
                notes.append((3 * k, "R", 3, 62, "x", root))
                continue
            key = root + self.degree(c, tone[v[0]])
            notes.append((3 * k, v[0], 3 * m, 92 if k % 16 == 0 else 82 if k % 4 == 0 else 74, "P" if v[-1] == "^" and (key + 7) % 12 in scale else "", key))
        return notes

    def text(self, notes):
        loose = lambda t: max(0.0, t / BEAT + (0.018 * np.sin(12.9 * t + 4.1 * len(notes)) if t % 48 else 0.0))    # Nobody is a machine
        return " ".join(f"{loose(t):.3f}:{name(k)}{'+' + name(k + 7) if how == 'P' else ''}*{0.2 if how == 'x' else m / BEAT - 0.03:.2f}{'.' if how == 'x' else ''}!{s}" for t, _, m, s, how, k in notes)

    def countdown(self, c, left):
        """An amplifier hums, damped strings begin to run, the toms come nearer; four strokes of the sticks."""
        root, out = self.low(c) + 12, []
        far = 2 - min(left, 2)
        strum = [(t, "", 3, int(40 + 25 * far + 22 * t / SLOT + (10 if t % 12 == 0 else 0)), "x", root) for t in range(0, SLOT, 3) if far or t % 12 in (0, 9)]
        out.append(Phrase("riff1", self.text(strum), 1.0 if far else -5.0))
        toms = {(t, "tom4" if t % 24 else "kick"): 3 + 4 * far * t // SLOT for t in range(0, SLOT, 12)}
        if far:
            toms |= {(48 + 12 * i, "side"): 9 for i in range(4)} | {(75, "snare"): 3, (81, "snare"): 5, (84, "tom3"): 7, (87, "snare"): 6, (90, "tom4"): 8, (93, "tom4"): 9}
            out.append(Phrase("hum", f"0:{name(root)}+{name(root + 7)}*7.9!80", 0.0))
        self.home = root
        out.append(Phrase("drums2", " ".join(f"{t}:{k}:{v}" for (t, k), v in sorted(toms.items())), 0.0 if far else -7.0))
        return out

    COMING = ({"kick": "9...9.9.", "snare": "8.66.8..", "tom3": "...7..8.", "tom4": ".......9"}, {"kick": "9...8...", "snare": "7..6..7.", "tom3": ".5..6..8"},
              {"kick": "9..7....", "tom4": "..6...7.", "tom3": "....7..6", "snare": ".......4"}, {"kick": "8...6...", "tom4": "...6..5.", "tom3": "......6."}, {"kick": "8.......", "tom4": "...5...6"})

    def roll(self, k, of):
        """Into the last lap, half a bar at a time and `of` of them: from far away to the edge, no two alike, over an amplifier that is turned up."""
        lines, left, out = self.COMING[min(of - 1 - k, 4)], of - k, []
        if k == max(0, of - 4):
            out = [Phrase("hum", f"0:{name(self.home - 5)}+{name(self.home + 2)}*{2 * left - 0.1:.1f}!90", 3.0),
                   Phrase("riff1", self.text([(t, "", 3, 42 + 40 * t // (24 * left) + (8 if t % 12 == 0 else 0), "x", self.home) for t in range(0, 24 * left, 3)]), 1.5)]
        return out + [Phrase("drums4", " ".join(f"{t}:{d}:{round(9 * v)}" for t, d, v in sorted((t, d, v) for d, x in lines.items() for t, v in row(x))), 1.0 - 1.2 * min(of - 1 - k, 4), 24)]

    def pickup(self):
        """Half a bar into the top level, on toms and snare, so that the band runs into it and does not fall into it."""
        return Phrase("drums4", "0:kick:9 0:tom3:6 6:tom3:7 6:kick:6 10:snare:5 12:snare:8 12:kick:9 16:tom3:7 18:snare:8 21:tom4:9 22:snare:7", 0.0, 24)

    def shape(self, n, c):
        """The crooked line, number n of the shelf."""
        rng = np.random.default_rng(900 + n)
        pick = lambda o: o[int(rng.integers(len(o)))]
        root = self.low(c) + 12
        chord = {NAMES.index(k) for k in self.P.chords[c]}
        pcs = {NAMES.index(k) for k in self.P.scale.split()}
        steps = [k for k in range(root, max(root + 13, min(root + 20, 56))) if k % 12 in chord or k % 12 in pcs and (k - 1) % 12 not in chord]
        top = min(len(steps) - 1, 11)
        slots = [6 * k + e for k in range(16) for e in (0, 4)]
        out, p, up = [], int(pick((0, 0, 4, 7))), 1
        for a, m in pick(self.RUNS):
            for k in range(m):
                t, last = slots[a + k], k == m - 1
                out.append((t, "", 6 if last else (4 if t % 6 == 0 else 2), 94 if last else 84 if t % 6 == 0 else 70, "P" if last and p == 0 else "", steps[min(p, top)]))
                p += up * int(pick((1, 1, 1, 2, 3)))
                if rng.uniform() < 0.3 or not 0 <= p <= top:
                    up = -up
                    p = min(top, max(0, p))
        return out

    def walk(self, c, then, n):
        """Sixteen steps at twice the speed, from the root of this chord into the next one."""
        rng = np.random.default_rng(700 + n)
        lo, goal = self.low(c), self.low(then)
        chord = {NAMES.index(k) for k in self.P.chords[c]}
        pcs = {NAMES.index(k) for k in self.P.scale.split()}
        steps = [k for k in range(max(24, min(lo, goal) - 3), lo + 17) if k % 12 in chord or k % 12 in pcs and (k - 1) % 12 not in chord]
        into = [k for k in (goal - 2, goal - 1, goal + 1, goal + 2) if k >= 24 and k % 12 in pcs | chord]
        best = None
        for _ in range(80):
            w, up = [lo], 1
            for j in range(1, 15):
                near = [k for k in steps if 0 < abs(k - w[-1]) <= 5 and (j % 4 or k % 12 in chord)] or [lo]
                on = [k for k in near if (k - w[-1]) * up > 0]
                if not on or rng.uniform() < 0.18:
                    up = -up
                w.append(int((on or near)[int(rng.integers(len(on or near)))]))
            w.append(int(into[int(rng.integers(len(into)))]))
            cost = 2 * max(0, abs(w[15] - w[14]) - 4) + sum(a == b for a, b in zip(w, w[2:])) + abs(np.mean(w) - lo - 6) * 0.4 + rng.uniform()
            if best is None or cost < best[0]:
                best = cost, w
        return best[1]

    def form(self, first=False):
        super().form(first)
        self.comp = self.pick(self.COMP), self.pick(self.COMP)
        self.feet = self.pick(self.FEET)
        self.steps = int(self.rng.integers(2))

    def write(self, c, then, i, place, level, push, fill):
        out, d = [], lambda t, k, s: out.append(Hit(t, k, None, strength=s))
        low = self.low(c)
        if level < 3:
            notes = self.by_hand(self.other[2] if place == 2 else self.now[2], c)
            out.append(Phrase(f"riff{level}", self.text(notes)))
            for t, tone, m, s, how, k in notes:
                out.append(Hit(t, f"bass{level}", low if how == "x" else k - 12, max(0.25, m / BEAT), 0.6 if how == "x" else s / 100))
            figure = self.ENDS[level - 1] if fill else (self.ROLLS if level == 1 else self.ROCKS)[self.now[1] % 2]
            for b, lines in enumerate(((self.ROLLS if level == 1 else self.ROCKS)[i % 2], figure)):
                for k, x in lines.items():
                    for t, v in row(x):
                        d(48 * b + t, k, v)
            if i == 0:
                d(0, "crash", 0.85)
            if place == 2:
                out.append(Phrase("ring", self.arpeggio(c, self.now[1], 6, 5 if self.now[1] % 3 else 3), -1.5))
            return out
        # Twice the speed
        n = self.other[3] if place == 2 else self.now[3]
        for k, key in enumerate(self.walk(c, then, self.steps)):
            out.append(Hit(6 * k, "bass3", key, 0.5, 0.94 if k % 4 == 0 else 0.82))
        for b in range(8):                                  # ding, ding-a
            t = 12 * b
            d(t, "ride", 0.85), d(t + 6, "ride", 0.95), d(t + 10, "ride", 0.55), d(t + 6, "foot", 0.8)
        for b in range(2):
            for t in self.feet:
                d(48 * b + t, "kick", 1.0 if t == 0 else 0.82)
            for t in (12, 36):
                d(48 * b + t, "rim", 0.95)
            for t in self.comp[b]:
                d(48 * b + t, "snare", 0.42)
        if i % 2 == 0:                                      # Everybody one crooked line
            line = self.shape(n, c)
            out.append(Phrase("riff3", self.text(line), 0.5))
            for t, _, m, *_ in line:
                if m == 6:
                    d(t, "kick", 1.0), d(t, "crash", 0.72)
        else:                                               # and its answer: chords thrown in from the side
            hits = sorted({0} | {48 * b + t for b in range(2) for t in self.comp[b]})
            root = self.low(c) + 12
            chord = f"{name(root)}+{name(root + 7)}"
            out.append(Phrase("stab3", " ".join(f"{t / BEAT:.3f}:{chord}*{1.2 if t == 0 else 0.6}!{96 if t == 0 else 90}" for t in hits), 0.0))
            for t in hits:
                d(t, "kick", 0.95), d(t, "crash" if t in (0, hits[-1]) else "bell", 0.7)
        if i == 0:
            d(0, "crash", 0.9)
        if fill:                                            # On the swing, and the last backbeat stays
            out[:] = [h for h in out if isinstance(h, Phrase) or h.what is not None or h.tick < 72 or h.who == "ride"]
            for t, k, v in ((72, "snare", .8), (76, "snare", .5), (78, "tom3", .8), (82, "tom3", .6), (84, "rim", 1.), (84, "kick", .9), (88, "tom4", .8), (90, "tom4", .95), (94, "snare", .7)):
                d(t, k, v)
        return out


# --- The directions ------------------------------------------------------------------------------------------------------

ALL = {}
LONG = (0.5, 1.0, 1.5, 2.5, 4.0)
plain = lambda f: lambda r, key, beats, take: f(r, key, beats)              # A voice of postrock.py, which knows no takes
HANDS = {
    "chug": (-24, chug, 0.2, (0.25,), 3), "feedback": (-25, feedback, 3.0, (8,), 1),
    "deep": (-20, bass(0.7), 0.15, (1.0,), 1),
    "burn": (-19.5, burn, 2.4, LONG, 2), "calm": (-21.5, plain(lonely), 3.0, LONG, 1), "noir": (-20.5, noir, 2.6, LONG, 1), "glass": (-21.5, plain(glass), 3.0, LONG, 1),
    "chest": (-19.5, plain(chest), 1.8, LONG, 1), "storm": (-20, plain(storm), 2.5, LONG, 1)}
PHRASES = {"ring": (-24.5, strings_ringing(0.5), 3.0), "riff1": (-22.5, roll_on, 0.9), "riff2": (-18.5, roll_on, 0.9), "riff3": (-17, flat_out, 0.9),
           "drums1": (-21.5, drummer(1), 1.6), "drums2": (-18.5, drummer(2), 1.6), "drums3": (-16.5, drummer(3), 1.6),
           "bass1": (-21.5, bassist(1), 0.5), "bass2": (-19.5, bassist(2), 0.5), "bass3": (-18.5, bassist(3), 0.5)}


def lifted(f):
    """A wide layer of postrock.py that leaves the bottom to the bass."""
    return lambda r: eq(f(r), ("high", 170), ("bell", 330, 0.8, -2.0))


def turning(r, bright, name_="turn"):
    """The sequence of Last Signal, walking in the time of the cymbal."""
    order = ("r3", "f3", "n3", "t4", "f3", "r4", "n3", "f3", "t4")
    ticks = [t for t in range(0, SLOT, 4) if t % 12 != 4 or t % 48 == 40]
    text = " ".join(f"{t / BEAT:.3f}:{{{order[i % 9]}}}*.3!{74 if t % 12 == 0 else 54}" for i, t in enumerate(ticks))
    y = wow(stereo(eq(r.strings(postrock.pluck(), text, name_), ("high", 200), ("low", 900 + 2300 * bright)), -0.2), 2.0)
    return y + echo(y, 60 / r.piece.bpm, 0.42, 1800 + 1200 * bright) * 0.45 + room(y, name_, 3.6, 0.03, 2600) * 0.4


def night(heat):
    """0 is what is always there, 1 to 3 what opens with the race."""
    def f(r):
        if heat == 0:
            a = warm(r.strings(postrock.slow(), "0:{r2}*8!60 0:{f2}*8!40 0:{p1}*8!30 0:{p2}*8!34 0:{p3}*8!34"), "signal", 240, 800, 2 * r.piece.bar)
            return level(a, -30) + level(turning(r, 0.05, "far turn"), -39) + level(postrock.wind(r, 200, 700, 2 * r.piece.bar), -43)
        pad = r.strings(postrock.pads(), "0:{r2}*7.4!50 0:{p1}*7.4!42 0:{p2}*7.4!42 0:{p3}*7.4!42 0:{p4}*7.4!38")
        y = level(turning(r, (0.25, 0.55, 0.9)[heat - 1]), -32) + level(warm(pad, "sig sky", 280, (900, 1500, 2500)[heat - 1], 2 * r.piece.bar), -29)
        return y + level(postrock.siren(r), -35) if heat > 1 else y
    return f


def direction(name_, idiom, leads, like=None, **more):
    old = postrock.ALL[like or name_]
    P = Band(**{f.name: getattr(old, f.name) for f in fields(old)} | {"name": name_} | more)
    P.apart = True                                          # Two notes through one fuzz grind against each other (race.py)
    P.layers = {k: v for k, v in old.layers.items() if k in ("air", "sky1", "sky2", "sky3", "fall", "hit")}
    P.layers |= {k: (P.layers[k][0] - 1.5, lifted(P.layers[k][1]), P.layers[k][2]) for k in ("sky1", "sky2", "sky3")}
    P.idiom, P.leads, P.phrases = idiom, leads, PHRASES
    P.tune_voices = {v for x in leads.values() for y in x for v, *_ in y}
    P.hands = {k: v for k, v in HANDS.items() if k in P.tune_voices or k in ("chug", "feedback", "deep")}
    ALL[name_] = P
    return P


ASHROAD = direction("ashroad", Math, {
    1: [[("calm", 0, 0.5)], [("noir", -12, 0.0)]],
    2: [[("burn", 0, 0.0)], [("chest", -12, 0.0), ("calm", 0, -5.0)], [("burn", -12, 0.5)]],
    3: [[("chest", -12, 1.0), ("storm", 0, -6.0)], [("burn", -12, 1.0), ("chest", 0, -3.0)], [("chest", 0, 0.5), ("storm", 0, -7.0)]]})

CATHEDRAL = direction("cathedral", Blues, {
    1: [[("calm", 0, 0.5)], [("noir", -12, 0.0)]],
    2: [[("burn", 0, 0.5)], [("chest", 0, 0.0)], [("chest", -12, 0.0), ("calm", 0, -5.0)]],
    3: [[("chest", 0, 0.5), ("storm", 0, -6.0)], [("burn", 0, 1.0), ("chest", -12, -2.0)], [("chest", -12, 1.0), ("chest", 0, -3.0)]]},
    late_eighth=2 / 3,
    plain=[("c", "c", "f", "c"), ("c", "f", "c", "g"), ("c", "ab", "f", "g"), ("c", "eb", "f", "c"), ("c", "bb", "f", "c"), ("c", "c", "ab", "g"), ("c", "eb", "bb", "f")],
    dark=[("f", "ab", "c", "db"), ("ab", "bb", "c", "db"), ("f", "c", "ab", "db"), ("ab", "f", "db", "g")])

SIGNAL = direction("signal", Jazz, {
    1: [[("noir", -12, 0.0)], [("glass", 0, 0.0)]],
    2: [[("burn", 0, 0.0)], [("chest", -12, 0.0), ("glass", 0, -5.0)], [("noir", -12, 2.0), ("burn", 0, -4.0)]],
    3: [[("chest", -12, 1.0), ("storm", 0, -6.0)], [("burn", -12, 1.0), ("chest", 0, -3.0)], [("chest", 0, 0.5), ("storm", 0, -7.0)]]},
    late_eighth=2 / 3, drum={"ride": -20},
    chords=postrock.ALL["signal"].chords | {"b7": ("b", "eb", "gb", "a"), "e9": ("e", "g", "b", "d")},
    plain=[("e", "c", "a", "b7"), ("e", "g", "d", "a"), ("e9", "a", "c", "b7"), ("e", "a", "d", "g"), ("e", "d", "c", "b7"), ("e9", "f", "c", "b7")],
    dark=[("a", "e", "c", "f"), ("c", "d", "e", "f"), ("a", "c", "b7", "f"), ("a", "d", "c", "f")])
SIGNAL.layers |= {"air": (-26, night(0), 5.0)} | {f"sky{h}": (to, lifted(night(h)), 4.0) for h, to in ((1, -28.5), (2, -26.5), (3, -24.5))}

SHADOW = direction("shadow", Road, {
    1: [[("noir", -12, 0.0)], [("calm", 0, 0.5)]],
    2: [[("chest", -12, 0.0), ("calm", 0, -5.0)], [("burn", -12, 0.5)], [("chest", 0, -0.5)]],
    3: [[("chest", 0, 1.0), ("chest", -12, -1.0)], [("burn", 0, 1.0), ("chest", -12, 0.0)], [("chest", -12, 1.0), ("storm", 0, -7.0)]]},
    like="cathedral", bpm=108, feel=Feel(late=0.010, drift=0.006, scatter=0.004, swing=0.12, uneven=0.10),
    plain=[("c", "c", "f", "eb"), ("c", "c", "eb", "g"), ("c", "eb", "f", "c"), ("c", "bb", "f", "c"), ("c", "c", "ab", "bb"), ("c", "f", "c", "bb")],
    dark=[("f", "ab", "c", "db"), ("ab", "bb", "c", "db"), ("f", "c", "ab", "db"), ("ab", "f", "db", "g")])

ALONE, NEON, LOW, CRY, HOWL = "alone", "neon", "low", "cry", "howl"
CROOKED = direction("crooked", Crooked, {
    1: [[(NEON, -12, 0.5)], [(NEON, -12, 0.0), (LOW, -12, -6.0)]],
    2: [[(LOW, -12, 0.0), (ALONE, 0, -5.0)], [(LOW, -12, 0.0), (CRY, -12, -4.0)], [(LOW, -12, 0.0), (ALONE, 0, -5.0)]],
    3: [[(HOWL, -12, 0.0)]]},
    like="cathedral", bpm=SHADOW.bpm, feel=SHADOW.feel, plain=SHADOW.plain, dark=SHADOW.dark, range_=("g3", "eb5"))
CROOKED.tune_voices = {ALONE, NEON, LOW, CRY, HOWL}
CROOKED.finale = {HOWL}
CROOKED.quick = True
CROOKED.deep = {NEON: 57, LOW: 57, CRY: 59, ALONE: 69}
CROOKED.phrases = PHRASES | {
    "riff1": (-22, lambda r, text: one_riff(r, text, "roll on", 26), 0.9), "riff2": (-18.5, shoulder, 0.9), "riff3": (-17.5, crooked, 0.9), "hum": (-23, hum, 0.6), "drums4": (-18.5, loose, 1.4),
    "stab3": (-17.5, stabs, 1.2),
    ALONE: (-20.5, alone, 3.0), NEON: (-20, neon, 2.6), LOW: (-18.5, low_cry, 2.0), CRY: (-18.5, cry, 2.4), HOWL: (-17.5, low_cry, 2.0)}
