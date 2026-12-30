"""Low Sun, second half: more riffs, basses and drums under the same rules (one riff at a time, thick and dark), and two clips in which
something is wrong behind the riff: far away a feedback leans on Desert's flat second. lowsun.py loads this file at its end."""
from lowsun import (BASS, BEAT, DRUMS, HARMONY, LOOSE, P, cab, figure, four, hollow, kit, one_riff)
from desert import beat
from rigs import far_away, fuzz_bass
from tone import backwards, eq, level, phaser, stereo, tame, wow

ALL = "heat neon ridge front"


@P.clip(HARMONY, 8, moods=ALL, energy=(3, 4))
def tarpit(r):
    """The heaviest one: every chord has to be pulled out of the ground."""
    a = "C2 _ _ _ _ _ _ _ Eb2 _ F2 _ _ _ x x"
    b = "C2 _ _ _ _ _ _ _ Bb2 _ G2 _ _ _ x x"
    c = "F2 _ _ _ _ _ Eb2 _ _ _ _ _ C2 _ _ _"
    d = "G2 _ _ _ _ _ F2 _ _ _ Eb2 _ _ _ F2 _"
    return one_riff(r, figure(a, b, a, c, a, b, d, c), "tarpit", 32)


@P.clip(HARMONY, 8, moods=ALL, energy=(1, 3))
def crow(r):
    """One line that calls, waits, and answers itself."""
    a = "c3 _ bb2 _ g2 _ _ _ - - x x c2 _ x x"
    b = "- - x x eb3 _ c3 _ bb2 _ g2 _ _ _ - -"
    c = "f2 _ g2 _ bb2 _ _ _ g2 _ f2 _ eb2 _ _ _"
    d = "c2 _ _ _ _ _ x x c2 _ eb2 _ f2 _ g2 _"
    return one_riff(r, figure(a, b, c, d, a, b, c, d), "crow", 30)


@P.clip(HARMONY, 8, moods=ALL, energy=(3, 4))
def mesa(r):
    """Threes against the four of the drums, and a chord that lands late."""
    a = "c2 x x c2 x x c2 x Eb2 _ _ F2 _ _ x x"
    b = "c2 x x c2 x x c2 x G2 _ _ F2 _ _ Eb2 _"
    c = "f2 x x f2 x x f2 x Bb2 _ _ G2 _ _ x x"
    d = "c2 x x c2 x x eb2 x F2 _ _ Eb2 _ _ C2 _"
    return one_riff(r, figure(a, b, a, d, c, b, a, d), "mesa", 28)


def behind(r, line, name, bright=2000):
    """A string that feeds back in the next valley, and its own shadow."""
    x = cab(r.strings(hollow(), line, name), name, 40, 0.25, 3000)
    far = far_away(phaser(wow(stereo(x), 2.6), 9, 0.6), "basin", 5.0, 1.0, 0.1, bright, 0.7, BEAT * 1.5)
    return level(far, -26) + level(backwards(x, name + " back", 3.0, 1600), -30)


@P.clip(HARMONY, 8, moods=ALL, energy=(1, 3))
def halo(r):
    """A slow riff with room in it; behind it hangs a note that does not belong there."""
    a = "C2 _ _ _ _ _ _ _ _ _ x x Eb2 _ _ _"
    b = "F2 _ _ _ _ _ _ _ x x Eb2 _ C2 _ _ _"
    c = "C2 _ _ _ _ _ _ _ _ _ x x G2 _ _ _"
    d = "G2 _ _ _ _ _ Eb2 _ _ _ F2 _ x x x x"
    low = level(one_riff(r, figure(a, b, a, d, a, b, c, d), "halo", 30), -21.5)
    return tame(low + behind(r, "1:c4*5@14~12!54 | 2.5:f4*4@16<1!48 | 3:db4*4@18~14!52 | | 1:bb3*4@14~12!54 | 2:db4*5@18~14!52 | 3.5:g4*3@16<-2!46 | 2.5:c4*3@14!48", "halo") * 1.15, 11)


@P.clip(HARMONY, 8, moods=ALL, energy=(0, 1), solo=True)
def moth(r):
    """No riff left: a low chord every other bar, and two feedbacks that circle each other."""
    low = figure("C2 _ _ _ _ _ _ _ _ _ _ _ _ _ _ _", "- " * 15 + "-", "Eb2 _ _ _ _ _ _ _ _ _ _ _ _ _ _ _", "- " * 15 + "-",
                 "C2 _ _ _ _ _ _ _ _ _ _ _ _ _ _ _", "- " * 15 + "-", "G2 _ _ _ _ _ _ _ _ _ _ _ _ _ _ _", "- - - - - - - - c2 _ _ _ x - x -")
    a = behind(r, "1:db4*5@16~14!52 | 3:bb3*3@14!50 | 2:c4*5@16~12!54 | | 1:f3*5@14<2~14!54 | 3:db4*4@14!50 | 2:g3*3@14~14!52 | 1:bb3*4@12!48", "moth", 2300)
    b = behind(r, "| 0:g4*4@20~10!42 | | 1:f4*4@20<-1!42 | | 0:eb4*4@20~10!42 | | 0:g4*3@16!40", "moth two", 2600)
    return tame(level(one_riff(r, low, "moth", 30, 0.6), -23) + a + b * 0.7, 11)


@P.clip(BASS, 8, moods=ALL, energy=(1, 4))
def mole(r):
    """Stays below: long notes, and a run where nobody expects it."""
    a = "0:c1*2.4!90 2.5:c1*.4!60 3:eb1*.45!70 3.5:f1*.45!70"
    b = "0:c1*1.9!88 2:bb1*.45!70 2.5:g1*1.4<-1!78"
    c = "0:f1*2.4!86 2.5:eb1*.9!72 3.5:c1*.45!66"
    d = "0:g1*1.9!86 2.25:f1*.45!66 2.75:eb1*.45!70 3.25:f1*.7!72"
    e = "0:c1*.9!88 1.25:eb1*.2!62 1.5:f1*.2!64 1.75:g1*.45!70 2.25:bb1*.45!74 2.75:c2*.45!74 3.25:g1*.7!70"
    return fuzz_bass(r.strings(four(), " | ".join((a, b, a, c, a, b, d, e))), "mole", 26, 0.34, 0.2)


@P.clip(BASS, 8, moods=ALL, energy=(1, 4))
def lizard(r):
    """Restless: up into the warm, down into the shade."""
    t = ("0:c1*.7!88 .75:c2*.45!68 1.25:bb1*.45!70 1.75:g1*.9!76 3:f1*.45!64 3.5:g1*.45!66", "0:c1*1.4!86 1.75:eb2*.45<-1!74 2.25:c2*.45!68 2.75:bb1*.9!74",
         "0:c1*.7!88 .75:c2*.45!68 1.25:eb2*.45!72 1.75:f2*.9~10!80 3:eb2*.45!66 3.5:c2*.45!66", "0:g1*.9!82 1:bb1*.9<-2!76 2.25:g1*.45!66 2.75:f1*.45!66 3.25:eb1*.7!70",
         "0:c1*1.9!88 2.25:g1*.45!66 2.75:bb1*.45!70 3.25:c2*.7!76", "0:f2*.9~10!82 1.25:eb2*.45!68 1.75:c2*.7!72 2.5:bb1*.45!66 3:g1*.9!74",
         "0:c1*.7!88 .75:g1*.45!64 1.25:c2*.45!70 1.75:g1*.45!64 2.25:bb1*.45!70 2.75:f1*.45!66 3.25:g1*.7!72", "0:eb1*.9!80 1:f1*.9!78 2:g1*.45!70 2.5:f1*.45!66 3:eb1*.9!72")
    return fuzz_bass(r.strings(four(), " | ".join(t)), "lizard", 22, 0.28, 0.25)


BACK = ("highshelf", 3500, 0.7, 5.0)    # What the tape took from the cymbals


@P.clip(DRUMS, 8, moods=ALL, energy=(3, 4))
def trudge(r):
    """Half as fast, twice as heavy."""
    a = {"kick": "9.....6. ..7...5.", "rim": "........ 9.......", "snare": "...2.... ...2..3.", "ride": "8...6... 7...6...", "open": "........ ........"}
    b = {"kick": "9.....6. ..7.....", "rim": "........ 9.......", "snare": "......2. ....2.34", "ride": "8...6... 7...6...", "tom4": "........ ......6."}
    d = {"kick": "9.....6. 8...8...", "rim": "........ 9.......", "ride": "8...6... ........", "tom2": "........ ..7.....", "tom3": "........ ...77...", "tom4": "........ .....888"}
    return eq(beat(kit(), r, [dict(a, crash="8" + "." * 15), b, a, b, dict(a, crash="6" + "." * 15), b, a, d], LOOSE, name="garage", dirt=0.32, space=0.34, seconds=1.2, dark=2, push=4), BACK)


@P.clip(DRUMS, 8, moods=ALL, energy=(1, 3))
def tumble(r):
    """The beat is on the low drums; the snare is only in the corners."""
    a = {"kick": "9.....7. ..8.....", "tom4": "..5..... 6...5...", "tom3": "....7... ....7..5", "rim": "....7... ....7...", "foot": "..4...4. ..4...4.", "ride": "5...5... 5...5..."}
    b = {"kick": "9.....7. ..8..6..", "tom4": "..5..... 6.......", "tom3": "....7... ....7...", "rim": "....7... ....7...", "tom2": "........ ......65", "foot": "..4...4. ..4...4.", "ride": "5...5... 5...5..."}
    d = {"kick": "9.....7. ..8.....", "tom3": "....7... ....77.7", "rim": "....7... ....7...", "tom4": "..5..... 6.....8.", "snare": "........ ..34....", "ride": "5...5... ........"}
    return eq(beat(kit(), r, [dict(a, crash="7" + "." * 15), b, a, b, a, b, a, d], LOOSE, name="garage", dirt=0.3, space=0.32, seconds=1.1, dark=2, push=4), BACK)


@P.clip(DRUMS, 8, moods=ALL, energy=(0, 1))
def hush(r):
    """Before the band is there: a foot, a stick on the rim, the hats almost closed. (Soft mallets here were only mud.)"""
    a = {"kick": "8....... ..6.....", "foot": "....6... ....6...", "hat": "5.3.5.3. 5.3.5.3.", "side": "....5... ....5..."}
    b = dict(a, kick="8....... ..6..5..", side="....5... ....5..3")
    return eq(beat(kit(), r, [a, b] * 4, LOOSE, name="garage", dirt=0.25, space=0.28, seconds=0.9, dark=2, push=3), BACK)


@P.clip(DRUMS, 8, moods=ALL, energy=(0, 1))
def murmur(r):
    """The same patience on the ride cymbal, with one low drum."""
    a = {"kick": "8....... ..6.....", "tom4": "........ 4.......", "foot": "....6... ....6...", "ride": "6.3.5.3. 6.3.5.3.", "side": "........ ....4..."}
    b = dict(a, kick="8....... ..6..5..", tom4="........ 4.....4.", ride="6.3.5.3. 6.3.5.35", side="........ ....4..3")
    return eq(beat(kit(), r, [a, b] * 4, LOOSE, name="garage", dirt=0.25, space=0.28, seconds=0.9, dark=2, push=3), BACK)
