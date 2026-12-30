#!/usr/bin/env python3
"""pack_shadercache.py - pack compiled FXGP shader cache blobs into a single shadercache.pack file.

  python3 tools/pack_shadercache.py [--cache-dir DIR] [--vita [HOST]]

Reads validated FXGP *.gxp blobs listed in <cache-dir>/index.txt (default <Vita3K data>/fs/ux0/data/fuelgx/shadercache),
writes <cache-dir>/shadercache.pack in the FXPK v1 binary format read by src/gxm_shader_cache.cpp, and optionally
uploads shadercache.pack over vitacompanion FTP (:1337) to /ux0:/data/fuelgx/shadercache/shadercache.pack on PS Vita.
Refuses to read or write inside any repository.
"""
import argparse
import ftplib
import os
import struct
import sys
import zlib

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # also under python3 -I
import local_env  # noqa: E402

HOME = os.path.expanduser('~')
DATA = os.environ.get('VITA3K_DATA', os.path.join(HOME, 'Library', 'Application Support', 'Vita3K', 'Vita3K'))
FORBIDDEN_REPOS = ('fuel-vita', 'fuel-tools', 'fuel-game', 'FUELDecompilation', 'fuel-wt')

PACK_MAGIC = b'FXPK'
PACK_FORMAT = 1
BLOB_MAGIC = b'FXGP'
BLOB_FORMAT = 1


def check_not_in_repo(path):
    for candidate in (os.path.abspath(path), os.path.realpath(path)):
        low = (candidate + os.sep).lower()
        for repo in FORBIDDEN_REPOS:
            for base in ('projects', 'Projects'):
                if (os.path.join(HOME, base, repo) + os.sep).lower() in low:
                    sys.exit('refusing to touch game-derived cache inside a repository: ' + path)


def parse_index_blobs(index_path):
    compiler_tag = 0
    blobs = set()
    with open(index_path, 'r', encoding='utf-8') as fh:
        first = fh.readline().strip()
        if first != 'fuelgx-shader-index 1':
            sys.exit('unexpected index header in ' + index_path)
        for line in fh:
            s = line.rstrip('\r\n')
            if s.startswith('compiler '):
                compiler_tag = int(s.split()[1], 16)
            elif '\t' in s:
                parts = s.split('\t')
                if len(parts) == 5 and parts[1] == 'o' and parts[2] != '-':
                    blobs.add(parts[2])
    return compiler_tag, sorted(blobs)


def build_pack_bytes(cache_dir, compiler_tag, blob_names):
    entries = []
    payload = bytearray()
    vtag = None

    for name in blob_names:
        bpath = os.path.join(cache_dir, name)
        if not os.path.isfile(bpath):
            sys.exit('missing blob referenced by index.txt: ' + bpath)
        raw = open(bpath, 'rb').read()
        if len(raw) < 64 or raw[:4] != BLOB_MAGIC:
            sys.exit('invalid FXGP blob header: ' + bpath)
        fmt, stage, prog_sz, meta_sz, _text_len, blob_vtag, prog_crc = struct.unpack_from('<7I', raw, 4)
        meta_crc, blob_ctag, _res = struct.unpack_from('<3I', raw, 52)
        if fmt != BLOB_FORMAT:
            sys.exit('unexpected FXGP format %d in %s' % (fmt, bpath))
        meta_off = 64 + ((prog_sz + 3) & ~3)
        if meta_off + meta_sz != len(raw):
            sys.exit('corrupt FXGP size layout in ' + bpath)
        if (zlib.crc32(raw[64:64 + prog_sz]) & 0xFFFFFFFF) != prog_crc:
            sys.exit('program CRC mismatch in ' + bpath)
        if (zlib.crc32(raw[meta_off:meta_off + meta_sz]) & 0xFFFFFFFF) != meta_crc:
            sys.exit('meta CRC mismatch in ' + bpath)
        if vtag is None:
            vtag = blob_vtag
        elif vtag != blob_vtag:
            sys.exit('mixed vtag values across blobs (%08x vs %08x)' % (vtag, blob_vtag))
        if compiler_tag == 0 and blob_ctag != 0:
            compiler_tag = blob_ctag

        offset = 32 + len(payload)
        payload.extend(raw)
        pad16 = (16 - (len(payload) & 15)) & 15
        if pad16:
            payload.extend(b'\x00' * pad16)

        enc_name = name.encode('ascii')
        if len(enc_name) >= 48:
            sys.exit('blob name exceeds 47 bytes: ' + name)
        entries.append((enc_name, offset, len(raw), stage))

    table_offset = 32 + len(payload)
    for enc_name, offset, size, stage in entries:
        name_padded = enc_name + b'\x00' * (48 - len(enc_name))
        payload.extend(struct.pack('<48s4I', name_padded, offset, size, stage, 0))

    total_bytes = 32 + len(payload)
    payload_crc = zlib.crc32(payload) & 0xFFFFFFFF
    header = struct.pack('<4s7I', PACK_MAGIC, PACK_FORMAT, vtag or 0, compiler_tag,
                         len(entries), table_offset, payload_crc, total_bytes)
    return header + bytes(payload), len(entries), vtag or 0, compiler_tag


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--cache-dir', default=os.path.join(DATA, 'fs', 'ux0', 'data', 'fuelgx', 'shadercache'),
                    help='shader cache folder containing index.txt and *.gxp blobs')
    ap.add_argument('--vita', nargs='?', const=local_env.vita_host(), metavar='HOST',
                    help='also upload shadercache.pack over FTP to PS Vita (default: $VITA_HOST, tools/local.env.example)')
    ap.add_argument('--list', metavar='FILE',
                    help='also pack the blobs named in FILE (tools/prebuild_shaders.sh) into shadervariants.pack')
    ap.add_argument('--ftp-port', type=int, default=1337)
    ap.add_argument('--vita-cache-dir', default='/ux0:/data/fuelgx/shadercache')
    args = ap.parse_args()
    if args.vita == '':
        sys.exit('no console address: give --vita HOST, set VITA_HOST, or see tools/local.env.example')

    cache_dir = os.path.abspath(args.cache_dir)
    check_not_in_repo(cache_dir)
    index_path = os.path.join(cache_dir, 'index.txt')
    if not os.path.isfile(index_path):
        sys.exit('index.txt not found in ' + cache_dir)

    compiler_tag, blob_names = parse_index_blobs(index_path)
    if not blob_names:
        sys.exit('no compiled blobs listed in ' + index_path)

    packs = [('shadercache.pack', blob_names)]
    if args.list:
        with open(args.list, 'r', encoding='ascii') as fh:
            packs.append(('shadervariants.pack', sorted({line.strip() for line in fh if line.strip()})))
    paths = []
    for pack_name, names in packs:
        pack_bytes, count, vtag, ctag = build_pack_bytes(cache_dir, compiler_tag, names)
        pack_path = os.path.join(cache_dir, pack_name)
        tmp_path = pack_path + '.tmp'
        with open(tmp_path, 'wb') as fh:
            fh.write(pack_bytes)
        os.replace(tmp_path, pack_path)
        paths.append(pack_path)
        print('packed %d blobs (%.2f MiB, vtag=%08x, compiler=%08x) -> %s' % (
            count, len(pack_bytes) / (1024.0 * 1024.0), vtag, ctag, pack_path))

    if args.vita:
        remote_dir = '/' + args.vita_cache_dir.strip('/')
        if not remote_dir.lower().startswith('/ux0:/data/'):
            sys.exit('refusing remote path outside /ux0:/data/: ' + remote_dir)
        ftp = ftplib.FTP()
        ftp.connect(args.vita, args.ftp_port, timeout=60.0)
        ftp.login()
        try:
            # The index belongs to the pack: without a fitting one every request is translated again at the start.
            for path in paths + [index_path]:
                remote = remote_dir + '/' + os.path.basename(path)
                with open(path, 'rb') as fh:
                    ftp.storbinary('STOR ' + remote, fh, blocksize=262144)
                print('uploaded -> vita://%s:%d%s' % (args.vita, args.ftp_port, remote))
        finally:
            try:
                ftp.quit()
            except Exception:
                ftp.close()


if __name__ == '__main__':
    main()
