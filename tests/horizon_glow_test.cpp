// fuelgx/horizon_glow.h: the band lies where the horizon of the camera is, follows pitch and roll, and a jump is a cut.
#include "fuelgx/horizon_glow.h"

#include <cstdio>
#include <cstdlib>

using namespace fuelgx::glow;

namespace
{
int g_failures = 0;
void Check(bool ok, const char* what)
{
    if (!ok)
    {
        printf("FAIL: %s\n", what);
        ++g_failures;
    }
}

// A camera at the origin that looks along +z, pitched down and then rolled; row vectors, y up, w = view z.
void Camera(float pitch, float roll, float view[16], float proj[16])
{
    const float cp = std::cos(pitch), sp = std::sin(pitch), cr = std::cos(roll), sr = std::sin(roll);
    const float right[3] = {cr, sr, 0.0f}, up[3] = {-sr * cp, cr * cp, sp}, ahead[3] = {sr * sp, -cr * sp, cp};
    for (int i = 0; i < 16; ++i)
        view[i] = proj[i] = 0.0f;
    for (int i = 0; i < 3; ++i)
    {
        view[4 * i] = right[i];
        view[4 * i + 1] = up[i];
        view[4 * i + 2] = ahead[i];
    }
    view[15] = 1.0f;
    proj[0] = 1.0f / (0.75f * 960.0f / 544.0f);
    proj[5] = 1.0f / 0.75f;
    proj[10] = 1.0f;
    proj[11] = 1.0f;
}

float At(const Band& b, float u, float v) { return b.a * u + b.b * v + b.c; }
} // namespace

int main()
{
    float view[16], proj[16];
    Band band;
    Camera(0.0f, 0.0f, view, proj);
    Check(HorizonBand(view, proj, 0.0f, 1.0f, 960.0f, 544.0f, 100.0f, 0.0f, &band), "level camera has a horizon");
    Check(std::fabs(At(band, 0.2f, 0.5f)) < 1e-3f && std::fabs(At(band, 0.9f, 0.5f)) < 1e-3f, "level: the middle row");
    Check(At(band, 0.5f, 0.7f) > 0.0f, "plus is below");
    Check(SpillWeight(0.0f, 120.0f, 60.0f) == 1.0f && SpillWeight(30.0f, 120.0f, 60.0f) == 1.0f && SpillWeight(-60.0f, 120.0f, 60.0f) == 1.0f,
          "full near the horizon");
    Check(SpillLimit(0.1f, 0.3f) == 0.1f && std::fabs(SpillLimit(0.15f, 0.3f) - 0.15f) < 1e-6f && SpillLimit(1.0f, 0.3f) < 0.3f &&
              SpillLimit(0.4f, 0.3f) > SpillLimit(0.2f, 0.3f),
          "the spill's limit is soft");
    Check(SpillWeight(61.0f, 120.0f, 60.0f) == 0.0f && SpillWeight(-121.0f, 120.0f, 60.0f) == 0.0f, "nothing past the reach");
    float v0 = 0.0f, v1 = 0.0f;
    Check(BandRows(band, &v0, &v1) && std::fabs(v0 - (0.5f - 100.0f / 544.0f)) < 1e-3f && std::fabs(v1 - (0.5f + 100.0f / 544.0f)) < 1e-3f,
          "rows of the band");

    // Looking down by 13 degrees, the horizon rises.
    Camera(0.23f, 0.0f, view, proj);
    Check(HorizonBand(view, proj, 0.0f, 1.0f, 960.0f, 544.0f, 100.0f, 0.0f, &band), "pitched camera has a horizon");
    const float row = 0.5f - 0.5f * std::tan(0.23f) / 0.75f;
    Check(std::fabs(At(band, 0.3f, row)) < 1e-3f, "pitched: the row of the horizon");
    Check(HorizonBand(view, proj, 0.0f, 1.0f, 960.0f, 544.0f, 100.0f, 25.0f, &band) && std::fabs(At(band, 0.5f, row + 25.0f / 544.0f)) < 1e-3f,
          "the drop moves the middle down");

    // Rolled, it tilts about the middle of the screen.
    Camera(0.0f, 0.3f, view, proj);
    Check(HorizonBand(view, proj, 0.0f, 1.0f, 960.0f, 544.0f, 100.0f, 0.0f, &band), "rolled camera has a horizon");
    Check(std::fabs(At(band, 0.5f, 0.5f)) < 1e-3f && std::fabs(At(band, 0.9f, 0.5f)) > 0.1f, "rolled: tilted");
    Check(std::fabs(At(band, 0.9f, 0.5f) + At(band, 0.1f, 0.5f)) < 1e-3f, "rolled: symmetric");

    Camera(0.0f, 0.0f, view, proj);
    const float west[3] = {0.0f, 0.2f, 0.98f}, behind[3] = {0.0f, 0.2f, -0.98f};
    float u = 0.0f, v = 0.0f;
    Check(OnScreen(view, proj, west, &u, &v) && std::fabs(u - 0.5f) < 1e-3f && v < 0.5f, "the sun ahead is above the horizon");
    Check(!OnScreen(view, proj, behind, &u, &v), "the sun behind is nowhere");
    Check(LowSun(0.2f) == 1.0f && LowSun(0.5f) == 0.0f, "thick air only with a low sun");

    // The sun 11 degrees up over a plain, over a ridge that reaches half as high, and behind one.
    {
        const float at[3] = {0.0f, 2.0f, 0.0f}, sun[3] = {0.0f, 0.2f, 0.98f};
        const auto ridge = [](float top) {
            return [top](float, float z, float* y) { return *y = z > 100.0f && z < 300.0f ? top : 0.0f, true; };
        };
        Check(OpenSun(SunBehindGround(at, sun, ridge(0.0f))) == 1.0f, "open over a plain");
        Check(SunBehindGround(at, sun, ridge(12.0f)) > 0.3f && SunBehindGround(at, sun, ridge(12.0f)) < 0.6f, "a ridge takes half its height");
        Check(OpenSun(SunBehindGround(at, sun, ridge(60.0f))) == 0.0f, "not open behind a hill");
        Check(OpenSun(SunBehindGround(at, sun, [](float, float, float*) { return false; })) == 1.0f, "no ground hides nothing");
        GroundBeforeSun before;
        const float whole = SunBehindGround(at, sun, ridge(12.0f));
        Check(std::fabs(before.Share(at, sun, 2, ridge(12.0f)) - whole) < 1e-3f, "all places at first");
        float later = 0.0f;
        for (int i = 0; i < 12; ++i)
            later = before.Share(at, sun, 2, ridge(0.0f));
        Check(OpenSun(later) == 1.0f, "a ridge that is gone is gone after twelve pictures");
        const float away[3] = {at[0], at[1] + 20.0f, at[2]};
        before.Share(at, sun, 24, ridge(60.0f));
        Check(std::fabs(before.Share(away, sun, 2, ridge(12.0f)) - SunBehindGround(away, sun, ridge(12.0f))) < 1e-3f, "all places after a jump");
        float last = 0.0f;
        for (float c = 1.0f; c > 0.0f; c -= 0.01f)
        {
            Check(OpenSun(c) >= last && OpenSun(c) - last < 0.05f, "opens without a jump");
            last = OpenSun(c);
        }
    }

    // From a hilltop the sky begins below the level horizon, and the band goes with it.
    {
        const float top[3] = {0.0f, 102.0f, 0.0f};
        const auto hill = [](float, float z, float* y) { return *y = z < 60.0f ? 100.0f : 0.0f, true; };
        const float down = Skyline(top, 0.0f, 1.0f, hill);
        Check(down < -0.02f && down > -0.06f, "the edge of the hilltop is the skyline");
        const float low[3] = {0.0f, 2.0f, 0.0f};
        Check(Skyline(low, 0.0f, 1.0f, hill) == 0.0f, "ground above the eye leaves the level horizon");
        Check(Skyline(top, 0.0f, 1.0f, [](float, float, float*) { return false; }) == 0.0f, "no ground, the level horizon");
        Camera(0.0f, 0.0f, view, proj);
        Band level, lower;
        Check(HorizonBand(view, proj, 0.0f, 1.0f, 960.0f, 544.0f, 100.0f, 0.0f, &level) &&
                  HorizonBand(view, proj, 0.0f, 1.0f, 960.0f, 544.0f, 100.0f, 0.0f, &lower, -0.1f),
              "both have a band");
        Check(std::fabs((At(level, 0.5f, 0.6f) - At(lower, 0.5f, 0.6f)) * 100.0f - 0.1f * std::fabs(proj[5]) * 272.0f) < 0.5f,
              "a skyline .1 lower lies that much lower on the screen");
    }
    // The thin lines of the compass leave the sky behind them a source, a box of the HUD does not.
    {
        Cover cover;
        for (float x = 0.5f; x < 32.0f; x += 1.0f)
            cover.Add(x, 1.0f, x + 0.07f, 1.4f);
        Check(cover.Row(1u) == 0u, "compass lines cover nothing");
        cover.Add(2.0f, 1.0f, 5.5f, 2.5f);
        Check(cover.Row(1u) == 0x3Cu && cover.Row(2u) == 0x3Cu && cover.Row(3u) == 0u, "a box covers its cells");
        cover.Add(-3.0f, -2.0f, 40.0f, 0.2f);
        Check(cover.Row(0u) == 0xFFFFFFFFu, "beyond the edges");
        cover.Clear();
        for (int i = 0; i < 4; ++i)
            cover.Add(9.0f + 0.2f * i, 7.0f, 9.05f + 0.2f * i, 8.0f);
        Check(cover.Row(7u) == 1u << 9, "many small shapes add up");
    }
    // The original's bloom: none up to 231 of 255, all from twice that light on.
    Check(OriginalBloom(1.38f) == 0.0f && OriginalBloom(2.79f) == 1.0f && std::fabs(OriginalBloom(2.083f) - 0.5f) < 0.01f, "threshold of the bloom");
    Check(BloomShare(0.0f, 0.0f, 0.0f) == 0.0f && BloomShare(0.9f, 0.6f, 0.0f) == 1.0f, "share by brightness");

    // hglowdaybloom: a place of the screen and back, and the lobe of the bloom round the sun.
    {
        Camera(0.1f, 0.2f, view, proj);
        float d[3];
        Direction(view, proj, 0.3f, 0.7f, d);
        Check(OnScreen(view, proj, d, &u, &v) && std::fabs(u - 0.3f) < 1e-3f && std::fabs(v - 0.7f) < 1e-3f, "screen to direction and back");

        Camera(0.0f, 0.0f, view, proj);
        const float sun[3] = {0.0f, 0.45f, 0.89f};
        float sunU = 0.0f, sunV = 0.0f;
        Check(OnScreen(view, proj, sun, &sunU, &sunV), "the sun is ahead");
        // A bloom of just that shape, red twice as strong as green, over a source that is a quarter of it.
        const auto lobe = [&](const float* d, float u, float v, float* bloom, float* source, float* wanted, float* laid) {
            float x = 0.0f, y = 0.0f;
            Check(OnScreen(view, proj, d, &x, &y) && std::fabs(x - u) < 1e-3f && std::fabs(y - v) < 1e-3f, "the place of the direction");
            *wanted += 0.1f;
            *laid += 0.4f;
            const float dx = (x - sunU) * 1.765f, dy = y - sunV;
            const float n = std::max(1.0f - (dx * dx + dy * dy) / (1.2f * 1.2f), 0.0f);
            bloom[0] = 0.8f * n * n;
            bloom[1] = 0.4f * n * n;
            bloom[2] = 0.0f;
            source[0] = source[1] = source[2] = 0.2f;
        };
        SunLobe out;
        Check(FitSunLobe(view, proj, sun, lobe, &out) && std::fabs(out.radius - 1.2f) < 0.12f, "its radius is found");
        Check(std::fabs(out.gain[0] - 4.0f) < 0.6f && std::fabs(out.gain[1] - 0.5f * out.gain[0]) < 1e-3f && out.gain[2] == 0.0f, "its colour too");
        Check(std::fabs(out.sky - 0.25f) < 1e-3f, "and what the sky keeps");
        const auto dark = [](const float*, float, float, float* bloom, float* source, float*, float*) {
            for (int i = 0; i < 3; ++i)
                bloom[i] = source[i] = 0.0f;
        };
        SunLobe none;
        Check(FitSunLobe(view, proj, sun, dark, &none) && none.share == 0.0f && none.gain[0] == 0.0f, "a dim sky has none");
        const float away[3] = {0.0f, 0.45f, -0.89f};
        Check(!FitSunLobe(view, proj, away, lobe, &out), "nor has one with the sun behind the camera");
        float source[3];
        const float white[3] = {1.0f, 1.0f, 1.0f}, dim[3] = {0.5f, 0.5f, 0.5f};
        LobeSource(white, 0.55f, source);
        Check(source[0] == 1.0f && std::fabs(source[1] - 0.7f) < 1e-6f && std::fabs(source[2] - 0.35f) < 1e-6f, "white is the full source");
        LobeSource(dim, 0.55f, source);
        Check(source[0] == 0.0f, "below the level there is none");

        // hglowgreen: first camp at 18:30, CR56 and CR13
        const auto light = [](const float* g) { return 0.3f * g[0] + 0.59f * 0.7f * g[1] + 0.11f * 0.35f * g[2]; };
        const float evening[3] = {0.52f, 0.46f, 0.08f}, red[3] = {0.17f, 0.07f, 0.0f}, morning[3] = {0.30f, 0.33f, 0.05f};
        float camp[3] = {1.26f, 1.79f, 1.40f}, cr56[3] = {1.39f, 1.05f, 0.03f}, cr13[3] = {0.39f, 0.81f, 0.86f};
        const float asBright = light(camp);
        NoGreener(evening, 0.9f, camp);
        Check(std::fabs(0.7f * camp[1] - 0.9f * camp[0]) < 1e-3f && std::fabs(light(camp) - asBright) < 1e-4f, "a white sky gives no green light, and as much");
        NoGreener(red, 0.9f, cr56);
        Check(std::fabs(cr56[0] - 1.39f) < 1e-5f && std::fabs(cr56[1] - 1.05f) < 1e-5f, "golden light stays as it is");
        NoGreener(morning, 0.9f, cr13);
        Check(std::fabs(cr13[1] - 0.81f) < 1e-5f, "so does light that is that green in the original");

        const float bright[3] = {4.0f, 4.0f, 4.0f}, grey[3] = {0.5f, 0.5f, 0.5f}, much[3] = {0.5f, 0.5f, 0.5f};
        float wanted = 0.0f, laid = 0.0f;
        SkyRoom(bright, white, much, 0.6f, &wanted, &laid);
        Check(std::fabs(wanted) < 0.01f && laid > 0.5f, "a white sky in a dark corner has no room, the glow would light it up");
        wanted = laid = 0.0f;
        const float half[3] = {OriginalCurve(0.5f), OriginalCurve(0.5f), OriginalCurve(0.5f)};
        SkyRoom(grey, half, much, 1.0f, &wanted, &laid);
        Check(wanted > 0.6f, "a grey one takes the bloom");
        float less[3];
        LessGlow(grey, much, 0.6f, 1.0f, 0.7f, less);
        Check(std::fabs(less[0] - 0.5f) < 1e-6f, "all of the glow laid and taken out again: the sky itself");
        LessGlow(white, much, 0.6f, 0.0f, 1.0f, less);
        Check(std::fabs(less[0] - 1.0f) < 1e-6f, "white stays white without any");
        LessGlow(grey, much, 0.6f, 0.0f, 1.0f, less);
        Check(std::fabs(less[0] - 0.2f / 0.7f) < 1e-5f, "and a grey one looks darker");
        // The glow follows from the picture before, in which the sky (.9) has a tenth of it: taken out in full it swings, taken out as laid it rests.
        for (const float out : {1.0f, 0.1f})
        {
            float g = 0.0f, last = 0.0f;
            for (int i = 0; i < 40; ++i)
            {
                const float seen = 0.9f + 0.1f * g * 0.1f, left = std::max((seen - out * g) / (1.0f - out * g), 0.0f);
                const float found[3] = {left, left, left};
                last = g;
                LobeSource(found, 0.55f, source);
                g = std::min(2.0f * source[0], 0.6f);
            }
            Check((std::fabs(g - last) > 0.3f) == (out == 1.0f), "a share of the glow has to be taken out as it was laid");
        }
        Check(LooksLikeSky(0xFFDCDCDCu, 1.0f) && !LooksLikeSky(0xFF646464u, 1.0f) && LooksLikeSky(0xFF7D7D7Du, 0.7f), "sky and trees");
        Check(ShareOf(0x80402010u, 0.5f) == 0x80201008u, "a share of a texel");
    }

    // Straight down: nothing.
    Camera(1.5f, 0.0f, view, proj);
    Check(!HorizonBand(view, proj, 0.0f, 0.07f, 960.0f, 544.0f, 100.0f, 0.0f, &band), "no horizon looking down");

    const float eye[3] = {0, 0, 0}, near[3] = {1.7f, 0, 0}, far[3] = {40, 0, 0};
    const float ahead[3] = {0, 0, 1}, turned[3] = {1, 0, 0}, slight[3] = {0.1f, 0, 0.995f};
    Check(!Cut(eye, near, ahead, slight), "driving is no cut");
    Check(Cut(eye, far, ahead, ahead) && Cut(eye, eye, ahead, turned), "jump and turn are cuts");
    Check(Daylight(-0.1f) == 0.0f && Daylight(0.5f) == 1.0f, "none at night");

    // A screen blend of red 0.4 over (R 100, G 50, B 200) and back.
    const uint32_t screened = 0xFF000000u | 200u << 16 | 50u << 8 | (100u + 102u * 155u / 255u);
    const uint32_t back = Without(screened, 0xFF660000u);
    Check(std::abs(static_cast<int>(back & 0xFFu) - 100) <= 1 && (back >> 8) == (screened >> 8), "the glow comes out again");

    Check(BelowHigh(0.37f, 0.52f) == 1.0f && BelowHigh(0.58f, 0.52f) == 0.0f && BelowHigh(0.9f, 0.0f) == 1.0f, "none by day");
    Check(BelowHigh(0.485f, 0.52f) > 0.4f && BelowHigh(0.485f, 0.52f) < 0.6f, "faded out before that");

    // Dark pixel (R 8) under a texel with red 0.4, three quarters of it spill: it cannot have got all of it.
    const uint32_t glow = 0xC0660000u, dark = 0xFF000000u | 8u;
    Check((Without(dark, 0xFF660000u) & 0xFFu) == 8u, "darker than what was added: left alone");
    const uint32_t restOnly = 0xFF000000u | 60u; // 0.4 x a quarter = 25 of 255 screened over 39
    Check(std::abs(static_cast<int>(WithoutSpillApart(restOnly, glow, true) & 0xFFu) - 39) <= 2, "near: only the rest comes out");
    Check((WithoutSpillApart(restOnly, glow, false) & 0xFFu) == (WithoutSpillApart(restOnly, glow, true) & 0xFFu),
          "darker than the whole glow: near too");

    // The safety net: pictures of 33.4 ms keep the glow, late ones of a busy GPU that a smaller picture cannot help take it away.
    {
        const auto run = [](Relief& r, float seconds, float interval, float load, bool helpless) {
            float kept = r.fade;
            for (float t = 0.0f; t < seconds * 1000.0f; t += interval)
                kept = r.Step(interval, load, helpless);
            return kept;
        };
        // `pictures` with one of `every` late (50 ms), the others on time.
        const auto mixed = [](Relief& r, int pictures, int every, float load) {
            for (int i = 0; i < pictures; ++i)
                r.Step(i % every == every - 1 ? 50.0f : 33.4f, load, true);
        };
        Relief r;
        mixed(r, 1800, 30, 34.0f);
        Check(!r.out && r.fade == 1.0f, "a race with a late picture now and then: it stays");
        mixed(r, 900, 6, 29.0f);
        Check(!r.out, "late with GPU and CPU on time (hitches): it stays");
        mixed(r, 300, 6, 36.0f);
        Check(r.out, "one in six late on a busy GPU: it leaves");
        r = Relief();
        Check(run(r, 20.0f, 33.4f, 33.0f, true) == 1.0f, "on time: it stays");
        Check(run(r, 20.0f, 50.0f, 36.0f, false) == 1.0f, "late, but a smaller picture can still help: it stays");
        r = Relief();
        const float half = run(r, 1.2f, 40.0f, 36.0f, true);
        Check(half > 0.0f && half < 1.0f, "it leaves over about a second");
        Check(run(r, 1.5f, 40.0f, 36.0f, true) == 0.0f, "and is gone");
        mixed(r, 900, 10, 36.0f);
        Check(r.out, "one in ten still late: it stays away");
        run(r, 5.0f, 33.4f, 33.0f, true);
        Check(r.out, "not before six seconds on time");
        Check(run(r, 4.0f, 33.4f, 33.0f, true) == 1.0f, "back, slowly, without room to spare");
        run(r, 3.0f, 40.0f, 36.0f, true);
        Check(r.out && r.hold == 12000.0f, "gone again soon: twice as long to come back");
        run(r, 8.0f, 33.4f, 33.0f, true);
        Check(r.out, "eight seconds are not twelve");
        mixed(r, 450, 100, 36.0f);
        Check(!r.out, "one late picture in a hundred does not keep it away");

        // The display tells what came late: times that swing do not count, a late picture does, up to three pictures after it was slow.
        r = Relief();
        for (int i = 0; i < 1800; ++i)
            r.Step(i % 2 ? 26.8f : 40.0f, 34.0f, true, 0);
        Check(!r.out && r.fade == 1.0f && r.share == 0.0f, "times swing, all shown on time: it stays");
        for (int i = 0; i < 600; ++i)
            r.Step(33.4f, i % 6 == 2 ? 36.0f : 20.0f, true, i % 6 == 5 ? 1 : 0);
        Check(r.out, "one in six shown late: it leaves");
        for (int i = 0; i < 400; ++i)
            r.Step(i % 2 ? 26.8f : 40.0f, 34.0f, true, 0);
        Check(!r.out && r.fade == 1.0f, "and is back though the times swing");

        // The stutter of a load: after a start and after a gap nothing counts for five seconds, and the glow is in.
        r = Relief();
        run(r, 4.0f, 50.0f, 36.0f, true);
        Check(r.out, "without a start: late pictures count");
        r.Restart();
        Check(r.fade == 1.0f && !r.out, "a start lets it in");
        Check(run(r, 4.9f, 100.0f, 90.0f, true) == 1.0f && r.share == 0.0f, "the stutter of loading is not judged");
        run(r, 4.0f, 50.0f, 36.0f, true);
        Check(r.out, "after that late pictures count again");
        r.Step(2000.0f, 0.0f, true);
        Check(!r.out && r.fade == 1.0f && r.settle > 0.0f, "a load starts the net over");
    }

    // Pictures without the passes of the glow: late ones are not its fault.
    {
        Relief r;
        for (int i = 0; i < 900; ++i)
            r.Step(50.0f, 36.0f, true, 1, false);
        Check(!r.out && r.fade == 1.0f && r.share == 0.0f, "late without the passes: the net does not count them");
        for (int i = 0; i < 200; ++i)
            r.Step(50.0f, 36.0f, true, 1, true);
        Check(r.out, "late with them: it leaves");
        for (int i = 0; i < 400; ++i)
            r.Step(33.4f, 20.0f, true, 0, false);
        Check(!r.out, "on time without them: it may come back");
    }

    // Where it would add less than `least` levels its passes are left out.
    {
        Worth w;
        for (uint32_t i = 0u; i + 1u < Worth::kLook; ++i)
            Check(w.Step(0.09f, 0.0f, 1.0f), "drawn until the whole sky was looked at");
        Check(!w.Step(0.09f, 0.0f, 1.0f) && w.away, "a dark sky: left out");
        Check(!w.Step(0.09f, 1.4f / (255.0f * 0.09f), 1.0f), "a little over the limit: still out");
        Check(w.Step(0.09f, 1.6f / (255.0f * 0.09f), 1.0f), "half a level over it: back");
        Check(w.Step(0.09f, 1.1f / (255.0f * 0.09f), 1.0f), "and it stays until it is below the limit");
        Check(!w.Step(0.09f, 0.9f / (255.0f * 0.09f), 1.0f), "below: out");
        Check(w.Step(Worth::kThings, 0.0f, 1.0f), "strong enough for bright things: always drawn");
        w.Step(0.0f, 0.0f, 1.0f);
        Check(w.away, "no strength: out");
        w.Restart();
        Check(w.Step(0.0f, 0.0f, 1.0f), "another place: drawn first");
        for (int i = 0; i < 20; ++i)
            Check(w.Step(0.0f, 0.0f, 0.0f), "0: never left out");
    }
    {
        SkySources s;
        for (uint32_t i = 0u; i + 1u < SkySources::kColumns; ++i)
            Check(s.Take(0.0f) == 1.0f, "a column not looked at yet counts as bright");
        Check(s.Take(0.0f) == 0.0f, "all dark");
        Check(s.Take(0.5f) == 0.5f && s.Take(0.1f) == 0.5f, "the brightest column counts");
        const float white[3] = {1.0f, 1.0f, 1.0f}, dim[3] = {0.4f, 0.4f, 0.4f};
        Check(SkySource(white, 0.6f) > 0.99f && SkySource(dim, 0.6f) == 0.0f, "the source goes by the level");
    }

    if (g_failures == 0)
        printf("horizon_glow_test: all passed\n");
    return g_failures == 0 ? 0 : 1;
}
