"""Race music that listens to the race: a trial of separate layers, mixed while a made-up race goes on.

    live.py DIRECTION OUT_FOLDER        (directions.py)  the layers, then the drive OUT_FOLDER/live-DIRECTION.wav and what happened when

A direction has one tempo, one root for every bar of its eight, and layers that all follow it; so any may be faded in or out at any beat.
    air         always there: a held sound                         drums0-3, bass1-3, guitar0-3    by heat, 0 calm to 3 wheel to wheel
    lead        last lap and final metres                          hit, fall, roll                 once: overtaken, overturned, before something big
Layers whose name ends in b are another version for the next time round. Only the rules in `Rules` know about the race; they see what the
game knows (place, metres to the next one, laps, on its roof) and nothing else, so they can move into the engine as they are."""
from __future__ import annotations

import sys
from dataclasses import dataclass
from multiprocessing import get_context
from pathlib import Path

import numpy as np
from scipy import signal

from play import RATE
from score import Room
from tone import db, eq, room, tame, tape

LEVEL = {"air": -30, "drums": (-29, -24.5, -19.5, -17), "bass": (-32, -24, -20.5, -19), "guitar": (-30, -25, -20.5, -17.5), "lead": -22, "hit": -18.5, "fall": -17, "roll": -17}


def loud(x):
    n = RATE // 10
    p = (x[: len(x) // n * n] ** 2).reshape(-1, n, x.shape[1]).mean((1, 2))
    return float(np.sqrt(p[p > p.max() * 1e-3].mean())) + 1e-9


def layer(job):
    """Eight bars that run into themselves; a one-off (hit, fall, roll) with its tail."""
    import directions
    P = directions.ALL[job[0]]
    c = P.clips[job[1]]
    x = c["make"](Room(P, job[1], P.bar * (c["bars"] + 1) + 3.0))
    a, n = round(P.bar * RATE), round(P.bar * c["bars"] * RATE)
    kind = job[1].rstrip("b")
    to = LEVEL[kind] if kind in LEVEL else LEVEL[kind[:-1]][int(kind[-1])]
    x = x * (db(to + c.get("gain", 0)) / loud(x[a: a + n]))
    if c["bars"] < 8:
        y = x[a:].copy()
        y[-RATE:] *= np.linspace(1, 0, RATE)[:, None] ** 2
        return job[1], y.astype(np.float32)
    y, k, e = x[a: a + n].copy(), int(2.0 * RATE), int(0.012 * RATE)
    tail = x[a + n: a + n + k]
    y[: len(tail)] += tail * np.linspace(1, 0, len(tail))[:, None] ** 2
    y[-e:] += x[a - e: a] * np.linspace(0, 1, e)[:, None]
    return job[1], y.astype(np.float32)


# --- The race ---------------------------------------------------------------------------------------------------------


@dataclass
class Seen:
    """What the game knows, ten times a second."""
    going: bool = False
    over: bool = False
    place: int = 6
    ahead: float = 200.0    # Metres to the next one in front; 999 when leading
    behind: float = 200.0
    roof: bool = False      # Overturned, or standing still after a crash
    lap: int = 1
    laps: int = 2
    left: float = 5000.0    # Metres to the finish


STORY = [  # second, place, metres ahead, metres behind, lap, what a viewer sees
    (0, 6, 60, 60, 1, "countdown"), (8, 6, 60, 60, 1, "go"), (14, 6, 90, 70, 1, "nobody near"), (30, 6, 85, 80, 1, "a rival comes into sight"),
    (40, 6, 28, 80, 1, "close behind"), (50, 6, 9, 60, 1, "wheel to wheel"), (60, 6, 6, 30, 1, ""), (60.1, 5, 40, 6, 1, "overtaken: 5th"),
    (66, 5, 45, 20, 1, ""), (66.1, 8, 60, 90, 1, "overturned"), (70.5, 8, 190, 90, 1, "back on the wheels, last: catching up"), (92, 8, 30, 90, 1, ""), (92.1, 7, 26, 20, 1, "7th"),
    (98, 7, 10, 40, 1, ""), (98.1, 3, 60, 14, 1, "through the pack: 3rd"), (106, 2, 40, 60, 1, ""), (106.1, 1, 999, 70, 1, "in front, alone"), (124, 1, 999, 110, 1, ""),
    (124.1, 1, 999, 100, 2, "last lap"), (138, 1, 999, 35, 2, "they are coming"), (146, 1, 999, 8, 2, "final metres"), (154, 1, 999, 5, 2, "finish")]
END = 163.0


def seen(t):
    s = Seen()
    T = [p[0] for p in STORY]
    i = max(0, int(np.searchsorted(T, t, "right")) - 1)
    a, b = STORY[i], STORY[min(i + 1, len(STORY) - 1)]
    f = 0 if b[0] <= a[0] else np.clip((t - a[0]) / (b[0] - a[0]), 0, 1)
    s.place, s.lap = a[1], a[4]
    s.ahead, s.behind = a[2] + (b[2] - a[2]) * f, a[3] + (b[3] - a[3]) * f
    s.going, s.over = 8 <= t < 154, t >= 154
    s.roof = 66.1 <= t < 70.5
    s.left = (154 - t) * 33
    return s


class Rules:
    """From what the game knows to a heat and to single events. Heat rises within a second or two and falls slowly."""

    def __init__(self):
        self.heat, self.was, self.chase, self.fell, self.out = 0.0, Seen(), 0.0, -99.0, 0.0

    def step(self, s, t, dt):
        events = []
        if s.roof and not self.was.roof:
            events.append("fall")
        if not s.roof and self.was.roof:
            self.chase, self.fell, self.heat = max(s.ahead, 60.0), t, 0.3     # From here on the music has to be earned back
        near = min(s.ahead, s.behind)
        want = 0.0
        if s.going:
            want = 1.0 + 1.3 * np.clip((60 - near) / 45, 0, 1) + 0.9 * np.clip((16 - near) / 8, 0, 1)
            if s.place == 1 and s.behind > 60:
                want = 0.8                              # Alone in front: wide and easy
            if self.chase:
                want = min(want, 3.0) if s.ahead < 30 else 0.7 + 1.7 * (1 - np.clip(s.ahead / self.chase, 0, 1)) ** 0.8
                if s.ahead < 30:
                    self.chase = 0.0
            self.out += dt                              # On the grid everybody is near: the first half minute stays calm all the same
            want *= 0.55 + 0.45 * np.clip((self.out - 6) / 18, 0, 1)
            if s.lap == s.laps:
                want = max(want, 1.9)
            if s.left < 500 and s.place <= 3:
                want = 3.0
        if s.roof or s.over:
            want = 0.0
        k = 1 - np.exp(-dt / (1.2 if want > self.heat else 4.0))
        self.heat += (want - self.heat) * k
        if s.roof:
            self.heat = 0.0
        if s.going and not s.roof:
            if s.lap > self.was.lap:
                events.append("roll")
                self.heat = max(self.heat, 2.1)         # After the roll the whole band is there at once
            elif s.place < self.was.place:
                events.append("hit")
        if s.over and not self.was.over:
            events.append("hit")
        self.was = s
        return self.heat, events


# --- The mixer --------------------------------------------------------------------------------------------------------


def ramp(points, n):
    """Gain as a line through (sample, value)."""
    p = sorted(points)
    return np.interp(np.arange(n), [a for a, _ in p], [v for _, v in p]).astype(np.float32)


class Voice:
    def __init__(self):
        self.g, self.points = 0.0, [(0, 0.0)]

    def to(self, at, value, seconds):
        if value == self.g:
            return
        at = max(at, 0)
        here = float(np.interp(at, [p for p, _ in self.points], [v for _, v in self.points]))
        self.points = [p for p in self.points if p[0] < at] + [(at, here)]      # Interrupted on its way: from where it is
        self.points.append((at + int(seconds * RATE), value))
        self.g = value


def plan(P, names, ones=("roll",), early=False):
    """What is heard when: a gain for every layer, the single events, and the heat ten times a second. `early`: the band of heat 0 plays
    from the countdown on, and a roll waits until the bar after it begins a new pair of bars."""
    beat = P.bar / 4
    rules = Rules()
    voices = {k: Voice() for k in names}
    heats = []
    shut, once, log, duck = Voice(), [], [], Voice()
    duck.g, duck.points = 1.0, [(0, 1.0)]
    level = {k: -1 if early else 0 for k in ("drums", "bass", "guitar", "sky")}
    muted = 2.0 if early else -1.0
    dt, t, spoken = 0.1, 0.0, ""
    pending = []
    while t < END - 1:
        s = seen(t)
        heat, events = rules.step(s, t, dt)
        heats.append(heat)
        now = int(t * RATE)
        grid = lambda every: int(np.ceil(t / every - 1e-6) * every * RATE)     # The next beat, bar ...
        turn_ = int(t / (8 * P.bar)) % 2
        story = next((x[5] for x in reversed(STORY) if x[0] <= t and x[5]), "")
        if story != spoken:
            log.append((t, heat, story))
            spoken = story
        for e in events:
            if e == "fall":
                once.append(("fall", now))
                for v in voices.values():
                    v.to(now, 0.0, 0.18)
                shut.to(now, 1.0, 0.25)
                level = {k: -1 for k in level}
                muted = t + 1.0
            elif e == "roll" and "roll" in ones:
                bar = grid(P.bar)
                if early and round(bar / RATE / P.bar) % 2 == 0:
                    bar += int(P.bar * RATE)
                once.append(("roll", bar))
                for k, v in voices.items():
                    if k.startswith("drums"):
                        v.to(bar, 0.0, 0.03)
                level["drums"] = -1
                pending.append((bar / RATE + P.bar - 0.05, "last"))
                muted = max(muted, bar / RATE + P.bar - 0.15)
            elif e == "hit":
                at = grid(beat)
                once.append(("hit", at))
                duck.to(at - 1, 0.5, 0.02)
                duck.to(at + int(0.3 * RATE), 1.0, 0.5)
        if not s.roof and shut.g > 0:
            shut.to(now, 0.0, 2.5)
        if s.over and muted < 1e6:
            at = grid(beat)
            for k, v in voices.items():
                if k != "air":
                    v.to(at, 0.0, 0.08 if not k.startswith("guitar") else 0.25)
            muted = 1e9
        # The air is louder the less there is in front of it
        if "air" in voices and int(t / dt) % 5 == 0:
            voices["air"].to(now, round(float(db(4.0 if s.roof or s.over else 1.5 - 2.0 * min(heat, 3))), 2), 0.45)
        if t >= muted and int(t / dt) % 2 == 0:
            # Each part has its own threshold, so that they come one after the other: bass, drums, guitar
            for part, first, every in (("sky", 0.4, 4), ("bass", 0.45, 2), ("drums", 0.65 if s.going else 1.0, 2), ("guitar", 0.85, 4)):
                if not any(k.startswith(part) for k in voices):
                    continue
                have = level[part]
                want = have
                up, down = heat + (1 - first), heat + (1 - first) + 0.35
                if up >= have + 1:
                    want = int(min(3, np.floor(up)))
                elif down < have:
                    want = int(max(0, np.floor(down)))
                if have < 0:
                    want = int(np.clip(np.floor(up), 0, 3))
                name = f"{part}{want}"
                if name + "b" in voices and turn_:
                    name += "b"
                on = [k for k, v in voices.items() if k.startswith(part) and v.g > 0]
                if on != [name] and (want != have or name.rstrip("b") in [o.rstrip("b") for o in on]) or have < 0:
                    at = grid(beat * every)
                    for k in on:
                        if k != name:
                            voices[k].to(at, 0.0, 2.0 if part == "sky" else 0.06 if want > have or name[:-1] == k or k[:-1] == name else 1.2)
                    if name in voices:
                        voices[name].to(at - int(0.004 * RATE), 1.0, 1.2 if part == "sky" else 0.004 if have >= 0 and want >= have else 0.5)
                    if want != have:
                        log.append((at / RATE, heat, f"   {name if name in voices else part + ' out'}"))
                    level[part] = want
        for when, what in list(pending):
            if t >= when:
                pending.remove((when, what))
        if "lead" in voices:
            on = 1.0 if (s.lap == s.laps and s.going and heat > 2.1) else 0.0
            if on != voices["lead"].g:
                voices["lead"].to(grid(P.bar), on, 0.02 if on else 0.4)
        t += dt
    return dict(voices=voices, duck=duck, shut=shut, once=once, log=log, heats=np.array(heats))


def play(P, clips):
    p = plan(P, [k for k in clips if P.clips[k]["bars"] >= 8], clips)
    n = int(END * RATE)

    def stem(k):
        return clips[k][np.resize(np.arange(len(clips[k])), n)]
    return mix(p, stem, lambda k, at: clips[k]), p["log"]


def mix(p, stem, one, more=None, space=0.0):
    """Everything together. stem(name): the whole race of one layer; one(name, sample): a single event; `more`: what follows the band."""
    n = int(END * RATE)
    voices, duck, shut, once = p["voices"], p["duck"], p["shut"], p["once"]
    out, rest = np.zeros((n, 2), np.float32), np.zeros((n, 2), np.float32)
    for k, v in voices.items():
        if len(v.points) > 1:
            (rest if k == "air" else out)[:] += stem(k) * ramp(v.points, n)[:, None]
    if more is not None:
        out += more
    out *= ramp(duck.points, n)[:, None]
    for k, at in once:
        x = one(k, at)[: n - at]
        rest[at: at + len(x)] += x
    # Overturned: what is left of the band is behind a wall
    w = ramp(shut.points, n)[:, None]
    out = out * (1 - w) + eq(out, ("low", 320), ("low", 420)) * w
    y = out + rest
    y = y + room(y, "track", 1.2, bright=1800) * 0.05
    if space:
        y = y + room(eq(y, ("high", 180)), "plain", 4.5, 0.04, 2600, early=0.2) * space
    y = eq(y, ("high", 32), ("bell", 125, 0.8, 1.5), ("highshelf", 5000, 0.7, 2.0))
    y = tame(tape(y * 0.62, 2), 15)                       # Gently: the way from calm to hectic is the point
    e = int(3.0 * RATE)
    y[-e:] *= np.linspace(1, 0, e)[:, None]
    y = signal.resample_poly(y, 2, 3, axis=0)
    return y * (0.94 / np.abs(y).max())


def main():
    import soundfile as sf
    import directions
    name, folder = sys.argv[1], Path(sys.argv[2])
    P = directions.ALL[name]
    folder.mkdir(parents=True, exist_ok=True)
    only = sys.argv[3].split(",") if len(sys.argv) > 3 else None
    keep = folder / f"{name}.npz"
    clips = dict(np.load(keep)) if only and keep.exists() else {}
    jobs = [(name, k) for k in P.clips if not only or k in only or k not in clips]
    with get_context("fork").Pool(4, maxtasksperchild=2) as pool:
        clips.update(pool.map(layer, jobs, chunksize=1))
    np.savez(keep, **clips)
    y, log = play(P, clips)
    sf.write(folder / f"live-{name}.wav", y, 32000)
    (folder / f"live-{name}.txt").write_text("\n".join(f"{a:6.1f} s  heat {h:.1f}  {w}" for a, h, w in sorted(log, key=lambda v: v[0])) + "\n")


if __name__ == "__main__":
    main()
