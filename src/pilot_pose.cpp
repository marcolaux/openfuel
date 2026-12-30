#include "fuelgx/pilot_pose.h"

#include <cmath>
#include <cstring>

#include "fuelgx/dpc_mesh.h"

namespace fuelgx
{

namespace
{

constexpr uint32_t kMaxClipKeys = 65536u;
constexpr size_t kMostBones = 256u; // of a skeleton

uint16_t Le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t Le32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24); }
float LeF32(const uint8_t* p)
{
    const uint32_t bits = Le32(p);
    float v = 0.0f;
    std::memcpy(&v, &bits, 4u);
    return v;
}

Vec3f Add(const Vec3f& a, const Vec3f& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3f Sub(const Vec3f& a, const Vec3f& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3f Mul(const Vec3f& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Dot(const Vec3f& a, const Vec3f& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3f Cross(const Vec3f& a, const Vec3f& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
float Length(const Vec3f& a) { return std::sqrt(Dot(a, a)); }
Vec3f Origin(const Mat4& m) { return {m.m[12], m.m[13], m.m[14]}; }
float Clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

Mat4 Identity()
{
    Mat4 m = {};
    m.m[0] = m.m[5] = m.m[10] = m.m[15] = 1.0f;
    return m;
}

// Inverse of a rotation with uniform scale and a translation.
Mat4 Inverse(const Mat4& m)
{
    const float s = m.m[0] * m.m[0] + m.m[1] * m.m[1] + m.m[2] * m.m[2];
    const float k = s > 1.0e-12f ? 1.0f / s : 0.0f;
    Mat4 r = {};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            r.m[i * 4 + j] = m.m[j * 4 + i] * k;
    for (int j = 0; j < 3; ++j)
        r.m[12 + j] = -(m.m[12] * r.m[j] + m.m[13] * r.m[4 + j] + m.m[14] * r.m[8 + j]);
    r.m[15] = 1.0f;
    return r;
}

struct LocalPose
{
    float q[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    Vec3f move = {0.0f, 0.0f, 0.0f};
    Vec3f scale = {1.0f, 1.0f, 1.0f};
};

Mat4 ToMatrix(const LocalPose& p)
{
    const float x = p.q[0], y = p.q[1], z = p.q[2], w = p.q[3];
    Mat4 m = {};
    m.m[0] = (1.0f - 2.0f * (y * y + z * z)) * p.scale.x;
    m.m[1] = 2.0f * (x * y + z * w) * p.scale.x;
    m.m[2] = 2.0f * (x * z - y * w) * p.scale.x;
    m.m[4] = 2.0f * (x * y - z * w) * p.scale.y;
    m.m[5] = (1.0f - 2.0f * (x * x + z * z)) * p.scale.y;
    m.m[6] = 2.0f * (y * z + x * w) * p.scale.y;
    m.m[8] = 2.0f * (x * z + y * w) * p.scale.z;
    m.m[9] = 2.0f * (y * z - x * w) * p.scale.z;
    m.m[10] = (1.0f - 2.0f * (x * x + y * y)) * p.scale.z;
    m.m[12] = p.move.x;
    m.m[13] = p.move.y;
    m.m[14] = p.move.z;
    m.m[15] = 1.0f;
    return m;
}

void BlendRotation(const float a[4], const float b[4], float t, float out[4])
{
    const float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    const float sign = dot < 0.0f ? -1.0f : 1.0f;
    float len = 0.0f;
    for (int i = 0; i < 4; ++i)
    {
        out[i] = a[i] + (sign * b[i] - a[i]) * t;
        len += out[i] * out[i];
    }
    len = len > 1.0e-12f ? 1.0f / std::sqrt(len) : 0.0f;
    for (int i = 0; i < 4; ++i)
        out[i] *= len;
}

// Along the shortest arc (0x00644E00)
void Slerp(const float a[4], const float b[4], float t, float out[4])
{
    const float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    const float angle = std::acos(Clamp(std::fabs(dot), 0.0f, 1.0f));
    if (angle < 1.0e-3f)
        return BlendRotation(a, b, t, out);
    const float k = 1.0f / std::sin(angle);
    const float ka = std::sin((1.0f - t) * angle) * k, kb = std::sin(t * angle) * (dot < 0.0f ? -k : k);
    for (int i = 0; i < 4; ++i)
        out[i] = a[i] * ka + b[i] * kb;
}

constexpr size_t kChestBone = 25u;

// Turns the bone about the vehicle's forward axis towards upright, then moves the remembered rotation towards that.
void PoseChest(const PilotChest& chest, const Mat4& parent, float q[4])
{
    const float len = std::sqrt(chest.up[0] * chest.up[0] + chest.up[1] * chest.up[1]);
    if (chest.upright && len > 1.0e-6f)
    {
        const float half = 0.5f * chest.share * std::atan2(-chest.up[0] / len, chest.up[1] / len);
        Vec3f axis = {parent.m[2], parent.m[6], parent.m[10]};
        const float axisLen = Length(axis);
        axis = Mul(axis, axisLen > 1.0e-12f ? std::sin(half) / axisLen : 0.0f);
        const float w = std::cos(half);
        const float turned[4] = {w * q[0] + axis.x * q[3] + axis.y * q[2] - axis.z * q[1],
                                 w * q[1] + axis.y * q[3] + axis.z * q[0] - axis.x * q[2],
                                 w * q[2] + axis.z * q[3] + axis.x * q[1] - axis.y * q[0],
                                 w * q[3] - axis.x * q[0] - axis.y * q[1] - axis.z * q[2]};
        std::memcpy(q, turned, sizeof(turned));
    }
    float next[4];
    Slerp(chest.memory, q, chest.follow, next);
    std::memcpy(chest.memory, next, sizeof(next));
    std::memcpy(q, next, sizeof(next));
}

Vec3f BlendVec(const Vec3f& a, const Vec3f& b, float t) { return Add(a, Mul(Sub(b, a), t)); }

// Index of the key at or before `time`, and the share of the next one. The keys are in the order of their times.
template <typename Key>
size_t FindKey(const Key* keys, size_t count, float time, float* outShare)
{
    *outShare = 0.0f;
    size_t i = 0u;
    for (size_t end = count; end - i > 1u;)
    {
        const size_t middle = i + (end - i) / 2u;
        (keys[middle].time <= time ? i : end) = middle;
    }
    if (i + 1u < count && time > keys[i].time)
        *outShare = (time - keys[i].time) / (keys[i + 1u].time - keys[i].time);
    return i;
}

void Unpack(const PilotClip::RotKey& k, float out[4])
{
    float len = 0.0f;
    for (int i = 0; i < 4; ++i)
        len += static_cast<float>(k.q[i]) * static_cast<float>(k.q[i]);
    len = len > 0.0f ? 1.0f / std::sqrt(len) : 0.0f;
    for (int i = 0; i < 4; ++i)
        out[i] = static_cast<float>(k.q[i]) * len;
}

LocalPose SampleTrack(const PilotClip& clip, const PilotClip::Track& track, float time)
{
    LocalPose p;
    float t = 0.0f;
    if (track.rotCount != 0u)
    {
        const PilotClip::RotKey* k = &clip.rotations[track.rotStart];
        const size_t i = FindKey(k, track.rotCount, time, &t);
        float a[4], b[4];
        Unpack(k[i], a);
        Unpack(k[t > 0.0f ? i + 1u : i], b);
        BlendRotation(a, b, t, p.q);
    }
    if (track.moveCount != 0u)
    {
        const PilotClip::VecKey* k = &clip.moves[track.moveStart];
        const size_t i = FindKey(k, track.moveCount, time, &t);
        p.move = BlendVec(k[i].value(), k[t > 0.0f ? i + 1u : i].value(), t);
    }
    if (track.scaleCount != 0u)
    {
        const PilotClip::VecKey* k = &clip.scales[track.scaleStart];
        const size_t i = FindKey(k, track.scaleCount, time, &t);
        p.scale = BlendVec(k[i].value(), k[t > 0.0f ? i + 1u : i].value(), t);
    }
    return p;
}

// `next`: where to look first. The tracks are mostly in the order of the bones.
const PilotClip::Track* FindTrack(const PilotClip& clip, uint32_t boneCrc, size_t* next)
{
    const size_t count = clip.tracks.size();
    for (size_t n = 0u, i = *next < count ? *next : 0u; n < count; ++n, i = i + 1u < count ? i + 1u : 0u)
        if (clip.tracks[i].boneCrc == boneCrc)
        {
            *next = i + 1u;
            return &clip.tracks[i];
        }
    return nullptr;
}

Mat4 RotationAbout(const Vec3f& pivot, const Vec3f& unitAxis, float cosA, float sinA)
{
    const Vec3f& a = unitAxis;
    const float c = cosA, s = sinA, t = 1.0f - c;
    Mat4 m = {};
    m.m[0] = t * a.x * a.x + c;       m.m[1] = t * a.x * a.y + s * a.z; m.m[2]  = t * a.x * a.z - s * a.y;
    m.m[4] = t * a.x * a.y - s * a.z; m.m[5] = t * a.y * a.y + c;       m.m[6]  = t * a.y * a.z + s * a.x;
    m.m[8] = t * a.x * a.z + s * a.y; m.m[9] = t * a.y * a.z - s * a.x; m.m[10] = t * a.z * a.z + c;
    for (int j = 0; j < 3; ++j)
        m.m[12 + j] = (&pivot.x)[j] - (pivot.x * m.m[j] + pivot.y * m.m[4 + j] + pivot.z * m.m[8 + j]);
    m.m[15] = 1.0f;
    return m;
}

// Bends the joint between `upper` and `lower` in its present plane until the end is as far away as the target, then
// turns the limb the shortest way onto the target; the end bone takes the target's pose and keeps its own scale.
void ReachTarget(const PilotSkeleton& skel, uint32_t upperCrc, uint32_t lowerCrc, uint32_t endCrc, const Mat4& target,
                 Mat4* bones)
{
    const int32_t upper = skel.FindBone(upperCrc), lower = skel.FindBone(lowerCrc), end = skel.FindBone(endCrc);
    if (upper < 0 || lower < 0 || end < 0)
        return;
    const Vec3f root = Origin(bones[upper]);
    const Vec3f joint = Origin(bones[lower]);
    const Vec3f a = Sub(joint, root), b = Sub(Origin(bones[end]), joint), goal = Sub(Origin(target), root);
    const float la = Length(a), lb = Length(b);
    if (la < 1.0e-4f || lb < 1.0e-4f || Length(goal) < 1.0e-4f)
        return;

    // How the bones move from the shoulder or hip, from the joint and from the end on.
    Mat4 byUpper = Identity(), byLower = Identity();
    const Vec3f bend = Cross(a, b);
    if (Length(bend) > 1.0e-6f)
    {
        const float dist = Clamp(Length(goal), std::fabs(la - lb), la + lb);
        const float now = std::atan2(Length(bend), Dot(a, b));
        const float want = std::acos(Clamp((dist * dist - la * la - lb * lb) / (2.0f * la * lb), -1.0f, 1.0f));
        byLower = RotationAbout(joint, Mul(bend, 1.0f / Length(bend)), std::cos(want - now), std::sin(want - now));
    }
    const Vec3f reach = Sub(Origin(MultiplyAffine(bones[end], byLower)), root);
    const Vec3f axis = Cross(reach, goal);
    const float scale = Length(reach) * Length(goal);
    if (Length(axis) > 1.0e-6f * scale)
        byUpper = RotationAbout(root, Mul(axis, 1.0f / Length(axis)), Dot(reach, goal) / scale, Length(axis) / scale);
    byLower = MultiplyAffine(byLower, byUpper);

    const Mat4 moved = MultiplyAffine(bones[end], byLower);
    Mat4 endPose = target;
    const float* m = moved.m;
    const float endScale = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
    for (int i = 0; i < 11; ++i)
        endPose.m[i] *= endScale;
    // Bones keep their length: a hand that cannot reach its place stops short of it.
    for (int i = 0; i < 3; ++i)
        endPose.m[12 + i] = moved.m[12 + i];
    const Mat4 byEnd = MultiplyAffine(byLower, MultiplyAffine(Inverse(moved), endPose));

    const Mat4* by[kMostBones] = {}; // a parent comes before its children
    for (size_t i = static_cast<size_t>(upper); i < skel.bones.size(); ++i)
    {
        const int32_t bone = static_cast<int32_t>(i), parent = skel.bones[i].parent;
        by[i] = bone == upper ? &byUpper : bone == lower ? &byLower : bone == end ? &byEnd : parent >= upper ? by[parent] : nullptr;
        if (by[i])
            bones[i] = MultiplyAffine(bones[i], *by[i]);
    }
}

} // namespace

PilotClip::VecKey::VecKey(float t, const Vec3f& value) : time(t)
{
    for (int i = 0; i < 3; ++i)
        v[i] = static_cast<int16_t>(std::lround((&value.x)[i] * 4096.0f));
}

PilotClip::RotKey::RotKey(float t, const Vec4f& unit) : time(t)
{
    for (int i = 0; i < 4; ++i)
        q[i] = static_cast<int16_t>(std::lround((&unit.x)[i] * 32767.0f));
}

bool ParsePilotClip(const uint8_t* body, size_t size, PilotClip* out)
{
    if (!body || !out || size < 20u)
        return false;
    *out = PilotClip();
    out->duration = LeF32(body);
    out->loops = (body[8] & 1u) != 0u;
    size_t pos = 12u; // f32 duration, f32 1.0, u16 flags, u16 0xFFFF

    const uint32_t rotCount = Le32(body + pos);
    pos += 4u;
    if (rotCount > kMaxClipKeys || rotCount * 12u + 4u > size - pos)
        return false;
    out->rotations.resize(rotCount);
    for (PilotClip::RotKey& k : out->rotations) // f32 time, s16 quaternion * 2000
    {
        k.time = LeF32(body + pos);
        for (int i = 0; i < 4; ++i)
            k.q[i] = static_cast<int16_t>(Le16(body + pos + 4u + 2u * i));
        pos += 12u;
    }
    if (Le32(body + pos) != 0u)
        return false;
    pos += 4u;

    std::vector<PilotClip::VecKey>* const vecSections[2] = {&out->scales, &out->moves};
    for (std::vector<PilotClip::VecKey>* section : vecSections)
    {
        if (size - pos < 6u)
            return false;
        const uint32_t count = Le32(body + pos + 2u);
        pos += 6u;
        if (count > kMaxClipKeys || count * 24u > size - pos)
            return false;
        section->resize(count);
        for (PilotClip::VecKey& k : *section) // f32 time, s16 value[3] * 4096, s16 tangents[6], u16 0xFFFF
        {
            k.time = LeF32(body + pos);
            for (int i = 0; i < 3; ++i)
                k.v[i] = static_cast<int16_t>(Le16(body + pos + 4u + 2u * i));
            pos += 24u;
        }
    }

    // Sections for morph targets and materials follow, which drivers do not use. The bone table after them is the first
    // place whose records number all the keys above without a gap.
    for (; pos + 32u <= size; pos += 2u)
    {
        const uint32_t count = Le32(body + pos);
        if (count == 0u || count > 256u || count * 28u > size - pos - 4u)
            continue;
        std::vector<PilotClip::Track> tracks(count);
        uint32_t moves = 0u, rots = 0u, scales = 0u;
        bool ok = true;
        for (uint32_t i = 0u; i < count && ok; ++i)
        {
            const uint8_t* r = body + pos + 4u + 28u * i; // u32 name, u32 id, u16 {start, count}[5]
            PilotClip::Track& t = tracks[i];
            t.boneCrc = Le32(r);
            t.moveStart = Le16(r + 8u);
            t.moveCount = Le16(r + 10u);
            t.rotStart = Le16(r + 12u);
            t.rotCount = Le16(r + 14u);
            t.scaleStart = Le16(r + 20u);
            t.scaleCount = Le16(r + 22u);
            ok = t.boneCrc != 0u && (t.moveCount == 0u || t.moveStart == moves) &&
                 (t.rotCount == 0u || t.rotStart == rots) && (t.scaleCount == 0u || t.scaleStart == scales);
            moves += t.moveCount;
            rots += t.rotCount;
            scales += t.scaleCount;
        }
        if (ok && rots != 0u && rots == out->rotations.size() && moves == out->moves.size() &&
            scales == out->scales.size())
        {
            out->tracks.swap(tracks);
            return true;
        }
    }
    return false;
}

int32_t PilotSkeleton::FindBone(uint32_t nameCrc) const
{
    for (size_t i = 0u; i < bones.size(); ++i)
        if (bones[i].nameCrc == nameCrc)
            return static_cast<int32_t>(i);
    return -1;
}

bool EvalClipPose(const PilotSkeleton& skel, const PilotClip& clip, float timeSec, Mat4* out)
{
    if (!out || clip.tracks.empty())
        return false;
    const float time = clip.duration > 0.0f ? std::fmod(std::fmax(timeSec, 0.0f), clip.duration) : 0.0f;
    size_t next = 0u;
    for (size_t b = 0u; b < skel.bones.size(); ++b)
    {
        const PilotSkeletonBone& bone = skel.bones[b];
        const PilotSkeletonBone* parent = bone.parent >= 0 ? &skel.bones[static_cast<size_t>(bone.parent)] : nullptr;
        const PilotClip::Track* track = FindTrack(clip, bone.nameCrc, &next);
        const Mat4 local = (track && track->rotCount != 0u) ? ToMatrix(SampleTrack(clip, *track, time))
                           : parent                         ? MultiplyAffine(bone.rest, parent->inverseRest)
                                                            : bone.rest;
        out[b] = parent ? MultiplyAffine(local, out[bone.parent]) : local;
    }
    return true;
}

bool EvalPilotPose(const PilotSkeleton& skel, const VehicleDriverMount& mount, const PilotPoseInput& in, Mat4* out)
{
    constexpr uint32_t kMostLayers = 8u;
    if (!out || !in.layers || in.layerCount == 0u || in.layerCount > kMostLayers || skel.bones.size() > kMostBones)
        return false;
    float times[kMostLayers];
    size_t next[kMostLayers] = {};
    for (uint32_t l = 0u; l < in.layerCount; ++l)
    {
        if (!in.layers[l].clip || in.layers[l].clip->tracks.empty())
            return false;
        const PilotClip& clip = *in.layers[l].clip;
        const float time = std::fmax(in.layers[l].time, 0.0f);
        times[l] = clip.duration <= 0.0f ? 0.0f : (clip.loops ? std::fmod(time, clip.duration) : std::fmin(time, clip.duration));
    }

    for (size_t b = 0u; b < skel.bones.size(); ++b)
    {
        const PilotSkeletonBone& bone = skel.bones[b];
        const PilotSkeletonBone* parent = bone.parent >= 0 ? &skel.bones[static_cast<size_t>(bone.parent)] : nullptr;
        LocalPose pose;
        bool posed = false;
        for (uint32_t l = 0u; l < in.layerCount; ++l)
        {
            const PilotClip& clip = *in.layers[l].clip;
            const PilotClip::Track* track = FindTrack(clip, bone.nameCrc, &next[l]);
            if (!track || track->rotCount == 0u)
                continue;
            const LocalPose p = SampleTrack(clip, *track, times[l]);
            if (!posed)
            {
                pose = p;
                posed = true;
                continue;
            }
            const float w = in.layers[l].weight;
            LocalPose mixed;
            Slerp(pose.q, p.q, w, mixed.q);
            mixed.move = BlendVec(pose.move, p.move, w);
            mixed.scale = BlendVec(pose.scale, p.scale, w);
            pose = mixed;
        }
        if (posed && b == kChestBone && in.chest && in.chest->memory && parent)
            PoseChest(*in.chest, out[bone.parent], pose.q);
        const Mat4 local = posed    ? ToMatrix(pose)
                           : parent ? MultiplyAffine(bone.rest, parent->inverseRest)
                                    : bone.rest;
        out[b] = parent ? MultiplyAffine(local, out[bone.parent]) : local;
    }

    if (!in.partPoses)
        return true;
    struct Limb { const DriverLimbTarget* target; uint32_t upper, lower, end; };
    const Limb limbs[4] = {
        {&mount.leftHand, 0x7BA38A61u, 0xA4B661D7u, 0x8918C9CAu},  // LEFTARM, LEFTFOREARM, LEFTHAND
        {&mount.rightHand, 0xCBFE7042u, 0xF732908Bu, 0x1CC80409u}, // RIGHTARM, RIGHTFOREARM, RIGHTHAND
        {&mount.leftFoot, 0x6A65CC37u, 0x04AE55DCu, 0xAD5E73E4u},  // LEFTUPLEG, LEFTLEG, LEFTFOOT
        {&mount.rightFoot, 0x3A39AABAu, 0xB4F3AFFFu, 0x388EBE27u}, // RIGHTUPLEG, RIGHTLEG, RIGHTFOOT
    };
    for (const Limb& limb : limbs)
    {
        if (limb.target->part < 0)
            continue;
        Mat4 target = MultiplyAffine(limb.target->inPart, in.partPoses[limb.target->part].toChassis);
        target.m[12] -= mount.seat.x;
        target.m[13] -= mount.seat.y;
        target.m[14] -= mount.seat.z;
        ReachTarget(skel, limb.upper, limb.lower, limb.end, target, out);
    }
    return true;
}

} // namespace fuelgx
