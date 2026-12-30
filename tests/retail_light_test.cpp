// Host test of retail_light: the constants of seven frames of the retail game (first camp, clear weather).
#include "fuelgx/retail_light.h"
#include "fuelgx/smoke_tone.h"

#include <math.h>
#include <initializer_list>
#include <stdio.h>

using namespace fuelgx;

static int g_fail = 0;

static void Near(const char* frame, const char* what, double got, double want, double tol)
{
    if (fabs(got - want) <= tol)
        return;
    printf("FAIL %s %s: got %.8g want %.8g (tolerance %g)\n", frame, what, got, want, tol);
    ++g_fail;
}

static void NearV(const char* frame, const char* what, const Vec3f& g, const Vec3f& w, double tol)
{
    Near(frame, what, g.x, w.x, tol);
    Near(frame, what, g.y, w.y, tol);
    Near(frame, what, g.z, w.z, tol);
}

struct Frame
{
    const char* name;
    Vec3f sun, dlight, sky, ambient;
    float skyW, lum;
    Vec3f eye;
    float cloudBase; // C_SCATTERCONSTANTS1.y
};

static const Frame kFrames[] = {
    {"menu", {-0.9238794f, 0.2800054f, 0.2608521f}, {2.811298f, 1.939188f, 0.8913862f}, {3.310605f, 2.747149f, 2.58116f},
     {1.334829f, 1.11911f, 0.9269575f}, 0.1555111f, 0.3925079f, {-51446.5977f, 758.5977f, -30110.9883f}, 1117.94861f},
    {"spawn", {0.8472362f, 0.3886851f, 0.3620977f}, {2.724452f, 2.123181f, 1.225292f}, {2.70288f, 2.472048f, 2.545229f},
     {1.250681f, 1.139051f, 1.019686f}, 0.1201906f, 0.4441375f, {-51235.1719f, 755.3941f, -30272.6387f}, 1119.91431f},
    {"west", {0.7298716f, 0.5001709f, 0.4659577f}, {2.662956f, 2.224242f, 1.454634f}, {2.147915f, 2.177109f, 2.44195f},
     {1.17115f, 1.158905f, 1.109803f}, 0.1029877f, 0.4750341f, {-51228.7188f, 755.2903f, -30271.9199f}, 1120.1814f},
    {"north", {0.6947013f, 0.5263025f, 0.4903017f}, {2.650788f, 2.239294f, 1.494836f}, {2.026726f, 2.106251f, 2.408892f},
     {1.153264f, 1.163512f, 1.130376f}, 0.1002204f, 0.4798597f, {-51231.9883f, 755.0056f, -30268.6367f}, 1120.42969f},
    {"east", {0.6531829f, 0.5540348f, 0.516137f}, {2.638564f, 2.252508f, 1.532761f}, {1.901671f, 2.030419f, 2.370345f},
     {1.13456f, 1.168385f, 1.152f}, 0.09762727f, 0.4841779f, {-51235.2578f, 755.399f, -30271.918f}, 1119.98694f},
    {"south", {0.6048576f, 0.5826684f, 0.5428119f}, {2.626582f, 2.263566f, 1.567343f}, {1.776062f, 1.951307f, 2.32681f},
     {1.115495f, 1.17341f, 1.174159f}, 0.09525535f, 0.4878665f, {-51231.9922f, 755.3858f, -30275.1875f}, 1119.75464f},
    {"drive", {0.5736101f, 0.5993889f, 0.558305f}, {2.619851f, 2.268955f, 1.585595f}, {1.704246f, 1.904674f, 2.299627f},
     {1.104456f, 1.176346f, 1.187039f}, 0.09399213f, 0.4896969f, {-51239.1133f, 755.2308f, -30162.0762f}, 1121.25781f},
};

static RetailLight Eval(const Frame& f)
{
    RetailLightInputs in;
    in.hour = RetailHourFromSun(f.sun);
    in.eye = f.eye;
    in.minGroundY = f.cloudBase - 400.0f;
    RetailLight l;
    EvaluateRetailLight(in, &l);
    return l;
}

static void TestFrames()
{
    static const float kBeta12[3] = {3.772793e-5f, 6.264553e-5f, 1.274869e-4f};
    static const float kDash1[3] = {2.080412e-6f, 3.518061e-6f, 7.295052e-6f};
    static const float kDash2[3] = {6.668937e-7f, 8.672287e-7f, 1.248809e-6f};
    for (const Frame& f : kFrames)
    {
        const RetailLight l = Eval(f);
        NearV(f.name, "sun direction", l.sunDir, f.sun, 5e-5);
        NearV(f.name, "DLIGHT_COLOR", l.sunColor, f.dlight, 5e-4);
        NearV(f.name, "ambient", l.ambient, f.ambient, 3e-4);
        NearV(f.name, "DSKY_COLOR", l.skyColor, f.sky, 1e-3);
        Near(f.name, "gDSkyColor.w", l.skyColorW, f.skyW, 3e-5);
        Near(f.name, "SCREENLUM", l.screenLum, f.lum, 2e-5);
        Near(f.name, "gBloom.x", l.bloom.x, 3.00077 * f.lum, 1e-4);
        Near(f.name, "lowest exposure", l.toneMapping.z, 0.33 * f.lum, 1e-5);
        Near(f.name, "highest exposure", l.toneMapping.w, 20.0 * f.lum, 4e-4);
        Near(f.name, "gBlueShift.w", l.blueShift.w, 10.0, 1e-4);
        for (int i = 0; i < 3; ++i)
        {
            Near(f.name, "C_BETA_1_PLUS_2", l.scatter[7][i] / kBeta12[i], 1.0, 1e-5);
            Near(f.name, "C_BETA_DASH_1", l.scatter[4][i] / kDash1[i], 1.0, 1e-5);
            Near(f.name, "C_BETA_DASH_2", l.scatter[6][i] / kDash2[i], 1.0, 1e-5);
            Near(f.name, "C_ONE_OVER", l.scatter[8][i] * kBeta12[i], 1.0, 1e-5);
        }
        const float (&s)[11][4] = l.scatter;
        Near(f.name, "SCATTER1.x", s[0][0], 0.9999999, 1e-4);
        Near(f.name, "SCATTER1.y", s[0][1], f.cloudBase, 2e-3);
        Near(f.name, "SCATTER1.z", s[0][2], 4.0, 4e-4);
        Near(f.name, "SCATTER2.x", s[1][0], 1.442695, 1e-6);
        Near(f.name, "SCATTER2.y", s[1][1], 0.7, 1e-6);
        Near(f.name, "SCATTER2.z", s[1][2], 10.0, 1e-5);
        Near(f.name, "SCATTER2.w", s[1][3], 1.0 / (f.cloudBase + 600.0), 1e-9);
        Near(f.name, "TERM.y", s[2][1], 45.0, 0.0);
        Near(f.name, "TERM.z", s[2][2], f.cloudBase + 2000.0, 2e-3);
        Near(f.name, "TERM.w", s[2][3], 1e-4, 1e-10);
        Near(f.name, "HG.x", s[9][0], 0.19, 1e-6);
        Near(f.name, "HG.y", s[9][1], 1.9, 1e-6);
        Near(f.name, "HG.z", s[9][2], 1.8, 1e-6);
        Near(f.name, "HG.w", s[9][3], 0.0, 0.0);
        Near(f.name, "SCATTER3.w", s[10][3], 0.0, 0.0);
    }
    const RetailLight spawn = Eval(kFrames[1]), south = Eval(kFrames[5]);
    NearV("spawn", "DLIGHT_DIR", spawn.lightDir, {0.7556f, 0.5698f, 0.3231f}, 2e-3);
    NearV("south", "DLIGHT_DIR", south.lightDir, {0.5197f, 0.7157f, 0.4666f}, 2e-3);
    NearV("spawn", "DSKY_DIR", spawn.skyDir, {0.2642f, 0.9578f, 0.1130f}, 1e-4);
    NearV("south", "DSKY_DIR", south.skyDir, {0.2138f, 0.9578f, 0.1920f}, 1e-3);
}

static void TestClock()
{
    // The camp menu shows 20:00.
    Near("clock", "menu hour", RetailHourFromSun(kFrames[0].sun), 20.0, 1e-3);
    for (float h = 6.5f; h < 22.0f; h += 0.5f)
        Near("clock", "round trip", RetailHourFromSun(RetailSunDirection(h)), h, 1e-3);
    // Continuous over the whole day, below the horizon between 22:00 and 06:00.
    Vec3f prev = RetailSunDirection(0.0f);
    for (int i = 1; i <= 24 * 60; ++i)
    {
        const float h = (float)i / 60.0f;
        const Vec3f d = RetailSunDirection(h);
        const float step = fabsf(d.x - prev.x) + fabsf(d.y - prev.y) + fabsf(d.z - prev.z);
        if (step > 0.02f)
        {
            printf("FAIL clock: jump of %f at %f h\n", step, h);
            ++g_fail;
        }
        if ((h > 22.01f || h < 5.99f) && d.y >= 0.0f)
        {
            printf("FAIL clock: sun above the horizon at %f h\n", h);
            ++g_fail;
        }
        prev = d;
        RetailLightInputs in;
        in.hour = h;
        in.weather.cloud = 0.7f;
        in.weather.fog = 0.4f;
        RetailLight l;
        EvaluateRetailLight(in, &l);
        if (!(l.lightDir.y > 0.1f) || !isfinite(l.skyColor.x + l.sunColor.y + l.scatter[0][0] + l.skyColorW) || l.screenLum <= 0.0f)
        {
            printf("FAIL light at %f h\n", h);
            ++g_fail;
        }
    }
}

static void TestScatter()
{
    // Values computed by hand from scattering.h for spawn, level view: density = .647 + 5.61 per metre.
    const RetailLight l = Eval(kFrames[1]);
    const Vec3f eye = kFrames[1].eye;
    Vec3f e, s;
    RetailScatter(l, eye, {eye.x + 0.01f, eye.y, eye.z}, &e, &s);
    NearV("scatter", "extinction at 0 m", e, {1.316f, 1.316f, 1.316f}, 1e-3);
    const float hl = sqrtf(l.sunDir.x * l.sunDir.x + l.sunDir.z * l.sunDir.z);
    const Vec3f d = {l.sunDir.x / hl, 0.0f, l.sunDir.z / hl};
    RetailScatter(l, eye, {eye.x + 1000.0f * d.x, eye.y, eye.z + 1000.0f * d.z}, &e, &s);
    NearV("scatter", "extinction 1000 m", e, {0.8406f, 0.7193f, 0.4795f}, 2e-3);
    NearV("scatter", "inscatter 1000 m", s, {3.910f, 4.424f, 4.112f}, 1e-2);
    RetailScatter(l, eye, {eye.x - 1000.0f * d.x, eye.y, eye.z - 1000.0f * d.z}, &e, &s);
    NearV("scatter", "inscatter away", s, {0.52f, 0.82f, 1.41f}, 1e-2);
    const Vec3f t = RetailToneMap({0.0f, 1.0f, 1e6f}, 1.0f);
    NearV("tone", "curve", t, {0.0f, 0.8f, 1.0f}, 1e-6);

    // hazescale: scales scattering density layers and blends distant ground into horizon haze.
    RetailLightInputs hi;
    hi.hour = RetailHourFromSun(kFrames[1].sun);
    hi.eye = eye;
    hi.minGroundY = kFrames[1].cloudBase - 400.0f;
    hi.hazeScale = 2.5f;
    RetailLight lh;
    EvaluateRetailLight(hi, &lh);
    Near("haze", "SCATTER2.y 2.5x", lh.scatter[1][1], l.scatter[1][1] * 2.5f, 1e-5);
    Near("haze", "SCATTER2.z 2.5x", lh.scatter[1][2], l.scatter[1][2] * 2.5f, 1e-5);
    Vec3f eh, sh;
    hi.hazeScale = 4.0f;
    EvaluateRetailLight(hi, &lh);
    RetailScatter(lh, eye, {eye.x + 4000.0f * d.x, eye.y, eye.z + 4000.0f * d.z}, &eh, &sh);
    if (eh.x > 0.01f || eh.y > 0.01f || eh.z > 0.01f)
    {
        printf("FAIL haze 4x extinction at 4km: %.4f %.4f %.4f\n", eh.x, eh.y, eh.z);
        ++g_fail;
    }
}

static void TestPlain()
{
    // Without a weather (garage): the colours of the air alone, length 2 x 2.
    RetailLightInputs in;
    in.hour = 11.0f;
    in.plain = true;
    RetailLight l;
    EvaluateRetailLight(in, &l);
    const Vec3f colors[] = {l.sunColor, l.ambient};
    for (const Vec3f& c : colors)
        if (fabsf(sqrtf(c.x * c.x + c.y * c.y + c.z * c.z) - 4.0f) > 1e-3f)
        {
            printf("FAIL plain light\n");
            ++g_fail;
        }
}

static bool Slope(void*, float x, float z, float* y)
{
    if (z > 500.0f)
        return false;
    *y = 700.0f + 0.01f * x;
    return true;
}

// The air near the ground by the fog. The numbers come from the machine code of 0x006409D0, run for these amounts.
static void TestFogAir()
{
    static const float kSeen[][2] = {{0.0f, 0.7f}, {0.033f, 0.7006f}, {0.09f, 0.7328f}, {0.172f, 1.1376f}, {0.4f, 13.5f}, {0.5f, 31.95f}, {0.8f, 205.5f}, {1.0f, 500.7f}};
    for (const auto& seen : kSeen)
    {
        RetailLightInputs in;
        in.weather.fog = seen[0];
        RetailLight l;
        EvaluateRetailLight(in, &l);
        Near("fog", "SCATTER2.y", l.scatter[1][1], seen[1], 1e-3);
    }
    RetailLightInputs in;
    in.weather.fog = 0.25f;
    in.rootFog = true;
    RetailLight l;
    EvaluateRetailLight(in, &l);
    Near("fog", "root, weatherfix 0", l.scatter[1][1], 250.7, 1e-3);
    Near("fog", "at least half of the rain", HazeFog({0.0f, 0.2f, 0.6f, 0.0f}), 0.3, 1e-6);
    Near("fog", "own fog if more", HazeFog({0.0f, 0.4f, 0.0f, 0.6f}), 0.4, 1e-6);
}

// The reach of the haze: exact at its end, nearer in thicker haze, the whole way in clear air.
static void TestHazeReach()
{
    RetailLightInputs in;
    in.eye = {0.0f, 700.0f, 0.0f};
    in.minGroundY = 690.0f;
    RetailLight clear, overcast, storm;
    EvaluateRetailLight(in, &clear);
    in.weather.cloud = 0.85f;
    in.weather.fog = 0.6f;
    EvaluateRetailLight(in, &overcast);
    in.weather.fog = 0.8f;
    EvaluateRetailLight(in, &storm);
    Near("haze", "clear", RetailHazeReach(clear, in.eye, 0.03f, 1250.0f), 1250.0, 0.0);
    Near("haze", "off", RetailHazeReach(storm, in.eye, 0.0f, 1250.0f), 1250.0, 0.0);
    const float far = RetailHazeReach(overcast, in.eye, 0.03f, 1250.0f), near = RetailHazeReach(storm, in.eye, 0.03f, 1250.0f);
    Near("haze", "storm is thicker", near < far && far < 1250.0f && near > 10.0f ? 1.0 : 0.0, 1.0, 0.0);
    Vec3f ext;
    RetailScatter(overcast, in.eye, {far, 700.0f, 0.0f}, &ext, nullptr);
    Near("haze", "left at its end", fmaxf(ext.x, fmaxf(ext.y, ext.z)), 0.03, 0.001);
}

// The sun's disc behind smoke: as it is without smoke, dimmer in the measure of the smoke, and none under clouds or at night.
static void TestSunThroughSmoke()
{
    const Vec3f smoke = {1.5f, 0.9f, 0.2f};
    for (float hour : {7.0f, 12.0f, 20.0f, 21.0f, 21.5f, 21.8f, 22.0f, 23.0f, 1.0f})
    {
        RetailLightInputs in;
        in.hour = hour;
        in.eye = {4242.0f, 1291.0f, 35519.0f};
        in.minGroundY = 1200.0f;
        RetailLight light;
        EvaluateRetailLight(in, &light);
        const bool sun = hour >= 6.0f && hour < 22.0f;
        Vec3f clear = {}, half = {};
        Near("sun", "shines", SunColorThroughSmoke(light, in.eye, 1.0f, smoke, 0.06f, &clear) ? 1.0 : 0.0, sun ? 1.0 : 0.0, 0.0);
        if (sun)
        {
            Near("sun", "no smoke, red", clear.x, light.sunColor.x, 1e-3);
            Near("sun", "no smoke, green", clear.y, light.sunColor.y, 1e-3);
            Near("sun", "no smoke, blue", clear.z, light.sunColor.z, 1e-2);
            // Half the light comes through: midway between the plain disc and smoke that lets nothing through.
            Vec3f none = {};
            SunColorThroughSmoke(light, in.eye, 0.5f, smoke, 0.06f, &half);
            SunColorThroughSmoke(light, in.eye, 0.0f, smoke, 0.06f, &none);
            // What the shader makes of it, the air in the light's own colour included: half the plain disc and half the smoke.
            const float* to = light.scatter[10];
            const Vec3f at = {in.eye.x + to[0] * kSunDistanceMeters, in.eye.y + to[1] * kSunDistanceMeters, in.eye.z + to[2] * kSunDistanceMeters};
            auto shown = [&](const Vec3f& color) {
                RetailLight l = light;
                l.sunColor = color;
                Vec3f e, i;
                RetailScatter(l, in.eye, at, &e, &i);
                return Vec3f{1000.0f * color.x * e.x + i.x, 1000.0f * color.y * e.y + i.y, 1000.0f * color.z * e.z + i.z};
            };
            if (hour < 21.0f) // later the air differs too much between the corners of the disc for its middle to tell
            {
                const Vec3f disc = shown(light.sunColor), behind = shown(half);
                Near("sun", "shown red", behind.x / (0.5f * disc.x + 0.5f * smoke.x / 0.06f), 1.0, 0.05);
                Near("sun", "shown green", behind.y / (0.5f * disc.y + 0.5f * smoke.y / 0.06f), 1.0, 0.05);
                Near("sun", "shown blue", behind.z / (0.5f * disc.z + 0.5f * smoke.z / 0.06f), 1.0, 0.05);
            }
            Near("sun", "half of it, red", half.x, 0.5 * (clear.x + none.x), 1e-3);
            Near("sun", "half of it, green", half.y, 0.5 * (clear.y + none.y), 1e-3);
            Near("sun", "dimmer", none.x < half.x && half.x < clear.x ? 1.0 : 0.0, 1.0, 0.0);
        }
        in.weather.cloud = 1.0f;
        EvaluateRetailLight(in, &light);
        Near("sun", "clouds", SunColorThroughSmoke(light, in.eye, 0.5f, smoke, 0.06f, &half) ? 1.0 : 0.0, 0.0, 0.0);
    }
}

// `suntone` 5: no second disc while it looks like the sky on the display, all of it when it is clearly another colour, no jump between.
static void TestSunAsSeen()
{
    const Vec3f smoke = {1.24f, 0.3f, 0.12f};
    const float exposure = 0.121f, noDiff[3] = {1.0f, 1.0f, 0.9f}, red[3] = {1.0f, 0.6f, 0.2f};
    Near("sun", "same colour", SunStandsOut(noDiff, noDiff), 0.0, 0.0);
    Near("sun", "another colour", SunStandsOut(noDiff, red), 1.0, 0.0);
    float last[3] = {}, largest = 0.0f;
    bool had = false, begun = false;
    for (float hour = 18.0f; hour < 21.0f; hour += 0.005f)
    {
        RetailLightInputs in;
        in.hour = hour;
        in.eye = {4242.0f, 1291.0f, 35519.0f};
        in.minGroundY = 1200.0f;
        RetailLight light;
        EvaluateRetailLight(in, &light);
        Vec3f color = {};
        const bool drawn = SunColorThroughSmoke(light, in.eye, 0.6f, smoke, exposure, &color, true, true);
        if (hour < 18.6f)
            Near("sun", "none by day", drawn ? 1.0 : 0.0, 0.0, 0.0);
        begun |= drawn;
        if (drawn)
        {
            const float* to = light.scatter[10];
            RetailLight l = light;
            l.sunColor = color;
            Vec3f e, i;
            RetailScatter(l, in.eye, {in.eye.x + to[0] * kSunDistanceMeters, in.eye.y + to[1] * kSunDistanceMeters, in.eye.z + to[2] * kSunDistanceMeters}, &e, &i);
            const float now[3] = {DisplayCurve((1000.0f * color.x * e.x + i.x) * exposure), DisplayCurve((1000.0f * color.y * e.y + i.y) * exposure),
                                  DisplayCurve((1000.0f * color.z * e.z + i.z) * exposure)};
            for (int c = 0; c < 3; ++c)
            {
                if (had)
                    largest = fmaxf(largest, fabsf(now[c] - last[c]));
                last[c] = now[c];
            }
        }
        had = drawn;
    }
    Near("sun", "there in the evening", begun && had ? 1.0 : 0.0, 1.0, 0.0);
    Near("sun", "largest step in 18 seconds", largest, 0.0, 0.02);
    printf("sun as seen: largest step %.4f\n", static_cast<double>(largest));
}

// The disc behind thin smoke (suntone 2) hangs on this: it must fall evenly, without a jump, until the sun is gone.
static void TestSunGreenToRed()
{
    float last = 1.0f;
    for (float hour = 20.5f; hour < 21.95f; hour += 0.01f)
    {
        RetailLightInputs in;
        in.hour = hour;
        in.eye = {4242.0f, 1291.0f, 35519.0f};
        in.minGroundY = 1200.0f;
        RetailLight light;
        EvaluateRetailLight(in, &light);
        const float now = SunGreenToRed(light, in.eye);
        Near("sun", "green over red falls", now <= last + 1e-4f && (last > 0.9f || last - now < 0.01f) ? 1.0 : 0.0, 1.0, 0.0);
        last = now;
    }
    Near("sun", "green over red at the end", last, 0.05, 0.005);
}

int main()
{
    TestFrames();
    TestSunGreenToRed();
    TestSunAsSeen();
    TestFogAir();
    TestHazeReach();
    TestSunThroughSmoke();
    TestClock();
    TestPlain();
    TestScatter();
    Near("ground", "minimum", RetailMinGround({0.0f, 0.0f, 0.0f}, Slope, nullptr, 5.0f), 680.0, 1e-3);
    Near("ground", "fallback", RetailMinGround({0.0f, 0.0f, 9000.0f}, Slope, nullptr, 5.0f), 5.0, 0.0);
    if (g_fail)
        return printf("retail_light_test: %d failures\n", g_fail), 1;
    printf("retail_light_test: OK\n");
    return 0;
}
