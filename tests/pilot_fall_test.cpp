// Host test of src/pilot_fall.cpp: a rider who lets go of a moving bike. A stick figure in the saddle, no game data.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/pilot_fall.h"

using namespace fuelgx;

namespace
{

int g_failures = 0, g_checks = 0;
#define CHECK(cond)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        ++g_checks;                                                                                                    \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            ++g_failures;                                                                                              \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                \
        }                                                                                                              \
    } while (0)

constexpr float kDt = 1.0f / 60.0f;

Mat4 At(const Vec3f& p)
{
    Mat4 m = {};
    m.m[0] = m.m[5] = m.m[10] = m.m[15] = 1.0f;
    m.m[12] = p.x;
    m.m[13] = p.y;
    m.m[14] = p.z;
    return m;
}

struct Bone
{
    const char* name;
    int parent;
    Vec3f at;
};
const Bone kFigure[] = {
    {"HIPS", -1, {0.0f, 0.9f, 0.0f}},          {"SPINE", 0, {0.0f, 1.1f, -0.05f}},
    {"LEFTARM", 1, {0.18f, 1.4f, 0.0f}},       {"LEFTFOREARM", 2, {0.3f, 1.2f, 0.15f}},  {"LEFTHAND", 3, {0.3f, 1.1f, 0.4f}},
    {"RIGHTARM", 1, {-0.18f, 1.4f, 0.0f}},     {"RIGHTFOREARM", 5, {-0.3f, 1.2f, 0.15f}}, {"RIGHTHAND", 6, {-0.3f, 1.1f, 0.4f}},
    {"HEAD", 1, {0.0f, 1.55f, 0.05f}},
    {"LEFTUPLEG", 0, {0.1f, 0.85f, 0.0f}},     {"LEFTLEG", 9, {0.18f, 0.75f, 0.42f}},    {"LEFTFOOT", 10, {0.18f, 0.35f, 0.25f}},
    {"RIGHTUPLEG", 0, {-0.1f, 0.85f, 0.0f}},   {"RIGHTLEG", 12, {-0.18f, 0.75f, 0.42f}}, {"RIGHTFOOT", 13, {-0.18f, 0.35f, 0.25f}},
    {"LEFTFINGER", 4, {0.3f, 1.08f, 0.5f}},
};
constexpr size_t kBones = sizeof(kFigure) / sizeof(kFigure[0]);

PilotSkeleton Skeleton()
{
    PilotSkeleton s;
    for (const Bone& b : kFigure)
    {
        PilotSkeletonBone bone;
        bone.parent = b.parent;
        bone.nameCrc = DpcNameId(b.name);
        bone.rest = At(b.at);
        bone.inverseRest = At({-b.at.x, -b.at.y, -b.at.z});
        s.bones.push_back(bone);
    }
    return s;
}

Vec3f Place(const Vec3f& p, const Mat4& m)
{
    return {p.x * m.m[0] + p.y * m.m[4] + p.z * m.m[8] + m.m[12], p.x * m.m[1] + p.y * m.m[5] + p.z * m.m[9] + m.m[13],
            p.x * m.m[2] + p.y * m.m[6] + p.z * m.m[10] + m.m[14]};
}
float Distance(const Vec3f& a, const Vec3f& b)
{
    return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z));
}
float Slope(void*, float x, float) { return 10.0f + 0.1f * (x - 5000.0f); }

void Fall(float forward, float side, bool withBike)
{
    const PilotSkeleton skeleton = Skeleton();
    Mat4 skin[kBones];
    for (Mat4& m : skin)
        m = At({0.0f, 0.0f, 0.0f});
    PilotFall fall;
    const Vec3f seat = {5000.0f, 10.5f, -3000.0f};
    CHECK(StartPilotFall(skeleton, skin, At(seat), {side, 1.0f, forward}, kDt, &fall));
    CHECK(fall.segment[0] == PilotFall::kTorso && fall.segment[4] == PilotFall::kLowerArm && fall.segment[15] == PilotFall::kLowerArm);
    CHECK(fall.segment[8] == PilotFall::kHeadPart && fall.segment[14] == PilotFall::kShin + 1u);
    Mat4 pose[kBones], world;
    PosePilotFall(fall, pose, &world);
    for (size_t b = 0u; b < kBones; ++b) // nothing jumps at the start
    {
        const Vec3f p = Place(Place(kFigure[b].at, pose[b]), world), q = Place(kFigure[b].at, At(seat));
        CHECK(Distance(p, q) < 2.0e-3f);
    }
    PilotFallBox bike;
    bike.axes[0] = {1.0f, 0.0f, 0.0f};
    bike.axes[1] = {0.0f, 1.0f, 0.0f};
    bike.axes[2] = {0.0f, 0.0f, 1.0f};
    bike.half = {0.25f, 0.5f, 0.9f};
    bike.center = {5000.0f, 10.55f, -3000.0f};
    float fastest = 0.0f;
    Vec3f last = seat;
    for (int i = 0; i < 300; ++i)
    {
        StepPilotFall(&fall, Slope, nullptr, withBike ? &bike : nullptr, kDt);
        PosePilotFall(fall, pose, &world);
        fastest = std::fmax(fastest, Distance({world.m[12], world.m[13], world.m[14]}, last) / kDt * (i > 0 ? 1.0f : 0.0f));
        last = {world.m[12], world.m[13], world.m[14]};
        for (size_t b = 1u; b < kBones; ++b)
        {
            const Vec3f own = Place(Place(kFigure[b].at, pose[b]), world);
            CHECK(std::isfinite(own.x) && own.y > Slope(nullptr, own.x, own.z) - 0.06f); // not through the ground
            const size_t parent = static_cast<size_t>(kFigure[b].parent);
            const Vec3f joint = Place(Place(kFigure[b].at, pose[parent]), world);
            CHECK(Distance(own, joint) < 0.09f); // the limbs stay on
        }
    }
    const Vec3f start = {seat.x, seat.y + 0.9f, seat.z};
    const float way = Distance(last, start);
    CHECK(way > 0.3f && way < 60.0f);
    CHECK(fastest < std::sqrt(forward * forward + side * side) + 12.0f);
    StepPilotFall(&fall, Slope, nullptr, nullptr, kDt);
    Mat4 again;
    PosePilotFall(fall, pose, &again);
    CHECK(Distance({again.m[12], again.m[13], again.m[14]}, last) < 0.02f); // comes to rest
}

RetailObstacle Block(const Vec3f& centre, const Vec3f& half)
{
    RetailObstacle o;
    const float c[3] = {centre.x, centre.y, centre.z}, h[3] = {half.x, half.y, half.z};
    std::copy(c, c + 3, o.centre);
    std::copy(h, h + 3, o.half);
    return o;
}

float Deep(void*, float, float) { return -30.0f; }

// Runs a fall that starts at (5000, 10, -3000) with this velocity, the ground 40 m below; at most `most`, at least `least`.
void Against(const RetailObstacle* solids, int count, const Vec3f& velocity, int steps, Vec3f* least, Vec3f* most)
{
    const PilotSkeleton skeleton = Skeleton();
    Mat4 skin[kBones];
    for (Mat4& m : skin)
        m = At({0.0f, 0.0f, 0.0f});
    PilotFall fall;
    CHECK(StartPilotFall(skeleton, skin, At({5000.0f, 10.0f, -3000.0f}), velocity, kDt, &fall));
    *least = {1.0e6f, 1.0e6f, 1.0e6f};
    *most = {-1.0e6f, -1.0e6f, -1.0e6f};
    for (int i = 0; i < steps; ++i)
    {
        Vec3f centre;
        float radius = 0.0f;
        PilotFallReach(fall, &centre, &radius);
        StepPilotFall(&fall, Deep, nullptr, nullptr, kDt, solids, count);
        for (const Vec3f& p : fall.at)
        {
            const Vec3f at = {fall.origin.x + p.x, fall.origin.y + p.y, fall.origin.z + p.z};
            CHECK(std::isfinite(at.x) && Distance(at, centre) <= radius + 0.1f); // what is asked for is enough
            *least = {std::min(least->x, at.x), std::min(least->y, at.y), std::min(least->z, at.z)};
            *most = {std::max(most->x, at.x), std::max(most->y, at.y), std::max(most->z, at.z)};
        }
    }
}

void Solids()
{
    Vec3f least, most;
    // A bridge as two faces, wound either way: the body stays on it
    RetailTriangle deck[2] = {{{4900.0f, 9.0f, -3100.0f}, {5100.0f, 9.0f, -3100.0f}, {5100.0f, 9.0f, -2900.0f}},
                              {{4900.0f, 9.0f, -3100.0f}, {5100.0f, 9.0f, -2900.0f}, {4900.0f, 9.0f, -2900.0f}}};
    for (int turned = 0; turned < 2; ++turned)
    {
        RetailObstacle faces;
        faces.shape = RetailShape::kFaces;
        faces.faces = deck;
        faces.faceCount = 2;
        Against(&faces, 1, {0.0f, 0.0f, 12.0f}, 240, &least, &most);
        CHECK(least.y > 8.95f && most.y < 14.0f);
        CHECK(most.z > -2997.0f && most.z < -2960.0f); // slides and comes to rest
        for (RetailTriangle& t : deck)
            std::swap(t.b, t.c);
    }
    Against(nullptr, 0, {0.0f, 0.0f, 12.0f}, 240, &least, &most);
    CHECK(least.y < -20.0f);
    // A thin wall ahead at 30 m/s, more than its thickness in a step: nothing comes out behind it
    const RetailObstacle wall = Block({5000.0f, 10.0f, -2994.0f}, {50.0f, 60.0f, 0.05f});
    Against(&wall, 1, {0.0f, 0.0f, 30.0f}, 120, &least, &most);
    CHECK(most.z < -2994.05f);
    // The same as a face
    const RetailTriangle sheet = {{4900.0f, -200.0f, -2994.0f}, {5100.0f, -200.0f, -2994.0f}, {5000.0f, 300.0f, -2994.0f}};
    RetailObstacle thin;
    thin.shape = RetailShape::kFaces;
    thin.faces = &sheet;
    thin.faceCount = 1;
    Against(&thin, 1, {0.0f, 0.0f, 30.0f}, 120, &least, &most);
    CHECK(most.z < -2994.0f);
    // A trunk in the way: no point ends in it
    RetailObstacle tree;
    tree.shape = RetailShape::kTree;
    tree.centre[0] = 5000.0f;
    tree.centre[1] = 0.0f;
    tree.centre[2] = -2996.0f;
    tree.half[0] = 0.4f;
    Vec3f freeLeast, freeMost;
    Against(&tree, 1, {0.0f, 0.0f, 20.0f}, 60, &least, &most);
    Against(nullptr, 0, {0.0f, 0.0f, 20.0f}, 60, &freeLeast, &freeMost);
    CHECK(most.z < freeMost.z - 1.0f);
    // A bush does not stop it
    tree.shape = RetailShape::kBush;
    Against(&tree, 1, {0.0f, 0.0f, 20.0f}, 60, &least, &most);
    CHECK(most.z == freeMost.z);
}

} // namespace

int main()
{
    Solids();
    Fall(0.0f, 0.0f, false);
    Fall(8.0f, 0.0f, true);
    Fall(20.0f, 0.0f, false);
    Fall(15.0f, 9.0f, true);
    Fall(-6.0f, 3.0f, false);
    PilotSkeleton broken = Skeleton();
    broken.bones[4].nameCrc = 1u;
    PilotFall fall;
    Mat4 skin[kBones] = {};
    CHECK(!StartPilotFall(broken, skin, At({0.0f, 0.0f, 0.0f}), {0.0f, 0.0f, 0.0f}, kDt, &fall) && !fall.active);
    std::printf("pilot_fall_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
