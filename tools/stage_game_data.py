#!/usr/bin/env python3
"""stage_game_data.py - copy retail FUEL .DPC archives and .tsc scripts into Vita3K or PS Vita ux0:/data/fuel/.

  python3 tools/stage_game_data.py [--game-dir DIR] [--dest DIR] [--vita [HOST]] [--dpc RELPATH ...] [--ingame] [--e4b] [--e8] [--e9] [--full] [--procedural-music] [--only-procedural-music] [--no-procedural-music] [--no-tsc] [--no-audio] [--force]

Writes selected retail game files under DEST (default <Vita3K data>/fs/ux0/data/fuel), or uploads them over
vitacompanion FTP (:1337) to physical PS Vita /ux0:/data/fuel when --vita [HOST] is passed, preserving their
relative directory structure (e.g. DATAS/FONTES.DPC, User.tsc, GameTsc/..., Param/...). On macOS local staging,
files are staged with APFS copy-on-write clones (`cp -c`) when source and destination share a volume, falling back to
regular copies otherwise; unchanged files are skipped unless --force is passed.
  Default starter set: DATAS/FONTES.DPC, DATAS/FONTESR.DPC, DATAS/LMENU.DPC, DATAS/RTCSYS.DPC,
                       DATAS/P_BUGGY.DPC, DATAS/P_MOTO.DPC, DATAS/LWYOMING.DPC, plus root *.tsc,
                       GameTsc/**/*.tsc, Param/**/*.tsc, and AutoGamePlay/**/*.tsc.
  --ingame:            stage the starter set plus retail 3D menu, vehicle, and world .DPC archives.
  --e4b:               stage --ingame set plus Stage E4b USA1.DPC, SHARED.DPC, RTC cutscenes, and the menu music.
  --e8:                stage --e4b set plus Stage E8 DATAS/PILOT.DPC and multi-category vehicle DPCs
                       (DATAS/{BIKE,QUAD,BUGGY,TRUCK,MUSCLE,SUV}.DPC).
  --e9:                stage --e8 set plus DATAS/BONUS1.DPC, DATAS/TRAFFIC_TM.DPC, all WORLD/*.DPC sectors,
                       trtext/*.pc localization tables, AutoMesh/*.txt procedural prop rules, and --retail assets.
  --retail:            stage all MUSIC/*.wav, all RTC/*.DPC, and WORLD/GLOBAL.DPC.
  --dpc RELPATH:       repeatable; stage specific .DPC archive(s) relative to --game-dir instead of the starter set.
  --full:              stage all .DPC archives, .tsc scripts (unless --no-tsc), and MUSIC/*.wav audio
                       (unless --no-audio) under --game-dir.
  --procedural-music:  also build (if missing) and stage MUSIC/freeride_proc.pack via tools/build_procedural_music.py
                       (enabled automatically for --e9, --retail, and --full unless --no-audio or --no-procedural-music).
  --only-procedural-music:
                       build (if missing) and stage ONLY MUSIC/freeride_proc.pack (~14 MiB) to Vita3K or --vita.
  --no-procedural-music:
                       skip building/staging MUSIC/freeride_proc.pack during --e9 / --retail / --full.
  --no-tsc:            skip copying .tsc scripts.
  --no-audio:          skip copying audio files.
  --force:             re-copy/re-clone files even when destination size and mtime match source.

Retail assets are written ONLY into the emulator's ux0:/data/fuel/ directory (or --dest), NEVER into any repository.
"""
import argparse
import ftplib
import os
import posixpath
import shutil
import socket
import subprocess
import sys
import time

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # also under python3 -I
import local_env  # noqa: E402

HOME = os.path.expanduser('~')
DATA = os.environ.get('VITA3K_DATA', os.path.join(HOME, 'Library', 'Application Support', 'Vita3K', 'Vita3K'))

FORBIDDEN_REPOS = ('fuel-vita', 'fuel-tools', 'fuel-game', 'FUELDecompilation', 'fuel-wt')

STARTER_DPCS = (
    'DATAS/FONTES.DPC',
    'DATAS/FONTESR.DPC',
    'DATAS/LMENU.DPC',
    'DATAS/RTCSYS.DPC',
    'DATAS/P_BUGGY.DPC',
    'DATAS/P_MOTO.DPC',
    'DATAS/LWYOMING.DPC',
)

INGAME_DPCS = STARTER_DPCS + (
    'WORLD/MENU.DPC',
    'WORLD/GLOBAL.DPC',
    'WORLD/USA1_HUB_SALTLAKE_37923066.DPC',
    'WORLD/USA1_HUB_BOYSENCANYON_180211D4.DPC',
    'WORLD/USA1_CR1_57AD4EF1.DPC',
    'DATAS/VEH.DPC',
    'WORLD/CHALGE1.DPC',
)

E4B_DPCS = INGAME_DPCS + (
    'DATAS/SHARED.DPC',
    'WORLD/USA1.DPC',
    'RTC/THE_INTRO.DPC',
    'RTC/HUB_SALT_LAKE.DPC',
    'RTC/TELEPORT_HELICO.DPC',
    'RTC/TR_DEATH.DPC',
)

E8_DPCS = E4B_DPCS + (
    'DATAS/PILOT.DPC',
    'DATAS/BIKE.DPC',
    'DATAS/QUAD.DPC',
    'DATAS/BUGGY.DPC',
    'DATAS/TRUCK.DPC',
    'DATAS/MUSCLE.DPC',
    'DATAS/SUV.DPC',
)

E9_EXTRA_DPCS = (
    'DATAS/BONUS1.DPC',
    'DATAS/TRAFFIC_TM.DPC',
)

E4B_AUDIO = (
    'MUSIC/MENU.wav',
    'MUSIC/TrackLoading.wav',
)


def default_game_dir():
    env_dir = os.environ.get('FUEL_GAME_DIR')
    if env_dir:
        return env_dir
    upper = os.path.join(HOME, 'Projects', 'fuel-game')
    if os.path.isdir(upper):
        return upper
    return os.path.join(HOME, 'projects', 'fuel-game')


def check_dest_not_in_repo(path):
    forbidden_lower = {r.lower() for r in FORBIDDEN_REPOS}
    for candidate in (os.path.abspath(path), os.path.realpath(path)):
        parts = [p.lower() for p in candidate.split(os.sep) if p]
        if any(p in forbidden_lower for p in parts):
            sys.exit('refusing to write game-derived data inside a repository: ' + path)
        cand_low = (candidate + os.sep).lower()
        for repo in FORBIDDEN_REPOS:
            for base in ('projects', 'Projects'):
                prefix = (os.path.join(HOME, base, repo) + os.sep).lower()
                if prefix in cand_low:
                    sys.exit('refusing to write game-derived data inside a repository: ' + path)


def resolve_case_insensitive(root, relpath):
    norm = relpath.replace('\\', '/').strip('/')
    if not norm:
        return None
    parts = norm.split('/')
    if any(p in ('', '.', '..') for p in parts):
        sys.exit('refusing invalid relative path: ' + relpath)
    cur = root
    matched = []
    for part in parts:
        exact = os.path.join(cur, part)
        if os.path.exists(exact):
            cur = exact
            matched.append(part)
            continue
        if not os.path.isdir(cur):
            return None
        want = part.lower()
        found = None
        for entry in sorted(os.listdir(cur)):
            if entry.lower() == want:
                found = entry
                break
        if found is None:
            return None
        cur = os.path.join(cur, found)
        matched.append(found)
    return cur, os.path.join(*matched)


def game_path(root, relpath):
    """The file under root in whatever spelling it is there (Linux tells upper from lower case); as asked if absent."""
    hit = resolve_case_insensitive(root, relpath)
    return hit[0] if hit else os.path.join(root, relpath)


def collect_dpcs(game_dir, dpc_args, full, ingame=False, e4b=False, e8=False, e9=False, retail=False):
    if full:
        items = []
        for root, dirs, files in os.walk(game_dir):
            dirs.sort()
            for name in sorted(files):
                if name.lower().endswith('.dpc'):
                    src = os.path.join(root, name)
                    rel = os.path.relpath(src, game_dir)
                    items.append((src, rel))
        return items

    if dpc_args:
        wanted = list(dpc_args)
    elif e9:
        wanted = list(E8_DPCS) + list(E9_EXTRA_DPCS)
        for subdir in ('WORLD', 'RTC'):
            resolved_dir = resolve_case_insensitive(game_dir, subdir)
            if resolved_dir is not None and os.path.isdir(resolved_dir[0]):
                for name in sorted(os.listdir(resolved_dir[0])):
                    if name.lower().endswith('.dpc'):
                        wanted.append(os.path.join(resolved_dir[1], name))
    elif retail:
        wanted = ['WORLD/GLOBAL.DPC']
        rtc_dir = resolve_case_insensitive(game_dir, 'RTC')
        if rtc_dir is not None and os.path.isdir(rtc_dir[0]):
            for name in sorted(os.listdir(rtc_dir[0])):
                if name.lower().endswith('.dpc'):
                    wanted.append(os.path.join(rtc_dir[1], name))
    elif e8:
        wanted = E8_DPCS
    elif e4b:
        wanted = E4B_DPCS
    elif ingame:
        wanted = INGAME_DPCS
    else:
        wanted = STARTER_DPCS
    items = []
    seen = set()
    for rel in wanted:
        resolved = resolve_case_insensitive(game_dir, rel)
        if resolved is None or not os.path.isfile(resolved[0]):
            sys.exit('missing retail .DPC file under %s: %s' % (game_dir, rel))
        src, canon_rel = resolved
        key = canon_rel.lower()
        if key not in seen:
            seen.add(key)
            items.append((src, canon_rel))
    return items


def collect_tscs(game_dir, full):
    items = []
    seen = set()

    def add_file(src):
        rel = os.path.relpath(src, game_dir)
        key = rel.lower()
        if key not in seen:
            seen.add(key)
            items.append((src, rel))

    if full:
        for root, dirs, files in os.walk(game_dir):
            dirs.sort()
            for name in sorted(files):
                if name.lower().endswith('.tsc'):
                    add_file(os.path.join(root, name))
        return items

    for name in sorted(os.listdir(game_dir)):
        src = os.path.join(game_dir, name)
        if os.path.isfile(src) and name.lower().endswith('.tsc'):
            add_file(src)

    for subdir in ('GameTsc', 'Param', 'AutoGamePlay'):
        resolved_dir = resolve_case_insensitive(game_dir, subdir)
        if resolved_dir is not None and os.path.isdir(resolved_dir[0]):
            for root, dirs, files in os.walk(resolved_dir[0]):
                dirs.sort()
                for name in sorted(files):
                    if name.lower().endswith('.tsc'):
                        add_file(os.path.join(root, name))
    return items


def collect_audio(game_dir, full=False, e4b=False, retail=False):
    items = []
    seen = set()

    def add_file(src, rel=None):
        if rel is None:
            rel = os.path.relpath(src, game_dir)
        key = rel.lower()
        if key not in seen:
            seen.add(key)
            items.append((src, rel))

    if full or retail:
        for subdir, ext in (('MUSIC', '.wav'),):
            resolved_dir = resolve_case_insensitive(game_dir, subdir)
            if resolved_dir is None or not os.path.isdir(resolved_dir[0]):
                continue
            for name in sorted(os.listdir(resolved_dir[0])):
                src = os.path.join(resolved_dir[0], name)
                if os.path.isfile(src) and name.lower().endswith(ext):
                    add_file(src)
        return items

    if not e4b:
        return items

    for rel in E4B_AUDIO:
        resolved = resolve_case_insensitive(game_dir, rel)
        if resolved is None or not os.path.isfile(resolved[0]):
            continue
        src, canon_rel = resolved
        add_file(src, canon_rel)
    return items


def ensure_procedural_music_pack(game_dir, force=False):
    pack_dir = os.path.join(HOME, 'Projects', 'vita3k', 'runs', 'procedural-music')
    pack_path = os.path.join(pack_dir, 'freeride_proc.pack')
    if os.path.isfile(pack_path) and not force:
        with open(pack_path, 'rb') as f:
            if f.read(6) == b'FPM2\x04\x00':  # Not one of an older version
                return pack_path
    builder = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'build_procedural_music.py')
    if not os.path.isfile(builder):
        return None
    cmd = [sys.executable, builder, '-o', pack_path, '--game-dir', game_dir]
    print('[proc-music] building %s via tools/build_procedural_music.py ...' % pack_path, flush=True)
    res = subprocess.run(cmd)
    if res.returncode != 0 or not os.path.isfile(pack_path):
        print('[proc-music] warning: failed to build freeride_proc.pack (exit %d); skipping' % res.returncode,
              file=sys.stderr)
        return None
    return pack_path


def collect_extra_data(game_dir, e9=False, full=False):
    items = []
    if not (e9 or full):
        return items
    seen = set()
    for subdir, exts in (('trtext', ('.pc',)), ('AutoMesh', ('.txt',)), ('VIDEOS/720P', ('.bik',))):
        resolved_dir = resolve_case_insensitive(game_dir, subdir)
        if resolved_dir is None or not os.path.isdir(resolved_dir[0]):
            continue
        for name in sorted(os.listdir(resolved_dir[0])):
            if any(name.lower().endswith(ext) for ext in exts) and name.lower() != 'intro_ps3.bik':  # never shown
                src = os.path.join(resolved_dir[0], name)
                if os.path.isfile(src):
                    rel = os.path.relpath(src, game_dir)
                    key = rel.lower()
                    if key not in seen:
                        seen.add(key)
                        items.append((src, rel))
    return items


def copy_one_file(src, dst, force=False):
    src_stat = os.stat(src)
    if os.path.isfile(dst):
        if os.path.samefile(src, dst):
            return src_stat.st_size
        if not force:
            dst_stat = os.stat(dst)
            if dst_stat.st_size == src_stat.st_size and int(dst_stat.st_mtime) >= int(src_stat.st_mtime):
                return dst_stat.st_size

    os.makedirs(os.path.dirname(dst), exist_ok=True)
    part = dst + '.part'  # moved into place when complete, so a stop never leaves a cut file that looks right
    if os.path.lexists(part):
        os.unlink(part)
    cloned = False
    if sys.platform == 'darwin':
        try:
            cloned = subprocess.run(['cp', '-c', src, part], stdout=subprocess.DEVNULL,
                                    stderr=subprocess.DEVNULL).returncode == 0
        except OSError:
            pass
    if not cloned:
        shutil.copyfile(src, part)
    os.replace(part, dst)
    return os.path.getsize(dst)


def copy_items(items, dest, force=False):
    total_bytes = 0
    for src, rel in items:
        dst = os.path.join(dest, rel)
        total_bytes += copy_one_file(src, dst, force=force)
    return total_bytes


def vita_send_cmd(host, cmd_port, cmd, timeout=4.0):
    try:
        with socket.create_connection((host, cmd_port), timeout=timeout) as sock:
            sock.settimeout(timeout)
            sock.sendall((cmd.rstrip('\r\n') + '\n').encode('ascii'))
            try:
                sock.recv(512)
            except socket.timeout:
                pass
    except OSError:
        pass


def vita_ftp_connect(host, ftp_port, timeout=120.0):
    ftp = ftplib.FTP()
    ftp.connect(host, ftp_port, timeout=timeout)
    ftp.login()
    return ftp


def vita_ftp_ensure_dir(ftp, remote_dir, ensured_cache):
    norm = '/' + remote_dir.strip('/')
    if norm in ensured_cache:
        return
    parts = [p for p in norm.split('/') if p]
    cur = ''
    for part in parts:
        cur += '/' + part
        if cur in ensured_cache:
            continue
        if part.endswith(':'):
            ensured_cache.add(cur)
            continue
        try:
            ftp.cwd(cur)
        except ftplib.error_perm:
            try:
                ftp.mkd(cur)
            except ftplib.error_perm:
                pass
        ensured_cache.add(cur)


def vita_ftp_dir_sizes(ftp, remote_dir, dir_size_cache):
    norm = '/' + remote_dir.strip('/')
    if norm in dir_size_cache:
        return dir_size_cache[norm]
    sizes = {}
    try:
        ftp.cwd(norm)
        lines = []
        ftp.retrlines('LIST', lines.append)
        for line in lines:
            parts = line.split(None, 8)
            if len(parts) == 9 and parts[0] and parts[0][0] == '-':
                name = parts[8].rstrip('/').split('/')[-1]
                try:
                    sizes[name] = int(parts[4])
                except ValueError:
                    pass
    except ftplib.all_errors:
        pass
    dir_size_cache[norm] = sizes
    return sizes


def upload_items_vita(items, host, ftp_port, cmd_port, remote_root, label, force=False):
    if not items:
        return 0, 0, 0
    norm_root = '/' + remote_root.strip('/')
    if not norm_root.lower().startswith('/ux0:/data/'):
        sys.exit('refusing Vita remote destination outside /ux0:/data/: ' + remote_root)

    vita_send_cmd(host, cmd_port, 'screen on')
    vita_send_cmd(host, cmd_port, 'nosleep on')

    ftp = vita_ftp_connect(host, ftp_port)
    ensured_dirs = set()
    dir_sizes = {}
    total_bytes = 0
    uploaded_bytes = 0
    uploaded_files = 0
    last_keepalive = time.monotonic()
    t_start = time.monotonic()

    try:
        vita_ftp_ensure_dir(ftp, norm_root, ensured_dirs)
        for idx, (src, rel) in enumerate(items, 1):
            rel_posix = rel.replace(os.sep, '/')
            remote_path = posixpath.join(norm_root, rel_posix)
            remote_dir = posixpath.dirname(remote_path)
            remote_name = posixpath.basename(remote_path)
            src_size = os.path.getsize(src)
            total_bytes += src_size

            vita_ftp_ensure_dir(ftp, remote_dir, ensured_dirs)
            existing = vita_ftp_dir_sizes(ftp, remote_dir, dir_sizes)
            if not force and existing.get(remote_name) == src_size:
                continue

            now = time.monotonic()
            if now - last_keepalive >= 45.0:
                vita_send_cmd(host, cmd_port, 'screen on')
                vita_send_cmd(host, cmd_port, 'nosleep on')
                last_keepalive = now

            if src_size >= 2 * 1024 * 1024:
                print('[vita-stage] (%d/%d) uploading %s (%.2f MiB)...' % (
                    idx, len(items), rel_posix, src_size / (1024.0 * 1024.0)), flush=True)

            t0 = time.monotonic()
            for attempt in range(2):
                try:
                    with open(src, 'rb') as fh:
                        ftp.storbinary('STOR ' + remote_path, fh, blocksize=262144)
                    break
                except (OSError, ftplib.all_errors):
                    if attempt == 1:
                        raise
                    try:
                        ftp.close()
                    except Exception:
                        pass
                    time.sleep(1.0)
                    ftp = vita_ftp_connect(host, ftp_port)
                    ensured_dirs.clear()
                    vita_ftp_ensure_dir(ftp, remote_dir, ensured_dirs)

            dt = max(1e-3, time.monotonic() - t0)
            existing[remote_name] = src_size
            uploaded_bytes += src_size
            uploaded_files += 1
            if src_size >= 2 * 1024 * 1024:
                print('[vita-stage]   done %s in %.1fs (%.2f MiB/s)' % (
                    rel_posix, dt, (src_size / (1024.0 * 1024.0)) / dt), flush=True)
    finally:
        try:
            ftp.quit()
        except Exception:
            try:
                ftp.close()
            except Exception:
                pass

    elapsed = max(1e-3, time.monotonic() - t_start)
    if uploaded_files > 0:
        print('[vita-stage] %s: uploaded %d/%d files (%.2f MiB in %.1fs, %.2f MiB/s)' % (
            label, uploaded_files, len(items), uploaded_bytes / (1024.0 * 1024.0),
            elapsed, (uploaded_bytes / (1024.0 * 1024.0)) / elapsed), flush=True)
    else:
        print('[vita-stage] %s: all %d files already up-to-date on Vita' % (label, len(items)), flush=True)
    return total_bytes, uploaded_files, uploaded_bytes


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--game-dir', default=default_game_dir(), help='retail FUEL directory (default: $FUEL_GAME_DIR or ~/Projects/fuel-game)')
    ap.add_argument('--dest', default=os.path.join(DATA, 'fs', 'ux0', 'data', 'fuel'), help='Vita3K ux0:/data/fuel destination')
    ap.add_argument('--vita', nargs='?', const=local_env.vita_host(), metavar='HOST',
                    help='upload over vitacompanion FTP to physical PS Vita (default host: $VITA_HOST, tools/local.env.example)')
    ap.add_argument('--vita-dest', default='/ux0:/data/fuel', help='remote folder on PS Vita for --vita (default: /ux0:/data/fuel)')
    ap.add_argument('--ftp-port', type=int, default=1337, help='vitacompanion FTP port for --vita (default: 1337)')
    ap.add_argument('--cmd-port', type=int, default=1338, help='vitacompanion command port for --vita (default: 1338)')
    ap.add_argument('--dpc', action='append', metavar='RELPATH', help='stage specific .DPC relative path (repeatable)')
    ap.add_argument('--ingame', action='store_true', help='stage starter set plus retail 3D menu, vehicle, and world .DPC archives')
    ap.add_argument('--e4b', action='store_true', help='stage --ingame set plus Stage E4b USA1.DPC, SHARED.DPC, RTC cutscenes, and the menu music')
    ap.add_argument('--e8', action='store_true', help='stage --e4b set plus Stage E8 PILOT.DPC and multi-category vehicle DPCs')
    ap.add_argument('--e9', action='store_true', help='stage --e8 set plus BONUS1/TRAFFIC_TM, all WORLD/*.DPC sectors, trtext/*.pc, AutoMesh/*.txt, and --retail assets')
    ap.add_argument('--retail', action='store_true', help='stage all MUSIC/*.wav, all RTC/*.DPC, and WORLD/GLOBAL.DPC')
    ap.add_argument('--full', action='store_true', help='stage all .DPC archives, .tsc scripts, trtext/AutoMesh, and MUSIC audio under --game-dir')
    ap.add_argument('--procedural-music', action='store_true', help='also build (if missing) and stage MUSIC/freeride_proc.pack')
    ap.add_argument('--only-procedural-music', action='store_true', help='build (if missing) and stage ONLY MUSIC/freeride_proc.pack')
    ap.add_argument('--no-procedural-music', action='store_true', help='do not build or stage MUSIC/freeride_proc.pack')
    ap.add_argument('--no-tsc', action='store_true', help='do not stage .tsc scripts')
    ap.add_argument('--no-audio', action='store_true', help='do not stage audio files')
    ap.add_argument('--force', action='store_true', help='re-copy/re-clone files even when destination size and mtime match')
    args = ap.parse_args()
    if args.vita == '':
        sys.exit('no console address: give --vita HOST, set VITA_HOST, or see tools/local.env.example')

    game_dir = os.path.abspath(args.game_dir)
    if not os.path.isdir(game_dir):
        sys.exit('retail FUEL directory not found: ' + game_dir)

    is_e8 = args.e8 or args.e9
    is_retail = args.retail or args.e9
    want_proc_music = (
        args.only_procedural_music
        or args.procedural_music
        or ((is_retail or args.full) and not args.no_audio and not args.no_procedural_music)
    )
    if args.only_procedural_music:
        dpcs, tscs, audio, extra = [], [], [], []
    else:
        dpcs = collect_dpcs(game_dir, args.dpc, args.full, ingame=args.ingame, e4b=(args.e4b or is_e8), e8=is_e8, e9=args.e9, retail=is_retail)
        tscs = [] if args.no_tsc else collect_tscs(game_dir, args.full)
        audio = [] if args.no_audio else collect_audio(game_dir, full=args.full, e4b=(args.e4b or is_e8), retail=is_retail)
        extra = collect_extra_data(game_dir, e9=args.e9, full=args.full)

    if want_proc_music:
        proc_pack = ensure_procedural_music_pack(game_dir, force=args.force)
        if proc_pack is not None:
            audio.append((proc_pack, os.path.join('MUSIC', 'freeride_proc.pack')))

    if args.vita:
        dpc_bytes, _, _ = upload_items_vita(dpcs, args.vita, args.ftp_port, args.cmd_port, args.vita_dest, 'dpc', force=args.force)
        tsc_bytes, _, _ = upload_items_vita(tscs, args.vita, args.ftp_port, args.cmd_port, args.vita_dest, 'tsc', force=args.force)
        audio_bytes, _, _ = upload_items_vita(audio, args.vita, args.ftp_port, args.cmd_port, args.vita_dest, 'audio', force=args.force)
        extra_bytes, _, _ = upload_items_vita(extra, args.vita, args.ftp_port, args.cmd_port, args.vita_dest, 'extra', force=args.force)
        target_desc = 'vita://%s:%d%s' % (args.vita, args.ftp_port, args.vita_dest)
    else:
        check_dest_not_in_repo(args.dest)
        dest = os.path.abspath(args.dest)
        check_dest_not_in_repo(dest)
        os.makedirs(dest, exist_ok=True)
        dpc_bytes = copy_items(dpcs, dest, force=args.force)
        tsc_bytes = copy_items(tscs, dest, force=args.force)
        audio_bytes = copy_items(audio, dest, force=args.force)
        extra_bytes = copy_items(extra, dest, force=args.force)
        target_desc = dest

    print('dpc: %d files (%.2f MB)' % (len(dpcs), dpc_bytes / (1024.0 * 1024.0)))
    print('tsc: %d files (%.2f KB)' % (len(tscs), tsc_bytes / 1024.0))
    if audio:
        print('audio: %d files (%.2f MB)' % (len(audio), audio_bytes / (1024.0 * 1024.0)))
    if extra:
        print('extra: %d files (%.2f KB)' % (len(extra), extra_bytes / 1024.0))
    print('staged into', target_desc)


if __name__ == '__main__':
    main()
