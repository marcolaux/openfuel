// A small pack for the free-ride music, made up here: tones and clicks (ProceduralMusicPlayer).
#pragma once

#include "fuelgx/fuel_audio.h"
#include "fuelgx/procedural_music.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#include <vector>

using namespace fuelgx;

namespace
{

void PutLe16(std::vector<uint8_t>* dst, uint16_t v)
{
    dst->push_back(static_cast<uint8_t>(v & 0xFFu));
    dst->push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

void PutLe32(std::vector<uint8_t>* dst, uint32_t v)
{
    for (int i = 0; i < 4; ++i)
        dst->push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xFFu));
}

// Bars of one or 1.25 seconds
constexpr uint32_t kRate = 32000u;
constexpr uint32_t kBar[2] = {32000u, 40000u};
constexpr uint32_t kPre = 8000u;

struct TestClip
{
    ProceduralLayer layer;
    uint8_t channels, song, energy;
    uint32_t bars; // 0 = pad
    bool solo;
    float hz;      // 0 = a click on every beat
    std::vector<uint32_t> clashes;
    uint16_t mood = kProcMoodDay;
    bool place = false;
};

std::vector<uint8_t> Encode(const TestClip& c, uint32_t frames)
{
    std::vector<uint8_t> out(static_cast<size_t>(frames) / 64u * 36u * c.channels);
    int step[2] = {};
    for (uint32_t b = 0u; b < frames / 64u; ++b)
    {
        int16_t pcm[64];
        for (uint32_t i = 0u; i < 64u; ++i)
        {
            const uint32_t at = b * 64u + i;
            if (c.hz > 0.0f)
                pcm[i] = static_cast<int16_t>(4000.0f * sinf(6.2831853f * c.hz * static_cast<float>(at) / static_cast<float>(kRate)));
            else
                pcm[i] = at >= kPre && (at - kPre) % (kBar[c.song] / 4u) < 3u ? 20000 : 0;
        }
        uint8_t one[2][36];
        for (uint32_t ch = 0u; ch < c.channels; ++ch)
            EncodeXboxImaAdpcmMonoBlock(pcm, one[ch], &step[ch]);
        uint8_t* dst = out.data() + static_cast<size_t>(b) * 36u * c.channels;
        for (uint32_t word = 0u; word < 9u; ++word)
            for (uint32_t ch = 0u; ch < c.channels; ++ch)
                memcpy(dst + (word * c.channels + ch) * 4u, one[ch] + word * 4u, 4u);
    }
    return out;
}

std::vector<uint8_t> Pack(const std::vector<TestClip>& clips)
{
    std::vector<uint8_t> table, body;
    const uint32_t begin = (32u + static_cast<uint32_t>(clips.size()) * 48u + 63u) / 64u * 64u;
    for (uint32_t i = 0u; i < clips.size(); ++i)
    {
        const TestClip& c = clips[i];
        const uint32_t frames = c.bars == 0u ? 64000u : (c.bars * kBar[c.song] + 2u * kPre + 63u) / 64u * 64u;
        const std::vector<uint8_t> data = Encode(c, frames);
        PutLe32(&table, 0x1000u + i);
        table.push_back(static_cast<uint8_t>(c.layer));
        table.push_back(c.channels);
        table.push_back(c.song);
        table.push_back(c.energy);
        PutLe16(&table, c.mood);
        PutLe16(&table, 256u);
        PutLe32(&table, begin + static_cast<uint32_t>(body.size()));
        PutLe32(&table, static_cast<uint32_t>(data.size()));
        PutLe32(&table, frames);
        PutLe32(&table, c.bars == 0u ? 0u : kPre);
        PutLe16(&table, static_cast<uint16_t>(c.bars));
        PutLe16(&table, static_cast<uint16_t>((c.solo ? kProcClipSolo : 0u) | (c.place ? kProcClipPlace : 0u)));
        uint32_t fits[4] = {~0u, ~0u, ~0u, ~0u};
        for (uint32_t j = 0u; j < clips.size(); ++j)
        {
            bool clash = false;
            for (const uint32_t k : c.clashes)
                clash = clash || k == j;
            for (const uint32_t k : clips[j].clashes)
                clash = clash || k == i;
            if (clash)
                fits[j / 32u] &= ~(1u << (j % 32u));
        }
        for (const uint32_t w : fits)
            PutLe32(&table, w);
        body.insert(body.end(), data.begin(), data.end());
        body.resize((body.size() + 63u) / 64u * 64u, 0u);
    }
    std::vector<uint8_t> pack;
    PutLe32(&pack, kProceduralPackMagic);
    PutLe16(&pack, kProceduralPackVersion);
    PutLe16(&pack, static_cast<uint16_t>(clips.size()));
    PutLe32(&pack, kRate);
    PutLe32(&pack, begin + static_cast<uint32_t>(body.size()));
    PutLe32(&pack, ProceduralCrc32(table.data(), table.size()));
    PutLe32(&pack, kBar[0] * 256u);
    PutLe32(&pack, kBar[1] * 256u);
    PutLe32(&pack, 0u);
    pack.insert(pack.end(), table.begin(), table.end());
    pack.resize(begin, 0u);
    pack.insert(pack.end(), body.begin(), body.end());
    return pack;
}

std::vector<TestClip> Band()
{
    using L = ProceduralLayer;
    return {
        {L::Pad, 2u, 0u, 0u, 0u, true, 110.0f, {}},         {L::Pad, 2u, 1u, 0u, 0u, true, 165.0f, {}},
        {L::Pad, 2u, 0u, 0u, 0u, true, 131.0f, {4u}},       {L::Harmony, 2u, 0u, 0u, 8u, true, 220.0f, {8u}},
        {L::Harmony, 2u, 0u, 0u, 4u, true, 330.0f, {}},     {L::Harmony, 2u, 0u, 2u, 16u, false, 440.0f, {9u}},
        {L::Harmony, 2u, 1u, 0u, 8u, true, 262.0f, {}},     {L::Harmony, 2u, 1u, 2u, 12u, false, 392.0f, {}},
        {L::Bass, 1u, 0u, 1u, 8u, false, 55.0f, {}},        {L::Bass, 1u, 0u, 2u, 8u, false, 65.0f, {}},
        {L::Bass, 1u, 1u, 1u, 8u, false, 73.0f, {}},        {L::Drums, 1u, 0u, 1u, 8u, false, 0.0f, {}},
        {L::Drums, 2u, 0u, 2u, 12u, false, 0.0f, {}},       {L::Drums, 1u, 1u, 2u, 8u, false, 0.0f, {}},
    };
}

std::vector<uint8_t> BuildTestPack() { return Pack(Band()); }

} // namespace
