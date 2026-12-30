"""Low Sun: a trial beside Desert. One riff at a time, played low, thick and dark; a bass with a mind of its own; drums that roll.
84 beats a minute, c, only the five plain notes of the blues scale (c eb f g bb).

Written from a description in words and numbers of the desert rock of the early nineties: nearly all the
energy below 800 Hz, few things at once, a tempo that breathes, a part where the riff dissolves and comes home. No tune of any record."""
import numpy as np

from desert import beat, have
from instruments import gretsch, jazz_bass, rusty, six
from play import Feel, Player, pitch
from race import power, solid
from rigs import _even, far_away, fuzz_bass
from score import BASS, DRUMS, HARMONY, PAD, Piece
from tone import backwards, eq, fuzz, level, room, speaker, squeeze, stereo, sweep, tame, wow

LOOSE = Feel(late=0.012, drift=0.009, scatter=0.005, swing=0.16, uneven=0.10)


class Band(Player):
    """Nobody counts them in. The whole band leans forward and back within four bars, 1.5 to 2 per cent of the tempo; every clip in the
    same place, so that they still fit together and on the four-bar grid of the engine."""

    def when(self, beat):
        b = (beat - 4) * 2 * np.pi / 16
        return super().when(beat) + 0.030 * np.sin(b) + 0.007 * np.sin(2 * b)


class Low(Piece):
    def player(self, seed, feel=LOOSE):
        return Band(self.bpm, f"{self.name} {seed}", feel)


P = Low("lowsun", 84, LOOSE)
BEAT = 60 / 84


def tuned(make, *low):
    g = make()
    g.tuning = [pitch(n) for n in low]
    return g


deep = lambda: have("ls deep", lambda: tuned(lambda: six("spaghetti"), "c1", "g1", "c2", "f2", "a2", "d3"))
body = lambda: have("ls body", lambda: tuned(solid, "c2", "g2", "c3", "f3", "a3", "d4"))
hollow = lambda: have("ls hollow", lambda: tuned(gretsch, "c2", "g2", "c3", "f3", "a3", "d4"))
four = lambda: have("ls four", lambda: jazz_bass([pitch(n) for n in ("c1", "g1", "c2", "f2")]))
kit = lambda: have("ls kit", lambda: rusty("stick", 2.5))

HARD = (92, 58, 70, 62, 82, 58, 72, 64, 88, 58, 70, 62, 80, 58, 74, 66)


def figure(*bars):
    """Sixteenths: a note is struck, _ holds it, x is its root damped, - is a rest; a capital stands for a fifth on it."""
    out = []
    for b in bars:
        w, last, words = b.split(), "c2", []
        assert len(w) == 16, b
        for i, k in enumerate(w):
            if k in "_-":
                continue
            if k == "x":
                words.append(f"{i / 4:g}:{last}*.2.!{HARD[i] - 14}")
                continue
            last, n = k.lower(), 1
            while i + n < 16 and w[i + n] == "_":
                n += 1
            words.append(f"{i / 4:g}:{power(last) if k[0].isupper() else last}*{n / 4 - 0.03:.2f}!{HARD[i]}")
        out.append(" ".join(words))
    return "|".join(out)


def cab(x, name, gain=30, tone=0.22, top=5000):
    """An amplifier turned up into a cabinet made for a bass: thick below, hardly anything above."""
    y = _even(speaker(fuzz(x, gain, tone, low=48), name, -5.0, 1.9))
    return eq(y, ("bell", 210, 0.8, 3.0), ("bell", 460, 0.7, 4.5), ("bell", 2600, 0.6, 0.5), ("low", top))


def one_riff(r, text, name, gain=30, spread=0.45):
    """Two players, one line. Every voice of a fifth has its own amplifier."""
    import re
    y = 0
    for side, who in ((-1, deep), (1, body)):
        for voice, line in (("root", re.sub(r"\+[a-g]b?\d", "", text)), ("fifth", " | ".join(" ".join(re.sub(r"[a-g]b?\d\+", "", w) for w in b.split() if "+" in w) for b in text.split("|")))):
            if ":" not in line:
                continue
            x = r.strings(who(), line, f"{voice}{side}", spread=0.005)
            y = y + stereo(cab(x, f"{name}{side}", gain), side * spread) * (1.0 if voice == "root" else 0.62)
    y = y + room(y, name, 0.8, bright=1500) * 0.12
    return tame(squeeze(y, -20, 2.0, 0.015, 0.15, 1.0), 11)


@P.clip(PAD, 8, moods="heat neon ridge front", energy=(0, 4))
def idle(r):
    """The amplifiers hum while nobody plays: a low c and its fifth, no hiss."""
    a = r.strings(deep(), "0:c2*16@20!60 | | 0:c1*16@30!56 | | 0:c2*16@20!60 | | 0:c1*16@30!56 |", "a")   # Struck again before it dies
    b = r.strings(deep(), "| 0:g2*16@30!48 | | | | 0:g2*16@30!48 | |", "b")
    y = sweep(cab(a, "idle", 34), 140, 700, 4 * r.piece.bar, peak=0.8) + sweep(cab(b, "idle two", 34), 160, 620, 8 * r.piece.bar / 3, peak=0.8) * 0.5
    return stereo(level(y, -30)) + far_away(level(y, -33), "hangar", 4.0, 1.0, 0.0, 900)


@P.clip(HARMONY, 8, moods="heat neon ridge front", energy=(0, 4), solo=True)
def longhaul(r):
    """The riff that everything comes back to: it leans on the low string, climbs, and falls over its own feet."""
    a = "C2 _ _ x C2 _ Eb2 _ _ _ x x F2 _ Eb2 _"
    b = "G2 _ _ _ F2 _ _ _ x x Eb2 _ F2 _ _ _"
    c = "Bb2 _ _ _ _ _ G2 _ _ _ F2 _ Eb2 _ x x"
    d = "Bb2 _ _ _ G2 _ F2 _ _ _ C2 _ _ _ _ _"
    return one_riff(r, figure(a, b, a, c, a, b, a, d), "longhaul")


@P.clip(HARMONY, 8, moods="heat neon ridge front", energy=(1, 4))
def switchgrass(r):
    """The same road with the foot down: single notes, damped in between."""
    a = "c2 x c2 eb2 _ c2 x c2 f2 _ _ eb2 _ c2 x x"
    b = "c2 x c2 eb2 _ c2 x c2 bb2 _ _ g2 _ f2 _ _"
    c = "G2 _ _ _ x F2 _ _ Eb2 _ _ _ C2 _ _ _"
    d = "F2 _ _ _ x Eb2 _ _ F2 _ _ G2 _ _ _ _"
    return one_riff(r, figure(a, b, a, c, a, b, a, d), "switchgrass", 28)


@P.clip(HARMONY, 8, moods="heat neon ridge front", energy=(0, 4), solo=True)
def driftwood(r):
    """The riff lets go. One chord rings, two strings feed back far away; in the last two bars the hand finds the low string again."""
    low = figure("C2 _ _ _ _ _ _ _ _ _ _ _ _ _ _ _", *["- " * 15 + "-"] * 3, "F2 _ _ _ _ _ _ _ _ _ _ _ _ _ _ _", "- " * 15 + "-",
                 "c2 - - - x - - - c2 - x - x - x -", "c2 - x x c2 x x x eb2 _ x x f2 _ g2 _")
    a = r.strings(hollow(), "2:g3*7@12~10!56 | | 1:c4*6@14<-2~14!58 | 3:bb3*5@8~12!50 | | 0:f3*4@12~10!54 | 0:eb3*3@8>2~12!50 |", "a")
    b = r.strings(body(), "| 1:eb4*4@20~12!44 | | 0:g4*5@20<-2~16!46 | 2:c4*5@14~12!46 | | |", "b")
    squall = cab(a, "squall", 40, 0.25, 3000) + cab(b, "squall two", 40, 0.25, 3000) * 0.6
    far = far_away(wow(stereo(squall), 2.4), "basin", 4.5, 1.0, 0.18, 1900, 0.6, BEAT * 1.5)
    return tame(level(one_riff(r, low, "driftwood"), -23) + level(far, -25) + level(backwards(squall, "basin back", 2.5, 1500), -31), 11)


@P.clip(BASS, 8, moods="heat neon ridge front", energy=(1, 4))
def anchor(r):
    """Under the riffs, with small ideas of its own at the ends of the lines."""
    a = "0:c1*1.4!88 1.5:c1*.4!60 2:c1*.9!78 3:g1*.45!66 3.5:bb1*.45!70"
    b = "0:c2*.9!84 1:bb1*.45!66 1.5:g1*.9!76 2.75:c1*1.1!80"
    c = "0:c1*1.4!88 1.5:c1*.4!60 2:c1*.7!78 2.75:eb1*.45!70 3.25:f1*.7!74"
    d = "0:g1*.9!84 1:f1*.45!66 1.5:eb1*.9!76 2.5:c1*.45!70 3:c1*.2.!52 3.25:g1*.2.!50 3.5:c2*.45!72"
    e = "0:g1*.7!84 .75:bb1*.45!70 1.25:c2*.7!78 2:eb2*.45<-2!76 2.5:c2*.45!66 3:bb1*.45!66 3.5:g1*.45!64"
    return fuzz_bass(r.strings(four(), " | ".join((a, b, c, d, a, b, c, e))), "anchor", 24, 0.32, 0.2)


@P.clip(BASS, 8, moods="heat neon ridge front", energy=(1, 4))
def wander(r):
    """It does not follow the guitar; it walks round it."""
    t = ("0:c1*.9!86 1:g1*.45!66 1.5:bb1*.45!70 2:c2*1.4<-2!84 3.5:bb1*.45!64", "0:g1*.7!80 .75:f1*.45!64 1.25:g1*.9!76 2.5:eb1*.45!66 3:f1*.9<-1!76",
         "0:c1*1.9!88 2.25:c2*.45!72 2.75:eb2*.45<-1!78 3.25:f2*.7!80", "0:g2*1.4~10!84 1.5:f2*.45!66 2:eb2*.45!70 2.5:c2*.7!74 3.25:bb1*.7!68",
         "0:c2*.45!80 .5:c1*.9!84 1.5:eb1*.45!66 2:f1*.45!70 2.5:g1*.9!78 3.5:bb1*.45!66", "0:c2*.7!80 .75:g1*.45!64 1.25:bb1*.7!74 2:g1*.45!66 2.5:f1*.45!66 3:eb1*.9!72",
         "0:c1*.7!88 .75:c1*.2.!50 1:g1*.2.!52 1.25:c2*.7!78 2:bb2*.9<-3~10!84 3:g2*.45!70 3.5:f2*.45!66", "0:eb2*.7!76 .75:c2*.45!68 1.25:bb1*.45!66 1.75:g1*.7!72 2.5:f1*.2.!52 2.75:g1*.45!66 3.25:bb1*.7!74")
    return fuzz_bass(r.strings(four(), " | ".join(t)), "wander", 22, 0.28, 0.25)


ROLL = {"kick": "9.....7. ..95....", "rim": "....9... ....9...", "snare": ".......3 .4.....2", "ride": "7.4.7.4. 7.4.7.4.", "open": "....6... ....6..."}
ROLL2 = {"kick": "9..5..7. ..9..5..", "rim": "....9... ....9...", "snare": "..2....3 .4.2...3", "ride": "7.4.7.4. 7.4.7.4.", "open": "....6... ....6...", "tom4": "........ ......5."}
OVER = {"kick": "9.....7. ........", "rim": "....9... ........", "snare": "......34 6.......", "ride": "7.4.7... ........", "tom2": "........ .56..6..", "tom3": "........ ...7..7.", "tom4": "........ ....8..8"}


@P.clip(DRUMS, 8, moods="heat neon ridge front", energy=(1, 4))
def roll(r):
    """Behind the beat, the ride cymbal washing over it."""
    bars = [dict(ROLL, crash="8" + "." * 15), ROLL2, ROLL, ROLL2, ROLL, ROLL2, ROLL, OVER]
    return eq(beat(kit(), r, bars, LOOSE, name="garage", dirt=0.3, space=0.28, seconds=0.9, dark=2, push=4), ("highshelf", 3500, 0.7, 5.0))


@P.clip(DRUMS, 8, moods="heat neon ridge front", energy=(0, 4))
def wash(r):
    """While the riff is away: the ride goes on, the snare only whispers, and the low drums roll across like something far off."""
    a = {"kick": "8.....5. ..5.....", "ride": "8.5.7.58 8.5.7.5.", "snare": "...2..3. ..2.4..2", "foot": "....5... ....5..."}
    b = {"kick": "8.....5. ........", "ride": "8.5.7.58 8...7.5.", "snare": "...2..3. ........", "tom2": "........ .56.5...", "tom3": "........ .....6.6", "foot": "....5... ....5..."}
    c = {"kick": "8.....5. ..6.6...", "ride": "8.5.7.58 8.5.7.5.", "bell": "........ 7...7...", "snare": "...2..3. ..2.5.23", "tom4": "........ ......5."}
    d = {"kick": "8...7... 8...8...", "ride": "8...8... ........", "snare": "..3.4.45 5.566778", "tom3": "........ 6...7.7.", "tom4": "........ ..6...88"}
    return eq(beat(kit(), r, [dict(a, crash="6" + "." * 15), b, a, c, dict(a, sizzle="7" + "." * 15), b, c, d], LOOSE, name="quarry", dirt=0.25, space=0.34, seconds=1.2, dark=2, push=3), ("highshelf", 3500, 0.7, 4.0))


SECONDS = 64 * P.bar + 2.2
SHOW = [("idle", 8 * i, -2) for i in range(8)] + [
    ("longhaul", 0, -1.5), ("longhaul#2", 8), ("anchor", 8), ("roll", 8), ("switchgrass", 16), ("anchor#2", 16), ("roll#2", 16),
    ("longhaul#3", 24, 0.5), ("wander", 24), ("roll#3", 24, 0.5), ("driftwood", 32, -2), ("wander#2", 32, -1), ("wash", 32, -3), ("driftwood#2", 40, -1), ("wander#3", 40),
    ("wash#2", 40, -1.5), ("switchgrass#2", 48), ("anchor#3", 48), ("roll#4", 48), ("longhaul#4", 56, 1), ("wander#4", 56), ("roll#5", 56, 1)]


import lowsun_more  # noqa: E402, F401  More of it; it needs everything above
