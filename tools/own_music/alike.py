"""Is a clip too close to one of the two songs of the game?   alike.py DIRECTION SONG.wav [SONG.wav ...] [+CLIP ...]
(live:NAME for one of directions.py)

Two searches, each of them over the whole of both songs, over all twelve keys and over 0.7 to 1.4 times the tempo:

  tune    The notes as they stand in the score, two bars at a time from every bar on, are laid over the spectrum of the song. How much of the
          sound of the song lies on those notes, against the notes around them?
  chords  The whole clip, by the twelve notes of the scale, against every place of the song: is it the same row of chords?

A number alone says nothing, as two pieces in one scale always share notes. So each search is run again with the same notes in
another order (chance; see `shuffled`), and with lines that are taken from the song itself (a copy). 0 = as near as chance, 1 = a copy.
`unsure`: lines with so few notes that a copy would not stand out either; the number is only how far they lie above their shuffles.
Reads the songs only to measure; nothing of them is written anywhere."""
import importlib
import sys
from concurrent.futures import ProcessPoolExecutor

import librosa
import numpy as np
import soundfile as sf
from scipy import signal

R, HOP = 22050, 512
FPS = R / HOP
LOW, KEYS = 28, 60          # e1 to d#6
TEMPI = np.geomspace(0.7, 1.42, 15)


def salience(x):
    """Frames x keys: what stands out of its neighbourhood, evened out over time."""
    c = np.abs(librosa.cqt(librosa.effects.harmonic(x, margin=2), sr=R, hop_length=HOP, fmin=librosa.midi_to_hz(LOW), n_bins=KEYS))
    c = librosa.amplitude_to_db(c, ref=np.max, top_db=70) + 70
    c = np.maximum(0, c - signal.medfilt2d(c, (9, 1)))
    c /= np.sqrt((c ** 2).mean(0, keepdims=True)) + 3
    return c.T.astype(np.float32)


def piece(name):
    if name.startswith("live:"):
        from types import SimpleNamespace
        return SimpleNamespace(P=importlib.import_module("directions").ALL[name[5:]])
    return importlib.import_module(name)


def load(p):
    x, r = sf.read(p, dtype="float32", always_2d=True)
    return librosa.resample(x.mean(1), orig_sr=r, target_sr=R)


def tune(song, line):
    """line: (seconds, key, seconds long). The best place in the song: mean salience on the notes, less that of all keys."""
    best = -9.0
    n = len(song)
    base = np.cumsum(np.vstack([np.zeros((1, KEYS), np.float32), song]), 0)
    base = np.asfortranarray(base)               # One key after the other in memory: neighbouring shifts are read at once
    keys = np.array([k for _, k, _ in line]) - LOW
    shifts = [d for d in range(-7, 8) if keys.min() + d >= 0 and keys.max() + d < KEYS]
    if not shifts:
        return best
    first, count = shifts[0], shifts[-1] - shifts[0] + 1
    for t in TEMPI:
        a = np.array([int(s * t * FPS) for s, _, _ in line])
        d = np.array([max(3, int(min(l, 0.6) * t * FPS)) for _, _, l in line])
        end = int((a + d).max())
        most = len(range(0, n - end - 1, 2))
        if most <= 0:
            continue
        hit = np.zeros((most, count), np.float32, order="F")
        for i, j, k in zip(a, d, keys):
            c = slice(k + first, k + first + count)
            hit += (base[i + j: i + j + 2 * most: 2, c] - base[i: i + 2 * most: 2, c]) / np.float32(j)
        best = max(best, float(hit.max()) / len(line))
    return best


def chroma(s):
    c = np.zeros((len(s), 12), np.float32)
    for k in range(KEYS):
        c[:, (LOW + k) % 12] += s[:, k]
    m = len(c) // 8
    c = c[: m * 8].reshape(m, 8, 12).mean(1)
    c -= c.mean(1, keepdims=True)
    return c / (np.linalg.norm(c, axis=1, keepdims=True) + 1e-6)


def chords(song, part):
    best = -9.0
    for t in TEMPI:
        n = int(len(part) * t)
        p = part[np.minimum((np.arange(n) / t).astype(int), len(part) - 1)]
        for shift in range(12):
            q = np.roll(p, shift, 1)
            s = sum(np.correlate(song[:, k], q[:, k], "valid") for k in range(12)) / n
            best = max(best, float(s.max()))
    return best


def taken(song, line, r):
    """The rhythm of the line with the tune of the song at some place: what a copy would look like."""
    span = max(a + l for a, _, l in line)
    at = r.uniform(5, len(song) / FPS - span - 5)
    out = []
    for a, _, l in line:
        i = int((at + a) * FPS)
        seen = song[i: i + max(3, int(min(l, 0.6) * FPS))].mean(0)
        out.append((a, int(np.argmax(seen)) + LOW, l))
    return out


SONGS = []


def begin(songs):
    SONGS.extend(songs)


def shuffled(line, r):
    """The same notes in another order. Strokes that stay on one key move together: a line keeps its runs and its main note, as those
    of the songs do. Tried with lines made by dice and with passages read off the songs: this way 1 of 32 and 16 of 16 stand out;
    with every stroke moved alone 12 of 32, with only the pitches of the runs changed 11 of 32."""
    runs = [[line[0]]]
    for n in line[1:]:
        if n[1] == runs[-1][-1][1]:
            runs[-1].append(n)
        else:
            runs.append([n])
    keys = [n[1] for i in r.permutation(len(runs)) for n in runs[i]]
    return [(a, k, l) for (a, _, l), k in zip(line, keys)]


def one(job):
    name, line, part = job
    r = np.random.default_rng(1)
    t = max(tune(s, line) for s in SONGS) if line else None
    c = max(chords(chroma(s), part) for s in SONGS) if part is not None else None
    mixed, copied = [], []
    if line:
        for i in range(8):
            song = SONGS[i % len(SONGS)]
            copied.append(tune(song, taken(song, line, r)))
            mixed.append(max(tune(s, shuffled(line, r)) for s in SONGS))
    turned = []
    if part is not None:
        bars = np.array_split(part, 8)
        for _ in range(3):
            order = r.permutation(8)
            turned.append(max(chords(chroma(s), np.concatenate([bars[i] for i in order])) for s in SONGS))
    if part is not None:
        song = SONGS[0]
        i = int(r.uniform(0.1, 0.7) * len(song))
        copied_c = chords(chroma(song), chroma(song[i: i + len(part) * 8]))
    return name, t, mixed, copied, c, turned, copied_c if part is not None else None


def read(p):
    return salience(load(p))


def lines_of(name):
    """What is played in a clip, two bars at a time, and its chords."""
    import score
    d = piece(sys.argv[1])
    beat = 60 / d.P.bpm
    lines, plain = [], score.notes      # Every string part that is played; drones drop out below
    score.notes = lambda text, p, **k: lines.append(plain(text, p, **k)) or plain(text, p, **k)
    x = d.P.sound(name).mean(1)
    score.notes = plain
    lines = [[(n.beat, n.key, n.length) for n in line] for line in lines]
    bars = d.P.clips[name]["bars"]
    s = salience(librosa.resample(x, orig_sr=48000, target_sr=R))
    a = int(score.PRE * FPS)
    part = chroma(s[a: a + int(bars * 4 * beat * FPS)])
    out = []
    for bar in range(bars - 1):      # From every bar on, two bars
        for j, line in enumerate(lines):
            def cut(n_bars):
                return sorted({(round((t - bar * 4) * beat, 3), k, l * beat) for t, k, l in line if -0.01 <= t - bar * 4 < n_bars * 4 - 0.01})
            got = cut(2)
            if len(got) < 8:
                got = cut(4) if bar % 4 == 0 else []
            if len({k for _, k, _ in got}) < 3:
                got = []   # One or two notes are no tune
            first = bar == 0 and j == 0
            if got or first:
                out.append((f"{name} bar {bar + 1}{'abcdefghijklmnopqrst'[j]}", got, part if first else None))
    return out


def main():
    import score
    d = piece(sys.argv[1])
    only = [a[1:] for a in sys.argv if a.startswith("+")]
    names = [n for n, about in d.P.clips.items() if about["layer"] != score.DRUMS and (not only or n in only)]
    with ProcessPoolExecutor(4) as ex:
        songs = ex.map(read, [p for p in sys.argv[2:] if not p.startswith("+")])
        found = [j for c in ex.map(lines_of, names) for j in c]
        songs = list(songs)
    jobs, known = [], set()     # Two guitars with one line, or a line that comes back: once is enough
    for n, got, part in found:
        same = tuple((round(a - got[0][0], 2), k) for a, k, _ in got)
        if same in known:
            got = []
        known.add(same)
        if got or part is not None:
            jobs.append((n, got, part))
    with ProcessPoolExecutor(4, initializer=begin, initargs=(songs,)) as ex:
        res = list(ex.map(one, jobs))
    tunes, open_ = [], []
    for n, t, m, cp, *_ in res:
        if t is None:
            continue
        mark = " (above every shuffle)" if t > max(m) else ""
        if np.mean(cp) - np.mean(m) < 0.1:      # Too few notes: even a copy would not stand out
            open_.append((t - np.mean(m), n + mark))
        else:
            tunes.append(((t - np.mean(m)) / max(0.3, np.mean(cp) - np.mean(m)), n + mark))
    tunes.sort(reverse=True)
    open_.sort(reverse=True)
    rows = sorted(((c - np.mean(m)) / (cp - np.mean(m)), n) for n, _, _, _, c, m, cp in res if c is not None)[::-1]
    print(f"{sys.argv[1]}  (0 = chance, 1 = a copy)")
    for what, q in (("tune", tunes), ("chords", rows), ("unsure", open_)):
        if not q:
            print(f"  {what:7s} nothing to compare")
            continue
        print(f"  {what:7s} mean {np.mean([v for v, _ in q]):5.2f} of {len(q)}; nearest:", ", ".join(f"{n} {v:.2f}" for v, n in q[:8]))


if __name__ == "__main__":
    main()
