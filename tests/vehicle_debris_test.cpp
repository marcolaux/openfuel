// Host test of src/vehicle_debris.cpp: how many pieces fly, how they start, fall, spin and end. Synthetic data only.
#include <cmath>
#include <cstdio>

#include "fuelgx/vehicle_debris.h"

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

bool Near(float a, float b, float tolerance = 1.0e-3f) { return std::fabs(a - b) <= tolerance; }

Vec3f Apply(const Mat4& m, const Vec3f& p)
{
    return {p.x * m.m[0] + p.y * m.m[4] + p.z * m.m[8] + m.m[12], p.x * m.m[1] + p.y * m.m[5] + p.z * m.m[9] + m.m[13],
            p.x * m.m[2] + p.y * m.m[6] + p.z * m.m[10] + m.m[14]};
}

void TestThrow()
{
    VehicleDebris debris;
    uint32_t kinds[kDebrisKinds] = {}, thrown = 0u;
    constexpr uint32_t kThrows = 2000u;
    for (uint32_t i = 0u; i < kThrows; ++i)
    {
        ThrowDebris(&debris, {1.0f, 2.0f, 3.0f}, 20);
        CHECK(debris.live <= 20u);
        for (const DebrisPiece& p : debris.pieces)
        {
            if (p.life <= 0.0f)
                continue;
            ++kinds[p.kind];
            ++thrown;
            if (i > 20u)
                continue;
            CHECK(std::fabs(p.velocity.x) <= 6.0f && std::fabs(p.velocity.z) <= 6.0f);
            CHECK(p.velocity.y >= 3.0f && p.velocity.y <= 12.0f);
            CHECK(p.spin.x == p.velocity.x - p.velocity.z && p.spin.y == p.velocity.y &&
                  p.spin.z == p.velocity.x + p.velocity.z);
            CHECK(p.life >= 1.6f - 1.0e-4f && p.life <= 2.1334f);
        }
        StepDebris(&debris, 3.0f);
        CHECK(debris.live == 0u);
    }
    // Rounding of 0..3.99: the first kind and "none" get half a share
    const float all = 20.0f * kThrows;
    CHECK(Near(thrown / all, 1.0f - 0.49f / 3.99f, 0.01f));
    CHECK(Near(kinds[0] / all, 0.5f / 3.99f, 0.01f));
    for (int k = 1; k < 4; ++k)
        CHECK(Near(kinds[k] / all, 1.0f / 3.99f, 0.01f));

    // A full pool takes no more
    for (int i = 0; i < 10; ++i)
        ThrowDebris(&debris, {0.0f, 0.0f, 0.0f}, 20);
    CHECK(debris.live == kMaxDebris);
}

void TestFlight()
{
    DebrisPiece p;
    p.origin = {10.0f, 5.0f, -3.0f};
    p.velocity = {2.0f, 6.0f, 1.0f};
    p.yaw = std::atan2(2.0f, 1.0f);
    p.life = 2.0f;
    const Vec3f centre = {0.1f, 0.02f, -0.05f};

    // At the launch the piece lies at the point and looks along its way
    Mat4 m = DebrisPose(p, centre);
    CHECK(Near(m.m[12], 10.0f) && Near(m.m[13], 5.0f) && Near(m.m[14], -3.0f));
    CHECK(Near(m.m[8], 2.0f / std::sqrt(5.0f)) && Near(m.m[10], 1.0f / std::sqrt(5.0f)));

    // The centre falls freely, whatever the spin
    const Vec3f start = Apply(m, centre);
    p.spin = {1.0f, 6.0f, 3.0f};
    p.age = 1.0f;
    m = DebrisPose(p, centre);
    const Vec3f later = Apply(m, centre);
    CHECK(Near(later.x, start.x + 2.0f) && Near(later.y, start.y + 6.0f - 4.905f) && Near(later.z, start.z + 1.0f));
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k)
            CHECK(Near(m.m[i * 4] * m.m[k * 4] + m.m[i * 4 + 1] * m.m[k * 4 + 1] + m.m[i * 4 + 2] * m.m[k * 4 + 2],
                       i == k ? 1.0f : 0.0f));

    // Velocity of a point off the centre = spin x arm
    const auto pointAt = [&](float age)
    {
        p.age = age;
        const Mat4 at = DebrisPose(p, centre);
        const Vec3f c = Apply(at, centre), q = Apply(at, {1.1f, 0.02f, -0.05f});
        return Vec3f{q.x - c.x, q.y - c.y, q.z - c.z};
    };
    const Vec3f a = pointAt(0.499f), b = pointAt(0.501f), arm = pointAt(0.5f);
    CHECK(Near((b.x - a.x) / 0.002f, p.spin.y * arm.z - p.spin.z * arm.y, 0.01f));
    CHECK(Near((b.y - a.y) / 0.002f, p.spin.z * arm.x - p.spin.x * arm.z, 0.01f));
    CHECK(Near((b.z - a.z) / 0.002f, p.spin.x * arm.y - p.spin.y * arm.x, 0.01f));
}

void TestScene()
{
    DpcScene archive, taken;
    CHECK(!TakeDebrisScene(archive, &taken));
    for (uint32_t i = 0u; i < kDebrisKinds + 1u; ++i)
    {
        DpcLod lod;
        lod.header.nameCrc = i < kDebrisKinds ? kDebrisNames[i] : 0x1234u;
        lod.partLinkIds = {100u + i};
        archive.lods.push_back(lod);
        DpcMesh mesh;
        mesh.linkId = 100u + i;
        mesh.groups.resize(1u);
        mesh.groups[0].materialLinkId = 200u + i;
        archive.meshes.push_back(mesh);
        DpcMaterial material;
        material.linkId = 200u + i;
        material.textureLinkIds[0] = 300u;
        archive.materials.push_back(material);
    }
    DpcBitmap bitmap;
    bitmap.linkId = 300u;
    archive.bitmaps.push_back(bitmap);
    CHECK(TakeDebrisScene(archive, &taken));
    CHECK(taken.meshes.size() == kDebrisKinds && taken.materials.size() == kDebrisKinds && taken.bitmaps.size() == 1u);
    for (uint32_t i = 0u; i < kDebrisKinds; ++i)
        CHECK(taken.meshes[i].linkId == 100u + i);
}

} // namespace

int main()
{
    TestThrow();
    TestFlight();
    TestScene();
    std::printf("vehicle_debris_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
