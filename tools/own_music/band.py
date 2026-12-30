"""Race music whose rhythm is composed too: riffs, bass, drums, chords and tune, note by note, while the race goes on.

    band.py DIRECTION OUT_FOLDER [SEED ...] [--again VOICE,VOICE]      (idioms.py) one simulated race for every seed

endless.py writes the tune but lays it over recorded bars, whose rhythm is the same every time. Here three things are recorded:
wide synthesizers in bars of one chord; riffs and picked figures of two bars, each played in one go by both guitarists, so that strings ring,
choke and lean on the amplifier as they do under hands; and single strokes of bass, drums and the guitars that carry the tune. `Writer` chooses
and writes, two bars at a time, for every level of the race at once, so that the band can change its level at any half bar:

    0 on the roof     1 rolling: nobody near     2 driving     3 hectic, where the direction plays its own idiom (idioms.py)

Time is counted in twelfths of a beat: a straight sixteenth is 3, a triplet 4, a swung sixteenth 4 and then 2."""
from __future__ import annotations

import pickle
import sys
import zlib
from dataclasses import dataclass, field
from fractions import Fraction
from multiprocessing import get_context
from pathlib import Path

import numpy as np
from scipy import signal

import live
from endless import EARLY, Brick, Composer, Endless, cut, name, put
from live import END, RATE, Rules, Voice, loud, ramp
from play import Feel
from score import Room
from tone import db

BEAT, SLOT = 12, 96


@dataclass
class Band(Endless):
    hands: dict = field(default_factory=dict)       # voice -> (level, make(r, key, beats, take), tail, lengths, takes)
    phrases: dict = field(default_factory=dict)     # kind -> (level, make(r, text), tail): two bars played in one go
    quick: bool = False                             # The first bar of every tune has at least one quick note
    deep: dict = field(default_factory=dict)        # voice -> mean key above which its line is played an octave lower
    speed: float = 1.0                              # Of the tape: recordings made at `bpm / speed` are played faster and higher, or slower and lower
    sky: str = ""                                   # Which set of wide layers (races.py)
    mood: object = None
    few: tuple = ()                                 # The riffs that belong to this race
    head: tuple = None                              # The rhythm its tunes begin with
    finale: set = field(default_factory=set)        # Voices that wait for the last lap and sing only the long notes of the tune
    leads: dict = field(default_factory=dict)       # level -> list of choices, each a list of (voice, semitones, dB); one choice for each form
    idiom: object = None                            # Writes the rhythm section
    late_eighth: float = 0.5                        # Where the tune puts what is written on the half beat
    drum: dict = field(default_factory=dict)        # dB of the peak at full strength, for what differs from DRUM
    trim: tuple = (0.0, 0.0, 0.0, 0.5)              # dB of the rhythm section by level
    sung: float = -2.0                              # and of the tune


@dataclass
class Hit:
    tick: float
    who: str
    what: object        # key, chord, or None for a drum
    beats: float = 0.0
    strength: float = 0.8
    pan: float = 0.0
    gain: float = 0.0


@dataclass
class Phrase:
    """Two bars in one go. `until`: the tick at which the hand comes down on the strings."""
    kind: str
    text: str
    gain: float = 0.0
    until: int = SLOT


# --- Single strokes ---------------------------------------------------------------------------------------------------

DRUM = {  # peak in dB, tail in seconds
    "kick": (-6, 0.55), "snare": (-8, 0.6), "rim": (-5, 0.7), "side": (-14, 0.5), "tom2": (-8, 0.9), "tom3": (-7.5, 1.1), "tom4": (-7, 1.3),
    "hat": (-22, 0.2), "open": (-21, 0.5), "foot": (-22, 0.25), "ride": (-21.5, 1.0), "bell": (-20, 1.0), "crash": (-16.5, 2.2)}
METAL = {"hat", "open", "foot", "ride", "bell", "crash"}
FORCE = (0.3, 0.55, 0.78, 1.0)


def blow(P, drum, force, take):
    from race import have, hard
    from rigs import heavy
    from tone import crush, eq, tame
    peak, tail = {**DRUM, **{k: (v, DRUM[k][1]) for k, v in P.drum.items()}}[drum]
    r = Room(P, f"blow {drum} {force} {take}", P.bar + tail + 0.4)
    if getattr(P, "crash", None) and drum == "crash":       # A band with drums of its own (bands.py)
        y = cut(P.crash(r), P.bar - EARLY, 0.05, tail)
        return y * (db(peak + 16 * np.log10(FORCE[force])) / (np.abs(y).max() + 1e-9))
    metal = drum in METAL
    y = heavy(r.drums(have("hard", hard), [(0.0, drum, FORCE[force], 0.0)], Feel(0, 0, 0, 0, 0.07)), "hangar", dirt=0.0 if metal else 0.35, space=0.08 if metal else 0.13, seconds=0.5, push=1.5 if metal else 5)
    # The hiss between the strokes that makes one bar heavy is a fog when every stroke brings its own: far less of it than in race.py
    y = eq(y, ("high", 350), ("highshelf", 7000, 0.7, -3.0)) if metal else tame(y + eq(crush(y, 20.0, 180, 9000), ("high", 900)) * 0.08, 14)
    y = cut(y, P.bar - EARLY, 0.05, tail)
    return y * (db(peak + 16 * np.log10(FORCE[force])) / (np.abs(y).max() + 1e-9))


def stroke(job):
    try:
        return made(job)
    except SystemExit as e:         # A worker that leaves would be waited for forever
        raise RuntimeError(f"{job}: {e}") from None


def made(job):
    import idioms
    P, who, what = idioms.ALL[job[0]], job[1], job[2]
    if who in P.layers:
        to, make, tail = P.layers[who]
        x = make(Brick(Room(P, f"{who} {what}", P.bar * 3 + tail + 0.5), P.tones(what)))
        a, n = P.bar, 2 * P.bar
        i = int(a * RATE)
        x = x * (db(to) / loud(x[i: i + int(n * RATE)]))
    elif who == "drum":
        drum, force, take = what.split("/")
        return (who, what), blow(P, drum, int(force), take)
    elif who in P.phrases:
        to, make, tail = P.phrases[who]
        x = make(Room(P, f"{who} {what}", P.bar * 3 + tail + 0.5), what)
        a, n = P.bar, 2 * P.bar
        i = int(a * RATE)
        x = x * (db(to) / loud(x[i: i + int(n * RATE)]))
    else:
        first, take = what.split("/")
        note, beats = first.split("*")
        to, make, tail, *_ = P.hands[who]
        a, n = P.bar, float(beats) * P.bar / 4
        x = make(Room(P, f"{who} {what}", P.bar + n + tail + 0.6), name(int(note)), float(beats), int(take))
        i = int(a * RATE)
        w = x[i: i + int(min(0.35, max(0.09, n)) * RATE)]
        x = x * (db(to) / (float(np.sqrt((w ** 2).mean())) + 1e-9))
    return (who, what), cut(x, a - EARLY, n + EARLY, tail)


# --- The race ---------------------------------------------------------------------------------------------------------


class Start(Rules):
    """The rules of live.py with another beginning: the start is a push forward, and as long as the race goes on there is always a beat.
    What it is not is the peak: for the first half minute the wall stays out, however crowded it is."""

    def step(self, s, t, dt):
        heat, events = super().step(s, t, dt)
        if s.going and not s.roof:
            if self.chase == 0:
                launch = 2.15 if self.out < 11 else 2.15 - 0.95 * min(1, (self.out - 11) / 6)
                top = 2.3 if self.out < 26 else 3.0
                self.heat = heat = min(top, max(heat, launch))
                if s.place == 1 and s.behind > 60 and s.lap < s.laps and heat > 1.2:
                    self.heat = heat = max(1.2, heat - 0.06)        # Alone in front: the band lets go at once
            else:
                self.heat = heat = max(heat, 0.9)
        return heat, events


def watch():
    """The whole race ten times a second: heat, events, what is going on."""
    rules, heats, events, log, spoken = Start(), [], [], [], ""
    for i in range(int(END * 10)):
        t = i / 10
        s = live.seen(t)
        heat, new = rules.step(s, t, 0.1)
        heats.append(heat)
        events += [(t, e, s) for e in new]
        story = next((x[5] for x in reversed(live.STORY) if x[0] <= t and x[5]), "")
        if story != spoken:
            log.append((t, heat, story))
            spoken = story
    return np.array(heats), events, log


def steps_of(heats):
    """Heat to one of four levels, with a gap between up and down."""
    out, now = [], 0
    for h in heats:
        for n, up, down in ((1, 0.6, 0.35), (2, 1.6, 1.35), (3, 2.55, 2.2)):
            if h >= up and now < n:
                now = n
            elif h < down and now >= n:
                now = n - 1
        out.append(now)
    return out


def in_one_go(hits, level):
    """What bass and drums do in two bars, as one performance each: the drummer's strokes ring into each other and lean on one tape."""
    out = [h for h in hits if isinstance(h, Phrase) or not (h.what is None or h.who.startswith("bass"))]
    drums, bass = {}, {}
    for h in hits:
        if isinstance(h, Hit) and h.what is None:
            k = round(h.tick), h.who
            drums[k] = max(drums.get(k, 0), round(9 * h.strength) or 1)
        elif isinstance(h, Hit) and h.who.startswith("bass"):
            bass[round(h.tick)] = f"{h.tick / BEAT:.3f}:{name(h.what)}*{h.beats * 0.97:.2f}!{round(h.strength * 100)}"
    if drums:
        out.append(Phrase(f"drums{level}", " ".join(f"{t}:{k}:{v}" for (t, k), v in sorted(drums.items()))))
    if bass:
        out.append(Phrase(f"bass{level}", " ".join(v for _, v in sorted(bass.items()))))
    return out


def compose(P, seed, seen=None):
    """All that is played in a race: strokes as (second, Hit, level), phrases as (second, Phrase, from, to), beds as (second, seconds, chord).

    The race is known beforehand here, but nothing looks ahead except the countdown: a phrase is broken off where the game would notice."""
    heats, events, log = watch()
    levels = steps_of(heats)
    at10 = lambda x, s: x[min(len(x) - 1, max(0, int(s * 10 + 0.5)))]
    beat = 60 / P.bpm
    bar, half = 4 * beat, 2 * beat
    go = live.STORY[1][0]
    pre = int(np.ceil(go / (2 * bar)))
    t0 = go - pre * 2 * bar                                 # The first bar of the form is the moment they are let go
    up = lambda t, grid: t0 + np.ceil((t - t0) / grid - 1e-6) * grid
    who = Composer(P, seed, seen, hook=True)
    who.head = P.head
    w = P.idiom(P, np.random.default_rng(zlib.crc32(f"{P.name} rhythm {seed}".encode())))
    strokes, phrases, beds = [], [], []
    tonic = P.plain[0][0]
    finish = next((t for t, _, s in events if s.over), END)
    # Where a new form begins at once: after a crash, and with the last lap, which a roll of one bar to one and a half leads into
    falls = [t for t, e, _ in events if e == "fall"]
    backs = [next(k for k in range(int(t * 10) + 2, len(heats)) if not live.seen(k / 10).roof) / 10 for t in falls]
    laps = [t for t, e, s in events if e == "roll" and s.lap == s.laps]
    rolls = [(up(t, half), up(up(t, half) + bar, bar)) for t in laps]
    again = sorted([up(t, bar) for t in backs] + [b for _, b in rolls])
    silent = [(a, up(b, bar)) for a, b in zip(falls, backs)]
    for k in range(pre):
        a = t0 + k * 2 * bar
        beds.append((a, 2 * bar, tonic))
        for h in w.countdown(tonic, pre - k):
            if isinstance(h, Phrase):
                phrases.append((a, h, max(a, 0.05), a + 2 * bar))
            else:
                strokes.append((a + h.tick / BEAT * beat, h, 1))
    a, queue, lead, held, before, ready = go, [], None, 0, 0, False
    while a < finish - 0.05:
        gap = next((b for f, b in silent if f <= a < b - 0.01), None)
        if gap is not None:                                 # On the roof nobody plays and nothing is written
            beds.append((a, gap - a, tonic))
            a, queue, held, before = gap, [], 0, 0
            continue
        fresh = any(abs(a - x) < 0.01 for x in again)
        if not queue or fresh:
            if fresh or a == go:
                who.phrase = 0
                if any(abs(a - b) < 0.01 for _, b in rolls) and who.old:
                    who.recall = who.old[0]                 # The last lap brings back the tune of the start
            c, tune, place = who.next()
            if place == 0:
                w.form(a == go or any(abs(a - b) < 0.01 for _, b in rolls))
                lead = {v: w.pick(x) for v, x in P.leads.items()}
            if place in getattr(w, "rest", ()) and not (rolls and a >= rolls[-1][1] - 0.01):
                tune = []                                   # The riff alone; the last lap has its tune from the first bar
            if hasattr(w, "thin"):
                tune = w.thin(tune, place)
            log.append((a, at10(heats, a), f"      {('said', 'said again', 'against it', 'home')[place]}: {'-'.join(c)}: {' '.join(name(v.key) for v in tune)}"))
            queue = [(c[i], [v for v in tune if 8 * i <= v.beat < 8 * i + 8], i, place, c[(i + 1) % 4]) for i in range(4)]
        c, tune, i, place, then = queue.pop(0)
        end = min([a + 2 * bar, finish] + [x for x in again if x > a + 0.01] + [f for f in falls if f > a])
        beds.append((a, min(end, a + 2 * bar) - a, c))
        roll = next(((x, y) for x, y in rolls if a < y - 0.01 and x < a + 2 * bar - 0.01), None)
        hot = [max(1, at10(levels, a + h * half)) for h in range(4)]            # Every half bar the band looks up
        pick = set()                                        # Half bars in which the drummer leads into the top level
        for h, v in enumerate(hot):
            if v == 3 and before != 3 and not ready and hasattr(w, "pickup"):
                pick.add(h)
                hot[h], ready = 2, True
            else:
                before, ready = v, False
        for h, v in enumerate(hot):
            b = a + h * half
            if v < held and 0.01 < b - go and b < end - 0.01 and not (roll and b >= roll[0] - 0.01) and not (h == 0 and i == 0):
                strokes.append((b, Hit(0, "crash", None, strength=0.8), v))     # The band draws back: a cymbal rings over the gap
            held = v
        parts = {v: in_one_go(w.write(c, then, i, place, v, at10(heats, a) - v + 1, i == 3), v) for v in set(hot)}
        for h, v in enumerate(hot):
            b = a + h * half
            if b > end - 0.01:
                break
            to = min(end, b + half)
            if roll and b >= roll[0] - 0.01:                # Into the last lap: only the drummer
                for x in w.roll(int(round((b - roll[0]) / half)), int(round((roll[1] - roll[0]) / half))):
                    if isinstance(x, Phrase):
                        phrases.append((b, x, b, to if x.until < 48 else roll[1]))
                    elif b + x.tick / BEAT * beat < end - 0.01:
                        strokes.append((b + x.tick / BEAT * beat, x, 2))
                continue
            if h in pick:
                phrases.append((b, w.pickup(), b, to))
            for x in parts[v]:
                if isinstance(x, Phrase):
                    if h in pick and x.kind.startswith("drums"):
                        continue
                    if x.until > h * 24:
                        phrases.append((a, x, b, min(to, a + x.until / BEAT * beat)))
                elif h * 24 <= x.tick + 0.01 < h * 24 + 24 and a + x.tick / BEAT * beat < end - 0.01:
                    strokes.append((a + x.tick / BEAT * beat, x, v))
            if h and v != hot[h - 1]:
                log.append((b, at10(heats, b), f"   level {v}"))
                if v > hot[h - 1]:
                    strokes.append((b, Hit(0, "crash", None, strength=0.8), v))
            elif h == 0 and fresh and v > 1:
                strokes.append((b, Hit(0, "crash", None, strength=0.9), v))
        final = bool(rolls) and a >= rolls[-1][1] - 0.01
        sung = {}                                           # (voice, level, dB) -> notes, for the voices that play the tune in one go
        for v in tune:
            b = v.beat - 8 * i
            late = P.late_eighth - 0.5 if b % 1 else 0.0
            t = a + (b + late) * beat
            for v_ in set(hot):
                if v_ == 1 and b >= 5 and v.length < 1.5 and place % 2 == 1:
                    continue
                for voice, shift, g in lead[v_]:
                    if voice in P.finale and not final:
                        continue
                    parts_ = [(v.key + shift, g)]
                    if final and v_ > 1 and v.length >= 1 and voice not in P.finale:
                        parts_.append((who.second(v.key, c) + shift, g - 5))
                    for key, g_ in parts_:
                        if voice in P.phrases:
                            sung.setdefault((voice, v_, g_), []).append((b + late, key, v.length - late, v.strength))
                        elif v_ == hot[int(b // 2)] and t < end - 0.05 and not (roll and t > roll[0] - 0.05):
                            strokes.append((t, Hit(0, voice, key, v.length - late, v.strength, 0.0, g_), v_))
        for (voice, v_, g_), line in sung.items():
            if np.average([x[1] for x in line], weights=[x[2] for x in line]) > P.deep.get(voice, 128):
                line = [(b, k - 12, n, s) for b, k, n, s in line]
            x = Phrase(voice, w.howl(line) if voice in P.finale else w.sing(line), g_ + P.sung)
            for h, v in enumerate(hot):
                b = a + h * half
                if v == v_ and b < end - 0.01 and not (roll and b >= roll[0] - 0.01):
                    phrases.append((a, x, b, min(end, b + half)))
        a = end
    while a < END:
        beds.append((a, 2 * bar, tonic))
        a += 2 * bar
    # Two people want the same drum at the same moment: once is enough, the stronger one counts
    best = {}
    for t, h, v in strokes:
        k = (h.who, h.what, round(t * 40)) if h.what is None else (h.who, h.what, round(t * 1000))
        if t > 0.1 and t < finish - 0.02 and (k not in best or best[k][1].strength < h.strength):
            best[k] = t, h, v
    strokes = sorted(best.values(), key=lambda x: x[0])
    return dict(play=strokes, phrases=phrases, beds=beds, t0=t0, beat=beat, go=go, heats=heats, levels=levels, events=events, log=log,
                falls=falls, backs=backs, finish=finish, tonic=tonic)


def wanted(P, h, rng):
    """Which recorded stroke stands for a written one: the longest that is not longer."""
    if h.what is None:
        force = int(np.argmin([abs(h.strength - f) for f in FORCE]))
        return "drum", f"{h.who}/{force}/{int(rng.integers(3))}", 16 * np.log10(max(h.strength, 0.05) / FORCE[force])
    _, _, _, lengths, takes = P.hands[h.who]
    fits = [f for f in lengths if f <= h.beats * 1.12] or lengths[:1]
    return h.who, f"{h.what}*{max(fits)}/{int(rng.integers(takes))}", 9 * (h.strength - 0.8)


def place(P, s, seed):
    """(second, recorded stroke, dB, left/right, bus, seconds until it is stopped)"""
    rng = np.random.default_rng(zlib.crc32(f"{P.name} hands {seed}".encode()))
    out = []
    closed = [t for t, h, _ in s["play"] if h.who in ("hat", "foot", "open")]
    for t, h, v in s["play"]:
        who, what, g = wanted(P, h, rng)
        sung = h.who in P.tune_voices
        stop = next((x - t for x in closed if x > t + 0.02), None) if h.who == "open" else None
        out.append((t + P.feel.late + rng.normal(0, 0.003), (who, what), g + h.gain + rng.normal(0, 0.4) + (P.sung if sung else P.trim[v]), h.pan,
                    "tune" if sung else "drums" if who == "drum" else "bass" if who.startswith("bass") else "guitar", stop))
    return out


def layers_of(P, s):
    """Gains of what is recorded in bars, and single events."""
    names = [k for k in P.layers if k == "air" or k.startswith("sky")]
    v = {k: Voice() for k in names}
    now, half = 0, 2 * s["beat"]
    for i, h in enumerate(s["heats"]):
        t = i / 10
        seen = live.seen(t)
        if i % 5 == 0:
            v["air"].to(int(t * RATE), round(float(db(4.0 if seen.roof or seen.over else 1.0 - 1.5 * min(h, 3))), 2), 0.45)
        if i and int((t - s["t0"]) / half) != int((t - 0.1 - s["t0"]) / half) or seen.over and now:
            want = 0 if seen.over else s["levels"][i]
            if want != now:
                for k in names:
                    if k != "air":
                        v[k].to(int(t * RATE), float(k == f"sky{want}"), 0.8 if want > now else 1.6)
                now = want
    once, shut, duck = [], Voice(), Voice()
    duck.g, duck.points = 1.0, [(0, 1.0)]                   # live.mix wants one; the kick does this here
    for f, b in zip(s["falls"], s["backs"]):
        once.append(("fall", int(f * RATE)))
        shut.to(int(f * RATE), 1.0, 0.25)
        shut.to(int(b * RATE), 0.0, 1.6)
    for t, e, _ in s["events"]:
        if e == "hit":
            once.append(("hit", int((s["t0"] + np.ceil((t - s["t0"]) / s["beat"] - 1e-6) * s["beat"]) * RATE)))
    once.append(("hit", int(s["go"] * RATE)))
    return dict(voices=v, duck=duck, shut=shut, once=once)


def needs(P, s, notes):
    chords = {c for *_, c in s["beds"]}
    bars = {(k + "@" * bool(P.sky) + P.sky, c) for k in P.layers for c in chords}
    return bars | {n[1] for n in notes} | {(x.kind, x.text) for _, x, *_ in s["phrases"]}


class Tape(dict):
    """The recordings, played at another speed. The console does the same while it reads them, for one multiplication more."""
    def __init__(self, got, speed):
        super().__init__()
        self.got, self.ratio = got, Fraction(1 / speed).limit_denominator(64)

    def __missing__(self, k):
        x = self.got[k]
        if self.ratio != 1:
            self[k] = x = signal.resample_poly(x, self.ratio.numerator, self.ratio.denominator, axis=0).astype(np.float32)
        return x


def race(P, s, notes, got, stems=False, change={}, aside=0.27):
    """`change`: dB for a bus, for trying things out. `aside`: how far the riff steps back while the tune sings."""
    n = int(END * RATE)
    pre = int(EARLY * RATE / P.speed)
    got = Tape(got, P.speed)
    wide = "@" * bool(P.sky) + P.sky
    bus = {k: np.zeros((n, 2), np.float32) for k in ("drums", "bass", "riff", "guitar", "tune")}
    dip = np.ones(n, np.float32)
    shape = 1 - 0.38 * np.exp(-np.arange(int(0.16 * RATE)) / (0.05 * RATE)).astype(np.float32)
    under = np.zeros(int(END * 100))
    for t, what, g, pan, to, stop in notes:
        at = int(t * RATE)
        if what[1].startswith("kick/"):
            m = min(len(shape), n - at)
            dip[at: at + m] = np.minimum(dip[at: at + m], shape[:m])
        x = got[what]
        if to == "tune":
            under[int(t * 100): int((t + 0.45) * 100)] = 1
        if stop is not None and int((stop + 0.03) * RATE) < len(x):
            k = pre + int(stop * RATE)
            x = x[: k + int(0.03 * RATE)].copy()
            x[k:] *= np.linspace(1, 0, len(x) - k)[:, None]
        if pan:
            x = x * np.array([min(1, 1 - pan), min(1, 1 + pan)], np.float32)
        put(bus[to], x, at - pre, db(g))
    # A phrase is heard from one half bar to another; when the next half goes on with it, the two pieces are one
    joined = []
    for t, x, a, b in sorted(s["phrases"], key=lambda v: (v[1].kind, v[1].text, v[0], v[2])):
        if joined and joined[-1][0] == t and joined[-1][1].kind == x.kind and joined[-1][1].text == x.text and abs(joined[-1][3] - a) < 0.02:
            joined[-1][3] = b
        else:
            joined.append([t, x, a, b])
    for t, x, a, b in joined:
        y = got[(x.kind, x.text)]
        at, first = int(t * RATE) - pre, int((a - t) * RATE)
        whole = b > t + 8 * s["beat"] - 0.05
        to = "tune" if x.kind in P.tune_voices else x.kind[:-1] if x.kind[:-1] in bus else "riff"
        let = 0.35 if to == "tune" else 0.05                # How long it takes to let go of the strings
        last = len(y) if whole else min(len(y), pre + int((b - t + let) * RATE))
        y = y[first: last].copy()
        y[: 200] *= np.linspace(0, 1, 200)[:, None]
        if not whole:
            k = min(len(y), int(let * RATE))
            y[-k:] *= np.linspace(1, 0, k)[:, None]
        put(bus[to], y, at + first, db(x.gain))
        if to == "tune":
            for w in x.text.split():
                m = t + float(w.split(":")[0]) * s["beat"]
                if a <= m < b:
                    under[int(m * 100): int((m + 0.45) * 100)] = 1
        if to == "drums":
            for w in x.text.split():
                tick, drum, _ = w.split(":")
                k = int((t + int(tick) / BEAT * s["beat"]) * RATE)
                if drum == "kick" and a <= k / RATE < b and k < n:
                    m = min(len(shape), n - k)
                    dip[k: k + m] = np.minimum(dip[k: k + m], shape[:m])
    k = np.exp(-np.arange(40) / 12)
    soft = np.convolve(under, k / k.sum())[: len(under)]
    bus["riff"] *= np.interp(np.arange(n) / RATE, np.arange(len(soft)) / 100, 1 - aside * soft).astype(np.float32)[:, None]
    bus["bass"] *= dip[:, None]
    points = [(0, 1.0)]
    for f, b in zip(s["falls"], s["backs"]):
        points += [(int(f * RATE), 1.0), (int((f + 0.2) * RATE), 0.0), (int(b * RATE), 0.0), (int((b + 0.1) * RATE), 1.0)]
    points += [(int((s["finish"] + 0.3) * RATE), 1.0), (int((s["finish"] + 1.5) * RATE), 0.0)]
    gate = ramp(points, n)[:, None]
    for k, x in bus.items():
        x *= gate * db(change.get(k, 0))
    if stems:
        return bus

    def stem(k):
        out = np.zeros((n, 2), np.float32)
        for t, seconds, c in s["beds"]:
            x = got[(k + wide, c)]
            if seconds < 8 * s["beat"] - 0.02:              # Broken off: it makes room for the next one
                m = pre + int(seconds * RATE)
                x = x[: m + int(0.8 * RATE)].copy()
                x[m:] *= np.linspace(1, 0, len(x) - m)[:, None] ** 2
            put(out, x, int(t * RATE) - pre)
        return out if k == "air" else out * (0.35 + 0.65 * dip)[:, None]

    def one(k, at):
        t = at / RATE + 0.05
        c = next((c for a, d, c in s["beds"] if a <= t < a + d), s["tonic"])
        return got[(k + wide, c)][pre:]
    return live.mix(layers_of(P, s), stem, one, sum(bus.values()), P.space)


def main():
    import soundfile as sf
    import idioms
    args = sys.argv[1:]
    again = args.pop(args.index("--again") + 1).split(",") if "--again" in args else []
    args = [a for a in args if a != "--again"]
    P, folder = idioms.ALL[args[0]], Path(args[1])
    folder.mkdir(parents=True, exist_ok=True)
    keep = folder / f"{P.name}.pickle"
    got = pickle.loads(keep.read_bytes()) if keep.exists() else {}
    got = {k: v for k, v in got.items() if k[0] not in again and k[1].split("/")[0] not in again}
    plans, seen = {}, set()
    for seed in args[2:] or ["1"]:
        s = compose(P, seed, seen)
        plans[seed] = s, place(P, s, seed)
    todo = sorted(set().union(*(needs(P, *p) for p in plans.values())) - set(got))
    if todo:
        with get_context("fork").Pool(4, maxtasksperchild=60) as pool:
            got.update(pool.imap_unordered(stroke, [(P.name, *j) for j in todo], chunksize=4))
        keep.write_bytes(pickle.dumps(got, protocol=5))
    print(P.name, len(todo), "new,", len(got), "strokes and bars,", f"{sum(len(x) for x in got.values()) / RATE:.0f} s")
    for seed, (s, notes) in plans.items():
        bus = race(P, s, notes, got, True)
        for title, a, b in (("start", 8, 20), ("rolling", 24, 34), ("wheel", 52, 66), ("chase", 74, 90), ("last", 130, 153)):
            print(f"   {seed} {title:8s}" + " ".join(f"{k} {20 * np.log10(np.sqrt((x[int(a * RATE): int(b * RATE)] ** 2).mean()) + 1e-6):6.1f}" for k, x in bus.items()))
        sf.write(folder / f"race-{P.name}-{seed}.wav", race(P, s, notes, got), 32000)
        (folder / f"race-{P.name}-{seed}.txt").write_text("\n".join(f"{a:6.1f} s  heat {h:.1f}  {w}" for a, h, w in sorted(s["log"], key=lambda v: v[0])) + "\n")


if __name__ == "__main__":
    import band         # As a module, so that there is one Hit and one Phrase and not two
    band.main()
