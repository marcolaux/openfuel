"""Whole races on the two riffs that were chosen (riffs.py: Motor and Diesel). grind.py OUT_FOLDER motor|diesel ... [--play N] [--again KIND,KIND]

Fuzz guitar, fuzz bass and a dirty sequencer play one line over a drum computer. The riff is the hook: it is the first thing one hears, stays on its root, comes back
the same all race long, goes up once in every four lines, and at first nobody plays over it. What makes it a piece: a second part that opens (chords, wide, another figure of the drums), a tune that joins
in the second round, a way out at the end of every four lines, less when nobody is near, and heavy chords over a doubled beat when it burns (fast lines sounded like a machine)."""
from __future__ import annotations

import sys
from dataclasses import dataclass, replace
from pathlib import Path

import bands
import idioms
import longroad
import races
from band import Hit, Phrase, compose, place
from idioms import CROOKED, CRY, HOWL, LOW, NEON, Crooked, row
from races import BASES, CHORDS, SKIES
from tone import echo, eq, level, room, tame

CHORDS |= {"e-": ("e", "g", "b", "d"), "CM": ("c", "e", "g", "b"), "d-": ("d", "f", "a", "c"), "FM": ("f", "a", "c", "e"), "a-": ("a", "c", "e", "g"), "GM": ("g", "b", "d", "f")}

# --- The two sheets. Numbers are semitones over the root, ^ with a fifth, x damped, _ held, - silent; a line has two bars --------------------------


@dataclass
class Sheet:
    title: str
    bpm: float
    root: str
    scale: str
    plain: list
    dark: list                  # The chords of the second part
    ask: str
    tell: tuple                 # Two ways to end the line, taken in turn
    turn: tuple                 # Every fourth line: the way back
    wide: tuple                 # Second part, over each chord
    wide_end: str
    burn: tuple                 # Wheel to wheel, lines in pairs
    calm: dict                  # Drums, two bars each
    beat: dict
    beat2: dict
    open: dict
    fast: dict
    fast2: dict
    head: tuple = (1.0, 0.5, 0.5, 1.0, 1.0)


SHEETS = {
    "motor": Sheet("Motor", 118, "e-", "e f g a b c d", [("e-", "e-", "a-", "e-"), ("e-", "e-", "GM", "e-")], [("CM", "d-", "FM", "e-"), ("a-", "CM", "d-", "FM"), ("CM", "a-", "FM", "e-")],
        "0 0 _ 0 0 _ 3 _ 0 0 _ 0 6 _ 5 _", ("0 0 _ 0 0 _ 3 _ 0 0 _ -2 _ _ _ _", "0 0 _ 0 0 _ 3 _ 0 0 _ 5 _ 3 _ _"),
        ("0 0 _ 3 _ _ 5 _ 6 _ 5 3 _ _ 1 _", "0 0 _ 0 0 _ 3 _ 6 _ 5 _ 3 _ 1 _", "0 0 _ 10 _ _ 7 _ 6 _ 5 3 _ 1 _ x"),
        ("0^ _ _ _ _ _ 0^ _ _ _ x x 0^ _ x x 0^ _ _ _ _ _ 0^ _ _ x 0 x 7 _ 5 _", "0^ _ _ _ x x 0^ _ _ _ _ _ x x 0 x 0^ _ _ _ x x 0^ _ _ _ _ _ 7 _ 5 _"),
        "0^ _ _ _ _ _ 0^ _ _ _ x x 0^ _ x x 0^ _ x 0^ _ x 0^ _ x 0^ _ x 0^ _ 0^ _",
        ("0^ _ 0 0 3^ _ 0 0 5^ _ 0 0 6^ _ 5^ _ 0^ _ 0 0 3^ _ 0 0 10 _ _ _ 7 _ 5 _", "0 0 0 0 3^ _ _ _ 0 0 0 0 5^ _ _ _ 0 0 0 0 6^ _ _ _ 5^ _ 3^ _ 1^ _ _ _", "0^ _ x 0^ _ x 3^ _ 0^ _ x 0^ _ x 6^ _ 5^ _ _ _ 3^ _ _ _ 0^ _ _ _ x x x x"),
        {"kick": "8..5.... ..6..... 8..5.... ..6.7...", "rim": "........ 7....... ........ 7.......", "hat": "5.4.5.4. 5.4.5.4. 5.4.5.4. 5.4.5.44"},
        {"kick": "9..79... ..79.... 9..79... ..7.9...", "rim": "........ 9....... ........ 9.......", "hat": "64646464 64646464 64646464 64646464", "bell": "........ ........ ........ ...6..6."},
        {"kick": "9..79... ..79..6. 9..79..7 ..7.9...", "rim": "........ 9....... ........ 9.......", "hat": "64646464 64646464 64646464 64646464", "snare": "......3. .....3.. ......3. .....4.5", "tom4": "........ ........ ........ ......7."},
        {"kick": "9.....9. ..9..... 9.....9. ..9...7.", "rim": "........ 9....... ........ 9.......", "ride": "8.5.8.5. 8.5.8.5. 8.5.8.5. 8.5.8.5.", "tom3": "........ .....5.. ........ .....56.", "tom4": "........ .......6 ........ .......8"},
        {"kick": "9..7..9. ..9..7.. 9..7..9. ..9..79.", "rim": "....9... ....9... ....9... ....9...", "open": "8...8... 8...8... 8...8... 8...8...", "hat": "..6.6.6. 6.6.6.6. ..6.6.6. 6.6.6.6.", "snare": ".......4 .4.....4 .......4 .4.....5"},
        {"kick": "9.9..9.. 9.9..9.. 9.9..9.. 9..9..9.", "rim": "....9... ....9... ....9... ....9..9", "open": "8...8... 8...8... 8...8... 8...8...", "bell": "..5...5. ..5...5. ..5...5. ..5...5.", "tom4": "........ ........ ........ .......8"}),
    "diesel": Sheet("Diesel", 98, "c-", "c db eb f g ab bb", [("c-", "c-", "f", "c-"), ("c-", "c-", "eb", "c-")], [("ab", "bb-", "db", "c-"), ("f", "ab", "bb-", "db"), ("ab", "f", "db", "c-")],
        "0^ _ _ x 0 _ 3 _ - - 0 _ 6 5 3 _", ("0^ _ _ x 0 _ 3 _ - - - x 10 _ 7 _", "0^ _ _ x 0 _ 3 _ - - 0 _ 1 _ 0 _"),
        ("0^ _ _ x 10 _ 7 _ - - 6 _ 5 _ 3 1", "0^ _ _ x 0 _ 3 _ 5 _ 6 5 _ 3 1 _", "0^ _ _ x 7 _ 10 _ - - 7 6 5 3 1 _"),
        ("0^ _ _ _ _ _ _ _ - - 0^ _ _ _ x x 0^ _ _ _ _ _ _ _ - - 7 _ 5 _ x x", "0^ _ _ _ _ _ 0^ _ _ _ _ _ x x 0 x 0^ _ _ _ _ _ 0^ _ _ _ - - 7 _ 5 _"),
        "0^ _ _ _ _ _ _ _ - - 0^ _ _ _ x x 0^ _ _ x 0^ _ _ x 0^ _ x 0^ _ x 0^ _",
        ("0^ _ x 0 3^ _ x 0 5^ _ x 0 6^ _ 5^ _ 0^ _ x 0 3^ _ x 0 10 _ _ _ 7 _ 5 _", "0^ _ 0 0 0^ _ 0 0 3^ _ _ _ 5^ _ _ _ 0^ _ 0 0 0^ _ 0 0 6^ _ 5^ _ 3^ _ 1^ _", "0^ _ _ 0 _ _ 3^ _ _ _ 0 _ 6^ _ 5^ _ 0^ _ _ 0 _ _ 3^ _ _ _ 1^ _ _ _ _ _"),
        {"kick": "8..4.... ..7..... 8..4.... ..7...5.", "rim": "........ 7....... ........ 7.......", "hat": "5.4.5.4. 5.4.5.4. 5.4.5.4. 5.4.5.4."},
        {"kick": "9..5.... ..9.6... 9..5.... ..9...7.", "rim": "........ 9....... ........ 9.......", "hat": "6.4.6.4. 6.4.6.4. 6.4.6.4. 6.4.6.44", "snare": "........ .....3.. ......3. .....4.4"},
        {"kick": "9..5...7 ..9.6... 9..5.... ..9..77.", "rim": "........ 9....... ........ 9.......", "hat": "6.4.6.4. 6.4.6.4. 6.446.4. 6.4.6.44", "snare": "......3. .....3.. ......3. .......5", "bell": "........ ........ ........ ...5..5."},
        {"kick": "9....... ..9..... 9.....7. ..9.....", "rim": "........ 9....... ........ 9.......", "ride": "8...6... 8...6... 8...6... 8...6...", "tom3": "........ ......5. ........ .....6..", "tom4": "........ .......6 ........ ......78"},
        {"kick": "9..7..9. ..9..... 9..7..9. ..9..7..", "rim": "....9... ....9... ....9... ....9...", "open": "8...8... 8...8... 8...8... 8...8...", "hat": "..6.6.6. 6.6.6.6. ..6.6.6. 6.6.6.6.", "snare": ".......3 .3.....4 .......3 .3....45"},
        {"kick": "9.9...9. .99..... 9.9...9. .99...9.", "rim": "....9... ....9... ....9... ....9...", "open": "8...8... 8...8... 8...8... 8...8...", "bell": "..5...5. ..5...5. ..5...5. ..5...5.", "tom4": "........ .......7 ........ .....7.8"},
        head=(1.5, 0.5, 1.0, 1.0))}


class Grind(Crooked):
    rest = (0,)                                             # In the first of four rounds the riff is alone (band.compose)

    def form(self, first=False):
        super().form(first)
        n = 0 if first else int(self.rng.integers(2))
        self.way = dict(tell=n, wide=int(self.rng.integers(2)), burn=int(self.rng.integers(3)), kit=n)

    def thin(self, tune, place):
        """The riff has the quick notes. Of the tune only a few stay, long ones, from one bar into the next: a call from far away, not a song."""
        keep, last = [], None
        for v in tune:
            bar = int(v.beat // 4)
            if bar != last or (place == 2 or bar % 4 == 1) and v.beat % 4 >= 2.5 and keep[-1].beat < 4 * bar + 2 and v.key != keep[-1].key:
                keep.append(replace(v))
            last = bar
        for a, b in zip(keep, keep[1:] + [None]):           # Until the next one, but never over the end of a line
            a.length = min((b.beat if b else a.beat + 4), 8 * (a.beat // 8 + 1)) - a.beat
        return keep

    def words(self, c, text):
        """One line of the sheet as notes over this chord."""
        words, root, notes = text.split(), self.low(c) + 12, []
        assert len(words) == 32, text
        for k, v in enumerate(words):
            if v in "_-":
                continue
            m = next((j for j in range(k + 1, 32) if words[j] != "_"), 32) - k
            if v == "x":
                notes.append((3 * k, "R", 3, 60, "x", root))
            else:
                notes.append((3 * k, v, 3 * m, 92 if k % 4 == 0 else 82, "P" if v[-1] == "^" else "", root + int(v.rstrip("^"))))
        return notes

    def write(self, c, then, i, place, level, push, fill):
        s, w, out = self.P.mood, self.way, []
        if level == 3:                                      # It burns: other words, doubled beat
            text, kit = s.burn[(w["burn"] + (i == 3) + (place == 2)) % len(s.burn)], (s.fast, s.fast2)[i % 2]
        elif place == 2:                                    # The second part
            text, kit = s.wide_end if i == 3 else s.wide[w["wide"]], s.open
            if level > 1:
                out.append(Phrase("ring", self.arpeggio(c, w["wide"], 6, 5), -2.0))
        else:
            text = s.ask + " " + (s.turn[(place + w["tell"]) % len(s.turn)] if i == 3 else s.tell[(i + w["tell"]) % 2 if place else i % 2 * w["tell"]])
            kit = s.calm if level == 1 else (s.beat, s.beat2)[(i + w["kit"]) % 2 if place else 0]
        if level == 1:                                      # Never bare: single strings far behind, and after a crash every line is a step nearer
            out.append(Phrase("ring", self.arpeggio(c, w["wide"], 6, 5), -3.0 + i))
        notes = self.words(c, text)
        out.append(Phrase(f"riff{level}", self.text(notes)))
        for t, _, m, v, how, k in notes:
            if how != "x" or level == 3:
                out.append(Hit(t, f"bass{level}", self.low(c) if how == "x" else k - 12, max(0.25, m / 12), 0.6 if how == "x" else v / 100))
        for k, x in kit.items():
            for t, v in row(x):
                out.append(Hit(t, k, None, strength=v))
        if i == 0:
            out.append(Hit(0, "crash", None, strength=0.85))
        if fill:
            self.fill(out, 72)
        return out


# --- The sound: what riffs.py mixed, as recordings of two bars ------------------------------------------------------------

fuzz = BASES["races"].phrases


def machine(r, text, gain=24, dark=4200):
    x = r.strings(bands.sharp(), text, "machine", feel=bands.STILL)
    x = bands.stereo(bands._even(bands.speaker(bands.fuzz(x, gain, 0.4, 0.15, low=60), "machine", 0.0, 1.4)))
    return eq(x, ("high", 60), ("bell", 700, 0.8, -4.0), ("low", dark))


def one_line(guitar, under):
    """Guitars and sequencer on one line, the machine `under` dB below."""
    def f(r, text):
        a, b = level(fuzz[guitar][1](r, text), -20), level(machine(r, text), -20 - under)
        n = min(len(a), len(b))
        return tame(eq(a[:n] + b[:n], ("bell", 600, 0.9, -1.5), ("bell", 3000, 0.7, -2.5)), 12)
    return f


def held_back(r, text):
    """Nobody near: the machine leads through a closed filter, the guitar is in the next room."""
    a, b = level(machine(r, text, 14, 1900), -20), level(fuzz["riff2"][1](r, text), -21.5)
    n = min(len(a), len(b))
    y = a[:n] + eq(b[:n], ("low", 3200))
    e = echo(y, 45 / r.piece.bpm, 0.3, 2000)
    return tame(y + e * 0.2 + room(y, "far shed", 1.6, 0.02, 2400) * 0.2, 11)


def two_drummers(level_, live):
    """The drum computer has the weight, a drummer of flesh plays along with it: ghost strokes, cymbals, the air of the room. `live`: dB below."""
    def f(r, text):
        a = level(bands.programmed(level_)(r, text), -20)
        b = level(eq(fuzz[f"drums{level_}"][1](r, text), ("high", 130), ("bell", 3500, 0.7, -2.0)), -20 - live)
        n = min(len(a), len(b))
        return tame(a[:n] + b[:n], 13)
    return f


SOUND = fuzz | {
    "riff1": (-20.5, held_back, 1.2), "riff2": (-17.5, one_line("riff3", 4.0), 0.9), "riff3": (-16.8, one_line("riff3", 5.0), 0.9),
    "bass1": (-20.5, fuzz["bass2"][1], 0.5), "bass2": (-19, fuzz["bass3"][1], 0.5), "bass3": (-18.5, fuzz["bass3"][1], 0.5),
    "drums1": (-20, two_drummers(2, 5.0), 1.6), "drums2": (-17.0, two_drummers(3, 4.0), 1.6), "drums3": (-16.3, two_drummers(3, 3.0), 1.6), "drums4": (-17.5, two_drummers(3, 3.0), 1.4)}

for word, s in SHEETS.items():
    B = replace(BASES["races"], name=word, bpm=s.bpm, phrases=SOUND, chords=CHORDS, scale=s.scale, plain=s.plain, dark=s.dark, idiom=Grind, layers=SKIES and BASES["races"].layers,
                leads={1: [[(NEON, -12, 0.0)]], 2: [[(LOW, -12, -1.0)], [(CRY, -12, -1.5)]], 3: [[(HOWL, -12, 0.0)]]}, feel=replace(CROOKED.feel, swing=0.0))
    B.apart, B.tune_voices, B.crash = True, CROOKED.tune_voices, bands.CRASH["synth"]
    idioms.ALL[word] = BASES[word] = B


def character(word):
    if word == "longroad":
        return longroad.character()
    s = SHEETS[word]
    P = replace(BASES[word], space=0.08)
    P.apart, P.tune_voices, P.crash, P.sky, P.mood, P.tape, P.few, P.head = True, CROOKED.tune_voices, bands.CRASH["synth"], "cath", s, 0, (0, 1, 2, 3), s.head
    P.layers = {k.split("@")[0]: v for k, v in BASES[word].layers.items() if k.endswith("@cath")}
    return P


def main():
    args = sys.argv[1:]
    take = lambda k, d: args.pop(args.index(k) + 1) if k in args else d
    again, evening = take("--again", "").split(","), take("--play", "1")
    args = [a for a in args if not a.startswith("--")]
    folder = Path(args[0])
    folder.mkdir(parents=True, exist_ok=True)
    for word in args[1:]:
        P = character(word)
        s = compose(P, f"{word} evening {evening}", set())
        races.play(word, {word: (P, s, place(P, s, word))}, folder, again)


if __name__ == "__main__":
    import grind
    grind.main()
