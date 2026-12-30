#!/usr/bin/env python3
"""Are the shader programs that races used on the list a first start reads (usedshaders.txt beside the packs)?

usage: check_used_shaders.py PACKDIR LIST...

PACKDIR  shadervariants.pack and usedshaders.txt of the VPK (tools/renew_shader_set.sh)
LIST     usedshaders.txt files of tours, from a console or from an emulator slot; also folders, which are searched for *usedshaders*.txt

A program that is in the pack but not on the list is read in the middle of a race. Names of older programs, which the pack no longer
has, are counted and passed over. exit 0: all there, 1: some are missing, 2: cannot check.
"""
import os
import re
import struct
import sys

LINE = re.compile(r'([01]) ([0-9a-f]+) ([fv])_([0-9a-f]+)_[0-9a-f]+\.gxp$')
PRESETS = ('Performance', 'Quality')


def programs_of(names):
    """(stage, key, hash of the text) of the variants with these file names."""
    found = set()
    for name in names:
        m = re.match(r'([sw]).([0-9a-f]+)_([0-9a-f]+)_[0-9a-f]+\.gxp$', name)
        if m:
            found.add(('f' if m[1] == 's' else 'v', int(m[2], 16), m[3]))
        elif name.startswith('fo_'):
            found.add(('f', 1, name.split('_')[1]))
    return found


def program(line):
    m = LINE.match(line)
    return m[3], int(m[2], 16), m[4]


def pack_programs(path):
    with open(path, 'rb') as fh:
        data = fh.read()
    if data[:4] != b'FXPK':
        sys.exit('not a shader pack: ' + path)
    count, table = struct.unpack_from('<I', data, 16)[0], struct.unpack_from('<I', data, 20)[0]
    return programs_of(data[table + i * 64:table + i * 64 + 48].split(b'\0')[0].decode('ascii') for i in range(count))


def used(path):
    with open(path, encoding='ascii', errors='replace') as fh:
        lines = [line.strip() for line in fh]
    return {(int(line[0]), program(line)) for line in lines if LINE.match(line)}


def main():
    if len(sys.argv) < 3 or sys.argv[1].startswith('-'):
        print(__doc__)
        return 2
    folder, lists = sys.argv[1], []
    for path in sys.argv[2:]:
        if os.path.isdir(path):
            lists += sorted(os.path.join(at, n) for at, _, names in os.walk(path) for n in names if re.fullmatch(r'.*usedshaders.*\.txt', n))
        else:
            lists.append(path)
    shipped_path = os.path.join(folder, 'usedshaders.txt')
    missing_files = [p for p in [os.path.join(folder, 'shadervariants.pack')] + lists if not os.path.isfile(p)]
    if missing_files or not lists:
        print('cannot check, not there: ' + (', '.join(missing_files) or 'a list'))
        return 2
    pack = pack_programs(os.path.join(folder, 'shadervariants.pack'))
    shipped = used(shipped_path) if os.path.isfile(shipped_path) else set()
    lost, old = {}, set()
    for path in lists:
        for entry in used(path):
            if entry[1] not in pack:
                old.add(entry)
            elif entry not in shipped:
                lost.setdefault(entry, path)
    gone = {e for e in shipped if e[1] not in pack}
    print('shader list: %d programs shipped, %d lists of tours, %d names of older programs passed over' % (len(shipped), len(lists), len(old)))
    if gone:
        print('WARNING: %d programs of the shipped list are not in the pack' % len(gone))
    for quality, preset in enumerate(PRESETS):
        some = sorted(e for e in lost if e[0] == quality)
        if some:
            print('WARNING: %d programs that a tour used in %s are NOT ON THE LIST, a race reads them while it runs:' % (len(some), preset))
            for e in some[:12]:
                print('    %d %x %s_%s   (%s)' % (e[0], e[1][1], e[1][0], e[1][2], lost[e]))
            if len(some) > 12:
                print('    and %d more' % (len(some) - 12))
    return 1 if lost or gone else 0


if __name__ == '__main__':
    sys.exit(main())
