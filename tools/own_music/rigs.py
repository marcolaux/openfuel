"""Whole signal paths: from the string to the finished track."""
from __future__ import annotations

import numpy as np

from tone import amp, crush, db, echo, eq, fuzz, room, speaker, spring, squeeze, stereo, tame, tape, tremolo


def clean(x, name="clean", pan=0.0, drive=5.0, trem=None, springs=0.22, space=0.18, seconds=0.6, dark=0.0):
    """A small valve amplifier just before it breaks up."""
    y = amp(x, drive, name, low=1.0, mid=-1.0, high=2.5 - dark, bright=3.0 - dark * 0.5, size=1.1)
    y = tame(squeeze(y, -20, 2.2, 0.012, 0.18, 2.0), 13.5)
    if trem:
        y = tremolo(y, *trem)
    y = eq(y, ("bell", 1500, 0.5, -4.5), ("highshelf", 3800, 0.7, 4.0 - dark))
    out = stereo(y, pan)
    if springs:
        out = out + spring(y, name) * springs
    if space:
        out = out + room(stereo(y, pan * 0.4), name, seconds) * space
    return out


def crunch(x, name="crunch", pan=0.0, drive=17.0, space=0.16, dark=0.0, tight=110.0):
    y = amp(x, drive * 0.65, name, low=2.0, mid=1.0, high=0.5 - dark, bright=1.5, tight=tight, bias=0.18)
    y = eq(y, ("bell", 1500, 0.5, -3.0), ("highshelf", 3800, 0.7, 2.0))
    return stereo(y, pan) + room(stereo(y, pan * 0.3), name, 0.45, bright=4000) * space * 0.5


def double(room_, instrument, text, rig, seed="", width=0.75, **more):
    """The same part played twice, one at each side. Two performances, not a copy with a delay."""
    out = 0
    for side, tag in ((-1, "left"), (1, "right")):
        out = out + rig(room_.strings(instrument, text, f"{seed}{tag}", **more), f"{seed}{tag}", side * width)
    return out * 0.75


def octave(room_, low_line, high, text, rig, name, gain=0.5):
    """A line on the Bass VI and, more quietly, the same line on a guitar an octave above: two players who know each other."""
    return low_line + rig(room_.strings(high, text, name, up=1), name) * gain


def bass(x, name="bass", drive=6.0, bright=0.0):
    """Half straight from the string, half through a large box."""
    x = x * (0.12 / (np.sqrt(np.mean(x[np.abs(x) > 1e-4] ** 2)) + 1e-9))
    x = tame(squeeze(x, -20, 3.0, 0.004, 0.18), 10)
    low = eq(x, ("high", 32), ("low", 420))
    y = amp(x, drive, name, low=3.0, mid=-1.0, high=-6 + bright, size=1.9, tight=40)
    ref = np.sqrt(np.mean(low ** 2)) + 1e-9
    y = low * (0.12 / ref) * 0.8 + y * 0.7
    y = tame(squeeze(y, -22, 3.0, 0.012, 0.16, 3.0), 10.5)
    y = eq(y, ("bell", 85, 0.9, 1.5), ("bell", 260, 0.8, -1.5), ("low", 520 + 250 * bright), ("low", 2600))
    return stereo(y)


def drums(mics: dict, name="drums", close=1.0, far=0.3, space=0.12, seconds=0.45, dark=0.0, push=2.0, kicks=1.0):
    """Kick, snare and toms from close by, the whole kit from above, a room, and a little tape on the sum."""
    zero = np.zeros_like(next(iter(mics.values())))
    kick = eq(mics.get("kick", zero), ("high", 48), ("bell", 105, 0.8, 5.0), ("bell", 380, 0.8, -3.0), ("bell", 3000, 0.8, 5.0), ("low", 8000))
    snare = eq(mics.get("snare", zero), ("high", 95), ("bell", 190, 0.9, 3.0), ("highshelf", 3500, 0.7, 3.0), ("low", 11000))
    near = eq(mics.get("close", zero), ("high", 55), ("highshelf", 4000, 0.7, 2.0 - dark), ("low", 12000))
    top = eq(mics.get("far", zero), ("high", 130), ("highshelf", 4500, 0.7, 2.0 - dark), ("low", 12000))
    dry = kick * kicks * 0.8 + snare * 1.25 + near * 0.75
    out = dry * close + top * far * 0.75
    out = out * (0.5 / (np.percentile(np.abs(out), 99.9) + 1e-9))
    out = tame(squeeze(out, -16, 2.5, 0.010, 0.1, 1.0, mix=0.6), 15)
    out = out + room(out, name, seconds, bright=3500) * space
    return eq(tape(out * db(3), push), ("highshelf", 6000, 0.7, 1.5))


def far_away(x, name="haze", seconds=3.5, wet=1.0, dry=0.0, dark=2600.0, repeats=0.0, time=0.5):
    """A swell somewhere in the distance."""
    y = x if x.ndim == 2 else stereo(x)
    if repeats:
        y = y + echo(y, time, 0.5, dark) * repeats
    return eq(y * dry + room(y, name, seconds, 0.03, dark, early=0.2) * wet, ("high", 90), ("low", 7000))


# ---------------------------------------------------------------------------------------------------------------------
# The desert
# ---------------------------------------------------------------------------------------------------------------------


def _even(y):
    return y * (0.12 / (np.sqrt(np.mean(np.square(y))) + 1e-9))


def stack(x, name="stack", pan=0.0, gain=34.0, tone=0.45, space=0.16, octave=0.0, starve=0.0, size=1.35, clean_low=0.25):
    """Fuzz into a large box: the string itself underneath, so that the low end keeps its shape."""
    y = _even(speaker(fuzz(x, gain, tone, octave, starve=starve), name, 1.0, size))
    if clean_low:
        y = y + _even(eq(x, ("low", 260), ("high", 45))) * clean_low
    y = tame(eq(y, ("bell", 110, 0.8, 3.0), ("highshelf", 4200, 0.7, 8.0), ("low", 12000)), 11)
    return stereo(y, pan) + room(stereo(y, pan * 0.3), name, 0.7, bright=2600) * space


def fuzz_bass(x, name="fuzz bass", gain=30.0, dirt=0.55, tone=0.3):
    """The low string whole, and beside it the same string torn to pieces."""
    low = _even(eq(tame(squeeze(_even(x), -22, 4.0, 0.004, 0.2), 8), ("low", 190), ("high", 28)))
    low = np.tanh(low * 2.2) / 2.2
    y = _even(speaker(fuzz(x, gain, tone, low=45), name, 0.0, 2.0))
    y = eq(low * 1.25 + eq(y, ("high", 130)) * dirt, ("bell", 62, 0.8, 2.5), ("low", 4200))
    return stereo(tame(squeeze(y, -20, 3.0, 0.02, 0.2, 2.0), 9))


def heavy(mics, name="heavy", dirt=0.5, space=0.22, seconds=1.0, far=0.5, dark=0.0, push=5.0):
    """Drums in a large bare room, with a broken channel mixed in."""
    zero = np.zeros_like(next(iter(mics.values())))
    kick = eq(mics.get("kick", zero), ("high", 30), ("bell", 58, 0.9, 6.0), ("bell", 420, 0.8, -4.0), ("bell", 2600, 0.8, 2.0), ("low", 7000))
    snare = eq(mics.get("snare", zero), ("high", 90), ("bell", 180, 0.9, 4.0), ("low", 9000 - 2000 * min(1, dark)))
    near = eq(mics.get("close", zero), ("high", 45), ("bell", 95, 0.8, 3.0), ("highshelf", 5000, 0.7, 5.0 - dark), ("low", 12500))
    top = eq(mics.get("far", zero), ("high", 120), ("highshelf", 4500, 0.7, 7.0 - dark), ("low", 13000))
    dry = kick * 1.3 + snare * 1.1 + near * 0.85 + top * far
    dry = dry * (0.5 / (np.percentile(np.abs(dry), 99.9) + 1e-9))
    wet = room(dry, name, seconds, 0.012, 2400)
    y = dry + squeeze(wet, -30, 4.0, 0.005, 0.15, 6.0) * space
    y = y + crush(y) * dirt * 0.22
    return tame(tape(y * db(2), push), 13)


def glow(x, name="glow", pan=0.0, drive=15.0, trem=None, far=0.35, seconds=3.2, springs=0.3):
    """An amplifier at the edge: soft notes stay clean, hard ones burn. Behind it a spring and a lot of land."""
    y = eq(amp(x, drive, name, low=3.0, mid=0.0, high=2.0, bright=2.0, size=1.25, bias=0.2), ("bell", 1500, 0.5, -2.5), ("highshelf", 4000, 0.7, 4.0))
    y = squeeze(y, -22, 2.5, 0.01, 0.25, 3.0)
    if trem:
        y = tremolo(y, *trem)
    dry = stereo(y, pan)
    return tame(dry + spring(y, name) * springs + room(stereo(y, pan * 0.3), name + " land", seconds, 0.03, 3200, early=0.3) * far, 13)
