// Host tests of the player's own music without FFmpeg: the folder, the random order, the packets of every kind of file, damaged
// and hostile ones, the resampler, and the whole player with a stand-in for the decoders. All files are made here.
// The real decoders: tools/check_user_music.sh.
#include "test_tmp.h"
#include "fuelgx/fuel_audio.h"
#include "fuelgx/user_music.h"
#include "user_music_files.h"
#include "user_music_module/user_music_module.h"
#include "user_music_sound.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <chrono>
#include <functional>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace fuelgx;
using namespace fuelgx::usermusic;

namespace
{

int g_checks = 0, g_failures = 0;
#define CHECK(cond, ...)                                  \
    do                                                    \
    {                                                     \
        ++g_checks;                                       \
        if (!(cond))                                      \
        {                                                 \
            ++g_failures;                                 \
            printf("FAIL [%s:%d]: ", __FILE__, __LINE__); \
            printf(__VA_ARGS__);                          \
            printf("\n");                                 \
        }                                                 \
    } while (0)

using Bytes = std::vector<uint8_t>;
uint32_t g_random = 1u;
uint32_t Random()
{
    g_random = g_random * 1664525u + 1013904223u;
    return g_random >> 8;
}

void Text(Bytes* b, const char* s) { b->insert(b->end(), s, s + strlen(s)); }
void Big(Bytes* b, uint64_t v, int n)
{
    while (n-- > 0)
        b->push_back(n < 8 ? static_cast<uint8_t>(v >> (8 * n)) : uint8_t(0));
}
void Little(Bytes* b, uint64_t v, int n)
{
    for (int i = 0; i < n; ++i)
        b->push_back(i < 8 ? static_cast<uint8_t>(v >> (8 * i)) : uint8_t(0));
}
void Add(Bytes* b, const Bytes& more) { b->insert(b->end(), more.begin(), more.end()); }

struct Memory final : ByteSource
{
    Bytes bytes;
    uint64_t read = 0u;
    uint32_t reads = 0u;
    uint32_t failAfter = ~0u;
    int Read(uint64_t offset, void* out, uint32_t count) override
    {
        if (reads++ >= failAfter)
            return -1;
        const uint64_t n = offset >= bytes.size() ? 0u : std::min<uint64_t>(count, bytes.size() - offset);
        if (n)
            memcpy(out, bytes.data() + offset, n);
        read += n;
        return static_cast<int>(n);
    }
    uint64_t Size() const override { return bytes.size(); }
};

struct Opened
{
    std::string wrong;
    TrackFormat format;
    Bytes extra;
    std::vector<Bytes> packets;
    uint64_t total = 0u;
};

Opened Take(Memory* m, size_t most = 100000u)
{
    Opened r;
    Bytes window(Demuxer::kWindowBytes), extra(kMaxExtra);
    static Demuxer* d = nullptr;
    delete d;
    d = new Demuxer(window.data());
    if (const char* wrong = d->Open(m, &r.format, extra.data(), kMaxExtra))
    {
        r.wrong = wrong;
        return r;
    }
    CHECK(r.format.extraBytes <= kMaxExtra, "extra bytes %u", r.format.extraBytes);
    r.extra.assign(extra.begin(), extra.begin() + r.format.extraBytes);
    while (const uint32_t room = d->Room())
    {
        if (room > kMaxPacket)
        {
            CHECK(false, "a packet of %u", room);
            break;
        }
        Bytes p(room); // Exactly: the sanitizer sees a byte too many
        const uint32_t n = d->Next(p.data());
        if (n == 0u)
            break;
        CHECK(n <= room, "%u bytes for %u", n, room);
        p.resize(n);
        r.total += n;
        if (r.packets.size() < most)
            r.packets.push_back(std::move(p));
    }
    return r;
}

// ---- Files ----

Bytes Id3(uint32_t bytes)
{
    Bytes b;
    Text(&b, "ID3");
    Add(&b, {4, 0, 0, uint8_t(bytes >> 21 & 127), uint8_t(bytes >> 14 & 127), uint8_t(bytes >> 7 & 127), uint8_t(bytes & 127)});
    for (uint32_t i = 0u; i < bytes; ++i) // Looks like frames, to be a trap
        b.push_back(i % 5u == 0u ? 0xff : i % 5u == 1u ? 0xfb : 0x90);
    return b;
}

Bytes Mp3Frame(uint32_t n) // 128 kbit/s at 44.1 kHz: 417 bytes
{
    Bytes b = {0xff, 0xfb, 0x90, 0x00};
    while (b.size() < 417u)
        b.push_back(static_cast<uint8_t>((n + b.size()) & 0x7fu));
    return b;
}

Bytes AdtsFrame(uint32_t n)
{
    const uint32_t bytes = 200u + n % 90u;
    Bytes b = {0xff, 0xf1, 0x50, uint8_t(0x80 | (bytes >> 11)), uint8_t(bytes >> 3), uint8_t((bytes & 7u) << 5 | 0x1f), 0xfc};
    while (b.size() < bytes)
        b.push_back(static_cast<uint8_t>((n * 7u + b.size()) & 0x7fu));
    return b;
}

uint32_t Crc(const Bytes& b, uint32_t poly, int bits)
{
    uint32_t c = 0u;
    for (uint8_t v : b)
        for (int i = 7; i >= 0; --i)
        {
            const uint32_t top = ((c >> (bits - 1)) ^ (v >> i)) & 1u;
            c = ((c << 1) & ((1u << bits) - 1u)) ^ (top ? poly : 0u);
        }
    return c;
}

Bytes FlacFrame(uint32_t n)
{
    Bytes b = {0xff, 0xf8, 0xc9, 0x18}; // 4,096 samples, 44.1 kHz, stereo, 16 bits
    if (n < 128u)
        b.push_back(static_cast<uint8_t>(n));
    else
        Add(&b, {uint8_t(0xc0 | (n >> 6)), uint8_t(0x80 | (n & 63u))});
    b.push_back(static_cast<uint8_t>(Crc(b, 7u, 8)));
    const uint32_t bytes = 900u + n * 13u % 500u;
    while (b.size() < bytes)
        b.push_back(static_cast<uint8_t>(Random()));
    if (n % 3u == 0u) // Headers inside of a frame, which are none
        memcpy(&b[300], b.data(), 6u);
    Big(&b, Crc(b, 0x8005u, 16), 2);
    return b;
}

Bytes FlacHead(uint32_t picture)
{
    Bytes b;
    Text(&b, "fLaC");
    Add(&b, {0, 0, 0, 34});
    Big(&b, 4096, 2), Big(&b, 4096, 2), Big(&b, 0, 3), Big(&b, 2000, 3);
    Add(&b, {0x0a, 0xc4, 0x42, 0xf0, 0, 0, 0, 0}); // 44,100 Hz, 2 channels, 16 bits
    b.resize(b.size() + 16u);
    b.push_back(0x86), Big(&b, picture, 3);
    b.resize(b.size() + picture, 0xffu);
    return b;
}

struct Ogg
{
    Bytes out;
    uint32_t serial, page = 0u;
    void Page(const std::vector<Bytes>& packets, uint8_t flags, bool open = false) // `open`: the last one goes on
    {
        Bytes lacing, body;
        for (size_t i = 0u; i < packets.size(); ++i)
        {
            for (size_t k = 0u; k < packets[i].size() / 255u; ++k)
                lacing.push_back(255u);
            if (!(open && i + 1u == packets.size()))
                lacing.push_back(static_cast<uint8_t>(packets[i].size() % 255u));
            Add(&body, packets[i]);
        }
        Text(&out, "OggS");
        out.push_back(0u), out.push_back(flags);
        Little(&out, 0, 8), Little(&out, serial, 4), Little(&out, page++, 4), Little(&out, 0, 4);
        out.push_back(static_cast<uint8_t>(lacing.size()));
        CHECK(lacing.size() < 256u, "a page with %zu", lacing.size());
        Add(&out, lacing);
        Add(&out, body);
    }
    void Large(const Bytes& packet) // Over several pages
    {
        size_t at = 0u;
        for (bool first = true; at < packet.size() || first; first = false)
        {
            const size_t n = std::min<size_t>(packet.size() - at, 255u * 250u);
            const bool more = at + n < packet.size();
            Page({Bytes(packet.begin() + at, packet.begin() + at + n)}, first ? 0u : 1u, more);
            at += n;
        }
    }
};

Bytes OggPacket(uint32_t n)
{
    Bytes b(100u + n * 37u % 700u);
    for (size_t i = 0u; i < b.size(); ++i)
        b[i] = static_cast<uint8_t>(n + i * 3u);
    return b;
}

Bytes Vorbis(uint32_t comment, uint32_t count)
{
    Ogg o;
    o.serial = 77u;
    Bytes head;
    Text(&head, "\x01vorbis");
    Little(&head, 0, 4), head.push_back(2u), Little(&head, 44100, 4), Little(&head, 0, 12), Add(&head, {0xb8, 1});
    o.Page({head}, 2u);
    Bytes c;
    Text(&c, "\x03vorbis");
    c.resize(7u + comment, 'x');
    o.Large(c);
    Bytes s;
    Text(&s, "\x05vorbis");
    s.resize(4000u, 5u);
    o.Large(s);
    for (uint32_t i = 0u; i < count; i += 5u)
    {
        o.Page({OggPacket(i), OggPacket(i + 1u), OggPacket(i + 2u), OggPacket(i + 3u), OggPacket(i + 4u)}, 0u);
        if (i % 20u == 0u) // Another stream in the same file
        {
            const uint32_t kept = o.serial;
            o.serial = 5u;
            o.Page({Bytes(300u, 1u)}, 0u);
            o.serial = kept;
        }
    }
    return o.out;
}

Bytes Atom(const char* name, const Bytes& body)
{
    Bytes b;
    Big(&b, body.size() + 8u, 4);
    Text(&b, name);
    Add(&b, body);
    return b;
}

Bytes Mp4Sample(uint32_t n)
{
    Bytes b(50u + n * 31u % 400u);
    for (size_t i = 0u; i < b.size(); ++i)
        b[i] = static_cast<uint8_t>(n * 5u + i);
    return b;
}

// `faststart`: the index before the music. Chunks of 3, 3, then 5 samples, with something of another track between them
Bytes Mp4(uint32_t count, bool faststart, bool wide, uint32_t cover, const char* codec = "mp4a")
{
    Bytes data, offsets, sizes;
    std::vector<uint64_t> chunks;
    for (uint32_t i = 0u, chunk = 0u; i < count; ++chunk)
    {
        data.resize(data.size() + 100u, 0xeeu);
        chunks.push_back(data.size());
        for (uint32_t k = 0u; k < (chunk < 2u ? 3u : 5u) && i < count; ++k, ++i)
        {
            const Bytes s = Mp4Sample(i);
            Big(&sizes, s.size(), 4);
            Add(&data, s);
        }
    }
    const Bytes ftyp = Atom("ftyp", {'M', '4', 'A', ' ', 0, 0, 0, 0});
    const auto moov = [&](uint64_t base) {
        Bytes entry(6u, 0u);
        Big(&entry, 1, 2), Big(&entry, 0, 8), Big(&entry, 2, 2), Big(&entry, 16, 2), Big(&entry, 0, 4), Big(&entry, 44100u << 16, 4);
        Add(&entry, Atom("esds", {0, 0, 0, 0, 3, 0x80, 0x80, 0x80, 34, 0, 0, 0, 4, 20, 0x40, 0x15, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                  5, 2, 0x12, 0x10, 6, 1, 2}));
        Bytes stsd = {0, 0, 0, 0, 0, 0, 0, 1};
        Add(&stsd, Atom(codec, entry));
        Bytes stsz(8u, 0u);
        Big(&stsz, count, 4), Add(&stsz, sizes);
        Bytes stsc = {0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 1, 0, 0, 0, 3, 0, 0, 0, 1, 0, 0, 0, 3, 0, 0, 0, 5, 0, 0, 0, 1};
        Bytes stco(4u, 0u);
        Big(&stco, chunks.size(), 4);
        for (uint64_t c : chunks)
            Big(&stco, base + c, wide ? 8 : 4);
        Bytes stbl = Atom("stsd", stsd);
        Add(&stbl, Atom("stsc", stsc)), Add(&stbl, Atom("stsz", stsz)), Add(&stbl, Atom(wide ? "co64" : "stco", stco));
        Bytes mdia = Atom("mdhd", Bytes(24u, 0u));
        Add(&mdia, Atom("hdlr", {0, 0, 0, 0, 0, 0, 0, 0, 's', 'o', 'u', 'n', 0, 0, 0, 0}));
        Add(&mdia, Atom("minf", Atom("stbl", stbl)));
        // A picture as a track of its own comes first
        Bytes other = Atom("mdia", Atom("hdlr", {0, 0, 0, 0, 0, 0, 0, 0, 'v', 'i', 'd', 'e', 0, 0, 0, 0}));
        Bytes all = Atom("trak", other);
        Add(&all, Atom("trak", Atom("mdia", mdia)));
        Add(&all, Atom("udta", Bytes(cover, 0x55u)));
        return Atom("moov", all);
    };
    Bytes out = ftyp;
    if (faststart)
    {
        const size_t head = moov(0u).size();
        Add(&out, moov(ftyp.size() + head + 8u));
        Add(&out, Atom("mdat", data));
    }
    else
    {
        Add(&out, Atom("mdat", data));
        Add(&out, moov(ftyp.size() + 8u));
    }
    return out;
}

Bytes Wav(uint32_t rate, uint32_t channels, uint32_t tag, uint32_t bits, double seconds, double hz = 440.0)
{
    Bytes data;
    const uint32_t frames = static_cast<uint32_t>(seconds * rate);
    for (uint32_t i = 0u; i < frames; ++i)
    {
        const double v = 0.5 * sin(2.0 * M_PI * hz * i / rate);
        for (uint32_t c = 0u; c < channels; ++c)
        {
            if (tag == 3u && bits == 32u)
            {
                const float f = static_cast<float>(v);
                uint32_t u;
                memcpy(&u, &f, 4u);
                Little(&data, u, 4);
            }
            else if (tag == 3u)
            {
                uint64_t u;
                memcpy(&u, &v, 8u);
                Little(&data, u, 8);
            }
            else if (bits == 8u)
                data.push_back(static_cast<uint8_t>(128.0 + v * 127.0));
            else
                Little(&data, static_cast<uint64_t>(static_cast<int64_t>(v * ((1ll << (bits - 1u)) - 1))), int(bits / 8u));
        }
    }
    Bytes b;
    Text(&b, "RIFF"), Little(&b, 0, 4), Text(&b, "WAVE");
    Text(&b, "LIST"), Little(&b, 5, 4), b.resize(b.size() + 6u);
    Text(&b, "fmt "), Little(&b, 16, 4), Little(&b, tag, 2), Little(&b, channels, 2), Little(&b, rate, 4);
    Little(&b, rate * channels * bits / 8u, 4), Little(&b, channels * bits / 8u, 2), Little(&b, bits, 2);
    Text(&b, "data"), Little(&b, data.size(), 4), Add(&b, data);
    return b;
}

// ---- Tests ----

void Order()
{
    for (uint32_t n : {1u, 2u, 3u, 4u, 5u, 7u, 16u, 17u, 100u, 1000u, 2000u})
        for (uint32_t seed : {1u, 2u, 0xdeadbeefu})
        {
            uint32_t last = ~0u;
            for (uint32_t round = 0u; round < 40u; ++round)
            {
                std::set<uint32_t> seen;
                bool twice = false;
                for (uint32_t i = 0u; i < n; ++i)
                {
                    const uint32_t v = InOrder(seed, round * n + i, n);
                    twice = twice || (v == last && n > 1u);
                    seen.insert(v);
                    last = v;
                }
                CHECK(seen.size() == n && *seen.rbegin() == n - 1u, "%u files: a round has %zu of them", n, seen.size());
                CHECK(!twice, "%u files, seed %u, round %u: one twice in a row", n, seed, round);
            }
        }
    uint32_t same = 0u;
    for (uint32_t i = 0u; i < 100u; ++i)
        same += InOrder(1u, i, 100u) == InOrder(2u, i, 100u) || InOrder(1u, i, 100u) == InOrder(1u, i + 100u, 100u);
    CHECK(same < 15u, "%u places alike in other orders", same);
}

void Put(const std::string& path, const Bytes& b)
{
    FILE* f = fopen(path.c_str(), "wb");
    CHECK(f != nullptr, "%s", path.c_str());
    if (!f)
        return;
    if (!b.empty())
        CHECK(fwrite(b.data(), 1, b.size(), f) == b.size(), "%s", path.c_str());
    fclose(f);
}

void Folder()
{
    CHECK(IsMusicName("a.mp3") && IsMusicName("B.FLAC") && IsMusicName("x.y.Ogg") && IsMusicName("歌.m4a"), "names");
    CHECK(!IsMusicName("a.jpg") && !IsMusicName("mp3") && !IsMusicName("._a.mp3") && !IsMusicName(".mp3") && !IsMusicName("a.wma"), "names");
    char t[64], small[6];
    TitleOf("ux0:data/fuel/mymusic/Mr. X/01 Für Élise.v2.mp3", t, sizeof(t));
    CHECK(strcmp(t, "01 Für Élise.v2") == 0, "%s", t);
    TitleOf("a/日本.mp3", small, sizeof(small)); // 3 bytes each
    CHECK(strcmp(small, "日") == 0, "%s", small);
    CopyCut("日本", small, 3u);
    CHECK(small[0] == '\0', "%s", small);

    const std::string base = test::TmpFile("mine/deep/music");
    CHECK(UserMusicPlayer::Count(base.c_str()) == 0u, "a folder that is not there");
    CHECK(UserMusicPlayer::MakeFolder(base.c_str()) && UserMusicPlayer::MakeFolder(base.c_str()), "made, and there already");
    Put(base + "/Käse & Brot 100%s%n.mp3", {});
    Put(base + "/日本語の歌.ogg", {});
    Put(base + "/cover.jpg", {});
    Put(base + "/._x.mp3", {});
    mkdir((base + "/Album").c_str(), 0777);
    mkdir((base + "/Album/CD 2").c_str(), 0777);
    mkdir((base + "/folder.mp3").c_str(), 0777);
    Put(base + "/Album/1.flac", {});
    Put(base + "/Album/CD 2/no.flac", {});
    uint32_t others = 0u;
    char path[512];
    CHECK(ScanFolder(base.c_str(), 2000u, -1, nullptr, 0u, &others, nullptr) == 3u && others == 1u, "3 files, %u others", others);
    std::set<std::string> all;
    for (int i = 0; i < 3; ++i)
    {
        ScanFolder(base.c_str(), 2000u, i, path, sizeof(path), nullptr, nullptr);
        struct stat st;
        CHECK(stat(path, &st) == 0, "%s", path);
        all.insert(path);
    }
    CHECK(all.size() == 3u, "each once");
    ScanFolder(base.c_str(), 2000u, 3, path, sizeof(path), nullptr, nullptr);
    CHECK(path[0] == '\0', "there is no fourth");
    ScanFolder(base.c_str(), 2000u, 0, path, 10u, nullptr, nullptr); // Too long for it: never half a path
    CHECK(path[0] == '\0', "%s", path);
    const std::string many = test::TmpFile("many");
    mkdir(many.c_str(), 0777);
    for (int i = 0; i < 1000; ++i)
        Put(many + "/" + std::to_string(i) + ".mp3", {});
    CHECK(UserMusicPlayer::Count(many.c_str()) == 1000u, "1,000 files");
    CHECK(ScanFolder(many.c_str(), 300u, -1, nullptr, 0u, nullptr, nullptr) == 300u, "not more than asked");
    const volatile uint32_t quit = 1u;
    CHECK(ScanFolder(many.c_str(), 300u, -1, nullptr, 0u, nullptr, &quit) == 0u, "ended early");
}

void Same(const char* what, const Opened& o, uint32_t count, const std::function<Bytes(uint32_t)>& wanted)
{
    CHECK(o.wrong.empty(), "%s: %s", what, o.wrong.c_str());
    CHECK(o.packets.size() == count, "%s: %zu packets of %u", what, o.packets.size(), count);
    for (uint32_t i = 0u; i < o.packets.size() && i < count; ++i)
        if (o.packets[i] != wanted(i))
        {
            CHECK(false, "%s: packet %u with %zu bytes is another one", what, i, o.packets[i].size());
            return;
        }
}

void Packets()
{
    {
        Memory m; // A picture of 3 MB before it, a tag of the old kind behind it
        m.bytes = Id3(3000000u);
        const size_t begin = m.bytes.size();
        for (uint32_t i = 0u; i < 500u; ++i)
            Add(&m.bytes, Mp3Frame(i));
        Text(&m.bytes, "TAG");
        m.bytes.resize(m.bytes.size() + 125u, 0u);
        const Opened o = Take(&m);
        Same("mp3", o, 500u, Mp3Frame);
        CHECK(o.format.codec == UM_MP3 && o.format.rate == 44100u && o.format.channels == 2u, "mp3 format");
        CHECK(m.read < m.bytes.size() - begin + 200000u, "the picture was read: %llu bytes", (unsigned long long)m.read);
        Memory hole; // Something broken in the middle
        hole.bytes.assign(m.bytes.begin() + begin, m.bytes.begin() + begin + 417 * 100);
        hole.bytes.resize(hole.bytes.size() + 5000u, 0x11u);
        hole.bytes.insert(hole.bytes.end(), m.bytes.begin() + begin + 417 * 100, m.bytes.end());
        Same("mp3 with a hole", Take(&hole), 500u, Mp3Frame);
        Memory cut;
        cut.bytes.assign(m.bytes.begin() + begin, m.bytes.begin() + begin + 417 * 100 + 200);
        Same("mp3 cut off", Take(&cut), 100u, Mp3Frame);
    }
    {
        Memory m;
        m.bytes = Id3(100u);
        for (uint32_t i = 0u; i < 300u; ++i)
            Add(&m.bytes, AdtsFrame(i));
        const Opened o = Take(&m);
        Same("adts", o, 300u, AdtsFrame);
        CHECK(o.format.codec == UM_AAC && o.format.rate == 44100u && o.format.channels == 2u, "adts format");
    }
    {
        std::vector<Bytes> frames;
        for (uint32_t i = 0u; i < 400u; ++i)
            frames.push_back(FlacFrame(i));
        Memory m;
        m.bytes = FlacHead(5000000u);
        const size_t begin = m.bytes.size();
        for (const Bytes& f : frames)
            Add(&m.bytes, f);
        const Opened o = Take(&m);
        Same("flac", o, 400u, [&](uint32_t i) { return frames[i]; });
        CHECK(o.format.codec == UM_FLAC && o.format.rate == 44100u && o.format.channels == 2u && o.format.bits == 16u &&
                  o.extra.size() == 34u, "flac format");
        CHECK(m.read < m.bytes.size() - begin + 200000u, "the picture was read: %llu bytes", (unsigned long long)m.read);
        m.bytes[begin + frames[0].size() + 400u] ^= 1u; // The second one is damaged: it alone is missing
        const Opened d = Take(&m);
        CHECK(d.packets.size() == 399u && d.packets[1] == frames[2], "flac with a wrong bit: %zu", d.packets.size());
    }
    {
        Memory m;
        m.bytes = Vorbis(2000000u, 500u);
        const Opened o = Take(&m);
        Same("vorbis", o, 500u, OggPacket);
        CHECK(o.format.codec == UM_VORBIS && o.format.rate == 44100u && o.format.channels == 2u && o.extra.size() == 4033u,
              "vorbis format, %zu extra", o.extra.size());
        Ogg p;
        p.serial = 1u;
        Bytes head;
        Text(&head, "OpusHead");
        Add(&head, {1, 2, 0x38, 1, 0x44, 0xac, 0, 0, 0, 0, 0});
        p.Page({head}, 2u);
        p.Large(Bytes(100000u, 'O'));
        for (uint32_t i = 0u; i < 100u; ++i)
            p.Large(OggPacket(i));
        Memory q;
        q.bytes = p.out;
        const Opened u = Take(&q);
        Same("opus", u, 100u, OggPacket);
        CHECK(u.format.codec == UM_OPUS && u.format.rate == 48000u && u.format.skipFrames == 312u && u.extra == head, "opus format");
    }
    for (int k = 0; k < 4; ++k)
    {
        Memory m;
        m.bytes = Mp4(1000u, k & 1, k & 2, 3000000u);
        const Opened o = Take(&m);
        Same("m4a", o, 1000u, Mp4Sample);
        CHECK(o.format.codec == UM_AAC && o.format.rate == 44100u && o.extra == (Bytes{0x12, 0x10}), "m4a format");
        CHECK(m.read < m.bytes.size() - 2700000u, "the picture was read: %llu bytes of %zu", (unsigned long long)m.read, m.bytes.size());
    }
    {
        Memory m; // Ten hours: an index of 6 MB, read in pieces
        m.bytes = Mp4(1500000u, true, false, 0u);
        const Opened o = Take(&m, 100u);
        uint64_t wanted = 0u;
        for (uint32_t i = 0u; i < 1500000u; ++i)
            wanted += 50u + i * 31u % 400u;
        CHECK(o.wrong.empty() && o.total == wanted, "ten hours: %s %llu of %llu", o.wrong.c_str(), (unsigned long long)o.total,
              (unsigned long long)wanted);
    }
    for (uint32_t tag : {1u, 3u})
        for (uint32_t bits : {8u, 16u, 24u, 32u, 64u})
        {
            if ((tag == 1u) == (bits == 64u) || (tag == 3u && bits < 32u))
                continue;
            Memory m;
            m.bytes = Wav(48000u, 2u, tag, bits, 1.0);
            const Opened o = Take(&m);
            CHECK(o.wrong.empty() && o.total == 48000u * bits / 4u, "wav %u/%u: %s", tag, bits, o.wrong.c_str());
            std::vector<float> lr(48000u * 2u);
            size_t at = 0u;
            for (const Bytes& p : o.packets)
            {
                const void* plane[1] = {p.data()};
                const uint32_t frames = static_cast<uint32_t>(p.size() * 4u / bits);
                ToStereo(plane, o.format.pcm, false, 2u, 0u, frames, &lr[at * 2u]);
                at += frames;
            }
            double wrong = 0.0;
            for (size_t i = 0u; i < 48000u; ++i)
                wrong = std::max(wrong, fabs(lr[i * 2u + 1u] - 0.5 * sin(2.0 * M_PI * 440.0 * double(i) / 48000.0)));
            CHECK(wrong < (bits == 8u ? 0.02 : 1e-4), "wav %u/%u: off by %f", tag, bits, wrong);
        }
}

void Refused()
{
    const auto why = [](const Bytes& b) {
        Memory m;
        m.bytes = b;
        return Take(&m).wrong;
    };
    CHECK(!why({}).empty(), "0 bytes");
    CHECK(!why({0xff}).empty(), "1 byte");
    CHECK(!why(Bytes(100000u, 0u)).empty(), "zeros");
    CHECK(!why(Bytes(100000u, 0xffu)).empty(), "ones");
    CHECK(!why(Id3(5000u)).empty(), "only a tag");
    Bytes b;
    Text(&b, "<html>this is no music at all, whatever its name says</html>");
    CHECK(!why(b).empty(), "text");
    CHECK(why(Mp4(100u, true, false, 0u, "drms")).find("protected") != std::string::npos, "protected");
    CHECK(!why(Mp4(100u, true, false, 0u, "ec-3")).empty(), "another codec");
    CHECK(!why(Wav(48000u, 2u, 2u, 16u, 0.1)).empty(), "a compressed wav");
    CHECK(!why(Wav(48000u, 40u, 1u, 16u, 0.1)).empty(), "40 channels");
    CHECK(!why(Wav(1000000u, 2u, 1u, 16u, 0.01)).empty(), "1 MHz");
    CHECK(!why(Wav(48000u, 0u, 1u, 16u, 0.1)).empty(), "no channels");
    Bytes flac = FlacHead(10u);
    flac.resize(flac.size() + 3u);
    CHECK(!why(flac).empty(), "flac without frames");
    Memory m;
    m.bytes = Bytes(64u * 1024u * 1024u); // Noise: given up early, not read to its end
    for (uint8_t& v : m.bytes)
        v = static_cast<uint8_t>(Random());
    CHECK(!Take(&m).wrong.empty() && m.read < 12u * 1024u * 1024u, "noise: %llu bytes read", (unsigned long long)m.read);
}

// Bytes changed, pieces cut out, doubled, cut off: whatever comes, it ends, and nothing is written where it does not belong
void Damaged(uint32_t rounds)
{
    std::vector<Bytes> files;
    Bytes mp3 = Id3(300u), adts, flac = FlacHead(100u), opus;
    for (uint32_t i = 0u; i < 40u; ++i)
        Add(&mp3, Mp3Frame(i)), Add(&adts, AdtsFrame(i)), Add(&flac, FlacFrame(i));
    files = {mp3, adts, flac, Vorbis(500u, 40u), Mp4(60u, true, false, 50u), Mp4(60u, false, true, 50u), Wav(8000u, 2u, 1u, 16u, 0.3)};
    uint64_t packets = 0u;
    for (uint32_t r = 0u; r < rounds; ++r)
    {
        Memory m;
        m.bytes = files[r % files.size()];
        const uint32_t changes = 1u + Random() % 6u;
        for (uint32_t c = 0u; c < changes; ++c)
        {
            const bool head = Random() % 2u; // Where the numbers are
            const size_t limit = head ? std::min<size_t>(m.bytes.size(), 1500u) : m.bytes.size();
            if (limit < 8u)
                break;
            const size_t at = Random() % (limit - 4u);
            static const uint32_t values[] = {0u, 0xffffffffu, 0x7fffffffu, 0x80000000u, 1u, 0xffu, 0xffffu, 0x01000000u};
            switch (Random() % 6u)
            {
                case 0: m.bytes[at] = static_cast<uint8_t>(Random()); break;
                case 1: m.bytes[at] = static_cast<uint8_t>(m.bytes[at] ^ (1u << Random() % 8u)); break;
                case 2: memcpy(&m.bytes[at], &values[Random() % 8u], 4u); break;
                case 3: m.bytes.resize(at + 1u); break;
                case 4: m.bytes.erase(m.bytes.begin() + at, m.bytes.begin() + std::min(m.bytes.size(), at + Random() % 300u)); break;
                case 5:
                {
                    const Bytes piece(m.bytes.begin() + at, m.bytes.begin() + std::min(m.bytes.size(), at + Random() % 300u));
                    m.bytes.insert(m.bytes.begin() + at, piece.begin(), piece.end());
                }
            }
        }
        if (Random() % 10u == 0u)
            m.failAfter = Random() % 5u; // The card fails
        const Opened o = Take(&m, 4u);
        packets += o.packets.size();
        CHECK(m.reads < 5000u && o.total < 100u * m.bytes.size() + 1000000u, "round %u: %u reads, %llu bytes", r, m.reads,
              (unsigned long long)o.total);
    }
    CHECK(packets > rounds, "only %llu packets: the changes are too rough to test anything", (unsigned long long)packets);
}

void Sound()
{
    static Resampler r;
    for (uint32_t rate : {8000u, 11025u, 22050u, 32000u, 44056u, 44100u, 48000u, 88200u, 96000u, 176400u, 192000u})
    {
        r.SetRate(rate);
        const double hz = 1000.0;
        std::vector<float> in(rate * 2u), out;
        for (uint32_t i = 0u; i < rate; ++i)
            in[i * 2u] = static_cast<float>(0.5 * sin(2.0 * M_PI * hz * i / rate)), in[i * 2u + 1u] = -in[i * 2u];
        uint32_t made = 0u;
        float piece[Resampler::kIn * Resampler::kMostOut * 2u];
        for (uint32_t at = 0u; at < rate;)
        {
            const uint32_t n = std::min(1u + Random() % Resampler::kIn, rate - at);
            const uint32_t m = r.Process(&in[at * 2u], n, piece);
            CHECK(m <= n * Resampler::kMostOut, "%u: %u from %u", rate, m, n);
            out.insert(out.end(), piece, piece + m * 2u);
            made += m, at += n;
        }
        CHECK(made + 2u > 48000u && made < 48002u, "%u Hz: a second has %u frames", rate, made);
        // What is left when the tone is taken away
        double re = 0.0, im = 0.0, all = 0.0, left = 0.0;
        const uint32_t from = 4800u, n = 38400u;
        for (uint32_t i = 0u; i < n; ++i)
        {
            const double w = 2.0 * M_PI * hz * i / 48000.0, v = out[(from + i) * 2u];
            re += v * cos(w), im += v * sin(w);
        }
        re *= 2.0 / n, im *= 2.0 / n;
        for (uint32_t i = 0u; i < n; ++i)
        {
            const double w = 2.0 * M_PI * hz * i / 48000.0, v = out[(from + i) * 2u];
            all += v * v, left += (v - re * cos(w) - im * sin(w)) * (v - re * cos(w) - im * sin(w));
        }
        const double level = sqrt(re * re + im * im), noise = 10.0 * log10(left / all + 1e-20);
        CHECK(fabs(level - 0.5) < 0.01, "%u Hz: level %f", rate, level);
        CHECK(noise < (rate == 11025u || rate == 44056u ? -50.0 : -80.0), "%u Hz: noise %.1f dB", rate, noise);
        CHECK(fabs(out[20000] + out[20001]) < 1e-5, "left and right");
    }
    r.SetRate(96000u); // Above what 48 kHz can hold: gone, not mirrored
    std::vector<float> in(9600u * 2u), out(9600u * 2u);
    for (uint32_t i = 0u; i < 9600u; ++i)
        in[i * 2u] = in[i * 2u + 1u] = static_cast<float>(sin(2.0 * M_PI * 30000.0 * i / 96000.0));
    float most = 0.0f, piece[Resampler::kIn * Resampler::kMostOut * 2u];
    for (uint32_t at = 0u; at < 9600u; at += 240u)
    {
        const uint32_t n = r.Process(&in[at * 2u], 240u, piece);
        for (uint32_t i = 0u; i < n * 2u && at > 960u; ++i)
            most = std::max(most, fabsf(piece[i]));
    }
    CHECK(most < 0.003f, "30 kHz comes back with %f", most);

    const float loud[10] = {2.0f, -2.0f, 1.0f, -1.0f, 0.0f, 0.5f, -0.5f, 100.0f, 3.0f, -3.0f};
    int16_t s[10];
    ToPcm16(loud, 5u, s);
    CHECK(s[0] == 32767 && s[1] == -32768 && s[2] == 32767 && s[3] == -32768 && s[4] == 0 && s[5] == 16384 && s[6] == -16384 &&
              s[7] == 32767 && s[8] == 32767 && s[9] == -32768, "too loud: it stays at the edge");
    for (uint32_t c = 1u; c <= UM_MAX_CHANNELS; ++c) // All channels alike: as loud in the middle as they are, at most twice
    {
        const std::vector<int16_t> pcm(c * 4u, 8192);
        const void* plane[1] = {pcm.data()};
        float lr[8];
        ToStereo(plane, UM_S16, false, c, 0u, 4u, lr);
        CHECK(lr[6] > 0.2f && lr[6] < 0.35f && lr[6] == lr[7], "%u channels: %f %f", c, lr[6], lr[7]);
    }
}

// ---- The player ----

uint64_t g_mixed = 0u;
double g_loud = 0.0; // Of the last piece

// Lets the mixer play `seconds` as fast as the player follows
template <class Until>
bool Play(AudioMixer* mixer, UserMusicPlayer* player, double seconds, Until until)
{
    static int16_t out[1024];
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    for (uint64_t i = 0u; i < static_cast<uint64_t>(seconds * 48000.0) / 512u; ++i)
    {
        player->Update();
        mixer->MixStereoFrames(out, 512u);
        g_mixed += 512u;
        g_loud = 0.0;
        for (int16_t v : out)
            g_loud = std::max(g_loud, fabs(double(v)) / 32768.0);
        if (until())
            return true;
        if (std::chrono::steady_clock::now() > end)
            return false;
        std::this_thread::sleep_for(std::chrono::microseconds(300));
    }
    return false;
}

// Files of a steady tone each, so that every piece of the mixer tells which one it is
void LastFiles(AudioMixer* mixer, MusicRing* game, const std::string& base)
{
    const std::string tones = base + "_tones";
    mkdir(tones.c_str(), 0777);
    constexpr int kFiles = 4;
    for (int f = 0; f < kFiles; ++f)
    {
        Bytes b = Wav(48000u, 2u, 1u, 16u, 0.7);
        for (size_t i = b.size() - 33600u * 4u; i + 1u < b.size(); i += 2u)
        {
            const int16_t v = static_cast<int16_t>(4000 * (f + 1));
            memcpy(&b[i], &v, 2u);
        }
        Put(tones + "/" + std::string(1u, static_cast<char>('a' + f)) + ".wav", b);
    }
    Put(tones + "/broken.mp3", Bytes(3000u, 'x'));
    static int16_t out[256];
    std::vector<int> order;
    UserMusicPlayer p;
    const uint32_t gaps = p.Underruns();
    // Plays to the end by itself; the level of each file that was heard, and for how many frames
    const auto run = [&](int64_t lastAt, std::vector<std::pair<int, uint32_t>>* heard) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        int64_t frames = 0;
        bool called = false;
        while (p.Active() && std::chrono::steady_clock::now() < end)
        {
            p.Update();
            mixer->MixStereoFrames(out, 128u);
            for (int i = 0; i < 128; ++i)
            {
                if (abs(out[i * 2]) < 40)
                    continue;
                const int f = (out[i * 2] + 2000) / 4000;
                if (heard->empty() || heard->back().first != f)
                    heard->push_back({f, 0u});
                ++heard->back().second;
                ++frames;
            }
            if (!called && lastAt >= 0 && frames >= lastAt)
                p.LastFile(), called = true;
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
        return !p.Active() && p.State() == UserMusicState::Off && mixer->AttachedMusic() == game;
    };
    p.LastFile(); // Nothing to do
    for (int i = 0; i < 3 * kFiles; ++i)
    {
        CHECK(p.Start(mixer, tones.c_str(), 3u), "start");
        p.LastFile();
        std::vector<std::pair<int, uint32_t>> heard;
        CHECK(run(-1, &heard), "the end comes by itself");
        CHECK(heard.size() == 1u && heard[0].second + 64u >= 33600u && heard[0].second <= 33600u + 64u,
              "one file, all of it: %zu, %u frames", heard.size(), heard.empty() ? 0u : heard[0].second);
        order.push_back(heard.empty() ? 0 : heard[0].first);
        if (i % 2) // Also while the threads are still there
            Play(mixer, &p, 1000.0, [&] { return p.Released(); });
    }
    for (size_t i = 0u; i < order.size(); i += kFiles)
        CHECK(std::set<int>(order.begin() + i, order.begin() + i + kFiles).size() == size_t(kFiles), "a round has each once");
    // At any time, also when the next one is in the ring already: the last one heard is whole, and the next Start has another
    int before = -1;
    for (int i = 0; i < 24; ++i)
    {
        CHECK(p.Start(mixer, tones.c_str(), 3u), "start");
        std::vector<std::pair<int, uint32_t>> heard;
        const int64_t at = i < 12 ? 33600 - 16000 + 1500 * i : static_cast<int64_t>(Random() % 90000u) + 1;
        CHECK(run(at, &heard), "the end comes by itself, %d", int(at));
        const size_t files = static_cast<size_t>((at + 33599) / 33600);
        CHECK(!heard.empty() && heard.size() >= files && heard.size() <= files + 1u, "at %d: %zu files", int(at), heard.size());
        for (const auto& h : heard)
            CHECK(h.second + 700u >= 33600u && h.second <= 33600u + 64u, "at %d: %u frames", int(at), h.second);
        CHECK(heard.empty() || heard[0].first != before, "%d twice in a row", before);
        before = heard.empty() ? -1 : heard.back().first;
        Play(mixer, &p, 1000.0, [&] { return p.Released(); });
    }
    CHECK(p.Underruns() == gaps, "the end is no gap: %u", p.Underruns() - gaps);
    // Stop at any time: the next Start goes on behind the file that was heard, however far ahead the short ones are read
    order.clear();
    for (int i = 0; i < 6 * kFiles; ++i)
    {
        CHECK(p.Start(mixer, tones.c_str(), 8u), "start");
        int heard = 0;
        const int64_t wanted = 500 + Random() % 32000u;
        for (int64_t frames = 0, rounds = 0; frames < wanted && rounds < 40000; ++rounds)
        {
            p.Update();
            mixer->MixStereoFrames(out, 128u);
            if (abs(out[254]) > 1900)
                heard = (out[254] + 2000) / 4000, frames += 128;
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
        order.push_back(heard);
        p.Stop(0.0f);
    }
    for (size_t i = 0u; i < order.size(); i += kFiles)
        CHECK(std::set<int>(order.begin() + i, order.begin() + i + kFiles).size() == size_t(kFiles), "a round has each once");
    for (size_t i = 1u; i < order.size(); ++i)
        CHECK(order[i] != order[i - 1u], "%d twice in a row", order[i]);
    // Thought better of; paused; Stop and Next
    const auto never = [] { return false; };
    const auto plays = [&] { return Play(mixer, &p, 1000.0, [&] { return p.State() == UserMusicState::Playing && g_loud > 0.05; }); };
    CHECK(p.Start(mixer, tones.c_str(), 3u), "start");
    p.LastFile();
    CHECK(plays(), "it plays");
    CHECK(p.Start(mixer, tones.c_str(), 3u), "start clears it");
    Play(mixer, &p, 3.0, never);
    CHECK(p.Active() && p.Stats().tracks > 2u, "it goes on");
    p.LastFile();
    p.SetPaused(true);
    Play(mixer, &p, 1000.0, [&] { return mixer->AttachedMusic() == nullptr || !p.Active(); });
    if (p.Active())
    {
        Play(mixer, &p, 3.0, never);
        CHECK(p.Active(), "paused, it does not end");
    }
    p.SetPaused(false);
    CHECK(Play(mixer, &p, 1000.0, [&] { return !p.Active(); }) && p.State() == UserMusicState::Off, "then it does");
    for (int i = 0; i < 3; ++i)
    {
        CHECK(p.Start(mixer, tones.c_str(), 3u), "start"); // At i > 0 perhaps while the threads end
        p.LastFile();
        CHECK(plays(), "it plays");
        if (i == 0)
            p.Next();
        else
            p.Stop(i == 1 ? 0.1f : 0.0f);
        CHECK(Play(mixer, &p, 1000.0, [&] { return !p.Active(); }) || !p.Active(), "stopped");
        CHECK(p.State() == UserMusicState::Off && mixer->AttachedMusic() == game, "stopped");
    }
}

// The volume of the player's files: from the first sound, without a step while it changes, and nothing of it left for other music
void Volume(AudioMixer* mixer, MusicRing* game, const std::string& base)
{
    const std::string folder = base + "_volume";
    mkdir(folder.c_str(), 0777);
    Bytes b = Wav(48000u, 2u, 1u, 16u, 0.7);
    constexpr int16_t kLevel = 10000;
    for (size_t i = b.size() - 33600u * 4u; i + 1u < b.size(); i += 2u)
        memcpy(&b[i], &kLevel, 2u);
    Put(folder + "/steady.wav", b);
    static int16_t out[256];
    UserMusicPlayer p;
    int last = 0, most = 0, step = 0, wanted = 5000;
    uint32_t above = 0u; // Frames louder than wanted
    const auto play = [&](double seconds) { // By the clock, since the volume glides by it
        most = step = 0, above = 0u;
        const auto end = std::chrono::steady_clock::now() + std::chrono::microseconds(static_cast<int64_t>(seconds * 1e6));
        while (std::chrono::steady_clock::now() < end)
        {
            p.Update();
            mixer->MixStereoFrames(out, 128u);
            for (int i = 0; i < 128; ++i)
            {
                const int v = out[i * 2];
                step = std::max(step, abs(v - last));
                above += v > wanted + 100;
                most = std::max(most, v);
                last = v;
            }
            std::this_thread::sleep_for(std::chrono::microseconds(1000));
        }
    };
    p.SetVolume(0.5f);
    CHECK(p.Start(mixer, folder.c_str(), 3u), "start");
    play(0.4);
    CHECK(abs(last - 5000) < 60 && above <= 256u, "from the start: %d, louder for %u frames", last, above); // One block of the mixer, if the decoder is ready before the first one
    for (const float to : {0.4f, 0.1f, 1.0f, 0.1f, 0.8f, 0.79f, 0.1f})
    {
        const int from = last;
        p.SetVolume(to);
        play(0.4);
        const int want = static_cast<int>(to * 10000.0f);
        CHECK(abs(last - want) < 60 && most < std::max(from, want) + 60, "%d for %d, %d at most", last, want, most);
        CHECK(step < 60, "without a click: %d from one sample to the next", step);
    }
    p.SetPaused(true);
    play(0.5);
    CHECK(last == 0, "paused: %d", last);
    p.SetPaused(false);
    play(0.5);
    CHECK(abs(last - 1000) < 20 && most < 1020, "back as loud as before: %d", last);
    p.Stop(0.1f);
    play(0.3);
    wanted = 1000;
    CHECK(!p.Active() && p.Start(mixer, folder.c_str(), 3u), "again");
    play(0.4);
    CHECK(abs(last - 1000) < 20 && above <= 256u, "it stays after Stop: %d, louder for %u frames", last, above);
    p.Stop(0.0f);
    game->Restart(48000u);
    for (int i = 0; i < 4000; ++i)
    {
        const int16_t lr[2] = {kLevel, kLevel};
        game->Write(lr, 1u);
    }
    for (int i = 0; i < 20; ++i)
        mixer->MixStereoFrames(out, 128u);
    CHECK(mixer->AttachedMusic() == game && abs(out[254] - kLevel) < 100, "the game's music has its own volume: %d", out[254]);
    game->Restart(0u);
}

void Player()
{
    static AudioMixer mixer;
    static MusicRing game; // The game's own music, which gets its place back
    mixer.AttachMusic(&game);
    const std::string base = test::TmpFile("mymusic");
    mkdir(base.c_str(), 0777);
    const auto never = [] { return false; };
    {
        UserMusicPlayer p;
        CHECK(!p.Active() && p.State() == UserMusicState::Off && mixer.AttachedMusic() == &game, "nothing before Start");
        p.Update(), p.Next(), p.Stop();
        CHECK(p.Start(&mixer, base.c_str(), 1u) && p.Active(), "an empty folder starts");
        CHECK(Play(&mixer, &p, 100.0, [&] { return !p.Active(); }) && p.State() == UserMusicState::Nothing, "an empty folder: nothing");
        CHECK(mixer.AttachedMusic() == &game, "the game's music is back");
        p.Stop();
    }
    Put(base + "/empty.mp3", {});
    Put(base + "/text.ogg", Bytes(5000u, 'a'));
    Put(base + "/tiny.wav", Wav(44100u, 2u, 1u, 16u, 0.05));
    {
        UserMusicPlayer p;
        CHECK(p.Start(&mixer, base.c_str(), 1u), "start");
        CHECK(Play(&mixer, &p, 200.0, [&] { return !p.Active(); }) && p.State() == UserMusicState::Nothing, "only broken ones: nothing");
        CHECK(mixer.AttachedMusic() == &game, "the game's music is back");
    }
    Put(base + "/Ä one.wav", Wav(44100u, 2u, 1u, 16u, 1.0));
    Put(base + "/two.wav", Wav(48000u, 1u, 1u, 24u, 1.0));
    Put(base + "/three.WAV", Wav(8000u, 2u, 3u, 32u, 1.0));
    Bytes fake;
    for (uint32_t i = 0u; i < 60u; ++i)
        Add(&fake, Mp3Frame(i));
    Put(base + "/wrong ending.flac", fake); // For the stand-in decoder below
    {
        UserMusicPlayer p;
        CHECK(p.Start(&mixer, base.c_str(), 5u), "start");
        std::vector<std::string> titles;
        uint32_t last = 0u;
        const bool done = Play(&mixer, &p, 200.0, [&] {
            char t[100];
            const uint32_t n = p.Title(t, sizeof(t));
            if (n != last && strcmp(t, "tiny") != 0) // Heard once, and left out from then on
                titles.push_back(t);
            last = n;
            return titles.size() >= 14u;
        });
        CHECK(done && p.State() == UserMusicState::Playing, "it goes on and on: %zu titles", titles.size());
        for (size_t i = 0u; i + 4u <= titles.size() && i < 12u; i += 4u)
            CHECK(std::set<std::string>(titles.begin() + i, titles.begin() + i + 4u).size() == 4u, "a round has each once");
        for (size_t i = 1u; i < titles.size(); ++i)
            CHECK(titles[i] != titles[i - 1u], "%s twice in a row", titles[i].c_str());
        const UserMusicStats s = p.Stats();
        CHECK(s.files == 7u && s.skipped == 3u && s.memoryBytes <= 2u * 1024u * 1024u, "%u files, %u left out, %u bytes", s.files,
              s.skipped, s.memoryBytes);

        // Paused: silence, and the song stays where it is
        p.SetPaused(true);
        const auto wait = std::chrono::steady_clock::now();
        Play(&mixer, &p, 1000.0, [&] { return mixer.AttachedMusic() == nullptr; });
        const double fade = std::chrono::duration<double>(std::chrono::steady_clock::now() - wait).count();
        CHECK(fade > 0.2 && fade < 3.0, "the fade took %f s", fade);
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        const uint32_t track = p.Stats().tracks, at = p.Stats().playedMs;
        Play(&mixer, &p, 3.0, never);
        CHECK(p.Stats().tracks == track && p.Stats().playedMs == at && g_loud == 0.0 && p.Active(), "it goes on while it is paused");
        p.SetPaused(false);
        CHECK(Play(&mixer, &p, 100.0, [&] { return g_loud > 0.2; }), "it does not come back");

        const uint32_t before = p.Stats().tracks;
        p.Next();
        CHECK(Play(&mixer, &p, 100.0, [&] { return p.Stats().tracks > before; }), "Next");

        p.Stop(0.1f);
        CHECK(Play(&mixer, &p, 1000.0, [&] { return !p.Active(); }) && p.State() == UserMusicState::Off, "Stop");
        CHECK(mixer.AttachedMusic() == &game, "the game's music is back");
        // Again while the threads may still be on their way out
        CHECK(p.Start(&mixer, base.c_str(), 5u) && p.Active(), "again");
        CHECK(Play(&mixer, &p, 1000.0, [&] { return p.State() == UserMusicState::Playing && g_loud > 0.2; }), "it plays again");
        p.Stop(0.1f);
        p.Update();
        CHECK(p.Start(&mixer, base.c_str(), 5u), "changed one's mind");
        Play(&mixer, &p, 5.0, never);
        CHECK(p.Active() && p.State() == UserMusicState::Playing, "it goes on");
        for (int i = 0; i < 20; ++i) // At any moment
        {
            Play(&mixer, &p, 0.01 * (Random() % 20u), never);
            if (Random() % 2u)
                p.Next();
            p.Stop(0.0f);
            CHECK(!p.Active() && mixer.AttachedMusic() == &game, "at once");
            CHECK(p.Start(&mixer, base.c_str(), Random()), "start");
        }
    }
    CHECK(mixer.AttachedMusic() == &game, "the destructor gives it back");
    // As the game does it: one object, and a Start for every race and every free ride after a Stop(0) behind the black screen
    const std::string songs = base + "_long";
    mkdir(songs.c_str(), 0777);
    for (const char* name : {"a", "b", "c", "d", "e"})
        Put(songs + "/" + name + ".wav", Wav(44100u, 2u, 1u, 16u, 20.0));
    {
        UserMusicPlayer p;
        std::vector<std::string> titles;
        for (int i = 0; i < 15; ++i)
        {
            CHECK(p.Start(&mixer, songs.c_str(), 9u), "start");
            char t[100] = "";
            Play(&mixer, &p, 1000.0, [&] { return p.Title(t, sizeof(t)) != 0u; });
            titles.push_back(t);
            p.Stop(0.0f);
            CHECK(!p.Active() && p.State() == UserMusicState::Off && mixer.AttachedMusic() == &game, "at once");
        }
        for (size_t i = 0u; i < titles.size(); i += 5u)
            CHECK(std::set<std::string>(titles.begin() + i, titles.begin() + i + 5u).size() == 5u, "each Start has the next song");
        for (size_t i = 1u; i < titles.size(); ++i)
            CHECK(titles[i] != titles[i - 1u], "%s twice in a row", titles[i].c_str());
    }
    LastFiles(&mixer, &game, base);
    Volume(&mixer, &game, base);
    // Two players, one for free ride and one for races, in turn
    {
        UserMusicPlayer players[2];
        const std::string* const folders[2] = {&base, &songs};
        for (int i = 0; i < 8; ++i)
        {
            UserMusicPlayer& now = players[i % 2];
            UserMusicPlayer& other = players[1 - i % 2];
            CHECK(other.Released() && now.Released(), "both are gone before a Start");
            CHECK(now.Start(&mixer, folders[i % 2]->c_str(), 9u) && !now.Released(), "start");
            CHECK(Play(&mixer, &now, 1000.0, [&] { return now.State() == UserMusicState::Playing; }), "it plays");
            now.Stop(i % 4 < 2 ? 0.1f : 0.0f);
            CHECK(Play(&mixer, &now, 1000.0, [&] { return now.Released(); }) && !now.Active(), "it is released");
            CHECK(mixer.AttachedMusic() == &game, "the game's music is back");
        }
    }
    mixer.AttachMusic(nullptr);
}

// ---- A stand-in for the decoders: 1,152 samples for each packet ----

uint32_t g_open = 0u;
bool g_packet = false;
float g_plane[2][1152];
UmModule* g_table = nullptr;
void* g_second = nullptr;
void FakeClose()
{
    if (g_second)
        g_table->Less(g_table->user, g_second);
    g_second = nullptr;
}
int FakeOpen(int codec, const uint8_t*, int, int, int, int)
{
    FakeClose();
    uint32_t bytes = 0u;
    if (++g_open % 2u) // Every other file is a large one
    {
        g_second = g_table->More(g_table->user, &bytes);
        if (!g_second)
            return UM_NO_MEMORY;
        memset(g_second, 1, bytes);
    }
    return codec == UM_MP3 ? UM_OK : UM_BAD;
}
int FakePacket(const uint8_t* p, int n)
{
    g_packet = n == 417 && p[0] == 0xff && p[n] == 0u && p[n + UM_PADDING - 1] == 0u;
    return g_packet ? UM_OK : UM_BAD;
}
int FakePcm(UmPcm* out)
{
    if (!g_packet)
        return 0;
    g_packet = false;
    memset(out, 0, sizeof(*out));
    for (int i = 0; i < 1152; ++i)
        g_plane[0][i] = g_plane[1][i] = 0.4f * sinf(0.0627f * static_cast<float>(i));
    out->plane[0] = g_plane[0], out->plane[1] = g_plane[1];
    out->format = UM_FLOAT, out->planar = 1, out->frames = 1152, out->channels = 2, out->rate = 44100;
    return 1;
}
uint32_t FakeUsed(uint32_t* most)
{
    if (most)
        *most = 0u;
    return 0u;
}

} // namespace

extern "C" int UmConnect(UmModule* t)
{
    g_table = t;
    t->Open = FakeOpen, t->Packet = FakePacket, t->Pcm = FakePcm, t->Close = FakeClose, t->Used = FakeUsed;
    return UM_OK;
}

int main(int argc, char** argv)
{
    const uint32_t rounds = argc > 1 ? static_cast<uint32_t>(atoi(argv[1])) : 6000u;
    Order();
    Folder();
    Packets();
    Refused();
    Damaged(rounds);
    Sound();
    Player();
    printf("user_music_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
