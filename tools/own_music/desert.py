"""Desert: one place, one key, one tempo, many lights. 108 beats, everything on a low D.

No rows of chords: riffs over a drone, with the flat second (e flat) and the flat fifth (a flat) as the grit in it. So every
clip goes with every other, may start on any group of four bars, and the game can mix by where the player is, how fast, and at what hour:
    heat    day, plains, desert     fuzz on low strings, loose heavy drums
    neon    night, dawn             damped notes into echoes, a bass like a machine
    ridge   heights, snow, forest   slide and quick strokes in a large space
    front   storm                   a cluster that never settles, drums far away
"""
from instruments import gretsch, jazz_bass, rusty, six
from play import Feel, pitch
from rigs import clean, far_away, fuzz_bass, glow, heavy, stack
from score import BASS as LOW, DRUMS, HARMONY, PAD, Piece, grid
from tone import backwards, echo, eq, level, noise, phaser, spring, stereo, sweep, tame, tremolo, wow

import numpy as np

P = Piece("desert", 108, Feel(late=0.008, drift=0.006, scatter=0.004, swing=0.13, uneven=0.09))
BEAT = 60 / 108
LAZY = Feel(late=0.012, drift=0.012, scatter=0.006, swing=0.13, uneven=0.12)
TIGHT = Feel(late=0.003, drift=0.003, scatter=0.003, swing=0.04, uneven=0.09)
DADGAD = [pitch(n) for n in ("d2", "a2", "d3", "g3", "a3", "d4")]
DROP = [pitch(n) for n in ("d1", "a1", "d2", "g2", "b2", "e3")]
_kept = {}


def have(name, make):
    if name not in _kept:
        _kept[name] = make()
    return _kept[name]


green = lambda: have("green", lambda: gretsch("green", DADGAD))
black = lambda: have("black", lambda: gretsch("black", DADGAD))
bari = lambda: have("bari", lambda: six("spaghetti", DROP))
flat = lambda: have("flat", lambda: six("linguine", DROP))
low = lambda: have("low", lambda: jazz_bass([pitch(n) for n in ("d1", "a1", "d2", "g2")]))
kit = lambda: have("kit", lambda: rusty("stick", 2.0))
mallets = lambda: have("mallets", lambda: rusty("mallet", 2.0))


def fit(x, to):
    return level(x, to)


def dust_in_the_air(r, name, lo=900, hi=5000, seconds=13.0):
    """Hiss of the amplifiers through a slow filter: the air between the notes. And the ground: a low D that is felt, not heard."""
    n = noise(f"{r.piece.name} {name}", (int(r.seconds * 48000), 2)).astype(np.float32)
    hiss = sweep(eq(n, ("high", 700), ("low", 10000)), lo, hi, seconds, peak=0.8)
    floor = r.strings(bari(), "0:d1*16@12!60 1:d2*14@12!50 | | | | 0:d1*16@12!60 1:d2*14@12!50 | | |", "floor", LAZY)
    return fit(hiss, -42) + stereo(fit(eq(floor, ("low", 90, 0.7), ("low", 140, 0.7), ("bell", 40, 1.0, 5.0)), -31))


# --- What is always there ----------------------------------------------------------------------------------------------


@P.clip(PAD, 8, moods="heat", energy=(0, 4))
def shimmer(r):
    """Heat over the road: a fuzz that is held until it feeds back, far away, with holes wandering through it. The drone and the
    line have an amplifier each; through one they would grind."""
    a = r.strings(green(), "0:d3+a3*15@20!60 | | | | 0:d3+a3*15@20!60 | | |", "a", LAZY)
    c = r.strings(black(), "| 2:c4*8@30!44 | 3:eb4*1.5@14!34 | 1:g3*6@18!42 | | 2:c4*9@30!44 | 3:d4*3@20!38 | 1:g3*6@18!40", "c", LAZY)
    b = r.strings(bari(), "0:d1+a1*16@16!65 | | | | 0:d1+a1*16@16!65 | | |", "b", LAZY)
    held = phaser(stack(a, "shimmer", 0.0, 38, 0.45, 0.0, clean_low=0), 11)
    line = stack(c, "shimmer line", 0.0, 34, 0.5, 0.0, clean_low=0)
    ground = sweep(stack(b, "shimmer low", 0.0, 34, 0.2, 0.0), 160, 900, 4 * r.piece.bar, peak=1.0)
    far = fit(far_away(held, "canyon", 4.5, 1.0, 0.10, 2400), -35) + fit(far_away(line, "canyon line", 4.5, 1.0, 0.10, 2600, 0.6, BEAT * 1.5), -31.5)
    return far + fit(ground, -28.5) + dust_in_the_air(r, "air", seconds=13.0)


@P.clip(PAD, 8, moods="neon", energy=(0, 4))
def undertow(r):
    """Notes that are sucked in backwards over a string so slack that it growls."""
    a = r.strings(green(), "2:a3*4!55 | 2:d4*4!50 | 2:c4*4!50 | 1:a3*2!45 3:g3*3!45 | 2:a3*4!55 | 2:eb4*1.5!50 | 0:d4*6!50 | 2:f3*3!50", "a", LAZY)
    b = r.strings(flat(), "0:d1*16@12!70 | | | | 0:d1*16@12!70 | | |", "b", LAZY)
    back = backwards(clean(a, "back", 0.0, 14, None, 0, 0), "tunnel", 3.0, 2600)
    growl = sweep(stack(b, "growl", 0.0, 38, 0.25, 0.0, starve=0.4), 110, 700, 2 * r.piece.bar, peak=1.5)
    return fit(wow(back + echo(back, BEAT * 0.75, 0.6, 1800) * 0.6, 2.2), -31) + fit(growl, -28.5) + dust_in_the_air(r, "air", seconds=9.0)


@P.clip(PAD, 8, moods="ridge", energy=(0, 4))
def thin_air(r):
    """Quick strokes high up, washed out by distance until only a glitter is left."""
    text = " ".join(f"{i / 4}:{'d5' if i % 32 < 16 else 'a4'}*.25!{30 + 18 * abs(((i / 32) % 2) - 1):.0f}" for i in range(64))
    text = "|".join(" ".join(f"{(i % 16) / 4}:{('d5', 'a4', 'c5', 'g4')[(i // 32) % 4]}*.25!{34 + int(20 * abs((i % 32) / 16 - 1))}" for i in range(b * 16, b * 16 + 16)) for b in range(8))
    a = r.strings(green(), text, "a", LAZY)
    b = r.strings(bari(), "0:d1+a1+d2*16@25!60 | | | | 0:d1+a1+d2*16@25!60 | | |", "b", LAZY)
    glitter = phaser(far_away(stack(a, "glitter", 0.0, 24, 0.55, 0.0, clean_low=0), "cirque", 6.0, 1.0, 0.0, 3600, 0.8, BEAT * 0.75), 15, 0.7)
    return fit(glitter, -31) + fit(far_away(stack(b, "roots", 0.0, 30, 0.15), "cirque low", 3.5, 0.5, 0.6, 900), -29) + dust_in_the_air(r, "air", seconds=17.0)


@P.clip(PAD, 8, moods="front", energy=(0, 4))
def pressure(r):
    """The weather comes: a low string that is worn down slowly, and now and then a note that does not belong there."""
    a = r.strings(bari(), "0:d1*16@30!70 | | 0:d2*7@30!50 | | 0:d1*16@30!70 | | 0:a1*7@30!55 |", "a", LAZY)
    b = r.strings(black(), "0:d3*8@30!50 | 2:eb3*1.8@12!45 | | 2:a3*8@30!45 | | 2:f3*3@25!42 | | 0:d3*3@15!40", "b", LAZY)
    grind = sweep(stack(a, "grind", 0.0, 40, 0.3, 0.2, starve=0.5), 120, 1300, 3 * r.piece.bar, peak=2.0)
    cloud = phaser(far_away(stack(b, "cloud", 0.0, 36, 0.4, 0, clean_low=0), "front", 5.0, 1.0, 0.0, 2200, 0.7, BEAT), 7)
    gusts = sweep(eq(noise("gusts", (int(r.seconds * 48000), 2)).astype(np.float32), ("high", 120), ("low", 3000)), 180, 1400, 2.6 * r.piece.bar, peak=2.0)
    return fit(grind, -28) + fit(cloud, -31) + fit(gusts, -38) + dust_in_the_air(r, "air", seconds=11.0)


@P.clip(PAD, 8, moods="heat ridge", energy=(0, 4))
def mirror(r):
    """Water on the road that is not there: a slide that hangs a hair beside the note, and its own shadow."""
    a = r.strings(black(), "0:d3*7@40!52 3:eb3*4@60!38 | | 0:d3*6@40!48 | 1:a3*6@60!42 | | 1:d4*6@50!42 | | 0:ab3*3@50!38 2:c4*4@40!36 |", "a", LAZY)
    b = r.strings(bari(), "0:d1+d2*16@20!62 | | | | 0:d1+a1*16@20!62 | | |", "b", LAZY)
    held = wow(stack(a, "mirror", 0.0, 38, 0.45, 0.0, clean_low=0), 3.5)
    shadow = backwards(eq(held, ("high", 300)), "salt", 4.0, 2600)
    ground = sweep(stack(b, "mirror low", 0.0, 36, 0.25, 0.0), 140, 700, 5 * r.piece.bar, peak=1.2)
    return fit(far_away(held, "salt", 4.0, 1.0, 0.12, 2800, 0.7, BEAT * 1.5), -31) + fit(shadow, -34) + fit(ground, -27.5) + dust_in_the_air(r, "air", seconds=15.0)


@P.clip(PAD, 8, moods="neon ridge", energy=(0, 4))
def wires(r):
    """Under a power line at night: a hum that breathes with the beat, and sparks far off."""
    a = r.strings(flat(), "0:d2+a2*16@12!66 | | | | 0:d2+ab2*8@12!60 | | 0:d2+a2*8@12!62 |", "a", LAZY)
    b = r.strings(green(), "3.5:d5*.5!40 | | 1.75:eb5*.25!34 2:d5*1!30 | | 0.5:a4*.5!38 | 3:c5*.5!34 | | 2.25:ab4*.25!32 2.5:a4*1!36", "b", LAZY)
    hum = tremolo(phaser(stack(a, "hum", 0.0, 42, 0.3, 0.0, starve=0.3), 13, 0.7), 1 / BEAT, 0.45)
    sparks = far_away(stack(b, "sparks", 0.0, 34, 0.6, 0.0, octave=0.6, clean_low=0), "yard", 5.0, 1.0, 0.0, 3400, 0.9, BEAT * 0.75)
    return fit(sweep(hum, 200, 1100, 4 * r.piece.bar, peak=1.2), -28.5) + fit(sparks, -33) + dust_in_the_air(r, "air", seconds=8.0)


@P.clip(PAD, 8, moods="front", energy=(0, 4))
def wall(r):
    """The front itself: many quick strokes on the low strings, so far away that they are only a rumble that swells."""
    text = "|".join(" ".join(f"{i / 4}:{('d2', 'd2', 'eb2', 'd2')[b % 4]}*.25!{34 + int(26 * abs(((b * 16 + i) % 64) / 32 - 1))}" for i in range(16)) for b in range(8))
    a = r.strings(bari(), text, "a", LAZY)
    b = r.strings(flat(), "0:d1*16@25!70 | | | | 0:d1*16@25!70 | | |", "b", LAZY)
    rumble = far_away(stack(a, "rumble", 0.0, 34, 0.3, 0.0), "plain", 5.0, 1.0, 0.0, 1600, 0.6, BEAT)
    ground = sweep(stack(b, "wall low", 0.0, 40, 0.3, 0.1, starve=0.3), 100, 900, 4 * r.piece.bar, peak=1.8)
    rain = sweep(eq(noise("rain", (int(r.seconds * 48000), 2)).astype(np.float32), ("high", 500), ("low", 6000)), 700, 2600, 3.3 * r.piece.bar, peak=1.0)
    return fit(rumble, -29.5) + fit(ground, -29) + fit(rain, -40) + dust_in_the_air(r, "air", seconds=10.0)


# --- Standing still ----------------------------------------------------------------------------------------------------


@P.clip(HARMONY, 8, moods="heat ridge", energy=(0, 1), solo=True)
def ember(r):
    """An amplifier that has been left too loud, somebody who plays only what is needed, and somebody else who answers."""
    x = r.strings(bari(), "0:d2*6<-2!70 2.75:f2*1!50 3.5:g2*3<-1~10!62 | 2:ab2*.75!55 2.75:g2*1!50 3.5:f2*3!55 | 1:d2*5~8!66 | 2.5:c2*.5!45 3:d2*4!55 |"
                          "0:a2*4<-2~14!70 2.75:c3*1!58 3.5:a2*2.4!55 | 2:g2*.75!55 2.75:f2*.75!50 3.5:eb2*2.4!58 | 2:d2*6~10!66 | 2.75:a1*.5!50 3.5:d2*2!50", "", LAZY)
    ring = r.strings(green(), "1:a3*3!40 1.5:d4*3!44 | .5:c4*2!40 1:d4*3!36 | 0:a3*4!42 2:c4*3!44 2.5:d4*4!50 3.25:f4*2!46 | .5:d4*2!38 1.5:a3*3!36 |"
                              "1:d4*3!44 1.5:f4*3!46 2.25:d4*2!38 | .5:c4*2!42 1:a3*3!36 | 0:d3*5!42 .5:a3*4!40 1:d4*3!44 3:g4*2<-1!50 | 0:f4*1.5!46 1.5:d4*3!42", "ring", LAZY)
    slide_ = r.strings(black(), " | 1:d4*2.5<-5~18!50 | | 0:c4*2<2~14!48 | | 1:a3*2.5<3~18!48 | | 2:d3*2<-2!44", "slide", LAZY)
    y = glow(x, "ember", -0.2, 18, (108 / 60 * 1.5, 0.3), 0.3) + glow(ring, "ember ring", 0.45, 10, (108 / 60 * 2, 0.4), 0.45) * 0.5
    z = stack(slide_, "ember slide", 0.0, 24, 0.5, 0.0, clean_low=0)
    return tame(y + (z * 0.4 + echo(z, BEAT * 0.75, 0.6, 2200) * 0.6 + far_away(z, "ember far", 4.0, 0.6)) * 0.3, 13)


@P.clip(HARMONY, 8, moods="neon front ridge", energy=(0, 1), solo=True)
def mirage(r):
    """Slide: no note is ever quite where it should be. Under it open strings that somebody forgot to stop."""
    x = r.strings(green(), "0:d4*4<-5~22!62 3:c4*1<2!48 | .5:a3*5<3~20!58 | 1:f3*1.5<-2!50 2.5:g3*4<-2~18!58 | 2:ab3*1<-1!50 3:g3*2<1!46 |"
                           "0:d4*3<-5~22!62 2.5:eb4*1<-1!52 3.5:d4*4<1~20!58 | | .5:a3*2<5!55 2.5:c4*4<-3~20!58 | 2:a3*3<3~18!50", "", LAZY)
    low_ = r.strings(bari(), "0:d1*7!60 1:a1*6!46 2:d2*5!48 3:f2*4!44 | 1.5:d2*2!40 2.5:a1*3!42 | 0:d1*7!60 1:a1*6!46 2:c2*5!48 3:d2*4!44 | 1.5:eb2*1.5!44 3:d2*3!42 |"
                             "0:d1*7!60 1:a1*6!46 2:d2*5!48 3:g2*4!46 | 1.5:f2*2!42 2.5:d2*3!42 | 0:c2*6!56 1:g2*5!46 2:c3*4!44 | 0:d1*6!58 1:a1*5!46 2.5:d2*3!44", "low", LAZY)
    y = wow(stack(x, "mirage", 0.1, 23, 0.5, 0.0, clean_low=0.1), 1.8)
    return tame(y * 0.7 + echo(y, BEAT * 0.75, 0.62, 2200) * 0.5 + far_away(y, "mirage", 4.0, 0.5, 0.0, 2600) + glow(low_, "mirage low", -0.2, 13, None, 0.35) * 0.75, 13)


@P.clip(HARMONY, 8, moods="heat", energy=(0, 1), solo=True)
def rust(r):
    """Slack chords that fall apart while they ring, and a hand that wanders over the high strings meanwhile."""
    x = r.strings(bari(), "0:d1*7!56 .06:a1+d2+a2*7!56 2.5:f2*3!48 | 1:eb2*1!50 2:d2*5!52 | 0:d1*3!56 .06:a1+d2+a2*3!56 3:c2+g2*4!54 | 1.5:ab2*1<-1!54 2.5:g2*1!48 3.5:f2*1!48 |"
                          "0:d1*7!56 .06:a1+d2+a2*7!58 2.5:a2*3!50 | 1:c3*1!52 2:g2*3~10!54 | 0:g1+d2+g2*3!64 3:f2*.8!52 | 0:d2*6~8!60", "", LAZY, spread=0.05)
    walk = lambda a, b, c, d: f".5:{a}*4!36 1:{b}*4!42 1.5:{c}*3!38 2:{d}*3!48 2.75:{b}*2!34 3.25:{c}*2!38"
    top = r.strings(black(), "|".join((walk("a3", "d4", "f4", "a4"), walk("a3", "c4", "f4", "g4"), walk("a3", "d4", "f4", "c5"), walk("g3", "c4", "d4", "f4"),
                                       walk("a3", "d4", "f4", "a4"), walk("g3", "c4", "f4", "g4"), walk("g3", "d4", "f4", "g4"), walk("a3", "d4", "f4", "d4"))), "top", LAZY)
    y = glow(x, "rust", -0.25, 7, (108 / 60, 0.25), 0.35)
    z = phaser(glow(top, "rust top", 0.35, 11, (108 / 60 * 2, 0.35), 0.5, 4.0), 8, 0.6)
    return tame(y + z * 0.7 + echo(z, BEAT * 1.5, 0.5, 2400) * 0.25, 13)


@P.clip(HARMONY, 8, moods="neon", energy=(0, 1), solo=True)
def signals(r):
    """Single notes that answer themselves, first backwards, then in the echo."""
    x = r.strings(green(), "0:d4*1.5!62 1.5:a4*1!50 | 2:ab4*1.5<-1!56 3.5:g4*1!48 | 1:f4*1!52 2:d4*3!56 | | 0:c5*1.5!60 1.5:a4*1!50 | 2:g4*1<1!52 3:f4*1!48 | .5:eb4*1!52 1.5:d4*4!58 | 3:a3*1!44", "", LAZY)
    y = clean(x, "signals", 0.0, 15, None, 0.1, 0)
    y = y + backwards(y, "signals back", 2.4, 3000) * 0.9
    return tame(wow(y + echo(y, BEAT * 0.75, 0.66, 2400) * 0.7, 1.8), 13)


@P.clip(HARMONY, 8, moods="ridge front", energy=(0, 1), solo=True)
def cairn(r):
    """Open strings struck with the thumb, far up where nobody else is. The chords stay half clean; only the single notes burn."""
    x = r.strings(black(), "0:d2+a2+d3+g3*7!58 | | 0:c2+g2+d3+f3*7!56 | | 0:d2+a2+d3+a3*7!60 | | 0:f2+c3+d3+g3*3.8!56 | 0:d2+a2+d3*7!58", "", LAZY, spread=0.07)
    one = r.strings(green(), "3:a3*2!50 | 1:g3*3~10!52 | 3:g3*2!48 | 2:f3*1.8!50 | 3:c4*2!54 | 1:a3*3~12!54 | | 1.5:d4*2.4~12!52", "one", LAZY)
    y = glow(x, "cairn", -0.15, 13, (1 / BEAT, 0.2), 0.45, 4.5)
    z = stack(one, "cairn one", 0.3, 22, 0.5, 0.1)
    return tame(y + z * 0.6 + far_away(y + z, "cairn far", 5.0, 0.5, 0, 3000, 0.5, BEAT * 1.5), 13)


# --- Rolling -----------------------------------------------------------------------------------------------------------


def two(r, text, name, gain=34, tone=0.42, top=0.45, feel=None, starve=0.0, width=0.6):
    """The low strings in the middle, a guitar an octave above at each side."""
    y = stack(r.strings(bari(), text, "", feel), name, 0.0, gain, tone, 0.14, starve=starve)
    for side, who in ((-1, black), (1, green)):
        y = y + stack(r.strings(who(), text, f"side{side}", feel, up=1), f"{name}{side}", side * width, gain - 4, tone + 0.1, 0.16, clean_low=0) * top
    return tame(y, 12)


@P.clip(HARMONY, 8, moods="heat front", energy=(1, 2))
def scorpion(r):
    """Low D as a drum, and a tail that stings on the flat fifth."""
    a = "0:d2*.45!84 .5:d2*.2.!52 .75:f2*.7!72 1.5:d2*.4!64 2:ab2*.7<-1!84 2.75:g2*.45!66 3.25:f2*.6!68 |"
    b = "0:d2*1.9~8!84 2.5:c2*.4!62 3:eb2*.45<1!76 3.5:d2*.45!64 |"
    c = "0:d2*.45!84 .5:d2*.2.!52 .75:f2*.7!72 1.5:d2*.4!64 2:a2*.7!84 2.75:c3*.45!72 3.25:ab2*.6!74 |"
    d = "0:g2*.7!80 .75:f2*.45!66 1.25:d2*2.4~10!82 |"
    e = "0:g2*.7!80 .75:f2*.45!66 1.25:d2*.6!78 2:c2*.45!66 2.5:c2*.2.!50 2.75:eb2*.6!72 3.5:d2*.5!70"
    return two(r, a + b + c + d + a + b + c + e, "scorpion", 36)


@P.clip(HARMONY, 8, moods="heat ridge", energy=(1, 3))
def caravan(r):
    """Three against four: the figure of three strokes walks through the bars and comes home every fourth."""
    keys = ["d2", "a2", "d3", "f2", "a2", "eb3", "g2", "a2", "d3", "d2", "ab2", "c3"]
    parts = []
    for bar in range(8):
        words = []
        for i in range(8):
            n = bar * 8 + i
            k = keys[(n % 32) % 12] if n % 32 < 30 else ("c2", "d2")[n % 2]
            words.append(f"{i / 2}:{k}*{'.9' if n % 3 == 2 else '.42'}!{78 if n % 3 == 0 else 54}{'' if n % 3 != 1 else '.'}")
        parts.append(" ".join(words))
    y = two(r, "|".join(parts), "caravan", 27, 0.4, 0.4)
    return tame(y + echo(y, BEAT * 0.75, 0.35, 2000) * 0.22, 12)


@P.clip(HARMONY, 8, moods="neon", energy=(1, 3))
def neon(r):
    """A damped figure that somebody keeps turning the filter on."""
    fig = ["d3", "d3", "a3", "d3", "c4", "d3", "ab3", "g3", "d3", "d3", "f3", "d3", "eb4", "d3", "c4", "a3"]
    bars = []
    for bar in range(8):
        words = []
        for i in range(16):
            if (bar % 4 == 3 and i > 11) or i in ((1, 9, 11) if bar % 2 else (1, 7)):
                continue
            words.append(f"{i / 4}:{fig[i]}*.24.!{(76, 44, 58, 48)[i % 4]}")
        bars.append(" ".join(words))
    x = r.strings(black(), "|".join(bars), "", TIGHT)
    y = sweep(stack(x, "neon", 0.0, 30, 0.6, 0.0, clean_low=0.1), 420, 4200, 8 * r.piece.bar, peak=2.0)
    return tame(y + echo(y, BEAT * 0.75, 0.5, 2400) * 0.6 + far_away(y, "neon", 2.5, 0.25, 0, 2400), 13)


@P.clip(HARMONY, 8, moods="ridge", energy=(1, 3))
def switchback(r):
    """Slide against slide, an octave apart, over a string that keeps ringing."""
    x = r.strings(green(), "0:d3*7!62 0:a3*1.4<-5!64 1.5:c4*2.2<-2~14!62 | 0:g3*1.4<2!58 1.5:a3*2.3<-1~16!62 | 0:d3*7!62 0:f4*1.4<-3!66 1.5:d4*2.2<2~16!62 | .5:c4*1!54 1.5:a3*2.3<2~14!58 |"
                           "0:d3*7!62 0:a3*1.4<-5!64 1.5:c4*2.2<-2~14!62 | 0:d4*1.4<-2!62 1.5:eb4*1<-1!64 2.5:d4*1.4<1!58 | 0:d3*7!62 0:c4*1.4!62 1.5:g3*2.2<2~14!60 | 0:a3*3.6<-2~18!64", "", None)
    low_ = r.strings(bari(), "0:d2*7!70 | | 0:d2*7!70 | | 0:d2*7!70 | | 0:c2*3.6!70 | 0:d2*3.6!70", "low", None)
    y = stack(x, "switchback", 0.25, 27, 0.5, 0.2) + stack(low_, "switchback low", -0.3, 32, 0.3, 0.2) * 0.7
    return tame(y + echo(y, BEAT * 0.75, 0.5, 2200) * 0.4, 13)


@P.clip(HARMONY, 8, moods="heat", energy=(1, 3))
def viper(r):
    """Strikes, and then holds its breath."""
    a = "0:d2*.22!86 .25:d2*.22!60 .5:f2*.4!78 1:g2*.22!74 1.25:ab2*.6<-1!86 2:d2*.9!80 |"
    b = "2.5:c3*.22!66 2.75:a2*.22!64 3:ab2*.4!76 3.5:f2*.45!70 |"
    c = "0:d2*.22!86 .25:d2*.22!60 .5:f2*.4!78 1:g2*.22!74 1.25:c3*.6<-2!88 2:a2*.9~10!80 |"
    d = "1:eb2*.4!74 1.5:f2*.22!64 1.75:eb2*.22!62 2:d2*1.9~8!84 |"
    e = "0:f2*.4!78 .5:eb2*.4!76 1:c2*.4!72 1.5:d2*2.4~10!84"
    return two(r, a + b + c + d + a + b + c + e, "viper", 38, 0.5, 0.5)


@P.clip(HARMONY, 8, moods="front neon", energy=(1, 3))
def sulphur(r):
    """Half as fast and twice as heavy, and a thin guitar that will not let go of one note."""
    x = "0:d1+a1+d2*3.4!90 3.5:d2*.4!56 | 0:eb1+bb1+eb2*1.9!88 2:d1+a1+d2*.9!80 3:d2*.4.!54 3.5:c2*.4!60 | 0:d1+a1+d2*2.4!90 2.5:f2*.45!66 3:g2*.45!66 3.5:f2*.45!62 | 0:ab1+eb2*1.9<-1!88 2:g1+d2*1.9!86 |"
    x += "0:d1+a1+d2*3.4!90 3.5:d2*.4!56 | 0:f1+c2+f2*1.9!88 2:eb1+bb1*.9!82 3:d2*.4.!54 3.5:c2*.4!60 | 0:d1+a1+d2*2.4!90 2.5:ab2*.45!68 3:g2*.45!66 3.5:f2*.45!62 | 0:c2+g2*.9!80 1:ab1+eb2*.9!80 2:d1+a1+d2*1.9!90"
    y = stack(r.strings(bari(), x, "", spread=0.016), "sulphur", 0.0, 27, 0.45, 0.2, clean_low=0.4)
    for side, who in ((-1, black), (1, green)):
        y = y + stack(r.strings(who(), x.replace("<-1", ""), f"side{side}", up=1, spread=0.02), f"sulphur{side}", side * 0.85, 27, 0.55, 0.2, clean_low=0) * 0.5
    x = r.strings(green(), "0:d4*3.5!66 | 0:eb4*2!68 2:d4*2~14!62 | 0:d4*2.4!66 2.5:f4*1.5!66 | 0:ab4*2<-1!72 2:g4*2~16!68 | 0:a4*3.5<-2~14!72 | 0:c5*2!72 2:a4*2~14!66 | 0:ab4*2.4!70 2.5:g4*1.5!64 | 0:f4*1!66 1:eb4*1!66 2:d4*2~18!70", "thin")
    z = stack(x, "sulphur thin", 0.0, 30, 0.6, 0.0, octave=0.5, clean_low=0)
    return tame(y + (z + echo(z, BEAT * 1.5, 0.5, 2200) * 0.6) * 0.45, 11)


@P.clip(HARMONY, 8, moods="neon heat", energy=(1, 3))
def lantern(r):
    """One voice with a broken octave box, and a lot of dark around it."""
    x = r.strings(green(), "0:d3*.9!76 1:f3*.4!66 1.5:d3*1!72 3:c3*.4!60 3.5:d3*2!70 | 2:ab3*.9<-1!76 3:g3*.9!66 | 0:f3*.9!74 1:g3*.4!64 1.5:f3*1!70 3:eb3*.9!68 | 0:d3*2.6~12!76 |"
                           "0:d3*.9!76 1:f3*.4!66 1.5:d3*1!72 3:c3*.4!60 3.5:d3*2!70 | 2:c4*.9<-2!78 3:a3*.9!68 | 0:ab3*1.4!74 1.5:g3*.9!66 2.5:f3*1.4!68 | 0:d3*3~14!78", "", None)
    y = stack(x, "lantern", 0.0, 33, 0.6, 0.12, octave=0.9, clean_low=0.1)
    return tame(wow(y + echo(y, BEAT * 0.75, 0.55, 2200) * 0.5, 1.2), 12)


# --- Flat out ----------------------------------------------------------------------------------------------------------


@P.clip(HARMONY, 8, moods="heat ridge front", energy=(3, 4))
def furnace(r):
    """The riff as a wall, and above it a guitar whose fuzz folds over into the octave."""
    p = {"d": "d2+a2+d3", "f": "f2+c3+f3", "e": "eb2+bb2+eb3", "g": "g2+d3+g3", "a": "ab2+eb3+ab3", "c": "c3+g3"}
    a = f"0:{p['d']}*1.4!92 1.5:{p['d']}*.4!70 2:{p['f']}*.9!86 3:{p['d']}*.4!74 3.5:{p['e']}*.45!80 |"
    b = f"0:{p['d']}*1.9!92 2.5:d2*.4!66 3:{p['c']}*.45!78 3.5:{p['d']}*.45!76 |"
    c = f"0:{p['d']}*1.4!92 1.5:{p['d']}*.4!70 2:{p['g']}*.9!88 3:{p['a']}*.7<-1!88 3.75:{p['g']}*.25!66 |"
    d = f"0:{p['f']}*.9!86 1:{p['e']}*.9!84 2:{p['d']}*1.8!92 |"
    text = a + b + c + d + a + b + c + d.rstrip("|")
    y = stack(r.strings(bari(), "|".join(" ".join(w for w in bar.split()) for bar in text.replace("+a2+d3", "").replace("+c3+f3", "").replace("+bb2+eb3", "").replace("+d3+g3", "").replace("+eb3+ab3", "").replace("c3+g3", "c2").split("|")), "low"), "furnace low", 0.0, 36, 0.35, 0.12) * 0.8
    for side, who in ((-1, black), (1, green)):
        y = y + stack(r.strings(who(), text, f"side{side}", spread=0.012), f"furnace{side}", side * 0.85, 38, 0.5, 0.18)
    lead = r.strings(green(), " | | | | 0:d4*1.4<-2!80 1.5:f4*1!76 2.5:d4*1.4~14!74 | 0:c4*.9!72 1:d4*2.9>1~16!80 | 0:g4*1.4<-2!82 1.5:ab4*1<-1!82 2.5:g4*.9!74 3.5:f4*.5!70 | 0:eb4*.9!76 1:d4*3~20!82", "lead")
    z = stack(lead, "lead", 0.0, 36, 0.6, 0.0, octave=0.8, clean_low=0)
    return tame(y + (z + echo(z, BEAT * 0.75, 0.45, 2400) * 0.5) * 0.55, 11)


@P.clip(HARMONY, 8, moods="neon", energy=(3, 4))
def afterburn(r):
    """Night at full speed: one string struck in eighths until it howls, and the echo runs along."""
    keys = ["d3"] * 6 + ["eb3", "d3"] + ["d3"] * 6 + ["f3", "g3"] + ["d3"] * 6 + ["ab3", "g3"] + ["f3", "f3", "f3", "eb3", "eb3", "eb3", "d3", "c3"]
    text = "|".join(" ".join(f"{i / 2}:{keys[(b * 8 + i) % 32]}+{'a3' if keys[(b * 8 + i) % 32] == 'd3' else 'd4'}*.47!{(88, 60, 72, 62)[i % 4]}" for i in range(8)) for b in range(8))
    y = 0
    for side, who in ((-1, black), (1, green)):
        y = y + stack(r.strings(who(), text, f"side{side}", TIGHT, spread=0.006), f"afterburn{side}", side * 0.85, 36, 0.5, 0.16)
    x = r.strings(green(), "0:a4*7<-5~16!76 | | 0:c5*3.5<-3~16!78 | 0:ab4*3.5<1~14!76 | 0:g4*7<1~16!76 | | 0:d5*3.5<-5~18!82 | 0:a4*3.5<3~16!76", "howl", LAZY)
    z = phaser(stack(x, "howl", 0.0, 40, 0.6, 0.0, octave=0.5, clean_low=0), 6)
    return tame(y + (z + echo(z, BEAT * 0.75, 0.6, 2400) * 0.7) * 0.6, 11)


@P.clip(HARMONY, 8, moods="heat ridge neon", energy=(3, 4))
def mirador(r):
    """Quick strokes on one string, as the surf bands did it, but the sea dried up long ago."""
    def quick(*notes_):
        words, at = [], 0
        for k, n in notes_:
            for i in range(n):
                words.append(f"{at / 4}:{k}*.25!{84 if i == 0 else 62 + 8 * (at % 2 == 0)}")
                at += 1
        return " ".join(words) + " |"
    line = quick(("d3", 6), ("eb3", 2), ("f3", 4), ("eb3", 2), ("d3", 2)) + quick(("d3", 4), ("c3", 4), ("d3", 8))
    line += quick(("d3", 6), ("f3", 2), ("ab3", 4), ("g3", 2), ("f3", 2)) + quick(("eb3", 6), ("f3", 2), ("d3", 8))
    line += quick(("a3", 6), ("bb3", 2), ("c4", 4), ("bb3", 2), ("a3", 2)) + quick(("ab3", 4), ("g3", 4), ("f3", 4), ("eb3", 4))
    line += quick(("d3", 6), ("f3", 2), ("ab3", 4), ("g3", 2), ("f3", 2)) + quick(("eb3", 4), ("c3", 4), ("d3", 8)).rstrip("|")
    y = 0
    for side, who in ((-1, black), (1, green)):
        z = stack(r.strings(who(), line, f"side{side}"), f"mirador{side}", side * 0.7, 28, 0.55, 0.14)
        y = y + z + spring(z, f"mirador{side}") * 0.35
    chug = "|".join(" ".join(f"{i / 2}:d2*{'.4' if i % 4 else '.9'}{'.' if i % 4 else ''}!{88 if i % 4 == 0 else 62}" for i in range(8) if i % 4 != 1) for _ in range(8))
    return tame(y + stack(r.strings(bari(), chug, "chug"), "mirador low", 0.0, 34, 0.35, 0.12) * 0.75, 11)


# --- Below -------------------------------------------------------------------------------------------------------------


@P.clip(LOW, 8, moods="heat ridge", energy=(1, 2))
def diesel(r):
    a = "0:d1*.9!84 1:d1*.4!56 1.5:d1*.4!66 2:f1*.7!78 2.75:g1*.45!62 3.25:f1*.6!66 |"
    b = "0:d1*1.9!84 2.5:c2*.4!60 3:eb1*.45!74 3.5:d1*.45!64 |"
    c = "0:d1*.9!84 1:d1*.4!56 1.5:d1*.4!66 2:a1*.7!78 2.75:c2*.45!66 3.25:ab1*.6!70 |"
    d = "0:g1*.7!78 .75:f1*.45!62 1.25:d1*2.2!84 3.5:a1*.4!50 |"
    return fuzz_bass(r.strings(low(), (a + b + c + d) * 2), "diesel", 30, 0.55)


@P.clip(LOW, 8, moods="heat ridge front", energy=(3, 4))
def piston(r):
    def bar(last, mid="d1"):
        s = (90, 62, 76, 64, 86, 62, 78, 72)
        return " ".join(f"{i / 2}:{last if i == 7 else mid if i > 3 else 'd1'}*.46!{s[i]}" for i in range(8)) + " |"
    return fuzz_bass(r.strings(low(), (bar("eb1", "f1") + bar("c2") + bar("ab1", "g1") + bar("a1")) * 2), "piston", 26, 0.55, 0.4)


@P.clip(LOW, 8, moods="neon front", energy=(1, 4))
def machine(r):
    """Sixteenths that are nearly one tone; the string stays whole, only its dirt is opened and closed by a filter."""
    bars = []
    for b in range(8):
        words = []
        for i in range(16):
            k = "d1" if b % 4 != 3 or i < 10 else ("f1" if i < 13 else "eb1")
            if i % 4 == 0 or i in (3, 6, 7, 10, 14, 15):
                words.append(f"{i / 4}:{k}*.24!{(86, 50, 66, 58)[i % 4]}")
        bars.append(" ".join(words))
    x = r.strings(low(), "|".join(bars), "", TIGHT)
    whole = fuzz_bass(x, "machine", 24, 0.15, 0.4)
    torn = eq(fuzz_bass(x, "machine torn", 30, 1.2, 0.5), ("high", 260))
    return tame(whole + sweep(torn, 450, 2600, 4 * r.piece.bar, peak=0.6) * 0.5, 9)


@P.clip(LOW, 8, moods="front heat neon", energy=(1, 3))
def tar(r):
    x = "0:d1*2.4!88 2.5:a1*.4!56 3:d2*.45!62 3.5:d1*.4!60 | 0:eb1*1.9!84 2:d1*.9!78 3:d1*.4!56 3.5:c2*.4!58 | 0:d1*2.4!88 2.5:f1*.45!64 3:g1*.45!64 3.5:f1*.45!60 | 0:ab1*1.9!84 2:g1*.9!78 3:a1*.4!62 3.5:c2*.45!62 |"
    return fuzz_bass(r.strings(low(), x + x.rstrip("|")), "tar", 24, 0.5, 0.35)


# --- Behind ------------------------------------------------------------------------------------------------------------


def beat(kit_, r, bars, feel=None, **rig):
    names = sorted({k for b in bars for k in b})
    lines = {k: "".join(b.get(k, "." * 16).replace(" ", "") for b in bars) for k in names}
    return heavy(r.drums(kit_, grid(lines, 1, snare=0.012, rim=0.012, hat=-0.002), feel or P.feel), **rig)


@P.clip(DRUMS, 8, moods="heat ridge", energy=(1, 1))
def bones(r):
    """Low drums and a foot. No cymbal yet."""
    a = {"kick": "9.....5. ........", "tom4": "......6. 8..5....", "tom3": "........ ......6.", "foot": "....5... ....5...", "side": "........ ....4..3"}
    b = {"kick": "9.....5. ..6.....", "tom4": "......6. 8.......", "tom3": "...4.... ....6.75", "foot": "....5... ....5...", "side": "........ ........"}
    return beat(mallets(), r, [a, a, a, b] * 2, name="canyon wall", dirt=0.35, space=0.4, seconds=1.6, dark=2)


@P.clip(DRUMS, 8, moods="heat ridge front", energy=(2, 3))
def gravel(r):
    a = {"kick": "9..5..8. .59.....", "snare": "....9..2 .1..9..3", "loose": "7.4.6.4. 7.4.6.4.", "tom4": "........ ........"}
    b = {"kick": "9..5..8. ..9..6..", "snare": "..1.9..1 .3..9.2.", "loose": "7.4.6.4. 7.4.6.45", "tom4": "........ ........"}
    d = {"kick": "9..5..8. ........", "snare": "....9... 7..7..88", "loose": "7...6... ........", "tom4": "........ .8..8...", "tom2": "........ ..7..7.."}
    first = dict(a, crash="7" + "." * 15)
    return beat(kit(), r, [first, b, a, b, a, b, a, d], name="shed", dirt=0.4, space=0.26, seconds=0.8)


@P.clip(DRUMS, 8, moods="heat ridge front", energy=(4, 4))
def stampede(r):
    a = {"kick": "9..5..7. .59...6.", "rim": "....9... ....9...", "snare": ".......2 .2.....2", "crash": "7....... ........", "open": "....7... 7...7...", "ride": "..5...5. ..5...5."}
    b = {"kick": "9..5..7. .59.....", "rim": "....9... ....9...", "snare": "..1....2 .3....12", "open": "7...7... 7...7...", "ride": "..5...5. ..5...5."}
    d = {"kick": "9.6.9... 8...8...", "rim": "....9... 6.777889", "open": "7...7... ........", "tom4": "........ 7...8.8.", "tom3": "........ ..7...8."}
    return beat(kit(), r, [a, b, b, b, a, b, b, d], name="shed", dirt=0.45, space=0.3, seconds=0.9, push=4)


@P.clip(DRUMS, 8, moods="neon front", energy=(1, 3))
def motor(r):
    """Night: always the same, a little broken, somebody shakes a chain."""
    a = {"kick": "9...7... 9...7.5.", "rim": "....8... ....8...", "hat": "5.7.5.75 5.7.5.7."}
    b = {"kick": "9...7... 9..67...", "rim": "....8... ....8..4", "hat": "5.7.5.75 5.755.7."}
    return beat(kit(), r, [a, a, a, b] * 2, TIGHT, name="underpass", dirt=0.6, space=0.28, seconds=0.7, dark=1, push=5)


@P.clip(DRUMS, 8, moods="neon front", energy=(3, 4))
def overtake(r):
    a = {"kick": "9..69... 9..69.6.", "rim": "....9... ....9...", "hat": "76767676 76767676", "open": "..7...7. ..7...7."}
    d = {"kick": "9..69... 9...9...", "rim": "....9... 55667889", "hat": "76767676 ........", "open": "..7...7. ........"}
    first = dict(a, crash="8" + "." * 15)
    return beat(kit(), r, [first, a, a, a, first, a, a, d], TIGHT, name="underpass", dirt=0.6, space=0.28, seconds=0.8, dark=1, push=5)


@P.clip(DRUMS, 8, moods="front", energy=(1, 2))
def thunderhead(r):
    """Large drums in a valley; the beat is there, but the weather is nearer than the band."""
    a = {"kick": "9....... ..7.....", "tom4": "9.....6. ........", "rim": "........ 9.......", "tom3": "...5.... ......6.", "loose": "6...5... 6...5...", "snare": ".......2 ...2....", "crash": "................"}
    b = {"kick": "9....... ..7..6..", "tom4": "8....... ......7.", "rim": "........ 9.......", "tom3": "...5..6. ........", "loose": "6...5... 6...5.4.", "snare": "..1..... ...2...2", "crash": "................"}
    return beat(kit(), r, [dict(a, crash="7" + "." * 15), b, a, b, a, b, a, b], name="valley", dirt=0.35, space=0.6, seconds=2.2, far=0.6)


@P.clip(DRUMS, 8, moods="neon front", energy=(1, 1))
def chain(r):
    """Night, not yet a beat: something shakes, something knocks."""
    a = {"kick": "8....... ........", "sweep": "3.5.6.5. 3.5.6.53", "side": "........ ....6...", "tom4": "........ ..5....."}
    b = {"kick": "8....... ..5.....", "sweep": "3.5.6.5. 3.556.5.", "side": "........ ....6..4", "tom4": "........ ........"}
    return beat(kit(), r, [a, b] * 4, TIGHT, name="underpass", dirt=0.8, space=0.5, seconds=1.4, dark=2)


@P.clip(DRUMS, 8, moods="heat front", energy=(1, 3))
def halfmoon(r):
    """Half time; every stroke is allowed to fall over."""
    a = {"kick": "9.....6. ........", "rim": "........ 9.......", "snare": "..1..2.. ...1..2.", "loose": "7.4.6.4. 7.4.6.4.", "tom4": "........ ......5."}
    b = {"kick": "9.....6. ..7.....", "rim": "........ 9.......", "snare": ".......2 ..1...31", "loose": "7.4.6.4. 7.4.6.5.", "tom4": "........ ........"}
    d = {"kick": "9.....6. ........", "rim": "........ 9.......", "loose": "7...6... ........", "tom4": "........ ....8.8.", "tom2": "........ ..7.....", "tom3": "........ ...7.7.."}
    return beat(kit(), r, [dict(a, crash="7" + "." * 15), b, a, b, a, b, a, d], name="shed", dirt=0.4, space=0.35, seconds=1.2)


import desert_more  # noqa: E402, F401  The second half; it needs everything above
