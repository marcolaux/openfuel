#include "fuelgx/world_animation.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "fuelgx/dpc_mesh.h"

namespace fuelgx
{

namespace
{

constexpr uint32_t kMostKeys = 65536u;

struct Reader
{
    const uint8_t* data;
    size_t size;
    size_t pos = 0u;
    bool ok = true;

    const uint8_t* Take(size_t bytes)
    {
        if (!ok || bytes > size - pos)
        {
            ok = false;
            return nullptr;
        }
        const uint8_t* const p = data + pos;
        pos += bytes;
        return p;
    }
    // u32 count, then the records
    const uint8_t* List(size_t recordBytes, uint32_t* count)
    {
        const uint8_t* const p = Take(4u);
        *count = 0u;
        if (!p)
            return nullptr;
        uint32_t n = 0u;
        std::memcpy(&n, p, 4u);
        if (n > kMostKeys)
        {
            ok = false;
            return nullptr;
        }
        const uint8_t* const records = Take(n * recordBytes);
        *count = records ? n : 0u;
        return records;
    }
};

template <typename T>
T Read(const uint8_t* p)
{
    T v;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

Vec3f Fixed3(const uint8_t* p)
{
    return {Read<int16_t>(p) / 4096.0f, Read<int16_t>(p + 2u) / 4096.0f, Read<int16_t>(p + 4u) / 4096.0f};
}

Vec3f Float3(const uint8_t* p) { return {Read<float>(p), Read<float>(p + 4u), Read<float>(p + 8u)}; }

// u16 type (8: steps), then {f32 time, s16 value[3], in[3], out[3], u16}
void ReadCurves(Reader* r, bool* steps, std::vector<WorldClip::CurveKey>* out)
{
    const uint8_t* const type = r->Take(2u);
    *steps = type && (type[0] & 8u) != 0u;
    uint32_t count = 0u;
    const uint8_t* p = r->List(24u, &count);
    for (uint32_t i = 0u; i < count; ++i, p += 24u)
        out->push_back({Read<float>(p), Fixed3(p + 4u), Fixed3(p + 10u), Fixed3(p + 16u)});
}

bool Holds(const WorldClip::Span& span, size_t keys) { return static_cast<size_t>(span.start) + span.count <= keys; }

WorldClip::Span ReadSpan(const uint8_t* p) { return {Read<uint16_t>(p), Read<uint16_t>(p + 2u)}; }

// Index of the key at or before `time`, and the share of the way to the next one
template <typename Key>
size_t FindKey(const Key* keys, size_t count, float time, float* share)
{
    size_t i = 0u;
    while (i + 1u < count && keys[i + 1u].time <= time)
        ++i;
    *share = 0.0f;
    if (i + 1u < count && time > keys[i].time)
        *share = (time - keys[i].time) / (keys[i + 1u].time - keys[i].time);
    return i;
}

// 0x007D4ED0, 0x007D6660
Vec3f SampleCurve(const std::vector<WorldClip::CurveKey>& all, const WorldClip::Span& span, bool steps, float time)
{
    const WorldClip::CurveKey* const keys = &all[span.start];
    float t = 0.0f;
    const size_t i = FindKey(keys, span.count, time, &t);
    const WorldClip::CurveKey& a = keys[i];
    if (t <= 0.0f || steps)
        return a.value;
    const WorldClip::CurveKey& b = keys[i + 1u];
    Vec3f out;
    for (int k = 0; k < 3; ++k)
    {
        const float p0 = (&a.value.x)[k], p1 = (&b.value.x)[k], m0 = (&a.out.x)[k], m1 = (&b.in.x)[k];
        (&out.x)[k] = (((2.0f * (p0 - p1) + m1 + m0) * t + 3.0f * (p1 - p0) - 2.0f * m0 - m1) * t + m0) * t + p0;
    }
    return out;
}

void SampleRotation(const std::vector<WorldClip::RotKey>& all, const WorldClip::Span& span, float time, float out[4])
{
    const WorldClip::RotKey* const keys = &all[span.start];
    float t = 0.0f;
    const size_t i = FindKey(keys, span.count, time, &t);
    const float* const a = keys[i].q;
    const float* const b = keys[t > 0.0f ? i + 1u : i].q;
    const float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    const float sign = dot < 0.0f ? -1.0f : 1.0f;
    float length = 0.0f;
    for (int k = 0; k < 4; ++k)
    {
        out[k] = a[k] + (sign * b[k] - a[k]) * t;
        length += out[k] * out[k];
    }
    length = length > 1.0e-12f ? 1.0f / std::sqrt(length) : 0.0f;
    for (int k = 0; k < 4; ++k)
        out[k] *= length;
}

void SetRotation(const float q[4], Mat4* m)
{
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    m->m[0] = 1.0f - 2.0f * (y * y + z * z);
    m->m[1] = 2.0f * (x * y + z * w);
    m->m[2] = 2.0f * (x * z - y * w);
    m->m[4] = 2.0f * (x * y - z * w);
    m->m[5] = 1.0f - 2.0f * (x * x + z * z);
    m->m[6] = 2.0f * (y * z + x * w);
    m->m[8] = 2.0f * (x * z + y * w);
    m->m[9] = 2.0f * (y * z - x * w);
    m->m[10] = 1.0f - 2.0f * (x * x + y * y);
}

void Product(const float a[4], const float b[4], float out[4]) // 0x00410260
{
    out[0] = a[0] * b[3] + b[0] * a[3] + a[2] * b[1] - a[1] * b[2];
    out[1] = a[1] * b[3] + b[1] * a[3] + a[0] * b[2] - a[2] * b[0];
    out[2] = a[2] * b[3] + a[3] * b[2] + a[1] * b[0] - b[1] * a[0];
    out[3] = a[3] * b[3] - (a[0] * b[0] + a[1] * b[1] + a[2] * b[2]);
}

} // namespace

void QuaternionOfAngles(const Vec3f& angles, float out[4])
{
    const float x[4] = {std::sin(0.5f * angles.x), 0.0f, 0.0f, std::cos(0.5f * angles.x)};
    const float y[4] = {0.0f, std::sin(0.5f * angles.y), 0.0f, std::cos(0.5f * angles.y)};
    const float z[4] = {0.0f, 0.0f, std::sin(0.5f * angles.z), std::cos(0.5f * angles.z)};
    float yz[4];
    Product(y, z, yz);
    Product(x, yz, out);
}

bool ParseWorldClip(const uint8_t* body, size_t size, WorldClip* out)
{
    if (!body || !out)
        return false;
    *out = WorldClip();
    Reader r{body, size};
    const uint8_t* const head = r.Take(12u); // f32 duration, f32 speed (always 1), u16 flags, u16
    if (!head)
        return false;
    out->duration = Read<float>(head);
    out->loops = (head[8] & 1u) != 0u;

    uint32_t count = 0u;
    const uint8_t* p = r.List(12u, &count); // f32 time, s16 quaternion of any length
    for (uint32_t i = 0u; i < count; ++i, p += 12u)
        out->rotations.push_back({Read<float>(p),
                                  {static_cast<float>(Read<int16_t>(p + 4u)), static_cast<float>(Read<int16_t>(p + 6u)),
                                   static_cast<float>(Read<int16_t>(p + 8u)), static_cast<float>(Read<int16_t>(p + 10u))}});
    p = r.List(40u, &count);
    for (uint32_t i = 0u; i < count; ++i, p += 40u)
        out->angles.push_back({Read<float>(p), Float3(p + 4u), Float3(p + 16u), Float3(p + 28u)});
    ReadCurves(&r, &out->scalesStep, &out->scales);
    ReadCurves(&r, &out->movesStep, &out->moves);

    // The bone of a message is known only after the tracks.
    std::vector<uint32_t> firstMessage; // of every group
    uint32_t groups = 0u;
    if (const uint8_t* const n = r.Take(4u))
        groups = Read<uint32_t>(n);
    for (uint32_t g = 0u; g < groups && r.ok; ++g)
    {
        const uint8_t* const time = r.Take(4u);
        p = r.List(20u, &count); // u32 message, sound, parameter, f32 volume, u32 particles
        firstMessage.push_back(static_cast<uint32_t>(out->messages.size()));
        for (uint32_t i = 0u; i < count; ++i, p += 20u)
        {
            WorldClip::Message m;
            m.time = Read<float>(time);
            switch (Read<uint32_t>(p))
            {
            case 0x0Cu: out->tailStart = m.time; break; // 0x007BC3D0
            case 0x0Du: out->tailEnd = m.time; break;
            case 0x20u: // 0x00517680
                m.kind = WorldClip::Message::Kind::Particles;
                m.name = Read<uint32_t>(p + 16u);
                out->messages.push_back(m);
                break;
            case 0x24u: // 0x007BC5C0
                m.name = Read<uint32_t>(p + 4u);
                m.volume = Read<float>(p + 12u);
                out->messages.push_back(m);
                break;
            default: break; // nothing to see or hear
            }
        }
    }
    firstMessage.push_back(static_cast<uint32_t>(out->messages.size()));
    if (out->tailStart < 0.0f || out->tailEnd <= out->tailStart)
        out->tailStart = out->tailEnd = -1.0f;

    // Keys of materials and of the visibility: colours and maps stay as they are in all clips of the game.
    const size_t sections[7] = {12u, 12u, 24u, 24u, 12u, 12u, 12u};
    for (size_t s = 0u; s < 7u; ++s)
    {
        r.Take(2u);
        p = r.List(sections[s], &count);
        for (uint32_t i = 0u; s == 5u && i < count; ++i, p += 12u)
            out->visibilityKeys.push_back({Read<float>(p), Read<int16_t>(p + 4u) != 0});
    }

    p = r.List(28u, &count); // u32 bone, s16, s16, {u16 start, count} x moves, rotations, angles, scales, messages
    for (uint32_t i = 0u; i < count; ++i, p += 28u)
    {
        WorldClip::Track t;
        t.boneCrc = Read<uint32_t>(p);
        t.move = ReadSpan(p + 8u);
        t.rotation = ReadSpan(p + 12u);
        t.angles = ReadSpan(p + 16u);
        t.scale = ReadSpan(p + 20u);
        const WorldClip::Span said = ReadSpan(p + 24u);
        if (!Holds(t.move, out->moves.size()) || !Holds(t.rotation, out->rotations.size()) ||
            !Holds(t.angles, out->angles.size()) || !Holds(t.scale, out->scales.size()) ||
            !Holds(said, firstMessage.size() - 1u))
            return false;
        for (uint32_t m = firstMessage[said.start]; said.count != 0u && m < firstMessage[said.start + said.count]; ++m)
            out->messages[m].boneCrc = t.boneCrc;
        out->tracks.push_back(t);
    }
    r.List(28u, &count); // materials
    p = r.List(12u, &count); // u32 mesh, u32, {u16 start, count}
    for (uint32_t i = 0u; i < count; ++i, p += 12u)
    {
        const WorldClip::VisibilityTrack t = {Read<uint32_t>(p), ReadSpan(p + 8u)};
        if (!Holds(t.keys, out->visibilityKeys.size()))
            return false;
        out->visibility.push_back(t);
    }
    r.List(12u, &count);
    if (!r.ok || r.pos != size || out->tracks.empty())
        return false;
    std::stable_sort(out->messages.begin(), out->messages.end(),
                     [](const WorldClip::Message& a, const WorldClip::Message& b) { return a.time < b.time; });
    return true;
}

float WorldClip::TimeAt(float played) const
{
    if (!(played > 0.0f) || duration <= 0.0f)
        return 0.0f;
    if (tailStart >= 0.0f)
        return played < tailEnd ? played : tailStart + std::fmod(played - tailEnd, tailEnd - tailStart);
    return loops ? std::fmod(played, duration) : std::min(played, duration);
}

bool WorldClip::MeshVisible(uint32_t mesh, float time) const
{
    for (const VisibilityTrack& t : visibility)
    {
        if (t.mesh != mesh || t.keys.count == 0u)
            continue;
        float share = 0.0f;
        const VisibilityKey* const keys = &visibilityKeys[t.keys.start];
        return keys[FindKey(keys, t.keys.count, time, &share)].visible;
    }
    return true;
}

bool EvalWorldClip(const PilotSkeleton& skel, const WorldClip& clip, float time, Mat4* out)
{
    if (!out || clip.tracks.empty())
        return false;
    for (size_t b = 0u; b < skel.bones.size(); ++b)
    {
        const PilotSkeletonBone& bone = skel.bones[b];
        const PilotSkeletonBone* const parent = bone.parent >= 0 ? &skel.bones[static_cast<size_t>(bone.parent)] : nullptr;
        Mat4 local = parent ? MultiplyAffine(bone.rest, parent->inverseRest) : bone.rest;
        const auto track = std::find_if(clip.tracks.begin(), clip.tracks.end(),
                                        [&](const WorldClip::Track& t) { return t.boneCrc == bone.nameCrc; });
        if (track != clip.tracks.end()) // 0x007A7390
        {
            float q[4];
            if (track->rotation.count != 0u)
                SampleRotation(clip.rotations, track->rotation, time, q);
            else if (track->angles.count != 0u)
                QuaternionOfAngles(SampleCurve(clip.angles, track->angles, false, time), q);
            if (track->rotation.count != 0u || track->angles.count != 0u)
                SetRotation(q, &local);
            if (track->scale.count != 0u)
            {
                const Vec3f s = SampleCurve(clip.scales, track->scale, clip.scalesStep, time);
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 3; ++j)
                        local.m[4 * i + j] *= (&s.x)[i];
            }
            if (track->move.count != 0u)
            {
                const Vec3f m = SampleCurve(clip.moves, track->move, clip.movesStep, time);
                local.m[12] = m.x;
                local.m[13] = m.y;
                local.m[14] = m.z;
            }
        }
        out[b] = parent ? MultiplyAffine(local, out[bone.parent]) : local;
    }
    return true;
}

} // namespace fuelgx
