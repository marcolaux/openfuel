// include/fuelgx/occlusion.h: what is called hidden must be hidden for every ray of the picture.
#include "fuelgx/batch_choice.h"
#include "fuelgx/great_walls.h"
#include "fuelgx/occlusion.h"

#include <chrono>
#include <cstdio>
#include <random>

using namespace fuelgx;

namespace
{
int g_checks = 0, g_failed = 0;
void Check(bool ok, const char* what)
{
    ++g_checks;
    if (!ok && ++g_failed < 20)
        std::printf("FAIL %s\n", what);
}
Mat4 Unit()
{
    Mat4 m = {};
    m.m[0] = m.m[5] = m.m[10] = m.m[15] = 1.0f;
    return m;
}
using Cull = OcclusionPicture::Cull;

void AddWall(OcclusionPicture* p, float x0, float y0, float x1, float y1, float z, Cull cull = Cull::None)
{
    OccluderTriangle a, b;
    a.p[0] = {x0, y1, z}; a.p[1] = {x1, y1, z}; a.p[2] = {x1, y0, z};
    b.p[0] = {x0, y1, z}; b.p[1] = {x1, y0, z}; b.p[2] = {x0, y0, z};
    p->AddTriangle(a, Unit(), cull);
    p->AddTriangle(b, Unit(), cull);
}

// Distance along the ray o + s * d at which it meets the triangle, or -1
float Meet(const Vec3f& o, const Vec3f& d, const OccluderTriangle& t)
{
    const auto sub = [](const Vec3f& a, const Vec3f& b) { return Vec3f{a.x - b.x, a.y - b.y, a.z - b.z}; };
    const auto cross = [](const Vec3f& a, const Vec3f& b) {
        return Vec3f{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    };
    const auto dot = [](const Vec3f& a, const Vec3f& b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    const Vec3f e1 = sub(t.p[1], t.p[0]), e2 = sub(t.p[2], t.p[0]), h = cross(d, e2);
    const float det = dot(e1, h);
    if (std::fabs(det) < 1e-9f)
        return -1.0f;
    const Vec3f s = sub(o, t.p[0]), q = cross(s, e1);
    const float u = dot(s, h) / det, v = dot(d, q) / det;
    return u < -1e-4f || v < -1e-4f || u + v > 1.0001f ? -1.0f : dot(e2, q) / det;
}
} // namespace

int main()
{
    Mat4 projection = {};
    projection.m[0] = 0.95f;
    projection.m[5] = 1.68f;
    static OcclusionPicture picture;

    // One wall across the view, 20 m away
    picture.Begin(Unit(), projection);
    Check(!picture.BoxHidden({-1, -1, 30}, {1, 1, 32}, Unit()), "nothing hides without walls");
    AddWall(&picture, -10, -10, 10, 10, 20);
    Check(picture.BoxHidden({-1, -1, 30}, {1, 1, 32}, Unit()), "behind the wall");
    Check(picture.SphereHidden({0, 0, 30}, 2), "a sphere behind the wall");
    Check(!picture.BoxHidden({-1, -1, 10}, {1, 1, 12}, Unit()), "before the wall");
    Check(!picture.BoxHidden({-1, -1, 19}, {1, 1, 32}, Unit()), "through the wall");
    Check(!picture.BoxHidden({-10, -10, 20}, {10, 10, 20.5f}, Unit()), "the wall does not hide itself");
    Check(!picture.BoxHidden({14.5f, -1, 30}, {16, 1, 32}, Unit()), "over the edge of the wall");
    Check(!picture.BoxHidden({-1, 100, 30}, {1, 101, 32}, Unit()), "outside the picture is not our question");
    Check(!picture.BoxHidden({-1, -1, -5}, {1, 1, 32}, Unit()), "reaches behind the eye");

    // The side that is not drawn hides nothing. Seen from the front these corners go clockwise.
    picture.Begin(Unit(), projection);
    AddWall(&picture, -10, -10, 10, 10, 20, Cull::Clockwise);
    Check(!picture.BoxHidden({-1, -1, 30}, {1, 1, 32}, Unit()), "the culled side");
    AddWall(&picture, -10, -10, 10, 10, 20, Cull::CounterClockwise);
    Check(picture.BoxHidden({-1, -1, 30}, {1, 1, 32}, Unit()), "the drawn side");

    // A long wall beside the eye, partly behind it
    picture.Begin(Unit(), projection);
    OccluderTriangle a, b;
    a.p[0] = {2, -9, -20}; a.p[1] = {2, 9, -20}; a.p[2] = {2, 9, 60};
    b.p[0] = {2, -9, -20}; b.p[1] = {2, 9, 60}; b.p[2] = {2, -9, 60};
    picture.AddTriangle(a, Unit(), Cull::None);
    picture.AddTriangle(b, Unit(), Cull::None);
    Check(picture.BoxHidden({8, -1, 20}, {10, 1, 22}, Unit()), "behind a wall that passes the eye");
    Check(!picture.BoxHidden({-10, -1, 20}, {-8, 1, 22}, Unit()), "on the free side");

    // What lies before the near plane is not drawn and hides nothing: this wall ends 0.9 m before the eye.
    picture.Begin(Unit(), projection, 1.0f);
    AddWall(&picture, -10, -10, 10, 10, 0.9f);
    Check(picture.Triangles() == 0u && !picture.BoxHidden({-1, -1, 30}, {1, 1, 32}), "before the near plane");
    AddWall(&picture, -10, -10, 10, 10, 1.1f);
    Check(picture.BoxHidden({-1, -1, 30}, {1, 1, 32}), "past the near plane");

    // Great walls: nothing is hidden until they are drawn, nor by those of the last picture. The side that is culled hides nothing.
    static GreatWalls great;
    OccluderTriangle deck[2];
    deck[0].p[0] = {-10, 10, 20}; deck[0].p[1] = {10, 10, 20}; deck[0].p[2] = {10, -10, 20};
    deck[1].p[0] = {-10, 10, 20}; deck[1].p[1] = {10, -10, 20}; deck[1].p[2] = {-10, -10, 20};
    great.Begin(Unit(), projection, 1.0f);
    great.Draw();
    Check(great.Picture() == nullptr && great.Empty(), "no great walls");
    great.Add(deck, 2u, Unit());
    Check(great.Picture() == nullptr, "great walls that are not drawn yet");
    great.Draw();
    Check(great.Triangles() == 2u && great.Picture() && great.Picture()->BoxHidden({-1, -1, 30}, {1, 1, 32}), "behind a great wall");
    Mat4 away = Unit();
    away.m[12] = 100.0f;
    great.Begin(Unit(), projection, 1.0f);
    Check(great.Picture() == nullptr, "great walls of the last picture");
    great.Add(deck, 2u, away);
    great.Draw();
    Check(great.Picture() && !great.Picture()->BoxHidden({-1, -1, 30}, {1, 1, 32}), "a great wall that stands elsewhere");
    std::swap(deck[0].p[1], deck[0].p[2]);
    std::swap(deck[1].p[1], deck[1].p[2]);
    for (const bool twoSided : {false, true})
    {
        deck[0].twoSided = deck[1].twoSided = twoSided;
        great.Begin(Unit(), projection, 1.0f);
        great.Add(deck, 2u, Unit());
        great.Draw();
        Check(great.Picture()->BoxHidden({-1, -1, 30}, {1, 1, 32}) == twoSided, "a great wall from behind");
    }

    {
        const GreatWallRadii usual(kGreatWallRadius, 0), smaller(8, 0), both(30, 8), below(8, 8), odd(1, 100);
        Check(usual.used == 30.0f && usual.kept == 30.0f, "great walls from 30 m on");
        Check(smaller.used == 8.0f && smaller.kept == 8.0f, "from 8 m on");
        Check(both.used == 30.0f && both.kept == 8.0f && below.used == 8.0f && below.kept == 8.0f, "a drive can switch, the small ones are there");
        Check(odd.used == 8.0f && odd.kept == 8.0f, "never under 8 m, and never less kept than used");
        great.Begin(Unit(), projection, 1.0f);
        great.Add(deck, 2u, Unit());
        great.Add(deck, 1u, Unit());
        Check(great.Things() == 2u && great.Collected() == 3u, "what was collected");
    }

    // Small ones are left out by their size as it is seen: 200 m2 at 20 m are 0.5 of the distance squared, whatever the scale of the object.
    {
        deck[0].twoSided = deck[1].twoSided = true;
        for (const float scale : {0.01f, 1.0f, 50.0f})
        {
            OccluderTriangle own[2] = {deck[0], deck[1]};
            for (OccluderTriangle& t : own)
                for (Vec3f& p : t.p)
                    p = {p.x / scale, p.y / scale, (p.z - 5.0f) / scale};
            Mat4 world = Unit();
            world.m[0] = world.m[5] = world.m[10] = scale;
            world.m[14] = 5.0f;
            for (const float nearest : {0.0f, 19.0f})
                for (const float least : {0.0f, 0.3f, 0.8f})
                {
                    great.Begin(Unit(), projection, 1.0f);
                    great.Add(own, 2u, world, nearest);
                    great.Draw(true, least);
                    Check(great.Triangles() == (least > 0.5f ? 0u : 2u), "great walls by their size");
                    Check(great.Picture() && great.Picture()->BoxHidden({-1, -1, 30}, {1, 1, 32}) == (least < 0.5f), "and what they hide");
                }
        }
        WallRest rest;
        uint32_t looked = 0u;
        for (int i = 0; i < 10; ++i)
            looked += rest.Look(true, WallRest::kWorth);
        for (int i = 0; i < 100; ++i)
            looked += rest.Look(false, 0u); // no walls there: costs nothing, no reason to rest
        Check(looked == 110u, "walls that are worth it");
        bool drawn = true;
        looked = 0u;
        for (int i = 0; i < 90; ++i)
            looked += drawn = rest.Look(drawn, 0u);
        Check(looked >= 18u && looked <= 21u, "walls that hide nothing are looked at every eighth picture");
        uint32_t wait = 0u;
        drawn = false;
        while (!(drawn = rest.Look(drawn, 0u)) && wait < 100u)
            ++wait;
        Check(wait < WallRest::kEvery, "the next look");
        for (int i = 0; i < 20; ++i)
            Check(rest.Look(true, 100u), "back at once when they hide something");

        // landhide 3
        const auto pictures = [](WallNeed& need, int count, bool smallest, float gpu, float cpu) {
            for (int i = 0; i < count; ++i)
                need.Picture(smallest, gpu, cpu);
            return need.on();
        };
        WallNeed need;
        Check(!pictures(need, 300, true, 31.0f, 20.0f) && !pictures(need, 300, false, 34.0f, 20.0f), "no need of walls");
        Check(!pictures(need, 300, true, 34.0f, 30.0f), "walls are not for a busy processor");
        Check(!pictures(need, 20, true, 34.0f, 20.0f) && pictures(need, 300, true, 34.0f, 20.0f), "walls when the chip is late");
        Check(pictures(need, 300, true, 29.0f, 20.0f), "walls stay at the smallest size");
        Check(need.Picture(true, 900.0f, 900.0f) && pictures(need, 5, false, 29.0f, 20.0f), "a load and a short rest change nothing");
        Check(!pictures(need, 300, false, 29.0f, 20.0f) && !pictures(need, 300, false, 29.0f, 30.0f), "walls go when there is room");
        Check(pictures(need, 300, true, 34.0f, 27.0f) == false && pictures(need, 300, true, 34.0f, 20.0f) &&
                  pictures(need, 300, true, 34.0f, 27.0f) && !pictures(need, 300, true, 34.0f, 30.0f), "two limits for the processor");
        Check(need.changes() == 4u, "changes counted");
        pictures(need, 300, true, 34.0f, 20.0f);
        Check(!need.Picture(true, 0.0f, 0.0f) && need.changes() == 6u, "nothing measured: no walls");
    }

    // With fewer divisions: far from the middle of the map, turned, scaled and with the eye among the walls the picture stays the same.
    {
        std::mt19937 dice(9);
        const auto roll = [&](float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(dice); };
        const auto turned = [&](float yaw, float pitch, float scale, const Vec3f& at) {
            Mat4 m = Unit();
            const float s = std::sin(yaw), c = std::cos(yaw), u = std::sin(pitch), v = std::cos(pitch);
            const float rows[9] = {c, 0, -s, s * u, v, c * u, s * v, -u, c * v};
            for (int i = 0; i < 9; ++i)
                m.m[i / 3 * 4 + i % 3] = rows[i] * scale;
            m.m[12] = at.x; m.m[13] = at.y; m.m[14] = at.z;
            return m;
        };
        static OcclusionPicture slow, quick;
        uint32_t cells = 0u, elsewhere = 0u, apart = 0u;
        for (int scene = 0; scene < 1500; ++scene)
        {
            const Vec3f eye = {roll(-60000, 60000), roll(0, 2000), roll(-60000, 60000)};
            const Mat4 camera = turned(roll(-3.1f, 3.1f), roll(-0.6f, 0.6f), 1.0f, eye);
            slow.Begin(camera, projection, 0.5f);
            quick.Begin(camera, projection, 0.5f);
            for (int object = 0; object < 4; ++object)
            {
                const float reach = object == 0 ? 10.0f : 300.0f; // the first one around the eye
                const Mat4 world = turned(roll(-3.1f, 3.1f), roll(-0.3f, 0.3f), roll(0.5f, 2.0f),
                                          {eye.x + roll(-reach, reach), eye.y + roll(-20, 10), eye.z + roll(-reach, reach)});
                for (int k = 0; k < 60; ++k)
                {
                    OccluderTriangle t;
                    const Vec3f at = {roll(-40, 40), roll(-8, 8), roll(-40, 40)};
                    const float size = roll(0.5f, 15.0f);
                    for (Vec3f& p : t.p)
                        p = {at.x + roll(-size, size), at.y + (k % 3 == 0 ? 0.0f : roll(-size, size)), at.z + roll(-size, size)};
                    const Cull cull = k % 5 == 0 ? Cull::None : k % 5 == 1 ? Cull::Clockwise : Cull::CounterClockwise;
                    slow.AddTriangle(t, world, cull);
                    quick.AddTriangle(t, world, cull, true);
                }
            }
            for (int i = 0; i < OcclusionPicture::kWidth * OcclusionPicture::kHeight; ++i)
            {
                const float a = slow.Cells()[i], b = quick.Cells()[i];
                cells += a > 0.0f;
                if ((a > 0.0f) != (b > 0.0f))
                    ++elsewhere;
                else
                    apart += std::fabs(a - b) > 1e-3f * a;
            }
        }
        Check(cells > 1000000u && (elsewhere + apart) * 10000u < cells, "with fewer divisions one cell in ten thousand at most is another");
        std::printf("fewer divisions: of %u cells %u on the other side of an edge, %u with another wall\n", cells, elsewhere, apart);
    }

    // Random walls, joined ones too, against rays: nothing that is called hidden may be met first.
    std::mt19937 random(5);
    const auto in = [&](float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(random); };
    int hidden = 0, seen = 0, boxes = 0, gaps = 0;
    double micros = 0.0;
    for (int scene = 0; scene < 60; ++scene)
    {
        std::vector<OccluderTriangle> walls;
        for (int w = 0; w < 14; ++w)
        {
            const float cx = in(-40, 40), cz = in(5, 80), turn = in(-1.5f, 1.5f), half = in(4, 25), top = in(2, 20);
            const float ux = std::cos(turn) * half, uz = std::sin(turn) * half;
            const Vec3f l0 = {cx - ux, -5, cz - uz}, r0 = {cx + ux, -5, cz + uz}, l1 = {cx - ux, top, cz - uz}, r1 = {cx + ux, top, cz + uz};
            OccluderTriangle s, t;
            s.p[0] = l0; s.p[1] = l1; s.p[2] = r1;
            t.p[0] = l0; t.p[1] = r1; t.p[2] = r0;
            walls.push_back(s);
            walls.push_back(t);
        }
        const auto start = std::chrono::steady_clock::now();
        picture.Begin(Unit(), projection);
        for (const OccluderTriangle& t : walls)
            picture.AddTriangle(t, Unit(), Cull::None, scene % 2 == 1);
        micros += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
        for (int k = 0; k < 150; ++k)
        {
            const float r = in(0.3f, 4);
            const Vec3f c = {in(-50, 50), in(-4, 12), in(8, 120)};
            const Vec3f lo = {c.x - r, c.y - r, c.z - r}, hi = {c.x + r, c.y + r, c.z + r};
            ++boxes;
            const bool box = picture.BoxHidden(lo, hi, Unit());
            const bool sphere = picture.SphereHidden(c, r);
            seen += sphere;
            if (!box && !sphere)
                continue;
            ++hidden;
            for (int n = 0; n < 60; ++n)
            {
                const Vec3f to = {in(lo.x, hi.x), in(lo.y, hi.y), in(lo.z, hi.z)};
                if (std::fabs(to.x * 0.95f) > to.z || std::fabs(to.y * 1.68f) > to.z)
                    continue; // outside the picture
                const auto meets = [&](const Vec3f& at) {
                    for (const OccluderTriangle& t : walls)
                    {
                        const float s = Meet({0, 0, 0}, at, t);
                        if (s > 0.0f && s < 1.0f)
                            return true;
                    }
                    return false;
                };
                bool met = meets(to);
                if (!met)
                {
                    // Only through a gap that lies between the centres of four cells
                    ++gaps;
                    met = true;
                    const float kx = 79 * 0.95f, ky = 44 * 1.68f;
                    const float x = std::floor(kx * to.x / to.z - 0.5f) + 0.5f, y = std::floor(ky * to.y / to.z - 0.5f) + 0.5f;
                    for (int corner = 0; corner < 4; ++corner)
                        met = met && meets({(x + (corner & 1)) * to.z / kx, (y + (corner >> 1)) * to.z / ky, to.z});
                }
                Check(met, "a hidden box can be seen");
            }
        }
    }
    Check(hidden > 500, "the scenes hide something");
    Check(gaps < 100, "rays through gaps narrower than a cell");

    // The largest triangles are kept.
    OccluderPicker picker(4.0f, 2u);
    picker.Add({0, 0, 0}, {1, 0, 0}, {0, 1, 0}, 0u);
    picker.Add({0, 0, 0}, {4, 0, 0}, {0, 4, 0}, 1u);
    picker.Add({0, 0, 0}, {9, 0, 0}, {0, 9, 0}, 2u);
    picker.Add({0, 0, 0}, {6, 0, 0}, {0, 6, 0}, 3u);
    const std::vector<OccluderTriangle> kept = picker.Take();
    Check(kept.size() == 2u && kept[0].group == 2u && kept[1].group == 3u, "the picker");

    // Batches: the cheapest saved draw first, what does not fit is left out and smaller ones after it still go in.
    const std::vector<BatchCost> costs = {{10u, 9000u}, {2u, 10u}, {31u, 3000u}, {5u, 5000u}, {5u, 40u}, {3u, 2600u}, {3u, 2600u}};
    Check(ChooseBatches(costs, 3u, 100000u) == std::vector<size_t>({4u, 2u, 0u, 3u, 5u, 6u}), "batches in order");
    Check(ChooseBatches(costs, 3u, 9000u) == std::vector<size_t>({4u, 2u, 3u}), "batches within the memory");
    Check(ChooseBatches(costs, 3u, 0u).empty() && ChooseBatches({}, 3u, 100u).empty(), "no batches");

    std::printf("occlusion_test: %d checks, %d failed (%d of %d boxes hidden, %d as spheres, %d rays through narrow gaps, %.1f us a picture)\n", g_checks, g_failed,
                hidden, boxes, seen, gaps, micros / 60.0);
    return g_failed ? 1 : 0;
}
