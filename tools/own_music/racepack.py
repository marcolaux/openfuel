"""The race music as a pack for the game (include/fuelgx/race_music.h). 
    racepack.py motor|diesel|longroad FOLDER_FOR_TAKES --pack OUT.pack EVENINGS LINES        everything
    racepack.py WORD - --stock LINES EVENINGS                               how much variety a stock leaves
    racepack.py WORD PACK --check OUT.wav                                   its first evening in the made-up race, from the sounds in the pack: the
                                                                                    reference for tools/race_pack_render.cpp PACK X.wav --evening 0
    racepack.py WORD - --count                                              what evenings would need without one

The game does not compose. Here some hundred evenings are written down, each for all three levels of heat at once, with a fixed stock of lines for the tune;
the game goes through one of them and follows the heat from half bar to half bar. An evening has eight forms of 32 bars: the first (the riff alone at the
beginning), six for the middle, and one for the last lap, which brings back the tune of the first. A form has sixteen slots of two bars."""
from __future__ import annotations

import os
import struct
import sys
import time
import zlib
from collections import Counter
from dataclasses import dataclass, field
from multiprocessing import get_context
from pathlib import Path

import numpy as np
from scipy import signal

import cells
import grind
import live
from band import RATE, Composer, Phrase, in_one_go, watch
from endless import EARLY, Tone
from live import Voice
from tone import db, tame, tape

encoder = cells.pack

MIDDLE = 6
LEVELS = (1, 2, 3)


@dataclass
class Slot:
    chord: str
    guitars: dict = field(default_factory=dict)     # level -> what cells.py calls a cell
    rhythm: dict = field(default_factory=dict)
    lines: dict = field(default_factory=dict)       # level -> [(line, dB)]
    tune: tuple = ()
    bass: tuple = None                              # Level 2 without its drums, for the half bar in which the drummer leads into level 3


def cell(phrases, *kinds):
    got = tuple(sorted((x.kind, (x.text, round(x.gain, 1))) for x in phrases if x.kind.rstrip("0123456789") in kinds))
    return ("cell", got) if got else None


def sung(P, w, who, tune, c, lead, place, final):
    """The tune of one slot for every level, as band.compose writes it."""
    out = {}
    for v in tune:
        b = v.beat % 8
        late = P.late_eighth - 0.5 if b % 1 else 0.0
        for level in LEVELS:
            if level == 1 and b >= 5 and v.length < 1.5 and place % 2 == 1:
                continue
            for voice, shift, g in lead[level]:
                if voice in P.finale and not final:
                    continue
                parts = [(v.key + shift, g)]
                if final and level > 1 and v.length >= 1 and voice not in P.finale:
                    parts.append((who.second(v.key, c) + shift, g - 5))
                for key, g_ in parts:
                    out.setdefault((voice, level, g_), []).append((b + late, key, v.length - late, v.strength))
    lines = {n: [] for n in LEVELS}
    for (voice, level, g), line in out.items():
        if np.average([x[1] for x in line], weights=[x[2] for x in line]) > P.deep.get(voice, 128):
            line = [(b, k - 12, n, s) for b, k, n, s in line]
        lines[level].append((("line", voice, w.howl(line) if voice in P.finale else w.sing(line)), round(g + P.sung, 1)))
    return lines


def bare(tune, i):
    """The notes of one slot, without what the strength of a single stroke adds."""
    return tuple((round(v.beat - 8 * i, 2), v.key, round(v.length, 2), round(v.strength, 2)) for v in tune if 8 * i <= v.beat < 8 * i + 8)


def far(a, b):
    """How different two lines are: notes that are missing, moved, higher or lower."""
    return 3.0 * abs(len(a) - len(b)) + sum(min(2.0 * abs(t - u) + 0.5 * abs(p - q) + 0.3 * abs(m - n) for u, q, n, _ in b) for t, p, m, _ in a)


class Evening:
    """Writes one evening. `stock`: (chord, whether it ends the tune, whether it is the last lap) -> lines; then the tune goes as the composer wants,
    but every line of it is the nearest one of the stock."""

    def __init__(self, P, seed, stock=None):
        self.P, self.stock, self.kept = P, stock, Counter()
        self.who = Composer(P, seed, set(), hook=True)
        self.who.head = P.head
        self.w = P.idiom(P, np.random.default_rng(zlib.crc32(f"{P.name} rhythm {seed}".encode())))
        self.w.countdown(P.plain[0][0], 1)                  # Knows where home is
        self.rng = np.random.default_rng(zlib.crc32(f"{P.name} stock {seed}".encode()))
        self.sung = Counter()                               # Lines of this evening: another one is a little better

    def nearest(self, key, line, last):
        if not line or self.stock is None:
            return line
        def cost(x):
            jump = abs(x[0][1] - last[-1][1]) if last else 0
            return far(line, x) + (6 if x == last else 0) + 0.8 * self.sung[x] + 0.4 * max(0, jump - 7) + self.rng.uniform(0, 1.5)
        return min(self.stock[key], key=cost)

    def form(self, first=False, final=False):
        P, w, who = self.P, self.w, self.who
        who.phrase = 0
        if final:
            who.recall = who.old[0]
        w.form(first or final)
        lead = {v: w.pick(x) for v, x in P.leads.items()}
        out, last = [], None
        for _ in range(4):
            c, tune, place = who.next()
            if place in getattr(w, "rest", ()) and not final:
                tune = []
            if hasattr(w, "thin"):
                tune = w.thin(tune, place)
            for i in range(4):
                key = c[i], place == 3 and i == 3, final
                line = self.nearest(key, bare(tune, i), last)
                last = line or last
                self.sung[line] += 1
                self.kept[key, line] += bool(line)
                s = Slot(c[i], lines=sung(P, w, who, [Tone(b, k, n, v) for b, k, n, v in line], c[i], lead, place, final))
                s.tune = line
                for level in LEVELS:
                    parts = in_one_go(w.write(c[i], c[(i + 1) % 4], i, place, level, 1.0, i == 3), level)
                    s.guitars[level], s.rhythm[level] = cell(parts, "riff", "stab", "ring"), cell(parts, "bass", "drums")
                    if level == 2:
                        s.bass = cell(parts, "bass")
                out.append(s)
        return out

    def write(self):
        return [self.form(first=True), *(self.form() for _ in range(MIDDLE)), self.form(final=True)]


def written(job):
    word, seed, stock = job
    x = Evening(grind.character(word), f"{word} {seed}", stock)
    return x.write(), x.kept


def chosen(P, evenings, size, last=0.25):
    """The stock: for every chord the lines the composer likes best, as many as `size` recordings allow; a part of them for the last lap."""
    n = {}
    for forms, kept in evenings:
        for (key, line), k in kept.items():
            n.setdefault(key, Counter())[line] += k
    probe = Evening(P, "probe")
    leads = [{1: a, 2: b, 3: c} for a in P.leads[1] for b in P.leads[2] for c in P.leads[3]]

    def needs(key, line):
        out = set()
        for lead in leads:
            for place in (1, 2):
                for v in sung(P, probe.w, probe.who, [Tone(*x) for x in line], key[0], lead, place, key[2]).values():
                    out |= {x for x, _ in v}
        return out
    stock, have = {k: [] for k in n}, set()
    for final, limit in ((True, size * last), (False, size)):
        todo = {k: [x for x, _ in v.most_common()] for k, v in n.items() if k[2] == final}
        share = {k: sum(n[k].values()) ** 0.7 for k in todo}
        while any(todo.values()):
            k = min((k for k in todo if todo[k]), key=lambda k: len(stock[k]) / share[k])
            x = todo[k].pop(0)
            more = needs(k, x) - have
            if len(have) + len(more) > limit and len(stock[k]) >= 3:
                if all(len(stock[q]) >= 3 or not todo[q] for q in todo):
                    break
                continue
            stock[k].append(x)
            have |= more
    return stock, have


def recordings(evenings):
    """Everything the slots need, by kind, with the number of times it is written."""
    n = {k: Counter() for k in ("guitars", "rhythm", "bass", "line", "sky")}
    for s in (s for e in evenings for f in e for s in f):
        n["sky"][s.chord] += 1
        n["bass"][s.bass] += 1
        for level in LEVELS:
            n["guitars"][s.guitars[level]] += 1
            n["rhythm"][s.rhythm[level]] += 1
            n["line"].update(x for x, _ in s.lines[level])
    return n


# --- One evening as the game plays it, worked out here once more: what the player in C++ is measured against ---------------


def race(P, evening):
    """The made-up race of live.py with a written evening: what cells.play needs. The same decisions as RaceMusicPlayer::PlanHalfBar."""
    heats, events, _ = watch()
    bar = 240 / P.bpm
    half, go = bar / 2, live.STORY[1][0]
    finish = next(t for t, _, x in events if x.over)
    down = [live.seen(i / 10).roof for i in range(len(heats))]
    falls = [i / 10 for i in range(1, len(down)) if down[i] and not down[i - 1]]
    backs = [i / 10 for i in range(1, len(down)) if not down[i] and down[i - 1]]
    lap = next(t for t, e, _ in events if e == "roll")
    home, (begin, roll2, roll3, pickup) = P.plain[0][0], parts(P)
    phrases, extra, sky, levels = [], [(go - 2 * bar, go - 2 * bar, go, begin, 0.0, "cell")], [], []

    def chord(t, c, level):
        sky.append([t, t, t + 2 * bar, level, c, 0.004, cells.WIDE])

    def cut(t, let):
        if sky and sky[-1][2] > t:
            sky[-1][2], sky[-1][6] = t, let

    def put(p, t, a, b):
        for kind, (text, g) in p[1] if p else ():
            phrases.append((t, Phrase(kind, text, g), a, b))
    chord(go - 4 * bar, home, "0"), chord(go - 2 * bar, home, "0")
    k, form, slot, pos, level, led, silent, rolled, left = 0, 0, 0, -1, 0, False, False, False, 0
    while go + k * half < finish - 0.01:
        t = go + k * half
        i = max(0, round((t - LATE) * 10))
        heat, fresh = max(heats[i], 2.15 if k == 0 else 0), k == 0
        k += 1                                              # Odd now: a bar line
        if any(f < t + 0.01 and t - half < f for f in falls):
            silent, pos, level, led, left = True, 3, 0, False, 0
            cut(next(f for f in falls if t - half < f < t + 0.01), 0.8)
        if silent:
            if down[i] or k % 2 == 0:
                pos = (pos + 1) % 4
                if pos == 0:
                    chord(t, home, "0")
                continue
            silent, fresh, form, slot = False, True, form + 1, 0
        elif left > 1:
            left -= 1
            pos = (pos + 1) % 4
            if pos == 0:
                chord(t, evening[form][slot].chord, "2")
            continue
        elif left == 1:
            left, fresh, form, slot = 0, True, len(evening) - 1, 0
        elif t - LATE >= lap and not rolled:
            rolled, left = True, 2 if k % 2 else 3
            extra.append((t, t, t + left * half, (roll2, roll3)[left - 2], 0.0, "cell"))
            pos = (pos + 1) % 4
            if pos == 0:
                chord(t, evening[form][slot].chord, "2")
            continue
        if fresh:
            pos, level, led = 0, 0, False
            cut(t, 0.8)
        else:
            pos += 1
            if pos == 4:
                pos, slot = 0, slot + 1
                if slot == 16:
                    form, slot = form + 1, 0
        s, start, end = evening[form][slot], t - pos * half, t + half
        n = level
        for q, up, dn in ((1, 0.6, 0.35), (2, 1.6, 1.35), (3, 2.55, 2.2)):
            n = q if heat >= up and n < q else q - 1 if heat < dn and n >= q else n
        n = max(1, n)
        if not fresh:
            n = min(level + 1, max(level - 1, n))
        leads = n == 3 and level != 3 and not led
        n = 2 if leads else n
        put(s.guitars[n], start, t, end)
        put(s.bass if leads else s.rhythm[n], start, t, end)
        if leads:
            extra.append((t, t, end, pickup, 0.0, "cell"))
        for (_, voice, text), g in s.lines[n]:
            phrases.append((start, Phrase(voice, text, g), t, end))
        if pos == 0:
            chord(t, s.chord, str(n))
        elif n != level:
            let = 0.8 if n > level else 1.6
            cut(t, let)
            sky.append([start, t, start + 2 * bar, str(n), s.chord, let, cells.WIDE])
        if n > 1 if fresh else pos > 0 and n != level or n < level and slot % 4:
            extra.append((t, t, t + 9, ("crash", "crash"), 16 * np.log10(0.9 if fresh else 0.8), "crash"))
        levels.append((round(t, 2), n, form, slot, pos))
        level, led = n, leads
    cut(finish, 1.6)
    sky.append([finish, finish, finish + 2 * bar, "0", home, 0.8, cells.WIDE])
    for j in range(1, 4):
        chord(finish + 2 * bar * j, home, "0")
    beat = bar / 4
    bell = [go] + [go + np.ceil((t - go) / beat) * beat for t, e, _ in events if e == "hit"]
    shut = Voice()
    for f, b in zip(falls, backs):
        shut.to(int(f * RATE), 1.0, 0.25), shut.to(int(b * RATE), 0.0, 1.6)
    return dict(phrases=phrases, extra=extra, sky=sky, levels=levels, go=go, finish=finish, falls=falls, backs=backs, tonic=home, shut=shut.points,
                once=[("fall", int(f * RATE)) for f in falls] + [("hit", int(t * RATE)) for t in bell])


LATE = 0.13 + 0.51                                          # The player decides 0.13 s before a half bar begins, and that much is in the ring


def parts(P):
    """What happens once, as recordings ("block", half bars, ((kind, text, dB, half bar), ...)): the two bars before the start, the two rolls into
    the last lap, the half bar of drums that leads into level 3."""
    w = P.idiom(P, np.random.default_rng(1))
    begin = w.countdown(P.plain[0][0], 1)
    x = w.pickup()
    return (("block", 4, tuple((x.kind, x.text, x.gain, 0) for x in begin)),
            *(("block", n, tuple((x.kind, x.text, x.gain, k) for k in range(n) for x in w.roll(k, n))) for n in (2, 3)), ("block", 1, ((x.kind, x.text, x.gain, 0),)))


# --- Recording and writing the pack ---------------------------------------------------------------------------------------


def block(P, items, halves, dry):
    """Something that happens once, as one recording. (cells.record does the two bars that come again and again)"""
    half, pre = P.bar / 2, int(EARLY * RATE)
    out = np.zeros((int((EARLY + halves * half + cells.LAST) * RATE), 2), np.float32)
    for kind, text, g, o in items:
        x = dry(kind, text) * db(g)
        n = halves if halves == 4 or not kind.startswith("drums") else o + 1
        k = pre + int(((n - o) * half) * RATE)
        x = x[: k + int((cells.LAST if halves == 4 or halves == 1 else 0.06) * RATE)].copy()
        x[k:] *= np.linspace(1, 0, max(0, len(x) - k))[:, None] ** 1.5
        a = int(o * half * RATE)
        m = min(len(x), len(out) - a)
        out[a: a + m] += x[:m]
    return tame(tape(cells.finish(out, out, P.space), 2), cells.TOP)


def take(word, folder, kind, c):
    """A dry take, kept on the disk."""
    f = folder / f"{zlib.crc32(repr((kind, c)).encode()):08x}-{kind if isinstance(kind, str) else 'x'}.npy"
    if not f.exists():
        x = cells.stem((word, (kind, c)))[1]
        g = np.abs(x).max() + 1e-9
        part = f.with_suffix(f".{os.getpid()}.npy")
        np.save(part, np.concatenate([np.frombuffer(np.float32(g).tobytes(), np.int16)[None], np.round(x / g * 32767).astype(np.int16)]))
        part.replace(f)
    y = np.load(f)
    return y[1:].astype(np.float32) * (np.frombuffer(y[0].tobytes(), np.float32)[0] / 32767)


def recorded(job):
    """One recording of the pack, 32 kHz, before its level is set."""
    word, folder, p = job
    P = grind.character(word)
    if p[0] == "block":
        x = block(P, p[2], p[1], lambda kind, text: take(word, folder, kind, text))
    else:
        x = cells.record(P, p, {q: take(word, folder, *q) for q in cells.stems_of(p)})
    return p, signal.resample_poly(x, 2, 3, axis=0).astype(np.float32)


def sixteenths(P, p):
    """The kicks, or the notes of the tune, as bits, and whether they swing: then every second sixteenth is late, by a third of its length."""
    if p[0] in ("cell", "block"):
        ticks = cells.kicks(p)
    elif p[0] == "line":
        ticks = [float(w.split(":")[0]) * 12 for w in p[2].split()]
    else:
        ticks = []
    for swung in (0, 1):
        at = {min(range(33), key=lambda n: abs(t - 3 * n - swung * (n % 2))): t for t in ticks}
        if all(abs(t - 3 * n - swung * (n % 2)) < 0.03 for n, t in at.items()) and len(at) == len(set(ticks)):
            return sum(1 << n for n in at if n < 32), swung
    raise SystemExit(f"on no sixteenth: {p}")


def mask(P, p):
    bits, swung = sixteenths(P, p)
    return bits, round(EARLY * 32000), swung


def pack(word, folder, evenings, size, out):
    """The whole way: evenings, recordings, file."""
    P = grind.character(word)
    with get_context("fork").Pool(4) as pool:
        free = pool.map(written, [(word, f"free {e}", None) for e in range(60)], chunksize=3)
        stock, _ = chosen(P, free, size)
        books = [b for b, _ in pool.map(written, [(word, f"evening {e}", stock) for e in range(1, evenings + 1)], chunksize=5)]
    n, home = recordings(books), P.plain[0][0]
    chords = [home] + sorted(set(n["sky"]) - {home})
    want = [("sky", str(k), c) for c in chords for k in range(4)]
    want += [*parts(P), ("crash", "crash"), ("once", "hit", home), ("once", "fall", home)]
    fixed = len(want)
    want += sorted((x for k in ("guitars", "rhythm", "bass", "line") for x in n[k] if x), key=repr)
    want = list(dict.fromkeys(want))
    print(f"{word}: {len(want)} recordings", {k: len(v) for k, v in n.items()}, flush=True)
    folder.mkdir(parents=True, exist_ok=True)
    raw, since = {}, time.time()
    with get_context("fork").Pool(int(os.environ.get("JOBS", 4))) as pool:
        for p, x in pool.imap_unordered(recorded, [(word, folder, p) for p in want], chunksize=2):
            raw[p] = x
            if len(raw) % 50 == 0:
                print(f"  {len(raw)} of {len(want)}, {time.time() - since:.0f} s", flush=True)
    s = race(P, books[0])
    loudest = np.abs(cells.play(P, s, [], raw)[0]).max()
    gain = 0.9 / loudest
    print(f"  loudest {loudest:.2f}, gain {20 * np.log10(gain):.1f} dB")

    number, table, sound, at = {}, b"", [], 0
    evening_at = HEAD + 16 * len(want) + 4
    data_at = -(-(evening_at + EVENING * len(books)) // 4096) * 4096
    for i, p in enumerate(want):
        x = raw[p] * gain
        x = np.pad(x, ((0, -len(x) % 64), (0, 0)))
        b = encoder.encode(x)
        number[p] = i
        table += struct.pack("<IIIHH", data_at + at, len(x) // 64, *mask(P, p))
        sound.append(b + bytes(-len(b) % 512))
        at += len(sound[-1])
    ident = lambda p: 0xFFFF if p is None else number[p]
    pages = b""
    for book in books:
        page = b""
        for sl in (x for f in book for x in f):
            page += struct.pack("<B3xHH", chords.index(sl.chord), ident(sl.bass), 0)
            for level in LEVELS:
                lines = [(ident(x), round(-10 * g)) for x, g in sl.lines[level]]
                assert len(lines) <= 3 and all(0 <= g < 256 for _, g in lines), lines
                page += struct.pack("<HH", ident(sl.guitars[level]), ident(sl.rhythm[level]))
                for c, g in lines + [(0xFFFF, 0)] * (3 - len(lines)):
                    page += struct.pack("<HBB", c, g, 0)
        assert len(page) == EVENING - 8
        pages += page + struct.pack("<II", zlib.crc32(page), 0)
    q = lambda v: round(v * 4096)
    head = struct.pack("<4sHHIIIIIII", b"FRM1", 1, HEAD, 32000, data_at + at, len(want), HEAD, len(books), evening_at, round(P.bar * 32000 * 256))
    head += struct.pack("<HH", len(chords), 0) + struct.pack("<HHHHHHHH", 0, *range(4 * len(chords), fixed)) + struct.pack("<HHHH", q(0.8 ** 0.8), q(0.9 ** 0.8), q(0.27), q(0.65 * 0.38))
    head += bytes(HEAD - 4 - len(head))
    head += struct.pack("<I", zlib.crc32(head))
    file = head + table + struct.pack("<I", zlib.crc32(table)) + pages
    file += bytes(data_at - len(file)) + b"".join(sound)
    Path(out).write_bytes(file)
    kinds = Counter()
    for p in want:
        kinds[p[0]] += len(raw[p]) / 64 * 72 / 2**20
    print(f"  {out}: {len(file) / 2**20:.1f} MiB,", ", ".join(f"{k} {v:.1f}" for k, v in kinds.items()), f"; {len(books)} evenings")
    import soundfile as sf
    sf.write(f"{out}.wav", cells.play(P, s, [], {p: cells.coded32(x * gain) for p, x in raw.items()})[0], 32000)     # The first evening, for comparisons


HEAD, EVENING = 128, 8 * 16 * 56 + 8


def unpack(word, file):
    """The first evening of a pack, and its recordings by name. The evening is written once more and has to fit what is in the file."""
    P, b = grind.character(word), Path(file).read_bytes()
    evening_at, start = struct.unpack_from("<I", b, 28)[0], struct.unpack_from("<H", b, 42)[0]
    with get_context("fork").Pool(4) as pool:
        free = pool.map(written, [(word, f"free {e}", None) for e in range(60)], chunksize=3)
    size = int(os.environ.get("LINES", 390))
    book, _ = written((word, "evening 1", chosen(P, free, size)[0]))
    ids, names, at = {}, {}, evening_at
    def same(p, k):
        if names.setdefault(k, p) != p:
            raise SystemExit(f"{file} was not made with this score: recording {k}")
    for s in (s for f in book for s in f):
        c, bass = struct.unpack_from("<B3xH", b, at)
        ids[c] = s.chord
        if s.bass:
            same(s.bass, bass)
        at += 8
        for level in LEVELS:
            for p, k in zip((s.guitars[level], s.rhythm[level]), struct.unpack_from("<HH", b, at)):
                if p:
                    same(p, k)
            for (p, _), k in zip(s.lines[level], struct.unpack_from("<HxxHxxH", b, at + 4)):
                same(p, k)
            at += 16
    home = P.plain[0][0]
    ids[0] = home
    for c, name in ids.items():
        names.update({4 * c + k: ("sky", str(k), name) for k in range(4)})
    names.update(zip(range(start, start + 7), [*parts(P), ("crash", "crash"), ("once", "hit", home), ("once", "fall", home)]))
    got = {}
    for k, p in names.items():
        where, blocks = struct.unpack_from("<II", b, HEAD + 16 * k)
        got[p] = cells.decoded(b[where: where + 72 * blocks])
    return P, book, got


if __name__ == "__main__":
    import racepack as r
    word = sys.argv[1]
    P = grind.character(word)
    if "--stock" in sys.argv:
        size, many = int(sys.argv[-2]), int(sys.argv[-1])
        with get_context("fork").Pool(4) as pool:
            free = pool.map(r.written, [(word, f"free {e}", None) for e in range(60)], chunksize=3)
            stock, have = r.chosen(P, free, size)
            got = pool.map(r.written, [(word, f"evening {e}", stock) for e in range(1, many + 1)], chunksize=5)
        print(word, "lines for", {k: len(v) for k, v in stock.items()}, "recordings", len(have), dict(Counter(x[1] for x in have)))
        for title, group in (("free", free), ("from the stock", got)):
            phrases, each, evening = Counter(), Counter(), []
            for forms, _ in group:
                evening.append(len({s.tune for f in forms for s in f if s.tune}))
                for f in forms:
                    for k in (0, 4, 8, 12):
                        t = tuple(s.tune for s in f[k: k + 4])
                        if any(t):
                            phrases[t] += 1
            used = {x for forms, _ in group for f in forms for s in f for v in s.lines.values() for x, _ in v}
            print(f"  {title}: {len(group)} evenings, {sum(phrases.values())} tunes of eight bars, {len(phrases)} different; different lines in an evening {np.mean(evening):.0f}; recordings used {len(used)}, outside the stock {len(used - have)}")
    if "--pack" in sys.argv:
        r.pack(word, Path(sys.argv[2]), int(sys.argv[-2]), int(sys.argv[-1]), sys.argv[-3])
    if "--check" in sys.argv:
        import soundfile as sf
        P, book, got = r.unpack(word, sys.argv[2])
        s = r.race(P, book)
        for x in s["levels"]:
            print(*x)
        sf.write(sys.argv[-1], cells.play(P, s, [], got)[0], 32000)
    if "--count" in sys.argv:
        for many in (5, 20, 60):
            n = r.recordings([r.Evening(P, f"{word} evening {e}").write() for e in range(1, many + 1)])
            print(word, many, "evenings:", {k: len(v) for k, v in n.items()}, "lines by voice", dict(Counter(x[1] for x in n["line"])))
