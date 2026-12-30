#include "user_music_files.h"

#include "user_music_module/user_music_module.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include <algorithm>

#ifdef __vita__
#include <psp2/io/dirent.h>
#include <psp2/io/stat.h>
#include "fuelgx/card_priority.h"
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

namespace fuelgx
{
namespace usermusic
{

// ---- The folder ----------------------------------------------------------------------------------------------------------

bool IsMusicName(const char* name)
{
    static const char* const endings[] = {".mp3", ".aac", ".m4a", ".ogg", ".oga", ".opus", ".flac", ".wav"};
    const char* dot = strrchr(name, '.');
    if (!dot || name[0] == '.')
        return false;
    for (const char* e : endings)
        if (strcasecmp(dot, e) == 0)
            return true;
    return false;
}

namespace
{

bool Join(char* out, size_t bytes, const char* folder, const char* name)
{
    const size_t n = strlen(folder);
    const char* between = n > 0u && (folder[n - 1u] == '/' || folder[n - 1u] == ':') ? "" : "/";
    const int r = snprintf(out, bytes, "%s%s%s", folder, between, name);
    if (r > 0 && static_cast<size_t>(r) < bytes)
        return true;
    out[0] = '\0';
    return false;
}

struct Scan
{
    uint32_t most, count, others;
    int32_t wanted;
    char* path;
    size_t pathBytes;
    const volatile uint32_t* quit;
    uint32_t looked;
};

constexpr uint32_t kMostEntries = 20000u; // A folder with more is not a music folder; the search has to end

// True: it is over, the wanted one is found or nothing more is to be counted
bool ScanOne(Scan* s, const char* folder, bool deeper)
{
    char inner[512];
#ifdef __vita__
    const SceUID dir = [&] { const card_priority::Hold hold; return sceIoDopen(folder); }();
    if (dir < 0)
        return false;
    SceIoDirent entry;
#else
    DIR* dir = opendir(folder);
    if (!dir)
        return false;
#endif
    bool over = false;
    while (!over)
    {
        if ((s->quit && __atomic_load_n(s->quit, __ATOMIC_ACQUIRE)) || s->looked >= kMostEntries || s->count >= s->most)
        {
            over = true;
            break;
        }
#ifdef __vita__
        memset(&entry, 0, sizeof(entry));
        const int r = [&] { const card_priority::Hold hold; return sceIoDread(dir, &entry); }();
        if (r <= 0)
            break;
        const char* name = entry.d_name;
        const bool isFolder = SCE_S_ISDIR(entry.d_stat.st_mode);
        const bool isFile = SCE_S_ISREG(entry.d_stat.st_mode);
#else
        const dirent* entry = readdir(dir);
        if (!entry)
            break;
        const char* name = entry->d_name;
        struct stat st;
        if (!Join(inner, sizeof(inner), folder, name) || stat(inner, &st) != 0)
            continue;
        const bool isFolder = S_ISDIR(st.st_mode), isFile = S_ISREG(st.st_mode);
#endif
        ++s->looked;
        if (name[0] == '.')
            continue;
        if (isFolder && deeper)
            over = Join(inner, sizeof(inner), folder, name) && ScanOne(s, inner, false);
        else if (isFile && !IsMusicName(name))
            ++s->others;
        else if (isFile)
        {
            if (s->wanted >= 0 && s->count == static_cast<uint32_t>(s->wanted))
                over = Join(s->path, s->pathBytes, folder, name); // A path that is too long: the number goes to the next one
            if (!over)
                ++s->count;
        }
    }
#ifdef __vita__
    sceIoDclose(dir);
#else
    closedir(dir);
#endif
    return over;
}

bool IsFolder(const char* path)
{
#ifdef __vita__
    SceIoStat st;
    memset(&st, 0, sizeof(st));
    return sceIoGetstat(path, &st) >= 0 && SCE_S_ISDIR(st.st_mode);
#else
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

} // namespace

uint32_t ScanFolder(const char* folder, uint32_t most, int32_t wanted, char* path, size_t pathBytes, uint32_t* others,
                    const volatile uint32_t* quit)
{
    Scan s = {most, 0u, 0u, wanted, path, pathBytes, quit, 0u};
    if (path && pathBytes > 0u)
        path[0] = '\0';
    ScanOne(&s, folder, true);
    if (others)
        *others = s.others;
    return s.count;
}

bool MakeFolders(const char* folder)
{
    if (!folder || !folder[0])
        return false;
    if (IsFolder(folder))
        return true;
    char part[256];
    const size_t n = strlen(folder);
    if (n >= sizeof(part))
        return false;
    memcpy(part, folder, n + 1u);
    for (size_t i = 1u; i <= n; ++i)
    {
        if (part[i] != '/' && part[i] != '\0')
            continue;
        const char kept = part[i];
        part[i] = '\0';
        if (part[i - 1u] != ':' && part[i - 1u] != '/')
#ifdef __vita__
            sceIoMkdir(part, 0777);
#else
            mkdir(part, 0777);
#endif
        part[i] = kept;
    }
    return IsFolder(folder);
}

namespace
{
void CopyCut(const char* text, size_t n, char* out, size_t outBytes)
{
    if (n > outBytes - 1u)
    {
        n = outBytes - 1u;
        while (n > 0u && (static_cast<uint8_t>(text[n]) & 0xc0u) == 0x80u) // In the middle of a character
            --n;
    }
    memcpy(out, text, n);
    out[n] = '\0';
}
} // namespace

void CopyCut(const char* text, char* out, size_t outBytes)
{
    if (out && outBytes > 0u)
        CopyCut(text, strlen(text), out, outBytes);
}

void TitleOf(const char* path, char* out, size_t outBytes)
{
    if (!out || outBytes == 0u)
        return;
    const char* name = path;
    for (const char* p = path; *p; ++p)
        if (*p == '/' || *p == ':')
            name = p + 1;
    const char* dot = strrchr(name, '.');
    CopyCut(name, dot && dot > name ? static_cast<size_t>(dot - name) : strlen(name), out, outBytes);
}

uint32_t InOrder(uint32_t seed, uint32_t turn, uint32_t count)
{
    if (count <= 1u)
        return 0u;
    if (count == 2u)
        return (turn ^ seed) & 1u;
    // A Feistel network makes an order of the numbers below a power of four; those from `count` on are followed further
    uint32_t half = 1u;
    while ((1u << (2u * half)) < count)
        ++half;
    const uint32_t mask = (1u << half) - 1u;
    const auto at = [&](uint32_t round, uint32_t i) {
        do
        {
            uint32_t l = i >> half, r = i & mask;
            for (uint32_t k = 0u; k < 6u; ++k)
            {
                uint32_t h = r * 0x9e3779b1u ^ (seed + round * 0x85ebca6bu + k * 0xc2b2ae35u);
                h = (h ^ (h >> 15)) * 0x2c1b3c6du;
                h = (h ^ (h >> 12)) * 0x297a2d39u;
                const uint32_t t = l ^ ((h ^ (h >> 15)) & mask);
                l = r, r = t;
            }
            i = (l << half) | r;
        } while (i >= count);
        return i;
    };
    const uint32_t round = turn / count, i = turn % count;
    // The first of a round must not be the last of the one before: then it changes places with the second. The last one
    // never moves, so one look back is enough.
    if (i < 2u && round > 0u && at(round, 0u) == at(round - 1u, count - 1u))
        return at(round, 1u - i);
    return at(round, i);
}

// ---- Reading -------------------------------------------------------------------------------------------------------------

namespace
{

uint32_t Be16(const uint8_t* p) { return (uint32_t(p[0]) << 8) | p[1]; }
uint32_t Be24(const uint8_t* p) { return (uint32_t(p[0]) << 16) | (uint32_t(p[1]) << 8) | p[2]; }
uint32_t Be32(const uint8_t* p) { return (uint32_t(p[0]) << 24) | Be24(p + 1); }
uint64_t Be64(const uint8_t* p) { return (uint64_t(Be32(p)) << 32) | Be32(p + 4); }
uint32_t Le16(const uint8_t* p) { return p[0] | (uint32_t(p[1]) << 8); }
uint32_t Le32(const uint8_t* p) { return Le16(p) | (Le16(p + 2) << 16); }

constexpr uint64_t kMostWaste = 4u * 1024u * 1024u; // Of a file, before it is given up
constexpr uint64_t kSearch = 1024u * 1024u;         // How far the first frame is looked for

bool RateFits(uint32_t rate) { return rate >= 7000u && rate <= 200000u; }

} // namespace

const uint8_t* Demuxer::Need(uint64_t at, uint32_t count)
{
    if (failed_ || count > kKeep || at > size_ || count > size_ - at)
        return nullptr;
    while (!(at >= from_ && at + count <= to_))
    {
        uint64_t next;
        if (at >= from_ && at < to_) // The end of the last piece stays in front of the next one
        {
            const uint32_t tail = static_cast<uint32_t>(to_ - at);
            memmove(window_ + kKeep - tail, window_ + offset_ + (at - from_), tail);
            offset_ = kKeep - tail;
            from_ = at;
            next = to_;
        }
        else
        {
            next = at & ~uint64_t(4095u);
            from_ = to_ = next;
            offset_ = kKeep;
        }
        const uint32_t piece = kPiece - static_cast<uint32_t>(next % kPiece);
        const int got = source_->Read(next, window_ + kKeep, piece);
        if (got <= 0)
        {
            failed_ = true;
            from_ = to_ = 0u;
            return nullptr;
        }
        to_ = next + static_cast<uint32_t>(got);
    }
    return window_ + offset_ + (at - from_);
}

uint32_t Demuxer::Copy(uint64_t at, uint8_t* out, uint32_t count)
{
    uint32_t done = 0u;
    while (done < count)
    {
        if (!Need(at + done, 1u))
            return done;
        const uint32_t n = static_cast<uint32_t>(std::min<uint64_t>(count - done, to_ - (at + done)));
        memcpy(out + done, window_ + offset_ + (at + done - from_), n);
        done += n;
    }
    return done;
}

bool Demuxer::Wasted(uint64_t bytes)
{
    wasted_ += bytes;
    return wasted_ > kMostWaste;
}

// Steps over ID3 tags with their pictures, however large they say they are
uint64_t Demuxer::PastTags(uint64_t at)
{
    for (uint32_t i = 0u; i < 16u; ++i)
    {
        const uint8_t* p = Need(at, 10u);
        if (!p || memcmp(p, "ID3", 3) != 0 || ((p[6] | p[7] | p[8] | p[9]) & 0x80u))
            return at;
        const uint32_t bytes = (uint32_t(p[6]) << 21) | (uint32_t(p[7]) << 14) | (uint32_t(p[8]) << 7) | p[9];
        at += 10u + uint64_t(bytes) + ((p[5] & 0x10u) ? 10u : 0u);
    }
    return at;
}

const char* Demuxer::Open(ByteSource* source, TrackFormat* format, uint8_t* extra, uint32_t extraRoom)
{
    // The kind is told by the bytes: endings lie
    source_ = source;
    size_ = source->Size();
    from_ = to_ = 0u;
    failed_ = false;
    wasted_ = 0u;
    kind_ = Kind::None;
    format_ = TrackFormat();
    largest_ = 0u;
    end_ = size_;
    if (size_ == 0u)
        return "empty";
    at_ = PastTags(0u);
    const uint8_t* p = Need(at_, 12u);
    if (!p)
        return failed_ ? "the card cannot read it" : "nothing in it";
    const char* wrong;
    if (memcmp(p, "fLaC", 4) == 0)
        wrong = OpenFlac(extra, extraRoom);
    else if (memcmp(p, "OggS", 4) == 0)
        wrong = OpenOgg(extra, extraRoom);
    else if ((memcmp(p, "RIFF", 4) == 0 || memcmp(p, "RF64", 4) == 0) && memcmp(p + 8, "WAVE", 4) == 0)
        wrong = OpenWav();
    else if (memcmp(p + 4, "ftyp", 4) == 0)
        wrong = OpenMp4(extra, extraRoom);
    else if (memcmp(p, "0&\xb2\x75", 4) == 0)
        wrong = "WMA, which cannot be played";
    else if (memcmp(p, "ADIF", 4) == 0)
        wrong = "AAC of the kind ADIF, which cannot be played";
    else
    {
        const uint64_t begin = at_;
        const bool adtsFirst = p[0] == 0xffu && (p[1] & 0xf6u) == 0xf0u;
        wrong = OpenFrames(adtsFirst);
        if (wrong && !failed_)
        {
            at_ = begin;
            wrong = OpenFrames(!adtsFirst);
        }
    }
    if (failed_)
        wrong = "the card cannot read it, or it ends too early";
    if (!wrong && format_.codec != UM_OPUS && !RateFits(format_.rate))
        wrong = "a sample rate that cannot be played";
    if (!wrong && format_.channels > UM_MAX_CHANNELS)
        wrong = "more than 8 channels";
    if (wrong)
        kind_ = Kind::None;
    wasted_ = 0u;
    *format = format_;
    return wrong;
}

uint32_t Demuxer::Room()
{
    if (failed_)
        return 0u;
    switch (kind_)
    {
        case Kind::None: return 0u;
        case Kind::Mp4: return Mp4NextSample() ? sampleBytes_ : 0u;
        default: return largest_;
    }
}

uint32_t Demuxer::Next(uint8_t* out)
{
    switch (kind_)
    {
        case Kind::None: return 0u;
        case Kind::Flac: return NextFlac(out);
        case Kind::Mp3:
        case Kind::Adts:
        {
            uint32_t bytes = FrameAt(at_, nullptr, nullptr);
            if (bytes == 0u)
            {
                if (!FindFrame(kMostWaste))
                    return 0u;
                bytes = FrameAt(at_, nullptr, nullptr);
            }
            if (bytes == 0u || Copy(at_, out, bytes) != bytes)
                return 0u;
            at_ += bytes;
            return bytes;
        }
        case Kind::Wav:
        {
            const uint32_t frame = format_.channels * format_.bits / 8u;
            const uint32_t n = static_cast<uint32_t>(std::min<uint64_t>(largest_, end_ - at_)) / frame * frame;
            const uint32_t got = n ? Copy(at_, out, n) / frame * frame : 0u;
            at_ += got;
            return got;
        }
        case Kind::Ogg:
        {
            for (;;)
            {
                const int64_t n = OggPacket(out, largest_);
                if (n < 0 || (n > largest_ && Wasted(static_cast<uint64_t>(n))) || (n == 0 && Wasted(1u)))
                    return 0u;
                if (n > 0 && n <= largest_)
                    return static_cast<uint32_t>(n);
            }
        }
        case Kind::Mp4:
        {
            if (!Mp4NextSample())
                return 0u;
            const uint32_t n = sampleBytes_;
            if (Copy(at_, out, n) != n)
                return 0u;
            at_ += n;
            sampleBytes_ = 0u;
            ++sample_;
            --left_;
            return n;
        }
    }
    return 0u;
}

// ---- MP3 and ADTS: one frame after the other, each with a header --------------------------------------------------------------

uint32_t Demuxer::FrameAt(uint64_t at, uint32_t* rate, uint32_t* channels)
{
    const uint8_t* p = Need(at, kind_ == Kind::Adts ? 7u : 4u);
    if (!p || p[0] != 0xffu)
        return 0u;
    uint32_t bytes = 0u, hz = 0u, ch = 0u;
    if (kind_ == Kind::Adts)
    {
        static const uint32_t rates[16] = {96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350};
        if ((p[1] & 0xf6u) != 0xf0u)
            return 0u;
        hz = rates[(p[2] >> 2) & 15u];
        ch = ((p[2] & 1u) << 2) | (p[3] >> 6);
        bytes = ((p[3] & 3u) << 11) | (uint32_t(p[4]) << 3) | (p[5] >> 5);
        if (hz == 0u || bytes < 9u)
            return 0u;
        ch = ch == 7u ? 8u : ch; // 0: said inside of the frame
    }
    else
    {
        static const uint16_t rates[4] = {44100, 48000, 32000, 0};
        static const uint16_t kbits[2][16] = {{0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0},
                                              {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0}};
        const uint32_t version = (p[1] >> 3) & 3u; // 3: MPEG 1, 2: 2, 0: 2.5
        if ((p[1] & 0xe6u) != 0xe2u || version == 1u || (p[3] & 3u) == 2u)
            return 0u;
        hz = rates[(p[2] >> 2) & 3u] >> (version == 3u ? 0u : version == 2u ? 1u : 2u);
        const uint32_t k = kbits[version == 3u ? 0 : 1][p[2] >> 4];
        if (hz == 0u || k == 0u)
            return 0u;
        bytes = (version == 3u ? 144000u : 72000u) * k / hz + ((p[2] >> 1) & 1u);
        ch = (p[3] >> 6) == 3u ? 1u : 2u;
    }
    if ((frameRate_ != 0u && hz != frameRate_) || bytes > size_ - at)
        return 0u;
    if (rate)
        *rate = hz;
    if (channels)
        *channels = ch;
    return bytes;
}

// From at_ on to the next frame that another one follows, or the end of the file
bool Demuxer::FindFrame(uint64_t limit)
{
    const uint64_t begin = at_;
    uint64_t tagged = ~uint64_t(0);
    for (uint64_t at = at_; at - begin < limit; ++at)
    {
        const uint8_t* p = Need(at, 4u);
        if (!p)
            return false;
        if (p[0] == 'I' && p[1] == 'D' && p[2] == '3' && at != tagged)
        {
            const uint64_t past = PastTags(at);
            if (past != at && past < size_)
            {
                at_ = past;
                return !Wasted(at - begin + 1024u) && (FrameAt(at_, nullptr, nullptr) != 0u || FindFrame(limit / 2u));
            }
            tagged = at;
            continue;
        }
        if (p[0] != 0xffu)
            continue;
        uint32_t rate = 0u;
        const uint32_t bytes = FrameAt(at, &rate, nullptr);
        if (bytes == 0u)
            continue;
        const uint32_t was = frameRate_;
        frameRate_ = rate;
        const bool good = at + bytes == size_ || size_ - at - bytes < 128u + 4u ||
                          (FrameAt(at + bytes, nullptr, nullptr) != 0u);
        frameRate_ = was;
        if (!good)
            continue;
        at_ = at;
        return !Wasted(at - begin);
    }
    return false;
}

const char* Demuxer::OpenFrames(bool adts)
{
    kind_ = adts ? Kind::Adts : Kind::Mp3;
    frameRate_ = 0u;
    wasted_ = 0u;
    // Three in a row before it is believed: two bytes of a picture look like a frame soon
    const uint64_t begin = at_;
    uint32_t bytes = 0u;
    for (;;)
    {
        const uint64_t limit = kSearch - std::min(kSearch, at_ - begin);
        frameRate_ = 0u;
        if (!FindFrame(limit))
            return "no music in it that can be played";
        bytes = FrameAt(at_, &frameRate_, &format_.channels);
        const uint32_t second = FrameAt(at_ + bytes, nullptr, nullptr);
        const uint64_t third = at_ + bytes + second;
        if (second != 0u && (FrameAt(third, nullptr, nullptr) != 0u || size_ - third < 128u + 4u))
            break;
        if (at_ + 1u >= size_)
            return "no music in it that can be played";
        ++at_;
    }
    format_.codec = adts ? UM_AAC : UM_MP3;
    format_.rate = frameRate_;
    largest_ = adts ? 8192u : 1500u; // More does not fit into a header: 13 bits, and 1,441 bytes
    if (!adts)
    {
        // The first frame may hold numbers about the file instead of music
        const uint8_t* p = Need(at_, std::min(bytes, 60u));
        if (p && bytes >= 60u)
        {
            const bool first = ((p[1] >> 3) & 3u) == 3u, mono = (p[3] >> 6) == 3u;
            const uint8_t* q = p + 4 + (first ? (mono ? 17 : 32) : (mono ? 9 : 17));
            if (memcmp(q, "Xing", 4) == 0 || memcmp(q, "Info", 4) == 0 || memcmp(p + 36, "VBRI", 4) == 0)
                at_ += bytes;
        }
    }
    return nullptr;
}

// ---- WAV -----------------------------------------------------------------------------------------------------------------

const char* Demuxer::OpenWav()
{
    uint64_t at = at_ + 12u;
    uint32_t tag = 0u;
    for (uint32_t i = 0u; i < 1000u; ++i)
    {
        const uint8_t* p = Need(at, 8u);
        if (!p)
            return "a WAV without samples";
        const uint32_t bytes = Le32(p + 4);
        if (memcmp(p, "fmt ", 4) == 0)
        {
            const uint8_t* f = Need(at + 8u, bytes >= 40u ? 40u : 16u);
            if (!f || bytes < 16u)
                return "a damaged WAV";
            tag = Le16(f);
            if (tag == 0xfffeu && bytes >= 40u)
                tag = Le16(f + 24);
            format_.channels = Le16(f + 2);
            format_.rate = Le32(f + 4);
            format_.bits = Le16(f + 14);
        }
        else if (memcmp(p, "data", 4) == 0)
        {
            const uint32_t b = format_.bits;
            format_.pcm = tag == 1u ? (b == 8u ? int(kPcmU8) : b == 16u ? int(UM_S16) : b == 24u ? int(kPcmS24) : b == 32u ? int(UM_S32) : 0)
                        : tag == 3u ? (b == 32u ? int(UM_FLOAT) : b == 64u ? int(kPcmF64) : 0) : 0;
            if (format_.pcm == 0)
                return "a WAV with compressed samples, which cannot be played";
            if (format_.channels == 0u || format_.channels > UM_MAX_CHANNELS)
                return "a WAV with a strange number of channels";
            at_ = at + 8u;
            end_ = size_;
            if (bytes != 0u && bytes != 0xffffffffu) // Not said: a recorder that was cut off
                end_ = std::min<uint64_t>(size_, at_ + bytes);
            largest_ = 1024u * format_.channels * b / 8u;
            kind_ = Kind::Wav;
            return end_ > at_ ? nullptr : "a WAV without samples";
        }
        at += 8u + uint64_t(bytes) + (bytes & 1u);
    }
    return "a damaged WAV";
}

// ---- FLAC: frames without their length ------------------------------------------------------------------------------------

const char* Demuxer::OpenFlac(uint8_t* extra, uint32_t room)
{
    for (uint32_t i = 0u; i < 256u; ++i)
    {
        uint32_t a = i << 8, b = i;
        for (int k = 0; k < 8; ++k)
        {
            a = (a << 1) ^ ((a & 0x8000u) ? 0x8005u : 0u);
            b = (b << 1) ^ ((b & 0x80u) ? 0x07u : 0u);
        }
        crc16_[i] = static_cast<uint16_t>(a);
        crc8_[i] = static_cast<uint8_t>(b);
    }
    uint64_t at = at_ + 4u;
    for (uint32_t i = 0u; i < 1024u; ++i)
    {
        const uint8_t* p = Need(at, 4u);
        if (!p)
            break;
        const bool last = (p[0] & 0x80u) != 0u;
        const uint32_t type = p[0] & 0x7fu, bytes = Be24(p + 1);
        if (type == 0u && (p = Need(at + 4u, 34u)) != nullptr && bytes >= 34u && room >= 34u)
        {
            const uint32_t most = Be16(p + 2), packet = Be24(p + 7);
            format_.codec = UM_FLAC;
            format_.rate = Be24(p + 10) >> 4;
            format_.channels = ((p[12] >> 1) & 7u) + 1u;
            format_.bits = (((p[12] & 1u) << 4) | (p[13] >> 4)) + 1u;
            format_.extraBytes = 34u;
            memcpy(extra, p, 34u);
            const uint64_t plain = uint64_t(most) * format_.channels * ((format_.bits + 7u) / 8u) + most / 8u + 256u;
            largest_ = static_cast<uint32_t>(std::min<uint64_t>(packet ? packet : plain, kMaxPacket + 1u));
            if (most < 16u || largest_ > kMaxPacket)
                return "FLAC with frames that are too large";
            largest_ = std::max(largest_, 64u);
        }
        at += 4u + uint64_t(bytes);
        if (last)
        {
            if (format_.codec != UM_FLAC)
                break;
            at_ = at;
            flacStrategy_ = 0xffu;
            kind_ = Kind::Flac;
            return Need(at_, 16u) ? nullptr : "FLAC without music";
        }
    }
    return "a damaged FLAC";
}

// Bytes of the header there, 0 = none
uint32_t Demuxer::FlacHeader(const uint8_t* p, uint32_t count) const
{
    if (count < 6u || p[0] != 0xffu || (p[1] & 0xfeu) != 0xf8u || (flacStrategy_ != 0xffu && p[1] != flacStrategy_))
        return 0u;
    const uint32_t block = p[2] >> 4, rate = p[2] & 15u, bits = (p[3] >> 1) & 7u;
    if (block == 0u || rate == 15u || (p[3] >> 4) > 10u || bits == 3u || (p[3] & 1u))
        return 0u;
    uint32_t n = 5u; // The number of the frame, as in UTF-8
    if (p[4] >= 0x80u)
    {
        if (p[4] < 0xc0u || p[4] == 0xffu)
            return 0u;
        for (uint32_t bit = 0x40u; p[4] & bit; bit >>= 1)
            ++n;
    }
    n += block == 6u ? 1u : block == 7u ? 2u : 0u;
    n += rate == 12u ? 1u : rate == 13u || rate == 14u ? 2u : 0u;
    if (n + 1u > count)
        return 0u;
    uint8_t crc = 0u;
    for (uint32_t i = 0u; i < n; ++i)
        crc = crc8_[crc ^ p[i]];
    return crc == p[n] ? n + 1u : 0u;
}

uint32_t Demuxer::NextFlac(uint8_t* out)
{
    constexpr uint32_t kHeader = 16u;
    for (;;)
    {
        // The beginning of a frame; right here unless the file is damaged
        for (;; ++at_)
        {
            const uint32_t n = static_cast<uint32_t>(std::min<uint64_t>(kHeader, size_ - at_));
            const uint8_t* p = n >= 6u ? Need(at_, n) : nullptr;
            if (!p || (p[0] == 'T' && p[1] == 'A' && p[2] == 'G' && size_ - at_ == 128u))
                return 0u;
            if (FlacHeader(p, n))
            {
                flacStrategy_ = p[1];
                break;
            }
            if (Wasted(1u))
                return 0u;
        }
        // To its end: there the checksum over all of it is 0, and the next one begins
        uint32_t count = 0u;
        uint16_t crc = 0u;
        while (count < largest_)
        {
            const uint64_t at = at_ + count;
            if (at >= size_ || !Need(at, 1u))
                break;
            const uint8_t* p = window_ + offset_ + (at - from_);
            const uint32_t n = static_cast<uint32_t>(std::min<uint64_t>(largest_ - count, to_ - at));
            uint32_t i = 0u;
            for (; i < n; ++i)
            {
                if (crc == 0u && count + i >= 9u)
                    break;
                const uint8_t b = p[i];
                out[count + i] = b;
                crc = static_cast<uint16_t>((crc << 8) ^ crc16_[(crc >> 8) ^ b]);
            }
            count += i;
            if (crc != 0u || count < 9u)
                continue;
            const uint64_t next = at_ + count;
            const uint32_t there = static_cast<uint32_t>(std::min<uint64_t>(kHeader, size_ - next));
            const uint8_t* q = there >= 6u ? Need(next, there) : nullptr;
            if (failed_)
                return 0u;
            if (!q || FlacHeader(q, there) || there < kHeader || memcmp(q, "TAG", 3) == 0 || memcmp(q, "ID3", 3) == 0 ||
                memcmp(q, "APETAG", 6) == 0)
            {
                at_ = next;
                return count;
            }
            if (count >= largest_) // By chance, one of 65,536
                break;
            const uint8_t* more = Need(next, 1u);
            if (!more)
                return 0u;
            out[count++] = *more;
            crc = crc16_[*more];
        }
        if (failed_)
            return 0u;
        if (count < largest_ || crc == 0u)
        {
            if (crc == 0u && count >= 9u) // As long as the largest one there is
            {
                at_ += count;
                return count;
            }
            return 0u; // Cut off
        }
        ++at_; // Damaged: on with the next header behind this one
        if (Wasted(largest_ / 4u))
            return 0u;
    }
}

// ---- Ogg -----------------------------------------------------------------------------------------------------------------

// The next page of our stream; at_ is its first byte of data then
bool Demuxer::OggPage()
{
    uint64_t at = at_;
    for (;;)
    {
        const uint8_t* p = Need(at, 27u);
        if (!p)
            return false;
        if (memcmp(p, "OggS", 4) != 0 || p[4] != 0u)
        {
            ++at;
            if (Wasted(1u))
                return false;
            continue;
        }
        const uint32_t serial = Le32(p + 14), n = p[26], flags = p[5];
        p = Need(at + 27u, n);
        if (!p && n > 0u)
            return false;
        uint32_t bytes = 0u;
        for (uint32_t i = 0u; i < n; ++i)
            bytes += p[i];
        if (chosen_ && serial != serial_)
        {
            at += 27u + n + bytes;
            if (Wasted(27u))
                return false;
            continue;
        }
        if (bytes == 0u && Wasted(27u + n))
            return false;
        if (n > 0u)
            memcpy(lacing_, p, n);
        segments_ = n;
        segment_ = 0u;
        pageContinues_ = (flags & 1u) != 0u;
        pageBegins_ = (flags & 2u) != 0u;
        serial_ = serial;
        at_ = at + 27u + n;
        return true;
    }
}

int64_t Demuxer::OggPacket(uint8_t* out, uint32_t room)
{
    uint64_t count = 0u;
    bool inside = false;
    for (;;)
    {
        if (segment_ >= segments_)
        {
            if (!OggPage())
                return -1;
            if (pageBegins_ && chosen_) // Another song behind this one, with a header of its own
                return -1;
            if (pageContinues_ && !inside) // The rest of one whose beginning is missing
            {
                while (segment_ < segments_)
                {
                    const uint32_t n = lacing_[segment_++];
                    at_ += n;
                    if (n < 255u)
                        break;
                }
            }
            else if (!pageContinues_ && inside)
                count = 0u, inside = false;
            continue;
        }
        uint32_t bytes = 0u;
        bool whole = false;
        while (segment_ < segments_ && !whole)
        {
            const uint32_t n = lacing_[segment_++];
            bytes += n;
            whole = n < 255u;
        }
        if (count + bytes <= room && bytes > 0u && Copy(at_, out + count, bytes) != bytes)
            return -1;
        at_ += bytes;
        count += bytes;
        inside = !whole;
        if (whole)
            return static_cast<int64_t>(count);
    }
}

const char* Demuxer::OpenOgg(uint8_t* extra, uint32_t room)
{
    chosen_ = false;
    segments_ = segment_ = 0u;
    const char* other = "Ogg without music that can be played";
    for (uint32_t i = 0u; i < 64u; ++i)
    {
        if (!OggPage() || !pageBegins_)
            return other;
        uint32_t bytes = 0u;
        for (uint32_t k = 0u; k < segments_; ++k)
            bytes += lacing_[k];
        const uint8_t* p = Need(at_, std::min(bytes, 64u));
        if (p && bytes == 30u && memcmp(p, "\x01vorbis", 7) == 0 && room >= 33u)
        {
            format_.codec = UM_VORBIS;
            format_.channels = p[11];
            format_.rate = Le32(p + 12);
            // As in a Matroska file: how long the first two headers are, then all three. The second, with the titles and
            // the pictures, is of no use to the decoder: 0 bytes.
            extra[0] = 2u, extra[1] = 30u, extra[2] = 0u;
            memcpy(extra + 3, p, 30u);
            format_.extraBytes = 33u;
        }
        else if (p && bytes >= 19u && bytes <= room && bytes <= 64u && memcmp(p, "OpusHead", 8) == 0)
        {
            format_.codec = UM_OPUS;
            format_.channels = p[9];
            format_.rate = 48000u;
            format_.skipFrames = Le16(p + 10);
            memcpy(extra, p, bytes);
            format_.extraBytes = bytes;
        }
        else
        {
            if (p && bytes >= 5u && memcmp(p, "\x7f" "FLAC", 5) == 0)
                other = "FLAC inside of an Ogg file, which cannot be played";
            else if (p && bytes >= 8u && memcmp(p, "Speex   ", 8) == 0)
                other = "Speex, which cannot be played";
            at_ += bytes;
            continue;
        }
        at_ += bytes;
        segment_ = segments_;
        chosen_ = true;
        break;
    }
    if (!chosen_)
        return other;
    if (OggPacket(nullptr, 0u) < 0) // Titles and pictures
        return "Ogg without music";
    if (format_.codec == UM_VORBIS)
    {
        const int64_t n = OggPacket(extra + 33, room - 33u);
        if (n < 8 || n > int64_t(room) - 33 || memcmp(extra + 33, "\x05vorbis", 7) != 0)
            return "a damaged Ogg Vorbis file, or one with code books that are too large";
        format_.extraBytes += static_cast<uint32_t>(n);
    }
    largest_ = 65536u;
    kind_ = Kind::Ogg;
    return nullptr;
}

// ---- MP4 (.m4a) ----------------------------------------------------------------------------------------------------------

void Demuxer::Set(Table* table, uint64_t at, uint32_t count, uint32_t width)
{
    table->at = at;
    table->count = count;
    table->width = width;
    table->first = 0u;
    table->there = 0u;
}

bool Demuxer::Get(Table* table, uint64_t index, uint32_t* value, uint32_t* high)
{
    const uint64_t at = index * table->width;
    if (index >= table->count)
        return false;
    if (at < table->first || at + table->width > table->first + table->there)
    {
        // Straight from the card, beside the window, which holds the music
        table->first = at;
        const int got = source_->Read(table->at + at, table->bytes, sizeof(table->bytes) / table->width * table->width);
        table->there = got > 0 ? static_cast<uint32_t>(got) : 0u;
        if (table->there < table->width)
        {
            table->there = 0u;
            failed_ = failed_ || got < 0;
            return false;
        }
    }
    const uint8_t* p = table->bytes + (at - table->first);
    *value = Be32(p + (table->width == 8u && !high ? 4 : 0));
    if (high)
        *high = Be32(p + 4);
    return true;
}

void Demuxer::Mp4Esds(uint64_t from, uint64_t to, uint8_t* extra, uint32_t room)
{
    uint64_t at = from + 4u;
    for (uint32_t i = 0u; i < 32u && at + 2u <= to; ++i)
    {
        const uint32_t n = static_cast<uint32_t>(std::min<uint64_t>(to - at, 32u));
        const uint8_t* p = Need(at, n);
        if (!p)
            return;
        const uint32_t tag = p[0];
        uint32_t bytes = 0u, k = 1u;
        for (; k < n && k < 5u; ++k)
        {
            bytes = (bytes << 7) | (p[k] & 0x7fu);
            if (!(p[k] & 0x80u))
            {
                ++k;
                break;
            }
        }
        at += k;
        p += k;
        const uint32_t there = n - k;
        if (tag == 3u && there >= 3u)
        {
            const uint32_t flags = p[2];
            at += 3u + ((flags & 0x80u) ? 2u : 0u) + ((flags & 0x20u) ? 2u : 0u);
            if (flags & 0x40u)
            {
                const uint8_t* q = Need(at, 1u);
                if (!q)
                    return;
                at += 1u + q[0];
            }
        }
        else if (tag == 4u && there >= 13u)
        {
            const uint32_t kind = p[0];
            if (kind == 0x40u || (kind >= 0x66u && kind <= 0x68u))
                track_.format.codec = UM_AAC;
            else if (kind == 0x69u || kind == 0x6bu)
                track_.format.codec = UM_MP3;
            at += 13u;
        }
        else if (tag == 5u && track_.format.codec == UM_AAC)
        {
            if (bytes >= 2u && bytes <= std::min(room, 1024u) && bytes <= to - at && Copy(at, extra, bytes) == bytes)
                track_.format.extraBytes = bytes;
            return;
        }
        else
            at += bytes;
    }
}

void Demuxer::Mp4Description(uint64_t from, uint64_t to, uint8_t* extra, uint32_t room)
{
    // Only the first one: files with several are rare
    const uint8_t* p = to - from >= 8u + 36u ? Need(from + 8u, 36u) : nullptr;
    if (!p)
        return;
    memcpy(track_.codec, p + 4, 4u);
    const uint64_t end = std::min<uint64_t>(to, from + 8u + Be32(p));
    const uint32_t version = Be16(p + 16);
    track_.format.channels = Be16(p + 24);
    track_.format.bits = Be16(p + 26);
    track_.format.rate = Be32(p + 32) >> 16;
    track_.encrypted = memcmp(track_.codec, "drms", 4) == 0 || memcmp(track_.codec, "enca", 4) == 0;
    const bool aac = memcmp(track_.codec, "mp4a", 4) == 0, alac = memcmp(track_.codec, "alac", 4) == 0;
    if (!aac && !alac)
        return;
    uint64_t at = from + 8u + 36u + (version == 1u ? 16u : version == 2u ? 36u : 0u);
    for (uint32_t i = 0u; i < 64u && at + 8u <= end; ++i)
    {
        const uint8_t* a = Need(at, 8u);
        if (!a)
            return;
        const uint32_t bytes = Be32(a);
        if (memcmp(a + 4, "wave", 4) == 0) // QuickTime: what is meant lies in it
        {
            at += 8u;
            continue;
        }
        if (bytes < 8u || bytes > end - at)
            return;
        if (aac && memcmp(a + 4, "esds", 4) == 0)
        {
            Mp4Esds(at + 8u, at + bytes, extra, room);
            return;
        }
        if (alac && memcmp(a + 4, "alac", 4) == 0 && bytes >= 36u && bytes <= std::min(room, 1024u))
        {
            if (Copy(at, extra, bytes) != bytes)
                return;
            track_.format.codec = UM_ALAC;
            track_.format.extraBytes = bytes;
            track_.format.bits = extra[17];
            track_.format.channels = extra[21];
            track_.format.rate = Be32(extra + 32);
            return;
        }
        at += bytes;
    }
}

bool Demuxer::Mp4Atoms(uint64_t from, uint64_t to, uint32_t depth, uint8_t* extra, uint32_t room)
{
    uint64_t at = from;
    while (at + 8u <= to && !found_)
    {
        if (++atoms_ > 5000u)
            return false;
        const uint8_t* p = Need(at, static_cast<uint32_t>(std::min<uint64_t>(16u, to - at)));
        if (!p)
            return false;
        uint64_t bytes = Be32(p), head = 8u;
        char name[5] = {};
        memcpy(name, p + 4, 4u);
        if (bytes == 1u && to - at >= 16u)
            bytes = Be64(p + 8), head = 16u;
        else if (bytes == 0u)
            bytes = to - at;
        if (bytes < head)
            return false;
        const uint64_t body = at + head, end = bytes > to - at ? to : at + bytes; // Cut off: as far as it goes
        const auto is = [&name](const char* what) { return memcmp(name, what, 4) == 0; };
        const uint64_t inside = end - body;
        if (depth < 8u && (is("moov") || is("mdia") || is("minf") || is("stbl")))
        {
            if (!Mp4Atoms(body, end, depth + 1u, extra, room))
                return false;
        }
        else if (depth < 8u && is("trak"))
        {
            track_ = Track();
            sizes_.count = chunks_.count = runs_.count = 0u;
            if (!Mp4Atoms(body, end, depth + 1u, extra, room))
                return false;
            if (track_.sound && track_.format.codec != 0 && track_.samples > 0u && chunks_.count > 0u && runs_.count > 0u)
                found_ = true; // Its tables stay
            else if (track_.sound && track_.format.codec == 0)
                memcpy(other_, track_.codec, sizeof(other_));
        }
        else if (is("moof"))
            fragments_ = true;
        else if (is("hdlr") && inside >= 12u)
        {
            const uint8_t* q = Need(body + 8u, 4u);
            track_.sound = track_.sound || (q && memcmp(q, "soun", 4) == 0);
        }
        else if (is("stsd") && inside >= 8u)
            Mp4Description(body, end, extra, room);
        else if (is("stsz") && inside >= 12u)
        {
            const uint8_t* q = Need(body + 4u, 8u);
            if (q)
            {
                track_.uniform = Be32(q);
                track_.samples = Be32(q + 4);
                if (track_.uniform == 0u)
                {
                    track_.samples = static_cast<uint32_t>(std::min<uint64_t>(track_.samples, (inside - 12u) / 4u));
                    Set(&sizes_, body + 12u, track_.samples, 4u);
                }
            }
        }
        else if ((is("stco") || is("co64") || is("stsc")) && inside >= 8u)
        {
            const uint8_t* q = Need(body + 4u, 4u);
            const uint32_t width = is("stco") ? 4u : is("co64") ? 8u : 12u;
            if (q)
                Set(width == 12u ? &runs_ : &chunks_, body + 8u,
                    static_cast<uint32_t>(std::min<uint64_t>(Be32(q), (inside - 8u) / width)), width);
        }
        at = end;
    }
    return true;
}

const char* Demuxer::OpenMp4(uint8_t* extra, uint32_t room)
{
    found_ = fragments_ = false;
    atoms_ = 0u;
    memset(other_, 0, sizeof(other_));
    track_ = Track();
    sizes_.count = chunks_.count = runs_.count = 0u;
    Mp4Atoms(at_, size_, 0u, extra, room);
    if (!found_)
    {
        if (memcmp(other_, "drms", 4) == 0 || memcmp(other_, "enca", 4) == 0)
            return "protected against copying";
        if (other_[0])
            return "an M4A with a codec that cannot be played";
        return fragments_ ? "an M4A in fragments, which cannot be played" : "an M4A without music, or a damaged one";
    }
    if (track_.format.codec == UM_AAC && track_.format.extraBytes == 0u)
        return "a damaged M4A";
    format_ = track_.format;
    if (format_.codec == UM_AAC && !RateFits(format_.rate)) // What counts is in the extra bytes
        format_.rate = 44100u;
    sample_ = chunk_ = run_ = left_ = perChunk_ = nextRun_ = sampleBytes_ = 0u;
    kind_ = Kind::Mp4;
    return nullptr;
}

// at_ and sampleBytes_ of the next one that can be read; false = the file is over
bool Demuxer::Mp4NextSample()
{
    while (sampleBytes_ == 0u)
    {
        if (failed_ || sample_ >= track_.samples)
            return false;
        while (left_ == 0u)
        {
            // The next chunk. A run says how many samples each has, from the chunk of its number (from 1) to the next run
            uint32_t first = 0u, value = 0u, low = 0u;
            while (run_ < runs_.count && chunk_ + 1u >= nextRun_)
            {
                if (!Get(&runs_, run_, &first, &perChunk_))
                    return false;
                ++run_;
                nextRun_ = 0xffffffffu;
                if (run_ < runs_.count && !Get(&runs_, run_, &nextRun_))
                    return false;
                if (nextRun_ <= first)
                    return false;
            }
            if (chunk_ >= chunks_.count || Wasted(16u))
                return false;
            if (chunks_.width == 8u)
            {
                if (!Get(&chunks_, chunk_, &value, &low))
                    return false;
                at_ = (uint64_t(value) << 32) | low;
            }
            else
            {
                if (!Get(&chunks_, chunk_, &value))
                    return false;
                at_ = value;
            }
            ++chunk_;
            left_ = perChunk_;
        }
        uint32_t bytes = track_.uniform;
        if (bytes == 0u && !Get(&sizes_, sample_, &bytes))
            return false;
        if (at_ > size_ || bytes > size_ - at_)
            return false; // Cut off
        if (bytes == 0u || bytes > kMaxPacket)
        {
            at_ += bytes;
            ++sample_;
            --left_;
            if (Wasted(uint64_t(bytes) + 16u))
                return false;
            continue;
        }
        if (wasted_ >= 16u)
            wasted_ -= 16u; // A good one makes up for the step to its chunk
        sampleBytes_ = bytes;
    }
    return true;
}

} // namespace usermusic
} // namespace fuelgx
