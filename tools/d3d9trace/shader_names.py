#!/usr/bin/env python3
"""Map shader bytecode to the retail source permutation.

The game stores every compiled shader in its cache directory as
`<file>#<entry>#<crc of the define set>8d#.{vsc,psc}`; the shader library oracle in
fuel-tools (`shaderlib/programs.tsv`) lists every define set, and the CRC of 0x00876CA0 is reproduced here.
Writes `<fnv1a64 of bytecode> <stage> <file> <entry> <define sets, joined with |>`.

usage: shader_names.py CACHE_DIR FUEL_TOOLS/shaderlib OUT.tsv
"""
import collections
import os
import struct
import sys


def fnv(data):
    h = 0xCBF29CE484222325
    for b in data:
        h = ((h ^ b) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def crc(text):
    """The engine's name hash: MSB-first polynomial, processed like the reflected one, no pre/post inversion."""
    c = 0
    for ch in text.lower().encode():
        c = (c >> 8) ^ CRC_TABLE[(ch ^ c) & 0xFF]
    return c


def make_table():
    table = []
    for i in range(256):
        c = i << 24
        for _ in range(8):
            c = ((c << 1) ^ (0x04C11DB7 if c & 0x80000000 else 0)) & 0xFFFFFFFF
        table.append(c)
    return table


CRC_TABLE = make_table()


def programs(shaderlib):
    """(stage, stem, entry, crc) -> (file, entry, defines); crc = crc(file) + crc(entry) + sum of crc(define)."""
    out = {}
    for tsv in ('programs.tsv', 'orphans.tsv'):
        for line in open(os.path.join(shaderlib, tsv)).read().splitlines()[1:]:
            stage, file, entry, defines = (line.split('\t') + [''])[:4]
            total = crc(file) + crc(entry) + sum(crc(d) for d in defines.split('#') if d)
            out[(stage, file.rsplit('.', 1)[0].lower(), entry.lower(), total & 0xFFFFFFFF)] = (file, entry, defines)
    return out


def main():
    cache, shaderlib, dest = sys.argv[1:4]
    known = programs(shaderlib)
    rows = collections.defaultdict(list)
    missing = 0
    for name in sorted(os.listdir(cache)):
        parts = name.split('#')
        if len(parts) != 4:
            continue
        stage = 'VS' if parts[3] == '.vsc' else 'PS'
        blob = open(os.path.join(cache, name), 'rb').read()
        size = struct.unpack_from('<I', blob, 8)[0]
        code = blob[12:12 + size]
        rec = known.get((stage, parts[0].lower(), parts[1].lower(), int(parts[2][:-2], 16)))
        if rec is None:
            missing += 1
            rec = (parts[0], parts[1], '?' + parts[2][:-2])
        rows[(fnv(code), stage)].append(rec)
    with open(dest, 'w') as f:
        for (h, stage), recs in sorted(rows.items()):
            for file, entry in sorted({r[:2] for r in recs}):
                defs = sorted({r[2] for r in recs if r[:2] == (file, entry)}, key=lambda d: (len(d), d))
                f.write(f'{h:016x}\t{stage}\t{file}\t{entry}\t{"|".join(defs)}\n')
    print(f'{len(rows)} distinct shaders, {missing} cache files without a known define set')


if __name__ == '__main__':
    main()
