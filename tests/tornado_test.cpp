// Host test of the tornado (tornado.h): its way through a race, the height, the funnel's shape and which side is drawn, the dust.
#include "fuelgx/tornado.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "fuelgx/world_axes.h"

using namespace fuelgx;

namespace
{

int g_checks = 0, g_failures = 0;
#define CHECK(c) (++g_checks, (c) ? (void)0 : (void)(++g_failures, std::printf("FAIL line %d: %s\n", __LINE__, #c)))

constexpr float kStep = 1.0f / 60.0f;

bool Near(float a, float b, float d) { return std::fabs(a - b) <= d; }
float Ground(float x, float, void*) { return 100.0f + 0.01f * x; }
float FromHalf(uint16_t h)
{
    const int e = (h >> 10) & 31;
    return e == 0 ? 0.0f : std::ldexp(1.0f + static_cast<float>(h & 1023) / 1024.0f, e - 15) * (h & 0x8000 ? -1.0f : 1.0f);
}
float Length(const float v[3]) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

} // namespace

int main()
{
    // Start to the south, finish south and a little east: 100 m to the east of the way, 300 m before and behind
    const Vec3f start = {0.0f, 50.0f, 0.0f}, finish = {600.0f, 80.0f, 3000.0f};
    tornado::Path path = tornado::PathOfRace(start, 0.0f, finish);
    const float l = std::hypot(600.0f, 3000.0f), wx = 600.0f / l, wz = 3000.0f / l;
    CHECK(Near(path.from.x, 100.0f * wz, 0.01f) && Near(path.from.z, 300.0f - 100.0f * wx, 0.01f));
    CHECK(Near(path.to.x, 600.0f + 300.0f * wx + 100.0f * wz, 0.01f) && Near(path.to.z, 3000.0f + 300.0f * wz - 100.0f * wx, 0.01f));
    path = tornado::PathOfRace(start, 0.0f, {-600.0f, 80.0f, 3000.0f}); // to the west: on the other side
    CHECK(path.from.x < 0.0f);
    path = tornado::PathOfRace(start, 0.0f, start); // a circuit
    CHECK(Near(std::hypot(path.to.x - start.x, path.to.z - start.z), std::hypot(300.0f, 100.0f), 0.01f));

    path = tornado::PathOfRace(start, 0.0f, finish);
    tornado::State t;
    tornado::Step(&t, 0.0f, &Ground, nullptr, kStep);
    CHECK(t.time == 0.0f); // not started
    tornado::Start(&t, path, 150.0f, &Ground, nullptr);
    CHECK(Near(t.topY, t.foot.y + 600.0f, 0.01f) && tornado::Alpha(t) == 0.0f);
    const Vec3f from = t.foot;
    for (int i = 0; i < 600; ++i)
        tornado::Step(&t, 150.0f, &Ground, nullptr, kStep);
    CHECK(Near(std::hypot(t.foot.x - from.x, t.foot.z - from.z), 250.0f, 0.5f)); // 25 m/s
    CHECK(Near(t.foot.y, Ground(t.foot.x, 0.0f, nullptr), 0.01f) && tornado::Alpha(t) == 1.0f);

    std::vector<tornado::Vertex> v(tornado::kFunnelVertices);
    std::vector<uint16_t> index(tornado::kFunnelIndices);
    tornado::BuildFunnelIndices(index.data());
    CHECK(tornado::RadiusAt(0.0f) == 60.0f && tornado::RadiusAt(1.0f) == 460.0f);
    Vec3f last = {0.0f, 0.0f, 0.0f};
    for (int turn = 0; turn < 60; ++turn)
    {
        tornado::BuildFunnel(t, 0.0f, v.data());
        const Vec3f foot = tornado::CentreAt(t, 0.0f), top = tornado::CentreAt(t, 1.0f), offset = tornado::TopOffset(t);
        CHECK(foot.x == 0.0f && foot.y == 0.0f && foot.z == 0.0f);
        CHECK(Near(top.x, offset.x, 0.01f) && Near(top.y, offset.y, 0.01f) && Near(top.z, offset.z, 0.01f));
        CHECK(std::hypot(offset.x, offset.z) < 283.0f && offset.y >= 849.0f);
        if (turn != 0) // no jumps from one bend to the next
            CHECK(Near(tornado::CentreAt(t, 0.7f).x, last.x, 25.0f) && Near(tornado::CentreAt(t, 0.7f).y, last.y, 25.0f));
        last = tornado::CentreAt(t, 0.7f);
        for (uint32_t r = 0u; r < tornado::kRings; ++r)
        {
            const Vec3f c = tornado::CentreAt(t, static_cast<float>(r) / 32.0f);
            const tornado::Vertex* ring = &v[r * tornado::kColumns];
            const float d[3] = {ring[3].pos[0] - c.x, ring[3].pos[1] - c.y, ring[3].pos[2] - c.z};
            CHECK(Near(Length(d), tornado::RadiusAt(static_cast<float>(r) / 32.0f), 0.05f));
            const Vec3f to = {ring[1].pos[0] - ring[0].pos[0], 0.0f, ring[1].pos[2] - ring[0].pos[2]}; // from +x to +z, as the force
            CHECK((ring[0].pos[0] - c.x) * to.z - (ring[0].pos[2] - c.z) * to.x > 0.0f);
            CHECK(ring[0].pos[0] == ring[15].pos[0] && ring[0].uvAlphaAdd[0] == 0.0f && ring[15].uvAlphaAdd[0] == 1.0f);
            const float edge[3] = {ring[3].pos[0] - ring[4].pos[0], ring[3].pos[1] - ring[4].pos[1], ring[3].pos[2] - ring[4].pos[2]};
            const float e = Length(edge), m = Length(ring[3].tangent);
            for (int k = 0; k < 3; ++k)
                CHECK(Near(edge[k] / e, ring[3].tangent[k] / m, 0.01f));
        }
        CHECK(v[0].uvAlphaAdd[2] == 1.0f && v.back().uvAlphaAdd[2] == 0.0f);
        std::vector<tornado::Vertex> soft(tornado::kFunnelVertices);
        tornado::BuildFunnel(t, 15.0f, soft.data());
        CHECK(soft[0].uvAlphaAdd[2] < 0.75f && soft[8].uvAlphaAdd[2] < 0.75f && soft[8].uvAlphaAdd[2] >= 0.3f && soft[5u * tornado::kColumns].uvAlphaAdd[2] == 1.0f);
        // The order that kCullCCW leaves from outside, the same as the sand storm's
        uint32_t wrong = 0u;
        for (size_t i = 0u; i < index.size(); i += 3u)
        {
            const tornado::Vertex &a = v[index[i]], &b = v[index[i + 1u]], &c = v[index[i + 2u]];
            const Vec3f face = axes::Cross({b.pos[0] - a.pos[0], b.pos[1] - a.pos[1], b.pos[2] - a.pos[2]},
                                           {c.pos[0] - a.pos[0], c.pos[1] - a.pos[1], c.pos[2] - a.pos[2]});
            const float n = face.x * a.normal[0] + face.y * a.normal[1] + face.z * a.normal[2];
            wrong += n >= 0.0f ? 1u : 0u;
        }
        CHECK(wrong <= 10u); // where it bends sharply under the clouds the wide rings cut each other
        for (int i = 0; i < 30; ++i)
            tornado::Step(&t, 150.0f, &Ground, nullptr, kStep);
    }

    // The clouds follow a camera on a mountain slowly
    const float before = t.topY;
    tornado::Step(&t, 3000.0f, &Ground, nullptr, 0.1f);
    CHECK(t.topY > before && t.topY < before + 40.0f);
    const tornado::DiscPlace big = tornado::DiscAt(t, 0u), small = tornado::DiscAt(t, 1u);
    CHECK(Near(big.middle.y - small.middle.y, 300.0f, 0.01f) && big.middle.x == small.middle.x);
    tornado::Vertex disc[tornado::kDiscVertices];
    tornado::BuildDisc(2000.0f, 0.5f, disc);
    CHECK(disc[0].pos[0] == -2000.0f && disc[24].pos[2] == 2000.0f && disc[12].pos[0] == 0.0f && disc[0].uvAlphaAdd[0] == 1.0f);

    // Fewer quads of dust are denser. None reaches below the ground, where it has faded away; without an edge it is a whole square
    const uint32_t n = tornado::kSmokeVertices;
    std::vector<tornado::SmokeVertex> few(16u * n), many(64u * n), whole(64u * n);
    const Vec3f eye = {t.foot.x + 300.0f, t.foot.y + 10.0f, t.foot.z};
    tornado::BuildSmoke(t, 16u, eye, 15.0f, few.data());
    tornado::BuildSmoke(t, 64u, eye, 15.0f, many.data());
    tornado::BuildSmoke(t, 64u, eye, 0.0f, whole.data());
    for (uint32_t i = 0u; i < 16u * n; ++i)
        CHECK(few[i].uvBrightAlpha[3] >= many[i].uvBrightAlpha[3] && few[i].uvBrightAlpha[3] <= 0x3C00u); // halves, up to 1
    uint32_t onGround = 0u;
    for (uint32_t i = 0u; i < 64u * n; ++i)
    {
        const tornado::SmokeVertex& p = many[i];
        const float *turn = p.rollDistanceAngleSize, size = turn[3];
        CHECK(turn[1] >= 30.0f && turn[1] <= 120.0f && size >= 12.5f && size <= 50.0f);
        // As the program places it
        const float nx = -std::cos(turn[2]), nz = std::sin(turn[2]);
        const float x = t.foot.x + nx * turn[1] - eye.x, y = t.foot.y + p.pos[1] - eye.y, z = t.foot.z + nz * turn[1] - eye.z;
        const float facing = std::max(-(x * nx + z * nz) / std::sqrt(x * x + y * y + z * z), 0.0f);
        const float u = FromHalf(p.uvBrightAlpha[0]) * 2.0f - 1.0f, v = FromHalf(p.uvBrightAlpha[1]) * 2.0f - 1.0f;
        const float up = p.pos[1] + std::pow(facing, 0.7f) * size * (u * std::sin(turn[0]) + v * std::cos(turn[0]));
        const float land = Ground(t.foot.x + nx * turn[1], 0.0f, nullptr) - t.foot.y;
        if (facing < 0.05f)
            continue;
        CHECK(up > land - 0.2f);
        const float share = std::min(std::max((up - land) / 15.0f, 0.0f), 1.0f);
        CHECK(Near(FromHalf(p.uvBrightAlpha[3]), FromHalf(whole[i].uvBrightAlpha[3]) * share, 0.02f));
        onGround += up < land + 0.2f ? 1u : 0u;
    }
    CHECK(onGround > 32u);
    std::vector<uint16_t> smokeIndex(tornado::kMaxSmoke * tornado::kSmokeIndices);
    tornado::BuildSmokeIndices(smokeIndex.data());
    CHECK(*std::max_element(smokeIndex.begin(), smokeIndex.end()) == 64u * n - 1u);
    float area = 0.0f; // of the first square, in units of its texture
    for (uint32_t i = 0u; i < tornado::kSmokeIndices; i += 3u)
    {
        const uint16_t *a = whole[smokeIndex[i]].uvBrightAlpha, *b = whole[smokeIndex[i + 1u]].uvBrightAlpha,
                       *c = whole[smokeIndex[i + 2u]].uvBrightAlpha;
        area += 0.5f * std::fabs((FromHalf(b[0]) - FromHalf(a[0])) * (FromHalf(c[1]) - FromHalf(a[1])) -
                                 (FromHalf(b[1]) - FromHalf(a[1])) * (FromHalf(c[0]) - FromHalf(a[0])));
    }
    CHECK(Near(area, 1.0f, 0.01f));

    // Wreckage: only with the player near, never more than allowed, only models that are allowed, and all of it goes again
    tornado::Watcher player = {{t.foot.x + 400.0f, t.foot.y, t.foot.z + 400.0f}, {0.0f, 0.0f, 30.0f}, {0.0f, 0.0f, 1.0f}};
    tornado::Wreckage w;
    uint32_t solids = 0u;
    const auto fly = [&](float seconds, const tornado::Woods& woods, uint32_t most, uint32_t models)
    {
        uint32_t seen = 0u;
        for (float s = 0.0f; s < seconds; s += kStep)
        {
            tornado::Flying solid;
            const int model = tornado::StepWreckage(&w, t, player, woods, most, 0u, models, &Ground, nullptr, kStep, &solid);
            if (model >= 0)
            {
                seen |= 1u << model;
                ++solids;
                CHECK(solid.flies && !solid.pulled && tornado::kWreckageModel[model].kind != 0u && !w.pieces[model].flies);
            }
            uint32_t flying = 0u;
            for (uint32_t i = 0u; i < tornado::kWreckageModels; ++i)
                if (w.pieces[i].flies)
                {
                    seen |= 1u << i;
                    ++flying;
                    const Mat4 m = tornado::WreckageMatrix(w.pieces[i]);
                    CHECK(Near(m.m[0] * m.m[0] + m.m[1] * m.m[1] + m.m[2] * m.m[2], 1.0f, 0.01f) && std::isfinite(m.m[12]));
                }
            CHECK(flying == w.flying && flying <= most);
        }
        return seen;
    };
    tornado::Woods open, trees;
    trees.near = true;
    CHECK(fly(20.0f, open, 6u, ~0u) == 0u && w.thrown == 0u); // 566 m away
    player.at.x -= 250.0f;
    CHECK((fly(120.0f, open, 6u, ~0u) & 0x7E00u) == 0u && w.thrown > 30u); // no trees in the open
    player.at.x += 1000.0f;
    fly(40.0f, open, 6u, ~0u);
    player.at.x -= 1000.0f;
    CHECK((fly(120.0f, open, 3u, 0xFFFFu) & ~0xFFFFu) == 0u && solids > 5u); // as in Performance: no trailer
    CHECK(tornado::WreckageLife(30.0f, false, 50.0f) == 10.0f && tornado::WreckageLife(30.0f, true, 500.0f) == 5.0f &&
          tornado::WreckageLife(5.0f, true, 50.0f) == 30.0f && tornado::WreckageLife(5.0f, false, 50.0f) == 5.0f);
    player.at.x += 1000.0f;
    fly(40.0f, open, 17u, ~0u);
    CHECK(w.flying == 0u);
    player.at.x -= 1000.0f;
    CHECK((fly(120.0f, trees, 17u, ~0u) & ~0x7E00u) == 0u); // trees alone

    // It stops at the end of its way
    for (int i = 0; i < 60 * 200; ++i)
        tornado::Step(&t, 150.0f, &Ground, nullptr, kStep);
    CHECK(Near(t.foot.x, path.to.x, 0.01f) && Near(t.foot.z, path.to.z, 0.01f));

    std::printf("tornado_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
