"""Four directions for race music that starts calm (live.py). In each, every layer follows the same roots, a bar each.

    overheat    145, d      the known one: a pulse behind closed doors at first, the hard strokes only when somebody is near
    longshadow  108, c      Low Sun on wheels: a riff that rolls, fuzz bass, ride cymbal; hectic means twice as many strokes, not another song
    convoy      126, e      at night, straight ahead: a pulsing bass, damped strings into a tape echo, a drummer who never fills; then it catches fire
    thunder     118, d      low drums and one lonely baritone string; the band is only there when it burns"""
from desert import beat, mallets
from lowsun import cab, figure, hollow, kit, one_riff
from play import Feel
from race import TIGHT, bari, four, ghost, green, hits, lead_in, pump, riff, scream, sixteenths, under, tuned
from rigs import far_away, fuzz_bass
from score import BASS, DRUMS, HARMONY, PAD, Piece
from tone import echo, eq, level, stereo, sweep, tame, tremolo, wow

BACK = ("highshelf", 3500, 0.7, 5.0)
OVER = Piece("overheat live", 145, TIGHT)
LONG = Piece("longshadow", 108, Feel(late=0.010, drift=0.006, scatter=0.004, swing=0.12, uneven=0.10))
NIGHT = Piece("convoy", 126, Feel(late=0.003, drift=0.002, scatter=0.002, swing=0.0, uneven=0.08))
THUNDER = Piece("thunder", 118, Feel(late=0.008, drift=0.005, scatter=0.004, swing=0.08, uneven=0.12))
ALL = {"overheat": OVER, "longshadow": LONG, "convoy": NIGHT, "thunder": THUNDER}
for p in ALL.values():
    p.apart = True


def soft_kit(r, bars, name="garage", dirt=0.25, space=0.3, seconds=1.0, push=3):
    return eq(beat(kit(), r, bars, r.piece.feel, name=name, dirt=dirt, space=space, seconds=seconds, dark=2, push=push), BACK)


def dim(r, text, name, gain=26, top=2200):
    """A riff behind a closed door: dark, close, hardly any fuzz."""
    x = r.strings(bari(), text, name, spread=0.005)
    y = cab(x, name, gain, 0.2, top)
    return tame(stereo(y) + echo(stereo(y), 45 / r.piece.bpm, 0.35, 1400) * 0.25, 11)


def bed(r, low, fifth, name, line=None):
    """A string that is kept alive by its amplifier, and somebody far out on the plain."""
    a = r.strings(bari(), f"0:{low}*16@16!66 | | | | 0:{low}*16@16!66 | | |", "a")
    b = r.strings(bari(), f"| | 0:{fifth}*16@30!50 | | | | 0:{fifth}*8@30!48 |", "b")
    y = stereo(level(sweep(cab(a, name, 34), 140, 800, 4 * r.piece.bar, peak=0.8), -28) + level(sweep(cab(b, name + " b", 34), 160, 700, 8 * r.piece.bar / 3, peak=0.8), -34))
    y = y + far_away(y, "hangar", 4.0, 0.7, 0.0, 900)
    if line:
        y = y + level(ghost(r, line, name + " far", 2000), -33)
    return y


def fallen(r, low, name):
    """Overturned: a blow, a string that slides off the neck, and dust."""
    x = r.strings(bari(), f"0:{low}*7>-5!95", "fall")
    b = beat(mallets(), r, [{"kick": "9..5..3. ........", "tom4": "9..6..4. 3.......", "crash": "7....... ........"}, {}], r.piece.feel, name="canyon wall", dirt=0.4, space=0.6, seconds=2.4, dark=3)
    y = stereo(cab(x, name, 36, 0.3, 2600))
    return level(b, -20) + level(y, -22) + level(far_away(y, "canyon", 4.0, 1.0, 0.0, 1500), -24)


def struck(r, chord, name):
    """One chord with everything: overtaken."""
    g = riff(r, f"0:{chord}*3.6!96", name, 42, thick=0.5)
    return level(g, -20) + level(hits(r, [{"kick": "9.......", "crash": "9.......", "rim": "9......."}]), -20)


def rolled(r):
    """One bar of drums: something is about to happen."""
    return hits(r, [{"kick": "9...9... 9.9.9.9.", "snare": "3.4.5.55 66778899", "tom3": "6...6... 7...8...", "tom4": "....6... ..7...9."}])


def parts(P, low, fifth, chord, line):
    P.clip(PAD, 8)(named("air", lambda r: bed(r, low, fifth, P.name, line)))
    P.clip(PAD, 1)(named("fall", lambda r: fallen(r, low, "fall")))
    P.clip(HARMONY, 1)(named("hit", lambda r: struck(r, chord, "hit")))
    P.clip(DRUMS, 1)(named("roll", rolled))


def named(name, f):
    f.__name__ = name
    return f


def drums(P, heat, *bars, soft=True, **more):
    first, second, end = bars
    pattern = [lead_in(first, "7") if heat > 1 else first, second, first, second, first, second, first, end]
    P.clip(DRUMS, 8)(named(f"drums{heat}", lambda r: soft_kit(r, pattern, **more) if soft else hits(r, pattern)))


def low_end(P, heat, make):
    P.clip(BASS, 8)(named(f"bass{heat}", make))


def guitar(P, heat, make, again="", **about):
    P.clip(HARMONY, 8, **about)(named(f"guitar{heat}{again}", make))


# --- Overheat: d d d f | d d ab g ---------------------------------------------------------------------------------------

parts(OVER, "d1", "a1", "d2+a2+d3", "0:d4*7@8<-2~10!60 | | | 0:c4*3@8!56 | 0:d4*7@8<-5~10!60 | | 0:eb4*3@8!56 | 0:d4*3@8!56")
HEART = {"kick": "8..5.... ........", "tom4": "........ 5.......", "foot": "....4... ....4..."}
drums(OVER, 0, HEART, dict(HEART, tom4="........ 5....4.."), dict(HEART, tom3="........ ....4.5."), space=0.5, seconds=1.8)
WALK = {"kick": "8..5.... ..6.....", "side": "........ 7.......", "hat": "5.3.4.3. 5.3.4.3.", "tom4": ".......3 ......4."}
drums(OVER, 1, WALK, dict(WALK, kick="8..5.... ..6..5..", snare="........ ......2."), dict(WALK, tom3="........ ...5.5..", tom4="........ .....66."))
RUN = {"kick": "9..7.... ..9..7..", "rim": "....9... ....9...", "snare": ".......4 .4.....3", "hat": "7.5.7.5. 7.5.7.5."}
drums(OVER, 2, RUN, dict(RUN, kick="9..7..6. ..9..7.."), {"kick": "9..7.... 9...9...", "rim": "....9... 9..9..99", "hat": "7.5.7.5. ........", "tom3": "........ .56.56.."}, soft=False)
BURN = {"kick": "9..5..7. 9.557.55", "rim": "....9... ....9..4", "open": "8.6.8.6. 8.6.8.6."}
drums(OVER, 3, BURN, dict(BURN, kick="9..5..7. 9..5..7."), {"kick": "9.668.66 99999999", "rim": "....9... 6.7.8.99", "open": "8...7... ........", "tom3": "........ 7.7.7.7."}, soft=False)

O1 = figure("d1 _ _ _ _ _ - - d1 _ _ - f1 _ _ -", "d1 _ _ _ _ _ - - d1 _ _ - eb1 _ _ -", "d1 _ _ _ _ _ - - d1 _ _ - f1 _ _ -", "f1 _ _ _ _ _ - - eb1 _ _ _ - - d1 _",
            "d1 _ _ _ _ _ - - d1 _ _ - f1 _ _ -", "d1 _ _ _ _ _ - - a1 _ _ - c2 _ _ -", "ab1 _ _ _ _ _ - - ab1 _ _ _ - - g1 _", "g1 _ _ _ f1 _ _ _ eb1 _ _ _ - - d1 _")
O2 = sixteenths("d1 x x d1 x x f1 _ d1 _ x x ab1 _ g1 _", "d1 x x d1 x x eb1 _ d1 _ x x c2 _ ab1 _", "d1 x x d1 x x f1 _ d1 _ x x ab1 _ g1 _", "f1 _ x x f1 x x x eb1 _ x x eb1 _ d1 _",
                "d1 x x d1 x x f1 _ d1 _ x x ab1 _ g1 _", "d1 x x d1 x x eb1 _ d1 _ x x c2 _ d2 _", "ab1 x x ab1 x x c2 _ ab1 _ x x g1 _ f1 _", "g1 _ x x g1 x x x f1 _ x x eb1 _ d1 _")
low_end(OVER, 1, lambda r: fuzz_bass(r.strings(four(), O1, "b1"), "b1", 22, 0.25, 0.2))
low_end(OVER, 2, lambda r: under(r, O2, 0.7, 0.9))
low_end(OVER, 3, lambda r: under(r, pump("d1:8 f1:4 eb1:4", "d1:6 g1:6 f1:4", "d1:8 ab1:4 g1:4", "f1:8 eb1:4 d1:2 eb1:2", "d1:8 f1:4 eb1:4", "d1:6 g1:6 f1:4", "ab1:12 c2:4", "g1:8 f1:4 eb1:2 d1:2"), 1.0, 0.8))
guitar(OVER, 1, lambda r: dim(r, figure("d2 x x x x x d2 x - - x x x x f2 _", "d2 x x x x x d2 x - - - - - - - -", "d2 x x x x x d2 x - - x x x x ab2 _", "f2 _ x x x x eb2 _ - - - - - - - -",
                                        "d2 x x x x x d2 x - - x x x x f2 _", "d2 x x x x x d2 x - - - - - - - -", "ab2 x x x x x ab2 x - - x x x x g2 _", "g2 _ x x x x f2 _ - - eb2 _ - - - -"), "door", 26, 2600))
OG2 = sixteenths("D2 _ - d2 - - f2 _ d2 _ - - ab2 _ g2 _", "D2 _ - d2 - - eb2 _ d2 _ - - - - - -", "D2 _ - d2 - - f2 _ d2 _ - - ab2 _ g2 _", "F2 _ _ - - - Eb2 _ _ _ - - - - d2 _",
                 "D2 _ - d2 - - f2 _ d2 _ - - ab2 _ g2 _", "D2 _ - d2 - - - - g2 _ f2 _ d2 _ - -", "Ab2 _ _ _ - - ab2 _ - - f2 _ ab2 _ - -", "G2 _ _ - - - F2 _ _ _ - - eb2 _ - -")
OG2B = sixteenths("d2 x d2 - x x g2 _ f2 _ - - - - x x", "d2 x d2 - x x - - - - - - eb2 _ d2 _", "d2 x d2 - x x g2 _ f2 _ - - - - x x", "F2 _ _ _ _ _ - - Eb2 _ _ - - - - -",
                  "d2 x d2 - x x g2 _ f2 _ - - - - x x", "d2 x d2 - x x - - - - - - eb2 _ d2 _", "Ab2 _ _ _ _ _ - - ab2 x x ab2 - - - -", "G2 _ _ _ _ _ - - f2 _ eb2 _ - - - -")
guitar(OVER, 2, lambda r: riff(r, OG2, "o2", 36, tone=0.6, thick=0.7))
guitar(OVER, 2, lambda r: riff(r, OG2B, "o2b", 36, tone=0.6, thick=0.7), "b")
guitar(OVER, 3, lambda r: riff(r, sixteenths("D2 _ - D2 _ - D2 _ F2 _ _ - Eb2 _ _ -", "D2 _ - D2 _ - G2 _ _ _ - - F2 _ _ -", "D2 _ - D2 _ - D2 _ Ab2 _ _ - G2 _ _ -", "F2 _ - F2 _ - Eb2 _ _ _ - - D2 _ - -",
                                             "D2 _ - D2 _ - D2 _ F2 _ _ - Eb2 _ _ -", "D2 _ - D2 _ - G2 _ _ _ - - F2 _ _ -", "Ab2 _ - Ab2 _ - Ab2 _ C3 _ _ - Ab2 _ _ -", "G2 _ - G2 _ - F2 _ _ _ - - Eb2 _ - -"), "o3", 42, thick=0.4))
OVER.clip(HARMONY, 8)(named("lead", lambda r: scream(r, "0:d4*3.5<-5~18!88 | 0:f4*1.9<-1~16!84 2:d4*1.9~16!82 | 0:ab4*3.5<-3~18!88 | 0:f4*3.4~16!84 | 0:d4*3.5<-7~20!88 | 0:c5*1.4!86 1.5:a4*2.2~18!86 | 0:c5*3.5<-1~22!90 | 0:bb4*1.4!86 1.5:g4*2.2>-2~18!84")))


# --- Long Shadow: c c c f | c c eb g ------------------------------------------------------------------------------------

parts(LONG, "c1", "g1", "c2+g2+c3", "0:c4*6@10<-2~12!60 | | 2:eb4*4@10!54 | | 0:g4*6@10<-1~12!58 | | 0:g4*3@8!54 | 0:f4*3@8>-2~10!54")
BRUSH = {"kick": "8....... ..6.....", "foot": "....6... ....6...", "ride": "6.3.5.3. 6.3.5.3.", "side": "........ ....4..."}
drums(LONG, 0, BRUSH, dict(BRUSH, kick="8....... ..6..5.."), dict(BRUSH, tom4="........ ....4.5."))
ROLL = {"kick": "9.....7. ..95....", "rim": "....8... ....8...", "snare": ".......3 .4.....2", "ride": "7.4.7.4. 7.4.7.4."}
drums(LONG, 1, ROLL, dict(ROLL, kick="9..5..7. ..9..5..", snare="..2....3 .4.2...3"), {"kick": "9.....7. ........", "rim": "....8... ........", "ride": "7.4.7... ........", "tom2": "........ .56..6..", "tom3": "........ ...7..7.", "tom4": "........ ....8..8"}, dirt=0.3, push=4)
ROCK = {"kick": "9..5..7. ..95..7.", "rim": "....9... ....9...", "snare": "..3....4 .4.3...4", "open": "7...7... 7...7...", "ride": "..5...5. ..5...5."}
drums(LONG, 2, ROCK, dict(ROCK, kick="9..5..7. .59..77."), {"kick": "9..5..7. 9..9....", "rim": "....9... ........", "snare": "........ 6.67....", "open": "7...7... ........", "tom3": "........ ....77..", "tom4": "........ ......88"}, soft=False)
TWICE = {"kick": "9.7.9.7. 9.779.7.", "rim": "..9...9. ..9...9.", "open": "8...7... 8...7...", "ride": "..6...6. ..6...6."}
drums(LONG, 3, TWICE, dict(TWICE, kick="9.7.9.7. 9.7.9.79"), {"kick": "9.7.9.7. 9.9.9.99", "rim": "..9...9. ........", "snare": "........ 66778899", "open": "8...7... ........", "tom4": "........ 7...8.8."}, soft=False)

L1 = "0:c1*1.4!88 1.5:c1*.4!60 2:c1*.9!78 3:g1*.45!66 3.5:bb1*.45!70 | 0:c2*.9!84 1:bb1*.45!66 1.5:g1*.9!76 2.75:c1*1.1!80 | 0:c1*1.4!88 1.5:c1*.4!60 2:c1*.7!78 2.75:eb1*.45!70 3.25:e1*.7!66 | 0:f1*1.4!86 1.5:f1*.4!60 2:eb1*.9!74 3:c1*.9!72 | " \
     "0:c1*1.4!88 1.5:c1*.4!60 2:c1*.9!78 3:g1*.45!66 3.5:bb1*.45!70 | 0:c2*.7!84 .75:eb2*.45<-1!74 1.25:c2*.7!76 2:g1*.9!72 3:a1*.9!70 | 0:eb1*1.4!86 1.5:eb1*.4!60 2:g1*.9!78 3:eb1*.9!70 | 0:f1*1.4!84 1.5:f1*.45!66 2:g1*.9!76 3:bb1*.45!68 3.5:g1*.45!66"
L2 = sixteenths("c1 _ x c1 _ x eb1 _ c1 _ x c1 f1 _ eb1 _", "c1 _ x c1 _ x g1 _ x x bb1 _ g1 _ f1 _", "c1 _ x c1 _ x eb1 _ c1 _ x c1 f1 _ eb1 _", "f1 _ x f1 _ x ab1 _ f1 _ x x eb1 _ _ _",
                "c1 _ x c1 _ x eb1 _ c1 _ x c1 f1 _ eb1 _", "c1 _ x c1 _ x g1 _ x x bb1 _ g1 _ f1 _", "eb1 _ x eb1 _ x g1 _ eb1 _ x x g1 _ _ _", "f1 _ x f1 _ x g1 _ x x g1 _ bb1 _ g1 _", w0="c1")
low_end(LONG, 1, lambda r: fuzz_bass(r.strings(four(), L1, "b1"), "b1", 24, 0.32, 0.2))
low_end(LONG, 2, lambda r: fuzz_bass(r.strings(four(), L2, "b2"), "b2", 28, 0.5, 0.4))
low_end(LONG, 3, lambda r: under(r, pump("c1:12 eb1:4", "c1:10 g1:4 f1:2", "c1:12 eb1:4", "f1:12 eb1:4", "c1:12 eb1:4", "c1:10 bb1:4 c2:2", "eb1:12 g1:4", "f1:8 g1:4 bb1:4"), 0.6, 1.2))
guitar(LONG, 0, lambda r: level(far_away(wow(stereo(cab(r.strings(hollow(), "2:g3*6@10~10!56 | | 1:bb3*3@8<-2~12!56 | 2:ab3*5@10!50 | | 1:g3*5@10~12!54 | 0:bb3*3.5@8!52 | 1:c4*3@8<-2~10!52", "g0"), "g0", 36, 0.25, 2600)), 2.2), "basin", 3.5, 1.0, 0.3, 1900, 0.6, 0.8), -26))
LA, LB, LC, LD = "C2 _ _ x C2 _ Eb2 _ _ _ x x F2 _ Eb2 _", "G2 _ _ _ F2 _ _ _ x x Eb2 _ - - - -", "F2 _ _ x F2 _ Ab2 _ _ _ x x F2 _ Eb2 _", "Eb2 _ _ x Eb2 _ _ _ G2 _ _ _ - - x x"
LE = "G2 _ _ _ Bb2 _ _ _ F2 _ _ _ - - x x"
guitar(LONG, 1, lambda r: one_riff(r, figure(LA, LB, LA, LC, LA, LB, LD, LE), "roll on", 26))
guitar(LONG, 1, lambda r: one_riff(r, figure("C2 _ _ _ _ _ _ _ - - - - eb2 _ f2 _", "g2 _ f2 _ eb2 _ _ _ - - - - - - - -", "C2 _ _ _ _ _ _ _ - - - - eb2 _ g2 _", "F2 _ _ _ _ _ _ _ - - eb2 _ - - - -",
                                             "C2 _ _ _ _ _ _ _ - - - - eb2 _ f2 _", "g2 _ bb2 _ c3 _ _ _ - - - - - - - -", "Eb2 _ _ _ _ _ _ _ - - g2 _ - - - -", "F2 _ _ _ _ _ G2 _ _ _ _ _ - - x x"), "roll on b", 26), "b")
L_2 = figure("C2 _ - c2 eb2 _ - - f2 _ _ eb2 _ c2 - -", "C2 _ - c2 eb2 _ - - bb2 _ _ g2 _ f2 _ -", "C2 _ - c2 eb2 _ - - f2 _ _ eb2 _ c2 - -", "F2 _ _ - F2 _ _ - Ab2 _ _ _ F2 _ - -",
             "C2 _ - c2 eb2 _ - - f2 _ _ eb2 _ c2 - -", "C2 _ - c2 eb2 _ - - bb2 _ _ c3 _ _ _ -", "Eb2 _ _ - Eb2 _ _ - G2 _ _ _ Eb2 _ - -", "F2 _ _ - F2 _ _ - G2 _ _ _ Bb2 _ - -")
SIDES = tuple(tuned(w, "c2", "g2", "c3", "f3", "a3", "d4") for w in ("wall", "green"))
DEEP = tuned("bari", "c1", "g1", "c2", "f2", "a2", "d3")
guitar(LONG, 2, lambda r: riff(r, L_2, "shoulder", 34, tone=0.5, thick=0.9, sides=SIDES, middle=DEEP))
L_3 = figure("C2 _ C2 _ - - C2 _ C2 _ - - Eb2 _ F2 _", "C2 _ C2 _ - - C2 _ G2 _ _ _ F2 _ - -", "C2 _ C2 _ - - C2 _ C2 _ - - Eb2 _ F2 _", "F2 _ F2 _ - - F2 _ Ab2 _ _ _ F2 _ - -",
             "C2 _ C2 _ - - C2 _ C2 _ - - Eb2 _ F2 _", "C2 _ C2 _ - - C2 _ Bb2 _ _ _ C3 _ - -", "Eb2 _ Eb2 _ - - Eb2 _ Eb2 _ - - G2 _ _ _", "F2 _ F2 _ - - G2 _ _ _ Bb2 _ _ _ - -")
guitar(LONG, 3, lambda r: riff(r, L_3, "uphill", 40, thick=0.7, sides=SIDES, middle=DEEP))
LONG.clip(HARMONY, 8)(named("lead", lambda r: scream(r, "0:g4*3.5<-4~18!86 | 0:bb4*1.4!84 1.5:g4*2.2~16!84 | 0:c5*3.5<-2~20!88 | 0:ab4*1.9~16!84 2:f4*1.7>-2~14!80 | 0:g4*3.5<-7~20!88 | 0:eb5*1.4<-1!88 1.5:c5*2.2~20!88 | 0:bb4*3.5<-3~22!90 | 0:c5*1.4!86 1.5:g4*2.2~18!84")))


# --- Night Convoy: e e e g | e e c d ------------------------------------------------------------------------------------

parts(NIGHT, "e1", "b1", "e2+b2+e3", "0:b3*7@14!56 | | | 0:d4*3.5@10!52 | 0:e4*7@14<-1~8!56 | | 0:g4*3.5@10!52 | 0:a4*3.5@10>-1!52")
TICK = {"kick": "7....... ........", "foot": "....4... ....4..."}
drums(NIGHT, 0, TICK, dict(TICK, side="........ ....3..."), dict(TICK, tom4="........ ..4..5.."), space=0.4, seconds=1.4)
MOTOR = {"kick": "8...7... 8...7.5.", "side": "....7... ....7...", "hat": "6.4.6.43 6.4.6.4.", "snare": "........ .......2"}
drums(NIGHT, 1, MOTOR, dict(MOTOR, kick="8...7... 8...7..."), dict(MOTOR, tom3="........ ....5..5", tom4="........ ......6."), dirt=0.2, push=3)
FASTER = {"kick": "9...8.5. 9...8.5.", "rim": "....8... ....8...", "hat": "7.5.7.54 7.5.7.5.", "snare": ".......3 .3.....3", "open": "........ ......6."}
drums(NIGHT, 2, FASTER, dict(FASTER, kick="9...8.5. 9.5.8.5."), {"kick": "9...8.5. 9...9...", "rim": "....8... ....8.89", "hat": "7.5.7.54 7.......", "tom3": "........ ..6..6..", "tom4": "........ ...6...."}, soft=False)
FLARE = {"kick": "9.5.9.5. 9.5.9.57", "rim": "....9... ....9..5", "open": "8.7.8.7. 8.7.8.7."}
drums(NIGHT, 3, FLARE, dict(FLARE, kick="9.5.9.57 9.579.5."), {"kick": "9.5.9.5. 9.9.9999", "rim": "....9... 6.7.8899", "open": "8.7.8.7. ........", "tom3": "........ .7.7...."}, soft=False)
ROOTS = ("e1", "e1", "e1", "g1", "e1", "e1", "c1", "d1")


def eighths(up=()):
    return "|".join(" ".join(f"{i / 2:g}:{k if i not in up else k[:-1] + str(int(k[-1]) + 1)}*.42!{(84, 56, 70, 58, 80, 56, 72, 62)[i]}" for i in range(8)) for k in ROOTS)


low_end(NIGHT, 1, lambda r: sweep(under(r, eighths(), 0.3), 260, 700, 8 * r.piece.bar, peak=0.6))
low_end(NIGHT, 2, lambda r: under(r, eighths((5,)), 0.7, 0.7))
low_end(NIGHT, 3, lambda r: under(r, "|".join(pump(f"{k}:6 {k[:-1] + str(int(k[-1]) + 1)}:2 {k}:6 {k[:-1] + str(int(k[-1]) + 1)}:2") for k in ROOTS), 1.0, 0.8))
TOPS = (("e3", "b3", "g3"), ("e3", "b3", "g3"), ("e3", "b3", "a3"), ("g3", "d4", "bb3"), ("e3", "b3", "g3"), ("e3", "b3", "a3"), ("c3", "g3", "e3"), ("d3", "a3", "gb3"))


def wire(r, name, gain, top):
    """Damped strings into a worn tape: the same three notes against the four of the bar."""
    t = "|".join(" ".join(f"{i / 2:g}:{(a, b, c)[(i + 8 * k) % 3]}*.4.!{(70, 50, 60, 48, 66, 50, 60, 52)[i]}" for i in range(8)) for k, (a, b, c) in enumerate(TOPS))
    x = stereo(cab(r.strings(green(), t, name), name, gain, 0.35, top), -0.25)
    return tame(x + wow(echo(x, 45 / r.piece.bpm, 0.55, 2200), 2.0) * 0.8, 11)


guitar(NIGHT, 1, lambda r: wire(r, "wire", 24, 3600))
NG2 = sixteenths("E2 _ _ _ _ _ - - - - e2 _ g2 _ - -", "E2 _ _ _ _ _ - - - - - - b2 _ a2 _", "E2 _ _ _ _ _ - - - - e2 _ g2 _ - -", "G2 _ _ _ _ _ - - - - bb2 _ a2 _ - -",
                 "E2 _ _ _ _ _ - - - - e2 _ g2 _ - -", "E2 _ _ _ _ _ - - - - - - d3 _ b2 _", "C3 _ _ _ _ _ - - - - b2 _ g2 _ - -", "D3 _ _ _ _ _ - - - - a2 _ gb2 _ - -", w0="e2")
guitar(NIGHT, 2, lambda r: level(riff(r, NG2, "headlights", 34, tone=0.55, thick=0.7), -20) + level(wire(r, "wire", 26, 4200), -27))
NG3 = sixteenths("E2 _ E2 _ - - E2 _ E2 _ - - G2 _ A2 _", "E2 _ E2 _ - - E2 _ B2 _ _ _ A2 _ - -", "E2 _ E2 _ - - E2 _ E2 _ - - G2 _ A2 _", "G2 _ G2 _ - - G2 _ Bb2 _ _ _ A2 _ - -",
                 "E2 _ E2 _ - - E2 _ E2 _ - - G2 _ A2 _", "E2 _ E2 _ - - E2 _ D3 _ _ _ B2 _ - -", "C3 _ C3 _ - - C3 _ C3 _ - - B2 _ G2 _", "D3 _ D3 _ - - D3 _ _ _ A2 _ _ _ - -", w0="e2")
guitar(NIGHT, 3, lambda r: riff(r, NG3, "fire", 42, thick=0.4))
NIGHT.clip(HARMONY, 8)(named("lead", lambda r: scream(r, "0:e4*3.5<-5~18!86 | 0:g4*3.4~16!84 | 0:b4*3.5<-2~20!88 | 0:bb4*1.4!86 1.5:g4*2.2~16!82 | 0:e5*3.5<-5~22!90 | 0:d5*1.4!86 1.5:b4*2.2~18!86 | 0:g4*1.4!84 1.5:c5*2.2~18!88 | 0:d5*3.4>2~22!90")))


# --- Dry Thunder: d d eb d | d d c eb -----------------------------------------------------------------------------------

parts(THUNDER, "d1", "a1", "d2+a2+d3", "0:a3*7@12~10!56 | | 0:bb3*3.5@10!54 | 0:a3*3.5@10>-1!52 | 0:d4*7@12<-1~10!56 | | 0:c4*3.5@10!54 | 0:eb4*3.5@10!54")
FAR = {"kick": "7....... ........", "tom4": "..4..... 5.......", "side": "........ ....3..2"}
drums(THUNDER, 0, FAR, dict(FAR, tom3="........ ......3."), dict(FAR, tom3="........ ..3.4.5."), name="canyon wall", space=0.55, seconds=2.0)
TRIBE = {"kick": "9.....6. ..7.....", "tom4": "..6..5.. 7..5....", "tom3": "....7... ....7..5", "side": "....6... ....6..3", "foot": "..4...4. ..4...4."}
drums(THUNDER, 1, TRIBE, dict(TRIBE, tom2="........ ......65", tom3="....7... ....7..."), dict(TRIBE, tom3="....7... ....77.7", tom4="..6..5.. 7..5..8."), name="quarry", space=0.35, seconds=1.2, dirt=0.35, push=4)
STORM = {"kick": "9..6..7. ..9..6..", "rim": "....9... ....9...", "tom4": "..6..6.. 7..6..6.", "tom3": ".......5 .5.....6", "ride": "7...7... 7...7..."}
drums(THUNDER, 2, STORM, dict(STORM, kick="9..6..7. .69..66."), {"kick": "9..6..7. 9..9....", "rim": "....9... ........", "snare": "........ 5.677.89", "tom4": "..6..6.. ...8...8", "ride": "7...7... ........"}, soft=False)
FLASH = {"kick": "9.779.77 9.779.77", "rim": "....9... ....9..5", "open": "8...8... 8...8...", "tom4": "..7...7. ..7...7."}
drums(THUNDER, 3, FLASH, dict(FLASH, kick="9.779.77 9.7799.7"), {"kick": "9.779.77 9.9.9.99", "rim": "....9... 6.7.8.99", "open": "8...8... ........", "tom3": "........ .7.7.7.."}, soft=False)
T1 = figure("d1 _ _ _ _ _ _ _ - - d1 _ _ _ - -", "d1 _ _ _ _ _ _ _ - - a1 _ c2 _ - -", "eb1 _ _ _ _ _ _ _ - - eb1 _ _ _ - -", "d1 _ _ _ _ _ _ _ - - - - f1 _ eb1 _",
            "d1 _ _ _ _ _ _ _ - - d1 _ _ _ - -", "d1 _ _ _ _ _ _ _ - - a1 _ bb1 _ a1 _", "c2 _ _ _ _ _ _ _ - - g1 _ _ _ - -", "eb1 _ _ _ _ _ _ _ - - bb1 _ a1 _ - -")
T2 = sixteenths("d1 _ x x d1 _ x d1 _ x f1 _ eb1 _ x x", "d1 _ x x d1 _ x a1 _ x c2 _ a1 _ x x", "eb1 _ x x eb1 _ x eb1 _ x g1 _ bb1 _ x x", "d1 _ x x d1 _ x d1 _ x a1 _ f1 _ eb1 _",
                "d1 _ x x d1 _ x d1 _ x f1 _ eb1 _ x x", "d1 _ x x d1 _ x f1 _ x a1 _ f1 _ x x", "c2 _ x x c2 _ x g1 _ x c2 _ g1 _ x x", "eb1 _ x x eb1 _ x bb1 _ x a1 _ g1 _ eb1 _", w0="d1")
low_end(THUNDER, 1, lambda r: fuzz_bass(r.strings(four(), T1, "b1"), "b1", 22, 0.22, 0.2))
low_end(THUNDER, 2, lambda r: fuzz_bass(r.strings(four(), T2, "b2"), "b2", 28, 0.5, 0.4))
low_end(THUNDER, 3, lambda r: under(r, pump("d1:10 f1:2 eb1:4", "d1:10 a1:2 c2:4", "eb1:12 g1:4", "d1:10 f1:2 eb1:4", "d1:10 f1:2 eb1:4", "d1:10 d2:2 c2:4", "c2:12 g1:4", "eb1:8 bb1:4 a1:4"), 0.9, 1.0))


def lonely(r, text, name, drive=26, wet=0.45):
    """One thick string through a trembling amplifier, and the canyon's answer."""
    x = stereo(tremolo(cab(r.strings(bari(), text, name), name, drive, 0.3, 4200), r.piece.bpm / 60 * 1.5, 0.5))
    return tame(x + echo(x, 90 / r.piece.bpm, 0.45, 2000) * wet + far_away(x, "canyon", 3.5, 0.45, 0.0, 2000), 12)


TG1 = "0:d2*1.4!70 1.5:a2*.4!56 2:c3*1.8<-1~12!70 | | 0:eb2*1.4!70 1.5:bb2*.4!56 2:g2*1.8~10!66 | 2.5:f2*.45!58 3:eb2*.9!62 | 0:d2*1.4!70 1.5:a2*.4!56 2:d3*1.8<-2~14!72 | | 0:c3*1.4!70 1.5:g2*2.2~10!66 | 0:eb3*1.4<-1!70 1.5:d3*.45!60 2:bb2*1.8~10!64"
guitar(THUNDER, 0, lambda r: level(lonely(r, "| 0:d3*3@6~10!56 | | 2:f2*1.8!52 | | 0:a2*3@6<-1~10!56 | | 1:g2*2.6>-1~10!52", "lonely", 20, 0.7), -28))
guitar(THUNDER, 1, lambda r: lonely(r, TG1, "baritone"))
guitar(THUNDER, 1, lambda r: lonely(r, "0:d2*.9!70 1:d2*.4!54 1.5:f2*2.2~8!66 | 2:a2*.9!60 3:g2*.9!58 | 0:eb2*.9!70 1:eb2*.4!54 1.5:g2*2.2~8!66 | | 0:d2*.9!70 1:d2*.4!54 1.5:a2*2.2<-2~10!68 | 2:c3*.9!62 3:a2*.9!58 | 0:c3*3.4<-2~12!70 | 0:bb2*1.4!66 1.5:g2*2.2~10!62", "baritone b"), "b")
TG2 = sixteenths("D2 _ _ - - - d2 _ - - f2 _ eb2 _ - -", "D2 _ _ - - - - - - - a2 _ c3 _ - -", "Eb2 _ _ - - - eb2 _ - - g2 _ bb2 _ - -", "D2 _ _ _ _ _ - - - - - - f2 _ eb2 _",
                 "D2 _ _ - - - d2 _ - - f2 _ eb2 _ - -", "D2 _ _ - - - - - - - d3 _ c3 _ - -", "C3 _ _ - - - c3 _ - - bb2 _ g2 _ - -", "Eb2 _ _ _ _ _ - - Bb2 _ _ _ - - - -")
guitar(THUNDER, 2, lambda r: riff(r, TG2, "cliff", 34, tone=0.55, thick=0.8))
TG3 = sixteenths("D2 _ - D2 _ - D2 _ - D2 _ - F2 _ Eb2 _", "D2 _ - D2 _ - D2 _ A2 _ _ _ C3 _ - -", "Eb2 _ - Eb2 _ - Eb2 _ - Eb2 _ - Bb2 _ G2 _", "D2 _ - D2 _ - D2 _ _ _ - - F2 _ Eb2 _",
                 "D2 _ - D2 _ - D2 _ - D2 _ - F2 _ Eb2 _", "D2 _ - D2 _ - D2 _ D3 _ _ _ C3 _ - -", "C3 _ - C3 _ - C3 _ - C3 _ - Bb2 _ G2 _", "Eb2 _ - Eb2 _ - Bb2 _ _ _ A2 _ _ _ - -")
guitar(THUNDER, 3, lambda r: riff(r, TG3, "landslide", 42, thick=0.5))
THUNDER.clip(HARMONY, 8)(named("lead", lambda r: scream(r, "0:a4*3.5<-5~18!86 | 0:c5*1.4!84 1.5:a4*2.2~16!84 | 0:bb4*3.5<-1~20!88 | 0:a4*1.4!84 1.5:f4*2.2~14!80 | 0:d5*3.5<-5~20!88 | 0:c5*1.4!86 1.5:a4*2.2~18!86 | 0:g4*1.4!84 1.5:c5*2.2~18!88 | 0:eb5*3.4<-1~22!90")))
