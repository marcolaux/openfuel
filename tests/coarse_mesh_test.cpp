// tests/coarse_mesh_test.cpp: coarser casters over the vertices of a mesh (coarse_mesh.h), on made up meshes only.
#include "fuelgx/coarse_mesh.h"

#include <stdio.h>

#include <set>

using namespace fuelgx;

static int g_failures = 0;
#define CHECK(cond)                                                       \
    do                                                                    \
    {                                                                     \
        if (!(cond))                                                      \
        {                                                                 \
            fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                 \
        }                                                                 \
    } while (0)

struct Model
{
    std::vector<float> v; // position, bone
    std::vector<uint16_t> list;
    CoarseSource Source() const { return {reinterpret_cast<const uint8_t*>(v.data()), static_cast<uint32_t>(v.size() / 4u), 16u, 12u}; }

    // A box of n x n squares a side, its outer side towards the light.
    void Box(Vec3f c, float half, int n, float bone)
    {
        for (int axis = 0; axis < 3; ++axis)
            for (int side = 0; side < 2; ++side)
            {
                const uint16_t first = static_cast<uint16_t>(v.size() / 4u);
                for (int i = 0; i <= n; ++i)
                    for (int j = 0; j <= n; ++j)
                    {
                        float p[3];
                        p[axis] = side ? half : -half;
                        p[(axis + 1) % 3] = half * (2.0f * i / n - 1.0f);
                        p[(axis + 2) % 3] = half * (2.0f * j / n - 1.0f);
                        v.insert(v.end(), {c.x + p[0], c.y + p[1], c.z + p[2], bone});
                    }
                for (int i = 0; i < n; ++i)
                    for (int j = 0; j < n; ++j)
                    {
                        const uint16_t a = static_cast<uint16_t>(first + i * (n + 1) + j), b = static_cast<uint16_t>(a + n + 1);
                        const uint16_t q[6] = {a, b, static_cast<uint16_t>(b + 1), a, static_cast<uint16_t>(b + 1), static_cast<uint16_t>(a + 1)};
                        for (int k = 0; k < 6; k += 3)
                        {
                            list.push_back(q[k]);
                            list.push_back(q[side ? k + 2 : k + 1]);
                            list.push_back(q[side ? k + 1 : k + 2]);
                        }
                    }
            }
    }
};

static float BottomY(const Model& m, const std::vector<uint16_t>& list)
{
    float y = 1e9f;
    for (const uint16_t i : list)
        y = fminf(y, m.v[4u * i + 1u]);
    return y;
}

int main()
{
    // What stands inside another thing goes, and what only the ground sees; the hull stays.
    Model m;
    m.Box({0, 0, 0}, 1.0f, 8, 0.0f);
    const size_t hull = m.list.size();
    m.Box({0, 0, 0}, 0.5f, 4, 0.0f);
    const CoarseSource s = m.Source();
    const std::vector<uint16_t> fromSky = TrianglesInLight(s, m.list, 32u, 0.0f, 0.05f, false);
    const std::vector<uint16_t> around = TrianglesInLight(s, m.list, 64u, -1.0f, 0.05f, false);
    CHECK(around.size() == hull);
    CHECK(fromSky.size() == hull * 5u / 6u); // without the bottom
    for (const uint16_t i : around)
        CHECK(i < 6u * 81u);

    // Flat sides need two triangles each, whatever the seams between the sides; the box keeps its size.
    const std::vector<uint16_t> coarse = DrawEdgesTogether(s, around, 0.01f);
    CHECK(coarse.size() == 36u);
    CHECK(BottomY(m, coarse) == -1.0f);
    // The winding stays: every triangle has the middle on the same side as before.
    for (size_t t = 0u; t < coarse.size(); t += 3u)
    {
        const Vec3f a = s.At(coarse[t]), b = s.At(coarse[t + 1u]), c = s.At(coarse[t + 2u]);
        const Vec3f u = {b.x - a.x, b.y - a.y, b.z - a.z}, w = {c.x - a.x, c.y - a.y, c.z - a.z};
        const float out = (u.y * w.z - u.z * w.y) * a.x + (u.z * w.x - u.x * w.z) * a.y + (u.x * w.y - u.y * w.x) * a.z;
        CHECK(out < 0.0f);
    }

    // Two bones: a wheel inside the body turns out of it, so it stays whole all around, and no triangle joins the two.
    Model car;
    car.Box({0, 0, 0}, 1.0f, 8, 0.0f);
    car.Box({0, 0, 0}, 0.5f, 4, 6.0f);
    const std::vector<uint16_t> caster = CoarseCaster(car.Source(), car.list, 32u, 0.05f, false, true, 0.01f);
    size_t wheel = 0u;
    for (size_t t = 0u; t < caster.size(); t += 3u)
    {
        const float bone = car.Source().Bone(caster[t]);
        CHECK(bone == car.Source().Bone(caster[t + 1u]) && bone == car.Source().Bone(caster[t + 2u]));
        wheel += bone == 6.0f ? 1u : 0u;
    }
    CHECK(wheel == 12u);
    CHECK(caster.size() / 3u > 12u && caster.size() < car.list.size() / 4u);

    // An open sheet keeps its outline.
    Model sheet;
    for (int i = 0; i <= 10; ++i)
        for (int j = 0; j <= 10; ++j)
            sheet.v.insert(sheet.v.end(), {0.1f * i, 0.0f, 0.1f * j, 0.0f});
    for (int i = 0; i < 10; ++i)
        for (int j = 0; j < 10; ++j)
        {
            const uint16_t a = static_cast<uint16_t>(i * 11 + j);
            for (const int k : {0, 1, 12, 0, 12, 11})
                sheet.list.push_back(static_cast<uint16_t>(a + k));
        }
    const std::vector<uint16_t> flat = DrawEdgesTogether(sheet.Source(), sheet.list, 0.01f);
    double area = 0.0;
    for (size_t t = 0u; t < flat.size(); t += 3u)
    {
        const Vec3f a = sheet.Source().At(flat[t]), b = sheet.Source().At(flat[t + 1u]), c = sheet.Source().At(flat[t + 2u]);
        area += 0.5 * fabs((b.x - a.x) * (c.z - a.z) - (b.z - a.z) * (c.x - a.x));
    }
    CHECK(fabs(area - 1.0) < 1e-4 && flat.size() < sheet.list.size() / 10u);

    CHECK(TrianglesInLight(s, {}, 32u, 0.0f, 0.05f, false).empty() && DrawEdgesTogether(s, {}, 0.01f).empty());
    printf("coarse_mesh_test: %d failures\n", g_failures);
    return g_failures ? 1 : 0;
}
