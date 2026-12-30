// tests/fuel_audio_test.cpp
//
// Host unit & integration test suite for Stage E4b (fuelgx/fuel_audio.h):
//   1. Synthetic portable tests (always executed):
//      - RIFF .wav parser & < 64 KiB disk-streamed WavStream (16-bit stereo PCM + trailing chunks, 8-bit PCM, 0x0069 Xbox IMA ADPCM)
//      - .DPC Sound_Z (0x329ECCE8) loader (inline main-block + +0x720 uncompressed & RS-compressed streaming bank + legacy .07 + RAM budget cap)
//      - Procedural 4-stroke engine loop generator, 16-voice + 1 BGM 48 kHz linear-interpolated AudioMixer,
//        UpdateVehicleEngineAudio RPM pitch sweep (6000 RPM vs 1200 RPM zero-crossing rate), looping, panning, bus gains, & VitaAudioDriver
//   2. Live retail asset verification when $FUEL_GAME_DIR or $HOME/Projects/fuel-game is present on disk
//      (exits 0 with "SKIPPED" if absent):
//      - All 13 MUSIC/*.wav headers + streaming & mixing MUSIC/MENU.wav and MUSIC/freeride.wav (< 64 KiB stream RAM)
//      - DATAS/VEH.DPC (64 Sound_Z clips + 6 MiB Vita budget test) and DATAS/SHARED.DPC (12 Sound_Z clips) loading & mixing
//
// Strictly zero retail bytes, strings, or extracted assets are embedded in this file.

#include "test_tmp.h"
#include "fuelgx/fuel_audio.h"
#include "fuelgx/dpc_mesh.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace
{

using namespace fuelgx;

constexpr float kPi = 3.14159265358979323846f;

int g_checks = 0;
int g_failures = 0;

#define CHECK(cond, ...)                                                               \
    do                                                                                 \
    {                                                                                  \
        ++g_checks;                                                                    \
        if (!(cond))                                                                   \
        {                                                                              \
            fprintf(stderr, "FAIL [%s:%d]: ", __FILE__, __LINE__);                     \
            fprintf(stderr, __VA_ARGS__);                                              \
            fprintf(stderr, "\n");                                                     \
            ++g_failures;                                                              \
        }                                                                              \
    } while (0)

bool FileExists(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool DirExists(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool WriteBinaryFile(const std::string& path, const std::vector<uint8_t>& bytes)
{
    FILE* f = fopen(path.c_str(), "wb");
    if (!f)
        return false;
    const size_t wr = bytes.empty() ? 0u : fwrite(bytes.data(), 1u, bytes.size(), f);
    fclose(f);
    return wr == bytes.size();
}

void AppendFourCC(std::vector<uint8_t>* buf, const char fourcc[4])
{
    buf->insert(buf->end(), reinterpret_cast<const uint8_t*>(fourcc), reinterpret_cast<const uint8_t*>(fourcc) + 4);
}

void AppendLe16(std::vector<uint8_t>* buf, uint16_t v)
{
    buf->push_back(static_cast<uint8_t>(v & 0xFFu));
    buf->push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

void AppendLeI16(std::vector<uint8_t>* buf, int16_t v)
{
    AppendLe16(buf, static_cast<uint16_t>(v));
}

void AppendLe32(std::vector<uint8_t>* buf, uint32_t v)
{
    buf->push_back(static_cast<uint8_t>(v & 0xFFu));
    buf->push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf->push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    buf->push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

void WriteLe32At(std::vector<uint8_t>* buf, size_t offset, uint32_t v)
{
    (*buf)[offset + 0u] = static_cast<uint8_t>(v & 0xFFu);
    (*buf)[offset + 1u] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    (*buf)[offset + 2u] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    (*buf)[offset + 3u] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

// Encodes any raw buffer as a valid literal-only UnPack_Z::DecodeRS stream (<unpackedSize, packedSize> + 30-literal groups;
// low 2 bits of each big-endian 32-bit flag word encode window shift, upper 30 bits are token flags).
std::vector<uint8_t> EncodeLiteralRsStream(const std::vector<uint8_t>& raw)
{
    std::vector<uint8_t> out;
    AppendLe32(&out, static_cast<uint32_t>(raw.size()));
    AppendLe32(&out, 0u); // patched below

    size_t pos = 0u;
    while (pos < raw.size())
    {
        // Big-endian 32-bit flag word = 0x00000000 -> up to 30 literal bytes follow.
        out.push_back(0x00u);
        out.push_back(0x00u);
        out.push_back(0x00u);
        out.push_back(0x00u);
        const size_t chunk = std::min<size_t>(30u, raw.size() - pos);
        out.insert(out.end(), raw.begin() + static_cast<ptrdiff_t>(pos),
                   raw.begin() + static_cast<ptrdiff_t>(pos + chunk));
        pos += chunk;
    }
    WriteLe32At(&out, 4u, static_cast<uint32_t>(out.size()));
    return out;
}

uint32_t CountZeroCrossingsLeft(const int16_t* stereoLR, uint32_t frames, uint32_t startFrame = 0u)
{
    if (frames <= startFrame + 1u)
        return 0u;
    uint32_t crossings = 0u;
    int16_t prev = stereoLR[startFrame * 2u];
    for (uint32_t f = startFrame + 1u; f < frames; ++f)
    {
        const int16_t cur = stereoLR[f * 2u];
        if ((prev < 0 && cur >= 0) || (prev >= 0 && cur < 0))
            ++crossings;
        prev = cur;
    }
    return crossings;
}

double ComputeRmsLeft(const int16_t* stereoLR, uint32_t frames, uint32_t startFrame = 0u)
{
    if (frames <= startFrame)
        return 0.0;
    double sumSq = 0.0;
    const uint32_t count = frames - startFrame;
    for (uint32_t f = startFrame; f < frames; ++f)
    {
        const double s = static_cast<double>(stereoLR[f * 2u]);
        sumSq += s * s;
    }
    return sqrt(sumSq / static_cast<double>(count));
}

// ---------------------------------------------------------------------------------------------------------
// 1. Synthetic RIFF .wav Tests
// ---------------------------------------------------------------------------------------------------------
void TestSyntheticWav()
{
    // A. 16-bit stereo 32000 Hz PCM .wav with trailing cue / LIST / acid / bmpi / bmpm poison chunks.
    constexpr uint32_t kSampleRate = 32000u;
    constexpr uint32_t kFrames = 1200u;
    std::vector<uint8_t> wav;
    AppendFourCC(&wav, "RIFF");
    AppendLe32(&wav, 0u);
    AppendFourCC(&wav, "WAVE");

    // 'fmt ' chunk (16 bytes)
    AppendFourCC(&wav, "fmt ");
    AppendLe32(&wav, 16u);
    AppendLe16(&wav, kWavFormatPcm);
    AppendLe16(&wav, 2u);
    AppendLe32(&wav, kSampleRate);
    AppendLe32(&wav, kSampleRate * 4u);
    AppendLe16(&wav, 4u);
    AppendLe16(&wav, 16u);

    // 'data' chunk
    AppendFourCC(&wav, "data");
    AppendLe32(&wav, kFrames * 4u);
    std::vector<int16_t> expectedLR(kFrames * 2u);
    for (uint32_t i = 0; i < kFrames; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const int16_t sL = static_cast<int16_t>(12000.0f * sinf(2.0f * kPi * 400.0f * t));
        const int16_t sR = static_cast<int16_t>(9000.0f * cosf(2.0f * kPi * 400.0f * t));
        expectedLR[i * 2u + 0u] = sL;
        expectedLR[i * 2u + 1u] = sR;
        AppendLeI16(&wav, sL);
        AppendLeI16(&wav, sR);
    }

    // Trailing metadata chunks filled with +/-32000 poison values that MUST NOT be played.
    const char* trailingTags[] = {"acid", "cue ", "LIST", "bmpi", "bmpm"};
    for (size_t ti = 0; ti < 5u; ++ti)
    {
        AppendFourCC(&wav, trailingTags[ti]);
        AppendLe32(&wav, 36u);
        for (int k = 0; k < 18; ++k)
            AppendLeI16(&wav, 32000);
    }
    WriteLe32At(&wav, 4u, static_cast<uint32_t>(wav.size() - 8u));

    const std::string tmpWavPath = fuelgx::test::TmpFile("fuelgx_syn_controllertest.wav");
    CHECK(WriteBinaryFile(tmpWavPath, wav), "write synthetic wav failed");

    WavHeaderInfo info;
    CHECK(ParseWavHeader(wav.data(), wav.size(), &info), "ParseWavHeader memory failed");
    CHECK(info.valid && info.formatTag == kWavFormatPcm && info.channels == 2u &&
              info.sampleRate == 32000u && info.bitsPerSample == 16u && info.blockAlign == 4u &&
              info.totalFrames == kFrames,
          "ParseWavHeader metadata mismatch");

    WavHeaderInfo fileInfo;
    CHECK(ParseWavHeaderFromFile(tmpWavPath.c_str(), &fileInfo), "ParseWavHeaderFromFile failed");
    CHECK(fileInfo.dataOffset == info.dataOffset && fileInfo.dataBytes == kFrames * 4u &&
              fileInfo.totalFrames == kFrames,
          "ParseWavHeaderFromFile trailing chunk isolation failed");

    // Stream with small 1024-byte disk buffer across 2.5 loops and verify sample-exact seamless wraparound.
    WavStream stream;
    CHECK(stream.Open(tmpWavPath.c_str(), true, 1024u), "WavStream::Open failed");
    CHECK(stream.HeapBytesUsed() < 64u * 1024u, "WavStream heap=%zu >= 64 KiB", stream.HeapBytesUsed());

    const uint32_t readTotal = kFrames * 2u + 350u;
    std::vector<int16_t> outLR(readTotal * 2u, 0);
    uint32_t cursor = 0u;
    while (cursor < readTotal)
    {
        const uint32_t step = std::min<uint32_t>(257u, readTotal - cursor);
        const uint32_t got = stream.ReadStereoFrames(outLR.data() + static_cast<size_t>(cursor) * 2u, step);
        CHECK(got == step, "WavStream looping short read (%u != %u)", got, step);
        if (got == 0u)
            break;
        cursor += got;
    }
    CHECK(stream.LoopCount() == 2u, "expected 2 loop wraparounds, got %u", stream.LoopCount());

    bool exactMatch = true;
    for (uint32_t i = 0; i < readTotal; ++i)
    {
        const uint32_t srcIdx = i % kFrames;
        if (outLR[i * 2u + 0u] != expectedLR[srcIdx * 2u + 0u] ||
            outLR[i * 2u + 1u] != expectedLR[srcIdx * 2u + 1u])
        {
            exactMatch = false;
            break;
        }
    }
    CHECK(exactMatch, "WavStream looped samples did not match expected PCM or leaked trailing chunks");
    stream.Close();
    unlink(tmpWavPath.c_str());

    // B. 8-bit unsigned mono PCM .wav + non-looping EOF check.
    std::vector<uint8_t> wav8;
    AppendFourCC(&wav8, "RIFF");
    AppendLe32(&wav8, 36u + 4u);
    AppendFourCC(&wav8, "WAVE");
    AppendFourCC(&wav8, "fmt ");
    AppendLe32(&wav8, 16u);
    AppendLe16(&wav8, kWavFormatPcm);
    AppendLe16(&wav8, 1u);
    AppendLe32(&wav8, 22050u);
    AppendLe32(&wav8, 22050u);
    AppendLe16(&wav8, 1u);
    AppendLe16(&wav8, 8u);
    AppendFourCC(&wav8, "data");
    AppendLe32(&wav8, 4u);
    wav8.push_back(128u); // 0
    wav8.push_back(255u); // +32512
    wav8.push_back(0u);   // -32768
    wav8.push_back(192u); // +16384

    WavStream s8;
    CHECK(s8.OpenMemory(wav8.data(), wav8.size(), false), "WavStream 8-bit OpenMemory failed");
    int16_t s8Out[12] = {};
    const uint32_t got8 = s8.ReadStereoFrames(s8Out, 6u);
    CHECK(got8 == 4u && s8.IsFinished(), "8-bit non-looping stream expected 4 frames, got %u", got8);
    CHECK(s8Out[0] == 0 && s8Out[1] == 0 &&
              s8Out[2] == 32512 && s8Out[3] == 32512 &&
              s8Out[4] == -32768 && s8Out[5] == -32768 &&
              s8Out[6] == 16384 && s8Out[7] == 16384,
          "8-bit unsigned -> 16-bit stereo expansion mismatch");

    // C. Xbox IMA ADPCM (0x0069) mono .wav stream test.
    int16_t srcAdpcmPcm[128] = {};
    for (int i = 0; i < 128; ++i)
        srcAdpcmPcm[i] = static_cast<int16_t>(14000.0f * sinf(2.0f * kPi * static_cast<float>(i) / 32.0f));
    uint8_t blk0[36] = {};
    uint8_t blk1[36] = {};
    int stepState = 44;
    EncodeXboxImaAdpcmMonoBlock(srcAdpcmPcm + 0, blk0, &stepState);
    EncodeXboxImaAdpcmMonoBlock(srcAdpcmPcm + 64, blk1, &stepState);

    std::vector<uint8_t> wavAdpcm;
    AppendFourCC(&wavAdpcm, "RIFF");
    AppendLe32(&wavAdpcm, 0u);
    AppendFourCC(&wavAdpcm, "WAVE");
    AppendFourCC(&wavAdpcm, "fmt ");
    AppendLe32(&wavAdpcm, 20u);
    AppendLe16(&wavAdpcm, kWavFormatXboxAdpcm);
    AppendLe16(&wavAdpcm, 1u);
    AppendLe32(&wavAdpcm, 28000u);
    AppendLe32(&wavAdpcm, (28000u * 36u) / 64u);
    AppendLe16(&wavAdpcm, 36u);
    AppendLe16(&wavAdpcm, 4u);
    AppendLe16(&wavAdpcm, 2u);
    AppendLe16(&wavAdpcm, 64u);
    AppendFourCC(&wavAdpcm, "data");
    AppendLe32(&wavAdpcm, 72u);
    wavAdpcm.insert(wavAdpcm.end(), blk0, blk0 + 36);
    wavAdpcm.insert(wavAdpcm.end(), blk1, blk1 + 36);
    WriteLe32At(&wavAdpcm, 4u, static_cast<uint32_t>(wavAdpcm.size() - 8u));

    WavStream sAdpcm;
    CHECK(sAdpcm.OpenMemory(wavAdpcm.data(), wavAdpcm.size(), false), "WavStream 0x0069 OpenMemory failed");
    CHECK(sAdpcm.Info().totalFrames == 128u, "WavStream 0x0069 totalFrames=%u", sAdpcm.Info().totalFrames);
    int16_t decAdpcm[128] = {};
    CHECK(sAdpcm.ReadFrames(decAdpcm, 128u) == 128u, "WavStream 0x0069 ReadFrames failed");
    double errSq = 0.0;
    for (int i = 0; i < 128; ++i)
    {
        const double d = static_cast<double>(decAdpcm[i]) - static_cast<double>(srcAdpcmPcm[i]);
        errSq += d * d;
    }
    const double adpcmRmsErr = sqrt(errSq / 128.0);
    CHECK(adpcmRmsErr < 1800.0, "WavStream 0x0069 RMS error too high: %.2f", adpcmRmsErr);
}

void AppendDpcRecord(std::vector<uint8_t>* dst, uint32_t classCrc, uint32_t linkId,
                     const std::vector<uint8_t>& hdr, const std::vector<uint8_t>& rawOrCompressedBody,
                     uint32_t unpackedSize, bool isCompressed)
{
    const uint32_t hsz = static_cast<uint32_t>(hdr.size());
    const uint32_t bsz = static_cast<uint32_t>(rawOrCompressedBody.size());
    AppendLe32(dst, hsz + bsz);
    AppendLe32(dst, hsz);
    AppendLe32(dst, unpackedSize);
    AppendLe32(dst, isCompressed ? bsz : 0u);
    AppendLe32(dst, classCrc);
    AppendLe32(dst, linkId);
    dst->insert(dst->end(), hdr.begin(), hdr.end());
    dst->insert(dst->end(), rawOrCompressedBody.begin(), rawOrCompressedBody.end());
}

std::vector<uint8_t> MakeSoundZHeader14(uint32_t nameCrc, uint32_t sampleRate, uint32_t dataSize, uint16_t flags)
{
    std::vector<uint8_t> h;
    AppendLe32(&h, nameCrc);
    AppendLe32(&h, sampleRate);
    AppendLe32(&h, dataSize);
    AppendLe16(&h, flags);
    return h;
}

void TestSyntheticDpcSoundZ()
{
    CHECK(DpcNameId("Sound_Z") == kClassCrcSoundZ, "Sound_Z class CRC mismatch");

    // Clip 1: Inline 16-bit looping mono (flags = 0x03), 600 samples @ 44100 Hz.
    std::vector<uint8_t> pcm1;
    for (int i = 0; i < 600; ++i)
        AppendLeI16(&pcm1, static_cast<int16_t>(10000.0f * sinf(2.0f * kPi * static_cast<float>(i) / 50.0f)));
    const std::vector<uint8_t> hdr1 =
        MakeSoundZHeader14(DpcNameId("SYN_ENGINE_LOOP"), 44100u, static_cast<uint32_t>(pcm1.size()),
                           static_cast<uint16_t>(kSoundZFlag16Bit | kSoundZFlagLooping));

    // Clip 2: +0x720 streamed RS-compressed 16-bit one-shot mono (flags = 0x01), 400 samples @ 22050 Hz.
    std::vector<uint8_t> pcm2;
    for (int i = 0; i < 400; ++i)
        AppendLeI16(&pcm2, static_cast<int16_t>((i % 40 - 20) * 700));
    const std::vector<uint8_t> rs2 = EncodeLiteralRsStream(pcm2);
    const std::vector<uint8_t> hdr2 =
        MakeSoundZHeader14(DpcNameId("SYN_HORN_RS"), 22050u, static_cast<uint32_t>(pcm2.size()), kSoundZFlag16Bit);

    // Clip 3: +0x720 streamed raw uncompressed 16-bit stereo one-shot (flags = 0x05), 300 stereo frames @ 48000 Hz.
    std::vector<uint8_t> pcm3;
    for (int i = 0; i < 300; ++i)
    {
        AppendLeI16(&pcm3, static_cast<int16_t>(i * 50));
        AppendLeI16(&pcm3, static_cast<int16_t>(-i * 50));
    }
    const std::vector<uint8_t> hdr3 =
        MakeSoundZHeader14(DpcNameId("SYN_IMPACT_STEREO"), 48000u, static_cast<uint32_t>(pcm3.size()),
                           static_cast<uint16_t>(kSoundZFlag16Bit | kSoundZFlagStereo));

    // Build main block (3 Sound_Z objects: clip 1 inline, clip 2 & 3 header-only linked to +0x720 stream bank).
    std::vector<uint8_t> mainBlock;
    const std::vector<uint8_t> emptyBody;
    AppendDpcRecord(&mainBlock, kClassCrcSoundZ, 0x1001u, hdr1, pcm1, static_cast<uint32_t>(pcm1.size()), false);
    AppendDpcRecord(&mainBlock, kClassCrcSoundZ, 0x1002u, hdr2, emptyBody, 0u, false);
    AppendDpcRecord(&mainBlock, kClassCrcSoundZ, 0x1003u, hdr3, emptyBody, 0u, false);
    const uint32_t rawBlockBytes = static_cast<uint32_t>(mainBlock.size());
    const size_t paddedBlockBytes = (mainBlock.size() + 0x7FFu) & ~static_cast<size_t>(0x7FFu);
    mainBlock.resize(paddedBlockBytes, 0u);

    // Stream header starts at sector 1 (0x800) + mainBlock sectors, plus 1 stream index sector.
    const uint32_t streamStartSector = 1u + static_cast<uint32_t>(paddedBlockBytes / 0x800u);
    const uint32_t streamIndexSectors = 1u;

    std::vector<uint8_t> dpc(0x800u, 0u);
    const char* synVer = "v1.00.00.09 - Synthetic Stage E4b Audio Test";
    memcpy(dpc.data(), synVer, strlen(synVer));
    WriteLe32At(&dpc, 0x104u, 1u); // blockCount = 1
    WriteLe32At(&dpc, 0x120u + 0x00u, 3u); // objCount = 3
    WriteLe32At(&dpc, 0x120u + 0x04u, rawBlockBytes);
    WriteLe32At(&dpc, 0x120u + 0x08u, rawBlockBytes);
    WriteLe32At(&dpc, 0x720u, streamIndexSectors);
    WriteLe32At(&dpc, 0x724u, streamStartSector);

    dpc.insert(dpc.end(), mainBlock.begin(), mainBlock.end());
    // 1 empty stream index sector (0x800 bytes)
    dpc.resize(dpc.size() + 0x800u, 0u);

    // Streamed record for linkId 0x1002 (RS-compressed, headerSize == 0, 0x800-aligned)
    std::vector<uint8_t> srec2;
    AppendDpcRecord(&srec2, kClassCrcSoundZ, 0x1002u, emptyBody, rs2, static_cast<uint32_t>(pcm2.size()), true);
    srec2.resize((srec2.size() + 0x7FFu) & ~static_cast<size_t>(0x7FFu), 0u);
    dpc.insert(dpc.end(), srec2.begin(), srec2.end());

    // Streamed record for linkId 0x1003 (uncompressed, headerSize == 0, 0x800-aligned)
    std::vector<uint8_t> srec3;
    AppendDpcRecord(&srec3, kClassCrcSoundZ, 0x1003u, emptyBody, pcm3, static_cast<uint32_t>(pcm3.size()), false);
    srec3.resize((srec3.size() + 0x7FFu) & ~static_cast<size_t>(0x7FFu), 0u);
    dpc.insert(dpc.end(), srec3.begin(), srec3.end());

    DpcSoundBank memBank;
    CHECK(LoadDpcSoundsFromMemory(dpc.data(), dpc.size(), &memBank, 0u), "LoadDpcSoundsFromMemory failed");
    CHECK(memBank.clips.size() == 3u && memBank.loadedClipCount == 3u, "expected 3 loaded Sound_Z clips");

    const DpcSoundClip* c1 = memBank.FindByLinkId(0x1001u);
    const DpcSoundClip* c2 = memBank.FindByLinkId(0x1002u);
    const DpcSoundClip* c3 = memBank.FindByLinkId(0x1003u);
    CHECK(c1 && c1->pcmLoaded && c1->looping && c1->channels == 1u && c1->frameCount == 600u && !c1->wasStreamed,
          "inline Sound_Z clip 1 mismatch");
    CHECK(c2 && c2->pcmLoaded && !c2->looping && c2->wasStreamed && c2->wasRsCompressed && c2->frameCount == 400u,
          "+0x720 RS-compressed Sound_Z clip 2 mismatch");
    CHECK(c3 && c3->pcmLoaded && c3->channels == 2u && c3->wasStreamed && !c3->wasRsCompressed && c3->frameCount == 300u,
          "+0x720 uncompressed stereo Sound_Z clip 3 mismatch");
    if (c2 && c2->samples.size() > 10u)
    {
        CHECK(c2->samples[10] == static_cast<int16_t>((10 - 20) * 700), "RS-decoded sample mismatch");
    }
    if (c3 && c3->samples.size() > 41u)
    {
        CHECK(c3->samples[20 * 2 + 0] == 1000 && c3->samples[20 * 2 + 1] == -1000, "stereo streamed sample mismatch");
    }

    // File loader + strict RAM budget cap test (allow only 2200 bytes -> looping clip 1 [1200B] + compact clip 2 [800B] fit, clip 3 [1200B] skipped).
    const std::string tmpDpcPath = fuelgx::test::TmpFile("fuelgx_syn_sounds.dpc");
    CHECK(WriteBinaryFile(tmpDpcPath, dpc), "write synthetic dpc failed");

    DpcSoundBank cappedBank;
    CHECK(LoadDpcSoundsFromFile(tmpDpcPath.c_str(), &cappedBank, 2200u), "LoadDpcSoundsFromFile(capped) failed");
    CHECK(cappedBank.clips.size() == 3u && cappedBank.loadedClipCount == 2u && cappedBank.budgetSkippedClips == 1u &&
              cappedBank.totalPcmBytes <= 2200u,
          "budget cap failed (loaded=%u skipped=%u bytes=%zu)",
          cappedBank.loadedClipCount, cappedBank.budgetSkippedClips, cappedBank.totalPcmBytes);
    CHECK(SelectVehicleEngineClip(cappedBank) != nullptr && SelectVehicleEngineClip(cappedBank)->looping,
          "SelectVehicleEngineClip failed on budgeted bank");
    CHECK(SelectVehicleSfxClip(cappedBank) != nullptr && !SelectVehicleSfxClip(cappedBank)->looping,
          "SelectVehicleSfxClip failed on budgeted bank");
    unlink(tmpDpcPath.c_str());
}

// ---------------------------------------------------------------------------------------------------------
// 4. Mixer, Resampling, RPM Pitch Sweep, Looping, Panning, Procedural Engine, & VitaAudioDriver Tests
// ---------------------------------------------------------------------------------------------------------
void TestMixerAndVehicleEngineAudio()
{
    // A. Procedural 4-stroke engine clip seamless loop & spectrum check.
    DpcSoundClip procEngine;
    CHECK(BuildProceduralEngineClip(&procEngine, 44100u, 2600.0f), "BuildProceduralEngineClip failed");
    CHECK(procEngine.pcmLoaded && procEngine.looping && procEngine.channels == 1u && procEngine.frameCount >= 10000u,
          "procedural engine clip metadata invalid");

    int32_t maxSample = 0;
    int32_t maxInteriorStep = 0;
    for (uint32_t i = 0; i < procEngine.frameCount; ++i)
    {
        const int32_t a = abs(static_cast<int32_t>(procEngine.samples[i]));
        if (a > maxSample)
            maxSample = a;
        if (i > 0u)
        {
            const int32_t step = abs(static_cast<int32_t>(procEngine.samples[i]) -
                                     static_cast<int32_t>(procEngine.samples[i - 1u]));
            if (step > maxInteriorStep)
                maxInteriorStep = step;
        }
    }
    const int32_t wrapStep = abs(static_cast<int32_t>(procEngine.samples[0]) -
                                 static_cast<int32_t>(procEngine.samples[procEngine.frameCount - 1u]));
    CHECK(maxSample >= 8000 && maxSample <= 30500, "procedural engine peak out of range: %d", maxSample);
    CHECK(wrapStep <= maxInteriorStep + 4,
          "procedural engine loop seam discontinuity (wrapStep=%d > maxInteriorStep=%d)", wrapStep, maxInteriorStep);

    // B. Vehicle RPM Pitch Sweep: verify higher zero-crossing rate at 6000 RPM than 1200 RPM.
    AudioMixer mixer;
    const VoiceId engVoice = mixer.PlayClip(procEngine, AudioBus::Sfx, 0.8f, 1.0f, 0.0f);
    CHECK(engVoice != kInvalidVoiceId && mixer.IsVoiceActive(engVoice), "PlayClip(procEngine) failed");

    constexpr uint32_t kSweepFrames = 9600u; // 200 ms @ 48000 Hz
    std::vector<int16_t> pcm1200(kSweepFrames * 2u, 0);
    std::vector<int16_t> pcm6000(kSweepFrames * 2u, 0);

    UpdateVehicleEngineAudio(&mixer, engVoice, 1200.0f, 0.20f, 25.0f, true);
    CHECK(fabsf(mixer.GetVoicePitch(engVoice) - (1200.0f / 2600.0f)) < 1e-4f, "1200 RPM pitch mismatch");
    mixer.MixStereoFrames(pcm1200.data(), kSweepFrames);

    UpdateVehicleEngineAudio(&mixer, engVoice, 6000.0f, 1.00f, 135.0f, false);
    CHECK(fabsf(mixer.GetVoicePitch(engVoice) - (6000.0f / 2600.0f)) < 1e-4f, "6000 RPM pitch mismatch");
    mixer.MixStereoFrames(pcm6000.data(), kSweepFrames);

    // Measure after the 64-frame micro-ramp window.
    const uint32_t zcr1200 = CountZeroCrossingsLeft(pcm1200.data(), kSweepFrames, 128u);
    const uint32_t zcr6000 = CountZeroCrossingsLeft(pcm6000.data(), kSweepFrames, 128u);
    const double rms1200 = ComputeRmsLeft(pcm1200.data(), kSweepFrames, 128u);
    const double rms6000 = ComputeRmsLeft(pcm6000.data(), kSweepFrames, 128u);

    CHECK(zcr1200 > 10u && zcr6000 > zcr1200 * 3u,
          "expected 6000 RPM zero-crossings (%u) >> 1200 RPM (%u)", zcr6000, zcr1200);
    CHECK(rms6000 > rms1200, "expected full-throttle 6000 RPM RMS (%.1f) > 1200 RPM RMS (%.1f)", rms6000, rms1200);

    // Verify RPM pitch clamping [0.45..2.35].
    UpdateVehicleEngineAudio(&mixer, engVoice, 300.0f, 0.0f, 0.0f, true);
    CHECK(fabsf(mixer.GetVoicePitch(engVoice) - 0.45f) < 1e-4f, "low RPM pitch clamp failed");
    UpdateVehicleEngineAudio(&mixer, engVoice, 9500.0f, 1.0f, 200.0f, true);
    CHECK(fabsf(mixer.GetVoicePitch(engVoice) - 2.35f) < 1e-4f, "high RPM pitch clamp failed");

    // C. Fractional linear resampling (24000 Hz -> 48000 Hz = exact 0.5 midpoint interpolation).
    mixer.Reset();
    const int16_t ramp24k[4] = {0, 10000, 20000, 30000};
    const VoiceId resVoice = mixer.PlayPcm(ramp24k, 4u, 1u, 24000u, false, AudioBus::Sfx, 1.0f, 1.0f, 0.0f);
    CHECK(resVoice != kInvalidVoiceId, "PlayPcm 24k failed");
    int16_t resOut[12 * 2] = {};
    mixer.MixStereoFrames(resOut, 12u);
    CHECK(resOut[0] == 0 && resOut[2] == 5000 && resOut[4] == 10000 && resOut[6] == 15000 &&
              resOut[8] == 20000 && resOut[10] == 25000,
          "24k->48k linear interpolation mismatch (%d, %d, %d, %d, %d, %d)",
          resOut[0], resOut[2], resOut[4], resOut[6], resOut[8], resOut[10]);
    CHECK(!mixer.IsVoiceActive(resVoice), "non-looping 4-frame clip should finish within 12 output frames");

    // D. Panning (-1.0 hard left, +1.0 hard right, 0.0 center) & saturation clamping with 16 voices.
    mixer.Reset();
    std::vector<int16_t> dcTone(512u, 12000);
    const VoiceId leftV = mixer.PlayPcm(dcTone.data(), 512u, 1u, 48000u, true, AudioBus::Sfx, 1.0f, 1.0f, -1.0f);
    int16_t panBuf[128 * 2] = {};
    mixer.MixStereoFrames(panBuf, 128u);
    CHECK(panBuf[100 * 2 + 0] == 12000 && panBuf[100 * 2 + 1] == 0, "hard-left pan failed (%d, %d)",
          panBuf[100 * 2 + 0], panBuf[100 * 2 + 1]);

    CHECK(mixer.SetVoicePan(leftV, 1.0f), "SetVoicePan(+1) failed");
    mixer.MixStereoFrames(panBuf, 128u);
    CHECK(panBuf[100 * 2 + 0] == 0 && panBuf[100 * 2 + 1] == 12000, "hard-right pan failed (%d, %d)",
          panBuf[100 * 2 + 0], panBuf[100 * 2 + 1]);

    // Fill all voices at high gain to verify the limiter & VitaAudioDriver host pumping.
    mixer.Reset();
    std::vector<int16_t> loudAlt(256u);
    for (size_t i = 0; i < loudAlt.size(); ++i)
        loudAlt[i] = (i & 1u) ? -25000 : 25000;
    for (uint32_t v = 0; v < kMaxAudioMixerVoices; ++v)
    {
        const VoiceId id = mixer.PlayPcm(loudAlt.data(), 256u, 1u, 48000u, true, AudioBus::Sfx, 1.0f, 1.0f, 0.0f);
        CHECK(id != kInvalidVoiceId, "voice allocation failed at slot %u", v);
    }

    VitaAudioDriver driver;
    CHECK(driver.Init(&mixer), "VitaAudioDriver::Init failed");
    std::vector<int16_t> pumped(kVitaAudioBlockFrames * 2u, 0);
    driver.PumpHostFrames(pumped.data(), kVitaAudioBlockFrames);
    const AudioTelemetry tel = driver.GetTelemetry();
    CHECK(tel.totalFramesMixed == kVitaAudioBlockFrames && tel.nonSilentFrames == kVitaAudioBlockFrames &&
              tel.peakAbsSample >= 32600 && tel.peakAbsSample <= 32767 && tel.activeVoiceCount == kMaxAudioMixerVoices && !tel.portOpen,
          "VitaAudioDriver telemetry mismatch (frames=%llu nonSilent=%llu peak=%d voices=%u)",
          static_cast<unsigned long long>(tel.totalFramesMixed),
          static_cast<unsigned long long>(tel.nonSilentFrames),
          tel.peakAbsSample, tel.activeVoiceCount);
    driver.Shutdown();
}

// ---------------------------------------------------------------------------------------------------------
// 5. Live Retail Asset Verification (Executed when $FUEL_GAME_DIR or ~/Projects/fuel-game exists)
// ---------------------------------------------------------------------------------------------------------
bool HasWavSuffixCaseInsensitive(const std::string& name)
{
    if (name.size() < 5u)
        return false;
    const size_t n = name.size();
    return name[n - 4u] == '.' &&
           (name[n - 3u] == 'w' || name[n - 3u] == 'W') &&
           (name[n - 2u] == 'a' || name[n - 2u] == 'A') &&
           (name[n - 1u] == 'v' || name[n - 1u] == 'V');
}

// ADPCM voices, voice changes in a batch, and loud passages.
void TestMixerSampleFormatsAndLimiter()
{
    // 1000 samples, no whole number of ADPCM blocks, five whole waves: a loop without a seam
    constexpr uint32_t kFrames = 1000u;
    std::vector<int16_t> pcm(kFrames);
    for (uint32_t i = 0u; i < kFrames; ++i)
        pcm[i] = static_cast<int16_t>(9000.0f * sinf(2.0f * kPi * static_cast<float>(i) / 200.0f));
    const uint32_t blocks = (kFrames + kXboxAdpcmSamplesPerBlock - 1u) / kXboxAdpcmSamplesPerBlock;
    std::vector<uint8_t> adpcm(blocks * kXboxAdpcmMonoBlockBytes);
    int step = 0;
    for (uint32_t b = 0u; b < blocks; ++b)
    {
        int16_t in[kXboxAdpcmSamplesPerBlock];
        for (uint32_t i = 0u; i < kXboxAdpcmSamplesPerBlock; ++i)
            in[i] = pcm[std::min(b * kXboxAdpcmSamplesPerBlock + i, kFrames - 1u)];
        EncodeXboxImaAdpcmMonoBlock(in, adpcm.data() + b * kXboxAdpcmMonoBlockBytes, &step);
    }

    AudioMixer a, b;
    int16_t outA[512 * 2], outB[512 * 2];
    VoiceId voiceA, voiceB;
    {
        AudioMixer::Batch batchA(&a);
        AudioMixer::Batch batchB(&b);
        voiceA = batchA.Play(pcm.data(), nullptr, kFrames, 44100u, true, 0.5f, 1.31f, 0.0f);
        voiceB = batchB.Play(nullptr, adpcm.data(), kFrames, 44100u, true, 0.5f, 1.31f, 0.0f);
        CHECK(batchA.Playing(voiceA) && batchB.Playing(voiceB), "a voice started in a batch must play");
    }
    double signal = 0.0, noise = 0.0;
    for (int block = 0; block < 20; ++block)
    {
        a.MixStereoFrames(outA, 512u);
        b.MixStereoFrames(outB, 512u);
        for (int i = 0; i < 512; ++i)
        {
            signal += static_cast<double>(outA[i * 2]) * outA[i * 2];
            noise += static_cast<double>(outA[i * 2] - outB[i * 2]) * (outA[i * 2] - outB[i * 2]);
        }
    }
    CHECK(signal > 1000.0 * noise, "ADPCM and PCM voice must sound the same over many loops (%.1f dB)",
          10.0 * log10(signal / (noise + 1.0)));
    {
        AudioMixer::Batch batch(&a);
        batch.Stop(voiceA);
        CHECK(!batch.Playing(voiceA), "a voice stopped in a batch must be gone");
    }

    // Three times too loud: turned down, not cut off, and at full volume again afterwards
    AudioMixer loud;
    const VoiceId loudVoice = loud.PlayPcm(pcm.data(), kFrames, 1u, 48000u, true, AudioBus::Sfx, 3.9f, 1.0f, 0.0f);
    const VoiceId more = loud.PlayPcm(pcm.data(), kFrames, 1u, 48000u, true, AudioBus::Sfx, 3.9f, 1.0f, 0.0f);
    uint32_t cut = 0u;
    int peak = 0;
    for (int block = 0; block < 40; ++block)
    {
        loud.MixStereoFrames(outA, 512u);
        for (int i = 0; block > 0 && i < 1024; ++i)
        {
            cut += std::abs(static_cast<int>(outA[i])) >= 32767 ? 1u : 0u;
            peak = std::max(peak, std::abs(static_cast<int>(outA[i])));
        }
    }
    CHECK(cut < 200u && peak > 30000, "limiter: %u of 39936 samples cut, peak %d", cut, peak);
    loud.StopVoice(more);
    loud.SetVoiceGain(loudVoice, 1.0f);
    for (int block = 0; block < 40; ++block)
        loud.MixStereoFrames(outA, 512u);
    peak = 0;
    for (int i = 0; i < 1024; ++i)
        peak = std::max(peak, std::abs(static_cast<int>(outA[i])));
    CHECK(peak >= 8990 && peak <= 9010, "limiter must let go again (peak %d)", peak);
}

void TestRetailAssets(const std::string& gameDir)
{
    // 1. Verify all 13 retail MUSIC/*.wav headers + stream/mix MENU.wav & freeride.wav (< 64 KiB RAM).
    const std::string musicDir = gameDir + "/MUSIC";
    CHECK(DirExists(musicDir), "missing retail directory %s", musicDir.c_str());
    if (DirExists(musicDir))
    {
        std::vector<std::string> wavFiles;
        if (DIR* d = opendir(musicDir.c_str()))
        {
            while (struct dirent* ent = readdir(d))
            {
                const std::string name(ent->d_name);
                if (HasWavSuffixCaseInsensitive(name))
                    wavFiles.push_back(musicDir + "/" + name);
            }
            closedir(d);
        }
        std::sort(wavFiles.begin(), wavFiles.end());
        CHECK(wavFiles.size() == 13u, "expected 13 MUSIC/*.wav files, found %zu", wavFiles.size());

        for (size_t i = 0; i < wavFiles.size(); ++i)
        {
            WavHeaderInfo h;
            CHECK(ParseWavHeaderFromFile(wavFiles[i].c_str(), &h),
                  "ParseWavHeaderFromFile(%s) failed", wavFiles[i].c_str());
            CHECK(h.formatTag == kWavFormatPcm && h.channels == 2u && h.sampleRate == 32000u &&
                      h.bitsPerSample == 16u && h.blockAlign == 4u && h.totalFrames > 100000u,
                  "retail WAV header unexpected (%s: tag=0x%04X ch=%u sr=%u bits=%u align=%u frames=%u)",
                  wavFiles[i].c_str(), h.formatTag, h.channels, h.sampleRate,
                  h.bitsPerSample, h.blockAlign, h.totalFrames);
        }

        const char* streamTargets[2] = {"/MUSIC/MENU.wav", "/MUSIC/freeride.wav"};
        for (int t = 0; t < 2; ++t)
        {
            const std::string path = gameDir + streamTargets[t];
            CHECK(FileExists(path), "missing %s", path.c_str());
            if (!FileExists(path))
                continue;

            WavStream bgm;
            CHECK(bgm.Open(path.c_str(), true), "WavStream::Open(%s) failed", path.c_str());
            CHECK(bgm.HeapBytesUsed() < 64u * 1024u, "%s stream heap=%zu >= 64 KiB",
                  path.c_str(), bgm.HeapBytesUsed());

            AudioMixer mixer;
            std::unique_ptr<MusicRing> ring(new MusicRing());
            mixer.AttachMusic(ring.get());
            ring->Restart(bgm.Info().sampleRate);

            // Mix 8 seconds (384,000 stereo frames @ 48 kHz = 750 x 512-frame Vita blocks) to pass freeride's 5s intro lead-in.
            int16_t block[kVitaAudioBlockFrames * 2u];
            for (uint32_t b = 0; b < 750u; ++b)
            {
                int16_t read[1024u * 2u];
                while (ring->Free() >= 1024u)
                    ring->Write(read, bgm.ReadStereoFrames(read, 1024u));
                mixer.MixStereoFrames(block, kVitaAudioBlockFrames);
            }

            const AudioTelemetry tel = mixer.GetTelemetry();
            CHECK(tel.musicUnderruns == 0u, "%s: %u underruns", path.c_str(), tel.musicUnderruns);
            CHECK(tel.nonSilentFrames > 10000u && tel.peakAbsSample > 200,
                  "%s mixed output unexpectedly silent (nonSilent=%llu peak=%d)",
                  path.c_str(), static_cast<unsigned long long>(tel.nonSilentFrames), tel.peakAbsSample);
        }
        printf("fuel_audio_test: retail MUSIC/*.wav ok (13/13 32kHz stereo PCM headers + MENU/freeride streamed < 64 KiB)\n");
    }

    // 3. Load + mix real Sound_Z clips from DATAS/VEH.DPC (64 clips) and DATAS/SHARED.DPC (12 clips).
    const std::string vehPath = gameDir + "/DATAS/VEH.DPC";
    CHECK(FileExists(vehPath), "missing %s", vehPath.c_str());
    if (FileExists(vehPath))
    {
        // Full load (unlimited budget): all 64 Sound_Z clips decoded.
        DpcSoundBank vehFull;
        CHECK(LoadDpcSoundsFromFile(vehPath.c_str(), &vehFull, 0u), "LoadDpcSoundsFromFile(VEH.DPC, unlimited) failed");
        CHECK(vehFull.clips.size() == 64u && vehFull.loadedClipCount == 64u,
              "VEH.DPC expected 64 loaded Sound_Z clips, got %zu / %u",
              vehFull.clips.size(), vehFull.loadedClipCount);

        const DpcSoundClip* engClip = SelectVehicleEngineClip(vehFull, 0u);
        const DpcSoundClip* sfxClip = SelectVehicleSfxClip(vehFull, 0u);
        CHECK(engClip && engClip->pcmLoaded && engClip->looping, "VEH.DPC engine clip selection failed");
        CHECK(sfxClip && sfxClip->pcmLoaded && !sfxClip->looping, "VEH.DPC sfx clip selection failed");

        if (engClip && sfxClip)
        {
            AudioMixer vehMixer;
            const VoiceId engV = vehMixer.PlayClip(*engClip, AudioBus::Sfx, 0.85f, 1.0f, 0.0f);
            const VoiceId sfxV = vehMixer.PlayClip(*sfxClip, AudioBus::Sfx, 0.75f, 1.0f, -0.25f);
            CHECK(engV != kInvalidVoiceId && sfxV != kInvalidVoiceId, "VEH.DPC voice start failed");

            std::vector<int16_t> mixOut(4800u * 2u, 0);
            UpdateVehicleEngineAudio(&vehMixer, engV, 4200.0f, 0.85f, 95.0f, false);
            vehMixer.MixStereoFrames(mixOut.data(), 4800u);
            const AudioTelemetry tel = vehMixer.GetTelemetry();
            CHECK(tel.nonSilentFrames > 4000u && tel.peakAbsSample > 500,
                  "VEH.DPC mixed audio silent (nonSilent=%llu peak=%d)",
                  static_cast<unsigned long long>(tel.nonSilentFrames), tel.peakAbsSample);
        }

        // Vita 6 MiB budget load: all 64 headers indexed, totalPcmBytes <= 6 MiB, looping & SFX clips ready.
        DpcSoundBank vehVita;
        CHECK(LoadDpcSoundsFromFile(vehPath.c_str(), &vehVita, kVitaDpcSoundPcmBudgetBytes),
              "LoadDpcSoundsFromFile(VEH.DPC, 6 MiB Vita budget) failed");
        CHECK(vehVita.clips.size() == 64u && vehVita.totalPcmBytes <= kVitaDpcSoundPcmBudgetBytes &&
                  vehVita.loadedClipCount >= 30u,
              "VEH.DPC Vita budget unexpected (loaded=%u bytes=%zu)",
              vehVita.loadedClipCount, vehVita.totalPcmBytes);
        CHECK(SelectVehicleEngineClip(vehVita, 0u) != nullptr && SelectVehicleSfxClip(vehVita, 0u) != nullptr,
              "VEH.DPC Vita budget missing engine or sfx clip");

        printf("fuel_audio_test: retail DATAS/VEH.DPC ok (clips=%zu fullBytes=%zu vitaBudgetLoaded=%u vitaBytes=%zu)\n",
               vehFull.clips.size(), vehFull.totalPcmBytes, vehVita.loadedClipCount, vehVita.totalPcmBytes);
    }

    const std::string sharedPath = gameDir + "/DATAS/SHARED.DPC";
    CHECK(FileExists(sharedPath), "missing %s", sharedPath.c_str());
    if (FileExists(sharedPath))
    {
        DpcSoundBank sharedBank;
        CHECK(LoadDpcSoundsFromFile(sharedPath.c_str(), &sharedBank, 0u),
              "LoadDpcSoundsFromFile(SHARED.DPC) failed");
        CHECK(sharedBank.clips.size() == 12u && sharedBank.loadedClipCount == 12u,
              "SHARED.DPC expected 12 loaded Sound_Z clips, got %zu / %u",
              sharedBank.clips.size(), sharedBank.loadedClipCount);

        uint32_t rsCount = 0u;
        AudioMixer sharedMixer;
        for (size_t i = 0; i < sharedBank.clips.size(); ++i)
        {
            if (sharedBank.clips[i].wasRsCompressed)
                ++rsCount;
            if (i < 4u)
                sharedMixer.PlayClip(sharedBank.clips[i], AudioBus::Sfx, 0.5f, 1.0f, 0.0f);
        }
        CHECK(rsCount > 0u, "SHARED.DPC expected RS-compressed Sound_Z streaming records");

        std::vector<int16_t> mixOut(4096u * 2u, 0);
        sharedMixer.MixStereoFrames(mixOut.data(), 4096u);
        const AudioTelemetry tel = sharedMixer.GetTelemetry();
        CHECK(tel.nonSilentFrames > 1000u && tel.peakAbsSample > 100,
              "SHARED.DPC mixed output silent (nonSilent=%llu peak=%d)",
              static_cast<unsigned long long>(tel.nonSilentFrames), tel.peakAbsSample);

        printf("fuel_audio_test: retail DATAS/SHARED.DPC ok (clips=%zu rsCompressed=%u totalBytes=%zu)\n",
               sharedBank.clips.size(), rsCount, sharedBank.totalPcmBytes);
    }

    // 4. The race tracks have the sections the music manager asks for (but track 2, whose intro has another name).
    {
        uint32_t found = 0u;
        for (int ti = 1; ti <= 9; ++ti)
        {
            const std::string tpath = gameDir + "/MUSIC/track" + std::to_string(ti) + "MixV1.wav";
            if (!FileExists(tpath))
                continue;
            WavHeaderInfo hi;
            WavCueTable cues;
            CHECK(ParseWavHeaderFromFile(tpath.c_str(), &hi, &cues), "no header in %s", tpath.c_str());
            CHECK(cues.HeapBytesUsed() < 8u * 1024u, "%s: markers take %zu bytes", tpath.c_str(), cues.HeapBytesUsed());
            for (const char* name : {"introend", "standardvar1", "standardvar1end", "actionvar1", "actionvar1end",
                                     "extremevar1", "extremevar1end"})
                CHECK(cues.Find(DpcNameId(name)) >= 0, "%s has no marker %s", tpath.c_str(), name);
            ++found;
        }
        CHECK(found == 9u, "%u of 9 race tracks", found);
        printf("fuel_audio_test: markers of %u race tracks\n", found);
    }
}

void TestMusicMarkersAndRing()
{
    // Synthetic PCM WAV with RIFF 'cue ' and 'LIST'/'adtl' ('labl') stem markers.
    constexpr uint32_t kSr = 32000u;
    constexpr uint32_t kTotalFrames = 3200u;
    std::vector<uint8_t> wav;
    AppendFourCC(&wav, "RIFF");
    AppendLe32(&wav, 0u);
    AppendFourCC(&wav, "WAVE");
    AppendFourCC(&wav, "fmt ");
    AppendLe32(&wav, 16u);
    AppendLe16(&wav, kWavFormatPcm);
    AppendLe16(&wav, 2u);
    AppendLe32(&wav, kSr);
    AppendLe32(&wav, kSr * 4u);
    AppendLe16(&wav, 4u);
    AppendLe16(&wav, 16u);
    AppendFourCC(&wav, "data");
    AppendLe32(&wav, kTotalFrames * 4u);
    for (uint32_t i = 0; i < kTotalFrames; ++i)
    {
        const int16_t s = static_cast<int16_t>(8000.0f * sinf(2.0f * kPi * static_cast<float>(i) / 32.0f));
        AppendLeI16(&wav, s);
        AppendLeI16(&wav, s);
    }

    struct SynCue { uint32_t id; uint32_t frame; const char* lbl; };
    const SynCue synCues[] = {
        {1u, 100u,  "intro"},
        {2u, 600u,  "introend"},
        {3u, 800u,  "1"},
        {4u, 900u,  "standardvar1"},
        {5u, 1400u, "1"},
        {6u, 1600u, "actionvar1"},
        {7u, 2400u, "extremevar1"},
    };
    const uint32_t nc = static_cast<uint32_t>(sizeof(synCues) / sizeof(synCues[0]));
    AppendFourCC(&wav, "cue ");
    AppendLe32(&wav, 4u + nc * 24u);
    AppendLe32(&wav, nc);
    for (uint32_t i = 0; i < nc; ++i)
    {
        AppendLe32(&wav, synCues[i].id);
        AppendLe32(&wav, 0u);
        AppendFourCC(&wav, "data");
        AppendLe32(&wav, 0u);
        AppendLe32(&wav, 0u);
        AppendLe32(&wav, synCues[i].frame);
    }

    std::vector<uint8_t> listBody;
    AppendFourCC(&listBody, "adtl");
    for (uint32_t i = 0; i < nc; ++i)
    {
        const uint32_t textBytes = static_cast<uint32_t>(strlen(synCues[i].lbl) + 1u);
        AppendFourCC(&listBody, "labl");
        AppendLe32(&listBody, 4u + textBytes);
        AppendLe32(&listBody, synCues[i].id);
        listBody.insert(listBody.end(),
                        reinterpret_cast<const uint8_t*>(synCues[i].lbl),
                        reinterpret_cast<const uint8_t*>(synCues[i].lbl) + textBytes);
        if ((textBytes & 1u) != 0u)
            listBody.push_back(0u);
    }
    AppendFourCC(&wav, "LIST");
    AppendLe32(&wav, static_cast<uint32_t>(listBody.size()));
    wav.insert(wav.end(), listBody.begin(), listBody.end());
    WriteLe32At(&wav, 4u, static_cast<uint32_t>(wav.size() - 8u));

    WavStream ws;
    CHECK(ws.OpenMemory(wav.data(), wav.size(), true), "OpenMemory with cues failed");
    const WavCueTable& cues = ws.Cues();
    CHECK(cues.markers.size() == nc, "%zu markers", cues.markers.size());
    CHECK(cues.Find(DpcNameId("actionvar1")) == 5 && cues.markers[5].sampleFrame == 1600u, "actionvar1");
    CHECK(cues.Find(DpcNameId("1")) == 2 && cues.Find(DpcNameId("1"), 3) == 4 && cues.Find(DpcNameId("1"), 5) == -1,
          "markers of the same name");
    CHECK(ws.SeekToSampleFrame(1400u) && ws.CurrentSampleFrame() == 1400u, "SeekToSampleFrame(1400) failed");

    // Through the ring at 32 kHz: a triangle must stay one, two thirds as steep, across blocks and the wrap.
    std::unique_ptr<MusicRing> ring(new MusicRing());
    AudioMixer mixer;
    mixer.SetMasterGain(1.0f);
    mixer.SetMusicGain(1.0f);
    mixer.AttachMusic(ring.get());
    mixer.SetMusicStreamGain(1.0f);
    int16_t block[kVitaAudioBlockFrames * 2u], piece[1024u * 2u];
    for (int b = 0; b < 8; ++b) // The gain settles
        mixer.MixStereoFrames(block, kVitaAudioBlockFrames);
    CHECK(mixer.GetTelemetry().musicUnderruns == 0u, "silence is no underrun");
    ring->Restart(kSr);
    uint32_t written = 0u, wrong = 0u;
    int last = 0;
    for (int b = 0; b < 100; ++b)
    {
        while (ring->Free() >= 1024u)
        {
            for (uint32_t i = 0u; i < 1024u; ++i, ++written)
            {
                const int value = abs(static_cast<int>(written % 32000u) - 16000) - 8000;
                piece[2u * i] = static_cast<int16_t>(value);
                piece[2u * i + 1u] = static_cast<int16_t>(-value);
            }
            ring->Write(piece, 1024u);
        }
        mixer.MixStereoFrames(block, kVitaAudioBlockFrames);
        for (uint32_t i = 0u; i < kVitaAudioBlockFrames; ++i)
        {
            const int left = block[2u * i], step = left - last;
            last = left;
            if (b == 0)
                continue;
            wrong += abs(step) > 1 || abs(left + block[2u * i + 1u]) > 1 ? 1u : 0u;
        }
    }
    CHECK(wrong == 0u, "%u samples off the triangle", wrong);
    const uint32_t used = written - (MusicRing::kFrames - ring->Free());
    CHECK(abs(static_cast<int>(used) - static_cast<int>(100u * kVitaAudioBlockFrames * 2u / 3u)) <= 4, "%u frames used", used);
    CHECK(mixer.GetTelemetry().musicUnderruns == 0u, "underruns");
    for (int b = 0; b < 100; ++b) // Nobody writes any more
        mixer.MixStereoFrames(block, kVitaAudioBlockFrames);
    CHECK(mixer.GetTelemetry().musicUnderruns > 0u && block[0] == 0 && block[1023] == 0, "a dry ring is counted and silent");
}

} // namespace

int main()
{
    TestSyntheticWav();
    TestSyntheticDpcSoundZ();
    TestMixerAndVehicleEngineAudio();
    TestMixerSampleFormatsAndLimiter();
    TestMusicMarkersAndRing();

    if (g_failures != 0)
    {
        fprintf(stderr, "fuel_audio_test: %d synthetic check failure(s)\n", g_failures);
        return 1;
    }
    printf("fuel_audio_test: synthetic checks ok (%d checks)\n", g_checks);

    std::string gameDir;
    if (const char* envDir = getenv("FUEL_GAME_DIR"))
    {
        if (envDir[0] != '\0')
            gameDir = envDir;
    }
    if (gameDir.empty())
    {
        if (const char* home = getenv("HOME"))
            gameDir = std::string(home) + "/Projects/fuel-game";
    }

    if (gameDir.empty() || !DirExists(gameDir + "/DATAS"))
    {
        printf("fuel_audio_test: retail asset checks SKIPPED (no %s)\n", gameDir.c_str());
        return 0;
    }

    TestRetailAssets(gameDir);

    if (g_failures != 0)
    {
        fprintf(stderr, "fuel_audio_test: %d failure(s) out of %d checks\n", g_failures, g_checks);
        return 1;
    }
    printf("fuel_audio_test: PASS (%d checks)\n", g_checks);
    return 0;
}
