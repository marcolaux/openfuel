// The shade of hills and large buildings: the sweep against rays followed by hand, objects, and the same answer from the shader's side.
#include "fuelgx/far_shade.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>

using namespace fuelgx;

namespace
{
int checks = 0, failures = 0;
void Check(bool ok, const char* what)
{
    ++checks;
    if (!ok)
        ++failures, std::printf("FAIL: %s\n", what);
}
bool Near(float a, float b, float by) { return std::fabs(a - b) <= by; }

using Height = std::function<float(float, float)>;
void Fill(FarShadeMap& map, const Height& height)
{
    for (int32_t l = 0; l < FarShadeMap::kLevels; ++l)
        for (int32_t j = 0; j < FarShadeMap::Side(l); ++j)
            for (int32_t i = 0; i < FarShadeMap::Side(l); ++i)
                map.Heights(l)[j * FarShadeMap::Side(l) + i] =
                    height(static_cast<float>(map.OriginX(l) + i * FarShadeMap::Cell(l)), static_cast<float>(map.OriginZ(l) + j * FarShadeMap::Cell(l)));
}
Vec3f Light(float x, float z, float rise)
{
    const float level = std::sqrt(x * x + z * z), y = rise * level, n = 1.0f / std::sqrt(level * level + y * y);
    return {x * n, y * n, z * n};
}

// shade_vp.inc by hand
float Shader(const std::vector<uint16_t>& tex, const float k[kShadeRows][4], const float clip[4])
{
    float p[4];
    for (int c = 0; c < 4; ++c)
        p[c] = k[0][c] * clip[0] + k[1][c] * clip[1] + k[2][c] * clip[3] + k[3][c];
    const float x = p[0] * kShadeTexWidth - 0.5f, y = p[1] * kShadeTexHeight - 0.5f;
    const int32_t i = static_cast<int32_t>(std::floor(x)), j = static_cast<int32_t>(std::floor(y));
    const auto at = [&](int32_t a, int32_t b) {
        a = std::min(std::max(a, 0), kShadeTexWidth - 1), b = std::min(std::max(b, 0), kShadeTexHeight - 1);
        return tex.data() + (b * kShadeTexWidth + a) * kShadeTexChannels;
    };
    const float fx = x - static_cast<float>(i), fy = y - static_cast<float>(j);
    const auto over = [&](int n) {
        return p[2] - ((FromHalf(at(i, j)[n]) * (1 - fx) + FromHalf(at(i + 1, j)[n]) * fx) * (1 - fy) +
                       (FromHalf(at(i, j + 1)[n]) * (1 - fx) + FromHalf(at(i + 1, j + 1)[n]) * fx) * fy);
    };
    const float lit = std::fmax(std::fmin(over(0), std::fmax(over(1), 2.75f - 0.1f * clip[3])), p[3]);
    return std::fmin(std::fmax(lit, 0.0f), 1.0f);
}
Mat4 Move(float x, float y, float z, float sx, float sy, float sz)
{
    return {{sx, 0, 0, 0, 0, sy, 0, 0, 0, 0, sz, 0, x, y, z, 1}};
}
ShadeMesh Box(float x, float y, float z, float sx, float sy, float sz)
{
    ShadeMesh m;
    m.world = Move(x, y, z, sx, sy, sz);
    m.low = {x - sx / 2, y - sy / 2, z - sz / 2};
    m.high = {x + sx / 2, y + sy / 2, z + sz / 2};
    return m;
}
} // namespace

int main()
{
    Check(ToHalf(1.0f) == 0x3C00u && ToHalf(-2.0f) == 0xC000u && ToHalf(0.0f) == 0u && ToHalf(1.0e9f) == 0x7BFFu && FromHalf(ToHalf(-812.5f)) == -812.5f && FromHalf(0u) == 0.0f, "half floats");
    Check(ToHalf(4000.0f) == 0x6BD0u, "a half float of a height");

    FarShadeMap map;
    FarShade shade;
    Check(shade.Lit({0, 0, 0}) == 1.0f, "no map, no shade");
    const Vec3f eye = {1003.0f, 20.0f, -47001.0f};
    for (int side = 0; side < 8; ++side)
    {
        const float a = static_cast<float>(side) * 0.785398f + 0.3f;
        map.Begin(eye, Light(std::cos(a), std::sin(a), 0.3f));
        Fill(map, [](float, float) { return 10.0f; });
        map.Sweep({});
        map.Finish(&shade);
        bool all = true;
        for (float x = -1900.0f; x < 1900.0f; x += 37.0f)
            for (float z = -1900.0f; z < 1900.0f; z += 41.0f)
                all = all && shade.Lit({eye.x + x, 10.0f, eye.z + z}) >= 0.999f;
        Check(all, "level ground is lit everywhere");
        // Even slopes: one the light reaches, one that leans away from it more steeply than it stands
        for (const float slope : {0.25f, 0.5f})
        {
            const float dx = std::cos(a), dz = std::sin(a);
            Fill(map, [&](float x, float z) { return ((x - eye.x) * dx + (z - eye.z) * dz) * slope; });
            map.Sweep({});
            map.Finish(&shade);
            bool right = true;
            for (float x = -400.0f; x < 400.0f; x += 23.0f)
                for (float z = -400.0f; z < 400.0f; z += 29.0f)
                {
                    const float lit = shade.Lit({eye.x + x, (x * dx + z * dz) * slope, eye.z + z});
                    right = right && (slope < 0.3f ? lit > 0.15f : lit < 0.01f);
                }
            Check(right, "slopes that face away from the light");
        }
    }

    // A ridge 60 m high across the light, 100 m away: its shade is 200 m long at a climb of 0.3
    map.Begin({0, 2, 0}, Light(1, 0, 0.3f));
    const Height ridge = [](float x, float) { return std::fmax(0.0f, 60.0f - std::fabs(x - 100.0f)); };
    Fill(map, ridge);
    map.Sweep({});
    map.Finish(&shade);
    const float edge = 100.0f - 60.0f / 0.3f;
    Check(shade.Lit({0, 0, 0}) == 0.0f && shade.Lit({edge + 12.0f, 0, 5}) == 0.0f, "behind the ridge there is shade");
    Check(shade.Lit({edge - 12.0f, 0, 5}) == 1.0f && shade.Lit({165.0f, 0, 5}) == 1.0f, "past its end and before it there is light");
    Check(shade.Lit({0, 45, 0}) == 1.0f && shade.Lit({0, 20, 0}) == 0.0f, "over the shade there is light");
    Check(shade.Lit({100, 60, 0}) == 1.0f, "the crest is lit");
    Check(shade.Lit({0, 0, 0}, 1700.0f) == 1.0f && Near(shade.Lit({0, 0, 0}, 1278.75f), 0.5f, 0.01f), "the shade fades out in the distance");

    // A mountain outside of the fine square reaches into it
    map.Begin({0, 2, 0}, Light(0, -1, 0.3f));
    Fill(map, [](float, float z) { return std::fmax(0.0f, 550.0f - 3.0f * std::fabs(z + 1760.0f)); });
    map.Sweep({});
    map.Finish(&shade);
    Check(shade.Lit({0, 0, 0}) == 0.0f && shade.Lit({0, 0, 60}) == 0.0f, "a far mountain's shade arrives");
    Check(shade.Lit({0, 0, 140}) == 1.0f, "and ends where it should");
    bool whole = true;
    for (float z = -1500.0f; z < 40.0f; z += 1.0f)
        whole = whole && shade.Lit({3, 0, z}) == 0.0f;
    Check(whole, "without a gap from the rim on");

    // Against rays, over hills, from all sides
    const Height hills = [](float x, float z) { return 40.0f * std::sin(x * 0.013f) * std::cos(z * 0.017f) + 60.0f * std::sin(x * 0.004f + z * 0.003f); };
    int wrong = 0, asked = 0, dark = 0;
    for (int side = 0; side < 12; ++side)
    {
        const float a = static_cast<float>(side) * 0.5236f + 0.1f;
        const Vec3f to = Light(std::cos(a), std::sin(a), 0.35f);
        map.Begin({0, 2, 0}, to);
        Fill(map, hills);
        map.Sweep({});
        map.Finish(&shade);
        for (float x = -480.0f; x < 480.0f; x += 31.0f)
            for (float z = -480.0f; z < 480.0f; z += 37.0f)
            {
                float least = 1.0e9f;
                const float y = hills(x, z);
                for (float t = 8.0f; t < 1400.0f; t += 2.0f)
                    least = std::fmin(least, y + 0.35f * t - hills(x + std::cos(a) * t, z + std::sin(a) * t));
                if (std::fabs(least) < 5.0f)
                    continue; // near an edge
                ++asked;
                dark += least < 0.0f;
                const float lit = shade.Lit({x, y, z});
                wrong += least < 0.0f ? lit > 0.5f : lit < 0.5f;
            }
    }
    std::printf("rays: %d asked, %d in shade, %d differ\n", asked, dark, wrong);
    Check(dark > 500 && asked - dark > 500 && wrong * 100 < asked, "the sweep agrees with rays");

    // Objects
    map.Begin({0, 2, 0}, Light(1, 0, 0.3f));
    Fill(map, [](float, float) { return 0.0f; });
    const float back = 50.0f - 30.0f / 0.3f;
    map.Sweep({Box(60, 15, 0, 20, 30, 80)});
    map.Finish(&shade);
    Check(map.Raised() > 25u && shade.Lit({0, 0, 0}) == 0.0f && shade.Lit({back - 12.0f, 0, 0}) == 1.0f, "a building throws its shade");
    Check(shade.Lit({0, 0, 60}) == 1.0f, "beside it there is light");
    Fill(map, [](float, float) { return 0.0f; });
    map.Sweep({Box(60, 25, 0, 20, 10, 80)});
    map.Finish(&shade);
    Check(map.Raised() == 0u && shade.Lit({0, 0, 0}) == 1.0f, "a roof in the air throws none");
    Fill(map, [](float, float) { return 0.0f; });
    map.Sweep({Box(60, 15, 0, 3, 30, 3)});
    map.Finish(&shade);
    Check(map.Raised() == 0u, "a mast is no wall");
    Mat4 turned = {{0, 0, 80, 0, 0, 30, 0, 0, -1, 0, 0, 0, 60, 15, 0, 1}};
    ShadeMesh wall;
    wall.world = turned;
    wall.low = {59.5f, 0, -40};
    wall.high = {60.5f, 30, 40};
    Fill(map, [](float, float) { return 0.0f; });
    map.Sweep({wall});
    map.Finish(&shade);
    Check(shade.Lit({20, 0, 0}) == 0.0f, "a thin wall throws its shade");
    auto shape = std::make_shared<DpcCollisionMesh>();
    shape->points = {{0, 0, -40}, {0, 0, 40}, {0, 30, 40}, {0, 30, -40}};
    shape->indices = {0, 1, 2, 0, 2, 3};
    wall.mesh = shape;
    wall.world = Move(60, 0, 0, 1, 1, 1);
    Fill(map, [](float, float) { return 0.0f; });
    map.Sweep({wall});
    map.Finish(&shade);
    Check(shade.Lit({20, 0, 0}) == 0.0f && shade.Lit({20, 0, 60}) == 1.0f, "so does one from a collision shape");
    auto fine = std::make_shared<DpcCollisionMesh>(); // the same wall of triangles smaller than a cell
    for (int j = 0; j <= 15; ++j)
        for (int i = 0; i <= 40; ++i)
            fine->points.push_back({0.0f, 2.0f * static_cast<float>(j), 2.0f * static_cast<float>(i) - 40.0f});
    for (int j = 0; j < 15; ++j)
        for (int i = 0; i < 40; ++i)
            for (const int n : {0, 1, 42, 0, 42, 41})
                fine->indices.push_back(static_cast<uint16_t>(j * 41 + i + n));
    wall.mesh = fine;
    Fill(map, [](float, float) { return 0.0f; });
    map.Sweep({wall});
    map.Finish(&shade);
    Check(shade.Lit({20, 0, 0}) == 0.0f && shade.Lit({20, 0, 60}) == 1.0f, "nor does it matter how finely it is meshed");
    // What is kept of an object from map to map counts from another middle too, also at the edge of the square.
    bool same = true;
    for (const float x : {0.0f, 170.0f, -420.0f, 560.0f, 60.0f})
    {
        FarShadeMap other;
        FarShade fresh;
        for (FarShadeMap* m : {&map, &other})
        {
            m->Begin({x, 2, 40}, Light(1, 0.2f, 0.3f));
            Fill(*m, [](float, float) { return 0.0f; });
            m->Sweep({wall, Box(-90, 15, 30, 40, 30, 90), Box(60, 40, 700, 1500, 80, 30)});
        }
        map.Finish(&shade);
        other.Finish(&fresh);
        same = same && map.Raised() == other.Raised() && map.Raised() > 100u && shade.texels == fresh.texels;
    }
    Check(same, "objects kept from the map before give the same map");
    Check(ShadeMeshCounts({0, 0, 0}, {20, 6, 2}) && !ShadeMeshCounts({0, 0, 0}, {20, 4, 20}) && !ShadeMeshCounts({0, 0, 0}, {10, 40, 10}),
          "only what is large counts");

    // Trees: against the shade of the cone itself, from all sides, on level ground
    int treeWrong = 0, treeDark = 0, treeAsked = 0;
    float treeShade = 0.0f;
    for (int side = 0; side < 16; ++side)
    {
        const float a = static_cast<float>(side) * 0.3927f + 0.05f, dx = std::cos(a), dz = std::sin(a), rise = side & 1 ? 0.4f : 1.0f;
        const ShadeTree tree = {{3.0f + 1.7f * static_cast<float>(side), 0, -5.0f}, 36.0f, 8.0f};
        map.Begin({0, 2, 0}, Light(dx, dz, rise));
        Fill(map, [](float, float) { return 0.0f; });
        map.Sweep({}, {tree});
        map.Finish(&shade);
        Check(map.Trees() == 1u && map.Raised() == 0u, "one tree, no object");
        for (float along = 14.0f; along < 130.0f; along += 3.0f)
            for (float beside = -30.0f; beside <= 30.0f; beside += 1.5f)
            {
                const Vec3f p = {tree.foot.x - dx * along - dz * beside, 0, tree.foot.z - dz * along + dx * beside};
                const float top = 36.0f * (1.0f - std::fabs(beside) / 8.0f) - rise * along;
                const float lit = shade.Lit(p, 100.0f);
                ++treeAsked;
                treeDark += top > 0.0f;
                treeShade += 1.0f - lit;
                treeWrong += top > 0.0f ? lit > 0.5f : lit < 0.5f;
                Check(shade.Lit(p, 10.0f) == 1.0f, "nothing in the nearest slice");
                if (std::fabs(beside) > 20.0f || rise * along > 48.0f)
                    Check(lit == 1.0f, "far beside and past the tip there is light");
            }
        Check(shade.Lit({tree.foot.x + dx * 12.0f, 0, tree.foot.z + dz * 12.0f}, 100.0f) == 1.0f, "before the tree there is light");
        Check(shade.Lit({tree.foot.x, 34.0f, tree.foot.z}, 100.0f) == 1.0f, "its own tip is lit");
    }
    const float area = treeShade / static_cast<float>(treeDark);
    std::printf("trees: %d asked, %d in shade, %d differ, area %.2f\n", treeAsked, treeDark, treeWrong, static_cast<double>(area));
    Check(area > 0.85f && area < 1.15f, "a tree's shade is as large as that of its cone");
    Check(treeWrong * 3 < treeDark, "and lies where it should, but for the rim: a tree is two cells wide");
    map.Begin({0, 2, 0}, Light(1, 0, 0.4f));
    Fill(map, [](float x, float) { return std::fmax(0.0f, 50.0f - std::fabs(x + 40.0f)); });
    map.Sweep({}, {{{40, 0, 0}, 36, 8}, {{1.0e5f, 0, 0}, 36, 8}, {{1530, 0, 1530}, 36, 8}, {{-1530, 0, -1530}, 36, 8}, {{0, 0, 90}, 36, 0}});
    map.Finish(&shade);
    Check(map.Trees() == 3u, "trees at the rim of the map, outside of it and without a crown");

    // A high sun and unknown ground
    map.Begin({0, 2, 0}, Light(1, 0, 4.0f));
    Fill(map, ridge);
    map.Sweep({});
    map.Finish(&shade);
    float k[kShadeRows][4];
    const Mat4 camera = Move(0, 2, 0, 1, 1, 1);
    const Mat4 projection = {{1.2f, 0, 0, 0, 0, 2.1f, 0, 0, 0.01f, -0.02f, 1, 1, 0, 0, -0.1f, 0}};
    shade.VertexConstants(camera, projection, false, k);
    Check(k[3][3] == 1.0f && shade.Lit({60, 0, 0}) == 1.0f, "a high sun: everything lit");
    float before = 0.0f;
    for (const float rise : {1.9f, 2.0f, 2.3f, 2.6f, 2.9f, 3.0f})
    {
        map.Begin({0, 2, 0}, Light(1, 0, rise));
        Fill(map, [](float x, float) { return std::fmax(0.0f, 400.0f - 4.0f * std::fabs(x - 100.0f)); });
        map.Sweep({});
        map.Finish(&shade);
        const float lit = shade.Lit({-20, 0, 0}, 957.5f);
        Check(lit >= before && Near(lit, std::fmin(std::fmax(rise - 2.0f, 0.0f), 1.0f), 0.01f), "towards a high sun the shade goes little by little");
        before = lit;
    }
    map.Begin({0, 2, 0}, Light(1, 0, 0.3f));
    for (int32_t l = 0; l < FarShadeMap::kLevels; ++l)
        std::fill(map.Heights(l), map.Heights(l) + FarShadeMap::Side(l) * FarShadeMap::Side(l), kNoShadeGround);
    map.Sweep({Box(60, 15, 0, 20, 30, 80)});
    map.Finish(&shade);
    Check(shade.Lit({0, 0, 0}) == 1.0f, "unknown ground: everything lit");

    // The shader's side: a turned camera, both ways up
    map.Begin({300, 25, 500}, Light(0.6f, -0.8f, 0.32f));
    Fill(map, hills);
    map.Sweep({});
    map.Finish(&shade);
    const std::vector<uint16_t>& tex = shade.texels;
    const float c = std::cos(0.7f), s = std::sin(0.7f);
    const Mat4 turnedCamera = {{c, 0, -s, 0, s * 0.2f, 0.9798f, c * 0.2f, 0, s * 0.9798f, -0.2f, c * 0.9798f, 0, 310, 40, 490, 1}};
    float worst = 0.0f;
    int between = 0;
    for (const bool flip : {false, true})
    {
        shade.VertexConstants(turnedCamera, projection, flip, k);
        for (float depth = 3.0f; depth < 1580.0f; depth *= 1.13f)
            for (float sx = -1.0f; sx <= 1.0f; sx += 0.21f)
                for (float sy = -1.0f; sy <= 1.0f; sy += 0.19f)
                {
                    const float vx = sx * depth * 0.8f, vy = sy * depth * 0.1f;
                    const float* m = turnedCamera.m;
                    const Vec3f p = {vx * m[0] + vy * m[4] + depth * m[8] + m[12], vx * m[1] + vy * m[5] + depth * m[9] + m[13],
                                     vx * m[2] + vy * m[6] + depth * m[10] + m[14]};
                    const float clip[4] = {vx * projection.m[0] + depth * projection.m[8],
                                           (vy * projection.m[5] + depth * projection.m[9]) * (flip ? -1.0f : 1.0f), depth, depth};
                    const float lit = shade.Lit(p, depth);
                    between += lit > 0.05f && lit < 0.95f;
                    worst = std::fmax(worst, std::fabs(lit - Shader(tex, k, clip)));
                }
    }
    std::printf("shader against processor: worst %.3f, %d between light and shade\n", static_cast<double>(worst), between);
    Check(between > 20 && worst < 0.12f, "the shader and the processor agree");
    FarShade::NoShade(k);
    const float clip[4] = {1, 2, 3, 4};
    Check(Shader(tex, k, clip) == 1.0f, "the neutral constants");

    // When a picture waits for a new map
    const auto degrees = [](float d) { return std::cos(d * 3.14159265f / 180.0f); };
    Check(!ShadeMapUseless(700.0f, 1.0f, false), "driving on while the job gets no time: the old map does");
    Check(ShadeMapUseless(800.0f, 1.0f, false), "too far even then");
    Check(ShadeMapUseless(300.0f, 1.0f, true) && !ShadeMapUseless(200.0f, 1.0f, true), "after a jump");
    Check(!ShadeMapUseless(0.0f, degrees(6.0f), false) && ShadeMapUseless(0.0f, degrees(9.0f), false), "the sun wanders");
    Check(ShadeMapUseless(0.0f, degrees(3.0f), true) && !ShadeMapUseless(0.0f, degrees(1.0f), true), "another hour is chosen");

    const auto begin = std::chrono::steady_clock::now();
    for (int n = 0; n < 20; ++n)
        map.Sweep({}), map.Finish(&shade);
    std::printf("a sweep: %.2f ms here\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count() / 20.0);
    std::printf("far_shade_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
