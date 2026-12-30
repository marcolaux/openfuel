#include "fuelgx/race_flight_sound.h"

#include "fuelgx/world_streaming.h"

#include <cstring>

namespace fuelgx
{

namespace
{

uint32_t Le32(const uint8_t* p)
{
    uint32_t v;
    std::memcpy(&v, p, 4u);
    return v;
}

constexpr uint32_t kBigFileHeader = 0x800u, kRecordHeader = 24u, kSoundHeader = 14u, kMaxBlocks = 64u;

} // namespace

bool FindArchiveSounds(const char* path, const uint32_t* links, SoundRef* const* sounds, size_t count)
{
    StreamArchiveFile file;
    uint8_t head[kBigFileHeader];
    if (!path || !file.Open(path) || !file.ReadAt(0u, head, sizeof(head)))
        return false;
    for (size_t k = 0u; k < count; ++k)
        *sounds[k] = SoundRef();
    const uint32_t blocks = Le32(head + 0x104u);
    if (blocks == 0u || blocks > kMaxBlocks)
        return false;
    uint64_t block = kBigFileHeader;
    for (uint32_t b = 0u; b < blocks; ++b)
    {
        const uint32_t objects = Le32(head + 0x120u + b * 0x18u), bytes = Le32(head + 0x124u + b * 0x18u);
        uint64_t at = block;
        for (uint32_t i = 0u; i < objects; ++i)
        {
            uint8_t rec[kRecordHeader + kSoundHeader];
            if (at + kRecordHeader > block + bytes || !file.ReadAt(at, rec, kRecordHeader))
                return false;
            const uint32_t data = Le32(rec), header = Le32(rec + 4u), link = Le32(rec + 20u);
            SoundRef* out = nullptr;
            for (size_t k = 0u; k < count; ++k)
                out = link == links[k] ? sounds[k] : out;
            if (out && header == kSoundHeader && Le32(rec + 12u) == 0u) // not compressed
            {
                if (!file.ReadAt(at + kRecordHeader, rec + kRecordHeader, kSoundHeader))
                    return false;
                const uint8_t* s = rec + kRecordHeader;
                out->archivePath = path;
                out->linkId = link;
                out->sampleRate = Le32(s + 4u);
                out->bytes = Le32(s + 8u);
                out->flags = static_cast<uint16_t>(s[12] | (s[13] << 8));
                out->fileOffset = static_cast<uint32_t>(at + kRecordHeader + header);
                if (out->bytes != data - header)
                    return false;
            }
            at += kRecordHeader + static_cast<uint64_t>(data);
        }
        block += (static_cast<uint64_t>(bytes) + 0x7FFu) & ~static_cast<uint64_t>(0x7FFu);
    }
    bool all = true;
    for (size_t k = 0u; k < count; ++k)
        all = all && sounds[k]->fileOffset != 0u;
    return all;
}

bool FindFlightSounds(const char* path, SoundRef* track, SoundRef* shot)
{
    const uint32_t links[] = {kFlightTrackSound, kFlightShotSound};
    SoundRef* const sounds[] = {track, shot};
    return track && shot && FindArchiveSounds(path, links, sounds, 2u);
}

void FlightSound::Step(AudioMixer& mixer, SoundBank& bank, bool flying, float time, const char* path)
{
    if (!flying)
    {
        if (!held_)
            return;
        {
            AudioMixer::Batch batch(&mixer);
            for (VoiceId& v : voices_)
            {
                if (v != kInvalidVoiceId)
                    batch.Stop(v);
                v = kInvalidVoiceId;
            }
        }
        for (int* s : {&track_, &shot_})
        {
            if (*s >= 0)
                bank.Release(*s);
            *s = -1;
        }
        bank.Sweep();
        held_ = trackPlayed_ = shotPlayed_ = false;
        return;
    }
    if (!held_)
    {
        held_ = true;
        SoundRef track, shot;
        if (FindFlightSounds(path, &track, &shot))
        {
            track_ = bank.Acquire(track, false);
            shot_ = bank.Acquire(shot, false);
        }
    }
    if (time <= 0.0f)
        return;
    AudioMixer::Batch batch(&mixer);
    if (!trackPlayed_ && track_ >= 0 && bank.Ready(track_))
    {
        voices_[0] = bank.Play(batch, track_, false, 1.0f, 1.0f, 0.0f, &voices_[1]);
        trackPlayed_ = true;
    }
    if (!shotPlayed_ && time >= kFlightShotAt && shot_ >= 0 && bank.Ready(shot_))
    {
        voices_[2] = bank.Play(batch, shot_, false, 1.0f, 1.0f, 0.0f);
        shotPlayed_ = true;
    }
    if (time >= kFlightTrackEnd)
        for (int i = 0; i < 2; ++i)
            if (voices_[i] != kInvalidVoiceId)
                batch.Stop(voices_[i]), voices_[i] = kInvalidVoiceId;
}

} // namespace fuelgx
