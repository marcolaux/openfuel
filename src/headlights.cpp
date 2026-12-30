#include "fuelgx/headlights.h"

#include <cmath>

namespace fuelgx
{
namespace
{
Vec3f Add(const Vec3f& a, const Vec3f& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3f Sub(const Vec3f& a, const Vec3f& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3f Mul(const Vec3f& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Dot(const Vec3f& a, const Vec3f& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3f Unit(const Vec3f& a)
{
    const float len = std::sqrt(Dot(a, a));
    return len > 0.0f ? Mul(a, 1.0f / len) : Vec3f{0.0f, 0.0f, 1.0f};
}
float Saturate(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
} // namespace

HeadlightLamps AimHeadlights(const Vec3f lamp[2], const Vec3f& up, const Vec3f& forward)
{
    HeadlightLamps out;
    out.count = 2u;
    const Vec3f ahead = Unit(forward), above = Unit(up);
    Vec3f across = Unit(Sub(lamp[1], lamp[0]));
    for (uint32_t i = 0u; i < 2u; ++i)
    {
        out.pos[i] = lamp[i];
        const Vec3f outwards = Mul(across, i == 0u ? -1.0f : 1.0f);
        out.beam[i] = Unit(Add(Add(Mul(ahead, std::cos(kHeadlightPitchDown) * std::cos(kHeadlightToeOut)),
                                   Mul(outwards, std::cos(kHeadlightPitchDown) * std::sin(kHeadlightToeOut))),
                               Mul(above, -std::sin(kHeadlightPitchDown))));
    }
    return out;
}

HeadlightLamps MergeHeadlights(const HeadlightLamps& two)
{
    HeadlightLamps out = two;
    if (two.count < 2u)
        return out;
    out.count = 1u;
    out.pos[0] = Mul(Add(two.pos[0], two.pos[1]), 0.5f);
    out.beam[0] = Unit(Add(two.beam[0], two.beam[1]));
    return out;
}

void MakeHeadlightConstants(const HeadlightLamps& lamps, const Mat4& cameraWorld, float strength,
                            HeadlightConstants* out)
{
    const float* m = cameraWorld.m;
    const Vec3f right = {m[0], m[1], m[2]}, up = {m[4], m[5], m[6]}, forward = {m[8], m[9], m[10]};
    const Vec3f eye = {m[12], m[13], m[14]};
    for (uint32_t i = 0u; i < 2u; ++i)
    {
        const uint32_t j = i < lamps.count ? i : 0u;
        const Vec3f p = Sub(lamps.pos[j], eye);
        const Vec3f d = Mul(lamps.beam[j], -1.0f);
        const float pos[4] = {Dot(p, right), Dot(p, up), Dot(p, forward), kHeadlightIntensity * strength};
        const float dir[4] = {Dot(d, right), Dot(d, up), Dot(d, forward), 0.0f};
        for (uint32_t k = 0u; k < 4u; ++k)
        {
            out->pos[i][k] = pos[k];
            out->dir[i][k] = dir[k];
        }
    }
    const float inner = std::cos(kHeadlightInnerAngle), outer = std::cos(kHeadlightOuterAngle);
    const float full = kHeadlightInnerRadius * kHeadlightInnerRadius;
    out->value[0] = full;
    out->value[1] = 1.0f / (kHeadlightRadius * kHeadlightRadius - full);
    out->value[2] = -1.0f / (inner - outer);
    out->value[3] = inner / (inner - outer);
    for (uint32_t k = 0u; k < 3u; ++k)
        out->color[k] = kHeadlightColor[k];
    out->color[3] = 1.0f;
}

void MakeHeadlightVertexConstants(const HeadlightLamps& merged, const Mat4& cameraWorld, const Mat4& p, bool flipY,
                                  float gain, const Vec3f& sky, const Vec3f& sun, float range,
                                  float out[kHeadlightVertexRows][4])
{
    HeadlightConstants c;
    MakeHeadlightConstants(merged, cameraWorld, 1.0f, &c);
    const Vec3f axis = Mul(merged.beam[0], -1.0f);
    const float rows[kHeadlightVertexRows][4] = {
        {1.0f / p.m[0], (flipY ? -1.0f : 1.0f) / p.m[5], -p.m[8] / p.m[0], -p.m[9] / p.m[5]},
        {c.pos[0][0], c.pos[0][1], c.pos[0][2], c.value[0]},
        {c.dir[0][0], c.dir[0][1], c.dir[0][2], c.value[1]},
        {axis.x, axis.y, axis.z, c.value[2]},
        {c.value[3], gain, range > 0.0f ? range : 1.0e6f, 0.0f},
        {2.0f * kHeadlightIntensity * kHeadlightColor[0], 2.0f * kHeadlightIntensity * kHeadlightColor[1],
         2.0f * kHeadlightIntensity * kHeadlightColor[2], 0.0f},
        {sky.x, sky.y, sky.z, 0.0f},
        {sun.x, sun.y, sun.z, 0.0f}};
    for (uint32_t i = 0u; i < kHeadlightVertexRows; ++i)
        for (uint32_t k = 0u; k < 4u; ++k)
            out[i][k] = rows[i][k];
}

float EvalHeadlight(const HeadlightConstants& c, uint32_t lamp, const Vec3f& p, const Vec3f& n)
{
    const Vec3f o = Sub({c.pos[lamp][0], c.pos[lamp][1], c.pos[lamp][2]}, p);
    const Vec3f axis = {c.dir[lamp][0], c.dir[lamp][1], c.dir[lamp][2]};
    const float d = Dot(o, o);
    const Vec3f v = Unit(o);
    const float f = Dot(axis, v);
    const float facing = Saturate(f < 0.0f ? Dot(v, n) : Dot(axis, n));
    float r = Saturate(1.0f - (d - c.value[0]) * c.value[1]);
    r *= r;
    r *= r;
    r *= r;
    const float up = Saturate(0.33f - v.y * 0.67f - d * 0.5f);
    const float cone = 2.0f * up + (1.0f - 2.0f * up) * Saturate(1.0f - (f * c.value[2] + c.value[3]));
    return r * facing * cone * c.pos[lamp][3];
}

float HeadlightRange()
{
    const float brightest = kHeadlightColor[0] * kHeadlightIntensity;
    const float r = std::pow(1.0f / (64.0f * brightest), 0.125f);
    const float full = kHeadlightInnerRadius * kHeadlightInnerRadius;
    return std::sqrt(full + (1.0f - r) * (kHeadlightRadius * kHeadlightRadius - full));
}

WorldCullView MakeHeadlightCullView(const HeadlightLamps& lamps, float range, float viewportHeight)
{
    Vec3f pos = lamps.pos[0], beam = lamps.beam[0];
    if (lamps.count > 1u)
    {
        pos = Mul(Add(pos, lamps.pos[1]), 0.5f);
        beam = Add(beam, lamps.beam[1]);
    }
    beam = Unit(beam);
    const Vec3f side = Unit({beam.z, 0.0f, -beam.x});
    const Vec3f above = Unit({beam.y * side.z - beam.z * side.y, beam.z * side.x - beam.x * side.z,
                              beam.x * side.y - beam.y * side.x});
    const Vec3f eye = Sub(pos, Mul(beam, 0.6f)); // back so far that both lamps are inside
    Mat4 camera = {};
    const float rows[16] = {side.x, side.y, side.z, 0.0f, above.x, above.y, above.z, 0.0f,
                            beam.x, beam.y, beam.z, 0.0f, eye.x,   eye.y,   eye.z,   1.0f};
    for (uint32_t i = 0u; i < 16u; ++i)
        camera.m[i] = rows[i];
    Mat4 projection = {};
    projection.m[0] = 1.0f / std::tan(kHeadlightOuterAngle + kHeadlightToeOut);
    projection.m[5] = 1.0f / std::tan(kHeadlightOuterAngle);
    projection.m[10] = 1.0f;
    projection.m[11] = 1.0f;
    projection.m[14] = -0.1f;
    WorldCullView view = MakeWorldCullView(camera, projection, viewportHeight);
    view.viewDistance = range;
    view.lodHistory = false;
    return view;
}

} // namespace fuelgx
