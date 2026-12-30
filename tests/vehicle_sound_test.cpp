// Sample bank and voices behind the vehicle sound driver. The parts that need samples run only with the game's data
// (FUEL_GAME_DIR, else ~/Projects/fuel-game).
#include "fuelgx/vehicle_sound.h"
#include "fuelgx/vehicle_specs.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include <string>

using namespace fuelgx;

static int g_failures = 0, g_checks = 0;

#define CHECK(cond, ...)                                    \
    do                                                      \
    {                                                       \
        ++g_checks;                                         \
        if (!(cond))                                        \
        {                                                   \
            ++g_failures;                                   \
            printf("FAIL [%s:%d]: ", __FILE__, __LINE__);   \
            printf(__VA_ARGS__);                            \
            printf("\n");                                   \
        }                                                   \
    } while (0)

static void TestInputs()
{
    VehicleSoundInput in;
    const float slow[3] = {3.0f, 0.0f, 4.0f}, fast[3] = {0.0f, 0.0f, -30.0f};
    ReadPathVehicleSoundInput(slow, &in);
    CHECK(fabsf(in.rpm - 5000.0f) < 0.1f && in.throttle == 0.0f, "5 m/s are 5000 rpm (%f)", in.rpm);
    ReadPathVehicleSoundInput(fast, &in);
    CHECK(fabsf(in.rpm - 5692.4f) < 1.0f, "30 m/s come down in steps of 0.66 (%f)", in.rpm); // 30000 * 0.66^4

    RetailVehicleDynamics state;
    state.wheelCount = 2;
    state.displayRpm = 4321.0f;
    state.brakePedal = 0.25f;
    state.tachoLimited = true;
    state.wheels[1].demand = 3.0f;
    state.wheels[1].capacity = 2.0f;
    state.wheels[1].slip[0] = 3.0f;
    state.wheels[1].slip[2] = -4.0f;
    state.wheels[1].shownCompression = 0.2f;
    state.hitVector[1] = 7.0f;
    ReadVehicleSoundInput(state, &in);
    CHECK(in.rpm == 4321.0f && in.brake == 0.25f && in.limiterHit && in.contact[1] == 7.0f, "engine and contact");
    CHECK(in.wheels[0].grip == 0.0f && in.wheels[1].grip == 1.5f && in.wheels[1].slipSpeed == 5.0f &&
              in.wheels[1].compression == 0.2f && in.wheels[1].surfaces == state.wheels[1].weights,
          "wheels");
}

static void TestWithGameData(const std::string& root)
{
    static VehicleSpecDatabase specs;
    static MultiCategoryVehicleBank bank;
    if (!LoadVehicleSpecDatabaseFromDir(root.c_str(), &specs) || !bank.OpenFromGameRoot(root.c_str(), &specs))
    {
        printf("vehicle_sound_test: no game data, bank not tested\n");
        return;
    }
    const auto params = [&](uint32_t model) {
        PlayableVehicleDescriptor desc;
        bank.GetPlayableVehicleDescriptor(model, &desc);
        const VehicleSpecEntry* spec = specs.GetEntry(desc.specDbIndex);
        return spec && !spec->retailParams.empty() ? spec->retailParams.data() : nullptr;
    };
    const float* first = params(0u);
    const float* second = params(20u);
    CHECK(first && second, "vehicles 0 and 20 must have parameters");
    if (!first || !second)
        return;

    AudioMixer mixer;
    SoundBank sounds;
    VehicleSoundSystem system;
    CHECK(sounds.Start(), "start");
    system.Start(&mixer, &sounds);
    CHECK(system.SetPlayer(bank, 0u, first, 2) && system.PlayerDriver().ready, "the first vehicle must have sounds");
    const SoundBankStats one = sounds.Stats();
    CHECK(one.samples > 40u && one.failed == 0u && one.loading == 0u, "samples %u failed %u", one.samples, one.failed);
    CHECK(one.pcmBytes + one.adpcmBytes < 7u * 1024u * 1024u, "%u + %u bytes", one.pcmBytes, one.adpcmBytes);

    float weights[kVehicleSoundSurfaces] = {1.0f};
    VehicleSoundInput in;
    in.rpm = first[kVehicleSoundIdleRpm];
    for (VehicleSoundWheel& wheel : in.wheels)
    {
        wheel.compression = 0.1f;
        wheel.surfaces = weights;
    }
    const float body[3] = {0.0f, 0.0f, 5.0f}, far[3] = {0.0f, 0.0f, 400.0f};
    const float wheels[kVehicleSoundMaxWheels][3] = {};
    int16_t out[800 * 2];
    const auto loudness = [&] {
        mixer.MixStereoFrames(out, 800u);
        double sum = 0.0;
        for (int i = 400; i < 1600; ++i) // Behind the glide of the volumes
            sum += fabs(static_cast<double>(out[i]));
        return sum / 1200.0;
    };
    const auto frame = [&](const float* at, const float* otherAt) {
        system.BeginFrame(SoundListener(), 1.0f / 60.0f);
        system.StepPlayer(in, at, wheels);
        if (otherAt)
            system.StepOther(1u, bank, 20u, second, 4, in, otherAt);
        system.EndFrame();
        return loudness();
    };
    double level = 0.0;
    for (int i = 0; i < 30; ++i)
        level = frame(body, nullptr);
    CHECK(level > 50.0, "the engine must idle (%f)", level);

    system.Mute();
    loudness();
    CHECK(loudness() == 0.0, "a paused game must be silent");
    CHECK(frame(body, nullptr) > 50.0, "and sound again when it goes on");

    frame(far, nullptr);
    CHECK(system.Stats().voices == 0u, "no voices beyond the range");
    frame(body, nullptr);

    for (int i = 0; i < 10; ++i)
        frame(body, body);
    const SoundBankStats two = sounds.Stats();
    CHECK(system.Stats().vehicles == 2u && two.samples > one.samples && two.samples <= one.samples + 11u && two.pcmBytes == one.pcmBytes,
          "another vehicle brings its engine only, as ADPCM (%u samples)", two.samples);
    frame(body, nullptr);
    for (int i = 0; i < 400; ++i)
        frame(body, nullptr);
    CHECK(system.Stats().vehicles == 1u && sounds.Stats().samples == one.samples, "and takes it away again");

    CHECK(system.SetPlayer(bank, 20u, second, 4), "change of vehicle");
    CHECK(system.SetPlayer(bank, 0u, first, 2), "and back");
    const SoundBankStats back = sounds.Stats();
    CHECK(back.samples == one.samples && back.pcmBytes == one.pcmBytes && back.adpcmBytes == one.adpcmBytes,
          "a change of vehicle must not leave samples behind (%u, %u)", back.samples, one.samples);
    CHECK(!system.SetPlayer(bank, 9999u, first, 2), "an unknown vehicle has no sounds");
    CHECK(sounds.Stats().samples == 0u, "and keeps none");
    system.Stop();
    sounds.Stop();
}

int main()
{
    TestInputs();
    std::string root;
    if (const char* env = getenv("FUEL_GAME_DIR"))
        root = env;
    else if (const char* home = getenv("HOME"))
        root = std::string(home) + "/Projects/fuel-game";
    TestWithGameData(root);
    printf("vehicle_sound_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
