// src/fuel_audio.cpp
//
// Stage E4b: Portable C++17 & PS Vita sceAudioOut sound subsystem for FUEL.
// Zero retail game bytes, strings, or extracted assets are embedded in this file.

#include "fuelgx/card_priority.h"
#include "fuelgx/load_turn.h"
#include "fuelgx/fuel_audio.h"
#include "fuelgx/dpc_mesh.h"
#include "fuelgx/fit_to_size.h"
#include "fuelgx/io_probe.h"
#include "fuelgx/vita_platform.h"

#include <algorithm>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __vita__
#include "fuelgx/perf_probe.h"
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

namespace fuelgx
{

namespace
{

constexpr size_t kDpcHeaderBytes = 0x800u;
constexpr size_t kDpcRecordHeaderBytes = 0x18u;
constexpr float kPi = 3.14159265358979323846f;

uint16_t ReadLe16(const uint8_t* p)
{
    return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
}

int16_t ReadLeI16(const uint8_t* p)
{
    return static_cast<int16_t>(ReadLe16(p));
}

uint32_t ReadLe32(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

void WriteLe16(uint8_t* p, uint16_t v)
{
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

float ClampF(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

int32_t ClampI32(int32_t v, int32_t lo, int32_t hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

// ---------------------------------------------------------------------------------------------------------
// Portable binary read-only file wrapper (`sceIo*` on PS Vita, `FILE*` on POSIX host)
// ---------------------------------------------------------------------------------------------------------

class PlatformReadFile
{
public:
    PlatformReadFile() = default;
    ~PlatformReadFile() { Close(); }

    PlatformReadFile(const PlatformReadFile&) = delete;
    PlatformReadFile& operator=(const PlatformReadFile&) = delete;

    bool Open(const char* path)
    {
        Close();
        if (!path || !path[0])
            return false;
#ifdef __vita__
        fd_ = sceIoOpen(path, SCE_O_RDONLY, 0);
        return fd_ >= 0;
#else
        fp_ = fopen(path, "rb");
        return fp_ != nullptr;
#endif
    }

    void Close()
    {
#ifdef __vita__
        if (fd_ >= 0)
        {
            sceIoClose(fd_);
            fd_ = -1;
        }
#else
        if (fp_)
        {
            fclose(fp_);
            fp_ = nullptr;
        }
#endif
    }

    bool GetSize(uint64_t* outSize)
    {
        if (!outSize)
            return false;
#ifdef __vita__
        if (fd_ < 0)
            return false;
        const SceOff cur = sceIoLseek(fd_, 0, SCE_SEEK_SET);
        if (cur < 0)
            return false;
        const SceOff end = sceIoLseek(fd_, 0, SCE_SEEK_END);
        if (end < 0)
            return false;
        if (sceIoLseek(fd_, 0, SCE_SEEK_SET) < 0)
            return false;
        *outSize = static_cast<uint64_t>(end);
        return true;
#else
        if (!fp_)
            return false;
        if (fseeko(fp_, 0, SEEK_END) != 0)
            return false;
        const off_t end = ftello(fp_);
        if (end < 0 || fseeko(fp_, 0, SEEK_SET) != 0)
            return false;
        *outSize = static_cast<uint64_t>(end);
        return true;
#endif
    }

    bool Seek(uint64_t offset)
    {
#ifdef __vita__
        if (fd_ < 0)
            return false;
        const SceOff target = static_cast<SceOff>(offset);
        return sceIoLseek(fd_, target, SCE_SEEK_SET) == target;
#else
        if (!fp_)
            return false;
        return fseeko(fp_, static_cast<off_t>(offset), SEEK_SET) == 0;
#endif
    }

    size_t Read(void* dst, size_t byteCount)
    {
        if (!dst || byteCount == 0u)
            return 0u;
#ifdef __vita__
        if (fd_ < 0)
            return 0u;
        uint8_t* p = static_cast<uint8_t*>(dst);
        size_t total = 0u;
        while (total < byteCount)
        {
            const card_priority::Hold hold;
            const SceSSize got = ioprobe::Timed(ioprobe::kMusic, ioprobe::kRead, "sound file", [&] {
                return sceIoRead(fd_, p + total, static_cast<SceSize>(byteCount - total));
            });
            if (got <= 0)
                break;
            total += static_cast<size_t>(got);
        }
        return total;
#else
        if (!fp_)
            return 0u;
        return fread(dst, 1u, byteCount, fp_);
#endif
    }

private:
#ifdef __vita__
    SceUID fd_ = -1;
#else
    FILE* fp_ = nullptr;
#endif
};

// ---------------------------------------------------------------------------------------------------------
// Standard IMA ADPCM Tables (Xbox IMA ADPCM 0x0069)
// ---------------------------------------------------------------------------------------------------------

constexpr int32_t kImaStepTable[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17,
    19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
    130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
    337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
    2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
    5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};

constexpr int8_t kImaIndexTable[16] = {
    -1, -1, -1, -1, 2, 4, 6, 8,
    -1, -1, -1, -1, 2, 4, 6, 8
};

int16_t StepXboxImaNibble(int32_t* ioPredictor, int32_t* ioStepIndex, uint8_t nibble)
{
    const int32_t step = kImaStepTable[*ioStepIndex];
    int32_t diff = step >> 3;
    if ((nibble & 0x01u) != 0u) diff += (step >> 2);
    if ((nibble & 0x02u) != 0u) diff += (step >> 1);
    if ((nibble & 0x04u) != 0u) diff += step;

    int32_t pred = *ioPredictor;
    if ((nibble & 0x08u) != 0u)
        pred -= diff;
    else
        pred += diff;
    pred = ClampI32(pred, -32768, 32767);

    const int32_t nextIdx = ClampI32(*ioStepIndex + static_cast<int32_t>(kImaIndexTable[nibble & 0x0Fu]), 0, 88);
    *ioPredictor = pred;
    *ioStepIndex = nextIdx;
    return static_cast<int16_t>(pred);
}

uint8_t QuantizeXboxImaSample(int32_t targetSample, int32_t* ioPredictor, int32_t* ioStepIndex)
{
    int32_t delta = targetSample - *ioPredictor;
    uint8_t nib = 0u;
    if (delta < 0)
    {
        nib = 0x08u;
        delta = -delta;
    }
    int32_t step = kImaStepTable[*ioStepIndex];
    if (delta >= step)
    {
        nib |= 0x04u;
        delta -= step;
    }
    step >>= 1;
    if (delta >= step)
    {
        nib |= 0x02u;
        delta -= step;
    }
    step >>= 1;
    if (delta >= step)
    {
        nib |= 0x01u;
    }
    (void)StepXboxImaNibble(ioPredictor, ioStepIndex, nib);
    return nib;
}

bool FinalizeWavHeaderInfo(WavHeaderInfo* out, bool hasFmt, bool hasData)
{
    if (!out || !hasFmt || !hasData)
        return false;
    if (out->channels != 1u && out->channels != 2u)
        return false;
    if (out->sampleRate < 4000u || out->sampleRate > 192000u)
        return false;

    if (out->formatTag == kWavFormatPcm)
    {
        if (out->bitsPerSample != 8u && out->bitsPerSample != 16u)
            return false;
        const uint16_t expectedAlign = static_cast<uint16_t>(out->channels * (out->bitsPerSample / 8u));
        if (out->blockAlign != expectedAlign || out->blockAlign == 0u)
            return false;
        out->samplesPerBlock = 1u;
        out->totalFrames = out->dataBytes / out->blockAlign;
    }
    else if (out->formatTag == kWavFormatXboxAdpcm)
    {
        const uint16_t expectedAlign = static_cast<uint16_t>(kXboxAdpcmMonoBlockBytes * out->channels);
        if (out->blockAlign != expectedAlign || out->blockAlign == 0u)
            return false;
        if (out->bitsPerSample != 4u && out->bitsPerSample != 0u)
            return false;
        out->bitsPerSample = 4u;
        if (out->samplesPerBlock == 0u)
            out->samplesPerBlock = static_cast<uint16_t>(kXboxAdpcmSamplesPerBlock);
        if (out->samplesPerBlock != kXboxAdpcmSamplesPerBlock)
            return false;
        out->totalFrames = (out->dataBytes / out->blockAlign) * kXboxAdpcmSamplesPerBlock;
    }
    else
    {
        return false;
    }

    if (out->totalFrames == 0u)
        return false;
    out->valid = true;
    return true;
}

void ParseWavFmtPayload(const uint8_t* fmtData, uint32_t fmtSize, WavHeaderInfo* out)
{
    out->formatTag = ReadLe16(fmtData + 0);
    out->channels = ReadLe16(fmtData + 2);
    out->sampleRate = ReadLe32(fmtData + 4);
    out->avgBytesPerSec = ReadLe32(fmtData + 8);
    out->blockAlign = ReadLe16(fmtData + 12);
    out->bitsPerSample = ReadLe16(fmtData + 14);
    if (fmtSize >= 20u)
        out->samplesPerBlock = ReadLe16(fmtData + 18);
}

bool VersionHeaderIsLegacy07(const char* ver)
{
    const size_t n = strlen(ver);
    for (size_t i = 0; i + 3u <= n; ++i)
    {
        if (ver[i] == '.' && ver[i + 1] == '0' && ver[i + 2] == '7')
        {
            const char next = ver[i + 3];
            if (next == '\0' || next == ' ' || next == '\t' || next == '\r' || next == '\n')
                return true;
        }
    }
    return false;
}

void ComputePanGains(float pan, float* outL, float* outR)
{
    const float p = ClampF(pan, -1.0f, 1.0f);
    *outL = (p <= 0.0f) ? 1.0f : (1.0f - p);
    *outR = (p >= 0.0f) ? 1.0f : (1.0f + p);
}

} // namespace

// ---------------------------------------------------------------------------------------------------------
// 2. RIFF .wav Header Parser, cue/LIST(adtl/labl) Markers & Disk-Streamed WavStream
// ---------------------------------------------------------------------------------------------------------

namespace
{

struct RawCuePoint
{
    uint32_t id = 0u;
    uint32_t sampleFrame = 0u;
};

struct RawCueLabel
{
    uint32_t id = 0u;
    char text[32] = {};
};

void ParseCueChunkPayload(const uint8_t* payload, uint32_t payloadSize, std::vector<RawCuePoint>* outPts)
{
    if (!payload || payloadSize < 4u || !outPts)
        return;
    const uint32_t count = ReadLe32(payload);
    const uint32_t maxPossible = (payloadSize - 4u) / 24u;
    const uint32_t n = std::min(std::min(count, maxPossible), kMaxWavCues);
    outPts->reserve(outPts->size() + n);
    for (uint32_t i = 0u; i < n; ++i)
    {
        const uint8_t* rec = payload + 4u + static_cast<size_t>(i) * 24u;
        RawCuePoint pt;
        pt.id = ReadLe32(rec + 0u);
        pt.sampleFrame = ReadLe32(rec + 20u); // dwSampleOffset
        outPts->push_back(pt);
    }
}

void ParseAdtlListPayload(const uint8_t* payload, uint32_t payloadSize, std::vector<RawCueLabel>* outLabels)
{
    if (!payload || payloadSize < 4u || !outLabels)
        return;
    if (memcmp(payload, "adtl", 4) != 0)
        return;
    size_t pos = 4u;
    while (pos + 8u <= payloadSize && outLabels->size() < kMaxWavCues)
    {
        const uint8_t* sub = payload + pos;
        const uint32_t ssz = ReadLe32(sub + 4u);
        if (pos + 8u + static_cast<size_t>(ssz) > payloadSize)
            break;
        if (memcmp(sub, "labl", 4) == 0 && ssz >= 4u)
        {
            RawCueLabel lbl;
            lbl.id = ReadLe32(sub + 8u);
            const uint32_t textLen = ssz - 4u;
            const uint32_t copyLen = std::min<uint32_t>(textLen, static_cast<uint32_t>(sizeof(lbl.text) - 1u));
            memcpy(lbl.text, sub + 12u, copyLen);
            lbl.text[copyLen] = '\0';
            outLabels->push_back(lbl);
        }
        const size_t pad = static_cast<size_t>(ssz & 1u);
        if (static_cast<size_t>(ssz) + pad > payloadSize - (pos + 8u))
            break;
        pos += 8u + static_cast<size_t>(ssz) + pad;
    }
}

void BuildWavCueTable(const std::vector<RawCuePoint>& pts,
                      const std::vector<RawCueLabel>& labels,
                      uint32_t totalFrames,
                      WavCueTable* outCues)
{
    if (!outCues)
        return;
    *outCues = WavCueTable();
    if (pts.empty())
        return;

    for (const RawCuePoint& pt : pts)
    {
        if (totalFrames > 0u && pt.sampleFrame >= totalFrames)
            continue;
        for (const RawCueLabel& label : labels)
        {
            if (label.id == pt.id && label.text[0])
            {
                outCues->markers.push_back({DpcNameId(label.text), pt.sampleFrame});
                break;
            }
        }
    }
    std::stable_sort(outCues->markers.begin(), outCues->markers.end(),
                     [](const WavCueMarker& a, const WavCueMarker& b) { return a.sampleFrame < b.sampleFrame; });
}

} // namespace

int WavCueTable::Find(uint32_t nameCrc, int from) const
{
    for (size_t i = static_cast<size_t>(from); i < markers.size(); ++i)
        if (markers[i].nameCrc == nameCrc)
            return static_cast<int>(i);
    return -1;
}

bool ParseWavHeader(const uint8_t* data, size_t size, WavHeaderInfo* out, WavCueTable* outCues)
{
    if (!data || !out || size < 44u)
        return false;
    *out = WavHeaderInfo();
    if (outCues)
        *outCues = WavCueTable();
    if (memcmp(data, "RIFF", 4) != 0 || memcmp(data + 8, "WAVE", 4) != 0)
        return false;

    bool hasFmt = false;
    bool hasData = false;
    size_t pos = 12u;
    std::vector<RawCuePoint> rawCues;
    std::vector<RawCueLabel> rawLabels;

    while (pos + 8u <= size)
    {
        const uint8_t* ch = data + pos;
        const uint32_t csz = ReadLe32(ch + 4);
        const size_t rem = size - (pos + 8u);
        const bool isFmt = (memcmp(ch, "fmt ", 4) == 0);
        const bool isData = (memcmp(ch, "data", 4) == 0);

        if (static_cast<size_t>(csz) > rem)
        {
            if (isFmt || isData || !hasFmt || !hasData)
                return false;
            break;
        }

        if (isFmt)
        {
            if (csz < 16u)
                return false;
            ParseWavFmtPayload(ch + 8, csz, out);
            hasFmt = true;
        }
        else if (isData && !hasData)
        {
            out->dataOffset = static_cast<uint32_t>(pos + 8u);
            out->dataBytes = csz;
            hasData = true;
        }
        else if (outCues && memcmp(ch, "cue ", 4) == 0)
        {
            ParseCueChunkPayload(ch + 8, csz, &rawCues);
        }
        else if (outCues && memcmp(ch, "LIST", 4) == 0)
        {
            ParseAdtlListPayload(ch + 8, csz, &rawLabels);
        }

        const size_t pad = static_cast<size_t>(csz & 1u);
        if (static_cast<size_t>(csz) + pad > rem)
            break;
        pos += 8u + static_cast<size_t>(csz) + pad;
    }

    if (!FinalizeWavHeaderInfo(out, hasFmt, hasData))
        return false;
    if (outCues && !rawCues.empty())
        BuildWavCueTable(rawCues, rawLabels, out->totalFrames, outCues);
    return true;
}

bool ParseWavHeaderFromFile(const char* path, WavHeaderInfo* out, WavCueTable* outCues)
{
    if (!path || !out)
        return false;
    *out = WavHeaderInfo();
    if (outCues)
        *outCues = WavCueTable();

    PlatformReadFile f;
    uint64_t fileSize = 0;
    if (!f.Open(path) || !f.GetSize(&fileSize) || fileSize < 44u)
        return false;

    uint8_t riffHdr[12];
    if (f.Read(riffHdr, 12u) != 12u)
        return false;
    if (memcmp(riffHdr, "RIFF", 4) != 0 || memcmp(riffHdr + 8, "WAVE", 4) != 0)
        return false;

    bool hasFmt = false;
    bool hasData = false;
    uint64_t pos = 12u;
    std::vector<RawCuePoint> rawCues;
    std::vector<RawCueLabel> rawLabels;

    while (pos + 8u <= fileSize)
    {
        if (!f.Seek(pos))
            return false;
        uint8_t ch[8];
        if (f.Read(ch, 8u) != 8u)
            return false;
        const uint32_t csz = ReadLe32(ch + 4);
        const uint64_t payloadOff = pos + 8u;
        const bool isFmt = (memcmp(ch, "fmt ", 4) == 0);
        const bool isData = (memcmp(ch, "data", 4) == 0);

        if (payloadOff + static_cast<uint64_t>(csz) > fileSize)
        {
            if (isFmt || isData || !hasFmt || !hasData)
                return false;
            break;
        }

        if (isFmt)
        {
            if (csz < 16u)
                return false;
            uint8_t fmtBuf[32] = {};
            const uint32_t toRead = (csz < 32u) ? csz : 32u;
            if (f.Read(fmtBuf, toRead) != toRead)
                return false;
            ParseWavFmtPayload(fmtBuf, toRead, out);
            hasFmt = true;
        }
        else if (isData && !hasData)
        {
            if (payloadOff > 0xFFFFFFFFull)
                return false;
            out->dataOffset = static_cast<uint32_t>(payloadOff);
            out->dataBytes = csz;
            hasData = true;
        }
        else if (outCues && csz > 0u && csz <= 65536u &&
                 (memcmp(ch, "cue ", 4) == 0 || memcmp(ch, "LIST", 4) == 0))
        {
            std::vector<uint8_t> metaBuf(csz);
            if (f.Read(metaBuf.data(), csz) == csz)
            {
                if (memcmp(ch, "cue ", 4) == 0)
                    ParseCueChunkPayload(metaBuf.data(), csz, &rawCues);
                else
                    ParseAdtlListPayload(metaBuf.data(), csz, &rawLabels);
            }
        }

        pos = payloadOff + static_cast<uint64_t>(csz) + static_cast<uint64_t>(csz & 1u);
    }

    if (!FinalizeWavHeaderInfo(out, hasFmt, hasData))
        return false;
    if (outCues && !rawCues.empty())
        BuildWavCueTable(rawCues, rawLabels, out->totalFrames, outCues);
    return true;
}

WavStream::~WavStream()
{
    Close();
}

void WavStream::Close()
{
#ifdef __vita__
    if (vitaFd_ >= 0)
    {
        sceIoClose(vitaFd_);
        vitaFd_ = -1;
    }
#else
    if (hostFile_)
    {
        fclose(static_cast<FILE*>(hostFile_));
        hostFile_ = nullptr;
    }
#endif
    memData_ = nullptr;
    memSize_ = 0u;
    source_ = nullptr;
    sourceUser_ = nullptr;
    info_ = WavHeaderInfo();
    cues_ = WavCueTable();
    isOpen_ = false;
    finished_ = false;
    alignedDataBytes_ = 0u;
    dataCursorBytes_ = 0u;
    currentSampleFrame_ = 0u;
    rawBuf_.clear();
    FitToSize(rawBuf_);
    rawBufValid_ = 0u;
    rawBufPos_ = 0u;
    stageSamples_.clear();
    FitToSize(stageSamples_);
    stageFrameCount_ = 0u;
    stageFramePos_ = 0u;
    loopCount_ = 0u;
    totalFramesRead_ = 0u;
}

bool WavStream::InitBuffers(uint32_t requestedReadBytes)
{
    if (!info_.valid || info_.blockAlign == 0u)
        return false;
    alignedDataBytes_ = (info_.dataBytes / info_.blockAlign) * info_.blockAlign;
    if (alignedDataBytes_ == 0u)
        return false;

    uint32_t bufBytes = requestedReadBytes;
    if (bufBytes < 1024u) bufBytes = 1024u;
    if (bufBytes > 32768u) bufBytes = 32768u;
    bufBytes = (bufBytes / info_.blockAlign) * info_.blockAlign;
    if (bufBytes < info_.blockAlign)
        bufBytes = info_.blockAlign;

    rawBuf_.assign(bufBytes, 0u);
    rawBufValid_ = 0u;
    rawBufPos_ = 0u;

    const uint32_t stageFrames = (info_.formatTag == kWavFormatXboxAdpcm) ? kXboxAdpcmSamplesPerBlock : 512u;
    stageSamples_.assign(static_cast<size_t>(stageFrames) * info_.channels, 0);
    stageFrameCount_ = 0u;
    stageFramePos_ = 0u;

    dataCursorBytes_ = 0u;
    currentSampleFrame_ = 0u;
    loopCount_ = 0u;
    totalFramesRead_ = 0u;
    finished_ = false;
    return SeekDataOffset(0u);
}

bool WavStream::Open(const char* path, bool loop, uint32_t readBufferBytes)
{
    Close();
    if (!path || !path[0])
        return false;

    WavHeaderInfo parsed;
    WavCueTable parsedCues;
    if (!ParseWavHeaderFromFile(path, &parsed, &parsedCues))
        return false;

#ifdef __vita__
    const SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0)
        return false;
    vitaFd_ = fd;
#else
    FILE* fp = fopen(path, "rb");
    if (!fp)
        return false;
    hostFile_ = fp;
#endif

    info_ = parsed;
    cues_ = static_cast<WavCueTable&&>(parsedCues);
    looping_ = loop;
    isOpen_ = true;
    if (!InitBuffers(readBufferBytes))
    {
        Close();
        return false;
    }
    return true;
}

bool WavStream::OpenMemory(const uint8_t* wavBytes, size_t wavSize, bool loop, uint32_t readBufferBytes)
{
    Close();
    if (!wavBytes || wavSize < 44u)
        return false;

    WavHeaderInfo parsed;
    WavCueTable parsedCues;
    if (!ParseWavHeader(wavBytes, wavSize, &parsed, &parsedCues))
        return false;

    memData_ = wavBytes;
    memSize_ = wavSize;
    info_ = parsed;
    cues_ = static_cast<WavCueTable&&>(parsedCues);
    looping_ = loop;
    isOpen_ = true;
    if (!InitBuffers(readBufferBytes))
    {
        Close();
        return false;
    }
    return true;
}

bool WavStream::SeekDataOffset(uint32_t relByteOffset)
{
    if (!isOpen_ || relByteOffset > alignedDataBytes_)
        return false;
    const uint64_t absOff = static_cast<uint64_t>(info_.dataOffset) + static_cast<uint64_t>(relByteOffset);
    if (source_)
        return true;
    if (memData_)
        return absOff <= memSize_;
#ifdef __vita__
    if (vitaFd_ < 0)
        return false;
    const SceOff target = static_cast<SceOff>(absOff);
    return sceIoLseek(vitaFd_, target, SCE_SEEK_SET) == target;
#else
    if (!hostFile_)
        return false;
    return fseeko(static_cast<FILE*>(hostFile_), static_cast<off_t>(absOff), SEEK_SET) == 0;
#endif
}

uint32_t WavStream::ReadRawDataBytes(uint8_t* dst, uint32_t byteCount)
{
    if (!dst || byteCount == 0u || !isOpen_)
        return 0u;
    if (source_)
        return source_(sourceUser_, dataCursorBytes_, dst, info_.blockAlign, byteCount);
    if (memData_)
    {
        const size_t absOff = static_cast<size_t>(info_.dataOffset) + static_cast<size_t>(dataCursorBytes_);
        if (absOff >= memSize_)
            return 0u;
        size_t avail = memSize_ - absOff;
        if (avail > byteCount)
            avail = byteCount;
        memcpy(dst, memData_ + absOff, avail);
        return static_cast<uint32_t>(avail);
    }
#ifdef __vita__
    if (vitaFd_ < 0)
        return 0u;
    uint32_t done = 0u;
    while (done < byteCount)
    {
        const SceSSize got = ioprobe::Timed(ioprobe::kMusic, ioprobe::kRead, "music stream", [&] {
            return sceIoRead(vitaFd_, dst + done, static_cast<SceSize>(byteCount - done));
        });
        if (got <= 0)
            break;
        done += static_cast<uint32_t>(got);
    }
    return done;
#else
    if (!hostFile_)
        return 0u;
    return static_cast<uint32_t>(fread(dst, 1u, byteCount, static_cast<FILE*>(hostFile_)));
#endif
}

bool WavStream::SeekToSampleFrame(uint32_t frame)
{
    if (!isOpen_ || !info_.valid || info_.blockAlign == 0u || info_.samplesPerBlock == 0u)
        return false;
    const uint32_t alignedTotalFrames = (alignedDataBytes_ / info_.blockAlign) * info_.samplesPerBlock;
    if (alignedTotalFrames == 0u)
        return false;
    uint32_t clampedFrame = (frame >= alignedTotalFrames) ? (alignedTotalFrames - info_.samplesPerBlock) : frame;
    const uint32_t blockIdx = clampedFrame / info_.samplesPerBlock;
    const uint32_t relByteOffset = blockIdx * info_.blockAlign;
    if (relByteOffset >= alignedDataBytes_)
        return false;
    if (!SeekDataOffset(relByteOffset))
        return false;
    rawBufValid_ = 0u;
    rawBufPos_ = 0u;
    stageFrameCount_ = 0u;
    stageFramePos_ = 0u;
    dataCursorBytes_ = relByteOffset;
    currentSampleFrame_ = blockIdx * info_.samplesPerBlock;
    finished_ = false;
    return true;
}

bool WavStream::RefillDecodedStage()
{
    if (!isOpen_ || finished_)
        return false;

    if (rawBufPos_ + info_.blockAlign > rawBufValid_)
    {
        if (dataCursorBytes_ >= alignedDataBytes_)
        {
            if (!looping_)
            {
                finished_ = true;
                return false;
            }
            if (!SeekDataOffset(0u))
            {
                finished_ = true;
                return false;
            }
            dataCursorBytes_ = 0u;
            ++loopCount_;
        }

        const uint32_t remTrack = alignedDataBytes_ - dataCursorBytes_;
        uint32_t wantBytes = static_cast<uint32_t>(rawBuf_.size());
        if (wantBytes > remTrack)
            wantBytes = remTrack;
        wantBytes = (wantBytes / info_.blockAlign) * info_.blockAlign;
        if (wantBytes == 0u)
        {
            finished_ = true;
            return false;
        }

        const uint32_t got = ReadRawDataBytes(rawBuf_.data(), wantBytes);
        const uint32_t alignedGot = (got / info_.blockAlign) * info_.blockAlign;
        if (alignedGot == 0u)
        {
            finished_ = true;
            return false;
        }
        dataCursorBytes_ += alignedGot;
        rawBufValid_ = alignedGot;
        rawBufPos_ = 0u;
    }

    const uint8_t* src = rawBuf_.data() + rawBufPos_;
    const uint32_t availRaw = rawBufValid_ - rawBufPos_;

    if (info_.formatTag == kWavFormatPcm)
    {
        const uint32_t maxStageFrames = static_cast<uint32_t>(stageSamples_.size() / info_.channels);
        uint32_t nFrames = availRaw / info_.blockAlign;
        if (nFrames > maxStageFrames)
            nFrames = maxStageFrames;
        if (nFrames == 0u)
            return false;

        const uint32_t nSamples = nFrames * info_.channels;
        if (info_.bitsPerSample == 16u)
        {
            for (uint32_t i = 0; i < nSamples; ++i)
                stageSamples_[i] = ReadLeI16(src + static_cast<size_t>(i) * 2u);
        }
        else
        {
            for (uint32_t i = 0; i < nSamples; ++i)
                stageSamples_[i] = static_cast<int16_t>((static_cast<int32_t>(src[i]) - 128) * 256);
        }

        rawBufPos_ += nFrames * info_.blockAlign;
        stageFrameCount_ = nFrames;
        stageFramePos_ = 0u;
        return true;
    }

    if (info_.formatTag == kWavFormatXboxAdpcm)
    {
        if (availRaw < info_.blockAlign)
            return false;
        size_t decodedFrames = 0u;
        if (info_.channels == 1u)
            decodedFrames = DecodeXboxImaAdpcmMono(src, info_.blockAlign, stageSamples_.data(), kXboxAdpcmSamplesPerBlock);
        else
            decodedFrames = DecodeXboxImaAdpcmStereo(src, info_.blockAlign, stageSamples_.data(), kXboxAdpcmSamplesPerBlock);
        rawBufPos_ += info_.blockAlign;
        stageFrameCount_ = static_cast<uint32_t>(decodedFrames);
        stageFramePos_ = 0u;
        return stageFrameCount_ > 0u;
    }

    return false;
}

uint32_t WavStream::ReadFrames(int16_t* dstSamples, uint32_t maxFrames)
{
    if (!dstSamples || maxFrames == 0u || !isOpen_ || finished_)
        return 0u;

    const uint32_t ch = info_.channels;
    uint32_t writtenFrames = 0u;
    while (writtenFrames < maxFrames)
    {
        if (stageFramePos_ >= stageFrameCount_)
        {
            if (!RefillDecodedStage())
                break;
        }
        uint32_t take = stageFrameCount_ - stageFramePos_;
        const uint32_t need = maxFrames - writtenFrames;
        if (take > need)
            take = need;

        memcpy(dstSamples + static_cast<size_t>(writtenFrames) * ch,
               stageSamples_.data() + static_cast<size_t>(stageFramePos_) * ch,
               static_cast<size_t>(take) * ch * sizeof(int16_t));
        stageFramePos_ += take;
        writtenFrames += take;
    }
    totalFramesRead_ += writtenFrames;
    if (info_.totalFrames > 0u)
        currentSampleFrame_ = (currentSampleFrame_ + writtenFrames) % info_.totalFrames;
    return writtenFrames;
}

uint32_t WavStream::ReadStereoFrames(int16_t* dstLR, uint32_t maxFrames)
{
    if (!dstLR || maxFrames == 0u || !isOpen_ || finished_)
        return 0u;

    if (info_.channels == 2u)
        return ReadFrames(dstLR, maxFrames);

    uint32_t writtenFrames = 0u;
    while (writtenFrames < maxFrames)
    {
        if (stageFramePos_ >= stageFrameCount_)
        {
            if (!RefillDecodedStage())
                break;
        }
        uint32_t take = stageFrameCount_ - stageFramePos_;
        const uint32_t need = maxFrames - writtenFrames;
        if (take > need)
            take = need;

        const int16_t* srcMono = stageSamples_.data() + stageFramePos_;
        int16_t* dst = dstLR + static_cast<size_t>(writtenFrames) * 2u;
        for (uint32_t i = 0; i < take; ++i)
        {
            dst[i * 2u + 0u] = srcMono[i];
            dst[i * 2u + 1u] = srcMono[i];
        }
        stageFramePos_ += take;
        writtenFrames += take;
    }
    totalFramesRead_ += writtenFrames;
    if (info_.totalFrames > 0u)
        currentSampleFrame_ = (currentSampleFrame_ + writtenFrames) % info_.totalFrames;
    return writtenFrames;
}

size_t WavStream::HeapBytesUsed() const
{
    return rawBuf_.capacity() * sizeof(uint8_t) +
           stageSamples_.capacity() * sizeof(int16_t) +
           cues_.HeapBytesUsed();
}

// ---------------------------------------------------------------------------------------------------------
// 3. Xbox IMA ADPCM (0x0069) Codec
// ---------------------------------------------------------------------------------------------------------

size_t DecodeXboxImaAdpcmMono(const uint8_t* src, size_t srcBytes, int16_t* dstSamples, size_t maxDstSamples)
{
    if (!src || !dstSamples || srcBytes < kXboxAdpcmMonoBlockBytes || maxDstSamples == 0u)
        return 0u;

    const size_t totalBlocks = srcBytes / kXboxAdpcmMonoBlockBytes;
    size_t outPos = 0u;

    for (size_t b = 0; b < totalBlocks && outPos < maxDstSamples; ++b)
    {
        const uint8_t* blk = src + b * kXboxAdpcmMonoBlockBytes;
        int32_t predictor = static_cast<int32_t>(ReadLeI16(blk + 0));
        int32_t stepIndex = ClampI32(static_cast<int32_t>(blk[2]), 0, 88);

        for (uint32_t i = 0; i < 32u && outPos < maxDstSamples; ++i)
        {
            const uint8_t byteVal = blk[4u + i];
            dstSamples[outPos++] = StepXboxImaNibble(&predictor, &stepIndex, static_cast<uint8_t>(byteVal & 0x0Fu));
            if (outPos < maxDstSamples)
            {
                dstSamples[outPos++] =
                    StepXboxImaNibble(&predictor, &stepIndex, static_cast<uint8_t>((byteVal >> 4) & 0x0Fu));
            }
        }
    }

    return outPos;
}

size_t DecodeXboxImaAdpcmStereo(const uint8_t* src, size_t srcBytes, int16_t* dstLR, size_t maxDstFrames)
{
    constexpr size_t kStereoBlockBytes = kXboxAdpcmMonoBlockBytes * 2u; // 72 bytes
    if (!src || !dstLR || srcBytes < kStereoBlockBytes || maxDstFrames == 0u)
        return 0u;

    const size_t totalBlocks = srcBytes / kStereoBlockBytes;
    size_t outFrames = 0u;

    for (size_t b = 0; b < totalBlocks && outFrames < maxDstFrames; ++b)
    {
        const uint8_t* blk = src + b * kStereoBlockBytes;
        int32_t predL = static_cast<int32_t>(ReadLeI16(blk + 0));
        int32_t stepL = ClampI32(static_cast<int32_t>(blk[2]), 0, 88);
        int32_t predR = static_cast<int32_t>(ReadLeI16(blk + 4));
        int32_t stepR = ClampI32(static_cast<int32_t>(blk[6]), 0, 88);

        for (uint32_t sub = 0; sub < 8u && outFrames < maxDstFrames; ++sub)
        {
            const uint8_t* subL = blk + 8u + sub * 8u;
            const uint8_t* subR = subL + 4u;
            int16_t left8[8];
            int16_t right8[8];
            for (uint32_t i = 0; i < 4u; ++i)
            {
                left8[i * 2u + 0u] = StepXboxImaNibble(&predL, &stepL, static_cast<uint8_t>(subL[i] & 0x0Fu));
                left8[i * 2u + 1u] = StepXboxImaNibble(&predL, &stepL, static_cast<uint8_t>((subL[i] >> 4) & 0x0Fu));
                right8[i * 2u + 0u] = StepXboxImaNibble(&predR, &stepR, static_cast<uint8_t>(subR[i] & 0x0Fu));
                right8[i * 2u + 1u] = StepXboxImaNibble(&predR, &stepR, static_cast<uint8_t>((subR[i] >> 4) & 0x0Fu));
            }
            for (uint32_t k = 0; k < 8u && outFrames < maxDstFrames; ++k)
            {
                dstLR[outFrames * 2u + 0u] = left8[k];
                dstLR[outFrames * 2u + 1u] = right8[k];
                ++outFrames;
            }
        }
    }

    return outFrames;
}

void EncodeXboxImaAdpcmMonoBlock(const int16_t samples64[kXboxAdpcmSamplesPerBlock],
                                 uint8_t outBlock36[kXboxAdpcmMonoBlockBytes],
                                 int* ioStepIndex)
{
    if (!samples64 || !outBlock36)
        return;

    int32_t predictor = static_cast<int32_t>(samples64[0]);
    int32_t stepIndex = ioStepIndex ? ClampI32(static_cast<int32_t>(*ioStepIndex), 0, 88) : 0;

    WriteLe16(outBlock36 + 0, static_cast<uint16_t>(static_cast<int16_t>(predictor)));
    outBlock36[2] = static_cast<uint8_t>(stepIndex);
    outBlock36[3] = 0u;

    for (uint32_t i = 0; i < 32u; ++i)
    {
        const uint8_t lowNib = QuantizeXboxImaSample(static_cast<int32_t>(samples64[i * 2u + 0u]), &predictor, &stepIndex);
        const uint8_t highNib = QuantizeXboxImaSample(static_cast<int32_t>(samples64[i * 2u + 1u]), &predictor, &stepIndex);
        outBlock36[4u + i] = static_cast<uint8_t>((lowNib & 0x0Fu) | ((highNib & 0x0Fu) << 4));
    }

    if (ioStepIndex)
        *ioStepIndex = static_cast<int>(stepIndex);
}

// ---------------------------------------------------------------------------------------------------------

const DpcSoundClip* DpcSoundBank::FindByLinkId(uint32_t linkId) const
{
    for (size_t i = 0; i < clips.size(); ++i)
    {
        if (clips[i].linkId == linkId)
            return &clips[i];
    }
    return nullptr;
}

const DpcSoundClip* DpcSoundBank::FindByNameCrc(uint32_t nameCrc) const
{
    for (size_t i = 0; i < clips.size(); ++i)
    {
        if (clips[i].nameCrc == nameCrc)
            return &clips[i];
    }
    return nullptr;
}

namespace
{

bool ApplySoundZFormatFields(uint32_t sampleRate, uint32_t rawDataSize, uint16_t flags, DpcSoundClip* out)
{
    if (!out || sampleRate < 2000u || sampleRate > 192000u)
        return false;
    out->sampleRate = sampleRate;
    out->rawDataSize = rawDataSize;
    out->flags = flags;
    out->bitsPerSample = ((flags & kSoundZFlag16Bit) != 0u) ? 16u : 8u;
    out->looping = ((flags & kSoundZFlagLooping) != 0u);
    out->channels = ((flags & kSoundZFlagStereo) != 0u) ? 2u : 1u;
    const uint32_t srcFrameBytes = static_cast<uint32_t>(out->channels) * (out->bitsPerSample / 8u);
    out->frameCount = (srcFrameBytes > 0u) ? (rawDataSize / srcFrameBytes) : 0u;
    out->headerLoaded = true;
    return true;
}

size_t EstimatedDecodedPcmRamBytes(const DpcSoundClip& c)
{
    if (!c.headerLoaded)
        return 0u;
    const uint32_t srcFrameBytes = static_cast<uint32_t>(c.channels) * (c.bitsPerSample / 8u);
    if (srcFrameBytes == 0u)
        return 0u;
    const size_t frames = static_cast<size_t>(c.rawDataSize / srcFrameBytes);
    return frames * static_cast<size_t>(c.channels) * sizeof(int16_t);
}

struct PendingSoundRecord
{
    DpcSoundClip clip;
    bool needsBodyMeta = false;
    std::vector<uint8_t> inlineBody;
};

int32_t FindOrInsertPendingClip(std::vector<PendingSoundRecord>* list, uint32_t linkId)
{
    for (size_t i = 0; i < list->size(); ++i)
    {
        if ((*list)[i].clip.linkId == linkId)
            return static_cast<int32_t>(i);
    }
    PendingSoundRecord rec;
    rec.clip.linkId = linkId;
    list->push_back(rec);
    return static_cast<int32_t>(list->size() - 1u);
}

// Prioritizes compact SFX one-shots (<= 64 KiB up to 20% budget), primary + compact looping engine clips,
// and remaining clips so `VEH.DPC` fits comfortably under the 6 MiB PS Vita RAM budget.
void ComputeSoundPcmBudgetMask(const std::vector<PendingSoundRecord>& pending, size_t maxTotalPcmBytes,
                               std::vector<uint8_t>* outAllow)
{
    outAllow->assign(pending.size(), 0u);
    if (pending.empty())
        return;
    if (maxTotalPcmBytes == 0u)
    {
        outAllow->assign(pending.size(), 1u);
        return;
    }

    size_t used = 0u;
    auto tryAdmit = [&](size_t idx, size_t subCap) {
        if ((*outAllow)[idx] != 0u)
            return;
        const size_t cost = EstimatedDecodedPcmRamBytes(pending[idx].clip);
        if (cost == 0u)
            return;
        if (used + cost <= subCap && used + cost <= maxTotalPcmBytes)
        {
            (*outAllow)[idx] = 1u;
            used += cost;
        }
    };

    // 1. Always preserve the first looping engine clip in archive order if it fits.
    for (size_t i = 0; i < pending.size(); ++i)
    {
        if (pending[i].clip.headerLoaded && pending[i].clip.looping)
        {
            tryAdmit(i, maxTotalPcmBytes);
            break;
        }
    }

    // 2. Reserve up to 20% of budget for compact non-looping one-shots (<= 64 KiB) sorted smallest-first.
    std::vector<size_t> compactOneShots;
    std::vector<size_t> loopClips;
    std::vector<size_t> otherOneShots;
    for (size_t i = 0; i < pending.size(); ++i)
    {
        if (!pending[i].clip.headerLoaded || (*outAllow)[i] != 0u)
            continue;
        const size_t cost = EstimatedDecodedPcmRamBytes(pending[i].clip);
        if (pending[i].clip.looping)
            loopClips.push_back(i);
        else if (cost <= 65536u)
            compactOneShots.push_back(i);
        else
            otherOneShots.push_back(i);
    }

    auto byCostAsc = [&](size_t a, size_t b) {
        const size_t ca = EstimatedDecodedPcmRamBytes(pending[a].clip);
        const size_t cb = EstimatedDecodedPcmRamBytes(pending[b].clip);
        return (ca != cb) ? (ca < cb) : (a < b);
    };
    std::sort(compactOneShots.begin(), compactOneShots.end(), byCostAsc);
    std::sort(loopClips.begin(), loopClips.end(), byCostAsc);
    std::sort(otherOneShots.begin(), otherOneShots.end(), byCostAsc);

    const size_t oneShotReserveCap = used + (maxTotalPcmBytes / 5u);
    for (size_t i = 0; i < compactOneShots.size(); ++i)
        tryAdmit(compactOneShots[i], oneShotReserveCap);

    // 3. Fill with looping engine clips.
    for (size_t i = 0; i < loopClips.size(); ++i)
        tryAdmit(loopClips[i], maxTotalPcmBytes);

    // 4. Fill any leftover budget with remaining one-shots.
    for (size_t i = 0; i < compactOneShots.size(); ++i)
        tryAdmit(compactOneShots[i], maxTotalPcmBytes);
    for (size_t i = 0; i < otherOneShots.size(); ++i)
        tryAdmit(otherOneShots[i], maxTotalPcmBytes);
}

bool ValidateDpcRecordFraming(const uint8_t* rec, size_t availBytes, uint32_t* outDataSize, uint32_t* outHeaderSize,
                              uint32_t* outUnpSize, uint32_t* outCmpSize, uint32_t* outClassCrc, uint32_t* outLinkId,
                              size_t* outStep)
{
    if (availBytes < kDpcRecordHeaderBytes)
        return false;
    const uint32_t dataSize = ReadLe32(rec + 0x00u);
    const uint32_t headerSize = ReadLe32(rec + 0x04u);
    const uint32_t unpSize = ReadLe32(rec + 0x08u);
    const uint32_t cmpSize = ReadLe32(rec + 0x0Cu);
    const uint32_t classCrc = ReadLe32(rec + 0x10u);
    const uint32_t linkId = ReadLe32(rec + 0x14u);

    if (dataSize > availBytes - kDpcRecordHeaderBytes || headerSize > dataSize)
        return false;
    const size_t rawBodyBytes = static_cast<size_t>(dataSize - headerSize);
    if (cmpSize != 0u)
    {
        if (cmpSize != rawBodyBytes)
            return false;
    }
    else
    {
        if (unpSize != rawBodyBytes)
            return false;
    }

    *outDataSize = dataSize;
    *outHeaderSize = headerSize;
    *outUnpSize = unpSize;
    *outCmpSize = cmpSize;
    *outClassCrc = classCrc;
    *outLinkId = linkId;
    *outStep = kDpcRecordHeaderBytes + static_cast<size_t>(dataSize);
    return true;
}

} // namespace

bool ParseSoundZHeaderPayload(const uint8_t* hdr, size_t hdrSize, DpcSoundClip* out, bool legacy07,
                              bool* outNeedsBodyMeta)
{
    if (outNeedsBodyMeta)
        *outNeedsBodyMeta = false;
    if (!hdr || !out)
        return false;

    size_t pos = 0u;
    if (legacy07)
    {
        if (hdrSize < 8u)
            return false;
        const uint32_t nameCrc = ReadLe32(hdr + 0u);
        const uint32_t depCount = ReadLe32(hdr + 4u);
        pos = 8u;
        if (static_cast<size_t>(depCount) > (hdrSize - pos) / 4u)
            return false;
        pos += static_cast<size_t>(depCount) * 4u;
        out->nameCrc = nameCrc;

        // Real legacy .07 archives (e.g. TRAFFIC_TM.DPC) store (sampleRate, dataSize, flags) at the start of bodyData,
        // while synthetic .07 records may place those 10 bytes immediately after SkipLegacyDepPrefix in headerData.
        if (pos == hdrSize)
        {
            if (outNeedsBodyMeta)
                *outNeedsBodyMeta = true;
            return true;
        }
        if (hdrSize - pos != 10u)
            return false;
        const uint32_t sr = ReadLe32(hdr + pos + 0u);
        const uint32_t dsz = ReadLe32(hdr + pos + 4u);
        const uint16_t flg = ReadLe16(hdr + pos + 8u);
        return ApplySoundZFormatFields(sr, dsz, flg, out);
    }

    if (hdrSize != 14u)
        return false;
    out->nameCrc = ReadLe32(hdr + 0u);
    const uint32_t sr = ReadLe32(hdr + 4u);
    const uint32_t dsz = ReadLe32(hdr + 8u);
    const uint16_t flg = ReadLe16(hdr + 12u);
    return ApplySoundZFormatFields(sr, dsz, flg, out);
}

bool DecodeSoundZPcmPayload(const uint8_t* pcmBytes, size_t pcmByteCount, DpcSoundClip* ioClip)
{
    if (!pcmBytes || !ioClip || !ioClip->headerLoaded)
        return false;
    if (ioClip->channels != 1u && ioClip->channels != 2u)
        return false;
    if (ioClip->bitsPerSample != 8u && ioClip->bitsPerSample != 16u)
        return false;

    const size_t usableBytes = (ioClip->rawDataSize <= pcmByteCount) ? static_cast<size_t>(ioClip->rawDataSize) : pcmByteCount;
    const size_t srcBytesPerFrame = static_cast<size_t>(ioClip->channels) * (ioClip->bitsPerSample / 8u);
    if (srcBytesPerFrame == 0u || usableBytes < srcBytesPerFrame)
        return false;

    const size_t frames = usableBytes / srcBytesPerFrame;
    const size_t totalSamples = frames * static_cast<size_t>(ioClip->channels);
    ioClip->samples.resize(totalSamples);

    if (ioClip->bitsPerSample == 16u)
    {
        for (size_t i = 0; i < totalSamples; ++i)
            ioClip->samples[i] = ReadLeI16(pcmBytes + i * 2u);
    }
    else
    {
        for (size_t i = 0; i < totalSamples; ++i)
            ioClip->samples[i] = static_cast<int16_t>((static_cast<int32_t>(pcmBytes[i]) - 128) * 256);
    }

    ioClip->frameCount = static_cast<uint32_t>(frames);
    ioClip->pcmLoaded = true;
    return true;
}

namespace
{

bool HandleMainBlockSoundRecord(DpcSoundBank* bank, std::vector<PendingSoundRecord>* pending,
                                const uint8_t* rec, uint32_t headerSize, uint32_t unpSize,
                                uint32_t cmpSize, uint32_t linkId, std::vector<uint8_t>* unpackScratch)
{
    const int32_t idx = FindOrInsertPendingClip(pending, linkId);
    PendingSoundRecord& pr = (*pending)[static_cast<size_t>(idx)];
    const uint8_t* hdrPtr = rec + kDpcRecordHeaderBytes;
    const uint8_t* rawBodyPtr = hdrPtr + headerSize;

    if (headerSize > 0u && !pr.clip.headerLoaded && !pr.needsBodyMeta)
    {
        if (!ParseSoundZHeaderPayload(hdrPtr, headerSize, &pr.clip, bank->isLegacy07, &pr.needsBodyMeta))
        {
            ++bank->payloadParseErrors;
            return true;
        }
    }

    if (unpSize > 0u || cmpSize > 0u)
    {
        const uint8_t* bodyPtr = rawBodyPtr;
        if (cmpSize != 0u)
        {
            unpackScratch->resize(unpSize);
            if (!DpcDecodeRS(rawBodyPtr, cmpSize, unpackScratch->data(), unpSize))
            {
                ++bank->decompressionErrors;
                return true;
            }
            bodyPtr = unpackScratch->data();
            pr.clip.wasRsCompressed = true;
        }

        size_t pcmOffset = 0u;
        if (pr.needsBodyMeta && !pr.clip.headerLoaded)
        {
            if (unpSize < 10u)
            {
                ++bank->payloadParseErrors;
                return true;
            }
            const uint32_t sr = ReadLe32(bodyPtr + 0u);
            const uint32_t dsz = ReadLe32(bodyPtr + 4u);
            const uint16_t flg = ReadLe16(bodyPtr + 8u);
            if (!ApplySoundZFormatFields(sr, dsz, flg, &pr.clip))
            {
                ++bank->payloadParseErrors;
                return true;
            }
            pr.needsBodyMeta = false;
            pcmOffset = 10u;
        }

        if (unpSize > pcmOffset)
        {
            const size_t pcmLen = static_cast<size_t>(unpSize) - pcmOffset;
            pr.inlineBody.assign(bodyPtr + pcmOffset, bodyPtr + pcmOffset + pcmLen);
        }
    }

    return true;
}

void FinalizeDpcSoundBank(DpcSoundBank* out, std::vector<PendingSoundRecord>* pending,
                          const std::vector<uint8_t>& allowMask)
{
    out->clips.resize(pending->size());
    out->loadedClipCount = 0u;
    out->budgetSkippedClips = 0u;
    out->totalPcmBytes = 0u;

    for (size_t i = 0; i < pending->size(); ++i)
    {
        PendingSoundRecord& pr = (*pending)[i];
        if (!pr.inlineBody.empty() && !pr.clip.pcmLoaded)
        {
            if (allowMask[i] != 0u)
            {
                if (!DecodeSoundZPcmPayload(pr.inlineBody.data(), pr.inlineBody.size(), &pr.clip))
                    ++out->payloadParseErrors;
            }
            pr.inlineBody.clear();
            FitToSize(pr.inlineBody);
        }

        if (pr.clip.pcmLoaded)
        {
            ++out->loadedClipCount;
            out->totalPcmBytes += pr.clip.samples.size() * sizeof(int16_t);
        }
        else if (pr.clip.headerLoaded && allowMask[i] == 0u)
        {
            ++out->budgetSkippedClips;
        }

        out->clips[i] = static_cast<DpcSoundClip&&>(pr.clip);
    }
}

} // namespace

bool LoadDpcSoundsFromMemory(const uint8_t* data, size_t size, DpcSoundBank* out, size_t maxTotalPcmBytes)
{
    if (!data || !out || size < kDpcHeaderBytes)
        return false;
    *out = DpcSoundBank();

    memcpy(out->versionString, data, 255u);
    out->versionString[255] = '\0';
    out->isLegacy07 = VersionHeaderIsLegacy07(out->versionString);

    const uint32_t blockCount = ReadLe32(data + 0x104u);
    if (blockCount == 0u || blockCount > 64u || 0x120u + static_cast<size_t>(blockCount) * 0x18u > 0x720u)
    {
        ++out->framingErrors;
        return false;
    }
    out->blockCount = blockCount;

    std::vector<PendingSoundRecord> pending;
    std::vector<uint8_t> unpackScratch;
    size_t blockFileOff = kDpcHeaderBytes;

    for (uint32_t bi = 0; bi < blockCount; ++bi)
    {
        const size_t descOff = 0x120u + static_cast<size_t>(bi) * 0x18u;
        const uint32_t objCount = ReadLe32(data + descOff + 0x00u);
        const uint32_t blockBytes = ReadLe32(data + descOff + 0x04u);
        if (blockFileOff > size || blockBytes > (size - blockFileOff))
        {
            ++out->framingErrors;
            return false;
        }

        size_t pos = 0u;
        for (uint32_t oi = 0; oi < objCount; ++oi)
        {
            uint32_t dsz = 0, hsz = 0, usz = 0, csz = 0, crc = 0, lid = 0;
            size_t step = 0u;
            if (!ValidateDpcRecordFraming(data + blockFileOff + pos, static_cast<size_t>(blockBytes) - pos,
                                          &dsz, &hsz, &usz, &csz, &crc, &lid, &step))
            {
                ++out->framingErrors;
                return false;
            }
            if (crc == kClassCrcSoundZ)
            {
                HandleMainBlockSoundRecord(out, &pending, data + blockFileOff + pos, hsz, usz, csz, lid, &unpackScratch);
            }
            pos += step;
            ++out->totalObjects;
        }
        if (pos > static_cast<size_t>(blockBytes))
        {
            ++out->framingErrors;
            return false;
        }
        blockFileOff += (static_cast<size_t>(blockBytes) + 0x7FFu) & ~static_cast<size_t>(0x7FFu);
    }

    std::vector<uint8_t> allowMask;
    ComputeSoundPcmBudgetMask(pending, maxTotalPcmBytes, &allowMask);

    const uint32_t streamIndexSectors = ReadLe32(data + 0x720u);
    const uint32_t streamStartSector = ReadLe32(data + 0x724u);
    if (streamIndexSectors > 0u && streamStartSector > 0u)
    {
        size_t streamOff = static_cast<size_t>(streamStartSector + streamIndexSectors) * 0x800u;
        while (streamOff + kDpcRecordHeaderBytes <= size)
        {
            uint32_t dsz = 0, hsz = 0, usz = 0, csz = 0, crc = 0, lid = 0;
            size_t step = 0u;
            if (!ValidateDpcRecordFraming(data + streamOff, size - streamOff,
                                          &dsz, &hsz, &usz, &csz, &crc, &lid, &step))
            {
                ++out->framingErrors;
                return false;
            }
            if (crc == kClassCrcSoundZ && (usz > 0u || csz > 0u))
            {
                for (size_t i = 0; i < pending.size(); ++i)
                {
                    if (pending[i].clip.linkId == lid)
                    {
                        pending[i].clip.wasStreamed = true;
                        pending[i].clip.wasRsCompressed = (csz != 0u);
                        if (allowMask[i] != 0u && !pending[i].clip.pcmLoaded && pending[i].clip.headerLoaded)
                        {
                            const uint8_t* rawBodyPtr = data + streamOff + kDpcRecordHeaderBytes + hsz;
                            const uint8_t* pcmPtr = rawBodyPtr;
                            if (csz != 0u)
                            {
                                unpackScratch.resize(usz);
                                if (!DpcDecodeRS(rawBodyPtr, csz, unpackScratch.data(), usz))
                                {
                                    ++out->decompressionErrors;
                                    pcmPtr = nullptr;
                                }
                                else
                                {
                                    pcmPtr = unpackScratch.data();
                                }
                            }
                            if (pcmPtr && !DecodeSoundZPcmPayload(pcmPtr, usz, &pending[i].clip))
                                ++out->payloadParseErrors;
                        }
                        break;
                    }
                }
            }
            const size_t alignedStep = (step + 0x7FFu) & ~static_cast<size_t>(0x7FFu);
            if (alignedStep == 0u)
                break;
            streamOff += alignedStep;
            ++out->streamedObjects;
        }
    }

    FinalizeDpcSoundBank(out, &pending, allowMask);
    return out->framingErrors == 0u && out->decompressionErrors == 0u && out->payloadParseErrors == 0u;
}

bool LoadDpcSoundsFromFile(const char* path, DpcSoundBank* out, size_t maxTotalPcmBytes)
{
    if (!path || !out)
        return false;
    *out = DpcSoundBank();

    PlatformReadFile f;
    uint64_t fileSize64 = 0;
    if (!f.Open(path) || !f.GetSize(&fileSize64) || fileSize64 < kDpcHeaderBytes)
        return false;

    uint8_t hdr[kDpcHeaderBytes];
    if (f.Read(hdr, kDpcHeaderBytes) != kDpcHeaderBytes)
        return false;

    memcpy(out->versionString, hdr, 255u);
    out->versionString[255] = '\0';
    out->isLegacy07 = VersionHeaderIsLegacy07(out->versionString);

    const uint32_t blockCount = ReadLe32(hdr + 0x104u);
    if (blockCount == 0u || blockCount > 64u || 0x120u + static_cast<size_t>(blockCount) * 0x18u > 0x720u)
    {
        ++out->framingErrors;
        return false;
    }
    out->blockCount = blockCount;

    std::vector<PendingSoundRecord> pending;
    std::vector<uint8_t> blockBuf;
    std::vector<uint8_t> unpackScratch;
    uint64_t blockFileOff = kDpcHeaderBytes;

    for (uint32_t bi = 0; bi < blockCount; ++bi)
    {
        const size_t descOff = 0x120u + static_cast<size_t>(bi) * 0x18u;
        const uint32_t objCount = ReadLe32(hdr + descOff + 0x00u);
        const uint32_t blockBytes = ReadLe32(hdr + descOff + 0x04u);
        if (blockFileOff > fileSize64 || static_cast<uint64_t>(blockBytes) > (fileSize64 - blockFileOff))
        {
            ++out->framingErrors;
            return false;
        }

        blockBuf.resize(blockBytes);
        if (!f.Seek(blockFileOff) || (blockBytes > 0u && f.Read(blockBuf.data(), blockBytes) != blockBytes))
        {
            ++out->framingErrors;
            return false;
        }

        size_t pos = 0u;
        for (uint32_t oi = 0; oi < objCount; ++oi)
        {
            uint32_t dsz = 0, hsz = 0, usz = 0, csz = 0, crc = 0, lid = 0;
            size_t step = 0u;
            if (!ValidateDpcRecordFraming(blockBuf.data() + pos, static_cast<size_t>(blockBytes) - pos,
                                          &dsz, &hsz, &usz, &csz, &crc, &lid, &step))
            {
                ++out->framingErrors;
                return false;
            }
            if (crc == kClassCrcSoundZ)
            {
                HandleMainBlockSoundRecord(out, &pending, blockBuf.data() + pos, hsz, usz, csz, lid, &unpackScratch);
            }
            pos += step;
            ++out->totalObjects;
        }
        if (pos > static_cast<size_t>(blockBytes))
        {
            ++out->framingErrors;
            return false;
        }
        blockFileOff += (static_cast<uint64_t>(blockBytes) + 0x7FFull) & ~0x7FFull;
    }

    std::vector<uint8_t> allowMask;
    ComputeSoundPcmBudgetMask(pending, maxTotalPcmBytes, &allowMask);

    const uint32_t streamIndexSectors = ReadLe32(hdr + 0x720u);
    const uint32_t streamStartSector = ReadLe32(hdr + 0x724u);
    if (streamIndexSectors > 0u && streamStartSector > 0u)
    {
        uint64_t streamOff = static_cast<uint64_t>(streamStartSector + streamIndexSectors) * 0x800ull;
        while (streamOff + kDpcRecordHeaderBytes <= fileSize64)
        {
            uint8_t recHdr[kDpcRecordHeaderBytes];
            if (!f.Seek(streamOff) || f.Read(recHdr, kDpcRecordHeaderBytes) != kDpcRecordHeaderBytes)
            {
                ++out->framingErrors;
                return false;
            }

            const uint32_t dataSize = ReadLe32(recHdr + 0x00u);
            const uint32_t headerSize = ReadLe32(recHdr + 0x04u);
            const uint32_t unpSize = ReadLe32(recHdr + 0x08u);
            const uint32_t cmpSize = ReadLe32(recHdr + 0x0Cu);
            const uint32_t classCrc = ReadLe32(recHdr + 0x10u);
            const uint32_t linkId = ReadLe32(recHdr + 0x14u);

            const uint64_t totalRec64 = static_cast<uint64_t>(kDpcRecordHeaderBytes) + static_cast<uint64_t>(dataSize);
            if (totalRec64 > fileSize64 - streamOff || headerSize > dataSize)
            {
                ++out->framingErrors;
                return false;
            }
            const uint32_t rawBodyBytes = dataSize - headerSize;
            if ((cmpSize != 0u && cmpSize != rawBodyBytes) || (cmpSize == 0u && unpSize != rawBodyBytes))
            {
                ++out->framingErrors;
                return false;
            }

            if (classCrc == kClassCrcSoundZ && (unpSize > 0u || cmpSize > 0u))
            {
                for (size_t i = 0; i < pending.size(); ++i)
                {
                    if (pending[i].clip.linkId == linkId)
                    {
                        pending[i].clip.wasStreamed = true;
                        pending[i].clip.wasRsCompressed = (cmpSize != 0u);
                        if (allowMask[i] != 0u && !pending[i].clip.pcmLoaded && pending[i].clip.headerLoaded)
                        {
                            if (headerSize > 0u && !f.Seek(streamOff + kDpcRecordHeaderBytes + headerSize))
                            {
                                ++out->framingErrors;
                                return false;
                            }
                            blockBuf.resize(rawBodyBytes);
                            if (rawBodyBytes > 0u && f.Read(blockBuf.data(), rawBodyBytes) != rawBodyBytes)
                            {
                                ++out->framingErrors;
                                return false;
                            }
                            const uint8_t* pcmPtr = blockBuf.data();
                            if (cmpSize != 0u)
                            {
                                unpackScratch.resize(unpSize);
                                if (!DpcDecodeRS(blockBuf.data(), cmpSize, unpackScratch.data(), unpSize))
                                {
                                    ++out->decompressionErrors;
                                    pcmPtr = nullptr;
                                }
                                else
                                {
                                    pcmPtr = unpackScratch.data();
                                }
                            }
                            if (pcmPtr && !DecodeSoundZPcmPayload(pcmPtr, unpSize, &pending[i].clip))
                                ++out->payloadParseErrors;
                        }
                        break;
                    }
                }
            }

            const uint64_t alignedStep = (totalRec64 + 0x7FFull) & ~0x7FFull;
            if (alignedStep == 0u)
                break;
            streamOff += alignedStep;
            ++out->streamedObjects;
        }
    }

    FinalizeDpcSoundBank(out, &pending, allowMask);
    return out->framingErrors == 0u && out->decompressionErrors == 0u && out->payloadParseErrors == 0u;
}

const DpcSoundClip* SelectVehicleEngineClip(const DpcSoundBank& bank, uint32_t vehicleIndex)
{
    std::vector<const DpcSoundClip*> loops;
    const DpcSoundClip* fallback = nullptr;
    for (size_t i = 0; i < bank.clips.size(); ++i)
    {
        const DpcSoundClip& c = bank.clips[i];
        if (!c.pcmLoaded || c.samples.empty() || c.sampleRate == 0u || c.frameCount == 0u)
            continue;
        if (!fallback)
            fallback = &c;
        if (c.looping && c.frameCount >= 512u)
            loops.push_back(&c);
    }
    if (!loops.empty())
        return loops[vehicleIndex % static_cast<uint32_t>(loops.size())];
    return fallback;
}

const DpcSoundClip* SelectVehicleSfxClip(const DpcSoundBank& bank, uint32_t sfxIndex)
{
    std::vector<const DpcSoundClip*> oneShots;
    const DpcSoundClip* fallback = nullptr;
    for (size_t i = 0; i < bank.clips.size(); ++i)
    {
        const DpcSoundClip& c = bank.clips[i];
        if (!c.pcmLoaded || c.samples.empty() || c.sampleRate == 0u || c.frameCount == 0u)
            continue;
        if (!fallback)
            fallback = &c;
        if (!c.looping)
            oneShots.push_back(&c);
    }
    if (!oneShots.empty())
        return oneShots[sfxIndex % static_cast<uint32_t>(oneShots.size())];
    return fallback;
}

bool BuildProceduralEngineClip(DpcSoundClip* out, uint32_t sampleRate, float referenceRpm)
{
    if (!out || sampleRate < 8000u || sampleRate > 96000u)
        return false;

    const float rpm = ClampF(referenceRpm, 900.0f, 6000.0f);
    // 4-stroke camshaft cycle frequency = (rpm / 60) * 0.5 Hz (1 cycle per 2 crank revolutions).
    const float camCycleHz = (rpm / 60.0f) * 0.5f;
    // Pick an integer number of complete 2-revolution camshaft cycles (~0.5 s loop) so every harmonic
    // is an exact periodic integer multiple across `loopFrames` -> zero wraparound discontinuity/click.
    uint32_t camCycles = static_cast<uint32_t>((0.5f * camCycleHz) + 0.5f);
    if (camCycles < 4u)
        camCycles = 4u;
    uint32_t loopFrames = static_cast<uint32_t>((static_cast<float>(camCycles) * static_cast<float>(sampleRate)) / camCycleHz + 0.5f);
    if (loopFrames < 1024u)
        loopFrames = 1024u;

    *out = DpcSoundClip();
    out->linkId = 0xE4B00001u;
    out->nameCrc = DpcNameId("PROCEDURAL_ENGINE_4STROKE");
    out->sampleRate = sampleRate;
    out->rawDataSize = loopFrames * static_cast<uint32_t>(sizeof(int16_t));
    out->flags = static_cast<uint16_t>(kSoundZFlag16Bit | kSoundZFlagLooping);
    out->channels = 1u;
    out->bitsPerSample = 16u;
    out->looping = true;
    out->headerLoaded = true;
    out->pcmLoaded = true;
    out->frameCount = loopFrames;
    out->samples.resize(loopFrames);

    // Multi-harmonic 4-stroke off-road engine synthesis:
    //   order 1 * camCycles = 0.5x crank sub-rumble
    //   order 2 * camCycles = 1.0x crank fundamental
    //   order 4 * camCycles = 2.0x twin/exhaust bank pulse
    //   order 8 * camCycles = 4.0x primary 4-stroke firing pulse
    //   plus upper exhaust orders (3, 6, 10, 12, 16) and periodic intake texture partials.
    struct HarmonicDef
    {
        uint32_t camOrder;
        float amp;
        float phase;
    };
    const HarmonicDef kHarmonics[] = {
        { 1u, 0.18f, 0.15f}, // 0.5x cam lope
        { 2u, 0.42f, 0.00f}, // 1.0x crank fundamental
        { 3u, 0.14f, 0.85f}, // 1.5x uneven cross-plane burble
        { 4u, 0.55f, 0.35f}, // 2.0x exhaust pulse
        { 6u, 0.22f, 1.20f}, // 3.0x harmonic
        { 8u, 0.46f, 0.60f}, // 4.0x primary firing frequency
        {10u, 0.16f, 1.95f}, // 5.0x growl
        {12u, 0.20f, 0.40f}, // 6.0x upper exhaust
        {16u, 0.12f, 1.50f}, // 8.0x firing overtone
        {20u, 0.07f, 2.30f}, // 10.0x rasp
    };

    const float twoPiOverN = (2.0f * kPi) / static_cast<float>(loopFrames);
    for (uint32_t n = 0; n < loopFrames; ++n)
    {
        const float baseTheta = twoPiOverN * static_cast<float>(n);
        float sum = 0.0f;
        for (size_t h = 0; h < sizeof(kHarmonics) / sizeof(kHarmonics[0]); ++h)
        {
            const float freqBins = static_cast<float>(kHarmonics[h].camOrder * camCycles);
            sum += kHarmonics[h].amp * sinf(baseTheta * freqBins + kHarmonics[h].phase);
        }

        // Subtle periodic valve/intake grit (strictly integer cycle multiples for seamless looping).
        const float texture =
            0.035f * sinf(baseTheta * static_cast<float>(camCycles * 23u + 3u) + 0.7f) +
            0.025f * sinf(baseTheta * static_cast<float>(camCycles * 31u + 5u) + 1.9f);
        const float x = sum + texture;

        // Asymmetric soft exhaust saturation (zero DC after mean removal below).
        const float shaped = (x * 1.15f) / (1.0f + 0.65f * fabsf(x));
        const int32_t pcm = ClampI32(static_cast<int32_t>(shaped * 21000.0f), -30000, 30000);
        out->samples[n] = static_cast<int16_t>(pcm);
    }

    return true;
}

// ---------------------------------------------------------------------------------------------------------
// 5. Software Mixer (AudioMixer), Vehicle Engine Controller, & Vita sceAudioOut Driver
// ---------------------------------------------------------------------------------------------------------

namespace
{

class ScopedMixerLock
{
public:
    explicit ScopedMixerLock(const AudioMixer* m) : m_(m)
    {
        if (m_)
            m_->Lock();
    }
    ~ScopedMixerLock()
    {
        if (m_)
            m_->Unlock();
    }

private:
    const AudioMixer* m_ = nullptr;
};

VoiceId MakeVoiceId(uint32_t slot, uint16_t generation)
{
    return static_cast<VoiceId>((static_cast<uint32_t>(generation) << 8) | (slot & 0xFFu));
}

} // namespace

AudioMixer::AudioMixer()
{
#ifdef __vita__
    lwMutexValid_ = (sceKernelCreateLwMutex(&lwMutex_, "fuelgx_mix_mtx", SCE_KERNEL_MUTEX_ATTR_RECURSIVE, 0, nullptr) >= 0);
#endif
    for (uint32_t i = 0; i < kMaxAudioMixerVoices; ++i)
        voices_[i].generation = 1u;
}

AudioMixer::~AudioMixer()
{
#ifdef __vita__
    if (lwMutexValid_)
    {
        sceKernelDeleteLwMutex(&lwMutex_);
        lwMutexValid_ = false;
    }
#endif
}

void AudioMixer::Lock() const
{
#ifdef __vita__
    if (lwMutexValid_ && sceKernelTryLockLwMutex(&lwMutex_, 1) >= 0)
        return;
    const uint64_t start = sceKernelGetProcessTimeWide();
    LockForMixing();
    const uint32_t micros = static_cast<uint32_t>(sceKernelGetProcessTimeWide() - start);
    ++telemetry_.lockWaits;
    if (micros > telemetry_.lockWaitMicrosMax)
        telemetry_.lockWaitMicrosMax = micros;
#else
    LockForMixing();
#endif
}

void AudioMixer::LockForMixing() const
{
#ifdef __vita__
    if (lwMutexValid_)
        sceKernelLockLwMutex(&lwMutex_, 1, nullptr);
#else
    while (spinLock_.test_and_set(std::memory_order_acquire))
    {
        // Short spin; critical sections are microsecond-bounded memory operations.
    }
#endif
}

void AudioMixer::Unlock() const
{
#ifdef __vita__
    if (lwMutexValid_)
        sceKernelUnlockLwMutex(&lwMutex_, 1);
#else
    spinLock_.clear(std::memory_order_release);
#endif
}

void AudioMixer::Reset()
{
    ScopedMixerLock guard(this);
    const bool keepPortOpen = telemetry_.portOpen;
    for (uint32_t i = 0; i < kMaxAudioMixerVoices; ++i)
    {
        const uint16_t nextGen = static_cast<uint16_t>((voices_[i].generation % 30000u) + 1u);
        voices_[i] = VoiceSlot();
        voices_[i].generation = nextGen;
    }
    EndMusicGap(true);
    music_ = nullptr;
    musicGain_ = musicTarget_ = 1.0f;
    musicPhase_ = 2u << 16;
    musicRunning_ = musicDry_ = false;
    masterGain_ = 1.0f;
    busGains_[0] = 1.0f;
    busGains_[1] = 1.0f;
    busGains_[2] = 1.0f;
    limiterGain_ = 1.0f;
    telemetry_ = AudioTelemetry();
    telemetry_.portOpen = keepPortOpen;
}

AudioMixer::VoiceSlot* AudioMixer::ResolveVoiceUnlocked(VoiceId id)
{
    if (id <= 0)
        return nullptr;
    const uint32_t u = static_cast<uint32_t>(id);
    const uint32_t slot = u & 0xFFu;
    const uint16_t gen = static_cast<uint16_t>((u >> 8) & 0xFFFFu);
    if (slot >= kMaxAudioMixerVoices)
        return nullptr;
    VoiceSlot& v = voices_[slot];
    if (!v.active || v.generation != gen)
        return nullptr;
    return &v;
}

const AudioMixer::VoiceSlot* AudioMixer::ResolveVoiceUnlocked(VoiceId id) const
{
    if (id <= 0)
        return nullptr;
    const uint32_t u = static_cast<uint32_t>(id);
    const uint32_t slot = u & 0xFFu;
    const uint16_t gen = static_cast<uint16_t>((u >> 8) & 0xFFFFu);
    if (slot >= kMaxAudioMixerVoices)
        return nullptr;
    const VoiceSlot& v = voices_[slot];
    if (!v.active || v.generation != gen)
        return nullptr;
    return &v;
}

uint32_t AudioMixer::CountActiveVoicesUnlocked() const
{
    uint32_t cnt = 0u;
    for (uint32_t i = 0; i < kMaxAudioMixerVoices; ++i)
    {
        if (voices_[i].active)
            ++cnt;
    }
    return cnt;
}

VoiceId AudioMixer::PlayClip(const DpcSoundClip& clip, AudioBus bus, float gain, float pitch, float pan)
{
    if (!clip.pcmLoaded || clip.samples.empty() || clip.frameCount == 0u || clip.sampleRate == 0u)
        return kInvalidVoiceId;
    return PlayPcm(clip.samples.data(), clip.frameCount, clip.channels, clip.sampleRate,
                   clip.looping, bus, gain, pitch, pan);
}

VoiceId AudioMixer::PlayClip(const DpcSoundClip* clip, AudioBus bus, float gain, float pitch, float pan)
{
    if (!clip)
        return kInvalidVoiceId;
    return PlayClip(*clip, bus, gain, pitch, pan);
}

VoiceId AudioMixer::PlayPcm(const int16_t* samples, uint32_t frameCount, uint16_t channels, uint32_t sampleRate,
                            bool loop, AudioBus bus, float gain, float pitch, float pan)
{
    ScopedMixerLock guard(this);
    return PlayUnlocked(samples, nullptr, frameCount, channels, sampleRate, loop, bus, gain, pitch, pan);
}

VoiceId AudioMixer::PlayUnlocked(const int16_t* pcm, const uint8_t* adpcm, uint32_t frameCount, uint16_t channels,
                                 uint32_t sampleRate, bool loop, AudioBus bus, float gain, float pitch, float pan)
{
    if ((!pcm && !adpcm) || frameCount == 0u || (channels != 1u && channels != 2u) || sampleRate < 2000u ||
        sampleRate > 192000u)
    {
        return kInvalidVoiceId;
    }

    int32_t chosenSlot = -1;
    for (uint32_t i = 0; i < kMaxAudioMixerVoices; ++i)
    {
        if (!voices_[i].active)
        {
            chosenSlot = static_cast<int32_t>(i);
            break;
        }
    }

    // All slots busy: the oldest one-shot gives way, loops keep playing.
    if (chosenSlot < 0)
    {
        uint64_t oldestSerial = UINT64_MAX;
        for (uint32_t i = 0; i < kMaxAudioMixerVoices; ++i)
        {
            if (!voices_[i].looping && voices_[i].spawnSerial < oldestSerial)
            {
                oldestSerial = voices_[i].spawnSerial;
                chosenSlot = static_cast<int32_t>(i);
            }
        }
    }
    if (chosenSlot < 0)
        return kInvalidVoiceId;

    VoiceSlot& v = voices_[chosenSlot];
    const uint16_t gen = static_cast<uint16_t>((v.generation % 30000u) + 1u);
    v.active = true;
    v.looping = loop;
    v.bus = bus;
    v.channels = channels;
    v.sampleRate = sampleRate;
    v.frameCount = frameCount;
    v.samples = pcm;
    v.adpcm = pcm ? nullptr : adpcm;
    v.cursor = 0u;
    v.decodedBlock = UINT32_MAX;
    v.currentGain = ClampF(gain, 0.0f, 4.0f);
    v.targetGain = v.currentGain;
    v.currentPitch = ClampF(pitch, 0.05f, 8.0f);
    v.targetPitch = v.currentPitch;
    v.pan = ClampF(pan, -1.0f, 1.0f);
    v.generation = gen;
    v.spawnSerial = nextSpawnSerial_++;

    telemetry_.activeVoiceCount = CountActiveVoicesUnlocked();
    return MakeVoiceId(static_cast<uint32_t>(chosenSlot), gen);
}

void AudioMixer::EndVoice(VoiceSlot* voice)
{
    voice->active = false;
    voice->samples = nullptr;
    voice->adpcm = nullptr;
    voice->generation = static_cast<uint16_t>((voice->generation % 30000u) + 1u);
}

bool AudioMixer::StopUnlocked(VoiceId id)
{
    VoiceSlot* v = ResolveVoiceUnlocked(id);
    if (!v)
        return false;
    EndVoice(v);
    telemetry_.activeVoiceCount = CountActiveVoicesUnlocked();
    return true;
}

bool AudioMixer::StopVoice(VoiceId id)
{
    ScopedMixerLock guard(this);
    return StopUnlocked(id);
}

void AudioMixer::Batch::Set(VoiceId id, float gain, float pitch, float pan)
{
    VoiceSlot* v = mixer_->ResolveVoiceUnlocked(id);
    if (!v)
        return;
    v->targetGain = ClampF(gain, 0.0f, 4.0f);
    v->targetPitch = ClampF(pitch, 0.05f, 8.0f);
    v->pan = ClampF(pan, -1.0f, 1.0f);
}

void AudioMixer::StopAllVoices()
{
    ScopedMixerLock guard(this);
    for (uint32_t i = 0; i < kMaxAudioMixerVoices; ++i)
    {
        EndVoice(&voices_[i]);
    }
    telemetry_.activeVoiceCount = CountActiveVoicesUnlocked();
}

bool AudioMixer::IsVoiceActive(VoiceId id) const
{
    ScopedMixerLock guard(this);
    return ResolveVoiceUnlocked(id) != nullptr;
}

bool AudioMixer::SetVoicePitch(VoiceId id, float pitch)
{
    ScopedMixerLock guard(this);
    VoiceSlot* v = ResolveVoiceUnlocked(id);
    if (!v)
        return false;
    v->targetPitch = ClampF(pitch, 0.05f, 8.0f);
    return true;
}

bool AudioMixer::SetVoiceGain(VoiceId id, float gain)
{
    ScopedMixerLock guard(this);
    VoiceSlot* v = ResolveVoiceUnlocked(id);
    if (!v)
        return false;
    v->targetGain = ClampF(gain, 0.0f, 4.0f);
    return true;
}

bool AudioMixer::SetVoicePan(VoiceId id, float pan)
{
    ScopedMixerLock guard(this);
    VoiceSlot* v = ResolveVoiceUnlocked(id);
    if (!v)
        return false;
    v->pan = ClampF(pan, -1.0f, 1.0f);
    return true;
}

bool AudioMixer::SetVoiceLooping(VoiceId id, bool loop)
{
    ScopedMixerLock guard(this);
    VoiceSlot* v = ResolveVoiceUnlocked(id);
    if (!v)
        return false;
    v->looping = loop;
    return true;
}

float AudioMixer::GetVoicePitch(VoiceId id) const
{
    ScopedMixerLock guard(this);
    const VoiceSlot* v = ResolveVoiceUnlocked(id);
    return v ? v->targetPitch : 0.0f;
}

void AudioMixer::AttachMusic(MusicRing* ring)
{
    ScopedMixerLock guard(this);
    EndMusicGap(true);
    music_ = ring;
    musicPhase_ = 2u << 16;
    musicRunning_ = musicDry_ = false;
}

MusicRing* AudioMixer::AttachedMusic() const
{
    ScopedMixerLock guard(this);
    return music_;
}

void AudioMixer::BeginMusicGap()
{
    ++telemetry_.musicUnderruns;
    if (inGap_)
        return;
    inGap_ = true;
    gap_ = MusicGap();
    gap_.begin = telemetry_.totalFramesMixed;
    gap_.reserve = music_->Reserve();
    gap_.heard = std::max(musicGain_, musicTarget_) * masterGain_ * busGains_[static_cast<uint32_t>(AudioBus::Music)] > 0.0f;
}

void AudioMixer::EndMusicGap(bool closed)
{
    if (!inGap_)
        return;
    inGap_ = false;
    const uint64_t now = telemetry_.totalFramesMixed;
    gap_.frames = now > gap_.begin ? static_cast<uint32_t>(now - gap_.begin) : 0u; // The telemetry may be set to 0
    gap_.closed = closed;
    const uint32_t n = musicGaps_.load(std::memory_order_relaxed);
    lastGaps_[n % kMusicGapsKept] = gap_;
    musicGaps_.store(n + 1u, std::memory_order_release);
}

bool AudioMixer::GetMusicGap(uint32_t n, MusicGap* out) const
{
    ScopedMixerLock guard(this);
    const uint32_t all = musicGaps_.load(std::memory_order_relaxed);
    if (!out || n >= all || all - n > kMusicGapsKept)
        return false;
    *out = lastGaps_[n % kMusicGapsKept];
    return true;
}

void AudioMixer::SetMusicStreamGain(float gain)
{
    ScopedMixerLock guard(this);
    musicTarget_ = ClampF(gain, 0.0f, 4.0f);
}

void AudioMixer::SetMasterGain(float gain)
{
    ScopedMixerLock guard(this);
    masterGain_ = ClampF(gain, 0.0f, 4.0f);
}

void AudioMixer::SetBusGain(AudioBus bus, float gain)
{
    ScopedMixerLock guard(this);
    const uint32_t idx = static_cast<uint32_t>(bus);
    if (idx < 3u)
        busGains_[idx] = ClampF(gain, 0.0f, 4.0f);
}

void AudioMixer::SetPortOpen(bool open)
{
    ScopedMixerLock guard(this);
    telemetry_.portOpen = open;
}

AudioTelemetry AudioMixer::GetTelemetry() const
{
    ScopedMixerLock guard(this);
    AudioTelemetry snap = telemetry_;
    snap.activeVoiceCount = CountActiveVoicesUnlocked();
    return snap;
}

void AudioMixer::ResetTelemetry()
{
    ScopedMixerLock guard(this);
    const bool keepPort = telemetry_.portOpen;
    telemetry_ = AudioTelemetry();
    telemetry_.portOpen = keepPort;
    telemetry_.activeVoiceCount = CountActiveVoicesUnlocked();
}

void AudioMixer::MixStereoFrames(int16_t* dstLR, uint32_t frames)
{
    if (!dstLR || frames == 0u)
        return;
    // The lock is free between the pieces: the game must not wait for a whole block.
    uint32_t micros = 0u;
    for (uint32_t done = 0u; done < frames;)
    {
        const uint32_t piece = std::min(frames - done, kMixPieceFrames);
        LockForMixing();
#ifdef __vita__
        const uint64_t start = sceKernelGetProcessTimeWide();
        MixPieceUnlocked(dstLR + static_cast<size_t>(done) * 2u, piece);
        micros += static_cast<uint32_t>(sceKernelGetProcessTimeWide() - start);
#else
        MixPieceUnlocked(dstLR + static_cast<size_t>(done) * 2u, piece);
#endif
        done += piece;
        if (done == frames)
        {
            telemetry_.mixMicros += micros;
            telemetry_.mixMicrosMax = std::max(telemetry_.mixMicrosMax, micros);
        }
        Unlock();
    }
}

// Adds `frames` output frames at one pitch. The gains change by stepL/stepR per frame. False when the voice has ended.
bool AudioMixer::MixVoiceSpan(VoiceSlot* voice, float* accumLR, uint32_t frames, float pitch, float gainL, float gainR,
                              float stepL, float stepR)
{
    VoiceSlot& v = *voice;
    const uint64_t end = static_cast<uint64_t>(v.frameCount) << 32;
    const float ratio = static_cast<float>(v.sampleRate) * pitch * (1.0f / static_cast<float>(kAudioMixerSampleRate));
    uint64_t step = static_cast<uint64_t>(ratio * 65536.0f) << 16;
    if (step == 0u)
        step = 1u << 16;
    const bool silent = gainL == 0.0f && gainR == 0.0f && stepL == 0.0f && stepR == 0.0f;

    while (frames > 0u)
    {
        if (v.cursor >= end)
        {
            if (!v.looping)
            {
                EndVoice(&v);
                return false;
            }
            v.cursor %= end;
        }
        if (silent)
        {
            const uint64_t left = (end - v.cursor + step - 1u) / step;
            const uint32_t n = left < frames ? static_cast<uint32_t>(left) : frames;
            v.cursor += step * n;
            frames -= n;
            continue;
        }

        // Source frames in one piece: `spans` intervals from `src`, which holds spans + 1 frames
        const uint32_t first = static_cast<uint32_t>(v.cursor >> 32);
        const uint32_t channels = v.channels;
        const int16_t* src = nullptr;
        uint32_t spans = 1u;
        int16_t seam[4];
        if (v.adpcm)
        {
            const uint32_t block = first / kXboxAdpcmSamplesPerBlock;
            if (block != v.decodedBlock)
            {
                DecodeXboxImaAdpcmMono(v.adpcm + block * kXboxAdpcmMonoBlockBytes, kXboxAdpcmMonoBlockBytes, v.decoded,
                                       kXboxAdpcmSamplesPerBlock);
                // First sample of the next block, or of the loop
                const uint32_t blocks = (v.frameCount + kXboxAdpcmSamplesPerBlock - 1u) / kXboxAdpcmSamplesPerBlock;
                const uint32_t next = block + 1u < blocks ? block + 1u : 0u;
                DecodeXboxImaAdpcmMono(v.adpcm + next * kXboxAdpcmMonoBlockBytes, kXboxAdpcmMonoBlockBytes,
                                       v.decoded + kXboxAdpcmSamplesPerBlock, 1u);
                const uint32_t used = v.frameCount - block * kXboxAdpcmSamplesPerBlock;
                if (used <= kXboxAdpcmSamplesPerBlock)
                    v.decoded[used] = v.looping ? v.decoded[kXboxAdpcmSamplesPerBlock] : v.decoded[used - 1u];
                v.decodedBlock = block;
            }
            const uint32_t inBlock = first % kXboxAdpcmSamplesPerBlock;
            src = v.decoded + inBlock;
            spans = kXboxAdpcmSamplesPerBlock - inBlock;
            if (spans > v.frameCount - first)
                spans = v.frameCount - first;
        }
        else if (first + 1u < v.frameCount)
        {
            src = v.samples + static_cast<size_t>(first) * channels;
            spans = v.frameCount - 1u - first;
            if (spans > 4096u)
                spans = 4096u;
        }
        else
        {
            for (uint32_t c = 0u; c < channels; ++c)
            {
                seam[c] = v.samples[static_cast<size_t>(first) * channels + c];
                seam[channels + c] = v.looping ? v.samples[c] : seam[c];
            }
            src = seam;
        }

        const uint64_t offset = v.cursor & 0xFFFFFFFFu;
        const uint64_t left = ((static_cast<uint64_t>(spans) << 32) - offset + step - 1u) / step;
        const uint32_t n = left < frames ? static_cast<uint32_t>(left) : frames;
        uint32_t at = static_cast<uint32_t>(offset >> 16); // 16.16; never ahead of the 32.32 cursor
        const uint32_t atStep = static_cast<uint32_t>(step >> 16);
        constexpr float kFraction = 1.0f / 65536.0f;
        if (channels == 1u)
        {
            for (uint32_t f = 0; f < n; ++f)
            {
                const int16_t* s = src + (at >> 16);
                const int32_t a = s[0];
                const float x = static_cast<float>(a) +
                                static_cast<float>(s[1] - a) * (static_cast<float>(static_cast<int32_t>(at & 0xFFFFu)) * kFraction);
                gainL += stepL;
                gainR += stepR;
                accumLR[0] += x * gainL;
                accumLR[1] += x * gainR;
                accumLR += 2;
                at += atStep;
            }
        }
        else
        {
            for (uint32_t f = 0; f < n; ++f)
            {
                const int16_t* s = src + static_cast<size_t>(at >> 16) * 2u;
                const float t = static_cast<float>(static_cast<int32_t>(at & 0xFFFFu)) * kFraction;
                gainL += stepL;
                gainR += stepR;
                accumLR[0] += (static_cast<float>(s[0]) + static_cast<float>(s[2] - s[0]) * t) * gainL;
                accumLR[1] += (static_cast<float>(s[1]) + static_cast<float>(s[3] - s[1]) * t) * gainR;
                accumLR += 2;
                at += atStep;
            }
        }
        v.cursor += step * n;
        frames -= n;
    }
    return true;
}

void AudioMixer::MixVoice(VoiceSlot* voice, float* accumLR, uint32_t frames, float busGain)
{
    VoiceSlot& v = *voice;
    float panL = 1.0f, panR = 1.0f;
    ComputePanGains(v.pan, &panL, &panR);
    panL *= busGain;
    panR *= busGain;

    // Volume and pitch glide to their new values over up to 64 frames (1.3 ms) against clicks
    constexpr uint32_t kGlideFrames = 64u, kGlidePiece = 16u;
    if (v.currentGain != v.targetGain || v.currentPitch != v.targetPitch)
    {
        const uint32_t glide = frames < kGlideFrames ? frames : kGlideFrames;
        const float inv = 1.0f / static_cast<float>(glide);
        const float gainStep = (v.targetGain - v.currentGain) * inv, pitchStep = (v.targetPitch - v.currentPitch) * inv;
        for (uint32_t done = 0u; done < glide;)
        {
            const uint32_t n = glide - done < kGlidePiece ? glide - done : kGlidePiece;
            const float amount = static_cast<float>(n);
            if (!MixVoiceSpan(&v, accumLR + done * 2u, n, v.currentPitch + 0.5f * pitchStep * amount,
                              v.currentGain * panL, v.currentGain * panR, gainStep * panL, gainStep * panR))
                return;
            v.currentGain += gainStep * amount;
            v.currentPitch += pitchStep * amount;
            done += n;
        }
        v.currentGain = v.targetGain;
        v.currentPitch = v.targetPitch;
        accumLR += glide * 2u;
        frames -= glide;
    }
    MixVoiceSpan(&v, accumLR, frames, v.currentPitch, v.currentGain * panL, v.currentGain * panR, 0.0f, 0.0f);
}

// Turns loud passages down instead of cutting their peaks, as the Windows mixer does behind DirectSound. Returns the gain
// at the end of the block.
static float LimitPeaks(float* lr, uint32_t frames, float gain)
{
    constexpr uint32_t kPiece = 32u;
    constexpr float kLimit = 32700.0f;
    constexpr float kRecovery = 0.004f; // Per piece: back from half the volume in 80 ms
    const auto target = [&](uint32_t from) {
        float peak = 0.0f;
        const uint32_t to = from + kPiece < frames ? from + kPiece : frames;
        for (uint32_t i = from * 2u; i < to * 2u; ++i)
            peak = fmaxf(peak, fabsf(lr[i]));
        return peak > kLimit ? kLimit / peak : 1.0f;
    };
    float now = target(0u);
    for (uint32_t at = 0u; at < frames; at += kPiece)
    {
        const uint32_t count = frames - at < kPiece ? frames - at : kPiece;
        const float next = at + kPiece < frames ? target(at + kPiece) : 1.0f;
        // Low enough at the end of this piece for both it and the next
        const float end = fminf(fminf(now, next), gain + kRecovery);
        if (gain < 1.0f || end < 1.0f)
        {
            if (gain > now)
                gain = now; // Only at the start of a block
            const float step = (end - gain) / static_cast<float>(count);
            for (uint32_t i = 0u; i < count; ++i)
            {
                const float g = gain + step * static_cast<float>(i);
                lr[(at + i) * 2u] *= g;
                lr[(at + i) * 2u + 1u] *= g;
            }
        }
        gain = end;
        now = next;
    }
    return gain;
}

void MusicRing::Write(const int16_t* lr, uint32_t frames)
{
    while (frames > 0u)
    {
        const uint32_t at = head_ % kFrames;
        const uint32_t n = frames < kFrames - at ? frames : kFrames - at;
        memcpy(frames_ + at * 2u, lr, n * 4u);
        lr += n * 2u;
        frames -= n;
        head_ += n;
    }
    written_.store(head_, std::memory_order_release);
}

void MusicRing::Restart(uint32_t sampleRate)
{
    // The reader may take a new start with the old count; it must then see what was written before it as well.
    start_.store(head_, std::memory_order_release);
    rate_.store(sampleRate, std::memory_order_relaxed);
    restarts_.fetch_add(1u, std::memory_order_release);
}

uint32_t MusicRing::Rate(bool* fresh)
{
    // A second restart between the loads only means that the next call sees it again.
    const uint32_t restarts = restarts_.load(std::memory_order_acquire);
    *fresh = restarts != seen_;
    if (*fresh)
    {
        seen_ = restarts;
        seenRate_ = rate_.load(std::memory_order_relaxed);
        tail_.store(start_.load(std::memory_order_acquire), std::memory_order_release);
    }
    return seenRate_;
}

uint32_t MusicRing::Peek(const int16_t** lr, uint32_t frames) const
{
    const uint32_t tail = tail_.load(std::memory_order_relaxed);
    const uint32_t at = tail % kFrames;
    const uint32_t there = Filled();
    *lr = frames_ + at * 2u;
    return std::min(frames, std::min(there, kFrames - at));
}

void AudioMixer::MixMusic(float* accumLR, uint32_t frames)
{
    if (!music_)
        return;
    bool fresh = false;
    const uint32_t rate = music_->Rate(&fresh);
    if (fresh)
    {
        EndMusicGap(true);
        memset(musicPair_, 0, sizeof(musicPair_));
        musicPhase_ = 2u << 16; // Two frames are still to come
        musicRunning_ = musicDry_ = false;
    }
    if (rate == 0u)
    {
        musicGain_ = musicTarget_;
        return;
    }
    const uint32_t step = static_cast<uint32_t>((static_cast<uint64_t>(rate) << 16) / kAudioMixerSampleRate);
    float target = musicTarget_;
    if (music_->Ending())
    {
        EndMusicGap(false);
        musicDry_ = false;
    }
    else if (music_->Reserve() > 0u)
    {
        const uint32_t there = music_->Filled(), piece = ((step * frames) >> 16) + 3u;
        if (!musicRunning_ && there < music_->Reserve())
        {
            if (musicDry_)
                BeginMusicGap();
            return;
        }
        if (!musicRunning_)
            EndMusicGap(false);
        musicDry_ = musicRunning_ && there < 2u * piece; // Not enough for the next one: this one ends in silence
        if (musicDry_)
            BeginMusicGap();
        target = musicDry_ ? 0.0f : target;
    }
    const float bus = masterGain_ * busGains_[static_cast<uint32_t>(AudioBus::Music)];
    float gain = musicGain_ * bus;
    const float gainStep = (target * bus - gain) / static_cast<float>(frames);
    musicGain_ = target;
    constexpr float kFraction = 1.0f / 65536.0f;
    const int16_t* src = nullptr;
    uint32_t have = 0u, used = 0u;
    for (uint32_t f = 0u; f < frames; ++f)
    {
        for (; musicPhase_ >= 0x10000u; musicPhase_ -= 0x10000u)
        {
            if (used == have)
            {
                music_->Drop(used);
                used = 0u;
                have = music_->Peek(&src, MusicRing::kFrames);
                if (have == 0u)
                {
                    if (musicRunning_ && !music_->Ending())
                        BeginMusicGap();
                    return;
                }
            }
            musicPair_[0] = musicPair_[2];
            musicPair_[1] = musicPair_[3];
            musicPair_[2] = src[used * 2u];
            musicPair_[3] = src[used * 2u + 1u];
            ++used;
        }
        musicRunning_ = true;
        const float t = static_cast<float>(static_cast<int32_t>(musicPhase_)) * kFraction;
        gain += gainStep;
        accumLR[f * 2u] += (static_cast<float>(musicPair_[0]) + static_cast<float>(musicPair_[2] - musicPair_[0]) * t) * gain;
        accumLR[f * 2u + 1u] +=
            (static_cast<float>(musicPair_[1]) + static_cast<float>(musicPair_[3] - musicPair_[1]) * t) * gain;
        musicPhase_ += step;
    }
    music_->Drop(used);
    musicRunning_ = !musicDry_;
    if (musicRunning_)
        EndMusicGap(false);
}

void AudioMixer::MixPieceUnlocked(int16_t* dstLR, uint32_t frames)
{
    float accumLR[kMixPieceFrames * 2u];
    memset(accumLR, 0, static_cast<size_t>(frames) * 2u * sizeof(float));

    // 1. Music
    MixMusic(accumLR, frames);

    // 2. In-memory voices.
    for (uint32_t vi = 0; vi < kMaxAudioMixerVoices; ++vi)
    {
        VoiceSlot& v = voices_[vi];
        if (!v.active)
            continue;
        const uint32_t busIdx = static_cast<uint32_t>(v.bus);
        MixVoice(&v, accumLR, frames, masterGain_ * ((busIdx < 3u) ? busGains_[busIdx] : 1.0f));
    }

    // 3. Limit, clamp to [-32768, 32767] and update telemetry.
    limiterGain_ = LimitPeaks(accumLR, frames, limiterGain_);
    for (uint32_t f = 0; f < frames; ++f)
    {
        const float fL = accumLR[f * 2u + 0u];
        const float fR = accumLR[f * 2u + 1u];
        const int32_t iL = ClampI32(static_cast<int32_t>(fL >= 0.0f ? (fL + 0.5f) : (fL - 0.5f)), -32768, 32767);
        const int32_t iR = ClampI32(static_cast<int32_t>(fR >= 0.0f ? (fR + 0.5f) : (fR - 0.5f)), -32768, 32767);
        dstLR[f * 2u + 0u] = static_cast<int16_t>(iL);
        dstLR[f * 2u + 1u] = static_cast<int16_t>(iR);

        if (iL != 0 || iR != 0)
            ++telemetry_.nonSilentFrames;
        const int32_t absL = (iL < 0) ? -iL : iL;
        const int32_t absR = (iR < 0) ? -iR : iR;
        telemetry_.peakAbsSample = std::max(telemetry_.peakAbsSample, std::max(absL, absR));
    }
    telemetry_.totalFramesMixed += frames;
    telemetry_.activeVoiceCount = CountActiveVoicesUnlocked();
}

void UpdateVehicleEngineAudio(AudioMixer* mixer, VoiceId engineVoice, float rpm, float throttle,
                              float speedKmh, bool onRoad)
{
    if (!mixer || engineVoice <= 0)
        return;

    const float clampedPitch = ClampF(rpm / 2600.0f, 0.45f, 2.35f);
    const float th = ClampF(throttle, 0.0f, 1.0f);
    const float rpmNorm = ClampF((rpm - 1000.0f) / 6000.0f, 0.0f, 1.0f);
    const float spdNorm = ClampF(fabsf(speedKmh) / 140.0f, 0.0f, 1.0f);
    const float surfaceBoost = onRoad ? (0.04f * spdNorm) : (0.09f * spdNorm);
    const float targetGain = ClampF(0.42f + 0.38f * th + 0.14f * rpmNorm + surfaceBoost, 0.25f, 1.0f);

    mixer->SetVoicePitch(engineVoice, clampedPitch);
    mixer->SetVoiceGain(engineVoice, targetGain);
}

// ---------------------------------------------------------------------------------------------------------

VitaAudioDriver::~VitaAudioDriver()
{
    Shutdown();
}

#ifdef __vita__

int VitaAudioDriver::AudioThreadEntry(SceSize args, void* argp)
{
    if (args == sizeof(VitaAudioDriver*) && argp)
    {
        VitaAudioDriver* self = *static_cast<VitaAudioDriver* const*>(argp);
        if (self)
            self->AudioThreadLoop();
    }
    return sceKernelExitThread(0);
}

void VitaAudioDriver::AudioThreadLoop()
{
    static_assert((kVitaAudioBlockFrames % SCE_AUDIO_MIN_LEN) == 0u,
                  "sceAudioOut frame length must be a multiple of SCE_AUDIO_MIN_LEN (64)");

    uint32_t bufIdx = 0u;
    while (!stopRequested_.load(std::memory_order_acquire))
    {
        int16_t* pcmBlock = doubleBuffer_[bufIdx];
        if (mixer_)
            mixer_->MixStereoFrames(pcmBlock, kVitaAudioBlockFrames);
        else
            memset(pcmBlock, 0, sizeof(doubleBuffer_[bufIdx]));

        if (stopRequested_.load(std::memory_order_acquire))
            break;

        const int rc = sceAudioOutOutput(port_, pcmBlock);
        if (rc < 0)
        {
            lastSceError_.store(rc, std::memory_order_relaxed);
            // Avoid tight loop if sceAudioOutOutput fails immediately in a headless environment.
            sceKernelDelayThread(10667u);
        }
        bufIdx ^= 1u;
    }
}

#endif // __vita__

bool VitaAudioDriver::Init(AudioMixer* mixer)
{
    Shutdown();
    if (!mixer)
        return false;

    mixer_ = mixer;
    activeBufferIdx_ = 0u;
    stopRequested_.store(false, std::memory_order_release);
    portOpen_.store(false, std::memory_order_release);
    lastSceError_.store(0, std::memory_order_relaxed);
    memset(doubleBuffer_, 0, sizeof(doubleBuffer_));

#ifdef __vita__
    const int port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN,
                                         static_cast<int>(kVitaAudioBlockFrames),
                                         static_cast<int>(kAudioMixerSampleRate),
                                         SCE_AUDIO_OUT_MODE_STEREO);
    if (port < 0)
    {
        // Headless or audio-disabled environment: degrade cleanly without crashing.
        lastSceError_.store(port, std::memory_order_relaxed);
        port_ = -1;
        mixer_->SetPortOpen(false);
        initialized_ = true;
        return true;
    }

    port_ = port;
    int vol[2] = {SCE_AUDIO_VOLUME_0DB, SCE_AUDIO_VOLUME_0DB};
    const int volRc = sceAudioOutSetVolume(
        port_,
        static_cast<SceAudioOutChannelFlag>(SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH),
        vol);
    if (volRc < 0)
        lastSceError_.store(volRc, std::memory_order_relaxed);

    int prio = fuelgx::load_turn::LoadPriority(sceKernelGetThreadCurrentPriority()) - 8;
    if (prio < 64)
        prio = 64;
    threadId_ = sceKernelCreateThread("fuelgx_audio_out", &VitaAudioDriver::AudioThreadEntry,
                                      prio, 0x10000u, 0u, 0, nullptr);
    fuelgx::perf::PlaceWorker(threadId_, "mixer");
    if (threadId_ < 0)
    {
        lastSceError_.store(static_cast<int>(threadId_), std::memory_order_relaxed);
        threadId_ = -1;
        sceAudioOutReleasePort(port_);
        port_ = -1;
        mixer_->SetPortOpen(false);
        initialized_ = true;
        return true;
    }

    VitaAudioDriver* selfPtr = this;
    const int startRc = sceKernelStartThread(threadId_, sizeof(selfPtr), &selfPtr);
    if (startRc < 0)
    {
        lastSceError_.store(startRc, std::memory_order_relaxed);
        sceKernelDeleteThread(threadId_);
        threadId_ = -1;
        sceAudioOutReleasePort(port_);
        port_ = -1;
        mixer_->SetPortOpen(false);
        initialized_ = true;
        return true;
    }

    portOpen_.store(true, std::memory_order_release);
    mixer_->SetPortOpen(true);
    initialized_ = true;
    return true;
#else
    mixer_->SetPortOpen(false);
    initialized_ = true;
    return true;
#endif
}

void VitaAudioDriver::Shutdown()
{
    stopRequested_.store(true, std::memory_order_release);

#ifdef __vita__
    if (threadId_ >= 0)
    {
        sceKernelWaitThreadEnd(threadId_, nullptr, nullptr);
        sceKernelDeleteThread(threadId_);
        threadId_ = -1;
    }
    if (port_ >= 0)
    {
        sceAudioOutReleasePort(port_);
        port_ = -1;
    }
#endif

    portOpen_.store(false, std::memory_order_release);
    if (mixer_)
    {
        mixer_->SetPortOpen(false);
        mixer_ = nullptr;
    }
    initialized_ = false;
}

AudioTelemetry VitaAudioDriver::GetTelemetry() const
{
    if (!mixer_)
    {
        AudioTelemetry empty;
        empty.portOpen = portOpen_.load(std::memory_order_relaxed);
        return empty;
    }
    return mixer_->GetTelemetry();
}

void VitaAudioDriver::PumpHostFrames(int16_t* optionalCopyLR, uint32_t frames)
{
    if (!initialized_ || !mixer_ || portOpen_.load(std::memory_order_relaxed) || frames == 0u)
        return;

    uint32_t done = 0u;
    while (done < frames)
    {
        uint32_t chunk = frames - done;
        if (chunk > kVitaAudioBlockFrames)
            chunk = kVitaAudioBlockFrames;
        int16_t* buf = doubleBuffer_[activeBufferIdx_];
        mixer_->MixStereoFrames(buf, chunk);
        if (optionalCopyLR)
        {
            memcpy(optionalCopyLR + static_cast<size_t>(done) * 2u, buf,
                   static_cast<size_t>(chunk) * 2u * sizeof(int16_t));
        }
        activeBufferIdx_ ^= 1u;
        done += chunk;
    }
}

} // namespace fuelgx
