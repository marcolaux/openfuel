// The files of the player's own music: which there are, in which order they come, and the packets inside of them.
// Everything here distrusts the files: sizes and counts are checked against the file, every search has an end, and nothing is
// asked from the heap. Covers and long indexes are stepped over on the card or read in pieces.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace fuelgx
{
namespace usermusic
{

// ---- The folder ----------------------------------------------------------------------------------------------------------

bool IsMusicName(const char* name); // By its ending; not what begins with a dot (macOS leaves "._song.mp3" beside each one)

// The files of `folder` and of the folders in it. `wanted` < 0: only counted. Otherwise that one's path goes to `path`.
// `others`: files with another ending. `quit` ends it early. At most `most` are counted.
uint32_t ScanFolder(const char* folder, uint32_t most, int32_t wanted, char* path, size_t pathBytes, uint32_t* others,
                    const volatile uint32_t* quit);
bool MakeFolders(const char* folder); // With the ones above it
void TitleOf(const char* path, char* out, size_t outBytes); // Name without folder and ending
void CopyCut(const char* text, char* out, size_t outBytes); // Cut between characters of UTF-8 when it is too long

// Number `turn` (from 0) in an endless order of the numbers below `count`: each round has all of them, in an order of its
// own, and no number comes twice in a row. No memory.
uint32_t InOrder(uint32_t seed, uint32_t turn, uint32_t count);

// ---- One file ------------------------------------------------------------------------------------------------------------

class ByteSource
{
public:
    // Bytes read, less than `count` only at the end of the file; -1: the card failed, or it is time to stop
    virtual int Read(uint64_t offset, void* out, uint32_t count) = 0;
    virtual uint64_t Size() const = 0;

protected:
    ~ByteSource() = default;
};

// Formats of a WAV beside those of user_music_module.h
enum : int
{
    kPcmU8 = 10,
    kPcmS24,
    kPcmF64,
};

struct TrackFormat
{
    int codec = 0; // UM_*, 0 = the packets are samples as in a WAV
    int pcm = 0;   // UM_* or kPcm*, then
    uint32_t rate = 0u, channels = 0u, bits = 0u;
    uint32_t skipFrames = 0u; // Not to be heard, at the beginning
    uint32_t extraBytes = 0u; // For the decoder
};

constexpr uint32_t kMaxPacket = 112u * 1024u; // A frame of FLAC with 16,384 samples of 24 bits in stereo does not get longer
constexpr uint32_t kMaxExtra = 48u * 1024u;   // Vorbis: its code books

class Demuxer
{
public:
    static constexpr uint32_t kPiece = 64u * 1024u; // Read from the card at once
    static constexpr uint32_t kKeep = 8u * 1024u;   // Looked at in one piece
    static constexpr uint32_t kWindowBytes = kKeep + kPiece;

    explicit Demuxer(uint8_t* window) : window_(window) {} // kWindowBytes

    // nullptr: it can be read. Otherwise why not, for the log.
    const char* Open(ByteSource* source, TrackFormat* format, uint8_t* extra, uint32_t extraRoom);
    // How much Next may write at most, up to kMaxPacket; 0 = the file is over
    uint32_t Room();
    // Bytes of the next packet; 0 = the file is over
    uint32_t Next(uint8_t* out);

private:
    enum class Kind : uint8_t { None, Mp3, Adts, Mp4, Ogg, Flac, Wav };

    const uint8_t* Need(uint64_t at, uint32_t count); // Up to kKeep in one piece, nullptr past the end
    uint32_t Copy(uint64_t at, uint8_t* out, uint32_t count);
    bool Wasted(uint64_t bytes); // Counts what was of no use; true: too much, the file is given up
    uint64_t PastTags(uint64_t at);

    const char* OpenFrames(bool adts);
    uint32_t FrameAt(uint64_t at, uint32_t* rate, uint32_t* channels); // Its bytes, 0 = there is none
    bool FindFrame(uint64_t limit);
    const char* OpenFlac(uint8_t* extra, uint32_t room);
    uint32_t FlacHeader(const uint8_t* p, uint32_t count) const;
    uint32_t NextFlac(uint8_t* out);
    const char* OpenWav();
    const char* OpenOgg(uint8_t* extra, uint32_t room);
    bool OggPage();
    int64_t OggPacket(uint8_t* out, uint32_t room); // -1 = over; more than `room`: it was only stepped over
    const char* OpenMp4(uint8_t* extra, uint32_t room);
    bool Mp4Atoms(uint64_t from, uint64_t to, uint32_t depth, uint8_t* extra, uint32_t room);
    void Mp4Description(uint64_t from, uint64_t to, uint8_t* extra, uint32_t room);
    void Mp4Esds(uint64_t from, uint64_t to, uint8_t* extra, uint32_t room);
    bool Mp4NextSample();

    struct Table // Numbers of an MP4's index, a few hundred at a time
    {
        uint64_t at = 0u;
        uint32_t count = 0u, width = 4u;
        uint64_t first = 1u; // Of `bytes`; none yet
        uint32_t there = 0u;
        uint8_t bytes[1536];
    };
    bool Get(Table* table, uint64_t index, uint32_t* value, uint32_t* high = nullptr);
    void Set(Table* table, uint64_t at, uint32_t count, uint32_t width);

    uint8_t* window_;
    ByteSource* source_ = nullptr;
    uint64_t size_ = 0u;
    uint64_t from_ = 0u, to_ = 0u; // What the window holds
    uint32_t offset_ = 0u;         // Where from_ lies in it
    bool failed_ = false;
    uint64_t wasted_ = 0u;

    Kind kind_ = Kind::None;
    TrackFormat format_;
    uint64_t at_ = 0u, end_ = 0u;
    uint32_t largest_ = 0u; // A packet, as far as known
    uint32_t frameRate_ = 0u;

    // FLAC
    uint16_t crc16_[256];
    uint8_t crc8_[256];
    uint8_t flacStrategy_ = 0xffu;

    // Ogg
    uint32_t serial_ = 0u;
    bool chosen_ = false;
    uint8_t lacing_[255];
    uint32_t segments_ = 0u, segment_ = 0u;
    bool pageContinues_ = false, pageBegins_ = false;

    // MP4
    struct Track
    {
        bool sound = false, index64 = false, encrypted = false;
        uint32_t uniform = 0u, samples = 0u;
        char codec[5] = {};
        TrackFormat format;
    };
    Track track_;
    bool found_ = false, fragments_ = false;
    char other_[5] = {}; // A codec it does not know
    uint32_t atoms_ = 0u;
    Table sizes_, chunks_, runs_;
    uint32_t sample_ = 0u, chunk_ = 0u, run_ = 0u, left_ = 0u, perChunk_ = 0u, nextRun_ = 0u;
    uint32_t sampleBytes_ = 0u; // Of the one at at_, 0 = not looked up yet
};

} // namespace usermusic
} // namespace fuelgx
