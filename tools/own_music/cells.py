"""One race cut the way the game can afford it, and played with no more than the game can do. cells.py OUT_FOLDER motor|diesel [--dry]

    cell    TWO bars played in one go, for every level of heat: guitars with the picks in one recording, bass and drums in another, the bass making room for the kick.
            The game may come in and leave at any half bar
    line    two bars of the tune, played in one go, with its echo to the end. An evening needs about 30 of them; their order is new every time
    sky     the wide chord with the air in it, once for each level of heat; air alone while overturned
    crash, hum, fall, hit   one each

band.py puts a room, an equalizer, a tape and a limiter over the finished race, and small.py did too. The game has none of these: here they are in the recordings
(the room of a cell as if the same bars had come before it), and every recording goes through the ADPCM of the pack. What is left to do while driving is what
`play` does: add up, turn up and down (the guitars step back for the tune, the sky for the kick), let go; one low filter for the moment after the car is put back on its wheels; and no sample above full scale.

Heard in blind comparisons with the approved race: bar by bar was worse (1842922b); a tune from single notes over guitars that stay where they are was worse too (16e17ade)."""
from __future__ import annotations

import os
import pickle
import sys
from multiprocessing import get_context
from pathlib import Path

import numpy as np
from scipy import signal

import band
import grind
import idioms
from band import END, RATE, compose, layers_of, place
from endless import EARLY
from live import ramp
from small import BYTES
from tone import db, eq, room, tame, tape

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import build_procedural_music as pack       # noqa: E402  The encoder of the pack

LAST, LINE, WIDE = 0.5, 1.8, 0.8                            # Seconds a cell, a line and the sky need to let go. Echo and room of the tune are only 13 dB down after 0.8 s, 32 after 1.8
TOP = float(os.environ.get("TOP", 15))                      # dB from the loudness of a recording to its peaks
STEPS = np.array([7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337,
    371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845,
    8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767])


def coded(x):
    """48 kHz float to what the console hears: 32 kHz, encoded for the pack and decoded again."""
    return coded32(signal.resample_poly(x, 2, 3, axis=0))


def coded32(y):
    return decoded(pack.encode(np.pad(y, ((0, -len(y) % 64), (0, 0)))))


def decoded(data):
    b = np.frombuffer(data, np.uint8).reshape(-1, 72)
    out = np.empty((len(b), 64, 2), np.int32)
    for c in range(2):
        h = b[:, c * 4: c * 4 + 4].astype(np.int32)
        now, at = (h[:, 0] | h[:, 1] << 8).astype(np.int16).astype(np.int32), h[:, 2]
        data = b[:, 8:].reshape(-1, 8, 2, 4)[:, :, c].reshape(-1, 32)
        for i in range(64):
            v = (data[:, i // 2] >> (4 * (i % 2)) & 15).astype(np.int32)
            s = STEPS[at]
            d = (s >> 3) + (s >> 2) * (v & 1) + (s >> 1) * (v >> 1 & 1) + s * (v >> 2 & 1)
            now = np.clip(now + np.where(v & 8, -d, d), -32768, 32767)
            at = np.clip(at + np.array([-1, -1, -1, -1, 2, 4, 6, 8])[v & 7], 0, 88)
            out[:, i, c] = now
    return (out.reshape(-1, 2) / 32768).astype(np.float32)


# --- What sounds when -----------------------------------------------------------------------------------------------------


def score(P, s, notes):
    """The race as a list of (time of beat one, from, to, recording, gain, kind)."""
    line, out, tune = {}, [], []
    for t, x, a, b in s["phrases"]:
        layer = x.kind.rstrip("0123456789")
        if layer in ("riff", "stab", "bass", "drums", "ring"):
            for i in range(4):                              # Half bars
                u, v = max(a, t + i * P.bar / 2), min(b, t + (i + 1) * P.bar / 2)
                if v > u + 0.01:
                    line.setdefault((round(t, 6), layer in ("bass", "drums")), [{}, {}, {}, {}])[i][x.kind] = (x.text, round(x.gain, 1), u, v)
        elif layer == "hum":
            out.append((t, a, b, ("hum", x.text), x.gain, "hum"))
        else:
            tune.append([t, a, b, ("line", x.kind, x.text), x.gain, "tune"])
    for e in sorted(tune, key=lambda v: (v[3], v[0], v[1])):
        if out and out[-1][3] == e[3] and out[-1][0] == e[0] and abs(out[-1][2] - e[1]) < 0.02:
            out[-1][2] = e[2]                               # The next half bar goes on with it
        else:
            out.append(e)
    for (t, _), halves in line.items():
        last = None
        for c in halves:
            if c:
                p = ("cell", tuple((k, (x, g)) for k, (x, g, *_) in sorted(c.items())))
                u, v = min(x[2] for x in c.values()), max(x[3] for x in c.values())
                if last and last[3] == p and abs(last[2] - u) < 0.02:
                    last[2] = v
                else:
                    last = [t, u, v, p, 0.0, "cell"]
                    out.append(last)
            else:
                last = None
    for t, what, g, *_ in notes:
        out.append((t, t, t + 9, ("crash", "crash"), g + 16 * np.log10(band.FORCE[int(what[1].split("/")[1])]), "crash"))
    return sorted(out, key=lambda v: v[0])


def whole(P, s, notes):
    chords = {c for *_, c in s["beds"]}
    return {e[3] for e in score(P, s, notes)} | {("sky", k, c) for k in "0123" for c in chords} | {("once", "fall", s["tonic"]), ("once", "hit", s["tonic"])}


# --- One recording --------------------------------------------------------------------------------------------------------


def stem(job):
    """One player for two bars, dry. The same bars are needed in several cells and recorded once."""
    word, (kind, c) = job
    P = idioms.ALL[word]
    if kind in ("crash", "layer") or kind == "hum" and isinstance(c, tuple):
        return job[1], band.blow(P, "crash", 3, 0) if kind == "crash" else band.stroke((word, *c))[1]
    return job[1], band.stroke((word, kind, c))[1]          # The takes of the approved race


def stems_of(p):
    if p[0] == "cell":
        return {(k, c) for k, (c, _) in p[1]}
    if p[0] == "line":
        return {p[1:]}
    if p[0] == "sky":
        return {("layer", ("air@cath", p[2]))} | ({("layer", (f"sky{p[1]}@cath", p[2]))} if p[1] != "0" else set())
    if p[0] == "once":
        return {("layer", (f"{p[1]}@cath", p[2]))}
    return {("hum", p)} if p[0] == "hum" else {("crash", ())}


def finish(y, wet, space):
    """What live.mix does to the whole race, done to one recording."""
    y = y + room(wet, "track", 1.2, bright=1800)[: len(y)] * 0.05
    y = y + room(eq(wet, ("high", 180)), "plain", 4.5, 0.04, 2600, early=0.2)[: len(y)] * space
    return eq(y, ("high", 32), ("bell", 125, 0.8, 1.5), ("highshelf", 5000, 0.7, 2.0)) * 0.62


def record(P, p, dry):
    bar, pre = P.bar, int(EARLY * RATE)
    if p[0] == "cell":
        n, m = int((EARLY + 2 * bar + LAST) * RATE), int(round(2 * bar * RATE))
        out = np.zeros((n, 2), np.float32)
        low = np.ones(n, np.float32)
        for t in kicks(p):
            a = pre + int(t * P.bar / 48 * RATE)
            low[a:] = np.minimum(low[a:], 1 - 0.38 * np.exp(-np.arange(n - a) / (0.05 * RATE)))
        for k, (c, g) in p[1]:
            x = dry[k, c][:n] * db(g)
            out[: len(x)] += x * low[: len(x), None] if k.startswith("bass") else x
        again = np.zeros((m * 2 + n, 2), np.float32)        # The room has heard these bars twice already
        for i in range(3):
            again[i * m: i * m + n] += out
        wet = finish(np.zeros_like(again), again, P.space)[2 * m:]
        wet[:pre] *= np.linspace(0, 1, pre)[:, None]
        k = pre + m
        wet[k:] *= np.clip(1 - np.arange(n - k) / (0.06 * RATE), 0, 1)[:, None]
        out = eq(out, ("high", 32), ("bell", 125, 0.8, 1.5), ("highshelf", 5000, 0.7, 2.0)) * 0.62 + wet
        out = tame(tape(out, 2), TOP)
        out[k:] *= (np.linspace(1, 0, n - k)[:, None]) ** 1.5
        return out
    if p[0] == "sky":
        air = dry["layer", ("air@cath", p[2])]
        x = air * db((4.0, -0.5, -2.0, -3.5)[int(p[1])])
        if p[1] != "0":
            y = dry["layer", (f"sky{p[1]}@cath", p[2])]
            x = np.pad(x, ((0, max(0, len(y) - len(x))), (0, 0)))
            x[: len(y)] += y
        x = x[: int((EARLY + 2 * bar + WIDE) * RATE)].copy()
        return tape(finish(x, x, P.space), 2)
    x = dry[next(iter(stems_of(p)))]
    if p[0] == "line":
        x = x[: int((EARLY + 2 * bar + LINE) * RATE)]
    x = tape(finish(x, x, P.space), 2)
    k = int(0.3 * RATE)
    x[-k:] *= np.linspace(1, 0, k)[:, None]
    return x


def kicks(p):
    if p[0] == "block":                                     # racepack.py
        return [int(w.split(":")[0]) + 24 * o for kind, text, _, o in p[2] if kind.startswith("drums") for w in text.split() if ":kick:" in w]
    return [int(t) for k, (c, _) in p[1] if k.startswith("drums") for t, d, _ in (w.split(":") for w in c.split()) if d == "kick"]


# --- What the game would do -----------------------------------------------------------------------------------------------


def approved_sky(s, p, small, n, sound, bed):
    heat = {k: ramp(small(v.points), n)[::320] for k, v in p["voices"].items() if k != "air"}
    level = np.array([max((k[3] for k in heat if heat[k][i] > 0.5), default="0") for i in range(len(next(iter(heat.values()))))])
    for t, d, c in s["beds"]:                               # The level of the sky: another recording of the same chord, faded into
        i, j = max(0, int(t * 100)), min(len(level), int((t + d) * 100))
        cuts = [i] + [k for k in range(i + 1, j) if level[k] != level[k - 1]] + [j]
        for a, b in zip(cuts, cuts[1:]):
            if b > a:
                sound(bed, t, t if a == i else a / 100, b / 100, ("sky", str(level[a]), c), 0.0, WIDE, 0.004 if a == i else 0.8)


def play(P, s, notes, got, rate=32000):
    n = int(END * rate)
    pre, (song, near, bed) = int(EARLY * rate), np.zeros((3, n, 2), np.float32)
    under = np.zeros(int(END * 100))
    dip, count = np.ones(n, np.float32), []
    shape = 1 - 0.38 * np.exp(-np.arange(int(0.16 * rate)) / (0.05 * rate)).astype(np.float32)

    def sound(out, t, a, b, p, g, let, soft=0.004):
        """A recording whose beat one is at t, heard from a to b."""
        x = got[p]
        i, j = max(0, int((a - t) * rate) + (pre if a > t + 0.01 else 0)), min(len(x), pre + int((b - t + let) * rate))
        if j <= i:
            return
        x = x[i:j].copy()
        k = min(len(x), int(soft * rate))
        x[:k] *= np.linspace(0, 1, k)[:, None]
        if j < len(got[p]):
            k = min(len(x), int(let * rate))
            x[-k:] *= np.linspace(1, 0, k)[:, None] ** 1.5
        at = int(round(t * rate)) - pre + i
        put_at(out, x, at, db(g))
        count.append((at / rate, (at + len(x)) / rate, p))

    for t, a, b, p, g, kind in score(P, s, notes) + s.get("extra", []):      # `extra`, `sky`, `once`, `shut`: an evening of racepack.py
        mid = b < t + 2 * P.bar - 0.05                      # Another level takes over inside the two bars
        guitars = kind == "cell" and p[0] == "cell" and any(k[:4] in ("riff", "stab", "ring") for k, _ in p[1])
        sound(near if guitars else song, t, a, b, p, g, dict(cell=0.06 if mid else LAST, tune=0.35 if mid else LINE, crash=0.3, hum=0.3)[kind])
        if kind == "tune":
            for w in p[2].split():
                m = t + float(w.split(":")[0]) * P.bar / 4
                if a <= m < b:
                    under[int(m * 100): int((m + 0.45) * 100)] = 1
        if kind == "cell":
            for c in kicks(p):
                k = int((t + c * P.bar / 48) * rate)
                if a - 0.01 <= k / rate < b and k < n:
                    m = min(len(shape), n - k)
                    dip[k: k + m] = np.minimum(dip[k: k + m], shape[:m])
    k = np.exp(-np.arange(40) / 12)
    soft = np.convolve(under, k / k.sum())[: len(under)]
    song += near * np.interp(np.arange(n) / rate, np.arange(len(soft)) / 100, 1 - 0.27 * soft).astype(np.float32)[:, None]
    points = [(0, 1.0)]
    for f, b in zip(s["falls"], s["backs"]):
        points += [(int(f * rate), 1.0), (int((f + 0.2) * rate), 0.0), (int(b * rate), 0.0), (int((b + 0.1) * rate), 1.0)]
    points += [(int((s["finish"] + 0.3) * rate), 1.0), (int((s["finish"] + 1.5) * rate), 0.0)]
    song *= ramp(points, n)[:, None]
    small = lambda points: [(int(a * rate / RATE), g) for a, g in points]
    if "sky" in s:
        p = s
        for t, a, b, level, c, up, let in s["sky"]:
            sound(bed, t, a, b, ("sky", level, c), 0.0, let, up)
    else:
        p = layers_of(P, s)
        p["shut"] = p["shut"].points
        approved_sky(s, p, small, n, sound, bed)
    bed *= (0.35 + 0.65 * dip)[:, None]
    w = ramp(small(p["shut"]), n)[:, None]
    out = song + bed
    dark = signal.sosfilt(np.vstack([signal.butter(2, f, fs=rate, output="sos") for f in (320, 420)]), out, axis=0)
    out = out * (1 - w) + dark * w
    for k, at in p["once"]:
        put_at(out, got["once", k, s["tonic"]][pre:], int(at * rate / RATE), 1.0)
        count.append((at / RATE, at / RATE + len(got["once", k, s["tonic"]]) / rate, ("once", k)))
    e = int(3.0 * rate)
    out[-e:] *= np.linspace(1, 0, e)[:, None]
    return out, count


def put_at(out, x, at, g):
    if at < 0:
        x, at = x[-at:], 0
    k = min(len(x), len(out) - at)
    if k > 0:
        out[at: at + k] += x[:k] * g


def main():
    import soundfile as sf
    folder, word = Path(sys.argv[1]), sys.argv[2]
    folder.mkdir(parents=True, exist_ok=True)
    P = grind.character(word)
    s = compose(P, f"{word} evening 1", set())
    notes = place(P, s, word)
    want = sorted(whole(P, s, notes), key=repr)
    jobs = set().union(*(stems_of(p) for p in want))
    keep = folder / f"{word}-stems.pickle"
    dry = pickle.loads(keep.read_bytes()) if keep.exists() else {}
    todo = sorted(jobs - set(dry), key=repr)
    print(len(want), "recordings from", len(jobs), "takes,", len(todo), "new", flush=True)
    if "--dry" in sys.argv:
        return
    if todo:
        with get_context("fork").Pool(4) as pool:
            dry.update(pool.imap_unordered(stem, [(word, j) for j in todo], chunksize=2))
        keep.write_bytes(pickle.dumps(dry, protocol=5))
    raw = {p: record(P, p, dry) for p in want}
    grid = signal.resample_poly
    full, _ = play(P, s, notes, {p: grid(x, 2, 3, axis=0).astype(np.float32) for p, x in raw.items()})
    g = 0.9 / np.abs(full).max()
    got = {p: coded(x * g) for p, x in raw.items()}
    out, count = play(P, s, notes, got)
    print(f"gain {20 * np.log10(g):.1f} dB, samples above full scale {(np.abs(out) > 1).sum()}")
    sf.write(folder / f"race-{word}-cells.wav", np.clip(out, -1, 1), 32000)
    t = np.arange(8, 154, 0.05)
    a, b = (np.array([c[i] for c in count]) for i in (0, 1))
    on = ((a[None] <= t[:, None]) & (t[:, None] < b[None])).sum(1)
    begin = ((a[None] >= t[:, None]) & (a[None] < t[:, None] + 1)).sum(1)
    print(f"at once mean {on.mean():.1f}, 95 % {np.percentile(on, 95):.0f}, most {on.max()}; begin in a second {begin.mean():.1f}, most {begin.max()}")
    size = {}
    for p, x in got.items():
        size.setdefault(p[0], [0, 0.0])
        size[p[0]][0] += 1
        size[p[0]][1] += len(x) / 32000 * 2 * BYTES / 2**20
    print(", ".join(f"{k} {n} ({m:.1f} MiB)" for k, (n, m) in size.items()), f"together {sum(m for _, m in size.values()):.1f} MiB")


if __name__ == "__main__":
    import cells
    cells.main()
