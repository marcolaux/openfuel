// Host test for queue sort key ordering (src/queue_sort_key.h).
#include "queue_sort_key.h"

#include <stdio.h>

using namespace fuelgx;
using namespace fuelgx::gxm;

static int g_checks = 0, g_fails = 0;
#define CHECK(cond)                                                          \
    do                                                                       \
    {                                                                        \
        ++g_checks;                                                          \
        if (!(cond))                                                         \
        {                                                                    \
            ++g_fails;                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
        }                                                                    \
    } while (0)

static uint64_t KeyU64(const uint8_t k[6])
{
    uint64_t v = 0;
    for (int i = 5; i >= 0; --i)
        v = (v << 8) | k[i];
    return v;
}

static uint64_t KeyOf(const QueueSortInput& in, int mode)
{
    uint8_t k[6];
    BuildQueueSortKey(in, mode, k);
    return KeyU64(k);
}

int main()
{
    // 1. Mode 0: retail depth order (larger depthKey -> smaller 65535/(d+1) -> drawn first).
    QueueSortInput nearItem;
    nearItem.sortA = 1; nearItem.kind = 1; nearItem.renderFlags = flag::kDefault | flag::kAlphaTestOff;
    nearItem.shaderId = 4; nearItem.material = 0x1000; nearItem.depthKey = 10.0f; nearItem.is3dMesh = true;
    QueueSortInput farItem = nearItem;
    farItem.depthKey = 200.0f;
    CHECK(KeyOf(farItem, 0) < KeyOf(nearItem, 0));

    // 2. Mode 1: non-discard opaque draws group by (shaderId, material) before alpha-tested and sortC=1 vegetation.
    QueueSortInput opA = nearItem; opA.shaderId = 2; opA.material = 0x2000; opA.depthKey = 5.0f;
    QueueSortInput opB = nearItem; opB.shaderId = 2; opB.material = 0x2000; opB.depthKey = 500.0f;
    QueueSortInput opC = nearItem; opC.shaderId = 4; opC.material = 0x1000; opC.depthKey = 100.0f;
    QueueSortInput alphaTest = nearItem; alphaTest.renderFlags = flag::kDefault; alphaTest.shaderId = 0; alphaTest.depthKey = 300.0f;
    QueueSortInput alphaTestNear = alphaTest; alphaTestNear.depthKey = 10.0f;
    QueueSortInput veg = alphaTest; veg.sortC = 1; veg.depthKey = 50.0f;

    CHECK(KeyOf(opA, 1) == KeyOf(opB, 1));        // same program + material -> identical sort key
    CHECK(KeyOf(opA, 1) < KeyOf(opC, 1));         // shader 2 before shader 4
    CHECK(KeyOf(opC, 1) < KeyOf(alphaTest, 1));   // opaque non-discard before alpha-tested
    CHECK(KeyOf(alphaTest, 1) < KeyOf(alphaTestNear, 1)); // alpha-tested preserves depth order
    CHECK(KeyOf(alphaTestNear, 1) < KeyOf(veg, 1));       // sortC=0 before sortC=1 vegetation

    // 3. Mode 2: kDefault (sortC=0, !kBlend) also groups by (shaderId, material), vegetation (sortC=1) stays intact.
    CHECK(KeyOf(alphaTest, 2) == KeyOf(alphaTestNear, 2));
    CHECK(KeyOf(alphaTest, 2) < KeyOf(opA, 2));   // shader 0 before shader 2
    CHECK(KeyOf(opC, 2) < KeyOf(veg, 2));         // sortC=1 vegetation still after all sortC=0

    // 4. Blended draws (sortA=2 or kBlend in sortA=1) keep exact depth order in all modes.
    QueueSortInput blendFar;
    blendFar.sortA = 2; blendFar.kind = 1; blendFar.renderFlags = flag::kDefault | flag::kBlend;
    blendFar.shaderId = 4; blendFar.material = 0x3000; blendFar.depthKey = 400.0f; blendFar.is3dMesh = true;
    QueueSortInput blendNear = blendFar; blendNear.depthKey = 20.0f;
    for (int mode = 0; mode <= 2; ++mode)
    {
        CHECK(KeyOf(blendFar, mode) == KeyOf(blendFar, 0));
        CHECK(KeyOf(blendFar, mode) < KeyOf(blendNear, mode));
    }

    // 5. Ground blended layer (sortA=1, sortB=1, kBlend) stays after ground opaque (sortA=1, sortB=0).
    QueueSortInput gndBlended = opA;
    gndBlended.sortB = 1; gndBlended.renderFlags = flag::kDefault | flag::kAlphaTestOff | flag::kBlend;
    CHECK(KeyOf(veg, 1) < KeyOf(gndBlended, 1));
    CHECK(KeyOf(veg, 2) < KeyOf(gndBlended, 2));

    // 6. Shadow casters: stay grouped per slice (sortB), solid before alpha-tested, grouped by (shaderId, material).
    QueueSortInput sh0Solid;
    sh0Solid.sortA = 0; sh0Solid.sortB = 0; sh0Solid.kind = 1; sh0Solid.is3dMesh = true; sh0Solid.isShadowCaster = true;
    sh0Solid.renderFlags = flag::kDefault | flag::kAlphaTestOff; sh0Solid.shaderId = 4; sh0Solid.material = 0x4000;
    QueueSortInput sh0Alpha = sh0Solid; sh0Alpha.renderFlags = flag::kDefault; sh0Alpha.shaderId = 0;
    QueueSortInput sh1Solid = sh0Solid; sh1Solid.sortB = 1;
    CHECK(KeyOf(sh0Solid, 1) < KeyOf(sh0Alpha, 1)); // solid before alpha-tested within slice 0
    CHECK(KeyOf(sh0Alpha, 1) < KeyOf(sh1Solid, 1)); // slice 0 completely before slice 1

    QueueSortInput first = sh0Alpha, second = sh0Alpha; // ranked: the material does not matter
    first.sortC = 1; first.material = 0x9000; second.sortC = 2; second.material = 0x1000;
    CHECK(KeyOf(sh0Solid, 1) < KeyOf(first, 1) && KeyOf(first, 1) < KeyOf(second, 1) && KeyOf(second, 1) < KeyOf(sh1Solid, 1));

    // 7. Skinned draws keep submeshes sharing the same skin palette contiguous even with different materials.
    QueueSortInput sk1A = opA; sk1A.skinBlock = 0x80000; sk1A.objectBlock = 0x10000; sk1A.material = 0x1000;
    QueueSortInput sk1B = sk1A; sk1B.material = 0x5000;
    QueueSortInput sk2A = sk1A; sk2A.skinBlock = 0x90000; sk2A.objectBlock = 0x20000; sk2A.material = 0x1000;
    const uint64_t k1A = KeyOf(sk1A, 1), k1B = KeyOf(sk1B, 1), k2A = KeyOf(sk2A, 1);
    CHECK((k1A >> 8) == (k1B >> 8) && (k1A >> 8) != (k2A >> 8));

    printf("queue_sort_test: %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
