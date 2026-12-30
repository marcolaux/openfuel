// Made-up races for RaceMusicPlayer: the one the music was tuned with (tools/own_music/live.py STORY), and random ones.
#pragma once

#include "fuelgx/fuel_audio.h"
#include "fuelgx/race_heat.h"
#include "fuelgx/race_music.h"

#include <vector>

namespace race_story
{

struct Key
{
    float t;
    int place;
    float ahead, behind;
    bool lastPart, down;
};

struct Race
{
    std::vector<Key> keys; // Between two of them the distances go in a straight line
    float go = 8.0f, finish = 154.0f, end = 163.0f;
    float count = 3.0f;    // Seconds the game counts; 0 = it does not
    float metresPerSecond = 33.0f;
};

inline Race Owner()
{
    Race r;
    r.count = 7.0f;
    r.keys = {{0, 6, 60, 60, false, false},      {8, 6, 60, 60, false, false},      {14, 6, 90, 70, false, false},   {30, 6, 85, 80, false, false},
              {40, 6, 28, 80, false, false},     {50, 6, 9, 60, false, false},      {60, 6, 6, 30, false, false},    {60.1f, 5, 40, 6, false, false},
              {66, 5, 45, 20, false, false},     {66.1f, 8, 60, 90, false, true},   {70.5f, 8, 190, 90, false, false}, {92, 8, 30, 90, false, false},
              {92.1f, 7, 26, 20, false, false},  {98, 7, 10, 40, false, false},     {98.1f, 3, 60, 14, false, false}, {106, 2, 40, 60, false, false},
              {106.1f, 1, 999, 70, false, false}, {124, 1, 999, 110, false, false}, {124.1f, 1, 999, 100, true, false}, {138, 1, 999, 35, true, false},
              {146, 1, 999, 8, true, false},     {154, 1, 999, 5, true, false},     {163, 1, 999, 5, true, false}};
    return r;
}

// Nobody else drives and the time runs out at every gate (race_alone.h): `spare` seconds become the distance to a rival, a gate that gives time a
// place won
inline Race Clock()
{
    Race r;
    r.go = 6.0f, r.count = 3.0f, r.finish = 126.0f, r.end = 135.0f;
    const struct { float t, spare; int gates; bool last; } course[] = {{0, 25, 0, false},   {6, 25, 0, false},  {28, 14, 0, false}, {42, 2, 0, false},
                                                                      {42.1f, 24, 1, false}, {62, 12, 1, false}, {74, 1, 1, false},  {76, 0, 1, false},
                                                                      {76.1f, 20, 2, false}, {94, 14, 2, false}, {96, 13, 2, true},  {126, 3, 2, true}};
    for (const auto& k : course)
        r.keys.push_back({k.t, 5 - k.gates, 6.0f + 3.0f * k.spare, 999.0f, k.last, false});
    return r;
}

struct Dice
{
    uint32_t state;
    uint32_t Next()
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }
    float Between(float a, float b) { return a + (b - a) * static_cast<float>(Next() % 10001u) / 10000.0f; }
    bool Once(uint32_t in) { return Next() % in == 0u; }
};

// Something happens every 0.3 to 25 seconds, crashes included; now and then alone, without a count, or with one lap only
inline Race Random(uint32_t seed, float shortest = 40.0f, float longest = 260.0f)
{
    Dice d = {seed * 2654435761u | 1u};
    for (int i = 0; i < 5; ++i)
        d.Next();
    Race r;
    r.go = d.Between(1.5f, 12.0f);
    r.count = d.Once(6u) ? 0.0f : (d.Between(2.0f, 6.0f) < r.go ? d.Between(2.0f, 6.0f) : r.go);
    r.count = r.count > r.go ? r.go : r.count;
    r.finish = r.go + d.Between(shortest, longest);
    r.end = r.finish + d.Between(1.0f, 12.0f);
    const bool alone = d.Once(8u), rounds = !d.Once(3u);
    const float lap = r.go + (r.finish - r.go) * d.Between(0.3f, 0.9f);
    int place = alone ? 1 : 8;
    r.keys.push_back({0.0f, place, 60, 60, false, false});
    for (float t = r.go; t < r.end; t += d.Once(3u) ? d.Between(0.3f, 3.0f) : d.Between(2.0f, 25.0f))
    {
        place += d.Once(3u) ? static_cast<int>(d.Next() % 5u) - 2 : 0;
        place = alone || place < 1 ? 1 : (place > 8 ? 8 : place);
        const float ahead = place == 1 ? 999.0f : d.Between(3.0f, d.Once(3u) ? 300.0f : 60.0f);
        r.keys.push_back({t, place, ahead, alone ? 999.0f : d.Between(3.0f, d.Once(3u) ? 300.0f : 60.0f), rounds && t >= lap, d.Once(9u)});
    }
    return r;
}

inline fuelgx::RaceSeen Seen(const Race& r, float t)
{
    size_t i = 0u;
    while (i + 1u < r.keys.size() && r.keys[i + 1u].t <= t)
        ++i;
    const Key &a = r.keys[i], &b = r.keys[i + 1u < r.keys.size() ? i + 1u : i];
    float f = b.t > a.t ? (t - a.t) / (b.t - a.t) : 0.0f;
    f = f > 1.0f ? 1.0f : f;
    fuelgx::RaceSeen s;
    s.place = a.place;
    s.ahead = a.ahead + (b.ahead - a.ahead) * f;
    s.behind = a.behind + (b.behind - a.behind) * f;
    s.left = (r.finish - t) * r.metresPerSecond;
    s.going = t >= r.go && t < r.finish;
    s.over = t >= r.finish;
    s.down = a.down && s.going;
    s.lastPart = a.lastPart;
    return s;
}

// Gives the player the race as the game would, and hands on what is heard, `frames` at a time
template <typename Heard>
void Play(const Race& r, fuelgx::RaceMusicPlayer& player, fuelgx::AudioMixer& mixer, Heard heard)
{
    constexpr uint32_t kRate = fuelgx::kAudioMixerSampleRate, kBlock = fuelgx::kVitaAudioBlockFrames;
    fuelgx::RaceHeat heat;
    fuelgx::RaceMusicState state;
    int16_t block[kBlock * 2u];
    uint32_t tenth = 0u;
    const uint32_t frames = static_cast<uint32_t>(r.end * static_cast<float>(kRate));
    for (uint32_t at = 0u; at < frames; at += kBlock)
    {
        const float t = static_cast<float>(at) / static_cast<float>(kRate);
        for (; static_cast<float>(tenth) * 0.1f <= t; ++tenth)
            heat.Step(Seen(r, static_cast<float>(tenth) * 0.1f), 0.1f);
        const fuelgx::RaceSeen s = Seen(r, t);
        state.phase = s.over ? fuelgx::RaceMusicState::Finished
                             : (s.going ? fuelgx::RaceMusicState::Racing : (r.count > 0.0f && t >= r.go - r.count ? fuelgx::RaceMusicState::Countdown : fuelgx::RaceMusicState::Before));
        state.countdown = r.go - t;
        state.heat = heat.Heat();
        state.down = s.down;
        state.lastPart = s.lastPart && s.going;
        state.hits = heat.Hits();
        player.SetState(state);
        player.Pump();
        mixer.MixStereoFrames(block, kBlock);
        heard(t, block, kBlock);
    }
}

} // namespace race_story
