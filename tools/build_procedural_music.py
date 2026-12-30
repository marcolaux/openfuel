#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10,<3.13"
# dependencies = ["numpy", "scipy", "soundfile", "torch==2.6.*", "torchaudio==2.6.*", "demucs==4.0.1"]
# ///
"""Builds MUSIC/freeride_proc.pack, the clips of the procedural Free-Ride music (docs/PROCEDURAL_MUSIC.md).

Every clip is a real performance cut from the two songs of the player's own copy of the game: MUSIC/freeride.wav and
MUSIC/MENU.wav (UNKLE, "Burn My Shadow"). Nothing is synthesized. Passages in which the wanted instruments already play
alone come from the file as it is; the others from a source separation (Demucs, on this machine, kept in --work).
The singer of the second song is left out. Clips keep the tempo and the pitch of their song.

The pack holds retail audio: never put it, or anything rendered from it, into git, a .vpk or a public place.
The script refuses to write into a git checkout.

  python3 tools/build_procedural_music.py [--stage-vita3k]     (gets its packages with `uv` when they are missing)
"""

from __future__ import annotations

import argparse
import ctypes
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
from pathlib import Path

sys.dont_write_bytecode = True  # no __pycache__ in the tree
from stage_game_data import game_path  # noqa: E402

try:
    import numpy as np
    import soundfile as sf
    from scipy import signal
except ImportError:
    uv = shutil.which("uv") or "/opt/homebrew/bin/uv"
    if os.path.exists(uv) and os.environ.get("FUEL_PROC_UV_REEXEC") != "1":
        os.execve(uv, [uv, "run", "--script", *sys.argv], dict(os.environ, FUEL_PROC_UV_REEXEC="1"))
    raise SystemExit("needs `uv`, or a Python with the packages listed at the top of this file")

RATE = 32000

_C_ACCEL_SRC = r"""
#include <math.h>
#include <stdint.h>
#include <string.h>

static const int32_t kImaStepTable[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17,
    19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
    130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
    337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
    2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
    5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};

static const int8_t kImaIndexTable[16] = {
    -1, -1, -1, -1, 2, 4, 6, 8,
    -1, -1, -1, -1, 2, 4, 6, 8
};

static inline int32_t clamp_i32(int32_t v, int32_t lo, int32_t hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline void step_nibble(int32_t* pred, int32_t* idx, uint8_t nib) {
    const int32_t step = kImaStepTable[*idx];
    int32_t diff = step >> 3;
    if (nib & 1u) diff += (step >> 2);
    if (nib & 2u) diff += (step >> 1);
    if (nib & 4u) diff += step;
    int32_t p = *pred + ((nib & 8u) ? -diff : diff);
    *pred = clamp_i32(p, -32768, 32767);
    *idx = clamp_i32(*idx + (int32_t)kImaIndexTable[nib & 15u], 0, 88);
}

static inline uint8_t quantize_sample(int32_t target, int32_t* pred, int32_t* idx) {
    int32_t delta = target - *pred;
    uint8_t nib = 0u;
    if (delta < 0) { nib = 8u; delta = -delta; }
    int32_t step = kImaStepTable[*idx];
    if (delta >= step) { nib |= 4u; delta -= step; }
    step >>= 1;
    if (delta >= step) { nib |= 2u; delta -= step; }
    step >>= 1;
    if (delta >= step) { nib |= 1u; }
    step_nibble(pred, idx, nib);
    return nib;
}

static void encode_mono_block(const int16_t* s64, uint8_t* out36, int32_t* io_step) {
    int32_t pred = (int32_t)s64[0];
    int32_t idx = clamp_i32(*io_step, 0, 88);
    uint16_t u = (uint16_t)(int16_t)pred;
    out36[0] = (uint8_t)(u & 0xFFu);
    out36[1] = (uint8_t)((u >> 8) & 0xFFu);
    out36[2] = (uint8_t)idx;
    out36[3] = 0u;
    for (int i = 0; i < 32; ++i) {
        uint8_t lo = quantize_sample((int32_t)s64[i * 2 + 0], &pred, &idx);
        uint8_t hi = quantize_sample((int32_t)s64[i * 2 + 1], &pred, &idx);
        out36[4 + i] = (uint8_t)((lo & 0x0Fu) | ((hi & 0x0Fu) << 4));
    }
    *io_step = idx;
}

void encode_adpcm_mono(const int16_t* pcm, int32_t num_blocks, uint8_t* out_bytes) {
    int32_t step = 0;
    for (int32_t b = 0; b < num_blocks; ++b) {
        encode_mono_block(pcm + (size_t)b * 64u, out_bytes + (size_t)b * 36u, &step);
    }
}

void encode_adpcm_stereo(const int16_t* pcm_lr, int32_t num_blocks, uint8_t* out_bytes) {
    int32_t step_l = 0, step_r = 0;
    int16_t l64[64], r64[64];
    uint8_t bl[36], br[36];
    for (int32_t b = 0; b < num_blocks; ++b) {
        const int16_t* src = pcm_lr + (size_t)b * 128u;
        for (int i = 0; i < 64; ++i) {
            l64[i] = src[i * 2 + 0];
            r64[i] = src[i * 2 + 1];
        }
        encode_mono_block(l64, bl, &step_l);
        encode_mono_block(r64, br, &step_r);
        uint8_t* dst = out_bytes + (size_t)b * 72u;
        memcpy(dst + 0, bl, 4);
        memcpy(dst + 4, br, 4);
        for (int sub = 0; sub < 8; ++sub) {
            memcpy(dst + 8 + sub * 8 + 0, bl + 4 + sub * 4, 4);
            memcpy(dst + 8 + sub * 8 + 4, br + 4 + sub * 4, 4);
        }
    }
}
"""

_encoder = None


def encoder() -> ctypes.CDLL:
    global _encoder
    if _encoder is None:
        cc = shutil.which("cc") or shutil.which("clang") or shutil.which("gcc")
        if not cc:
            raise SystemExit("needs a C compiler for the ADPCM encoder")
        tag = hashlib.sha256(_C_ACCEL_SRC.encode()).hexdigest()[:12]
        folder = Path(tempfile.mkdtemp(prefix="fuelgx_adpcm_"))
        source, library = folder / f"{tag}.c", folder / f"{tag}.so"
        source.write_text(_C_ACCEL_SRC)
        subprocess.run([cc, "-O3", "-shared", "-fPIC", str(source), "-o", str(library)], check=True)
        _encoder = ctypes.CDLL(str(library))
    return _encoder


def encode(pcm: np.ndarray) -> bytes:
    """Frames x channels, a multiple of 64 frames, to Xbox IMA ADPCM."""
    channels = pcm.shape[1]
    samples = np.ascontiguousarray(np.clip(np.round(pcm * 32767.0), -32767, 32767).astype(np.int16))
    blocks = len(samples) // 64
    out = np.empty(blocks * 36 * channels, dtype=np.uint8)
    fn = encoder().encode_adpcm_stereo if channels == 2 else encoder().encode_adpcm_mono
    fn(samples.ctypes.data_as(ctypes.POINTER(ctypes.c_int16)), ctypes.c_int32(blocks),
       out.ctypes.data_as(ctypes.POINTER(ctypes.c_uint8)))
    return out.tobytes()


# ---------------------------------------------------------------------------------------------------------------------
# The two songs. Tempos are exact: 118.622 is in the ACID chunk of freeride.wav, whose cue markers lie on downbeats;
# 97.000 is the shift between repeated bars of MENU.wav (16.2 samples a bar away from 97.02).
# ---------------------------------------------------------------------------------------------------------------------

BPM = (118.622, 97.0)
BAR = tuple(4 * 60 * RATE / b for b in BPM)  # Frames
SECTION = {1: 160000, 2: 3785631, 3: 7605493, 4: 9677283, 5: 13432402, 6: 16378227}  # Cue markers of freeride.wav
MENU_FIRST_BAR = 20.097 * RATE - 8 * BAR[1]

PAD, HARMONY, BASS, DRUMS = range(4)
LAYERS = ("pad", "harmony", "bass", "drums")
DAY, NIGHT, DAWN, HIGH, FOREST, STORM, SNOW = 1, 2, 4, 8, 16, 32, 64  # ProceduralMoodFlags
SOLO, RAW = 1, 2  # ProceduralClipFlags
PRE = RATE // 4        # Real sound kept before the first bar, for the crossfades
TAIL = 7 * RATE // 4   # And after the last one, so that a phrase can ring out


@dataclass
class Clip:
    name: str
    layer: int
    song: int      # 0 Free Ride, 1 Burn My Shadow
    section: int   # Of freeride.wav; 0 for the other song
    bar: float
    bars: int
    stems: str     # "mix" = the file as it is; otherwise what is left of it: "harmony", "bass", "drums"
    energy: int    # 0 calm, 1 driving, 2 full
    mood: int = 0
    solo: bool = False  # Can stand alone
    cut: bool = False   # The song goes on with something else after the last bar: stop just before it
    fill: int = -1      # The band stops in the last bar: this one of the clip takes its place
    pcm: np.ndarray = field(default=None, repr=False)
    chroma: np.ndarray = field(default=None, repr=False)

    def start(self) -> float:
        return (SECTION[self.section] if self.song == 0 else MENU_FIRST_BAR) + self.bar * BAR[self.song]


def free(name, layer, section, bar, bars, stems, energy, mood=0, solo=False, cut=False):
    return Clip(f"free_{name}", layer, 0, section, bar, bars, stems, energy, mood, solo, cut)


def burn(name, layer, bar, bars, stems, energy, mood=0, solo=False, cut=False, fill=-1):
    return Clip(f"burn_{name}", layer, 1, 0, bar, bars, stems, energy, mood, solo, cut, fill)


CLIPS = [
    # Guitars and textures that play alone in the song itself
    free("open_road", HARMONY, 1, 4, 12, "drumless", 0, DAY | DAWN, True, True),
    free("long_shadows", HARMONY, 1, 52, 12, "mix", 0, DAWN | NIGHT, True, True),
    free("ghost_town", HARMONY, 5, 0, 8, "mix", 0, NIGHT | STORM, True),
    free("salt_flat", HARMONY, 5, 8, 8, "mix", 0, HIGH | SNOW | DAWN, True),
    free("overlook", HARMONY, 5, 24, 20, "mix", 0, FOREST | HIGH | DAY | DAWN, True, True),
    free("last_light", HARMONY, 6, 54, 8, "mix", 0, DAWN | NIGHT | HIGH, True),
    # The same band with the rhythm section taken away
    free("asphalt", HARMONY, 1, 16, 16, "harmony", 1, DAY),
    free("mesa", HARMONY, 2, 8, 16, "harmony", 1, DAY | DAWN),
    free("dust_devil", HARMONY, 2, 36, 16, "harmony", 1, NIGHT | STORM),
    free("canyon", HARMONY, 3, 0, 16, "harmony", 2, DAY | HIGH),
    free("canyon2", HARMONY, 3, 24, 8, "harmony", 1, DAY | HIGH),
    free("thunderhead", HARMONY, 4, 40, 16, "harmony", 2, STORM | NIGHT),
    free("switchback", HARMONY, 6, 0, 16, "harmony", 2, FOREST | DAY),
    free("switchback2", HARMONY, 6, 16, 12, "harmony", 1, FOREST | DAY),
    free("redline", HARMONY, 6, 36, 16, "harmony", 2, DAY | DAWN),
    free("asphalt_bass", BASS, 1, 16, 16, "bass", 1),
    free("rail_bass", BASS, 1, 36, 12, "bass", 1),
    free("mesa_bass", BASS, 2, 8, 16, "bass", 1),
    free("dust_devil_bass", BASS, 2, 36, 16, "bass", 1, STORM | NIGHT),
    free("canyon_bass", BASS, 3, 0, 16, "bass", 2),
    free("undertow_bass", BASS, 4, 0, 12, "bass", 0, STORM | NIGHT),
    free("thunderhead_bass", BASS, 4, 32, 16, "bass", 2, STORM),
    free("switchback_bass", BASS, 6, 0, 16, "bass", 2),
    free("redline_bass", BASS, 6, 36, 16, "bass", 2),
    free("asphalt_drums", DRUMS, 1, 8, 16, "drums", 1),
    free("rail_drums", DRUMS, 1, 36, 12, "drums", 1),
    free("mesa_drums", DRUMS, 2, 8, 16, "drums", 1),
    free("dust_devil_drums", DRUMS, 2, 40, 16, "drums", 0),
    free("canyon_drums", DRUMS, 3, 0, 16, "drums", 2),
    free("undertow_drums", DRUMS, 4, 0, 12, "drums", 0),
    free("rain_drums", DRUMS, 4, 14, 12, "drums", 1, STORM),
    free("thunderhead_drums", DRUMS, 4, 32, 16, "drums", 2, STORM),
    free("switchback_drums", DRUMS, 6, 0, 16, "drums", 1),
    free("redline_drums", DRUMS, 6, 36, 16, "drums", 2),
    # Burn My Shadow without its singer
    burn("embers", HARMONY, 0, 8, "mix", 0, NIGHT | DAWN, True, True, 3),
    burn("smoke", HARMONY, 64, 4, "mix", 0, NIGHT | HIGH, True, True, 1),
    burn("shadow", HARMONY, 32, 8, "harmony", 1, DAY | NIGHT),
    burn("shadow2", HARMONY, 40, 8, "harmony", 1, DAY | NIGHT),
    burn("wildfire", HARMONY, 72, 12, "harmony", 2, STORM),
    burn("ashes", HARMONY, 102, 12, "harmony", 2, NIGHT | DAY),
    burn("low", BASS, 8, 4, "bass", 1),
    burn("low2", BASS, 46, 8, "bass", 1),
    burn("low3", BASS, 68, 16, "bass", 2),
    burn("low4", BASS, 102, 16, "bass", 2),
    burn("beat", DRUMS, 8, 8, "drums", 1),
    burn("beat2", DRUMS, 32, 12, "drums", 1),
    burn("beat3", DRUMS, 68, 16, "drums", 2),
    burn("beat4", DRUMS, 102, 16, "drums", 2),
]

# Beds: a passage laid over itself in long slow pieces until nothing in it marks the time. The guitars in it change chords, and
# all of them at once would be a cluster: only a root and its fifth are left.
# (name, song, section, first bar, bars, root, mood)
E, A = 4, 9  # Pitch classes
BEDS = [
    ("bed_open_road", 0, 1, 0.5, 7.5, A, FOREST | DAY | DAWN),
    ("bed_long_shadows", 0, 2, 0, 7, E, DAWN | NIGHT),
    ("bed_ghost_town", 0, 5, 0, 8, E, NIGHT | STORM),
    ("bed_salt_flat", 0, 5, 8, 8, A, SNOW | HIGH),
    ("bed_overlook", 0, 5, 30, 14, E, FOREST | DAY | HIGH),
    ("bed_last_light", 0, 6, 54, 9, A, DAWN | HIGH | NIGHT),
    ("bed_embers", 1, 0, 0, 4, A, NIGHT | DAWN),
]
BED_SECONDS = 24

LOUDNESS = {PAD: -29.0, HARMONY: -21.0, BASS: -20.5, DRUMS: -22.0}  # dBFS RMS: the levels of freeride.wav


def separate(game: Path, work: Path) -> dict:
    """{song: {"mix", "drums", "bass", "vocals"}} at 32 kHz, frames x 2."""
    songs = {}
    for song, name in enumerate(("freeride", "MENU")):
        path = Path(game_path(game, f"MUSIC/{name}.wav"))
        mix, rate = sf.read(path, dtype="float32", always_2d=True)
        if rate != RATE or mix.shape[1] != 2:
            raise SystemExit(f"{path}: not the 32 kHz stereo file of the game")
        songs[song] = {"mix": mix}
        folder = work / "stems" / "htdemucs_ft" / name
        stems = ("drums", "bass", "vocals")
        if not all((folder / f"{s}.wav").is_file() for s in stems):
            print(f"separating {name}.wav, about two minutes ...", flush=True)
            import torch
            device = "mps" if torch.backends.mps.is_available() else "cuda" if torch.cuda.is_available() else "cpu"
            subprocess.run([sys.executable, "-m", "demucs", "-n", "htdemucs_ft", "-d", device, "--float32",
                            "-o", str(work / "stems.part"), str(path)], check=True)
            # Moved when complete: a stopped run must not leave cut files that count as done
            folder.mkdir(parents=True, exist_ok=True)
            for s in (*stems, "other"):
                made = work / "stems.part" / "htdemucs_ft" / path.stem / f"{s}.wav"  # named as the game spells it
                if made.is_file():
                    os.replace(made, folder / f"{s}.wav")

        def load(stem):
            data, r = sf.read(folder / f"{stem}.wav", dtype="float32", always_2d=True)
            if r != RATE:
                data = signal.resample_poly(data, RATE // 100, r // 100, axis=0).astype(np.float32)
            return stem, np.pad(data, ((0, max(0, len(mix) - len(data))), (0, 0)))[: len(mix)]
        with ThreadPoolExecutor(3) as pool:
            songs[song].update(pool.map(load, stems))
    return songs


def rms_db(x: np.ndarray) -> float:
    return 10 * np.log10(float(np.mean(np.square(x))) + 1e-12)


def cut(clip: Clip, songs: dict) -> None:
    song = songs[clip.song]
    a = int(round(clip.start())) - PRE
    tail = TAIL if clip.solo else PRE
    n = int(np.ceil((clip.bars * BAR[clip.song] + PRE + tail) / 64)) * 64

    def part(name):
        data = song[name][max(a, 0): a + n]
        return np.pad(data, ((max(0, -a), 0), (0, 0)))[:n]
    x = part("mix") if clip.stems in ("mix", "harmony", "drumless") else part(clip.stems)
    if clip.stems == "harmony":   # What is left without the others keeps every texture, unlike a separated "guitar"
        x = x - part("drums") - part("bass")
    if clip.stems == "drumless":
        x = x - part("drums")
    if clip.stems == "harmony" and clip.song == 1:
        x = x - part("vocals")
    x = np.pad(x, ((0, n - len(x)), (0, 0)))
    if clip.fill >= 0:
        bar, over = BAR[clip.song], RATE // 8
        to, frm = (PRE + int(round(b * bar)) - over for b in (clip.bars - 1, clip.fill))
        count = int(bar) + over
        up = np.minimum(1.0, np.arange(count) / over)[:, None]
        x[to: to + count] = x[to: to + count] * np.cos(up * np.pi / 2) + x[frm: frm + count] * np.sin(up * np.pi / 2)
    if clip.stems == "harmony":
        x = signal.sosfilt(signal.butter(2, 70, "highpass", fs=RATE, output="sos"), x, axis=0)
    if clip.stems == "bass":
        x = x.mean(1, keepdims=True)
    body = x[PRE: PRE + int(clip.bars * BAR[clip.song])]
    if clip.solo:
        x = even(x)
        body = x[PRE: PRE + int(clip.bars * BAR[clip.song])]
    gain = LOUDNESS[clip.layer] - rms_db(body)
    if clip.layer == DRUMS and clip.energy == 0:
        gain -= 7.0  # The quiet hats stay quiet
    if clip.solo:
        gain -= 1.5
    x = x * 10 ** (gain / 20)
    if clip.cut:
        last = PRE + int(clip.bars * BAR[clip.song]) - RATE // 50
        ramp = np.cos(np.linspace(0, np.pi / 2, RATE // 25))
        x[last - len(ramp): last] *= ramp[:, None]
        x[last:] = 0
    if clip.layer == DRUMS and np.mean((x[:, 0] - x[:, 1]) ** 2) < 0.12 * np.mean((x[:, 0] + x[:, 1]) ** 2):
        x = x.mean(1, keepdims=True)  # Next to nothing at the sides
    clip.pcm = limit(x)


def even(x: np.ndarray) -> np.ndarray:
    """A guitar alone: single hits far above the rest come down, they would jump out of a quiet mix and with every round."""
    hop = RATE // 50
    n = len(x) // hop
    level = np.sqrt((x[: n * hop] ** 2).mean(1).reshape(n, hop).mean(1)) + 1e-9
    level = np.array([level[max(0, i - 2): i + 3].max() for i in range(n)])
    usual = np.median(level[level > 0.1 * level.max()]) * 10 ** (3 / 20)
    gain = np.minimum(1.0, (usual / level) ** 0.75)
    gain = signal.sosfiltfilt(signal.butter(1, 4, fs=50, output="sos"), gain)
    return x * np.interp(np.arange(len(x)), (np.arange(n) + 0.5) * hop, gain)[:, None].astype(np.float32)


def limit(x: np.ndarray, ceiling: float = 0.84) -> np.ndarray:
    peak = float(np.max(np.abs(x)))
    return (x if peak <= ceiling else x * (ceiling / peak)).astype(np.float32)


def bed(entry, songs: dict) -> Clip:
    name, song, section, bar, bars, root, mood = entry
    clip = Clip(name, PAD, song, section, bar, 0, "mix", 0, mood, True)
    a = int(round(clip.start()))
    x = songs[song]["mix"][a: a + int(bars * BAR[song])].astype(np.float64)
    grain, over = 3 * RATE, 6  # Three seconds, six at a time
    hop = grain // over
    steps = BED_SECONDS * RATE // hop
    total = steps * hop
    window = np.sin(np.pi * (np.arange(grain) + 0.5) / grain)[:, None] ** 2
    rng = np.random.default_rng(zlib.crc32(name.encode()))
    out = np.zeros((total, 2))
    near = []
    for i in range(steps):  # On a circle: the end runs into the beginning by itself
        while True:         # Not a place that is sounding already, that would ring like a comb
            at = int(rng.integers(0, len(x) - grain))
            if all(abs(at - n) > RATE // 8 for n in near[-over:]):
                break
        near.append(at)
        piece = x[at: at + grain] * window
        out[(i * hop + np.arange(grain)) % total] += piece[:, ::-1] if i % 2 else piece
    f = np.fft.rfftfreq(total, 1 / RATE)  # On the circle too: no rumble, soft top
    shape = (f / 90) ** 2 / (1 + (f / 90) ** 2) / np.sqrt(1 + (f / 3200) ** 4)
    pitch = 69 + 12 * np.log2(np.maximum(f, 1.0) / 440)
    away = np.min([np.abs((pitch - note + 6) % 12 - 6) for note in (root, root + 7)], axis=0)  # Semitones
    shape *= 0.05 + 0.95 * np.exp(-(np.maximum(away - 0.25, 0) / 0.25) ** 2)
    out = np.fft.irfft(np.fft.rfft(out, axis=0) * shape[:, None], total, axis=0)
    clip.pcm = limit(out * 10 ** ((LOUDNESS[PAD] - rms_db(out)) / 20))[: total // 64 * 64]
    return clip


# ---------------------------------------------------------------------------------------------------------------------
# Which clips may sound together
# ---------------------------------------------------------------------------------------------------------------------


def chroma(clip: Clip) -> np.ndarray:
    """Bars x 12, amplitudes; a bed has one row. Pitch classes a quarter tone wide."""
    mono = clip.pcm.mean(1)
    if clip.layer == PAD:
        pieces = [mono]
    else:
        bar = BAR[clip.song]
        pieces = [mono[int(PRE + b * bar): int(PRE + (b + 1) * bar)] for b in range(clip.bars)]
    rows = []
    for p in pieces:
        n = 1 << 17
        power = np.abs(np.fft.rfft(p[:n] * np.hanning(min(len(p), n)), n)) ** 2
        f = np.fft.rfftfreq(n, 1 / RATE)
        keep = (f > (40 if clip.layer == BASS else 100)) & (f < (400 if clip.layer == BASS else 1800))
        midi = 69 + 12 * np.log2(f[keep] / 440)
        near = np.round(midi)
        row = np.zeros(12)
        np.add.at(row, near.astype(int) % 12, power[keep] / f[keep] * np.exp(-(((midi - near) / 0.3) ** 2)))
        row = np.sqrt(row)
        rows.append(row / (np.linalg.norm(row) + 1e-9))
    return np.array(rows)


def clash(a: Clip, b: Clip) -> float:
    """0 = no semitone between the two; the worst way in which their four-bar cycles can meet."""
    x, y = a.chroma, b.chroma
    n = min(4, len(x), len(y))
    worst = 0.0
    for i in range(0, max(1, len(x) - n + 1), 4):
        for j in range(0, max(1, len(y) - n + 1), 4):
            p, q = x[i: i + n], y[j: j + n]
            if len(p) < n or len(q) < n:
                continue
            p, q = np.where(p > 0.25, p, 0), np.where(q > 0.25, q, 0)
            d = np.mean(np.sum(p * np.roll(q, 1, 1) + p * np.roll(q, -1, 1), 1) / (np.sum(p * q, 1) + 0.5))
            worst = max(worst, float(d))
    return worst


def compatibility(clips: list) -> tuple:
    for c in clips:
        c.chroma = chroma(c)
    n = len(clips)
    value = np.zeros((n, n))
    for i in range(n):
        for j in range(i + 1, n):
            a, b = clips[i], clips[j]
            value[i, j] = value[j, i] = 0.0 if DRUMS in (a.layer, b.layer) else clash(a, b)
    # What the band itself plays together is the measure
    together = [value[i, j] for i in range(n) for j in range(i + 1, n)
                if DRUMS not in (clips[i].layer, clips[j].layer) and overlap(clips[i], clips[j]) and
                clips[i].layer != clips[j].layer]
    limit_ = float(np.percentile(together, 60))
    ok = value <= limit_
    for i in range(n):
        for j in range(n):
            a, b = clips[i], clips[j]
            if overlap(a, b):
                ok[i, j] = True
            if a.song != b.song and PAD not in (a.layer, b.layer):
                ok[i, j] = False  # Two tempos
            if a.layer == b.layer:
                ok[i, j] = True   # Never at the same time
    guitars = [i for i in range(n) if clips[i].layer == HARMONY]
    for i in guitars:  # Something has to carry the music over to every guitar
        beds = sum(ok[i, j] for j in range(n) if clips[j].layer == PAD)
        if beds < 2:
            raise SystemExit(f"{clips[i].name}: only {beds} beds fit")
    # For two guitars it says whether one may come after the other
    alike = follow(clips, guitars)
    for i in guitars:
        for j in guitars:
            # i after j. Alone, the last four bars of the old one are under the first four of the new one
            meet = overlapped(clips[j], clips[i]) if clips[i].solo and clips[j].solo and clips[i].song == clips[j].song else 0.0
            ok[i, j] = i == j or (alike[i, j] >= FOLLOW and meet <= limit_)
    for i in guitars:  # Each has some to go on with, one of them for a drive that stops
        for solo in (True, False):
            there = [j for j in guitars if j != i and clips[j].song == clips[i].song and (clips[j].solo or not solo)]
            if sum(ok[j, i] for j in there) < 2:
                for j in sorted(there, key=lambda k: overlapped(clips[i], clips[k]) - alike[i, k])[:2]:
                    ok[j, i] = True
    return ok, value, limit_


FOLLOW = 0.905
VERSION = 4


def follow(clips: list, guitars: list) -> np.ndarray:
    """How much alike the notes of two guitars are over their whole length. Below FOLLOW they are in different scales, one with
    an F and one with an F sharp, and one after the other sounds like the wrong song."""
    alike = np.zeros((len(clips), len(clips)))
    mean = {i: np.sqrt((clips[i].chroma ** 2).mean(0)) for i in guitars}
    for i in guitars:
        for j in guitars:
            alike[i, j] = mean[i] @ mean[j] / (np.linalg.norm(mean[i]) * np.linalg.norm(mean[j]))
    return alike


def overlapped(old: Clip, new: Clip) -> float:
    """Like clash(), for the last four bars of one clip and the first four of another."""
    p, q = (np.where(x > 0.25, x, 0) for x in (old.chroma[-4:], new.chroma[:4]))
    return float(np.mean(np.sum(p * np.roll(q, 1, 1) + p * np.roll(q, -1, 1), 1) / (np.sum(p * q, 1) + 0.5)))


def overlap(a: Clip, b: Clip) -> bool:
    if a.song != b.song or a.section != b.section or PAD in (a.layer, b.layer):
        return False
    return a.bar < b.bar + b.bars and b.bar < a.bar + a.bars


# ---------------------------------------------------------------------------------------------------------------------
# The file ("FPM2", little endian): header 32 bytes, 48 bytes for each clip, then the clips on 64-byte boundaries
# ---------------------------------------------------------------------------------------------------------------------


def write_pack(clips: list, ok: np.ndarray, path: Path, place: int = 0) -> int:
    """`place`: a flag for every clip that has a mood (kProcClipPlace, used by tools/own_music)."""
    if len(clips) > 128:
        raise SystemExit("more than 128 clips")
    with ThreadPoolExecutor(4) as pool:
        encoder()
        blobs = list(pool.map(lambda c: encode(c.pcm), clips))
    offset = -(-(32 + 48 * len(clips)) // 64) * 64
    table, body = b"", b""
    for i, (c, blob) in enumerate(zip(clips, blobs)):
        flags = (SOLO if c.solo else 0) | (RAW if c.stems == "mix" else 0) | (place if c.mood else 0)
        mask = sum(1 << j for j in range(len(clips)) if ok[i, j])
        table += struct.pack("<IBBBBHHIIIIHH", zlib.crc32(c.name.encode()), c.layer, c.pcm.shape[1], c.song, c.energy,
                             c.mood, 256, offset + len(body), len(blob), len(c.pcm), 0 if c.layer == PAD else PRE,
                             c.bars, flags) + mask.to_bytes(16, "little")
        body += blob + bytes(-len(blob) % 64)
    header = struct.pack("<IHHIIIII", 0x324D5046, VERSION, len(clips), RATE, offset + len(body), zlib.crc32(table),
                         int(round(BAR[0] * 256)), int(round(BAR[1] * 256))) + bytes(4)
    data = (header + table).ljust(offset, b"\0") + body
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(path.name + ".tmp")
    temporary.write_bytes(data)
    os.replace(temporary, path)
    path.with_suffix(".names").write_text("".join(f"{c.name}\n" for c in clips))  # For the logs of the renderer
    return len(data)


def in_git(path: Path) -> bool:
    return any((p / ".git").exists() for p in path.resolve().parents)


def main() -> int:
    home = Path.home() / "Projects/vita3k/runs/procedural-music"
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("-o", "--output", type=Path, default=home / "freeride_proc.pack")
    ap.add_argument("--game-dir", type=Path, default=Path.home() / "Projects/fuel-game")
    ap.add_argument("--work", type=Path, default=home, help="the separated songs are kept in WORK/stems")
    ap.add_argument("--stage-vita3k", action="store_true", help="copy the pack into the emulators' ux0:data/fuel/MUSIC")
    ap.add_argument("--report", type=Path, help="write names, layers and the clash table as JSON")
    ap.add_argument("--wavs", type=Path, help="also write every clip as a WAV into this folder")
    args = ap.parse_args()
    output = args.output.expanduser().resolve()
    if in_git(output) or in_git(args.work.expanduser() / "x"):
        print("refused: the pack holds retail audio and must stay outside git checkouts", file=sys.stderr)
        return 2
    songs = separate(args.game_dir.expanduser(), args.work.expanduser())
    clips = list(CLIPS)
    with ThreadPoolExecutor(4) as pool:
        list(pool.map(lambda c: cut(c, songs), clips))
        clips += pool.map(lambda e: bed(e, songs), BEDS)
    ok, value, limit_ = compatibility(clips)
    size = write_pack(clips, ok, output)
    print(f"{output}: {len(clips)} clips, {sum(len(c.pcm) for c in clips) / RATE / 60:.1f} min, {size / 2**20:.1f} MiB")
    if args.wavs:
        args.wavs.mkdir(parents=True, exist_ok=True)
        if in_git(args.wavs / "x"):
            raise SystemExit("refused: inside a git checkout")
        for c in clips:
            sf.write(args.wavs / f"{c.name}.wav", c.pcm, RATE)
    if args.report:
        args.report.write_text(json.dumps(dict(
            limit=limit_, clash=np.round(value, 3).tolist(), ok=ok.astype(int).tolist(),
            clips=[dict(name=c.name, layer=LAYERS[c.layer], song=c.song, energy=c.energy, bars=c.bars,
                        seconds=round(len(c.pcm) / RATE, 1), peak=round(float(np.abs(c.pcm).max()), 2),
                        rms=round(rms_db(c.pcm), 1), partners=[clips[j].name for j in range(len(clips))
                                                              if ok[i, j] and clips[j].layer != c.layer])
                   for i, c in enumerate(clips)]), indent=1))
    if args.stage_vita3k:
        data = os.environ.get("VITA3K_DATA", str(Path.home() / "Library/Application Support/Vita3K/Vita3K"))
        for root in (Path(data), Path.home() / "Projects/vita3k/runs/slots/2/data"):
            folder = root / "fs/ux0/data/fuel/MUSIC"
            if folder.is_dir():
                shutil.copy2(output, folder / "freeride_proc.pack")
                print("staged", folder / "freeride_proc.pack")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
