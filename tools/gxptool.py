#!/usr/bin/env python3
"""Reads compiled shader programs of the PS Vita on this computer: disassembly, layout, comparison. Needs git and a C compiler.

  tools/gxptool.py                      fetches and builds gxptool, if it is not there yet
  tools/gxptool.py COMMAND FILE...      runs it: disasm, dump, textcheck, eval, evalcmp, ... (without FILE it lists its commands)

FILE may also be one of our own files, which gxptool alone does not read:
  a .gxp of the shader cache            the program is taken out of its FXGP blob
  PACK:NAME                             a program of shadercache.pack or shadervariants.pack; a part of the name is enough

  tools/gxptool.py disasm shadervariants.pack:sg00082_dde505a7

In what disasm prints, `.secondary` runs once per draw and `.primary` once per pixel or vertex; see docs/SHADERS.md 11.12.
gxptool is part of VitaGX (https://github.com/Code-Grub/VitaGX, zlib licence). It is fetched at a fixed commit into .deps/ and
not copied into this repository.
"""
import os
import shutil
import struct
import subprocess
import sys
import tempfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
URL = 'https://github.com/Code-Grub/VitaGX.git'
COMMIT = '44a10c847cbc2d04a3c518852f4972e636547d25'  # 0.6.0, 2026-12-29
FOLDER = os.path.join(REPO, '.deps', 'gxptool')
PROGRAM = os.path.join(FOLDER, COMMIT[:12], 'gxptool')
SHOWN = 20


def build():
    compiler = os.environ.get('CC') or shutil.which('cc') or shutil.which('clang') or shutil.which('gcc')
    if not compiler or not shutil.which('git'):
        sys.exit('gxptool.py: needs git and a C compiler')
    os.makedirs(FOLDER, exist_ok=True)
    print('Fetching and building gxptool (%s)' % COMMIT[:12], file=sys.stderr)
    with tempfile.TemporaryDirectory(prefix='new-', dir=FOLDER) as work:  # moved into place when it is whole
        source = os.path.join(work, 'source')
        for command in (['init', '-q', source], ['-C', source, 'fetch', '-q', '--depth', '1', URL, COMMIT],
                        ['-C', source, 'checkout', '-q', '--detach', COMMIT]):
            subprocess.run(['git', *command], check=True)
        folder, made = os.path.join(source, 'tools', 'gxptool'), os.path.join(work, 'made')
        os.makedirs(made)
        files = sorted(os.path.join(folder, n) for n in os.listdir(folder) if n.endswith('.c'))
        subprocess.run([compiler, '-std=c99', '-O2', '-o', os.path.join(made, 'gxptool'), *files, '-lm'], check=True)
        shutil.copy(os.path.join(source, 'LICENSE'), made)
        shutil.copy(os.path.join(folder, 'README.md'), made)
        os.makedirs(os.path.dirname(PROGRAM), exist_ok=True)
        for name in ('LICENSE', 'README.md', 'gxptool'):
            os.replace(os.path.join(made, name), os.path.join(os.path.dirname(PROGRAM), name))


def program_of(blob, what):
    """The GXP program in an FXGP blob (src/gxm_shader_cache.cpp)."""
    size = struct.unpack_from('<I', blob, 12)[0] if len(blob) >= 64 else 0
    if blob[:4] != b'FXGP' or blob[64:68] != b'GXP\0' or 64 + size > len(blob):
        sys.exit('gxptool.py: %s is not a whole FXGP blob' % what)
    return blob[64:64 + size]


def from_pack(path, part):
    """Name and program of the one entry whose name holds `part` (format: tools/pack_shadercache.py)."""
    with open(path, 'rb') as f:
        pack = f.read()
    if pack[:4] != b'FXPK':
        sys.exit('gxptool.py: %s is not a shader pack' % path)
    count, table = struct.unpack_from('<2I', pack, 16)
    entries = {}
    for i in range(count):
        name, offset, size = struct.unpack_from('<48s2I', pack, table + 64 * i)
        entries[name.rstrip(b'\0').decode('ascii')] = (offset, size)
    found = [part] if part in entries else sorted(n for n in entries if part in n)
    if len(found) != 1:
        more = ['... and %d more' % (len(found) - SHOWN)] if len(found) > SHOWN else []
        sys.exit('\n  '.join(['gxptool.py: %d programs in %s have "%s" in their name' % (len(found), path, part)] + found[:SHOWN] + more))
    offset, size = entries[found[0]]
    return found[0], program_of(pack[offset:offset + size], found[0])


def plain(argument, work, number):
    """The argument, or the path of the program taken out of the file of ours that it names."""
    path, colon, part = argument.rpartition(':')
    if colon and not os.path.exists(argument) and os.path.isfile(path):
        name, program = from_pack(path, part)
    elif os.path.isfile(argument):
        with open(argument, 'rb') as f:
            if f.read(4) != b'FXGP':
                return argument
            f.seek(0)
            name, program = os.path.basename(argument), program_of(f.read(), argument)
    else:
        return argument
    out = os.path.join(work, str(number), name)  # evalcmp may get two files of one name
    os.makedirs(os.path.dirname(out))
    with open(out, 'wb') as f:
        f.write(program)
    return out


def main(arguments):
    if arguments[:1] in (['-h'], ['--help']):
        print(__doc__.strip())
        return 0
    if not os.path.isfile(PROGRAM):
        build()
    if not arguments:
        print(PROGRAM)
    with tempfile.TemporaryDirectory(prefix='gxptool_') as work:
        rest = [plain(a, work, i) for i, a in enumerate(arguments[1:])]
        return subprocess.run([PROGRAM, *arguments[:1], *rest]).returncode if arguments else 0


if __name__ == '__main__':
    try:
        sys.exit(main(sys.argv[1:]))
    except subprocess.CalledProcessError as error:
        sys.exit('gxptool.py: failed: ' + ' '.join(map(str, error.cmd)))
