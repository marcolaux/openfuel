"""What a release carries beside the source: the compiled shader programs (data/shaders/), the four home screen
pictures (data/livearea/) and the packs of the procedural music (data/music/). None of them is in this repository.
The first two are in the tree of a release; the music packs are too large for a git host and
become release files of their own, beside the two VPKs. tools/setup.py takes all of them from data/.
data/release_assets.sha256 names every one of these files with its checksum.
"""
import hashlib
import os
import re
import shutil
import struct
import zipfile
import zlib

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MANIFEST = os.path.join('data', 'release_assets.sha256')
SHADERS = ('data/shaders/shadercache.pack', 'data/shaders/shadervariants.pack', 'data/shaders/index.txt')
SHADERS_EXTRA = ('data/shaders/usedshaders.txt',)  # which of them to read at the start; may be missing
PICTURES = tuple('data/livearea/' + n for n in ('icon0.png', 'pic0.png', 'bg.png', 'startup.png'))
FILE_LIMIT = 2 << 30  # what GitHub takes as one file of a release
FFMPEG = 'ffmpeg-7.1.1.tar.xz'  # the source of what the VPKs hold of FFmpeg, offered beside them
GIT_FILE_LIMIT = 100_000_000  # and as one file inside a repository


def source_text(name, repo=REPO):
    with open(os.path.join(repo, name), encoding='utf-8') as f:
        return f.read()


def music_packs():
    """The packs the game looks for, from its own list: free ride first, then one for each riff of the races."""
    text = source_text('include/fuelgx/music_packs.h')
    ride = re.search(r'kFreeRidePack\s*=\s*"([^"]+)"', text)[1]
    riffs = re.findall(r'"(\w+)"', re.search(r'kRaceRiffs\s*=\s*\{([^}]*)\}', text)[1])
    return tuple('data/music/' + n for n in (ride, *('race_%s.pack' % r for r in riffs)))


MUSIC = music_packs()


def vpk_names():
    """The two versions of a release: without the procedural music and with it. 01.00 is 1.0, 01.01 is 1.0.1, 01.10 is 1.1."""
    found = re.search(r'FUELIG001 fuel_ingame\.self\s+VERSION (\d+)\.(\d)(\d)\s', source_text('samples/fuel_ingame/CMakeLists.txt'))
    name = 'openfuel-vita-%d.%s' % (int(found[1]), found[2] + ('.' + found[3] if found[3] != '0' else ''))
    return name + '.vpk', name + '-with-music.vpk'


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


def expected(repo=REPO):
    """path inside the tree -> checksum, from the manifest"""
    out = {}
    with open(os.path.join(repo, MANIFEST), encoding='ascii') as f:
        for line in f:
            if line.strip() and not line.startswith('#'):
                digest, name = line.split()
                out[name] = digest
    return out


def present(names, repo=REPO):
    return all(os.path.isfile(os.path.join(repo, n)) for n in names)


def check_sum(path, name, repo=REPO):
    want = expected(repo).get(name)
    if sha256(path) != want:
        raise OSError('%s is not the file this version was released with (checksum differs from %s)' % (name, MANIFEST))


def shader_version(repo=REPO):
    """The version tag the program expects in a pack (sb::VersionTag() in src/gxm_shader_build.cpp)."""
    text = ''
    for name in ('src/gxm_shader_build.h', 'src/gxm_shader_build.cpp'):
        with open(os.path.join(repo, name), encoding='utf-8') as f:
            text += f.read()
    parts = [re.search(p, text) for p in (r'kBlobFormat = (\d+);', r'kTranslatorTag = "([^"]*)";',
                                          r'kOptionsTag = "([^"]*)";')]
    if not all(parts):
        raise OSError('cannot find the shader version in src/gxm_shader_build.cpp')
    return zlib.crc32('fuelgx-shader|blob{}|{}|{}'.format(*(m[1] for m in parts)).encode())


def check_pack(path, name, repo=REPO):
    """Right file, whole, and made for this version of the program."""
    check_sum(path, name, repo)
    with open(path, 'rb') as f:
        header = f.read(32)
    if len(header) < 32 or header[:4] != b'FXPK':
        raise OSError(name + ' is not a shader pack')
    _, version, _, _, _, _, size = struct.unpack('<7I', header[4:])
    if size != os.path.getsize(path):
        raise OSError(name + ' is cut off')
    if version != shader_version(repo):
        raise OSError('%s was made for another version of the program' % name)


def check_music(path, name, repo=REPO):
    """Right file, whole, and in the pack format this version of the program reads (one for free ride, one for races)."""
    check_sum(path, name, repo)
    if name == MUSIC[0]:
        magic, source, constant = b'FPM2', 'include/fuelgx/procedural_music.h', 'kProceduralPackVersion'
    else:
        magic, source, constant = b'FRM1', 'include/fuelgx/race_music.h', 'kRacePackVersion'
    version = re.search(constant + r'\s*=\s*(\d+)', source_text(source, repo))
    with open(path, 'rb') as f:
        header = f.read(6)
    if len(header) < 6 or header[:4] != magic:
        raise OSError(name + ' is not a music pack')
    if not version or struct.unpack('<H', header[4:])[0] != int(version[1]):
        raise OSError(name + ' was made for another version of the program')


def check(path, name, repo=REPO):
    """Whatever kind of asset it is."""
    kind = check_music if name in MUSIC else check_pack if name.endswith('.pack') else check_sum
    kind(path, name, repo)


def add_music(small, large):
    """The VPK with the procedural music: the other one, byte for byte, and the packs behind it."""
    part = large + '.part'
    shutil.copyfile(small, part)
    with zipfile.ZipFile(part, 'a', zipfile.ZIP_DEFLATED) as vpk:
        for name in MUSIC:
            entry = zipfile.ZipInfo('music/' + os.path.basename(name), (2026, 1, 1, 0, 0, 0))
            entry.compress_type = zipfile.ZIP_DEFLATED
            entry.external_attr = 0o644 << 16
            entry.file_size = os.path.getsize(os.path.join(REPO, name))
            with open(os.path.join(REPO, name), 'rb') as source, vpk.open(entry, 'w') as target:
                shutil.copyfileobj(source, target, 1 << 20)
    os.replace(part, large)


def check_ffmpeg(path, repo=REPO):
    """The source both FFmpeg builds were made from, by the checksum they ask for."""
    for script in ('tools/build_ffmpeg_vita.sh', 'tools/build_user_music.sh'):
        if sha256(path) != re.search(r'^EXPECTED_SHA256=(\w+)', source_text(script, repo), re.M)[1]:
            raise OSError('%s is not the source %s builds from' % (path, script))


def program_bytes(self_file):
    """What a console loads of a program file (eboot.bin, .suprx): its segments, unpacked."""
    if self_file[:4] != b'SCE\0':
        raise OSError('not a program file of the PS Vita')
    elf, _, _, table = struct.unpack_from('<4Q', self_file, 0x40)
    out = []
    for i in range(struct.unpack_from('<H', self_file, elf + 44)[0]):
        offset, length, packing, _ = struct.unpack_from('<4Q', self_file, table + 32 * i)
        part = self_file[offset:offset + length]
        out.append(zlib.decompress(part) if packing == 2 else part)
    if sum(map(len, out)) < 100_000:
        raise OSError('cannot unpack a program file')
    return b'\n'.join(out)


def check_vpks(small, large, repo=REPO):
    """The two versions of a release: the same program, everything a player needs, and only the music is different."""
    contents = []
    for path in (small, large):
        with zipfile.ZipFile(path) as vpk:
            found = {}
            for name in vpk.namelist():
                h = hashlib.sha256()
                with vpk.open(name) as f:  # reading to the end also checks the CRC
                    for block in iter(lambda: f.read(1 << 20), b''):
                        h.update(block)
                if name in found:
                    raise OSError('%s holds %s twice' % (path, name))
                found[name] = h.hexdigest()
            contents.append(found)
    without, with_music = contents
    music = {'music/' + os.path.basename(n): expected(repo).get(n) for n in MUSIC}
    lacks = [n for n in ('eboot.bin', 'user_music.suprx', 'licenses/NOTICE.txt', 'licenses/LICENSE.txt',
                         'licenses/FFmpeg-LGPLv2.1.txt', 'licenses/FFmpeg-other-notices.txt', 'licenses/newlib.txt',
                         'licenses/VitaSDK.txt', 'licenses/GCC-runtime.txt',
                         'sce_sys/icon0.png', *('shaders/' + os.path.basename(n) for n in (*SHADERS, *SHADERS_EXTRA)))
             if n not in without]
    if lacks:
        raise OSError('%s lacks %s' % (small, ', '.join(lacks)))
    if any(n.startswith('music/') for n in without):
        raise OSError(small + ' holds music')
    if {n: d for n, d in with_music.items() if n not in music} != without:
        raise OSError('the two VPKs differ in more than the music')
    wrong = [n for n, digest in music.items() if not digest or with_music.get(n) != digest]
    if wrong:
        raise OSError('%s: missing or not the released file: %s' % (large, ', '.join(wrong)))
    return without['eboot.bin']
