#!/usr/bin/env python3
"""setup.py - make a playable copy from your own FUEL (PC) install: the VPK and the data folder for the PS Vita.

    ./build.sh [GAME_FOLDER]         every step, in order (the same as python3 tools/setup.py)
    ./build.sh STEP [GAME_FOLDER]    one step: sdk python livearea bink mymusic vpk data shaders music
    ./build.sh check [GAME_FOLDER]   what is there, what is missing, and the state of every step
    ./build.sh send HOST             copy the result to a PS Vita that runs vitacompanion
    ./build.sh --with-music          the VPK with the procedural music in it; its packs have to lie in data/music/
    ./build.sh --no-music            the small VPK. Without either word: with the music if packs are there
    ./build.sh music --from-game     free-ride music cut from your game's songs, for the memory card

What it downloads (it asks first, --yes answers): the VitaSDK, pinned below, and Python packages, into .deps/ inside
this clone. Nothing is installed system-wide, and it never uses sudo. Everything made from the game goes into --out
(default ~/openfuel-setup), never into the repository, because it belongs to the game's owners:

    OUT/openfuel-vita-1.0.1.vpk   the program with everything of ours but the procedural music: pictures, shader programs
    OUT/openfuel-vita-1.0.1-with-music.vpk    the same and the procedural music, if you chose it
    OUT/ux0/data/           goes to ux0:data on the PS Vita: what the port reads of the game (fuel/). A plain copy of the
                            whole game folder to ux0:data/fuel does as well; this one is smaller
    OUT/logs/<step>.log     what each step said
    OUT/state/              what is finished; --force does a step again

A finished step is skipped as long as its inputs are the same. Started again after a stop it goes on. Exit status:
0 done, 1 a step failed, 2 something you have to provide is missing. docs/INSTALL.md is the guide.
"""
import argparse
import glob
import hashlib
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import time

sys.dont_write_bytecode = True
REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLS = os.path.join(REPO, 'tools')
DEPS = os.path.join(REPO, '.deps')
sys.path.insert(0, TOOLS)
import release_assets as assets  # noqa: E402
import stage_game_data as stage  # noqa: E402

# The VitaSDK this project is built and tested with: one immutable archive per computer, checked by its SHA-256.
SDK_RELEASE = 'https://github.com/vitasdk/autobuilds/releases/download/sdk-snapshot-20261216.1010.1/'
SDK_ARCHIVES = {
    ('Darwin', 'arm64'): ('vitasdk-arm64-apple-darwin-2026-12-16_08-50-25.tar.bz2',
                          'c69d0327da7692ecc009ca47bc43f60cb47e7915e613d2f4fdee77f624e600a7'),
    ('Darwin', 'x86_64'): ('vitasdk-x86_64-apple-darwin-2026-12-16_09-18-38.tar.bz2',
                           'b3666e46d4658f67f09cbb66f8c8ed66b4910b177acd06dc02a366045d4ec74f'),
    ('Linux', 'x86_64'): ('vitasdk-x86_64-linux-gnu-2026-12-16_08-50-25.tar.bz2',
                          '8450014d6259871d5dbb14a6c91684ddfffd96cb4e5db7f0c391e6c73b724620'),
    ('Linux', 'aarch64'): ('vitasdk-aarch64-linux-gnu-2026-12-16_08-50-10.tar.bz2',
                           'c4a3d4f878bb74b6a123551019913148738ff7f1bd164ae3e1c2d927f801cbd0'),
}
PILLOW = ['Pillow>=10,<13']
MUSIC_PACKAGES = ['numpy', 'scipy', 'soundfile', 'torch==2.6.*', 'torchaudio==2.6.*', 'demucs==4.0.1']
MUSIC_PYTHON = ((3, 9), (3, 13))  # torch 2.6

SHADER_SOURCES = ('base.phl', 'base.vhl', 'ground.phl', 'ground.vhl', 'VS_Const.h')  # a sample of shaders/
MUSIC = ['MUSIC/%s' % n for n in ('MENU.wav', 'TrackLoading.wav', 'freeride.wav')]

SYSTEM_HELP = """Your system has to provide these; the script does not install them:
  macOS:            xcode-select --install          (compiler, git)
                    brew install cmake ninja        (or the installers from cmake.org and ninja-build.org)
  Debian, Ubuntu:   sudo apt install python3 python3-venv build-essential cmake ninja-build curl bzip2 xz-utils git
  Windows:          in PowerShell: wsl --install -d Ubuntu   then, inside Ubuntu, the Debian line above"""

log_file = None


def say(text=''):
    print(text, flush=True)
    if log_file:
        log_file.write(text + '\n')
        log_file.flush()


def run(command, env=None, cwd=None):
    """Runs a command; its output goes to the log, and on a terminal the last line of it stays visible."""
    if log_file:
        log_file.write('+ ' + ' '.join(command) + '\n')
    tty = sys.stdout.isatty()
    last = []
    process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env, cwd=cwd,
                               text=True, errors='replace')
    for line in process.stdout:
        if log_file:
            log_file.write(line)
        last = (last + [line])[-20:]
        if tty:
            width = shutil.get_terminal_size((80, 20)).columns - 4
            print('\r  ' + line.rstrip()[:width].ljust(width), end='', flush=True)
    process.wait()
    if tty:
        print('\r' + ' ' * (shutil.get_terminal_size((80, 20)).columns - 1) + '\r', end='')
    if process.returncode:
        say('The last lines of the failed command:')
        say(''.join(last).rstrip())
        raise subprocess.CalledProcessError(process.returncode, command)


def has_game(folder):
    return bool(folder) and os.path.isdir(folder) and bool(stage.resolve_case_insensitive(folder, 'WORLD/USA1.DPC'))


def look_for_game():
    """The usual places of a Steam or disc install. None of them has been checked against such an install."""
    home = os.path.expanduser('~')
    steam = [home + '/Library/Application Support/Steam', home + '/.steam/steam', home + '/.local/share/Steam',
             home + '/.var/app/com.valvesoftware.Steam/.local/share/Steam']
    roots = [s + '/steamapps/common' for s in steam]
    drives = glob.glob('/mnt/[c-z]') + glob.glob(home + '/Library/Application Support/CrossOver/Bottles/*/drive_c') \
        + glob.glob(home + '/.wine/drive_c')
    for drive in drives:
        for programs in ('Program Files (x86)', 'Program Files'):
            roots += ['%s/%s/Steam/steamapps/common' % (drive, programs), '%s/%s/Codemasters' % (drive, programs)]
        roots += [drive + '/SteamLibrary/steamapps/common', drive + '/Games']
    for root in roots + [home + '/Games']:
        folder = os.path.join(root, 'FUEL')
        if has_game(folder):
            return folder
    return None


def texts(game):
    """English, which has to be there, and the other languages this installation has."""
    others = ['trtext/tt%02d.pc' % n for n in (2, 3, 4, 5, 10)]
    return ['trtext/tt01.pc'] + [r for r in others if stage.resolve_case_insensitive(game, r)]


def game_files(game):
    """The files of the game that are copied or read, as far as they exist, and the names of those that do not."""
    found, missing = [], []

    def want(relative):
        hit = stage.resolve_case_insensitive(game, relative)
        if hit and os.path.isfile(hit[0]):
            found.append(hit[0])
        else:
            missing.append(relative)

    for relative in list(stage.E8_DPCS) + list(stage.E9_EXTRA_DPCS) + MUSIC + texts(game):
        want(relative)
    for relative in ['shaders/' + n for n in SHADER_SOURCES] + ['GameTsc/Story/hubinfos.tsc', 'Param/VehiclesParam.tsc']:
        want(relative)
    for folder, suffix in (('WORLD', '.dpc'), ('RTC', '.dpc'), ('AutoMesh', '.txt'), ('MUSIC', '.wav')):
        hit = stage.resolve_case_insensitive(game, folder)
        names = [n for n in os.listdir(hit[0]) if n.lower().endswith(suffix)] if hit and os.path.isdir(hit[0]) else []
        if not names:
            missing.append('%s/*%s' % (folder, suffix))
        found.extend(os.path.join(hit[0], n) for n in names)
    films = stage.resolve_case_insensitive(game, 'VIDEOS/720P')  # the game runs without them
    if films and os.path.isdir(films[0]):
        found.extend(os.path.join(films[0], n) for n in os.listdir(films[0])
                     if n.lower().endswith('.bik') and n.lower() != 'intro_ps3.bik')
    return sorted(set(found)), missing


def version_of(command, pattern=r'(\d+)\.(\d+)'):
    try:
        out = subprocess.run([command, '--version'], capture_output=True, text=True, timeout=30).stdout
    except (OSError, subprocess.SubprocessError):
        return None
    m = re.search(pattern, out)
    return (int(m[1]), int(m[2])) if m else None


def cxx_for_host():
    return os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++')


def unpacks_xz():
    """GNU tar calls xz for it; the tar of macOS has it built in, and no xz is there."""
    if shutil.which('xz'):
        return True
    try:
        return 'liblzma' in subprocess.run(['tar', '--version'], capture_output=True, text=True).stdout
    except OSError:
        return False


def usable_sdk(path):
    return bool(path) and os.path.isfile(os.path.join(path, 'share', 'vita.toolchain.cmake'))


def find_sdk(given):
    for path in (given, os.path.join(DEPS, 'vitasdk'), os.environ.get('VITASDK')):
        if path and usable_sdk(os.path.expanduser(path)):
            return os.path.abspath(os.path.expanduser(path))
    return None


def sdk_archive():
    machine = platform.machine().replace('AMD64', 'x86_64')
    if platform.system() == 'Linux':
        machine = machine.replace('arm64', 'aarch64')
    return SDK_ARCHIVES.get((platform.system(), machine))


def venv_python():
    return os.path.join(DEPS, 'venv', 'bin', 'python3')


def have_packages(marker):
    return os.path.isfile(venv_python()) and os.path.isfile(os.path.join(DEPS, 'venv', marker))


def packs_absent():
    return [n for n in assets.MUSIC if not os.path.isfile(os.path.join(REPO, n))]


def with_music(args):
    """Whether the procedural music goes into the VPK: as asked for, else if there is any of it."""
    return args.music if args.music is not None else len(packs_absent()) < len(assets.MUSIC)


def music_problem(args):
    """Why the VPK with the music cannot be made; nothing is missing for the one without."""
    absent = packs_absent() if with_music(args) else []
    return ('%s not there: get the music packs of the release and put them into data/music/, or build without them: --no-music'
            % ', '.join(absent)) if absent else ''


def again(args, step):
    """The command that runs this step again."""
    return './build.sh %s%s' % (step, ' --from-game' if step == 'music' and args.from_game else '')


def downloads(args, steps=None):
    """What the given steps (all if None) still have to fetch, in words."""
    steps = set(steps) if steps else {'sdk', 'python', 'bink', 'mymusic', 'music'}
    music = args.from_game and 'music' in steps
    wanted = []
    if 'sdk' in steps and not find_sdk(args.vitasdk) and sdk_archive():
        wanted.append('VitaSDK snapshot 2026-12-16, about 100 MB (400 MB unpacked), from github.com/vitasdk/autobuilds')
    if {'bink', 'mymusic'} & steps and not glob.glob(os.path.join(DEPS, 'downloads', 'ffmpeg-*.tar.xz')):
        wanted.append('the source of FFmpeg 7.1.1, about 11 MB (90 MB unpacked), from ffmpeg.org')
    if ({'python', 'livearea'} & steps) and not assets.present(assets.PICTURES) and not have_packages('pillow.done'):
        wanted.append('the Python package Pillow, about 5 MB, from pypi.org')
    if music and not have_packages('music.done'):
        wanted.append('for the music: Python packages (torch, demucs and others), about 120 MB (500 MB unpacked), from\n'
                      '    pypi.org' + (' and download.pytorch.org' if platform.system() == 'Linux' else ''))
    if music and not glob.glob(os.path.join(DEPS, 'torch', 'hub', 'checkpoints', '*.th')):
        wanted.append('for the music: the model htdemucs_ft, about 340 MB, from dl.fbaipublicfiles.com. Its authors\n'
                      '    give the weights for scientific purposes only; the pack is for your own use, never pass it on\n'
                      '    (without --from-game all of this is left out)')
    return wanted


def consent(args, steps):
    wanted = downloads(args, steps)
    if not wanted:
        return True
    say('\nThis will be downloaded into %s (nothing is installed system-wide):' % DEPS)
    for text in wanted:
        say('  - ' + text)
    if args.yes:
        return True
    if not sys.stdin.isatty():
        say('Run again with --yes to allow these downloads.')
        return False
    return input('Go on? [y/N] ').strip().lower() in ('y', 'yes', 'j', 'ja')


def fetch_sdk(args):
    """The VitaSDK to use; downloads the pinned one if there is none. A stopped download goes on."""
    sdk = find_sdk(args.vitasdk)
    if sdk:
        return sdk
    name, digest = sdk_archive()
    folder = os.path.join(DEPS, 'downloads')
    os.makedirs(folder, exist_ok=True)
    archive = os.path.join(folder, name)

    def sha256(path):
        h = hashlib.sha256()
        with open(path, 'rb') as f:
            for block in iter(lambda: f.read(1 << 20), b''):
                h.update(block)
        return h.hexdigest()

    if not (os.path.isfile(archive) and sha256(archive) == digest):
        part = archive + '.part'
        if not (os.path.isfile(part) and sha256(part) == digest):
            # -C - goes on with what an interrupted run left
            run(['curl', '--fail', '--location', '--retry', '3', '-C', '-', '-o', part,
                 SDK_RELEASE + name])
        if sha256(part) != digest:
            os.replace(part, archive + '.damaged')
            raise OSError('the downloaded VitaSDK archive is damaged (SHA-256 differs); run again to download it anew')
        os.replace(part, archive)
    target = os.path.join(DEPS, 'vitasdk')
    half = target + '.part'
    shutil.rmtree(half, ignore_errors=True)  # our own unfinished folder of an earlier run
    os.makedirs(half)
    run(['tar', '-xjf', archive, '-C', half, '--strip-components=1'])
    if not usable_sdk(half):
        raise OSError('the VitaSDK archive has no share/vita.toolchain.cmake')
    move_into_place(half, target)
    return target


def install(marker, packages, extra=()):
    if have_packages(marker):
        return
    venv = os.path.join(DEPS, 'venv')
    if not os.path.isfile(os.path.join(venv, 'venv.ok')):
        run([sys.executable, '-m', 'venv', venv])
        with open(os.path.join(venv, 'venv.ok'), 'w') as f:
            f.write('\n')
    run([venv_python(), '-m', 'pip', 'install', '--disable-pip-version-check', *extra, *packages],
        env=environment(''))
    with open(os.path.join(venv, marker), 'w') as f:
        f.write('\n'.join(packages) + '\n')


def environment(sdk):
    env = dict(os.environ, VITASDK=sdk, PYTHONDONTWRITEBYTECODE='1', TORCH_HOME=os.path.join(DEPS, 'torch'),
               PIP_CACHE_DIR=os.path.join(DEPS, 'pip-cache'))
    if sdk:
        env['PATH'] = os.pathsep.join([os.path.join(sdk, 'bin'), env.get('PATH', '')])
    return env


def fingerprint(*parts):
    return hashlib.sha256(json.dumps(parts, sort_keys=True, default=str).encode()).hexdigest()[:16]


def file_stamp(paths):
    """Name, size and time of each file: enough to see that an input changed."""
    return [(p, os.path.getsize(p), int(os.path.getmtime(p))) for p in sorted(paths)]


def content_stamp(paths):
    h = hashlib.sha256()
    for path in sorted(paths):
        h.update(os.path.relpath(path, REPO).encode())
        with open(path, 'rb') as f:
            h.update(f.read())
    return h.hexdigest()


def tree(*relative):
    found = []
    for name in relative:
        path = os.path.join(REPO, name)
        if os.path.isfile(path):
            found.append(path)
        for folder, _, names in os.walk(path):
            found += [os.path.join(folder, n) for n in names if n != '.DS_Store']
    return found


def move_into_place(made, target):
    """A finished folder replaces the old one in one move."""
    old = target + '.old'
    shutil.rmtree(old, ignore_errors=True)
    if os.path.isdir(target):
        os.rename(target, old)
    os.rename(made, target)
    shutil.rmtree(old, ignore_errors=True)


class Blocked(Exception):
    """Something the user has to provide, or an earlier step, is missing."""


class LeftOut(Exception):
    """An optional step that cannot run here; the game is complete without it."""


class Setup:
    def __init__(self, args):
        self.args = args
        self.out = args.out
        self.data_root = os.path.join(args.out, 'ux0', 'data')
        self.data = os.path.join(self.data_root, 'fuel')
        self.vpk, self.vpk_with_music = (os.path.join(args.out, n) for n in assets.vpk_names())
        self.livearea = os.path.join(args.out, 'livearea')
        self.pack = os.path.join(self.data, 'MUSIC', 'freeride_proc.pack')
        self._files = None

    # --- what the steps work from ---
    def game(self):
        if not self.args.game_dir:
            raise Blocked('no game folder found in the usual places; give it: ./build.sh "/path/to/FUEL"')
        if not has_game(self.args.game_dir):
            raise Blocked('%s is not the game: there is no WORLD/USA1.DPC in it; give the folder that holds FUEL.exe'
                          % self.args.game_dir)
        if self._files is None:
            found, missing = game_files(self.args.game_dir)
            if missing:
                raise Blocked('the game folder lacks %s%s; repair or reinstall the game' %
                              (', '.join(missing[:6]), ' and more' if len(missing) > 6 else ''))
            self._files = found
        return self.args.game_dir

    def state_path(self, step):
        return os.path.join(self.out, 'state', step)

    def is_done(self, step, inputs, outputs):
        try:
            with open(self.state_path(step), encoding='ascii') as f:
                stamp = f.read().strip()
        except OSError:
            return False
        return stamp == inputs and all(os.path.exists(p) for p in outputs)

    # --- each step: inputs() -> fingerprint, outputs(), make() ---
    def sdk(self):
        return find_sdk(self.args.vitasdk)

    def sdk_inputs(self):
        return fingerprint(self.args.vitasdk or os.environ.get('VITASDK') or sdk_archive())

    def sdk_outputs(self):
        return [self.sdk() or os.path.join(DEPS, 'vitasdk', 'share', 'vita.toolchain.cmake')]

    def sdk_make(self):
        if not self.sdk() and not sdk_archive():
            raise Blocked('there is no pinned VitaSDK for this computer; install it (vitasdk.org) and use --vitasdk DIR')
        say('  VitaSDK: ' + fetch_sdk(self.args))

    def python_inputs(self):
        return fingerprint(PILLOW, sys.version_info[:2])

    def python_outputs(self):
        if assets.present(assets.PICTURES):
            return []
        return [venv_python(), os.path.join(DEPS, 'venv', 'pillow.done')]

    def python_make(self):
        if assets.present(assets.PICTURES):
            say('  Not needed: the home screen pictures are ready-made in data/livearea/.')
            return
        if self.args.force:
            shutil.rmtree(os.path.join(DEPS, 'venv'), ignore_errors=True)
        install('pillow.done', PILLOW)

    def livearea_inputs(self):
        if assets.present(assets.PICTURES):
            return fingerprint(content_stamp(tree(*assets.PICTURES)))
        game = self.game()
        sources = [stage.game_path(game, p)
                   for p in ('SetupFiles/ScreenTest.jpg', 'DATAS/LWYOMING.DPC', 'WORLD/MENU.DPC')]
        return fingerprint(file_stamp(p for p in sources if os.path.isfile(p)),
                           content_stamp(tree('tools/make_livearea.py', 'tools/livearea_bitmap.cpp')))

    def livearea_outputs(self):
        return [os.path.join(self.livearea, n) for n in ('icon0.png', 'pic0.png', 'bg.png', 'startup.png')]

    def livearea_make(self):
        made = self.livearea + '.part'
        shutil.rmtree(made, ignore_errors=True)
        if assets.present(assets.PICTURES):
            os.makedirs(made)
            for name in assets.PICTURES:
                assets.check_sum(os.path.join(REPO, name), name)
                shutil.copyfile(os.path.join(REPO, name), os.path.join(made, os.path.basename(name)))
            move_into_place(made, self.livearea)
            return
        game = self.game()
        self.need('python')
        run([venv_python(), '-B', os.path.join(TOOLS, 'make_livearea.py'), '--game-dir', game, '--out', made])
        move_into_place(made, self.livearea)

    def bink_folder(self):
        return os.path.join(DEPS, 'ffmpeg-vita')

    def bink_inputs(self):
        return fingerprint(content_stamp(tree('tools/build_ffmpeg_vita.sh', 'tools/ffmpeg-bink-rows.patch')), self.sdk_inputs())

    def bink_outputs(self):
        return [os.path.join(self.bink_folder(), n) for n in ('built', 'lib/libavcodec.a', 'lib/libavformat.a')]

    def bink_make(self):
        """FFmpeg's Bink decoder (LGPL), so that the program plays the films of the game as they are. The program is complete
        without it: then the game goes on without films."""
        self.need('sdk')
        env = environment(self.sdk())
        env['JOBS'] = str(self.args.jobs)
        lacks = [t for t in ('bash', 'make', 'patch') if not shutil.which(t)] + ([] if unpacks_xz() else ['xz'])
        if lacks:
            raise LeftOut('%s not found, so the program plays no films' % ', '.join(lacks))
        try:
            run(['bash', os.path.join(TOOLS, 'build_ffmpeg_vita.sh'), *(['--force'] if self.args.force else [])], env=env)
        except subprocess.CalledProcessError:
            raise LeftOut('FFmpeg did not build, so the program plays no films')

    def mymusic_folder(self):
        return os.path.join(DEPS, 'user-music-vita')

    def mymusic_inputs(self):
        return fingerprint(content_stamp(tree('tools/build_user_music.sh', 'tools/ffmpeg-music-tables.patch',
                                              'src/user_music_module')), self.sdk_inputs())

    def mymusic_outputs(self):
        return [os.path.join(self.mymusic_folder(), n) for n in ('built', 'user_music.suprx', 'COPYING.LGPLv2.1')]

    def mymusic_make(self):
        """The decoders for the files of MY MUSIC (LGPL), a module beside the program. The program is complete without
        it: then it cannot play such files."""
        self.need('sdk')
        env = environment(self.sdk())
        env['JOBS'] = str(self.args.jobs)
        lacks = [t for t in ('bash', 'make', 'patch') if not shutil.which(t)] + ([] if unpacks_xz() else ['xz'])
        if lacks:
            raise LeftOut('%s not found, so MY MUSIC cannot play your files' % ', '.join(lacks))
        try:
            run(['bash', os.path.join(TOOLS, 'build_user_music.sh'), *(['--force'] if self.args.force else [])], env=env)
        except subprocess.CalledProcessError:
            raise LeftOut('FFmpeg did not build, so MY MUSIC cannot play your files')

    def bundled(self):
        """What of ours goes into the VPK: (name of the CMake setting, value), empty when it is not there. The build never
        packs the music: vpk_make() puts it behind the finished VPK, so that both versions hold the same program."""
        shaders = os.path.join(REPO, 'data', 'shaders') if assets.present(assets.SHADERS) else ''
        bink = self.bink_folder() if all(map(os.path.isfile, self.bink_outputs())) else ''
        mymusic = self.mymusic_folder() if all(map(os.path.isfile, self.mymusic_outputs())) else ''
        return (('FUEL_SHADERS_DIR', shaders), ('FUEL_FFMPEG_DIR', bink), ('FUEL_USER_MUSIC_DIR', mymusic),
                ('FUEL_MUSIC_PACK', ''), ('FUEL_RACE_MUSIC_DIR', ''))

    def vpk_inputs(self):
        pictures = [p for p in self.livearea_outputs() if os.path.isfile(p)]
        return fingerprint(content_stamp(tree('CMakeLists.txt', 'src', 'include', 'samples', 'data/shaderlib',
                                              'tools/vita_text_slack.ld')),
                           content_stamp(pictures) if pictures else '',
                           content_stamp(tree(*(n for n in (*assets.SHADERS, *assets.SHADERS_EXTRA)
                                                if os.path.isfile(os.path.join(REPO, n))))),
                           file_stamp(tree(*assets.MUSIC)) if with_music(self.args) else 'without music',
                           content_stamp([p for p in (*self.bink_outputs(), *self.mymusic_outputs()) if os.path.isfile(p)]),
                           self.sdk_inputs())

    def vpk_outputs(self):
        return [self.vpk, self.vpk_with_music] if with_music(self.args) else [self.vpk]

    def vpk_make(self):
        self.need('sdk')
        music = assets.MUSIC if with_music(self.args) else ()
        if music_problem(self.args):
            raise Blocked(music_problem(self.args))
        sdk = self.sdk()
        folder = os.path.join(self.out, 'build')
        if self.args.force:
            shutil.rmtree(folder, ignore_errors=True)
        env = environment(sdk)
        generator = []
        if not os.path.isfile(os.path.join(folder, 'CMakeCache.txt')) and shutil.which('ninja'):
            generator = ['-G', 'Ninja']
        livearea = self.livearea if all(map(os.path.isfile, self.livearea_outputs())) else os.path.join(self.out, 'none')
        if livearea != self.livearea:
            say('  Without home screen pictures (step "livearea" makes them; run "vpk" again afterwards).')
        bundled = self.bundled()
        for name in (*assets.SHADERS, *music):
            if os.path.isfile(os.path.join(REPO, name)):
                assets.check(os.path.join(REPO, name), name)
        for setting, value in bundled:
            if not value and 'MUSIC_' not in setting.replace('USER_MUSIC', ''):  # the packs are put in below
                say('  ' + {'FUEL_SHADERS_DIR': 'Without shader programs (data/shaders/ is empty): the console has to compile them itself.\n'
                                                '  That takes hours and needs ur0:data/libshacccg.suprx.',
                            'FUEL_FFMPEG_DIR': 'Without the Bink decoder (step "bink"): it plays no films.',
                            'FUEL_USER_MUSIC_DIR': 'Without the decoders for the files of MY MUSIC (step "mymusic").'}[setting])
        run(['cmake', '-S', REPO, '-B', folder, *generator,
             '-DCMAKE_TOOLCHAIN_FILE=' + os.path.join(sdk, 'share', 'vita.toolchain.cmake'),
             '-DFUEL_LIVEAREA_DIR=' + livearea,
             *('-D%s=%s' % (setting, value or os.path.join(self.out, 'none')) for setting, value in bundled)], env=env)
        run(['cmake', '--build', folder, '-j', str(self.args.jobs), '--target', 'fuel_ingame.vpk-vpk'], env=env)
        shutil.copyfile(os.path.join(folder, 'samples', 'fuel_ingame', 'fuel_ingame.vpk'), self.vpk + '.part')
        if os.path.isfile(self.vpk_with_music):
            os.remove(self.vpk_with_music)  # ours, of an earlier build
        os.replace(self.vpk + '.part', self.vpk)
        if music:
            assets.add_music(self.vpk, self.vpk_with_music)
        say('  %s the procedural music (%s).' % (('With', '--no-music builds without') if music else
                                                 ('Without', 'the packs in data/music/ and --with-music put it in')))

    def made_vpk(self):
        """The one the last build was for."""
        return self.vpk_with_music if os.path.isfile(self.vpk_with_music) else self.vpk

    def data_inputs(self):
        self.game()
        return fingerprint(file_stamp(self._files), content_stamp(tree('tools/stage_game_data.py')))

    def data_outputs(self):
        # the copies keep the game's spelling, which the console's card does not care about
        return [stage.game_path(self.data, p) for p in ('WORLD/USA1.DPC', 'DATAS/SHARED.DPC', 'MUSIC/MENU.wav')]

    def data_make(self):
        force = ['--force'] if self.args.force else []
        run([sys.executable, '-B', os.path.join(TOOLS, 'stage_game_data.py'), '--e9', '--no-procedural-music',
             '--game-dir', self.game(), '--dest', self.data, *force])

    def shader_files(self):
        hit = stage.resolve_case_insensitive(self.game(), 'shaders')
        if not hit:
            raise Blocked('the game folder has no shaders/ folder')
        return [os.path.join(hit[0], n) for n in os.listdir(hit[0]) if os.path.isfile(os.path.join(hit[0], n))]

    def shaders_inputs(self):
        return fingerprint(file_stamp(self.shader_files()))

    def shaders_outputs(self):
        return [os.path.join(self.data, 'shaders')]

    def shaders_make(self):
        """The game's own shader source files. The programs made from them are in the VPK."""
        made = os.path.join(self.data, 'shaders.part')
        shutil.rmtree(made, ignore_errors=True)
        os.makedirs(made)
        for path in self.shader_files():
            shutil.copyfile(path, os.path.join(made, os.path.basename(path)))
        move_into_place(made, os.path.join(self.data, 'shaders'))

    def music_inputs(self):
        if not self.args.from_game:
            return fingerprint('none')
        game = self.game()
        sources = [stage.game_path(game, 'MUSIC/' + n) for n in ('freeride.wav', 'MENU.wav')]
        return fingerprint('from game', file_stamp(sources), content_stamp(tree('tools/build_procedural_music.py')))

    def music_outputs(self):
        return [self.pack] if self.args.from_game else []

    def music_make(self):
        if not self.args.from_game:
            for path in (self.pack, os.path.splitext(self.pack)[0] + '.names'):  # cut from the game earlier: it would win
                if os.path.isfile(path):
                    os.remove(path)
            say('  Nothing to do: only --from-game cuts music from your game.')
            return
        os.makedirs(os.path.dirname(self.pack), exist_ok=True)
        game = self.game()
        low, high = MUSIC_PYTHON
        if not low <= sys.version_info[:2] <= high:
            raise Blocked('the music packages need Python %d.%d to %d.%d' % (*low, *high))
        if platform.system() == 'Linux' and not have_packages('music.done'):
            install('torch.done', ['torch==2.6.*', 'torchaudio==2.6.*'],
                    ['--index-url', 'https://download.pytorch.org/whl/cpu'])
        install('music.done', MUSIC_PACKAGES)
        work = os.path.join(self.out, 'music-work')
        if self.args.force:
            shutil.rmtree(os.path.join(work, 'stems'), ignore_errors=True)
        run([venv_python(), '-B', os.path.join(TOOLS, 'build_procedural_music.py'), '--game-dir', game,
             '--output', self.pack, '--work', work], env=environment(self.sdk() or ''))

    # --- running them ---
    def need(self, step):
        """Called by a step that cannot work without another one."""
        if not self.is_done(step, getattr(self, step + '_inputs')(), getattr(self, step + '_outputs')()):
            raise Blocked('it needs the step "%s" first: ./build.sh %s' % (step, step))

    def state(self, step):
        try:
            done = self.is_done(step, getattr(self, step + '_inputs')(), getattr(self, step + '_outputs')())
        except (Blocked, OSError):
            return 'not possible yet'
        if done:
            return 'done'
        return 'out of date' if os.path.isfile(self.state_path(step)) else 'to do'

    def run_step(self, step):
        """('done' | 'skipped' | 'left out' | 'failed' | 'blocked', why)"""
        global log_file
        os.makedirs(os.path.join(self.out, 'logs'), exist_ok=True)
        os.makedirs(os.path.join(self.out, 'state'), exist_ok=True)
        log = os.path.join(self.out, 'logs', step + '.log')
        log_file = open(log, 'a', encoding='utf-8')
        log_file.write('\n=== %s %s\n' % (time.strftime('%Y-%m-%d %H:%M:%S'), ' '.join(sys.argv[1:])))
        try:
            inputs = getattr(self, step + '_inputs')()
            if not self.args.force and self.is_done(step, inputs, getattr(self, step + '_outputs')()):
                say('  already done')
                return 'skipped', ''
            if os.path.isfile(self.state_path(step)):
                os.remove(self.state_path(step))  # our own stamp: not valid while the step runs
            getattr(self, step + '_make')()
            missing = [p for p in getattr(self, step + '_outputs')() if not os.path.exists(p)]
            if missing:
                raise OSError('it ran, but %s is not there' % missing[0])
            with open(self.state_path(step) + '.part', 'w', encoding='ascii') as f:
                f.write(getattr(self, step + '_inputs')() + '\n')
            os.replace(self.state_path(step) + '.part', self.state_path(step))
            return 'done', ''
        except LeftOut as e:
            say('  Left out: %s' % e)
            return 'left out', str(e)
        except Blocked as e:
            say('  Not possible: %s' % e)
            return 'blocked', str(e)
        except (subprocess.CalledProcessError, OSError, SystemExit) as e:
            if isinstance(e, subprocess.CalledProcessError):
                why = '%s returned %d' % (os.path.basename(e.cmd[0]), e.returncode)
            else:
                why = str(e)
            say('  FAILED: %s\n  Log: %s\n  Go on with: %s' % (why, log, again(self.args, step)))
            return 'failed', why
        finally:
            log_file.close()
            log_file = None


STEPS = {
    'sdk': ('VitaSDK', ()),
    'python': ('Python packages', ()),
    'livearea': ('Home screen pictures', ()),
    'bink': ('Decoder for the films of the game', ('sdk',)),
    'mymusic': ('Decoders for the files of MY MUSIC', ('sdk',)),
    'vpk': ('Building the program', ('sdk',)),
    'data': ('Copying the game data', ()),
    'shaders': ("The game's shader files", ()),
    'music': ('Free-ride music cut from your game', ()),
}


def system_problems(args):
    """What only the system or the user can provide, before anything starts."""
    problems = []

    def line(ok, name, detail='', fix='see below'):
        say('  %s  %-22s %s' % ('ok     ' if ok else 'MISSING', name, detail))
        if not ok:
            problems.append((name, fix))

    say('Your computer (%s %s):' % (platform.system(), platform.machine()))
    own_pictures = not assets.present(assets.PICTURES)  # then Pillow and a small C++ reader make them
    line(sys.version_info >= (3, 9), 'Python 3.9 or newer', sys.version.split()[0])
    if own_pictures or args.from_game:
        try:
            import ensurepip  # noqa: F401
            import venv  # noqa: F401
            line(True, 'Python venv')
        except ImportError:
            line(False, 'Python venv', fix='sudo apt install python3-venv')
    cmake = version_of('cmake')
    line(bool(cmake) and cmake >= (3, 16), 'CMake 3.16 or newer', '%d.%d' % cmake if cmake else '')
    builder = shutil.which('ninja') or shutil.which('make')
    line(bool(builder), 'Ninja or make', builder or '')
    if own_pictures:
        line(bool(cxx_for_host()), 'C++ compiler', cxx_for_host() or '')
    for tool in ('curl', 'tar', 'bzip2'):
        line(bool(shutil.which(tool)), tool)
    line(unpacks_xz(), 'xz')  # the source of FFmpeg: films and MY MUSIC
    if music_problem(args):
        line(False, 'Procedural music', 'data/music/', music_problem(args))
    return problems


def check(setup):
    args = setup.args
    problems = system_problems(args)
    say('Your copy of the game:')
    size = 0
    try:
        setup.game()
        size = sum(map(os.path.getsize, setup._files))
        say('  ok       %s (%d files, %.1f GB)' % (args.game_dir, len(setup._files), size / 1e9))
    except Blocked as e:
        say('  MISSING  %s' % e)
        problems.append(('game', str(e)))
    at = args.out
    while not os.path.isdir(at):
        at = os.path.dirname(at)
    music = with_music(args)
    packs = sum(os.path.getsize(os.path.join(REPO, n)) for n in assets.MUSIC if n not in packs_absent())
    # the VPK with the music is made beside the one without
    needed = size + 1.5e9 + (packs if music else 0) + (4e9 if args.from_game else 0)
    say('Room in %s: %.1f GB free; about %.1f GB are needed' % (args.out, shutil.disk_usage(at).free / 1e9, needed / 1e9))
    say('The VPK is built %s the procedural music (--with-music, --no-music).' % ('with' if music else 'without'))
    say('Steps:')
    for step in STEPS:
        say('  %-9s %s' % (step, setup.state(step)))
    wanted = downloads(args)
    if wanted:
        say('Still to be downloaded:')
        for text in wanted:
            say('  - ' + text)
    if problems:
        say('\nNot yet possible:')
        for name, fix in problems:
            say('  %s: %s' % (name, fix))
        say('\n' + SYSTEM_HELP)
        return 2
    say('\nEverything you have to provide is there.')
    return 0


def send(setup, host):
    for step in ('vpk', 'data', 'shaders'):
        if not os.path.isfile(setup.state_path(step)):  # finished, whichever options it was built with
            say('send: the step "%s" is not done: ./build.sh %s' % (step, step))
            return 2
    for name in ('fuel', 'fuelgx'):  # two calls: the upload only writes below ux0:/data/
        if not os.path.isdir(os.path.join(setup.data_root, name)):
            continue
        top = os.path.join(setup.data_root, name)
        items = [(setup.made_vpk(), os.path.basename(setup.made_vpk()))] if name == 'fuel' else []
        for folder, _, names in os.walk(top):
            items += [(os.path.join(folder, n), os.path.relpath(os.path.join(folder, n), top).replace(os.sep, '/'))
                      for n in sorted(names) if not n.endswith('.part')]
        stage.upload_items_vita(items, host, 1337, 1338, '/ux0:/data/' + name, name)
    say('Copied. In VitaShell open ux0:data/fuel/%s to install it.' % os.path.basename(setup.made_vpk()))
    return 0


def saved_game(path=None):
    """The game folder, remembered inside the clone (git-ignored)."""
    store = os.path.join(DEPS, 'game-folder')
    if path:
        os.makedirs(DEPS, exist_ok=True)
        with open(store, 'w', encoding='utf-8') as f:
            f.write(path + '\n')
    elif os.path.isfile(store):
        with open(store, encoding='utf-8') as f:
            return f.read().strip() or None
    return path


def finish(setup, results):
    say('\n  step      result')
    for step, (result, why) in results.items():
        say('  %-9s %s%s' % (step, result, ': ' + why if why else ''))
    failed = [s for s, (r, _) in results.items() if r in ('failed', 'blocked')]
    needed = [s for s in failed if s not in ('music', 'livearea', 'bink', 'mymusic')]
    if needed:
        say('\nNot finished. After the cause is gone, go on with: ./build.sh %s' % needed[0])
        say('  (or ./build.sh, which skips what is done)')
        return 2 if all(results[s][0] == 'blocked' for s in needed) else 1
    say('\nReady.')
    say('  1. Copy %s to the PS Vita (USB or FTP) and install it with VitaShell.' % setup.made_vpk())
    say('  2. Copy what is in %s into ux0:data on the PS Vita.' % setup.data_root)
    say('  docs/INSTALL.md says what else the console needs, and what you should see.')
    if failed:
        say('  Left out: %s. To try again: %s%s' %
            (', '.join(failed), again(setup.args, failed[0]), ', then ./build.sh vpk' if failed[0] == 'livearea' else ''))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0], usage='./build.sh [step] [GAME_FOLDER] [options]',
                                 epilog='steps: ' + ' '.join(STEPS) + '; also: check, send HOST')
    ap.add_argument('words', nargs='*', help=argparse.SUPPRESS)
    ap.add_argument('--game-dir', help='your installed PC FUEL (also the plain argument; remembered)')
    ap.add_argument('--out', default='~/openfuel-setup', help='where everything goes (default %(default)s)')
    ap.add_argument('--check', action='store_true', help='the same as the step "check"')
    ap.add_argument('--yes', action='store_true', help='do not ask before downloading')
    ap.add_argument('--force', action='store_true', help='do finished steps again')
    ap.add_argument('--with-music', dest='music', action='store_true', default=None,
                    help='a VPK with the procedural music; needs the packs of the release in data/music/')
    ap.add_argument('--no-music', dest='music', action='store_false',
                    help='the small VPK without it (default: with it if packs are there)')
    ap.add_argument('--from-game', action='store_true',
                    help="music: cut a free-ride pack from your game's songs (downloads about 460 MB)")
    ap.add_argument('--vitasdk', help='use this VitaSDK instead of the pinned download')
    ap.add_argument('--jobs', type=int, default=os.cpu_count() or 4)
    args = ap.parse_args()
    words = list(args.words)
    command = words.pop(0) if words and words[0] in (*STEPS, 'check', 'send', 'all') else 'all'
    if args.check:
        command = 'check'
    if args.from_game and command not in ('all', 'music', 'check'):
        ap.error('--from-game goes with the music: ./build.sh music --from-game')
    host = words.pop(0) if command == 'send' and words else None
    if command == 'send' and not host:
        ap.error('send needs the address of the PS Vita: ./build.sh send HOST')
    if len(words) > 1:
        ap.error('unknown words: ' + ' '.join(words))
    given = args.game_dir or (words[0] if words else None) or os.environ.get('FUEL_GAME_DIR')
    if given:
        args.game_dir = os.path.abspath(os.path.expanduser(given))
        if command != 'check' and has_game(args.game_dir):
            saved_game(args.game_dir)
    else:
        args.game_dir = saved_game() or look_for_game()
    args.out = os.path.realpath(os.path.expanduser(args.out))
    for inside, what in ((REPO, 'the repository'), (args.game_dir, 'the game folder')):
        if inside and (args.out + os.sep).startswith(os.path.realpath(inside) + os.sep):
            ap.error('--out must not be inside ' + what)
    setup = Setup(args)

    if command == 'check':
        return check(setup)
    if command == 'send':
        return send(setup, host)

    wanted = [command] if command != 'all' else list(STEPS)
    if command == 'all':
        problems = system_problems(args)
        try:
            setup.game()
        except Blocked as e:
            problems.append(('game', str(e)))
        if problems:
            say('\nNot yet possible:')
            for name, fix in problems:
                say('  %s: %s' % (name, fix))
            say('\n' + SYSTEM_HELP)
            return 2
    if command in ('all', 'sdk', 'python', 'bink', 'mymusic', 'music') and not consent(args, wanted):
        return 2

    results = {}
    started = time.monotonic()
    for number, step in enumerate(wanted, 1):
        title, needs = STEPS[step]
        say('\n[%d/%d] %s: %s   (%d min)' % (number, len(wanted), step, title, (time.monotonic() - started) / 60))
        broken = [n for n in needs if results.get(n, ('done',))[0] in ('failed', 'blocked')]
        if broken:
            results[step] = ('skipped', 'needs ' + broken[0])
            say('  skipped: it needs "%s"' % broken[0])
            continue
        results[step] = setup.run_step(step)
    if command == 'all':
        for step, (result, why) in list(results.items()):
            if result == 'skipped' and why.startswith('needs '):
                results[step] = ('failed', 'not run, ' + why)
        return finish(setup, results)
    return {'done': 0, 'skipped': 0, 'left out': 0, 'failed': 1, 'blocked': 2}[results[command][0]]


if __name__ == '__main__':
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        sys.exit('\nStopped. Run the same command again to go on.')
