#include "fuelgx/retail_vehicle_sound.h"
#include "retail_vehicle_sound_vectors.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

using namespace fuelgx;

namespace
{

constexpr float kDt = 1.0f / 60.0f;
int g_failures = 0;

void Check(bool ok, const char* what)
{
    if (!ok)
    {
        ++g_failures;
        printf("FAIL %s\n", what);
    }
}

// One-shots last 0.4 s
struct Player
{
    VehicleSoundDriver* driver;
    double left[kVehicleSoundTracks];
};

VehicleSoundVoices Voices(Player* player)
{
    VehicleSoundVoices v;
    v.user = player;
    v.playing = [](void* u, int t) { return static_cast<Player*>(u)->left[t] > 0.0; };
    v.start = [](void* u, int t) {
        Player* p = static_cast<Player*>(u);
        p->left[t] = p->driver->tracks[t].looping ? 1e9 : 0.4;
    };
    v.stop = [](void* u, int t) { static_cast<Player*>(u)->left[t] = 0.0; };
    v.set = [](void*, int, float, float) {};
    return v;
}

bool Loops(int key)
{
    return (key >= 2 && key <= 27) || key == 30 || (key >= 32 && key <= 57) || key == 60 || key == 64 || key == 65 ||
           key == 71 || key == 90;
}

VehicleSoundDriver g_driver;
Player g_player;

void Init(float* params, bool forPlayer)
{
    bool present[kVehicleSoundKeys] = {}, looping[kVehicleSoundKeys] = {};
    for (int k = 2; k < kVehicleSoundKeys; ++k)
    {
        present[k] = k != 8 && k != 31 && k != 58 && k != 59 && k != 91 && k != 92;
        looping[k] = Loops(k);
    }
    for (const SoundParam& p : kSoundParams)
        params[p.number] = p.value;
    InitVehicleSound(&g_driver, params, forPlayer, 4, present, looping);
    g_driver.fixedRandom = 0.37f;
    memset(&g_player, 0, sizeof(g_player));
    g_player.driver = &g_driver;
}

template <typename Fn>
void Run(Fn after)
{
    const VehicleSoundVoices voices = Voices(&g_player);
    int frame = 0;
    for (const SoundSegment& s : kSoundSegments)
    {
        for (int k = 0; k < s.frames; ++k, ++frame)
        {
            const float u = static_cast<float>(k) / static_cast<float>(s.frames);
            const auto mix = [&](const float v[2]) { return v[0] + (v[1] - v[0]) * u; };
            float surfaces[kVehicleSoundSurfaces] = {};
            surfaces[6] = 0.2f;
            surfaces[s.surface] = 0.7f;
            VehicleSoundInput in;
            in.rpm = mix(s.rpm);
            in.throttle = s.throttle;
            in.brake = s.brake;
            in.velocity[1] = s.sink;
            in.velocity[2] = mix(s.speed);
            memcpy(in.contact, s.contact, sizeof(in.contact));
            in.limiterHit = s.limiter && k % 3 == 0;
            for (int w = 0; w < 4; ++w)
            {
                in.wheels[w].compression = (s.compression[0] + (s.compression[1] - s.compression[0]) * u * u) *
                                              (1.0f + 0.1f * static_cast<float>(w));
                in.wheels[w].grip = s.grip;
                in.wheels[w].slipSpeed = s.slip;
                in.wheels[w].waterDepth = s.depth;
                in.wheels[w].surfaces = surfaces;
            }
            StepVehicleSound(&g_driver, in, voices, kDt);
            after(frame);
            for (double& left : g_player.left)
                left = left > kDt + 1e-6 ? left - kDt : 0.0;
        }
    }
}

const VehicleSoundTrack* Track(int key)
{
    for (const VehicleSoundTrack& t : g_driver.tracks)
        if (t.key == key)
            return &t;
    return nullptr;
}

void TestAgainstOriginal()
{
    static float params[679];
    Init(params, true);
    size_t next = 0;
    float worst = 0.0f;
    int expected[kVehicleSoundKeys] = {};
    Run([&](int frame) {
        if (frame % 9 != 5)
            return;
        memset(expected, 0, sizeof(expected));
        for (; next < sizeof(kSoundSamples) / sizeof(kSoundSamples[0]) && kSoundSamples[next].frame == frame; ++next)
        {
            const SoundSample& s = kSoundSamples[next];
            const VehicleSoundTrack* t = Track(s.key);
            const float error = fmaxf(fabsf(t->current - s.volume), fabsf(t->pitch - s.pitch));
            if (error > 0.003f)
                printf("frame %d key %d: %.4f %.4f, original %.4f %.4f\n", frame, s.key, static_cast<double>(t->current),
                       static_cast<double>(t->pitch), static_cast<double>(s.volume), static_cast<double>(s.pitch));
            worst = fmaxf(worst, error);
            expected[s.key] = 1;
        }
        for (const VehicleSoundTrack& t : g_driver.tracks)
            if (t.key && !expected[t.key])
                Check(t.current < 0.004f, "a sound plays that the original does not play");
    });
    Check(next == sizeof(kSoundSamples) / sizeof(kSoundSamples[0]), "all reference values used");
    Check(worst <= 0.003f, "volumes and pitches of the original");
}

void TestOtherVehicleHasOnlyTheEngine()
{
    static float params[679];
    Init(params, false);
    float engine = 0.0f, rest = 0.0f;
    Run([&](int) {
        for (int i = 0; i < kVehicleSoundTracks; ++i)
            (i < 12 ? engine : rest) = fmaxf(i < 12 ? engine : rest, g_driver.tracks[i].current);
    });
    Check(engine > 0.5f && rest == 0.0f, "other vehicles: engine only");
    SilenceVehicleSound(&g_driver, Voices(&g_player));
    bool silent = true;
    for (int i = 0; i < kVehicleSoundTracks; ++i)
        silent = silent && g_player.left[i] == 0.0 && g_driver.tracks[i].current == 0.0f;
    Check(silent, "silence stops every voice");
}

// The sets of volumes by view, from a made-up file; the engine follows them, at the rate of the original
void TestViews()
{
    const char text[] = "PP 2020 1.0 PC\r\nPP 2021 0.4 PC\r\nPP 2050 2.0 PC\r\nPP 2051 0.4 PC\r\n"
                        "PP 2080 0.5 PC\r\nPP 2094 0.25 PC\r\nPP 2050 7.0 PS3\r\nPP 2051 7.0 X360\r\n";
    VehicleSoundMix mixes[kVehicleSoundViews];
    Check(ParseVehicleSoundMixes(text, sizeof(text) - 1, mixes), "sets found");
    Check(mixes[0].all == 1.0f && mixes[0].engine == 0.4f && mixes[0].pops == 0.5f, "near set, the rest kept");
    Check(mixes[1].all == 2.0f && mixes[1].engine == 0.4f, "hood set, only the lines of the PC");
    Check(mixes[2].all == 0.5f && mixes[2].gravel == 0.25f, "far set");
    Check(!ParseVehicleSoundMixes("PP 1 2 PC\n", 10, mixes), "a file without the sets");

    VehicleSoundMix current = mixes[0];
    GlideVehicleSoundMix(&current, mixes[1], 0.25f);
    Check(fabsf(current.all - 1.5f) < 1e-6f, "2 a second");
    GlideVehicleSoundMix(&current, mixes[1], 1.0f);
    Check(current.all == 2.0f, "ends at the set");

    static float params[679];
    float loudest[2] = {};
    for (int view = 0; view < 2; ++view)
    {
        Init(params, false);
        const VehicleSoundVoices voices = Voices(&g_player);
        VehicleSoundInput in;
        in.rpm = 1.5f * params[kVehicleSoundIdleRpm];
        for (int i = 0; i < 600; ++i)
            StepVehicleSound(&g_driver, in, voices, kDt, mixes[view]);
        for (const VehicleSoundTrack& t : g_driver.tracks)
            loudest[view] = fmaxf(loudest[view], t.current);
    }
    Check(loudest[0] > 0.0f && loudest[1] < 1.0f && fabsf(loudest[1] / loudest[0] - 2.0f) < 0.01f,
          "the engine of the hood set");
}

void TestDistance()
{
    Check(VehicleSoundDistanceGain(10.0f, 50.0f, 350.0f) == 1.0f, "full volume near by");
    Check(fabsf(VehicleSoundDistanceGain(100.0f, 50.0f, 350.0f) - 0.5f) < 1e-6f, "half volume at twice the full range");
    Check(fabsf(VehicleSoundDistanceGain(320.0f, 50.0f, 350.0f) - 0.1f) < 1e-6f, "fades out before the range ends");
    Check(VehicleSoundDistanceGain(350.0f, 50.0f, 350.0f) == 0.0f, "silent beyond the range");
}

} // namespace

int main()
{
    TestAgainstOriginal();
    TestOtherVehicleHasOnlyTheEngine();
    TestViews();
    TestDistance();
    if (g_failures == 0)
        printf("retail_vehicle_sound_test: ok\n");
    return g_failures ? 1 : 0;
}
