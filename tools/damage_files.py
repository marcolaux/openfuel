#!/usr/bin/env python3
"""Damaged copies of files for tools/check_user_music.sh: bytes changed, pieces lost or doubled, cut off, a wrong ending.
usage: damage_files.py FROM TO COUNT SEED"""
import os
import random
import sys

source, target, count, seed = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
names = sorted(os.listdir(source))
r = random.Random(seed)
os.makedirs(target, exist_ok=True)
for i in range(count):
    name = names[i % len(names)]
    with open(os.path.join(source, name), "rb") as f:
        data = bytearray(f.read())
    if len(data) > 400000:  # The beginning is what matters, and it goes faster; an M4A has its index at the end
        data = data[:200000] + data[-200000:]
    for _ in range(r.choice((1, 3, 10, 60))):
        if len(data) < 32:
            break
        where = r.choice((min(len(data), 300), min(len(data), 6000), len(data), len(data)))
        at = r.randrange(where)
        if r.random() < 0.15:  # The index of an M4A
            at = max(0, len(data) - 1 - r.randrange(min(len(data), 9000)))
        kind = r.randrange(6)
        if kind < 3:
            data[at] = r.randrange(256)
        elif kind == 3:
            data[at:at + 4] = r.choice((b"\0\0\0\0", b"\xff\xff\xff\xff", b"\x7f\xff\xff\xff", b"\x80\0\0\0"))
        elif kind == 4:
            del data[at:at + r.randrange(1, 200)]
        else:
            data[at:at] = data[at:at + r.randrange(1, 200)]
    if r.random() < 0.1:
        del data[r.randrange(len(data) + 1):]
    stem, ending = os.path.splitext(name)
    if r.random() < 0.1:
        ending = os.path.splitext(r.choice(names))[1]
    with open(os.path.join(target, f"{i:04d}_{stem}{ending}"), "wb") as f:
        f.write(data)
