#!/usr/bin/env python3
"""Make the shader packs of a release from a complete pre-build (tools/prebuild_shaders.sh).

The result (shadercache.pack, shadervariants.pack, index.txt, shaders.txt) is not bound to this machine: the identity of
libshacccg.suprx is zero everywhere, so it loads on a console with another copy of the compiler or with none. It holds
the programs of the Performance and Quality presets; the ones only Original asks for are left out. With --used also usedshaders.txt.
It goes into the outgoing tree of a release as data/shaders/, never into this repository. See docs/SHADERS.md, "Shipped packs".
"""

import argparse
import hashlib
import os
import re
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_used_shaders  # noqa: E402
import pack_shadercache as base  # noqa: E402

PACK_HEADER = 32
BLOB_COMPILER_TAG = 56  # offset in the blob header, which no checksum covers


def neutral_pack(cache_dir, names):
    """A pack of these blobs without any compiler identity."""
    data, count, vtag, _ = base.build_pack_bytes(cache_dir, 0, names)
    data = bytearray(data)
    table = struct.unpack_from('<I', data, 20)[0]
    for i in range(count):
        offset = struct.unpack_from('<I', data, table + i * 64 + 48)[0]
        struct.pack_into('<I', data, offset + BLOB_COMPILER_TAG, 0)
    struct.pack_into('<I', data, 12, 0)
    struct.pack_into('<I', data, 24, zlib.crc32(bytes(data[PACK_HEADER:])) & 0xFFFFFFFF)
    return bytes(data), count, vtag


def read_list(path):
    with open(path, 'r', encoding='ascii') as fh:
        return sorted({line.strip() for line in fh if line.strip()})


def main():
    data_root = os.path.join(base.DATA, 'fs', 'ux0', 'data', 'fuelgx')
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--cache-dir', default=os.path.join(data_root, 'shadercache'),
                    help='shader cache of the complete pre-build (index.txt and *.gxp)')
    ap.add_argument('--list', default=os.path.join(data_root, 'shadervariants_release.txt'),
                    help='the variants of Performance and Quality, written by the pre-build')
    ap.add_argument('--out', default=os.path.expanduser('~/Projects/vita3k/runs/release-prep/shaders'),
                    help='output folder, outside any git repository')
    ap.add_argument('--compiler', metavar='FILE', help='the libshacccg.suprx that compiled them, to name it in shaders.txt')
    ap.add_argument('--used', metavar='FILE', nargs='*', default=[],
                    help='usedshaders.txt of a tour on a console: what a first launch reads while it loads (names only)')
    args = ap.parse_args()

    cache_dir = os.path.abspath(args.cache_dir)
    out = os.path.abspath(args.out)
    base.check_not_in_repo(cache_dir)
    base.check_not_in_repo(out)
    repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    if os.path.commonpath([out, repo]) == repo:
        sys.exit('refusing to write the packs into this repository: ' + out)
    index_path = os.path.join(cache_dir, 'index.txt')
    for path in (index_path, args.list):
        if not os.path.isfile(path):
            sys.exit('not found: %s (run tools/prebuild_shaders.sh first)' % path)

    _, programs = base.parse_index_blobs(index_path)
    variants = read_list(args.list)
    if not programs or not variants:
        sys.exit('nothing to pack')

    os.makedirs(out, exist_ok=True)
    files, report, vtags = [], [], set()
    for pack_name, names in (('shadercache.pack', programs), ('shadervariants.pack', variants)):
        data, count, vtag = neutral_pack(cache_dir, names)
        vtags.add(vtag)
        files.append((pack_name, data))
        report.append('%s: %d programs, %d bytes' % (pack_name, count, len(data)))
    if len(vtags) != 1:
        sys.exit('the two packs are of different program versions: ' + ', '.join('%08x' % t for t in vtags))
    version = vtags.pop()

    with open(index_path, 'r', encoding='utf-8') as fh:
        lines = fh.read().split('\n')
    lines = ['compiler 00000000' if line.startswith('compiler ') else line for line in lines]
    files.append(('index.txt', '\n'.join(lines).encode('utf-8')))

    if args.used:
        # "<quality> <key> <program>"; Performance and Quality alone, as the packs
        used = sorted({line.strip() for path in args.used for line in open(path, encoding='ascii', errors='replace')
                       if re.fullmatch(r'[01] [0-9a-f]+ [fv]_[0-9a-f]+_[0-9a-f]+\.gxp', line.strip())})
        there = check_used_shaders.programs_of(variants)
        named = len(used)
        used = [line for line in used if check_used_shaders.LINE.match(line) and check_used_shaders.program(line) in there]
        print('usedshaders.txt: %d names of older programs left out' % (named - len(used)))
        files.append(('usedshaders.txt', ('\n'.join(used) + '\n').encode('ascii')))
        report.append('usedshaders.txt: %d programs' % len(used))

    compiler = 'libshacccg.suprx'
    if args.compiler:
        raw = open(args.compiler, 'rb').read()
        compiler += ', %d bytes, sha256 %s' % (len(raw), hashlib.sha256(raw).hexdigest())
    text = ['FUEL for PS Vita: ready-made shader programs.',
            'Copy %s to ux0:data/fuelgx/shadercache/' % ', '.join(name for name, _ in files),
            '',
            'program version: %08x' % version,
            'compiled by: ' + compiler] + report + ['']
    text += ['sha256 %s  %s' % (hashlib.sha256(data).hexdigest(), name) for name, data in files]
    files.append(('shaders.txt', ('\n'.join(text) + '\n').encode('ascii')))

    for name, data in files:
        tmp = os.path.join(out, name + '.tmp')
        with open(tmp, 'wb') as fh:
            fh.write(data)
        os.replace(tmp, os.path.join(out, name))
    print('\n'.join(report))
    print('%.1f MiB, program version %08x -> %s' % (sum(len(d) for _, d in files) / 1048576.0, version, out))


if __name__ == '__main__':
    main()
