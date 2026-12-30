// weather_daylight_test.cpp
//
// Host unit tests for Stage E5b Dynamic Weather & 24-Hour Daylight Subsystem.
// Strictly zero retail game asset bytes or strings embedded.

#include "fuelgx/weather_daylight.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace
{

using namespace fuelgx;

int g_checks = 0;
int g_failures = 0;

void Check(bool cond, const char* msg, int line)
{
    ++g_checks;
    if (!cond)
    {
        std::fprintf(stderr, "FAIL [line %d]: %s\n", line, msg);
        ++g_failures;
    }
}

#define CHECK(expr) Check((expr), #expr, __LINE__)

bool IsFiniteVec3(const Vec3f& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

float Vec3Len(const Vec3f& v)
{
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

float Luminance(const Vec3f& c)
{
    return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z;
}

void BuildCameraMatrices(const Vec3f& eye, const Vec3f& fwdIn, float fovDeg, float aspect,
                         Mat4* outView, Mat4* outProj)
{
    Vec3f fwd = fwdIn;
    const float fl = Vec3Len(fwd);
    fwd = (fl > 1e-4f) ? Vec3f{fwd.x / fl, fwd.y / fl, fwd.z / fl} : Vec3f{0.0f, 0.0f, 1.0f};
    const Vec3f worldUp = {0.0f, 1.0f, 0.0f};
    Vec3f right = {
        fwd.y * worldUp.z - fwd.z * worldUp.y,
        fwd.z * worldUp.x - fwd.x * worldUp.z,
        fwd.x * worldUp.y - fwd.y * worldUp.x,
    };
    const float rl = Vec3Len(right);
    right = (rl > 1e-4f) ? Vec3f{right.x / rl, right.y / rl, right.z / rl} : Vec3f{-1.0f, 0.0f, 0.0f};
    Vec3f up = {
        right.y * fwd.z - right.z * fwd.y,
        right.z * fwd.x - right.x * fwd.z,
        right.x * fwd.y - right.y * fwd.x,
    };

    std::memset(outView, 0, sizeof(Mat4));
    outView->m[0] = right.x; outView->m[4] = right.y; outView->m[8]  = right.z;
    outView->m[1] = up.x;    outView->m[5] = up.y;    outView->m[9]  = up.z;
    outView->m[2] = fwd.x;   outView->m[6] = fwd.y;   outView->m[10] = fwd.z;
    outView->m[12] = -(eye.x * right.x + eye.y * right.y + eye.z * right.z);
    outView->m[13] = -(eye.x * up.x    + eye.y * up.y    + eye.z * up.z);
    outView->m[14] = -(eye.x * fwd.x   + eye.y * fwd.y   + eye.z * fwd.z);
    outView->m[15] = 1.0f;

    std::memset(outProj, 0, sizeof(Mat4));
    const float nearZ = 0.25f;
    const float farZ = 3500.0f;
    const float sy = 1.0f / std::tan(fovDeg * (3.14159265f / 360.0f));
    const float sx = sy / aspect;
    outProj->m[0] = sx;
    outProj->m[5] = sy;
    outProj->m[10] = farZ / (farZ - nearZ);
    outProj->m[11] = 1.0f;
    outProj->m[14] = (-nearZ * farZ) / (farZ - nearZ);
}

// Camera and lowest ground of the first camp.
const WeatherView kView = {{-51235.2f, 755.4f, -30272.6f}, 719.46f};

void Test24HourSweep()
{
    WeatherDaylightState st;
    InitWeatherDaylight(&st, WeatherPreset::Clear, 0.0f);

    float noonLum = 0.0f;
    float nightLum = 0.0f;
    bool sawMidnight = false;
    bool sawLate = false;

    // Haze by the humidity map: 5 in the driest land, 10 from a map value of a half on, and in heavy rain everywhere.
    {
        RetailWeather clear, rain;
        rain.rain = 1.0f;
        CHECK(HazeHumidity(0.0f, clear) == 0.0f && HazeHumidity(0.25f, clear) == 0.5f && HazeHumidity(0.5f, clear) == 1.0f);
        CHECK(HazeHumidity(0.9f, clear) == 1.0f && HazeHumidity(-0.1f, clear) == 0.0f && HazeHumidity(0.0f, rain) == 1.0f);
        WeatherView dry = kView;
        dry.humidity = 0.0f;
        WeatherFrameOutput wet, desert;
        EvaluateWeatherDaylight(st, kView, &wet);
        EvaluateWeatherDaylight(st, dry, &desert);
        CHECK(std::fabs(wet.light.scatter[1][2] - 10.0f) < 1e-4f && std::fabs(desert.light.scatter[1][2] - 5.0f) < 1e-4f);
        CHECK(wet.light.scatter[1][1] == desert.light.scatter[1][1]);
    }

    for (int step = 0; step < 96; ++step)
    {
        const float h = static_cast<float>(step) * 0.25f;
        st.timeOfDayHours = h;

        WeatherFrameOutput out;
        EvaluateWeatherDaylight(st, kView, &out);

        CHECK(IsFiniteVec3(out.lighting.sunDir));
        CHECK(IsFiniteVec3(out.lighting.sunColor));
        CHECK(IsFiniteVec3(out.lighting.ambientColor));
        CHECK(std::fabs(Vec3Len(out.lighting.sunDir) - 1.0f) < 1e-4f);
        CHECK(out.lighting.sunDir.y > 0.2f); // the light never comes from below the horizon
        CHECK(!out.lighting.fogEnabled);     // retail has no linear fog
        if (h != 6.0f && h != 22.0f)
            CHECK(out.light.day == (h > 6.0f && h < 22.0f));
            CHECK(out.light.shadows == (h > 6.5f && h <= 21.5f));
        CHECK(CurrentRetailLight().scatter[10][0] == out.light.scatter[10][0]);

        const int expH = step / 4;
        const int expM = (step % 4) * 15;
        char expClock[8] = {};
        std::snprintf(expClock, sizeof(expClock), "%02d:%02d", expH, expM);
        CHECK(std::strcmp(out.clockString, expClock) == 0);
        if (std::strcmp(out.clockString, "00:00") == 0) sawMidnight = true;
        if (std::strcmp(out.clockString, "23:45") == 0) sawLate = true;

        if (step == 52) // 13:00
            noonLum = Luminance(out.lighting.sunColor) + Luminance(out.lighting.ambientColor);
        if (step == 0)  // 00:00
            nightLum = Luminance(out.lighting.sunColor) + Luminance(out.lighting.ambientColor);
    }

    CHECK(sawMidnight);
    CHECK(sawLate);
    CHECK(noonLum > nightLum * 1.8f);

    // Dynamic cycle wrapping check.
    st.dynamicCycleEnabled = true;
    st.timeScaleHoursPerSec = 2.0f;
    st.timeOfDayHours = 23.0f;
    StepWeatherDaylight(&st, 1.0f);
    CHECK(std::fabs(st.timeOfDayHours - 1.0f) < 1e-4f);
    AdvanceTimeOfDayHours(&st, -2.5f);
    CHECK(std::fabs(st.timeOfDayHours - 22.5f) < 1e-4f);
}

void TestPresetsAndTransitions()
{
    const WeatherPreset allPresets[] = {
        WeatherPreset::Clear,
        WeatherPreset::PartlyCloudy,
        WeatherPreset::Overcast,
        WeatherPreset::DustStorm,
        WeatherPreset::RainStorm,
        WeatherPreset::SunsetHaze,
        WeatherPreset::NightClear,
    };

    WeatherDaylightState st;
    for (WeatherPreset p : allPresets)
    {
        const char* name = WeatherPresetName(p);
        CHECK(name != nullptr && name[0] != '\0');

        const float sugHour = SuggestedHourForPreset(p);
        CHECK(sugHour >= 0.0f && sugHour < 24.0f);

        InitWeatherDaylight(&st, p, sugHour);
        WeatherFrameOutput out;
        EvaluateWeatherDaylight(st, kView, &out);

        CHECK(IsFiniteVec3(out.lighting.sunDir));
        CHECK(IsFiniteVec3(out.lighting.sunColor));
        CHECK(IsFiniteVec3(out.lighting.ambientColor));
        CHECK(out.roadGripMultiplier >= 0.50f && out.roadGripMultiplier <= 1.0f);

        if (p == WeatherPreset::Clear)
        {
            CHECK(out.retail.cloud == 0.0f && out.retail.fog == 0.0f);
            CHECK(out.rainIntensity == 0.0f && out.dustIntensity == 0.0f);
            CHECK(std::fabs(out.roadGripMultiplier - 1.0f) < 1e-5f);
        }

        if (p == WeatherPreset::RainStorm)
        {
            CHECK(out.rainIntensity > 0.9f);
            CHECK(out.wetness > 0.9f);
            CHECK(std::fabs(out.roadGripMultiplier - 0.84f) < 1e-4f);
        }
        if (p == WeatherPreset::DustStorm)
        {
            CHECK(out.dustIntensity > 0.9f);
            CHECK(std::fabs(out.roadGripMultiplier - 0.90f) < 1e-4f);
        }
    }

    // Smooth transition test Clear -> RainStorm over 2.0 seconds.
    InitWeatherDaylight(&st, WeatherPreset::Clear, 13.5f);
    SetWeatherPreset(&st, WeatherPreset::RainStorm, 2.0f, false);
    CHECK(st.transitionAlpha == 0.0f);
    CHECK(st.currentPreset == WeatherPreset::Clear);
    CHECK(st.targetPreset == WeatherPreset::RainStorm);

    WeatherFrameOutput out0, outMid, outEnd;
    EvaluateWeatherDaylight(st, kView, &out0);
    {
        WeatherView storm = kView; // fog of a sand storm: a lower limit, never less than the weather has
        WeatherFrameOutput foggy;
        storm.leastFog = 1.0f;
        EvaluateWeatherDaylight(st, storm, &foggy);
        CHECK(foggy.retail.fog == 1.0f && foggy.retail.cloud == out0.retail.cloud);
        CHECK(foggy.light.scatter[1][1] > out0.light.scatter[1][1]);
        const float full = foggy.light.scatter[0][0], none = out0.light.scatter[0][0];
        storm.leastFog = storm.stormAmount = 0.5f; // the amount itself, and the light that belongs to it
        EvaluateWeatherDaylight(st, storm, &foggy);
        CHECK(std::fabs(foggy.light.scatter[1][1] - 31.95f) < 1e-3f);
        CHECK(foggy.light.scatter[0][0] >= full && foggy.light.scatter[0][0] <= none);
        storm.rootFog = true; // `weatherfix 0`
        storm.leastFog = 0.01f; // halfway in: half of the sun, however thin the fog
        EvaluateWeatherDaylight(st, storm, &foggy);
        CHECK(std::fabs(foggy.light.scatter[0][0] - 0.5f * (full + none)) < 1e-4f);
        CHECK(std::fabs(foggy.light.scatter[0][2] - 4.0f * foggy.light.scatter[0][0]) < 1e-4f);
        storm.leastFog = storm.stormAmount = 0.0f;
        EvaluateWeatherDaylight(st, storm, &foggy);
        CHECK(foggy.light.scatter[0][0] == none);
        CHECK(foggy.retail.fog == out0.retail.fog);
    }
    StepWeatherDaylight(&st, 1.0f);
    CHECK(std::fabs(st.transitionAlpha - 0.5f) < 1e-4f);
    EvaluateWeatherDaylight(st, kView, &outMid);
    CHECK(outMid.rainIntensity > out0.rainIntensity);
    CHECK(outMid.rainIntensity < 1.0f);
    CHECK(outMid.retail.cloud > 0.0f && outMid.retail.cloud < 1.0f);

    StepWeatherDaylight(&st, 1.5f);
    CHECK(st.transitionAlpha == 1.0f);
    CHECK(st.currentPreset == WeatherPreset::RainStorm);
    EvaluateWeatherDaylight(st, kView, &outEnd);
    CHECK(std::fabs(outEnd.rainIntensity - 1.0f) < 1e-4f);

    // CycleWeatherPreset wraps cleanly in both directions.
    CycleWeatherPreset(&st, 1, 0.5f, true);
    CHECK(st.targetPreset == WeatherPreset::SunsetHaze);
    CycleWeatherPreset(&st, -1, 0.0f, true);
    CHECK(st.currentPreset == WeatherPreset::RainStorm);
}

void TestAmounts()
{
    WeatherDaylightState ws;
    InitWeatherDaylight(&ws, WeatherPreset::Clear, 10.0f);
    WeatherAmounts a;
    a.cloud = 0.5f;
    a.rain = 0.5f;
    SetWeatherAmounts(&ws, a);
    WeatherFrameOutput out;
    EvaluateWeatherDaylight(ws, kView, &out);
    CHECK(out.retail.cloud == 0.5f && out.retail.rain == 0.5f && out.retail.snow == 0.0f);
    CHECK(std::fabs(out.retail.fog - 0.2f) < 1e-5f); // open fog: 0.4 of the rain
    CHECK(std::fabs(out.light.scatter[1][1] - FogAir(0.25f)) < 1e-4f); // the haze takes half of it (0x005BBEE6)
    // The maps begin at a tenth and are full at .9 (0x005BA459)
    CHECK(WeatherMapAmount(0.033f) == 0.0f && std::fabs(WeatherMapAmount(0.5f) - 0.5f) < 1e-6f && WeatherMapAmount(0.95f) == 1.0f);
    CHECK(out.rainIntensity == 0.5f && out.wetness == 0.5f && std::fabs(out.roadGripMultiplier - 0.92f) < 1e-5f);
    CHECK(ws.timeOfDayHours == 10.0f && ws.targetPreset == WeatherPreset::RainStorm);
    CHECK(ws.windVelocity.x == 0.0f); // open, and no map: none

    // The maps fill what is open, and only that; above 2700 m it snows
    WeatherMapSample map;
    map.cloud = 0.9f, map.fog = 0.5f, map.falling = 0.8f, map.wind = 1.0f / 27.0f;
    SetWeatherMap(&ws, map, 1000.0f);
    CHECK(ws.amounts.cloud == 0.5f && ws.amounts.rain == 0.5f && ws.amounts.snow == 0.0f && ws.amounts.fog == 0.5f);
    CHECK(std::fabs(Vec3Len(ws.windVelocity) - 1.0f) < 0.001f);
    SetWeatherAmounts(&ws, WeatherAmounts());
    CHECK(ws.amounts.cloud == 0.9f && ws.amounts.rain == 0.8f);
    SetWeatherMap(&ws, map, 3000.0f);
    CHECK(ws.amounts.rain == 0.0f && ws.amounts.snow == 0.8f);

    a.rain = 0.0f;
    a.wind = 1.0f;
    SetWeatherAmounts(&ws, a);
    CHECK(std::fabs(Vec3Len(ws.windVelocity) - 27.0f) < 0.01f);

    // A preset ends it, also with a transition and the same name
    SetWeatherPreset(&ws, WeatherPreset::Clear, 0.0f, false);
    EvaluateWeatherDaylight(ws, kView, &out);
    CHECK(out.retail.cloud == 0.0f && ws.windVelocity.x == 2.0f);
}

void TestWeatherParticles()
{
    auto runScenario = [](WeatherPreset preset, uint32_t* outLastCount, uint32_t* outMaxCount) {
        WeatherDaylightState ws;
        InitWeatherDaylight(&ws, preset, SuggestedHourForPreset(preset));
        WeatherFrameOutput wf;
        EvaluateWeatherDaylight(ws, kView, &wf);

        WeatherParticleSystem sys;
        InitWeatherParticles(&sys, 0xF0E12009u);

        const Vec3f camFwd = {0.0f, 0.0f, 1.0f};
        const Vec3f vehVel = {0.0f, 0.0f, 30.0f}; // 30 m/s forward
        const float dt = 1.0f / 60.0f;

        Vec3f camEye = {0.0f, 2.5f, 0.0f};
        Mat4 view = {}, proj = {};
        WeatherScreenQuad quads[kMaxWeatherParticles];
        uint32_t lastCount = 0u;
        uint32_t maxCount = 0u;

        for (int frame = 0; frame < 300; ++frame)
        {
            camEye.z += vehVel.z * dt;
            StepWeatherParticles(&sys, wf, camEye, camFwd, dt);
            BuildCameraMatrices(camEye, camFwd, 62.0f, 960.0f / 544.0f, &view, &proj);
            lastCount = ProjectWeatherParticlesToScreen(
                sys, wf, view, proj, 960, 544, quads, kMaxWeatherParticles);
            if (lastCount > maxCount)
                maxCount = lastCount;
            for (uint32_t q = 0u; q < lastCount; ++q)
            {
                CHECK(quads[q].colorTop.w < 1.0f && quads[q].colorBottom.w < 1.0f);
                CHECK(quads[q].p1.x > quads[q].p0.x && quads[q].p1.y > quads[q].p0.y);
            }
        }
        *outLastCount = lastCount;
        *outMaxCount = maxCount;
    };

    uint32_t clearLast = 999u, clearMax = 999u;
    runScenario(WeatherPreset::Clear, &clearLast, &clearMax);
    CHECK(clearLast == 0u && clearMax == 0u);

    uint32_t rainLast = 999u, rainMax = 999u; // the rain is that of rain_tank.h
    runScenario(WeatherPreset::RainStorm, &rainLast, &rainMax);
    CHECK(rainLast == 0u && rainMax == 0u);

    uint32_t dustLast = 0u, dustMax = 0u;
    runScenario(WeatherPreset::DustStorm, &dustLast, &dustMax);
    std::printf("INFO: DustStorm projected quads last=%u max=%u\n",
                static_cast<unsigned>(dustLast), static_cast<unsigned>(dustMax));
    CHECK(dustLast > 10u);
}

void TestPostFxParams()
{
    WeatherDaylightState st;
    InitWeatherDaylight(&st, WeatherPreset::Clear, 10.0f);
    WeatherFrameOutput out;
    EvaluateWeatherDaylight(st, kView, &out);

    // Two half steps of the adaptation weigh as much as one full step.
    const WeatherPostFxParams a = ComputeWeatherPostFxParams(out, 0.0f, 1.0f / 30.0f, false);
    const WeatherPostFxParams b = ComputeWeatherPostFxParams(out, 0.0f, 1.0f / 60.0f, false);
    CHECK(std::fabs(a.oldWeight - 0.94f) < 1e-5f);
    CHECK(std::fabs(b.oldWeight * b.oldWeight - a.oldWeight) < 1e-5f);
    CHECK(a.screenLum == out.light.screenLum && a.toneMapping.w == out.light.toneMapping.w);
    CHECK(a.tint.w == 0.0f);
    CHECK(ComputeWeatherPostFxParams(out, 0.0f, 0.01f, true).tint.w == 0.7f); // menu
    CHECK(ComputeWeatherPostFxParams(out, 0.0f, 0.01f, true).menu && !a.menu);
    CHECK(!ComputeWeatherPostFxParams(out, 0.0f, 0.01f, false, true, true, true).motionBlurEnabled);
    CHECK(ComputeWeatherPostFxParams(out, 175.0f, 0.01f, false, true, true, true).motionBlurEnabled);
    const WeatherPostFxParams off = ComputeWeatherPostFxParams(out, 175.0f, 0.01f, false, false, false, false);
    CHECK(!off.bloomEnabled && !off.toneMappingEnabled && !off.motionBlurEnabled);
}

void TestDisasters()
{
    // ClassifySpecialRaceDisaster & DisasterAnimState stepping.
    CHECK(ClassifySpecialRaceDisaster("CR9-Isla-SR", false, WeatherPreset::Clear) == SpecialRaceDisasterKind::Tornado);
    CHECK(ClassifySpecialRaceDisaster("CR21-Val1-SR", false, WeatherPreset::Clear) == SpecialRaceDisasterKind::Tornado);
    CHECK(ClassifySpecialRaceDisaster("CR36-Grac-SR", false, WeatherPreset::Clear) == SpecialRaceDisasterKind::Tornado);
    CHECK(ClassifySpecialRaceDisaster("CR54-Sadu-SR", false, WeatherPreset::Clear) == SpecialRaceDisasterKind::SandStorm);
    CHECK(ClassifySpecialRaceDisaster("CR72-Mora-SR", false, WeatherPreset::Clear) == SpecialRaceDisasterKind::Tornado);
    CHECK(ClassifySpecialRaceDisaster("Tornado Race Challenge", false, WeatherPreset::Clear) == SpecialRaceDisasterKind::Tornado);
    CHECK(ClassifySpecialRaceDisaster("Custom", true, WeatherPreset::Clear) == SpecialRaceDisasterKind::Tornado);
    CHECK(ClassifySpecialRaceDisaster("FreeRide", false, WeatherPreset::DustStorm) == SpecialRaceDisasterKind::SandStorm);
    CHECK(ClassifySpecialRaceDisaster("FreeRide", false, WeatherPreset::RainStorm) == SpecialRaceDisasterKind::SuperCell);
    CHECK(ClassifySpecialRaceDisaster("CR1-Normal", false, WeatherPreset::Clear) == SpecialRaceDisasterKind::None);

    CHECK(ClassifySpecialRaceDisaster("CR9-Isla-SR", false, WeatherPreset::RainStorm, true) == SpecialRaceDisasterKind::None);
    CHECK(ClassifySpecialRaceDisaster("CR72-Mora-SR", false, WeatherPreset::Clear, true) == SpecialRaceDisasterKind::None);
    CHECK(ClassifySpecialRaceDisaster("(2511)tornado race:7:4km", false, WeatherPreset::Clear, true) == SpecialRaceDisasterKind::None);
    CHECK(ClassifySpecialRaceDisaster("CR21-Val1-SR", true, WeatherPreset::Clear, true) == SpecialRaceDisasterKind::Tornado);
    CHECK(ClassifySpecialRaceDisaster("CR54-Sadu-SR", false, WeatherPreset::Clear, true) == SpecialRaceDisasterKind::SandStorm);

    DisasterAnimState dis;
    InitDisasterAnimState(&dis, SpecialRaceDisasterKind::Tornado, {0.0f, 0.0f, 150.0f});
    for (int f = 0; f < 60; ++f)
        StepDisasterAnimState(&dis, {0.0f, 10.0f, static_cast<float>(f) * 0.5f}, {0.0f, 0.0f, 1.0f}, 1.0f / 60.0f);
    CHECK(IsFiniteVec3(dis.worldPos) && dis.timeSec > 0.9f && dis.worldPos.z > 100.0f);
}

} // namespace

int main()
{
    Test24HourSweep();
    TestPresetsAndTransitions();
    TestAmounts();
    TestWeatherParticles();
    TestPostFxParams();
    TestDisasters();

    std::printf("weather_daylight_test: %d checks, %d failures\n", g_checks, g_failures);
    return (g_failures == 0) ? 0 : 1;
}
