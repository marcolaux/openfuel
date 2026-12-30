"""The free instruments: where they come from, and how their files are named. All of them are CC0 1.0 (data/music/README.md)."""
from __future__ import annotations

import re
from pathlib import Path

import numpy as np

from play import Bank, Kit, Strings, pitch

HOME = Path.home() / "Projects/vita3k/runs/own-music/inst"
LAYER = {"pp": 0, "p": 1, "soft": 0, "mp": 1, "mf": 2, "f": 3, "ff": 4}


def note_files(folder, pattern, octave, layers=None):
    """`octave`: what has to be added to the octave in the name to get the usual one (e2 = low string of a guitar)."""
    rx = re.compile(pattern)

    def parse(p):
        m = rx.fullmatch(p.name.lower())
        if not m:
            return None
        g = m.groupdict()
        layer = 0
        if g.get("dyn"):
            layer = layers[g["dyn"]] if layers else int(re.sub(r"\D", "", g["dyn"])) - 1
        return pitch(g["note"]) + 12 * octave, layer, int(g.get("take") or 1)
    return Bank([p for p in Path(folder).rglob("*") if p.suffix in (".wav", ".flac")], parse)


GUITAR = [pitch(n) for n in ("e2", "a2", "d3", "g3", "b3", "e4")]
DROP_D = [pitch(n) for n in ("d2", "a2", "d3", "g3", "b3", "e4")]
BASS = [pitch(n) for n in ("e1", "a1", "d2", "g2")]
BASS_LOW = [pitch(n) for n in ("d1", "a1", "d2", "g2")]
SIX = [pitch(n) for n in ("e1", "a1", "d2", "g2", "b2", "e3")]  # A Bass VI: a guitar one octave down


def gretsch(which="green", tuning=GUITAR) -> Strings:
    """Hollow body electric: 'green' a Gretsch, 'black' a Hofner. Every semitone, three strengths, two to four takes."""
    d = HOME / "karoryfer.black-and-green-guitars/Samples" / which
    dyn = {"p": 0, "mf": 1, "f": 2}
    banks = {"ord": note_files(d / "ord", r"twang_(?P<note>[a-g]b?\d)_(?P<dyn>p|mf|f)_rr(?P<take>\d)\.wav", -1, dyn),
             "stac": note_files(d / "stac", r"staccato_(?P<note>[a-g]b?\d)_rr(?P<take>\d)\.wav", -1)}
    if which == "green":
        banks["hammer"] = note_files(d / "hammer", r"hammer_(?P<note>[a-g]b?\d)_rr(?P<take>\d)\.wav", -1)
    else:
        banks["behind"] = note_files(d / "btb", r"btb_(?P<note>[a-g]b?\d)_rr(?P<take>\d)\.wav", -1)
    release = note_files(d / "rel", r"release_(?P<note>[a-g]b?\d)_rr(?P<take>\d)\.wav", -1)
    release.tuned = False
    return Strings(banks, tuning, release, 0.4, way_gain={"stac": 0.33, "behind": 0.4})


def jazz_bass(tuning=BASS) -> Strings:
    d = HOME / "karoryfer.growlybass"
    dyn = {"pp": 0, "p": 1, "f": 2, "ff": 3}
    release = note_files(d / "release", r"(?P<note>[a-g]b?\d)_rel_rr(?P<take>\d)\.wav", -1)
    release.tuned = False
    return Strings({"ord": note_files(d / "sustain", r"(?P<note>[a-g]b?\d)_(?P<dyn>pp|p|f|ff)_rr(?P<take>\d)\.wav", -1, dyn),
                    "stac": note_files(d / "staccato", r"(?P<note>[a-g]b?\d)_staccato_rr(?P<take>\d)\.wav", -1)},
                   tuning, release, 0.25, frets=19)


def six(strings="spaghetti", tuning=SIX) -> Strings:
    """A Bass VI. spaghetti: roundwound; linguine: flatwound with a pick; tagliatelle: the same, muted."""
    d = HOME / "karoryfer.pastabass/samples"
    p = r"(?P<note>[a-g]b?\d)_(?P<dyn>vl\d)_rr(?P<take>\d)\.wav"
    return Strings({"ord": note_files(d / strings, p, -1), "stac": note_files(d / "tagliatelle", p, -1)}, tuning, frets=19)


# ---------------------------------------------------------------------------------------------------------------------


class Drum:
    """One drum struck one way: layers by strength, takes, and the same stroke in several microphones."""

    def __init__(self, folder: Path, mics: dict, gain=1.0, pan=0.0, pitch_=0.0, soften=0.0):
        self.mics = {bus: Bank(sorted((folder / d).glob("*.*")), self.parse, tuned=False) for bus, (d, _) in mics.items()}
        self.gains = {bus: g for bus, (_, g) in mics.items()}
        self.gain, self.pan, self.pitch, self.soften = gain, pan, pitch_, soften

    @staticmethod
    def parse(p):
        m = re.search(r"(?:_vl(\d+))?_rr(\d+)\.(wav|flac)$", p.name)
        return m and (0, int(m[1] or 1) - 1, int(m[2]))

    def take(self, strength, rng, last):
        first = next(iter(self.mics.values()))
        strength = strength * (1 - self.soften)
        layers = sorted({s.layer for s in first.by_key[0]})
        want = layers[int(np.clip(strength * len(layers) + rng.normal(0, 0.25), 0, len(layers) - 1))]
        takes = sorted({s.take for s in first.by_key[0] if s.layer == want} - {last.get(want)}) or [1]
        take = takes[int(rng.integers(len(takes)))]
        last[want] = take
        start = None
        r = 2 ** ((self.pitch + rng.normal(0, 0.06)) / 12)
        out = []
        inside = 10 ** (1.5 * (strength * len(layers) - want - 0.5) / 20)
        for bus, bank in self.mics.items():
            s = next((s for s in bank.by_key[0] if s.layer == want and s.take == take), None)
            if s is None:
                continue
            bank.load(s)
            start = s.onset if start is None else start  # The time from the drum to the far microphone stays
            x = s.data
            if abs(r - 1) > 1e-4:
                at = np.arange(int(len(x) / r) - 2) * r
                i = at.astype(int)
                t = at - i
                x = (x[i].T * (1 - t) + x[i + 1].T * t).T.astype(np.float32)
            g = self.gain * self.gains[bus] * inside
            if x.ndim == 2:
                x = x * g
            else:
                a = (self.pan + 1) * np.pi / 4
                x = np.stack([x * np.cos(a), x * np.sin(a)], 1) * np.sqrt(2) * g
            out.append((bus, x.astype(np.float32), int(start / r)))
        return out


def rusty(stick="stick", low=0.0) -> Kit:
    """A large kit of the 1980s. `stick`: stick, brush or mallet. `low`: the drums tuned down by so many semitones."""
    d = HOME / "karoryfer.big-rusty-drums/Samples"
    drum = lambda f, close="cl", pan=0.0, gain=1.0, tune=0.0: Drum(d / f, {"close": (close, 1.0), "far": ("oh", 1.0)}, gain, pan, tune)
    way = {"stick": "center", "brush": "brush", "mallet": "mallet"}[stick]
    kit = {
        "kick": Drum(d / "kick_24/kick", {"kick": ("kick", 1.0), "far": ("oh", 1.0)}, pitch_=2.0),
        "snare": Drum(d / f"snare_14/{'pcenter' if stick == 'stick' else way}", {"snare": ("top", 1.0), "far": ("oh", 1.0)}, pitch_=-low),
        "rim": Drum(d / "snare_14/primshot", {"snare": ("top", 1.0), "far": ("oh", 1.0)}, pitch_=-low),
        "side": Drum(d / "snare_14/sidestick", {"snare": ("top", 1.0), "far": ("oh", 1.0)}),
        "brush": Drum(d / "snare_14/brush", {"snare": ("top", 1.0), "far": ("oh", 1.0)}), "sweep": Drum(d / "hihat_14/cl_brush", {"close": ("cl", 1.0), "far": ("oh", 1.0)}, pan=0.45),
        "tom1": drum(f"tom_14/{way}", pan=0.35, tune=-low), "tom2": drum(f"tom_15/{way}", pan=0.1, tune=-low),
        "tom3": drum(f"tom_18/{way}", pan=-0.4, tune=-low), "tom4": drum(f"tom_22/{way}", pan=-0.2, tune=-low),
        "hat": drum("hihat_14/" + ("cl" if stick != "brush" else "cl_brush"), pan=0.45),
        "loose": drum("hihat_14/" + ("lc" if stick != "brush" else "lc_brush"), pan=0.45),
        "half": drum("hihat_14/qo", pan=0.45), "open": drum("hihat_14/ho", pan=0.45), "foot": drum("hihat_14/chik", pan=0.45),
        "ride": drum("ride_22/" + {"stick": "rd", "brush": "brush", "mallet": "mallet"}[stick], pan=-0.45),
        "bell": drum("ride_22/bl", pan=-0.45), "crash": drum("crash_17/" + {"stick": "cr", "brush": "brush", "mallet": "mallet"}[stick], pan=0.3),
        "swell": drum("crash_sizzle_17/mallet", pan=-0.2), "sizzle": drum("ride_sizzle_19/" + ("rd" if stick == "stick" else stick), pan=-0.3),
    }
    hats = ("half", "open", "loose")
    return Kit(kit, {"hat": hats, "foot": hats, "loose": ("open",)})
