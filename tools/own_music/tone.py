"""Amplifiers, loudspeakers, springs, echoes, rooms and the desk. All of it is worked out here; no recorded impulse response,
no model of a real product. Signals are 48 kHz floats, mono = (n,), stereo = (n, 2)."""
from __future__ import annotations

import zlib

import numpy as np
from scipy import ndimage, signal

RATE = 48000


def db(v):
    return 10 ** (v / 20)


def biquad(kind: str, f: float, q: float = 0.707, gain: float = 0.0):
    a = db(gain / 2)
    w = 2 * np.pi * f / RATE
    c, s = np.cos(w), np.sin(w)
    al = s / (2 * q)
    if kind == "low":
        b, d = [(1 - c) / 2, 1 - c, (1 - c) / 2], [1 + al, -2 * c, 1 - al]
    elif kind == "high":
        b, d = [(1 + c) / 2, -(1 + c), (1 + c) / 2], [1 + al, -2 * c, 1 - al]
    elif kind == "bell":
        b, d = [1 + al * a, -2 * c, 1 - al * a], [1 + al / a, -2 * c, 1 - al / a]
    elif kind == "lowshelf":
        r = 2 * np.sqrt(a) * al
        b = [a * (a + 1 - (a - 1) * c + r), 2 * a * (a - 1 - (a + 1) * c), a * (a + 1 - (a - 1) * c - r)]
        d = [a + 1 + (a - 1) * c + r, -2 * (a - 1 + (a + 1) * c), a + 1 + (a - 1) * c - r]
    elif kind == "highshelf":
        r = 2 * np.sqrt(a) * al
        b = [a * (a + 1 + (a - 1) * c + r), -2 * a * (a - 1 + (a + 1) * c), a * (a + 1 + (a - 1) * c - r)]
        d = [a + 1 - (a - 1) * c + r, 2 * (a - 1 - (a + 1) * c), a + 1 - (a - 1) * c - r]
    else:
        raise ValueError(kind)
    return np.array([[b[0] / d[0], b[1] / d[0], b[2] / d[0], 1, d[1] / d[0], d[2] / d[0]]])


def eq(x, *bands):
    """bands: (kind, Hz, Q, dB)"""
    sos = np.vstack([biquad(b[0], b[1], b[2] if len(b) > 2 else 0.707, b[3] if len(b) > 3 else 0.0) for b in bands])
    return signal.sosfilt(sos, x, axis=0).astype(np.float32)


def follow(x, attack, release):
    """The level of a signal: fast up, slow down. Worked out every 16 frames."""
    m = np.abs(x) if x.ndim == 1 else np.abs(x).max(1)
    n = len(m) // 16
    p = m[: n * 16].reshape(n, 16).max(1)
    a, r = np.exp(-16 / (attack * RATE)), np.exp(-16 / (release * RATE))
    out, e = np.empty(n), 0.0
    for i, v in enumerate(p.tolist()):
        e = v + (e - v) * (a if v > e else r)
        out[i] = e
    return np.interp(np.arange(len(m)), np.arange(n) * 16 + 8, out).astype(np.float32)


def squeeze(x, threshold=-18.0, ratio=3.0, attack=0.008, release=0.12, make_up=0.0, mix=1.0):
    e = 20 * np.log10(follow(x, attack, release) + 1e-7)
    g = db(np.minimum(0.0, (threshold - e) * (1 - 1 / ratio)) + make_up).astype(np.float32)
    y = x * (g if x.ndim == 1 else g[:, None])
    return y * mix + x * (1 - mix)


def tame(x, top=13.0, ratio=8.0):
    """Peaks more than `top` dB above the loudness of the track are held back, gliding, from 4 ms before they come."""
    m = np.square(x if x.ndim == 1 else x.mean(1))
    n = RATE // 5
    b = m[: len(m) // n * n].reshape(-1, n).mean(1)
    body = 10 * np.log10(b[b > b.max() * 1e-3].mean() + 1e-12)
    n = len(x) // 16
    peak = (np.abs(x) if x.ndim == 1 else np.abs(x).max(1))[: n * 16]
    e = 20 * np.log10(peak.reshape(n, 16).max(1) + 1e-7)
    g = np.minimum(0.0, (body + top - e) * (1 - 1 / ratio))
    g = ndimage.minimum_filter1d(g, 25)                 # 4 ms to each side, and then a glide of the same length:
    w = np.hanning(25)[1:-1]
    g = np.convolve(np.pad(g, 11, mode="edge"), w / w.sum(), "valid")   # it is down before the stroke comes
    k = np.exp(-16 / (0.06 * RATE))
    hold, now = np.empty(n), 0.0
    for i, v in enumerate(g.tolist()):
        now = min(v, now * k)
        hold[i] = now
    g = db(np.interp(np.arange(len(x)), np.arange(n) * 16 + 8, hold)).astype(np.float32)
    return x * (g if x.ndim == 1 else g[:, None])


def noise(name: str, shape):
    return np.random.default_rng(zlib.crc32(name.encode())).normal(0, 1, shape)


def valve(x, drive, bias=0.12, sag=0.25):
    """Two stages with a soft knee, four times oversampled. The bias follows the level, as in an amplifier that is pushed: a
    loud stroke first bites and then sings."""
    up = signal.resample_poly(x, 4, 1)
    level = np.interp(np.arange(len(up)) / 4, np.arange(len(x)), follow(x, 0.004, 0.15))
    g = db(drive) / (1 + sag * db(drive) * level * 0.5)
    y = up * g
    b = bias * np.minimum(1.0, level * db(drive))
    y = np.tanh(y + b) - np.tanh(b)
    y = signal.sosfilt(signal.butter(1, 28, "highpass", fs=RATE * 4, output="sos"), y)
    y = np.where(y > 0, y / (1 + 0.35 * y), y / (1 - 0.15 * y))
    y = np.tanh(1.3 * y)
    return signal.resample_poly(y, 1, 4)[: len(x)].astype(np.float32)


def speaker(x, name="cab", bright=0.0, size=1.0):
    """A loudspeaker in a wooden box and a microphone near it: a hump at the bottom, a dent around 450 Hz, a rise to 2.6 kHz,
    a steep end at 5, and small irregular ripples that a smooth filter does not have. Without phase tricks (minimum phase)."""
    n = 4096
    f = np.fft.rfftfreq(n, 1 / RATE)
    lg = np.log2(np.maximum(f, 10))

    def hump(at, wide, gain):
        return gain * np.exp(-(((lg - np.log2(at)) / wide) ** 2))
    curve = hump(105 / size, 0.45, 5) + hump(430, 0.6, -4.5) + hump(1300, 0.4, 1.5) + hump(2600, 0.5, 6 + bright) + hump(3900, 0.18, 2.5)
    curve -= 12 * np.log2(1 + (62 / size / np.maximum(f, 1)) ** 2)            # Nothing below the box
    curve -= 10 * np.log2(1 + (f / (4900 + 350 * bright)) ** 7)               # The cone lets go
    r = noise(name, len(f))
    r = np.convolve(r, np.hanning(25) / np.hanning(25).sum(), "same")
    curve += 1.1 * r / r.std() * np.clip((f - 250) / 1200, 0, 1)
    mag = np.maximum(db(curve), 1e-4)
    full = np.concatenate([mag, mag[-2:0:-1]])
    cep = np.fft.ifft(np.log(full)).real
    cep[1: n // 2] *= 2
    cep[n // 2 + 1:] = 0
    ir = np.fft.ifft(np.exp(np.fft.fft(cep))).real[:1600]
    ir *= np.concatenate([np.ones(1200), np.cos(np.linspace(0, np.pi / 2, 400))])
    return signal.oaconvolve(x, ir)[: len(x)].astype(np.float32)


def amp(x, drive=6.0, name="cab", low=0.0, mid=0.0, high=0.0, bright=0.0, size=1.0, tight=90.0, bias=0.12):
    """The usual row: less bass into the valves, the tone after them, the box. The level is evened out, as drive is no volume."""
    ref = np.sqrt(np.mean(np.square(x[np.abs(x) > 1e-4]))) if np.any(np.abs(x) > 1e-4) else 1.0
    x = x * (0.12 / ref)
    y = eq(x, ("high", tight), ("bell", 750, 0.6, 3.0), ("highshelf", 1800, 0.7, 3.0))
    y = valve(y, drive, bias)
    y = eq(y, ("lowshelf", 160, 0.7, low), ("bell", 600, 0.7, mid), ("highshelf", 2400, 0.7, high))
    y = speaker(y, name, bright, size)
    return y * (0.12 / (np.sqrt(np.mean(np.square(y))) + 1e-9))


def tremolo(x, hz, depth, phase=0.0):
    t = np.arange(len(x)) / RATE
    g = 1 - depth * (0.5 + 0.5 * np.tanh(1.6 * np.sin(2 * np.pi * hz * t + phase)) / np.tanh(1.6))
    return (x * (g if x.ndim == 1 else g[:, None])).astype(np.float32)


def spring(x, name="spring", seconds=2.2):
    """A tank with three springs: high notes run slower than low ones up to 4 kHz, hence the drip. Stereo."""
    m = x if x.ndim == 1 else x.mean(1)
    m = eq(m, ("high", 180), ("low", 4200))
    out = np.zeros((len(m), 2), dtype=np.float32)
    n = int(seconds * 1.6 * RATE)
    for k, (gap, spread) in enumerate(((0.0331, 60), (0.0387, 74), (0.0427, 52))):
        f = np.fft.rfftfreq(1 << 18, 1 / RATE)
        w = np.minimum(f / 4300, 1.0)
        one = gap * (1 + 0.55 * w ** 2 / np.sqrt(1.02 - w ** 2 * 0.98))    # Seconds to the end and back
        phase = -2 * np.pi * np.cumsum(one) * (f[1] - f[0])
        damp = 10 ** (-3 * gap / seconds) * np.exp(-(f / 5200) ** 4) * np.where(f < 90, f / 90, 1)
        loop = -damp * np.exp(1j * phase)
        ir = np.fft.irfft(loop / (1 - loop * 0.999))[:n]
        pan = (0.3, 0.7, 0.5)[k]
        wet = signal.oaconvolve(m, ir)[: len(m)]
        out += np.stack([wet * np.sqrt(1 - pan), wet * np.sqrt(pan)], 1).astype(np.float32)
    return out * 0.6


def room(x, name="room", seconds=0.5, before=0.008, bright=6000.0, early=1.0, late=1.0):
    """A room: a handful of early reflections from walls at different distances, then a tail that dies faster at the top. Every
    name is another room. Returns only what the room adds."""
    n = int((seconds * 1.4 + before) * RATE)
    t = np.arange(n) / RATE
    ir = np.zeros((n, 2))
    r = np.random.default_rng(zlib.crc32(name.encode()))
    for side in range(2):
        for _ in range(9):
            at = before * 0.4 + r.exponential(0.011)
            i = int(at * RATE)
            if i < n:
                ir[i, side] += early * r.choice((-1, 1)) * 0.55 * np.exp(-at / 0.02) * r.uniform(0.5, 1)
    hiss = r.normal(0, 1, (n, 2))
    tail = np.zeros((n, 2))
    edges = (0, 250, 700, 1800, 4500, 24000)
    for i, (lo, hi) in enumerate(zip(edges, edges[1:])):
        life = seconds * (1.15, 1.1, 1.0, 0.75, 0.45)[i]
        band = signal.butter(2, [max(lo, 30), min(hi, 23000)], "bandpass", fs=RATE, output="sos")
        level = 1.0 / (1 + (np.sqrt(max(lo, 60) * hi) / bright) ** 2)
        tail += signal.sosfilt(band, hiss, axis=0) * np.exp(-6.9 * t / life)[:, None] * level
    grow = 1 - np.exp(-np.maximum(t - before, 0) / 0.012)
    tail *= grow[:, None]
    tail *= late * 1.0 / np.sqrt((tail ** 2).sum(0).mean() + 1e-12)
    ir += tail
    src = np.repeat(x[:, None], 2, 1) if x.ndim == 1 else x
    y = signal.oaconvolve(src, ir, axes=0)[: len(x)]
    return eq(y, ("high", 110), ("low", 9000))


def echo(x, seconds, back=0.35, dark=2600.0, wander=0.0008, name="echo", cross=True):
    """A tape echo: every repeat duller and a little wrong in pitch, from side to side. Returns only the repeats."""
    m = x if x.ndim == 1 else x.mean(1)
    out = np.zeros((len(m), 2), dtype=np.float32)
    y = m
    t = np.arange(len(m)) / RATE
    r = np.random.default_rng(zlib.crc32(name.encode()))
    for k in range(1, 9):
        g = back ** (k - 1)
        if g < 0.02:
            break
        d = seconds + wander * np.sin(2 * np.pi * r.uniform(0.3, 0.7) * t + r.uniform(0, 6))
        y = np.interp(t - d, t, y, left=0.0)
        y = np.tanh(1.2 * eq(y, ("high", 160), ("low", dark))) / 1.2
        pan = (0.25 if k % 2 else 0.75) if cross else 0.5
        out += np.stack([y * np.sqrt(1 - pan), y * np.sqrt(pan)], 1).astype(np.float32) * g
    return out


def stereo(x, pan=0.0):
    """-1 left to 1 right, the sum of the powers stays."""
    a = (pan + 1) * np.pi / 4
    return np.stack([x * np.cos(a), x * np.sin(a)], 1).astype(np.float32) * np.sqrt(2)


def tape(x, drive=2.0):
    """What a full tape does to a sum: soft tops, a small hump at the bottom, no hard edges."""
    y = eq(x, ("bell", 75, 0.8, 1.2), ("highshelf", 9000, 0.7, -1.5))
    g = db(drive)
    up = signal.resample_poly(y * g, 2, 1, axis=0)
    return (signal.resample_poly(np.tanh(up), 1, 2, axis=0)[: len(x)] / g).astype(np.float32)


def rms(x):
    return 20 * np.log10(np.sqrt(np.mean(np.square(x))) + 1e-9)


def level(x, to):
    """Loudness of what sounds, not of the rests."""
    m = np.square(x if x.ndim == 1 else x.mean(1))
    n = RATE // 5
    b = m[: len(m) // n * n].reshape(-1, n).mean(1)
    b = b[b > b.max() * 1e-3]
    return x * db(to - 10 * np.log10(b.mean() + 1e-12))


# ---------------------------------------------------------------------------------------------------------------------
# Dirt, and things that move
# ---------------------------------------------------------------------------------------------------------------------


def fuzz(x, gain=34.0, tone=0.5, octave=0.0, hum=1.0, starve=0.0, low=70.0):
    """Two clipping stages one after the other with a filter between them, as in the large fuzz boxes: every note ends as a
    wall. `tone` 0 dark to 1 bright, the middle scooped; `octave` folds the wave, which adds the note an octave up;
    `starve` a battery that is nearly empty: notes spit and choke. The hum and hiss of the pickups go in with the strings."""
    loud = np.abs(x) > 1e-4
    ref = np.sqrt(np.mean(np.square(x[loud]))) if loud.any() else 1.0
    t = np.arange(len(x)) / RATE
    dirt = 0.00035 * noise("hiss", len(x)) + 0.0006 * np.sin(2 * np.pi * 50 * t) + 0.0004 * np.sin(2 * np.pi * 150 * t + 1)
    y = eq(x * (0.12 / ref) + hum * dirt.astype(np.float32), ("high", low), ("bell", 900, 0.5, 4.0))
    up = signal.resample_poly(y, 8, 1)
    fast = RATE * 8
    one = signal.butter(1, 4200, fs=fast, output="sos")
    stop = signal.butter(1, 45, "highpass", fs=fast, output="sos")
    a = db(gain * 0.55)
    y = np.tanh(a * up + 0.25) - np.tanh(0.25)
    if starve:
        y = np.sign(y) * np.maximum(0, np.abs(y) - 0.25 * starve) * (1 + 0.4 * starve)
    y = signal.sosfilt(stop, signal.sosfilt(one, y))
    if octave:
        fold = signal.sosfilt(stop, np.abs(y))
        y = y * (1 - 0.6 * octave) + 1.8 * octave * fold
    y = signal.sosfilt(stop, signal.sosfilt(one, np.tanh(db(gain * 0.45) * y)))
    y = signal.resample_poly(y, 1, 8)[: len(x)].astype(np.float32)
    dark, light = eq(y, ("low", 480, 0.6)), eq(y, ("high", 1150, 0.6))
    return dark * (1.25 - tone) + light * (0.45 + 1.1 * tone)


def moving(x, shape, size=1024):
    """A filter that changes with time: shape(Hz as a column, seconds as a row) gives the factor."""
    def one(m):
        f, t, z = signal.stft(m, RATE, nperseg=size, noverlap=size * 3 // 4)
        return signal.istft(z * shape(f[:, None], t[None, :]), RATE, nperseg=size, noverlap=size * 3 // 4)[1][: len(m)]
    y = one(x) if x.ndim == 1 else np.stack([one(x[:, 0]), one(x[:, 1])], 1)
    return y.astype(np.float32)


def phaser(x, seconds=9.0, depth=0.9, phase=0.0, notches=3):
    """Slow holes that wander through the sound."""
    def shape(f, t):
        c = 500 * 2 ** (1.3 * np.sin(2 * np.pi * t / seconds + phase))
        turn = notches * 2 * np.arctan2(f, c)
        return 1 - depth * 0.5 * (1 - np.cos(turn))
    return moving(x, shape, 2048)


def sweep(x, lo, hi, seconds, phase=-np.pi / 2, peak=0.0):
    """A low-pass that opens and closes, with an edge if wanted."""
    def shape(f, t):
        c = lo * (hi / lo) ** (0.5 + 0.5 * np.sin(2 * np.pi * t / seconds + phase))
        r = f / c
        return 1 / np.sqrt(1 + r ** 6) * (1 + peak * np.exp(-((np.log2(np.maximum(r, 1e-3))) / 0.3) ** 2))
    return moving(x, shape)


def wow(x, ms=1.6, name="wow"):
    """A tape machine whose belt is worn."""
    t = np.arange(len(x)) / RATE
    r = np.random.default_rng(zlib.crc32(name.encode()))
    d = 1 + 0.6 * np.sin(2 * np.pi * r.uniform(0.35, 0.6) * t + r.uniform(0, 6)) + 0.25 * np.sin(2 * np.pi * r.uniform(1.8, 3) * t)
    at = np.clip(np.arange(len(x)) - d * ms * RATE / 1000, 0, len(x) - 1)
    if x.ndim == 1:
        return np.interp(at, np.arange(len(x)), x).astype(np.float32)
    return np.stack([np.interp(at, np.arange(len(x)), x[:, k]) for k in (0, 1)], 1).astype(np.float32)


def backwards(x, name="back", seconds=2.5, bright=3000.0):
    """The room before the note: it is sucked in instead of dying away."""
    y = x if x.ndim == 2 else stereo(x)
    return room(y[::-1], name, seconds, 0.02, bright, early=0.0)[::-1].copy()


def crush(x, drive=14.0, low=70.0, high=5500.0):
    """The whole kit through one overloaded channel: what is quiet comes up, what is loud breaks."""
    y = squeeze(x, -32, 8.0, 0.002, 0.09, 12.0)
    y = eq(y, ("high", low), ("low", high))
    up = signal.resample_poly(y * db(drive), 4, 1, axis=0)
    return signal.resample_poly(np.tanh(up + 0.1) - np.tanh(0.1), 1, 4, axis=0)[: len(x)].astype(np.float32)
