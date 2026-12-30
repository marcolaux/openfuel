"""Tide: Low Sun comes in and goes out, and what lies bare at low water is the quiet, eerie half of Desert.   pack.py tide OUT.pack

The engine already knows two songs with a tempo each and changes between them after a few minutes: the band leaves, a held sound carries
over, the other song begins on it (src/procedural_music.cpp, BeginSong). So nothing in it had to be changed.
    high water    Low Sun, 84 beats: riffs, bass, drums. Standing still, some of Desert's lonely guitars at this tempo
    low water     Desert's guitars that can stand alone, at their own 108, with hardly a pulse
    always        Desert's held sounds, also far behind the riffs
Desert is played two semitones lower than in its own pack, by fingers and strings, not by a machine afterwards: everything stands on c."""
import copy

import desert
import desert_more
import lowsun
from desert import LAZY, beat, low, mallets
from lowsun import Low, LOOSE
from rigs import fuzz_bass
from score import BASS, DRUMS, HARMONY, Piece, Room, notes

DOWN = -2


class Lower(Room):
    def strings(self, instrument, text, seed="", feel=None, **more):
        p = self.piece.player(f"{self.name}{seed}", feel or self.piece.feel)
        line = self.later(notes(text, p, **more))
        if self.again:
            from dataclasses import replace
            line += [replace(n, beat=n.beat + 4 * self.again) for n in line]
        for n in line:
            n.key += DOWN
        slack = copy.copy(instrument)
        slack.tuning = [k + DOWN for k in instrument.tuning]
        return slack.play(line, p, self.seconds)


HIGH_WATER = Low("tide", 84, LOOSE)
LOW_WATER = Piece("tide out", 108, desert.P.feel)
SONGS = (HIGH_WATER, LOW_WATER)
P = HIGH_WATER      # For the tools that look at one song


def lend(piece, name, called=None):
    """One of Desert's clips, for this piece and at its tempo; its echoes go by the new beat."""
    about = desert.P.clips[name]

    def make(r):
        desert.BEAT = desert_more.BEAT = 60 / piece.bpm
        return about["make"](Lower(r.piece, r.name, r.seconds, r.again))
    piece.clips[called or name] = {**about, "make": make, "tune": name}


BEDS = "shimmer thin_air scree mirror undertow wires pressure kiln cables".split()
LONELY = "ember mirage signals cairn tumbleweed porch motel vacancy dial lookout cloudline barometer".split()
SLOWER = "ember mirage cairn cloudline porch signals dial".split()

HIGH_WATER.clips.update(lowsun.P.clips)
for n in SLOWER:
    lend(HIGH_WATER, n, "slow_" + n)
for n in BEDS + LONELY:
    lend(LOW_WATER, n)
for p in SONGS:         # The ones for the heights are at home everywhere here; the ones for the night stay there
    for about in p.clips.values():
        if about["layer"] == HARMONY and "ridge" in about["moods"] and "heat" not in about["moods"]:
            about["moods"] += " heat"
ALL = "heat neon ridge front"
EBB = -6.0          # Bass and drums at low water, dB; as loud as the band they would leave nothing to come back to


@LOW_WATER.clip(BASS, 8, moods=ALL, energy=(1, 4), gain=EBB)
def seabed(r):
    """One note, and the time until the next one."""
    t = "0:d1*7@3!74 | 2:a1*1.6<-2!50 | 0:d1*6@3!74 | 2.5:c2*1.2!48 | 0:d1*7@3!74 | 3:f1*.8!50 | 0:g1*3.4@2!66 | 0:d1*3.6@3!70"
    return fuzz_bass(Lower(r.piece, r.name, r.seconds, r.again).strings(low(), t, "", LAZY), "seabed", 26, 0.3, 0.2)


@LOW_WATER.clip(DRUMS, 8, moods=ALL, energy=(0, 4), gain=EBB)
def pulse(r):
    """A heart, not a beat."""
    a = {"kick": "8..5.... ........", "tom4": "........ 5.......", "foot": "........ ....4..."}
    b = {"kick": "8..5.... ........", "tom4": "........ 5..4....", "foot": "........ ....4...", "tom3": "........ ......3."}
    c = dict(a, swell="........ 4.......")
    return beat(mallets(), r, [a, b, a, c] * 2, LAZY, name="canyon wall", dirt=0.3, space=0.5, seconds=2.0, dark=3)


@LOW_WATER.clip(DRUMS, 8, moods=ALL, energy=(0, 4), gain=EBB)
def driftnet(r):
    """Somebody walks along a fence, far away."""
    a = {"kick": "7....... ........", "side": "........ ....4..2", "sweep": "........ 3...4...", "tom4": "......3. 5......."}
    b = {"kick": "7....... ..4.....", "side": "....3... ....4...", "sweep": "........ 3...4.3.", "tom4": "........ 5......."}
    return beat(mallets(), r, [a, b] * 4, LAZY, name="canyon wall", dirt=0.3, space=0.6, seconds=2.4, dark=3)


DRIFTS = {"moth", "halo"}
TELLING = {"shimmer", "mirror", "undertow", "pressure", "wires", "cables"}


def fits(a, b):
    """`a`, `b`: (song, name). May they sound together, and for two guitars: may one follow the other?"""
    x, y = (SONGS[s].clips[n] for s, n in (a, b))
    names = {a[1], b[1]}
    if names & DRIFTS and names & TELLING:
        return False    # Two far feedbacks, each with a line of its own: one of them is enough
    if x["layer"] == y["layer"] == HARMONY:
        return x.get("tune", a[1]) != y.get("tune", b[1])     # The same tune at two tempos: not one after the other
    return True
