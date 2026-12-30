"""Desert, second half: more ideas for each place, so that hours go by before anything comes back often. Same key, tempo and rules as
desert.py, which loads this file at its end. Long notes keep off the a flat: held, it rubs against every open a."""
from desert import (BEAT, DRUMS, HARMONY, LAZY, LOW, PAD, P, TIGHT, bari, beat, black, dust_in_the_air, fit, flat, green, kit, low, mallets, two)
from rigs import clean, far_away, fuzz_bass, glow, stack
from tone import backwards, echo, eq, phaser, spring, sweep, tame, tremolo, wow


def run(keys, step, length, strengths, skip=(), damp=False, bars=8):
    """An even figure: `keys` go round, one every `step` beats. `skip`: places in the bar that stay empty."""
    n = int(round(4 / step))
    out = []
    for b in range(bars):
        out.append(" ".join(f"{i * step:.4g}:{keys[(b * n + i) % len(keys)]}*{length}{'.' if damp else ''}!{strengths[i % len(strengths)]}"
                            for i in range(n) if i not in skip))
    return "|".join(out)


# --- What is always there ----------------------------------------------------------------------------------------------


@P.clip(PAD, 8, moods="heat", energy=(0, 4))
def kiln(r):
    """Two amplifiers left on in an empty building; they hum in different rooms."""
    a = r.strings(black(), "0:d3*16@30!58 | | | | 0:a3*16@30!52 | | |", "a", LAZY)
    b = r.strings(green(), "| | 0:a2*16@30!54 | | | | 0:d3*10@30!54 |", "b", LAZY)
    c = r.strings(bari(), "0:d1+d2*16@20!64 | | | | 0:d1+d2*16@20!64 | | |", "c", LAZY)
    left, right = stack(a, "kiln a", -0.7, 40, 0.4, 0, clean_low=0), stack(b, "kiln b", 0.7, 38, 0.5, 0, clean_low=0)
    far = far_away(tremolo(left, 1 / BEAT / 2, 0.4), "kiln a", 3.5, 1.0, 0.15, 2600) + far_away(phaser(right, 9), "kiln b", 4.5, 1.0, 0.15, 2800)
    return fit(far, -30.5) + fit(sweep(stack(c, "kiln low", 0.0, 34, 0.25, 0), 150, 800, 3 * r.piece.bar, peak=1.0), -28) + dust_in_the_air(r, "air", seconds=12.0)


@P.clip(PAD, 8, moods="neon front", energy=(0, 4))
def cables(r):
    """Something heavy turns behind a wall, once every bar."""
    a = r.strings(flat(), "|".join(["0:d1*3.6@6!72 2:a1*2@8!44"] * 8), "a", LAZY)
    b = r.strings(green(), "1:f3*6@25!40 | | 2:d3*6@25!42 | | 1:g3*6@25!40 | | 2:c4*4@25!36 |", "b", LAZY)
    turn = sweep(stack(a, "cables", 0.0, 40, 0.3, 0.1, starve=0.5), 110, 850, r.piece.bar, peak=1.6)
    ghost = backwards(stack(b, "ghost", 0.0, 30, 0.5, 0, clean_low=0), "yard", 3.5, 2400)
    return fit(turn, -28) + fit(phaser(ghost, 10), -33) + dust_in_the_air(r, "air", seconds=9.0)


@P.clip(PAD, 8, moods="ridge heat", energy=(0, 4))
def scree(r):
    """Small stones: quick damped strokes that roll down one slope and up the next."""
    keys = ["d4", "a3", "d4", "a3", "g3", "d3", "a3", "d3"]
    a = r.strings(black(), run(keys, 0.5, 0.24, [44, 28, 36, 26], damp=True), "a", LAZY)
    b = r.strings(bari(), "0:d1+a1*16@25!60 | | | | 0:d1+d2*16@25!60 | | |", "b", LAZY)
    roll = sweep(clean(a, "scree", 0.0, 14, None, 0.2, 0.1), 500, 3600, 4 * r.piece.bar)
    return fit(far_away(roll, "gully", 5.0, 1.0, 0.08, 3000, 0.9, BEAT * 0.75), -33) + fit(far_away(stack(b, "scree low", 0.0, 32, 0.2), "gully low", 3.0, 0.4, 0.7, 900), -28.5) + dust_in_the_air(r, "air", seconds=16.0)


# --- Standing still ----------------------------------------------------------------------------------------------------


def alone(x, name, drive=12, trem=None, far=0.4, repeat=0.75, back=0.5, much=0.35):
    y = glow(x, name, 0.0, drive, trem, far)
    return tame(y + echo(y, BEAT * repeat, back, 2400) * much, 13)


@P.clip(HARMONY, 8, moods="heat", energy=(0, 1), solo=True)
def tumbleweed(r):
    """A lick that starts, forgets what it wanted, and starts again."""
    x = r.strings(black(), "0:a3*.7!58 .75:c4*.5!52 1.25:d4*2.6~14!64 | 2.5:c4*.5!48 3:a3*1.5!54 | 1:g3*.7!52 1.75:a3*1.8<-2!56 | | 0:a3*.7!60 .75:c4*.5!54 1.25:d4*1!62 2.25:f4*2.6<-1~14!66 | 1.5:d4*.7!50 2.25:c4*1!50 3.25:a3*1.6!54 | 2:f3*.7!50 2.75:d3*3!56 |", "", LAZY)
    b = r.strings(bari(), "0:d1+d2*7!56 | 3:a1*1!44 | 0:d2*6!52 | 2:c2*1!42 3:d2*1!44 | 0:d1+d2*7!56 | 3:a1*1!44 | 0:g1+d2*4!54 | 0:d1+d2*4!56", "low", LAZY)
    return tame(alone(x, "tumbleweed", 14, None, 0.45) + glow(b, "tumbleweed low", -0.25, 11, None, 0.3) * 0.8, 13)


@P.clip(HARMONY, 8, moods="heat", energy=(0, 1), solo=True)
def porch(r):
    """The tune is in the thumb: low strings only, and a rattle that belongs to the instrument."""
    x = r.strings(bari(), "0:d2*1.4!66 1.5:f2*.5!52 2:g2*1.9<-2!62 | 0:a2*.9!60 1:g2*.5!50 1.5:f2*.5!50 2:d2*2.4~8!62 | .5:c2*.5!50 1:d2*.9!58 2:f2*.5!54 2.5:d2*1.4!58 | 0:a1*3!58 3.5:c2*.5!48 |"
                           "0:d2*1.4!66 1.5:f2*.5!52 2:g2*.9<-2!62 3:c3*1.4!60 | .5:a2*1.4~10!62 2:g2*.5!50 2.5:f2*1.4!54 | 0:eb2*1.4!58 1.5:d2*.9!56 2.5:c2*1.4!54 | 0:d2*3.6~8!62", "", LAZY)
    d = r.strings(flat(), "0:d1*8!50 | | 0:d1*8!50 | | 0:d1*8!50 | | 0:d1*8!50 |", "drone", LAZY)
    y = stack(x, "porch", 0.0, 20, 0.45, 0.12, starve=0.15)
    return tame(y + spring(y, "porch") * 0.35 + echo(y, BEAT * 1.5, 0.4, 1800) * 0.25 + glow(d, "porch low", 0.0, 14, None, 0.2) * 0.45, 13)


@P.clip(HARMONY, 8, moods="neon", energy=(0, 1), solo=True)
def motel(r):
    """A sign that flickers: damped notes, and the echo does most of the work."""
    x = r.strings(black(), "0:d3*.4.!64 .75:a3*.4.!52 1.5:c4*.4.!56 3:a3*.4.!48 | .5:g3*.4.!54 1.25:a3*.4.!50 2.75:d3*.4.!50 | 0:d3*.4.!64 .75:a3*.4.!52 1.5:f4*.4.!58 3:d4*.4.!50 | .5:c4*.4.!54 1.25:a3*.4.!50 |"
                            "0:d3*.4.!64 .75:a3*.4.!52 1.5:c4*.4.!56 2.25:d4*.4.!54 | .5:g3*.4.!54 2:f3*.4.!52 2.75:d3*.4.!50 | 0:eb3*.4.!58 .75:a3*.4.!50 1.5:c4*.4.!54 3:g3*.4.!48 | .5:f3*.4.!52 1.25:d3*2!56", "", TIGHT)
    b = r.strings(flat(), "0:d1*7@4!60 | | 0:d1*7@4!60 | | 0:d1*7@4!60 | | 0:c2*3!50 | 0:d1*4!58", "low", LAZY)
    y = clean(x, "motel", 0.1, 17, (2 / BEAT, 0.35), 0.15, 0.1)
    return tame(y + echo(y, BEAT * 0.75, 0.72, 2600) * 0.8 + far_away(y, "motel", 3.0, 0.4, 0, 2600) + glow(b, "motel low", 0.0, 14, None, 0.3) * 0.7, 13)


@P.clip(HARMONY, 8, moods="neon ridge", energy=(0, 1), solo=True)
def vacancy(r):
    """Pairs of notes on a tape that runs a little too slowly."""
    x = r.strings(green(), "0:a3*3@3!60 | 0:c4*2.4@3!58 3:a3*2!50 | 1:f3*3@3!56 | | 0:a3*2@3!60 2.5:d4*3@3!60 | 1.5:c4*2.4@3!56 | 0:g3*2.4@3!56 3:f3*3!54 |", "", LAZY)
    z = r.strings(black(), "0:f3*3@3!58 | 0:g3*2.4@3!56 3:f3*2!48 | 1:d3*3@3!56 | | 0:f3*2@3!58 2.5:a3*3@3!58 | 1.5:g3*2.4@3!54 | 0:eb3*2.4@3!54 3:d3*3!54 |", "under", LAZY)
    b = r.strings(bari(), "0:d1*4!58 2.5:d2*1!40 | 0:c2*3!50 | 0:d1*7!56 | | 0:d1*4!58 3:a1*1!42 | 0:g1*4!52 | 0:c2*2.4!50 3:d1*5!56 |", "low", LAZY)
    y = wow(phaser(stack(x, "vacancy", 0.3, 19, 0.5, 0.0, clean_low=0.1) + stack(z, "vacancy under", -0.3, 19, 0.45, 0.0, clean_low=0.1) * 0.8, 7, 0.7), 2.2)
    return tame(y * 0.8 + echo(y, BEAT * 1.5, 0.5, 2000) * 0.4 + far_away(y, "vacancy", 4.0, 0.5, 0, 2400) + glow(b, "vacancy low", -0.15, 13, None, 0.3) * 0.8, 13)


@P.clip(HARMONY, 8, moods="neon front", energy=(0, 1), solo=True)
def dial(r):
    """Between two stations: high notes that arrive from behind, and a growl that answers."""
    x = r.strings(green(), "1:a4*2!54 3:c5*2!50 | | 1.5:g4*2<2!52 | 0:d4*3!54 | 1:c5*1.5!54 2.5:d5*2.4!54 | | .5:a4*2<-2!52 | 1:f4*2!52", "", LAZY)
    b = r.strings(flat(), "| 0:d1*3!70 3:eb1*.9!62 | | 1.5:d1*2.4>-1!66 | | 0:d1*3!70 3:f1*.9!62 | | 2:d1*2!66", "low", LAZY)
    y = clean(x, "dial", 0.2, 18, None, 0.1, 0)
    y = backwards(y, "dial", 3.0, 3200) + y * 0.5
    z = sweep(stack(b, "dial low", -0.1, 38, 0.35, 0.15, starve=0.45), 180, 1500, 2 * r.piece.bar, peak=1.2)
    return tame(wow(y + echo(y, BEAT * 0.75, 0.6, 2400) * 0.5, 2.0) + z * 0.75, 13)


@P.clip(HARMONY, 8, moods="ridge", energy=(0, 1), solo=True)
def lookout(r):
    """Open strings in a slow wheel; the wheel is not quite round."""
    wheel = lambda a, b, c, d, e: f"0:{a}*4!58 .5:{b}*4!44 1:{c}*4!48 1.5:{d}*3!44 2.25:{e}*3!50 3:{c}*2!42 3.5:{b}*2!38"
    x = r.strings(green(), "|".join((wheel("d2", "a2", "d3", "g3", "a3"), wheel("d2", "a2", "d3", "f3", "c4"), wheel("c2", "g2", "d3", "g3", "a3").replace("c2", "c3"), wheel("d2", "a2", "d3", "f3", "a3"),
                                     wheel("d2", "a2", "d3", "g3", "d4"), wheel("f2", "a2", "d3", "g3", "c4"), wheel("g2", "d3", "g3", "a3", "d4"), wheel("d2", "a2", "d3", "f3", "a3"))), "", LAZY)
    y = glow(x, "lookout", -0.1, 13, (1.5 / BEAT, 0.2), 0.5, 4.5)
    return tame(y + echo(y, BEAT * 1.5, 0.45, 2600) * 0.3 + far_away(y, "lookout", 5.0, 0.4, 0, 3200), 13)


@P.clip(HARMONY, 8, moods="ridge front", energy=(0, 1), solo=True)
def cloudline(r):
    """Two slides far apart, one on each mountain."""
    a = r.strings(green(), "0:a3*3<-5~16!60 | 2:c4*3<-2~16!58 | | 0:d4*3.6<2~18!62 | | 1:g3*3<2~16!56 | | 0:a3*3.6<-2~18!60", "a", LAZY)
    b = r.strings(black(), "| 0:d3*2<-2~14!56 | 1:f3*3<2~14!56 | | 0:g3*3.6<-2~16!58 | | 1:c4*3<-3~16!58 |", "b", LAZY)
    d = r.strings(bari(), "0:d1+a1*8!54 | | 0:d1+a1*8!54 | | 0:d1+a1*8!54 | | 0:c2+g2*4!50 | 0:d1+a1*4!54", "low", LAZY, spread=0.06)
    y, z = stack(a, "cloud a", -0.75, 25, 0.5, 0, clean_low=0.1), stack(b, "cloud b", 0.75, 25, 0.5, 0, clean_low=0.1)
    return tame(y * 0.7 + z * 0.7 + far_away(y + z, "cloudline", 5.0, 0.7, 0, 3000, 0.5, BEAT * 1.5) + glow(d, "cloud low", 0.0, 12, None, 0.35) * 0.8, 13)


@P.clip(HARMONY, 8, moods="front", energy=(0, 1), solo=True)
def barometer(r):
    """The lowest string sinks, a little further every time."""
    x = r.strings(bari(), "0:d2*3.4>-1!70 | 1:eb2*2.4>-1!64 | 0:f2*3.4>-2!70 | 2:d2+a2*2!60 | 0:d2*3.4>-1!70 | 1:g2*2.4>-2!66 | 0:eb2+bb2*3.4!68 | 1:d2+a2*3!66", "", LAZY)
    t = r.strings(black(), "2:d4*.25!36 2.25:d4*.25!42 2.5:d4*.25!48 2.75:d4*.25!54 3:d4*1!56 | | | 2:eb4*.25!36 2.25:eb4*.25!42 2.5:d4*.25!48 2.75:d4*.25!54 3:d4*1!56 | | | 2:f4*.25!36 2.25:f4*.25!42 2.5:eb4*.25!48 2.75:eb4*.25!52 3:d4*1.5!56 |", "drops", LAZY)
    y = stack(x, "barometer", 0.0, 34, 0.4, 0.15, starve=0.3)
    z = far_away(stack(t, "drops", 0.0, 26, 0.6, 0, clean_low=0), "barometer", 4.0, 0.9, 0.15, 3200, 0.7, BEAT * 0.75)
    return tame(y * 0.85 + echo(y, BEAT * 1.5, 0.4, 1600) * 0.25 + z * 0.8, 13)


# --- Rolling -----------------------------------------------------------------------------------------------------------


@P.clip(HARMONY, 8, moods="heat ridge", energy=(1, 2))
def mule(r):
    """It limps, it is stubborn, it gets there."""
    a = "0:d2*.7!82 .75:d2*.2.!50 1:f2*.45!66 1.75:d2*.2.!54 2:g2*.7!78 2.75:f2*.2!58 3:d2*.45!70 3.75:c2*.2!56 |"
    b = "0:d2*.7!82 .75:d2*.2.!50 1:f2*.45!66 1.75:d2*.2.!54 2:a2*.45!80 2.75:g2*.2!60 3:f2*.7~10!74 |"
    c = "0:d2*.7!82 .75:d2*.2.!50 1:c3*.45!72 1.75:a2*.2!56 2:g2*.7!76 2.75:f2*.2!58 3:eb2*.7!74 |"
    d = "0:d2*1.4~8!84 1.75:c2*.2!56 2:d2*1.4!78 |"
    return two(r, a + b + a + d + a + b + c + d.rstrip("|"), "mule", 34, 0.42, 0.42)


@P.clip(HARMONY, 8, moods="heat", energy=(1, 3))
def dustdevil(r):
    """The low guitar asks, the high one spins on the spot."""
    q = "0:d2*.45!86 .5:f2*.45!74 1:d2*.9!80 | | 0:d2*.45!86 .5:g2*.45!76 1:f2*.45!74 1.5:d2*.9!80 | | 0:d2*.45!86 .5:f2*.45!74 1:d2*.9!80 | | 0:c2*.45!80 .5:eb2*.45!78 1:d2*1.4!84 |"
    a = "| 0:d4*.24!74 .25:c4*.24!62 .5:a3*.24!66 .75:g3*.24!58 1:a3*1.4~14!70 | | 0:f4*.24!76 .25:d4*.24!62 .5:c4*.24!66 .75:a3*.24!58 1:c4*.45!66 1.5:d4*1.4~16!72 |"
    a += "| 0:d4*.24!74 .25:c4*.24!62 .5:a3*.24!66 .75:g3*.24!58 1:f3*.45!64 1.5:g3*1.4!68 | | 0:a3*.24!72 .25:g3*.24!62 .5:f3*.24!64 .75:eb3*.24!60 1:d3*2.4~16!76"
    y = stack(r.strings(bari(), q, ""), "dustdevil", 0.0, 37, 0.42, 0.16)
    y = y + stack(r.strings(black(), q, "side", up=1), "dustdevil side", -0.7, 33, 0.52, 0.16, clean_low=0) * 0.45
    z = stack(r.strings(green(), a, "spin"), "dustdevil spin", 0.45, 34, 0.6, 0.1, octave=0.4, clean_low=0)
    return tame(y + z * 0.7 + echo(z, BEAT * 0.75, 0.5, 2400) * 0.35, 12)


@P.clip(HARMONY, 8, moods="neon", energy=(1, 3))
def arcade(r):
    """Octaves that jump against the beat."""
    fig = [("0", "d3"), ("0.75", "d4"), ("1.5", "c4"), ("2.25", "d3"), ("2.5", "a3"), ("3.25", "f3")]
    end = [("0", "d3"), ("0.75", "eb4"), ("1.5", "d4"), ("2.25", "c4"), ("3", "a3"), ("3.5", "g3")]
    line = lambda f: " ".join(f"{t}:{k}*.4.!{78 if i in (0, 2) else 60}" for i, (t, k) in enumerate(f))
    x = r.strings(green(), "|".join([line(fig)] * 3 + [line(end)] + [line(fig)] * 3 + ["0:f3*.4.!76 .75:eb3*.4.!64 1.5:d3*1.8~10!78"]), "", TIGHT)
    b = r.strings(bari(), "|".join(["0:d2*.45.!80 1.5:d2*.45.!64 2.5:d2*.45.!60"] * 8), "low", TIGHT)
    y = phaser(stack(x, "arcade", 0.0, 31, 0.6, 0.0, octave=0.5, clean_low=0.1), 2 * r.piece.bar, 0.8)
    return tame(y + echo(y, BEAT * 0.75, 0.5, 2600) * 0.5 + stack(b, "arcade low", 0.0, 32, 0.35, 0.1) * 0.6, 12)


@P.clip(HARMONY, 8, moods="ridge heat", energy=(1, 3))
def hairpin(r):
    """High on the neck against an open string: round one corner, round the next."""
    a = "0:d3+a3*.7!78 .75:d3+bb3*.2!58 1:d3+c4*.9!76 2:d3+a3*.45!68 2.5:d3+g3*.9!72 3.5:d3+f3*.45!64 |"
    b = "0:d3+g3*.7!78 .75:d3+a3*.2!58 1:d3+a3*2.4~10!76 |"
    c = "0:d3+f3*.7!76 .75:d3+g3*.2!58 1:d3+a3*.9!76 2:d3+c4*.45!72 2.5:d3+d4*1.4~12!80 |"
    d = "0:c3+g3*.9!74 1:d3+f3*.9!74 2:d3*1.8~10!80 |"
    y = 0
    for side, who in ((-1, black), (1, green)):
        y = y + stack(r.strings(who(), a + b + c + d + a + b + c + d.rstrip("|"), f"side{side}", spread=0.01), f"hairpin{side}", side * 0.75, 27, 0.5, 0.18)
    g = r.strings(bari(), "0:d2*3.6!74 | 0:d2*3.6!70 | 0:f2*1.9!72 2:g2*1.9!72 | 0:c2*.9!70 1:d2*2.8!74 | 0:d2*3.6!74 | 0:d2*3.6!70 | 0:f2*1.9!72 2:g2*1.9!72 | 0:c2*.9!70 1:d2*2.8!74", "low")
    return tame(y + stack(g, "hairpin low", 0.0, 34, 0.35, 0.15) * 0.75 + spring(y, "hairpin") * 0.2, 12)


@P.clip(HARMONY, 8, moods="front", energy=(1, 3))
def hail(r):
    """Groups of three, three and two, damped, with the hand coming off when it hurts."""
    def bar(k, last):
        return " ".join(f"{i / 4}:{k if i < 12 else last}*{'.7' if i in (0, 6) else '.22'}{'' if i in (0, 6) else '.'}!{88 if i in (0, 6, 12) else 58}" for i in (0, 3, 4, 5, 6, 9, 10, 11, 12, 14)) + " |"
    line = bar("d2", "f2") + bar("d2", "eb2") + bar("eb2", "ab2") + bar("d2", "c2")
    y = two(r, (line * 2).rstrip("|"), "hail", 38, 0.45, 0.5, TIGHT, 0.1, 0.8)
    x = r.strings(green(), "| | 0:g4*.4!66 .5:a4*3<-2~18!72 | | | | 0:c5*.4!66 .5:g4*.9!68 1.5:f4*2.4<2~18!72 |", "cry", LAZY)
    z = stack(x, "cry", 0.0, 34, 0.6, 0.0, octave=0.7, clean_low=0)
    return tame(y + far_away(z, "hail", 3.0, 0.6, 0.3, 2800, 0.5, BEAT) * 0.8, 11)


# --- Flat out ----------------------------------------------------------------------------------------------------------


@P.clip(HARMONY, 8, moods="heat", energy=(3, 4))
def scorch(r):
    """Four strokes, a hole, and the whole band falls into it."""
    a = "0:d2+a2*.45!92 .5:d2+a2*.45!80 1:f2+c3*.45!86 1.5:d2+a2*.9!88 3:g2+d3*.45!84 3.5:f2+c3*.45!80 |"
    b = "0:d2+a2*.45!92 .5:d2+a2*.45!80 1:c3+g3*.45!86 1.5:a2+d3*1.9!90 |"
    c = "0:eb2+bb2*.45!90 .5:eb2+bb2*.45!80 1:d2+a2*.45!84 1.5:ab2+eb3*.9<-1!90 2.5:g2+d3*.45!84 3:d2+a2*.9!88 |"
    d = "0:d2+a2*3!94 3.25:c3*.2!66 3.5:d3*.45!74 |"
    text = (a + b + c + d) * 2
    y = stack(r.strings(bari(), text.replace("+a2", "").replace("+c3", "").replace("+d3", "").replace("+bb2", "").replace("+eb3", "").replace("<-1", "").replace("c3+g3", "c2"), "low"), "scorch low", 0.0, 36, 0.36, 0.12) * 0.8
    for side, who in ((-1, black), (1, green)):
        y = y + stack(r.strings(who(), text.rstrip("|"), f"side{side}", spread=0.01), f"scorch{side}", side * 0.85, 38, 0.52, 0.18)
    z = stack(r.strings(green(), "| 2.5:d4*.24!70 2.75:f4*.24!70 3:g4*.9<-2!80 | | 1:a4*1.4<-2~18!84 2.5:g4*.4!70 3:f4*.9!72 | | 2.5:d4*.24!70 2.75:f4*.24!70 3:a4*.9<-2!82 | | .5:c5*.4!80 1:a4*.4!74 1.5:g4*.4!72 2:d4*1.9~20!82", "lead"), "scorch lead", 0.0, 36, 0.6, 0.0, octave=0.7, clean_low=0)
    return tame(y + (z + echo(z, BEAT * 0.75, 0.45, 2400) * 0.5) * 0.55, 11)


@P.clip(HARMONY, 8, moods="ridge neon", energy=(3, 4))
def tailwind(r):
    """Whole chords in quick strokes, one long wave of them."""
    d, e, f, c, g = "d3+a3+d4", "eb3+bb3+eb4", "f3+a3+d4", "c3+g3+c4", "g3+c4"
    ch = [(d, d), (d, e), (g, f), (e, e), (e, c), (d, d), (d, c), (e, d)]       # Two to a bar
    text = "|".join(" ".join(f"{i / 4}:{c[i // 8]}*.25{'u' if i % 2 else ''}!{(84, 54, 64, 54)[i % 4] - 6 + abs(((b * 16 + i) % 64) - 32) // 4}" for i in range(16)) for b, c in enumerate(ch))
    y = 0
    for side, who in ((-1, black), (1, green)):
        z = stack(r.strings(who(), text, f"side{side}", spread=0.006), f"tailwind{side}", side * 0.85, 27, 0.5, 0.2, clean_low=0.1)
        y = y + sweep(z, 1200, 5200, 4 * r.piece.bar)
    b = "|".join(" ".join(f"{i / 2}:{c[i // 4].split('+')[0].replace('3', '2')}*.46{'.' if i % 2 else ''}!{86 if i % 4 == 0 else 62}" for i in range(8)) for c in ch)
    return tame(y * 0.85 + stack(r.strings(bari(), b, "low"), "tailwind low", 0.0, 34, 0.35, 0.12) * 0.85, 11)


@P.clip(HARMONY, 8, moods="front heat", energy=(3, 4))
def siren(r):
    """One note bent until it breaks, over a riff of two."""
    a = "0:d1+d2*.9!92 1:d2*.22.!60 1.25:d2*.22.!60 1.5:eb2*.45!84 2:d1+d2*.9!90 3:d2*.22.!60 3.25:d2*.22.!60 3.5:c2*.45!80 |"
    b = "0:d1+d2*.9!92 1:d2*.22.!60 1.25:d2*.22.!60 1.5:f2*.45!84 2:eb2*.9!88 3:d2*.9!86 |"
    y = two(r, ((a + b) * 4).rstrip("|").replace("d1+", ""), "siren", 38, 0.45, 0.55, TIGHT, 0.0, 0.85)
    x = r.strings(green(), "0:g4*3.4>2~16!78 | 0:a4*3.4!76 | 0:g4*1.9>1!78 2:f4*1.9>2!76 | 0:d4*3.4~20!78 | 0:c5*3.4>2~16!82 | 0:d5*3.4~18!80 | 0:c5*1.4>-1!80 1.5:a4*2.4>1!78 | 0:d4*3.4~22!80", "bend")
    z = phaser(stack(x, "bend", 0.0, 39, 0.6, 0.0, octave=0.6, clean_low=0), 5, 0.7)
    return tame(y + (z + echo(z, BEAT * 0.75, 0.55, 2400) * 0.6) * 0.55, 11)


# --- Below -------------------------------------------------------------------------------------------------------------


@P.clip(LOW, 8, moods="heat ridge", energy=(1, 3))
def gearbox(r):
    a = "0:d1*.7!84 .75:d1*.2!56 1:f1*.45!70 1.75:d1*.2!56 2:g1*.7!78 2.75:f1*.2!58 3:d1*.9!74 |"
    b = "0:d1*.7!84 .75:d1*.2!56 1:f1*.45!70 2:a1*.45!78 2.5:g1*.45!66 3:f1*.9!72 |"
    d = "0:d1*1.4!84 1.75:c2*.2!58 2:d1*1.4!80 3.5:a1*.4!58 |"
    return fuzz_bass(r.strings(low(), (a + b + a + d) * 2), "gearbox", 28, 0.55)


@P.clip(LOW, 8, moods="heat", energy=(1, 2))
def camel(r):
    """Three long steps and a short one."""
    x = "0:d1*1.4!84 1.5:d1*1.4!72 3:c2*.9!72 | 0:a1*1.4!76 1.5:g1*1.4!72 3:f1*.9!70 | 0:d1*1.4!84 1.5:d1*1.4!72 3:f1*.9!72 | 0:g1*1.4!76 1.5:eb1*1.4!74 3:c2*.4!62 3.5:a1*.4!60 |"
    return fuzz_bass(r.strings(low(), x + x.rstrip("|"), "", LAZY), "camel", 24, 0.5, 0.35)


@P.clip(LOW, 8, moods="heat ridge neon", energy=(3, 4))
def flywheel(r):
    """Eighths that climb an octave and roll back."""
    keys = ["d1", "d1", "d2", "d1", "d1", "c2", "d1", "a1", "d1", "d1", "d2", "d1", "f1", "f1", "g1", "a1", "d1", "d1", "d2", "d1", "d1", "c2", "d1", "a1", "g1", "g1", "f1", "f1", "eb1", "eb1", "d1", "c2"]
    return fuzz_bass(r.strings(low(), run(keys, 0.5, 0.45, [90, 64, 76, 62])), "flywheel", 27, 0.55, 0.4)


@P.clip(LOW, 8, moods="neon ridge", energy=(1, 3))
def substation(r):
    """Off the beat, and long enough to feel in the seat."""
    x = "0:d1*.45!86 .75:d1*1.1!76 2.5:d1*.45!66 3.25:c2*.6!70 | 0:d1*.45!86 .75:d1*1.1!76 2.5:f1*.45!68 3.25:eb1*.6!72 | 0:d1*.45!86 .75:d1*1.1!76 2.5:d1*.45!66 3.25:a1*.6!70 | 0:g1*.45!80 .75:g1*1.1!74 2.5:f1*.45!70 3:d1*.9!78 |"
    y = r.strings(low(), x + x.rstrip("|"), "", TIGHT)
    return tame(fuzz_bass(y, "substation", 26, 0.3, 0.4) + sweep(eq(fuzz_bass(y, "substation torn", 30, 1.0, 0.5), ("high", 240)), 380, 2200, 2 * r.piece.bar, peak=0.8) * 0.4, 9)


@P.clip(LOW, 8, moods="neon front", energy=(3, 4))
def culvert(r):
    """Quick pairs under a straight beat."""
    bars = []
    for b in range(8):
        k = ("d1", "eb1", "d1", "ab1")[b % 4]
        bars.append(" ".join(f"{t}:{k if t < 3 else ('d1', 'd1', 'a1', 'c2')[b % 4]}*{n}!{v}" for t, n, v in ((0, .24, 88), (.25, .24, 60), (.75, .24, 70), (1, .45, 78), (1.75, .24, 62), (2, .24, 84), (2.25, .24, 60), (2.75, .24, 70), (3, .45, 78), (3.5, .45, 70))))
    return fuzz_bass(r.strings(low(), "|".join(bars), "", TIGHT), "culvert", 27, 0.55, 0.42)


@P.clip(LOW, 8, moods="front ridge", energy=(1, 2))
def boulder(r):
    """Half as fast: one stroke, and wait until it has stopped rolling."""
    x = "0:d1*3!92 3.5:d1*.4!62 | 0:d1*1.9!86 2.5:c2*1.4!70 | 0:eb1*3!90 3.5:eb1*.4!62 | 0:d1*2.4!88 3:a1*.9!66 | 0:d1*3!92 3.5:d1*.4!62 | 0:f1*1.9!86 2.5:g1*1.4!72 | 0:eb1*1.9!88 2:f1*1.9!84 | 0:d1*3.4!90"
    return fuzz_bass(r.strings(low(), x, "", LAZY), "boulder", 32, 0.6, 0.35)


# --- Behind ------------------------------------------------------------------------------------------------------------


@P.clip(DRUMS, 8, moods="heat", energy=(1, 1))
def rattle(r):
    """A shaker of a hat, a stick on the rim, a kick that is only thinking about it."""
    a = {"kick": "8....... ..4.....", "sweep": "5.3.6.3. 5.3.6.35", "side": "....6... ....6..3", "foot": "....4... ....4..."}
    b = {"kick": "8....... ..4..5..", "sweep": "5.3.6.3. 5.336.3.", "side": "....6... ..3.6...", "foot": "....4... ....4..."}
    return beat(kit(), r, [a, b, a, b, a, b, a, b], name="shed", dirt=0.45, space=0.35, seconds=1.0, dark=1)


@P.clip(DRUMS, 8, moods="heat ridge front", energy=(1, 1))
def hooves(r):
    """Toms only, going round."""
    a = {"kick": "8....... 5.......", "tom3": "...6..5. ...6....", "tom4": "7.....4. 7.....5.", "tom2": "........ ......4.", "foot": "....5... ....5..."}
    b = {"kick": "8....... 5.......", "tom3": "...6..5. ........", "tom4": "7.....4. 7..6....", "tom2": "........ ..5..65.", "foot": "....5... ....5..."}
    return beat(mallets(), r, [a, a, a, b] * 2, name="canyon wall", dirt=0.35, space=0.35, seconds=1.4, dark=2)


@P.clip(DRUMS, 8, moods="heat ridge", energy=(2, 3))
def washboard(r):
    """It shuffles, and the small strokes matter more than the big ones."""
    a = {"kick": "9.....6. 7.......", "snare": "..1.8..2 .1.29.12", "hat": "7.557.55 7.557.55"}
    b = {"kick": "9.....6. 7..6....", "snare": "..1.8..2 .1.29..1", "hat": "7.557.55 7.557...", "open": "........ ......7."}
    d = {"kick": "9.....6. 7.......", "snare": "..1.8..2 5.557788", "hat": "7.557.55 ........"}
    return beat(kit(), r, [dict(a, crash="6" + "." * 15), b, a, b, a, b, a, d], name="shed", dirt=0.45, space=0.24, seconds=0.7)


@P.clip(DRUMS, 8, moods="heat ridge", energy=(3, 4))
def roadtrain(r):
    """Straight on, with the open hat like a wheel."""
    a = {"kick": "9.....6. 9..7....", "rim": "....9... ....9...", "open": "6...5... 6...5...", "snare": ".......1 ..2....."}
    b = {"kick": "9.....6. 9.6....6", "rim": "....9... ....9..5", "open": "6...5... 6...5...", "snare": "..1....1 ........"}
    d = {"kick": "9...7.6. 9.......", "rim": "....9... 7...7...", "open": "7...7... ........", "tom2": "........ .77.....", "tom3": "........ .....77.", "tom4": "........ .......8"}
    return beat(kit(), r, [dict(a, crash="8" + "." * 15), b, a, b, dict(a, crash="7" + "." * 15), b, a, d], name="shed", dirt=0.35, space=0.28, seconds=0.9, push=3)


@P.clip(DRUMS, 8, moods="neon", energy=(2, 3))
def relay(r):
    """Half a machine: the hat is even, the snare comes where it is not expected."""
    a = {"kick": "9.....7. ..7.....", "rim": "....8... .....8..", "hat": "6464 6464 6464 6464"}
    b = {"kick": "9.....7. ..7...6.", "rim": "....8... ....8...", "hat": "6464 6464 6464 64..", "open": "........ ......6."}
    return beat(kit(), r, [a, b, a, b, a, b, a, dict(b, snare="........ ......57")], TIGHT, name="underpass", dirt=0.65, space=0.3, seconds=0.7, dark=1, push=5)


@P.clip(DRUMS, 8, moods="front neon", energy=(3, 4))
def piledriver(r):
    """Every beat a kick, every kick a reason."""
    a = {"kick": "9...9... 9...9.7.", "rim": "....9... ....9...", "crash": "6....... ........", "loose": "..7...7. ..7...7.", "tom4": "........ ........"}
    b = {"kick": "9...9... 9..79...", "rim": "....9... ....9...", "crash": "........ ........", "loose": "..7...7. ..7...7.", "tom4": "........ ......6."}
    d = {"kick": "9...9... 9.9.9.9.", "rim": "....9... 5.6.7.89", "loose": "..7...7. ........", "tom4": "........ 7.7.7.7."}
    return beat(kit(), r, [a, b, b, b, a, b, b, d], TIGHT, name="underpass", dirt=0.4, space=0.3, seconds=0.8, dark=1, push=3)


@P.clip(DRUMS, 8, moods="ridge front", energy=(2, 4))
def rockfall(r):
    """The toms carry it, the snare only says where the bar is."""
    a = {"kick": "9.....7. ..7.....", "rim": "....8... ....8...", "tom4": "..7..7.. 7..7..6.", "tom3": "........ ......6.", "ride": "7...6... 7...6..."}
    b = {"kick": "9.....7. ..7.....", "rim": "....8... ....8...", "tom4": "..7..7.. 7.......", "tom3": "........ ..76....", "tom2": "........ ......76", "ride": "7...6... 7...6..."}
    return beat(kit(), r, [dict(a, crash="7" + "." * 15), a, a, b, a, a, a, b], name="canyon wall", dirt=0.45, space=0.38, seconds=1.4, dark=1)


@P.clip(DRUMS, 8, moods="heat", energy=(2, 3))
def ditch(r):
    """Leans back so far that one hand touches the ground."""
    a = {"kick": "9......6 ..8.....", "rim": "....9... ....9...", "snare": ".......1 .2.1..2.", "loose": "7.4.6.4. 7.4.6.4."}
    b = {"kick": "9..5.... ..8..5..", "rim": "....9... ....9...", "snare": "..1....2 .....1..", "loose": "7.4.6.4. 7.4.6.4."}
    d = {"kick": "9......6 ..8.....", "rim": "....9... ........", "loose": "7.4.6.4. 7.......", "snare": "........ ....6.78", "tom4": "........ ....7..."}
    return beat(kit(), r, [dict(a, crash="6" + "." * 15), b, a, b, a, b, a, d], LAZY, name="shed", dirt=0.45, space=0.3, seconds=0.9)
