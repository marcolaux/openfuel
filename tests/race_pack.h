// A small pack for the race music, made up here: tones and clicks (RaceMusicPlayer).
#pragma once

#include "fuelgx/fuel_audio.h"
#include "fuelgx/race_music.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#include <string>
#include <vector>

namespace race_pack
{

using namespace fuelgx;

using Bytes = std::vector<uint8_t>;

inline void Le16(Bytes* b, uint32_t v)
{
    b->push_back(static_cast<uint8_t>(v));
    b->push_back(static_cast<uint8_t>(v >> 8));
}
inline void Le32(Bytes* b, uint32_t v)
{
    Le16(b, v);
    Le16(b, v >> 16);
}
inline uint32_t Crc(const uint8_t* p, size_t n)
{
    uint32_t c = ~0u;
    for (size_t i = 0u; i < n; ++i)
    {
        c ^= p[i];
        for (int k = 0; k < 8; ++k)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}
inline void PutCrc(Bytes* b, size_t from, size_t n)
{
    const uint32_t c = Crc(b->data() + from, n);
    for (size_t i = 0u; i < 4u; ++i)
        (*b)[from + n + i] = static_cast<uint8_t>(c >> (8u * i));
}

constexpr uint32_t kBar = 51968u; // 1.6 seconds; its beats fall on whole blocks, where the coding is exact
constexpr uint32_t kPre = 640u;
constexpr uint32_t kChords = 2u, kEvenings = 40u;
// Clips: 8 of the sky, start, two rolls, pickup, crash, hit, fall, then by level guitars, rhythm, bass alone, tunes
constexpr uint32_t kFirstPart = 15u, kClips = kFirstPart + 3u + 3u + 1u + 3u;

struct Tone
{
    uint32_t frames;
    float hz, loud;
    bool ticks;
};

// A tone that comes and goes softly, or a short tick on every beat
inline Bytes Encoded(const Tone& t)
{
    Bytes out;
    int step = 0;
    const uint32_t blocks = (t.frames + 63u) / 64u;
    for (uint32_t b = 0u; b < blocks; ++b)
    {
        int16_t pcm[64];
        for (uint32_t i = 0u; i < 64u; ++i)
        {
            const uint32_t at = b * 64u + i;
            if (t.ticks)
                pcm[i] = at >= kPre && (at - kPre) % (kBar / 4u) < 3u && at < t.frames - 6000u ? 20000 : 0;
            else
            {
                const float in = static_cast<float>(at) / 640.0f, left = static_cast<float>(blocks * 64u - at) / 9600.0f;
                const float shape = (in < 1.0f ? in : 1.0f) * (left < 1.0f ? left : 1.0f);
                pcm[i] = static_cast<int16_t>(32767.0f * t.loud * shape * sinf(6.2831853f * t.hz * static_cast<float>(at) / 32000.0f));
            }
        }
        uint8_t one[36];
        EncodeXboxImaAdpcmMonoBlock(pcm, one, &step);
        for (uint32_t w = 0u; w < 9u; ++w)
        {
            for (int ch = 0; ch < 2; ++ch)
                out.insert(out.end(), one + w * 4u, one + w * 4u + 4u);
        }
    }
    return out;
}

constexpr uint32_t kKicks = 1u << 9u | 1u << 14u | 1u << 19u | 1u << 25u; // Of a pack with `held`, where only one chord sounds

// `ticks`: the drums are ticks and everything else is silent. `held`: only the held chords are heard, and the silent drums push them down on kKicks,
// which are straight (1) or swung (2)
inline Bytes Pack(bool ticks = false, uint32_t held = 0u)
{
    std::vector<Tone> tones;
    const uint32_t two = kPre + 2u * kBar + 9600u, half = kPre + kBar / 2u + 6000u;
    const auto tone = [&](uint32_t frames, float hz, float loud, bool drums = false) { tones.push_back({frames, hz, ticks || held != 0u ? 0.0f : loud, ticks && drums}); };
    for (uint32_t c = 0u; c < kChords * 4u; ++c)
        tone(two + 48000u, 60.0f + 5.0f * static_cast<float>(c), 0.06f);
    if (held != 0u)
    {
        for (Tone& t : tones)
            t.hz = 1000.0f, t.loud = 0.4f;
    }
    tone(two, 90.0f, 0.15f, true);
    tone(kPre + kBar + 6000u, 95.0f, 0.15f, true);
    tone(kPre + kBar * 3u / 2u + 6000u, 95.0f, 0.15f, true);
    tone(half, 85.0f, 0.1f, true);
    tone(64000u, 200.0f, 0.05f);
    tone(48000u, 150.0f, 0.05f);
    tone(48000u, 50.0f, 0.1f);
    for (uint32_t n = 0u; n < 3u; ++n)
        tone(two, 110.0f + 10.0f * static_cast<float>(n), 0.12f);
    for (uint32_t n = 0u; n < 3u; ++n)
        tone(two, 70.0f + 7.0f * static_cast<float>(n), 0.15f, true);
    tone(two, 65.0f, 0.12f);
    for (uint32_t n = 0u; n < 3u; ++n)
        tone(two + 48000u, 220.0f + 20.0f * static_cast<float>(n), 0.06f);

    const uint32_t eveningAt = kRacePackHeaderBytes + kClips * kRaceClipBytes + 4u, dataAt = eveningAt + kEvenings * kRaceEveningBytes;
    Bytes table, evenings, data;
    for (uint32_t i = 0u; i < kClips; ++i)
    {
        const Bytes b = Encoded(tones[i]);
        Le32(&table, dataAt + static_cast<uint32_t>(data.size()));
        Le32(&table, static_cast<uint32_t>(b.size()) / 72u);
        const bool drums = i >= kFirstPart + 3u && i < kFirstPart + 6u;
        Le32(&table, drums ? (held != 0u ? kKicks : 0x01010101u) : (i >= kFirstPart + 7u ? 0x00001111u : 0u));
        Le16(&table, kPre);
        Le16(&table, drums && held == 2u ? 1u : 0u);
        data.insert(data.end(), b.begin(), b.end());
    }
    Le32(&table, Crc(table.data(), table.size()));
    for (uint32_t e = 0u; e < kEvenings; ++e)
    {
        Bytes page;
        for (uint32_t s = 0u; s < kRaceForms * kRaceSlots; ++s)
        {
            Le32(&page, (s / 2u + e) % kChords);
            Le16(&page, kFirstPart + 6u);
            Le16(&page, 0u);
            for (uint32_t n = 0u; n < 3u; ++n)
            {
                Le16(&page, kFirstPart + n);
                Le16(&page, kFirstPart + 3u + n);
                for (uint32_t l = 0u; l < 3u; ++l)
                {
                    Le16(&page, l <= n && s % 4u != 3u ? kFirstPart + 7u + l : kRaceNoClip);
                    Le16(&page, 10u * l);
                }
            }
        }
        const uint32_t crc = Crc(page.data(), page.size());
        Le32(&page, crc);
        Le32(&page, 0u);
        evenings.insert(evenings.end(), page.begin(), page.end());
    }
    Bytes p;
    Le32(&p, kRacePackMagic);
    Le16(&p, kRacePackVersion);
    Le16(&p, kRacePackHeaderBytes);
    for (const uint32_t v : {32000u, dataAt + static_cast<uint32_t>(data.size()), kClips, kRacePackHeaderBytes, kEvenings, eveningAt, kBar * 256u})
        Le32(&p, v);
    for (const uint32_t v : {kChords, 0u, 0u, 8u, 9u, 10u, 11u, 12u, 13u, 14u, 3426u, 3765u, 1106u, 1012u})
        Le16(&p, v);
    p.resize(kRacePackHeaderBytes);
    PutCrc(&p, 0u, kRacePackHeaderBytes - 4u);
    p.insert(p.end(), table.begin(), table.end());
    p.insert(p.end(), evenings.begin(), evenings.end());
    p.insert(p.end(), data.begin(), data.end());
    return p;
}

inline const Bytes& Tones()
{
    static const Bytes p = Pack();
    return p;
}

} // namespace race_pack
