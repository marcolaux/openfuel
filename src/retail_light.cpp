// Retail light model, see retail_light.h. Portable; the renderer part is at the end.
#include "fuelgx/retail_light.h"
#include "fuelgx/smoke_tone.h"

#ifdef __vita__
#include "fuelgx/gxm_gameshader.h"
#endif

#include <math.h>
#include <string.h>

namespace fuelgx
{
namespace
{

constexpr float kPi = 3.14159265358979f;

float Clamp01(float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }
float Max(float a, float b) { return a > b ? a : b; }
float Min(float a, float b) { return a < b ? a : b; }
float Dot(const Vec3f& a, const Vec3f& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float Length(const Vec3f& a) { return sqrtf(Dot(a, a)); }
Vec3f Scale(const Vec3f& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
Vec3f Mul(const Vec3f& a, const Vec3f& b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
Vec3f Mix(const Vec3f& a, const Vec3f& b, float wb) // a (1 - wb) + b wb
{
    return {a.x * (1.0f - wb) + b.x * wb, a.y * (1.0f - wb) + b.y * wb, a.z * (1.0f - wb) + b.z * wb};
}
Vec3f Normalize(const Vec3f& a)
{
    const float l = Length(a);
    return l > 1e-6f ? Scale(a, 1.0f / l) : Vec3f{0.0f, 1.0f, 0.0f};
}

// Colours of the light object (constructor 0x00781B60, 8 bit values).
constexpr Vec3f kSunHigh = {254.0f / 255.0f, 248.0f / 255.0f, 224.0f / 255.0f};
constexpr Vec3f kSunLow = {216.0f / 255.0f, 115.0f / 255.0f, 0.0f};
constexpr Vec3f kSkyHigh = {87.0f / 255.0f, 135.0f / 255.0f, 186.0f / 255.0f};
constexpr Vec3f kSkyLow = {142.0f / 255.0f, 115.0f / 255.0f, 112.0f / 255.0f};
constexpr Vec3f kWhite = {1.0f, 1.0f, 1.0f};

// 0x00781D70: light that passes the air at zenith angle `theta`, scaled to length 2. *norm gets the length before scaling.
Vec3f AirColor(float theta, bool day, float* norm)
{
    if (cosf(theta) < 0.0f)
        theta = kPi - theta;
    const float deg = theta * 57.29578f;
    const float mass = 1.0f / (cosf(theta) + 0.15f * powf(93.885f - deg, -1.253f));
    static const float kLambda[3] = {0.65f, 0.57f, 0.475f};
    float c[3];
    for (int i = 0; i < 3; ++i)
        c[i] = expf(powf(kLambda[i], -1.3f) * mass * -0.09239072f) * expf(powf(kLambda[i], -4.08f) * mass * -0.008735f);
    if (!day)
    {
        c[0] *= 0.1f;
        c[1] *= 0.1f;
        c[2] *= 0.5f;
    }
    const Vec3f t = {c[0], c[1], c[2]};
    const float l = Length(t);
    if (norm)
        *norm = l;
    return Scale(t, l > 1e-3f ? 2.0f / l : 2.0f);
}

// 0x007813D0: amount of air (exponential part of the two layers and the cloud layer) between two points.
float OpticalDepth(const RetailLight& l, const Vec3f& a, const Vec3f& b)
{
    const float (&s)[11][4] = l.scatter;
    const float hi = Max(a.y, b.y), lo = Min(a.y, b.y);
    const float inv1 = s[2][3], inv2 = s[1][3];
    const float h1 = hi * inv1, l1 = lo * inv1, h2 = hi * inv2, l2 = lo * inv2;
    const float ch1 = Min(h1, 1.0f), cl1 = Min(l1, 1.0f), ch2 = Min(h2, 1.0f), cl2 = Min(l2, 1.0f);
    const float part1 = Max(ch1 - cl1, inv1) / Max(h1 - l1, inv1);
    const float part2 = Max(ch2 - cl2, inv1) / Max(h2 - l2, inv1);
    const float len = Length({b.x - a.x, b.y - a.y, b.z - a.z});
    float sum = ((1.0f - 0.5f * (ch1 + cl1)) * part1 * s[1][1] + (1.0f - 0.5f * (ch2 + cl2)) * part2 * s[1][2]) * len;
    if (s[9][3] != 0.0f)
    {
        const float top = Min(Max(hi, s[0][1]), s[2][2]), bottom = Min(Max(lo, s[0][1]), s[2][2]);
        const float up = Clamp01((Max((b.y - a.y) / len, 0.0f) - 0.5f) * 4.8309174f);
        sum += s[9][3] * up * (top - bottom) / Max(hi - lo, 1.0f / 16384.0f) * len;
    }
    return sum;
}

float Saturate8(float x) // 1 - (1 - x)^8
{
    float q = 1.0f - x;
    q *= q;
    q *= q;
    return 1.0f - q * q;
}

// 0x006409D0 (weather to scatter parameters), 0x00780E10 (betas) and 0x007816C0 (constant block).
// toLight: the sun or moon above the horizon, as in C_SCATTERCONSTANTS3 of the original.
void FillScatter(const RetailLightInputs& in, const Vec3f& toLight, RetailLight* o)
{
    float (&s)[11][4] = o->scatter;
    const float cloud = in.weather.cloud, fog = in.weather.fog;
    static const float kWave[3] = {1538461.5f, 1754386.0f, 2105263.25f}; // 1 / wave length
    static const float kMieK[3] = {0.685f, 0.679f, 0.67f};
    constexpr float kRayleigh = 0.05f, kMie = 0.0005f;
    for (int i = 0; i < 3; ++i)
    {
        const float k2 = kWave[i] * kWave[i];
        // k^4 does not overflow a float (2e25), the products below do not underflow in this order.
        s[3][i] = k2 * k2 * 1.2444614e-28f * kRayleigh;
        s[4][i] = k2 * k2 * 7.4273315e-30f * kRayleigh;
        s[5][i] = k2 * kMieK[i] * 3.5407335e-15f * kMie;
        s[6][i] = k2 * 5.635252e-16f * kMie;
        s[7][i] = s[3][i] + s[5][i];
        s[8][i] = 1.0f / s[7][i];
    }
    s[3][3] = s[4][3] = s[5][3] = s[6][3] = 1.0f;
    s[7][3] = 2.0f;
    s[8][3] = 100000.0f;

    constexpr float kG = 0.9f;
    s[9][0] = 1.0f - kG * kG;
    s[9][1] = 1.0f + kG;
    s[9][2] = 2.0f * kG;
    s[9][3] = 50.0f * cloud;

    const float f2 = fog * fog, f8 = f2 * f2 * f2 * f2;
    s[10][0] = toLight.x;
    s[10][1] = toLight.y;
    s[10][2] = toLight.z;
    s[10][3] = 0.9f * (1.0f - f8) * cloud * (2.0f - fabsf(cloud));

    const float haze = in.hazeScale > 0.0f ? in.hazeScale : 1.0f;
    s[1][0] = 1.442695f;
    s[1][1] = (in.rootFog ? 0.7f + 500.0f * sqrtf(Max(fog, 0.0f)) : FogAir(fog)) * haze;
    s[1][2] = 5.0f * (in.humidity + 1.0f) * haze;
    s[1][3] = 1.0f / Max(in.minGroundY + 1000.0f, 1.0f);

    s[2][0] = 1.0f;
    s[2][1] = 45.0f;
    s[2][2] = in.minGroundY + 400.0f + 2000.0f;
    s[2][3] = 1e-4f;

    s[0][1] = Min(Max(in.minGroundY + 400.0f, in.eye.y + 100.0f), 1500.0f);
    const Vec3f sunPos = {in.eye.x + toLight.x * 10000.0f, in.eye.y + toLight.y * 10000.0f,
                          in.eye.z + toLight.z * 10000.0f};
    const float beta = s[7][0] + s[7][1] + s[7][2];
    const float through = powf(2.0f, OpticalDepth(*o, in.eye, sunPos) * beta * s[1][0] * -0.33f);
    s[0][0] = Max(Saturate8(Saturate8(through)), 0.1f);
    s[0][2] = 4.0f * s[0][0];
    s[0][3] = 0.0f;
}

} // namespace

Vec3f RetailSunDirection(float hour)
{
    float f = hour / 24.0f;
    f -= floorf(f);
    float p;
    if (f >= 0.25f && f <= 0.9166667f) // 06:00 .. 22:00
        p = (f - 0.25f) * 0.75f + 0.25f;
    else
        p = (f < 0.9166667f ? f + 0.0833333f : f - 0.9166667f) * 1.5f + 0.75f;
    const float t = 2.0f * kPi * p - 0.5f * kPi;
    return {cosf(t), sinf(t) * cosf(0.75f), sinf(t) * sinf(0.75f)};
}

float RetailHourFromSun(const Vec3f& sunDir)
{
    const float t = atan2f(sunDir.y * cosf(0.75f) + sunDir.z * sinf(0.75f), sunDir.x);
    return 6.0f + Max(t, 0.0f) * (180.0f / kPi) / 11.25f;
}

void EvaluateRetailLight(const RetailLightInputs& in, RetailLight* out)
{
    if (!out)
        return;
    RetailLight o;
    const Vec3f raw = RetailSunDirection(in.hour);
    o.sunDir = raw;
    o.day = raw.y > 0.0f;
    o.shadows = RetailShadowHour(in.hour);
    const Vec3f above = Normalize({raw.x, Max(fabsf(raw.y), 0.05f), raw.z});
    o.lightDir = Normalize({above.x, above.y + 0.25f, above.z});
    const Vec3f flat = Normalize({raw.x, 0.0f, raw.z});
    o.skyDir = Normalize({0.3f * flat.x, 1.0f, 0.3f * flat.z});

    const float theta = 0.5f * kPi - atan2f(above.y, sqrtf(above.x * above.x + above.z * above.z));
    const float c = cosf(theta), low = 1.0f - c;
    float norm = 1.0f;
    const Vec3f air = AirColor(theta, o.day, &norm);
    const float low4 = low * low * low * low;
    o.sunColor = Mul(Scale(air, 2.0f), in.plain ? kWhite : Mix(kSunHigh, kSunLow, low4)); // 0x00781F50

    const Vec3f airSky = AirColor(0.8f * theta, o.day, nullptr);
    const Vec3f sky = in.plain ? kWhite : Mix(kSkyHigh, kSkyLow, low);
    o.ambient = Mul(Scale(airSky, 2.0f), sky); // 0x00782080

    FillScatter(in, above, &o);
    const float haze = 1.2f + 0.3f * o.scatter[10][3]; // 0x00782200
    o.skyColor = {o.ambient.x * (sky.x + 2.5f * low) * 0.9f * haze, o.ambient.y * (sky.y + 2.5f * low) * 0.9f * haze,
                  o.ambient.z * (sky.z + 2.5f * low) * haze};

    // Exposure block of the viewport.
    const float y = Clamp01(raw.y), ny = 1.0f - y;
    const float s = 1.0f - ny * ny * ny * ny;
    const float cloud = in.weather.cloud;
    float lum = (1.0f - s) * 0.1f + s * (o.day ? 0.5f : 0.1f);
    lum *= 1.0f - (2.0f - fabsf(s)) * cloud * s * 0.25f;
    o.screenLum = lum;
    o.toneMapping = {0.9f, 25.0f, 0.33f * lum, 20.0f * lum};
    const float dusk = powf(1.0f - Clamp01(4.0f * raw.y), 64.0f);
    o.blueShift = {0.4f, 0.5f, 1.0f, 10.0f - 9.5f * dusk};
    o.bloom = {3.0007701f * lum, 5.00006f, 0.2f, 0.200004f};
    o.skyColorW = 1.0f / (Max(o.day ? norm : 0.5f * norm, 0.5f) * o.blueShift.w); // floor of 0x00781BD0, day and night
    *out = o;
}

float RetailMinGround(const Vec3f& eye, RetailHeightFn height, void* user, float fallback)
{
    float best = 0.0f;
    bool any = false;
    for (int iz = -2; iz <= 2 && height; ++iz)
        for (int ix = -2; ix <= 2; ++ix)
        {
            float y = 0.0f;
            if (!height(user, eye.x + 1000.0f * (float)ix, eye.z + 1000.0f * (float)iz, &y))
                continue;
            if (!any || y < best)
                best = y;
            any = true;
        }
    return any ? best : fallback;
}

void RetailScatter(const RetailLight& l, const Vec3f& eye, const Vec3f& pos, Vec3f* extinction, Vec3f* inscatter)
{
    const float (&s)[11][4] = l.scatter;
    Vec3f look = {eye.x - pos.x, eye.y - pos.y, eye.z - pos.z};
    const float len = Length(look);
    look = len > 1e-6f ? Scale(look, 1.0f / len) : Vec3f{0.0f, 0.0f, 1.0f};
    const float cosTheta = Dot(look, {s[10][0], s[10][1], s[10][2]});

    // scatterintegral
    const float py = 0.25f + Max(pos.y, 0.0f);
    const float hi = Max(py, eye.y), lo = Min(py, eye.y), inv = s[2][3];
    const float hx = hi * inv, lx = lo * inv, hz = hi * s[1][3], lz = lo * s[1][3];
    const float chx = Min(hx, 1.0f), clx = Min(lx, 1.0f), chz = Min(hz, 1.0f), clz = Min(lz, 1.0f);
    const float px = Max(chx - clx, inv) / Max(hx - lx, inv), pz = Max(chz - clz, inv) / Max(hz - lz, inv);
    float density = ((1.0f - 0.5f * (chx + clx)) * px * s[1][1] + (1.0f - 0.5f * (chz + clz)) * pz * s[1][2]) * len;
    const float top = Min(Max(hi, s[0][1]), s[2][2]), bottom = Min(Max(lo, s[0][1]), s[2][2]);
    density += len * (top - bottom) / Max(hi - lo, 1.0f / 16384.0f) * s[9][3];

    // scatteringfinish
    const float behind = Min(0.0f, cosTheta);
    const float phase1 = 1.0f + behind * behind;
    const float hg = 1.0f / (s[9][1] + s[9][2] * cosTheta);
    const float phase2 = s[9][0] * hg * hg;
    float thick = Max(0.0f, 1.0f + Min(look.y, 0.0f));
    thick *= thick;
    thick *= thick;
    thick *= thick;
    thick = 1.0f - s[10][3] + thick * s[10][3];
    float toSun = 0.5f - 0.5f * cosTheta;
    toSun = Clamp01(toSun * toSun);
    const float sun[3] = {l.sunColor.x, l.sunColor.y, l.sunColor.z};
    float e[3], in[3];
    for (int i = 0; i < 3; ++i)
    {
        e[i] = powf(2.0f, -s[7][i] * s[1][0] * density);
        in[i] = (s[4][i] * phase1 + s[6][i] * phase2) * s[8][i] * (1.0f - e[i]) * thick;
        in[i] *= (sun[i] * toSun + 1.0f - toSun) * s[2][1];
    }
    const Vec3f ext = {e[0], e[1], e[2]};
    if (extinction)
        *extinction = Scale(ext, sqrtf(Length(ext)));
    if (inscatter)
        *inscatter = {in[0], in[1], in[2]};
}

float RetailHazeReach(const RetailLight& light, const Vec3f& eye, float left, float farthest)
{
    const auto through = [&](float distance) {
        Vec3f ext;
        RetailScatter(light, eye, {eye.x + distance, eye.y, eye.z}, &ext, nullptr);
        return Max(ext.x, Max(ext.y, ext.z));
    };
    if (!(left > 0.0f) || through(farthest) >= left)
        return farthest;
    float lo = 0.0f, hi = farthest;
    for (int i = 0; i < 12; ++i)
    {
        const float mid = 0.5f * (lo + hi);
        (through(mid) >= left ? lo : hi) = mid;
    }
    return hi;
}

Vec3f RetailToneMap(const Vec3f& hdr, float exposure)
{
    auto curve = [&](float c) {
        const float x = Max(c, 0.0f) * exposure, v = x * (1.0f + x * (1.0f + x * (1.0f + x)));
        return v / (1.0f + v);
    };
    return {curve(hdr.x), curve(hdr.y), curve(hdr.z)};
}

namespace
{
RetailLight g_currentLight;
}
void SetCurrentRetailLight(const RetailLight& light) { g_currentLight = light; }
const RetailLight& CurrentRetailLight() { return g_currentLight; }

float SunGreenToRed(const RetailLight& l, const Vec3f& eye)
{
    Vec3f through;
    RetailScatter(l, eye, {eye.x + l.scatter[10][0] * kSunDistanceMeters, eye.y + l.scatter[10][1] * kSunDistanceMeters,
                           eye.z + l.scatter[10][2] * kSunDistanceMeters}, &through, nullptr);
    return l.sunColor.y * through.y / Max(l.sunColor.x * through.x, 1.0e-9f);
}

float SunStandsOut(const float disc[3], const float sky[3])
{
    constexpr float kFrom = 0.04f, kAll = 0.2f;
    float most = 0.0f;
    for (int c = 0; c < 3; ++c)
        most = Max(most, fabsf(disc[c] - sky[c]));
    const float t = Clamp01((most - kFrom) / (kAll - kFrom));
    return t * t * (3.0f - 2.0f * t);
}

bool SunColorThroughSmoke(const RetailLight& l, const Vec3f& eye, float through, const Vec3f& smoke, float exposure, Vec3f* color,
                          bool withAir, bool asSeen)
{
    if (!(l.blueShift.w > 1.5f) || !(exposure > 0.0f)) // up to that the shader mixes in the moon
        return false;
    // The shader works at the corners of the quad: near the horizon the air at the upper ones is much clearer than in the middle.
    const Vec3f to = {l.scatter[10][0], l.scatter[10][1], l.scatter[10][2]};
    const float level = sqrtf(to.x * to.x + to.z * to.z);
    if (!(level > 1.0e-3f))
        return false;
    const Vec3f up = {-to.x * to.y / level, level, -to.z * to.y / level};
    // Whether there is a disc at all is asked in its middle: at the horizon the lower corners let light through under any clouds.
    Vec3f middle;
    RetailScatter(l, eye, {eye.x + to.x * kSunDistanceMeters, eye.y + to.y * kSunDistanceMeters, eye.z + to.z * kSunDistanceMeters}, &middle,
                  nullptr);
    const float direct = 1000.0f * exposure * Max(l.sunColor.x * middle.x, Max(l.sunColor.y * middle.y, l.sunColor.z * middle.z));
    if (!(direct > 0.25f))
        return false;
    RetailLight dark = l; // the air without the sun's colour
    dark.sunColor = {0.0f, 0.0f, 0.0f};
    float through3[3] = {}, sky[3] = {}, plain[3] = {};
    for (int side = -1; side <= 1; side += 2)
    {
        const float h = 0.5f * kSunSideMeters * static_cast<float>(side);
        const Vec3f at = {eye.x + to.x * kSunDistanceMeters + up.x * h, eye.y + to.y * kSunDistanceMeters + up.y * h,
                          eye.z + to.z * kSunDistanceMeters + up.z * h};
        Vec3f extinction, inscatter, unlit;
        RetailScatter(l, eye, at, &extinction, &inscatter);
        RetailScatter(dark, eye, at, nullptr, &unlit);
        const float e[3] = {extinction.x, extinction.y, extinction.z}, i[3] = {inscatter.x, inscatter.y, inscatter.z};
        const float u[3] = {unlit.x, unlit.y, unlit.z};
        for (int c = 0; c < 3; ++c)
        {
            plain[c] += 0.5f * u[c];
            through3[c] += 0.5f * e[c];
            sky[c] += 0.5f * i[c];
        }
    }
    const float sun[3] = {l.sunColor.x, l.sunColor.y, l.sunColor.z}, veil[3] = {smoke.x, smoke.y, smoke.z};
    float strength = 1.0f, covered[3] = {};
    if (asSeen)
    {
        float disc[3], beside[3];
        for (int c = 0; c < 3; ++c)
        {
            disc[c] = DisplayCurve(fminf((sun[c] * 1000.0f * through3[c] + sky[c]) * exposure, 1.0f));
            beside[c] = DisplayCurve(fminf(sky[c] * exposure, 1.0f));
        }
        strength = SunStandsOut(disc, beside);
        if (!(strength > 0.0f))
            return false;
        // What the smoke alone shows there. The quad cannot be made transparent, so its colour goes over to this one.
        const SmokeBehind behind({sky[0] * exposure, sky[1] * exposure, sky[2] * exposure});
        const ScreenedSmoke pile = ScreenSmoke(smoke, 1.0f - through, 1.0f, behind, 1.0f);
        const float light[3] = {pile.light.x, pile.light.y, pile.light.z};
        for (int c = 0; c < 3; ++c)
            covered[c] = light[c] * (1.0f - beside[c]) + beside[c] * (1.0f - pile.cover);
    }
    float out[3];
    for (int c = 0; c < 3; ++c)
    {
        // What one unit of the light's colour gives. The shader colours the air with it too, towards the sun nearly all of it. Left
        // out of here, a colour below zero took the air's blue away: a pure yellow disc in a white sky (18:30).
        const float air = withAir && sun[c] > 1.0e-4f ? (sky[c] - plain[c]) / sun[c] : 0.0f;
        const float shader = 1000.0f * through3[c] + air;
        float wanted = through * (sun[c] * 1000.0f * through3[c] + sky[c]) + (1.0f - through) * veil[c] / exposure;
        if (strength < 1.0f)
        {
            const float shown = covered[c] + strength * (DisplayCurve(fminf(wanted * exposure, 1.0f)) - covered[c]);
            // The part above white comes in with it: the corners of the quad differ, and without it they jumped at full strength.
            const float above = fminf(fmaxf(wanted * exposure - 1.0f, 0.0f), 1.0f), square = strength * strength;
            wanted = (InverseDisplayCurve(shown) + square * square * above) / exposure;
        }
        // Little of a colour comes through the air: its light has no hold there and stays as it is.
        out[c] = shader > 0.05f ? fminf(fmaxf((wanted - (withAir ? plain[c] : sky[c])) / shader, -100.0f), 100.0f) : sun[c];
    }
    *color = {out[0], out[1], out[2]};
    return true;
}

#ifdef __vita__
uint8_t RetailSceneVariant() { return gameshader::IsShadowMapEnabled() ? 7u : 6u; }

namespace
{
float g_shadowPlainDepth = INFINITY, g_farSliceDepth = INFINITY;
}
void SetShadowPlainDepth(float depth) { g_shadowPlainDepth = depth; }
float ShadowPlainDepth() { return g_shadowPlainDepth; }
void SetFarSliceDepth(float depth) { g_farSliceDepth = depth; }
float FarSliceDepth() { return g_farSliceDepth; }

namespace
{
void Put(uint8_t* block, uint32_t off, const Vec3f& v, float w)
{
    const float f[4] = {v.x, v.y, v.z, w};
    memcpy(block + off, f, sizeof(f));
}
} // namespace

void UploadRetailLight(Renderer* r, const RetailLight& l, float occlusion)
{
    if (!r)
        return;
    if (uint8_t* b = static_cast<uint8_t*>(r->AcquireStateBlock(4u)))
        memcpy(b + 0x10, l.scatter, sizeof(l.scatter));
    if (uint8_t* b = static_cast<uint8_t*>(r->AcquireStateBlock(14u)))
    {
        Put(b, 0x10u, {1.0f, 1.0f, 1.0f}, 1.0f); // gGouraudDefault
        Put(b, 0x20u, l.lightDir, 0.0f);
        Put(b, 0x30u, l.ambient, occlusion);
        Put(b, 0x40u, l.sunColor, 1.0f);
        Put(b, 0x50u, l.skyDir, 0.0f);
        Put(b, 0x60u, l.skyColor, l.skyColorW);
        Put(b, 0x70u, {0.0f, 0.0f, 0.0f}, 0.0f); // DSKY_AMBIENT
    }
    if (uint8_t* b = static_cast<uint8_t*>(r->AcquireStateBlock(15u)))
    {
        // Retail has no linear fog: 1 - dot(pos, plane) must stay 0 for every position.
        Put(b, 0x10u, {0.0f, 0.0f, 0.0f}, 1.0f);
        Put(b, 0x20u, {0.0f, 0.0f, 0.0f}, 0.0f);
    }
}
#endif

} // namespace fuelgx
