// src/pilot_fall.cpp, see include/fuelgx/pilot_fall.h
#include "fuelgx/pilot_fall.h"

#include <algorithm>
#include <cmath>

namespace fuelgx
{
namespace
{

using F = PilotFall;

constexpr float kGravity = 9.81f;
constexpr float kGrip = 0.6f;
constexpr float kNeck = 0.1f; // From the bone to the middle of the helmet
constexpr uint32_t kRounds = 8u;
constexpr float kLongestStep = 1.5f; // Metres a point may move in a step; more is a fault

// DpcNameId of LEFTARM, RIGHTARM, LEFTUPLEG, RIGHTUPLEG, HEAD, LEFTFOREARM, RIGHTFOREARM, LEFTHAND, RIGHTHAND, LEFTLEG,
// RIGHTLEG, LEFTFOOT, RIGHTFOOT
constexpr uint32_t kBones[F::kPoints] = {0x7BA38A61u, 0xCBFE7042u, 0x6A65CC37u, 0x3A39AABAu, 0xFE1DB489u, 0xA4B661D7u, 0xF732908Bu,
                                         0x8918C9CAu, 0x1CC80409u, 0x04AE55DCu, 0xB4F3AFFFu, 0xAD5E73E4u, 0x388EBE27u};
// The segment that hangs on each point; none on hands and feet, they belong to the one before
constexpr uint8_t kSegmentOf[F::kPoints] = {F::kUpperArm, F::kUpperArm + 1u, F::kThigh, F::kThigh + 1u, F::kHeadPart,
                                            F::kLowerArm, F::kLowerArm + 1u, F::kLowerArm, F::kLowerArm + 1u,
                                            F::kShin, F::kShin + 1u, F::kShin, F::kShin + 1u};
constexpr float kRadius[F::kPoints] = {0.12f, 0.12f, 0.12f, 0.12f, 0.13f, 0.06f, 0.06f, 0.05f, 0.05f, 0.07f, 0.07f, 0.06f, 0.06f};
constexpr float kGive[F::kPoints] = {0.4f, 0.4f, 0.35f, 0.35f, 0.7f, 1.0f, 1.0f, 1.2f, 1.2f, 0.8f, 0.8f, 1.0f, 1.0f}; // 1 / mass

// Pairs whose distance stays between two shares of that at the start
struct Pair
{
    uint8_t a, b;
    float least, most;
};
constexpr Pair kPairs[] = {
    {0, 1, 1.0f, 1.0f}, {2, 3, 1.0f, 1.0f}, {0, 2, 1.0f, 1.0f}, {1, 3, 1.0f, 1.0f}, {0, 3, 1.0f, 1.0f}, {1, 2, 1.0f, 1.0f},
    {4, 0, 0.9f, 1.1f}, {4, 1, 0.9f, 1.1f}, {4, 2, 0.9f, 1.03f}, {4, 3, 0.9f, 1.03f},
    {0, 5, 1.0f, 1.0f}, {5, 7, 1.0f, 1.0f}, {1, 6, 1.0f, 1.0f}, {6, 8, 1.0f, 1.0f},
    {2, 9, 1.0f, 1.0f}, {9, 11, 1.0f, 1.0f}, {3, 10, 1.0f, 1.0f}, {10, 12, 1.0f, 1.0f},
};
// Pairs that stay this far apart (metres)
struct Apart
{
    uint8_t a, b;
    float least;
};
constexpr Apart kApart[] = {{0, 7, 0.25f}, {1, 8, 0.25f}, {2, 11, 0.35f}, {3, 12, 0.35f}, {9, 10, 0.16f}, {11, 12, 0.14f},
                            {5, 2, 0.2f}, {6, 3, 0.2f}, {7, 8, 0.1f}, {9, 0, 0.3f}, {10, 1, 0.3f}, {7, 4, 0.2f}, {8, 4, 0.2f}};

Vec3f Add(const Vec3f& a, const Vec3f& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3f Sub(const Vec3f& a, const Vec3f& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3f Mul(const Vec3f& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Dot(const Vec3f& a, const Vec3f& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3f Cross(const Vec3f& a, const Vec3f& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
float Length(const Vec3f& a) { return std::sqrt(Dot(a, a)); }
Vec3f Unit(const Vec3f& a, const Vec3f& other)
{
    const float n = Length(a);
    return n > 1.0e-5f ? Mul(a, 1.0f / n) : other;
}
Vec3f Middle(const Vec3f& a, const Vec3f& b) { return Mul(Add(a, b), 0.5f); }
Vec3f Turn(const Vec3f& v, const Mat4& m)
{
    return {v.x * m.m[0] + v.y * m.m[4] + v.z * m.m[8], v.x * m.m[1] + v.y * m.m[5] + v.z * m.m[9],
            v.x * m.m[2] + v.y * m.m[6] + v.z * m.m[10]};
}

struct Frame // of the torso
{
    Vec3f left, up, front;
};
Frame TorsoFrame(const Vec3f* p)
{
    Frame f;
    f.up = Unit(Sub(Middle(p[0], p[1]), Middle(p[2], p[3])), {0.0f, 1.0f, 0.0f});
    const Vec3f side = Add(Sub(p[0], p[1]), Sub(p[2], p[3]));
    f.left = Unit(Sub(side, Mul(f.up, Dot(side, f.up))), {1.0f, 0.0f, 0.0f});
    f.front = Cross(f.left, f.up);
    return f;
}

// The shortest turn from one unit vector to another, row vectors
Mat4 ShortestTurn(const Vec3f& from, const Vec3f& to)
{
    Vec3f k = Cross(from, to);
    float c = Dot(from, to);
    if (c < -0.999f) // half a turn about anything across
    {
        k = Unit(Cross(from, std::fabs(from.x) < 0.7f ? Vec3f{1.0f, 0.0f, 0.0f} : Vec3f{0.0f, 1.0f, 0.0f}), {0.0f, 0.0f, 1.0f});
        Mat4 half = {};
        const float v[3] = {k.x, k.y, k.z};
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                half.m[4 * i + j] = 2.0f * v[i] * v[j] - (i == j ? 1.0f : 0.0f);
        half.m[15] = 1.0f;
        return half;
    }
    const float h = 1.0f / (1.0f + c);
    Mat4 m = {};
    m.m[0] = c + h * k.x * k.x;
    m.m[1] = h * k.x * k.y + k.z;
    m.m[2] = h * k.x * k.z - k.y;
    m.m[4] = h * k.x * k.y - k.z;
    m.m[5] = c + h * k.y * k.y;
    m.m[6] = h * k.y * k.z + k.x;
    m.m[8] = h * k.x * k.z + k.y;
    m.m[9] = h * k.y * k.z - k.x;
    m.m[10] = c + h * k.z * k.z;
    m.m[15] = 1.0f;
    return m;
}

void Hold(Vec3f* p, uint32_t a, uint32_t b, float least, float most)
{
    const Vec3f d = Sub(p[b], p[a]);
    const float n = Length(d);
    if (n < 1.0e-5f || (n >= least && n <= most))
        return;
    const Vec3f move = Mul(d, (n - (n < least ? least : most)) / (n * (kGive[a] + kGive[b])));
    p[a] = Add(p[a], Mul(move, kGive[a]));
    p[b] = Sub(p[b], Mul(move, kGive[b]));
}

// A face in the way of a point: it stays where Dot(at, normal) >= least.
struct Contact
{
    Vec3f normal;
    float least;
};
constexpr uint32_t kMaxContacts = 3u; // a corner

struct Contacts
{
    Contact c[kMaxContacts];
    float depth[kMaxContacts];
    uint32_t count = 0u;

    // Keeps the deepest; faces of one plane count once
    void Add(const Vec3f& normal, float least, const Vec3f& at)
    {
        const float d = least - Dot(at, normal);
        if (!(d > 0.0f))
            return;
        uint32_t to = count;
        for (uint32_t i = 0u; i < count; ++i)
            if (Dot(c[i].normal, normal) > 0.98f)
                to = i;
        if (to == kMaxContacts)
            for (uint32_t i = to = 0u; i < kMaxContacts; ++i)
                to = depth[i] < depth[to] ? i : to;
        if (to < count && depth[to] >= d)
            return;
        c[to] = {normal, least};
        depth[to] = d;
        count = std::max(count, to + 1u);
    }
};

Vec3f Load3(const float* v) { return {v[0], v[1], v[2]}; }

// The point of the triangle nearest to p
Vec3f NearestOn(const Vec3f& a, const Vec3f& b, const Vec3f& c, const Vec3f& p)
{
    const Vec3f ab = Sub(b, a), ac = Sub(c, a), ap = Sub(p, a);
    const float d1 = Dot(ab, ap), d2 = Dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f)
        return a;
    const Vec3f bp = Sub(p, b);
    const float d3 = Dot(ab, bp), d4 = Dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3)
        return b;
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
        return Add(a, Mul(ab, d1 / (d1 - d3)));
    const Vec3f cp = Sub(p, c);
    const float d5 = Dot(ab, cp), d6 = Dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6)
        return c;
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
        return Add(a, Mul(ac, d2 / (d2 - d6)));
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && d4 - d3 >= 0.0f && d5 - d6 >= 0.0f)
        return Add(b, Mul(Sub(c, b), (d4 - d3) / ((d4 - d3) + (d5 - d6))));
    const float share = 1.0f / (va + vb + vc);
    return Add(a, Add(Mul(ab, vb * share), Mul(ac, vc * share)));
}

// `from`, `to`: way of a point in this step
void MeetFace(const Vec3f& a, const Vec3f& b, const Vec3f& c, const Vec3f& from, const Vec3f& to, float radius, Contacts* out)
{
    const Vec3f cross = Cross(Sub(b, a), Sub(c, a));
    const float area = Length(cross);
    if (area < 1.0e-6f)
        return;
    Vec3f normal = Mul(cross, 1.0f / area);
    float start = Dot(Sub(from, a), normal), end = Dot(Sub(to, a), normal);
    if (start < 0.0f)
    {
        normal = Mul(normal, -1.0f);
        start = -start;
        end = -end;
    }
    if (end >= radius)
        return;
    // Where the point goes through the plane, or stands before it
    const Vec3f at = end < 0.0f ? Add(from, Mul(Sub(to, from), start / (start - end))) : to;
    const Vec3f off = Sub(at, NearestOn(a, b, c, at));
    if (Dot(off, off) > radius * radius)
        return;
    out->Add(normal, Dot(a, normal) + radius, to);
}

void MeetBox(const RetailObstacle& o, const Vec3f& centre, const Vec3f& from, const Vec3f& to, float radius, Contacts* out)
{
    const Vec3f a = Sub(from, centre), b = Sub(to, centre);
    float enter = 0.0f, leave = 1.0f, inside = -1.0e6f;
    int face = -1, nearest = 0;
    float side = 1.0f, nearestSide = 1.0f;
    for (int k = 0; k < 3; ++k)
    {
        const Vec3f axis = Load3(o.axis[k]);
        const float h = o.half[k] + radius, s = Dot(a, axis), e = Dot(b, axis);
        if (std::fabs(s) - h > inside)
        {
            inside = std::fabs(s) - h;
            nearest = k;
            nearestSide = s < 0.0f ? -1.0f : 1.0f;
        }
        if (std::fabs(s) <= h && std::fabs(e) <= h)
            continue;
        if (std::fabs(e - s) < 1.0e-6f)
            return;
        const float near = (s < e ? -h - s : h - s) / (e - s), far = (s < e ? h - s : -h - s) / (e - s);
        if (near > enter)
        {
            enter = near;
            face = k;
            side = s < e ? -1.0f : 1.0f;
        }
        leave = std::min(leave, far);
    }
    if (enter > leave || leave < 0.0f)
        return;
    if (face < 0) // it was in the box already: out by the nearest face
    {
        face = nearest;
        side = nearestSide;
    }
    const Vec3f normal = Mul(Load3(o.axis[face]), side);
    out->Add(normal, Dot(centre, normal) + o.half[face] + radius, to);
}

void MeetRound(const Vec3f& centre, float half, bool upright, const Vec3f& from, const Vec3f& to, float radius, Contacts* out)
{
    if (upright && to.y < centre.y - 0.5f)
        return;
    const Vec3f way = Sub(to, from);
    Vec3f a = Sub(from, centre), d = way;
    if (upright)
        a.y = d.y = 0.0f;
    const float dd = Dot(d, d);
    const float t = dd > 1.0e-9f ? std::clamp(-Dot(a, d) / dd, 0.0f, 1.0f) : 0.0f; // closest on the way
    const Vec3f closest = Add(a, Mul(d, t));
    if (Dot(closest, closest) > (half + radius) * (half + radius))
        return;
    const Vec3f normal = Unit(Dot(a, a) > 1.0e-6f ? a : Mul(d, -1.0f), {1.0f, 0.0f, 0.0f});
    out->Add(normal, Dot(centre, normal) + half + radius, to);
}

// All that the points meet between `before` and `at`
void FindContacts(const PilotFall& fall, const RetailObstacle* solids, int count, Contacts* contacts)
{
    for (uint32_t i = 0u; i < F::kPoints; ++i)
        contacts[i].count = 0u;
    for (int s = 0; s < count; ++s)
    {
        const RetailObstacle& o = solids[s];
        const Vec3f centre = Sub(Load3(o.centre), fall.origin);
        for (uint32_t i = 0u; i < F::kPoints; ++i)
        {
            const Vec3f &from = fall.before[i], &to = fall.at[i];
            if (o.shape == RetailShape::kBox)
                MeetBox(o, centre, from, to, kRadius[i], &contacts[i]);
            else if (o.shape == RetailShape::kSphere || o.shape == RetailShape::kTree)
                MeetRound(centre, o.half[0], o.shape == RetailShape::kTree, from, to, kRadius[i], &contacts[i]);
            for (int f = 0; o.shape == RetailShape::kFaces && f < o.faceCount; ++f)
                MeetFace(Sub(Load3(o.faces[f].a), fall.origin), Sub(Load3(o.faces[f].b), fall.origin),
                         Sub(Load3(o.faces[f].c), fall.origin), from, to, kRadius[i], &contacts[i]);
        }
    }
}

// Puts the point before the faces it met; it rubs along them
void Stop(const Contacts& contacts, const Vec3f& before, Vec3f* at)
{
    for (uint32_t k = 0u; k < contacts.count; ++k)
    {
        const Vec3f& n = contacts.c[k].normal;
        const float deep = contacts.c[k].least - Dot(*at, n);
        if (deep <= 0.0f)
            continue;
        *at = Add(*at, Mul(n, deep));
        const Vec3f moved = Sub(*at, before);
        const Vec3f slide = Sub(moved, Mul(n, Dot(moved, n)));
        const float way = Length(slide);
        *at = Sub(*at, Mul(slide, way > 1.0e-6f ? std::min(1.0f, kGrip * deep / way) : 0.0f));
    }
}

} // namespace

void PilotFallReach(const PilotFall& fall, Vec3f* centre, float* radius)
{
    Vec3f middle = {0.0f, 0.0f, 0.0f};
    for (const Vec3f& p : fall.at)
        middle = Add(middle, Mul(p, 1.0f / static_cast<float>(F::kPoints)));
    *radius = 0.0f;
    for (uint32_t i = 0u; i < F::kPoints; ++i)
        *radius = std::max(*radius, Length(Sub(fall.at[i], middle)) + kRadius[i] +
                                        std::min(kLongestStep, Length(Sub(fall.at[i], fall.before[i])) + 0.01f));
    *centre = Add(fall.origin, middle);
}

bool StartPilotFall(const PilotSkeleton& skeleton, const Mat4* skin, const Mat4& world, const Vec3f& velocity, float dt,
                    PilotFall* fall)
{
    fall->active = false;
    const uint32_t count = static_cast<uint32_t>(skeleton.bones.size());
    if (count == 0u || count > kMaxPilotFallBones)
        return false;
    int32_t bone[F::kPoints];
    for (uint32_t i = 0u; i < F::kPoints; ++i)
    {
        bone[i] = skeleton.FindBone(kBones[i]);
        if (bone[i] < 0)
            return false;
    }
    fall->origin = {world.m[12], world.m[13], world.m[14]};
    Mat4 turn = world;
    turn.m[12] = turn.m[13] = turn.m[14] = 0.0f;
    fall->boneCount = count;
    for (uint32_t b = 0u; b < count; ++b)
    {
        fall->skin[b] = MultiplyAffine(skin[b], turn);
        const int32_t parent = skeleton.bones[b].parent;
        fall->segment[b] = parent >= 0 ? fall->segment[parent] : static_cast<uint8_t>(F::kTorso);
        for (uint32_t i = 0u; i < F::kPoints; ++i)
            if (bone[i] == static_cast<int32_t>(b))
                fall->segment[b] = kSegmentOf[i];
    }
    for (uint32_t i = 0u; i < F::kPoints; ++i)
    {
        const Mat4& rest = skeleton.bones[static_cast<size_t>(bone[i])].rest;
        const Mat4& m = fall->skin[bone[i]];
        const Vec3f p = Turn({rest.m[12], rest.m[13], rest.m[14]}, m);
        fall->at[i] = {p.x + m.m[12], p.y + m.m[13], p.z + m.m[14]};
        fall->free[i] = false;
    }
    // The bone is the joint at the neck; the point is the middle of the helmet
    const Frame f = TorsoFrame(fall->at);
    fall->at[F::kHead] = Add(fall->at[F::kHead], Mul(f.up, kNeck));
    for (uint32_t i = 0u; i < F::kPoints; ++i)
    {
        fall->start[i] = fall->at[i];
        fall->before[i] = Sub(fall->at[i], Mul(velocity, dt));
    }
    fall->active = true;
    return true;
}

void StepPilotFall(PilotFall* fall, PilotGroundFn ground, void* user, const PilotFallBox* vehicle, float dt,
                   const RetailObstacle* solids, int solidCount)
{
    if (!fall->active || !(dt > 0.0f))
        return;
    Vec3f* const p = fall->at;
    float floor[F::kPoints];
    for (uint32_t i = 0u; i < F::kPoints; ++i)
    {
        Vec3f step = Sub(p[i], fall->before[i]);
        const float n = Length(step);
        if (n > kLongestStep)
            step = Mul(step, kLongestStep / n);
        fall->before[i] = p[i];
        p[i] = Add(p[i], step);
        p[i].y -= kGravity * dt * dt;
        floor[i] = ground(user, fall->origin.x + p[i].x, fall->origin.z + p[i].z) - fall->origin.y + kRadius[i];
    }
    Contacts contacts[F::kPoints];
    FindContacts(*fall, solids, solidCount, contacts);
    for (uint32_t round = 0u; round < kRounds; ++round)
    {
        for (const Pair& c : kPairs)
        {
            const float n = Length(Sub(fall->start[c.a], fall->start[c.b]));
            Hold(p, c.a, c.b, c.least * n, c.most * n);
        }
        for (const Apart& c : kApart)
            Hold(p, c.a, c.b, c.least, 1.0e6f);
        const Vec3f front = TorsoFrame(p).front;
        for (uint32_t side = 0u; side < 2u; ++side) // knees bend to the front only
        {
            Vec3f &knee = p[F::kKnee + side], &hip = p[F::kHip + side], &foot = p[F::kFoot + side];
            const float wrong = -Dot(Sub(knee, Middle(hip, foot)), front);
            if (wrong <= 0.0f)
                continue;
            knee = Add(knee, Mul(front, 0.5f * wrong));
            foot = Sub(foot, Mul(front, 0.5f * wrong));
        }
        for (uint32_t i = 0u; i < F::kPoints; ++i)
        {
            if (vehicle)
            {
                const Vec3f d = Sub(p[i], Sub(vehicle->center, fall->origin));
                const float q[3] = {Dot(d, vehicle->axes[0]), Dot(d, vehicle->axes[1]), Dot(d, vehicle->axes[2])};
                const float h[3] = {vehicle->half.x, vehicle->half.y, vehicle->half.z};
                uint32_t nearest = 0u;
                float depth = 1.0e6f;
                for (uint32_t k = 0u; k < 3u; ++k)
                    if (h[k] - std::fabs(q[k]) < depth)
                    {
                        depth = h[k] - std::fabs(q[k]);
                        nearest = k;
                    }
                if (depth <= 0.0f)
                    fall->free[i] = true;
                else if (fall->free[i])
                    p[i] = Add(p[i], Mul(vehicle->axes[nearest], q[nearest] < 0.0f ? -depth : depth));
            }
            Stop(contacts[i], fall->before[i], &p[i]);
            const float depth = floor[i] - p[i].y;
            if (depth <= 0.0f)
                continue;
            p[i].y += depth;
            const float x = p[i].x - fall->before[i].x, z = p[i].z - fall->before[i].z;
            const float slide = std::sqrt(x * x + z * z);
            const float keep = slide > 1.0e-6f ? std::max(0.0f, 1.0f - kGrip * depth / slide) : 0.0f;
            p[i].x = fall->before[i].x + x * keep;
            p[i].z = fall->before[i].z + z * keep;
        }
    }
    // What the limbs have pulled into something since
    FindContacts(*fall, solids, solidCount, contacts);
    for (uint32_t i = 0u; i < F::kPoints; ++i)
        Stop(contacts[i], fall->before[i], &p[i]);
}

void PosePilotFall(const PilotFall& fall, Mat4* outSkin, Mat4* outWorld)
{
    const Vec3f *p = fall.at, *s = fall.start;
    Vec3f from[F::kSegments], to[F::kSegments]; // where each segment hangs
    Mat4 turn[F::kSegments];
    const Frame a = TorsoFrame(s), b = TorsoFrame(p);
    Mat4& torso = turn[F::kTorso];
    torso = {};
    const float* const rows[2][3] = {{&a.left.x, &a.up.x, &a.front.x}, {&b.left.x, &b.up.x, &b.front.x}};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            torso.m[4 * i + j] = rows[0][0][i] * rows[1][0][j] + rows[0][1][i] * rows[1][1][j] + rows[0][2][i] * rows[1][2][j];
    torso.m[15] = 1.0f;
    from[F::kTorso] = Middle(Middle(s[0], s[1]), Middle(s[2], s[3]));
    to[F::kTorso] = Middle(Middle(p[0], p[1]), Middle(p[2], p[3]));
    // Each further segment takes the turn of the one before and the shortest way to its own direction
    const auto place = [&](uint32_t segment, uint32_t before, const Vec3f& s0, const Vec3f& s1, const Vec3f& p0, const Vec3f& p1) {
        const Vec3f was = Unit(Turn(Sub(s1, s0), turn[before]), {0.0f, 1.0f, 0.0f});
        turn[segment] = MultiplyAffine(turn[before], ShortestTurn(was, Unit(Sub(p1, p0), was)));
        from[segment] = s0;
        to[segment] = p0;
    };
    // The neck stays on the torso and shares the way to the head
    const Vec3f neck = Sub(s[F::kHead], Mul(a.up, kNeck));
    const Vec3f held = Add(to[F::kTorso], Turn(Sub(neck, from[F::kTorso]), torso));
    const Vec3f look = Add(Unit(Sub(p[F::kHead], held), b.up), b.up);
    place(F::kHeadPart, F::kTorso, neck, s[F::kHead], held, Add(held, look));
    for (uint32_t i = 0u; i < 2u; ++i)
    {
        place(F::kUpperArm + i, F::kTorso, s[F::kShoulder + i], s[F::kElbow + i], p[F::kShoulder + i], p[F::kElbow + i]);
        place(F::kLowerArm + i, F::kUpperArm + i, s[F::kElbow + i], s[F::kHand + i], p[F::kElbow + i], p[F::kHand + i]);
        place(F::kThigh + i, F::kTorso, s[F::kHip + i], s[F::kKnee + i], p[F::kHip + i], p[F::kKnee + i]);
        place(F::kShin + i, F::kThigh + i, s[F::kKnee + i], s[F::kFoot + i], p[F::kKnee + i], p[F::kFoot + i]);
    }
    const Vec3f center = to[F::kTorso];
    for (uint32_t i = 0u; i < F::kSegments; ++i)
    {
        const Vec3f move = Sub(Sub(to[i], center), Turn(from[i], turn[i]));
        turn[i].m[12] = move.x;
        turn[i].m[13] = move.y;
        turn[i].m[14] = move.z;
    }
    for (uint32_t i = 0u; i < fall.boneCount; ++i)
        outSkin[i] = MultiplyAffine(fall.skin[i], turn[fall.segment[i]]);
    *outWorld = {};
    outWorld->m[0] = outWorld->m[5] = outWorld->m[10] = outWorld->m[15] = 1.0f;
    outWorld->m[12] = fall.origin.x + center.x;
    outWorld->m[13] = fall.origin.y + center.y;
    outWorld->m[14] = fall.origin.z + center.z;
}

} // namespace fuelgx
