// FitHaze against the formula of every vertex (RetailScatter), and the scopes that hand its rows to the draws.
#include "fuelgx/object_haze.h"
#include "fuelgx/tunable.h"

#include <initializer_list>
#include <math.h>
#include <stdio.h>

#include <algorithm>

using namespace fuelgx;

static int g_fail = 0;
static void Check(bool ok, const char* what, double got = 0.0)
{
    if (!ok)
    {
        printf("FAIL %s (%g)\n", what, got);
        ++g_fail;
    }
}

static Vec3f Shown(const Vec3f& c, float exposure) // mesh_fp.inc
{
    const auto curve = [&](float x) {
        const float t = fminf(fmaxf(x * exposure, 0.0f), 1.0f);
        return t * (1.85f - 0.85f * t);
    };
    return {curve(c.x), curve(c.y), curve(c.z)};
}

static float Colour(float shown, float exposure) // what the tone curve shows as `shown`
{
    float lo = 0.0f, hi = 1e4f;
    for (int i = 0; i < 50; ++i)
    {
        const float m = 0.5f * (lo + hi);
        (Shown({m, m, m}, exposure).x < shown ? lo : hi) = m;
    }
    return lo;
}

// Largest difference on the screen, in steps, at 27 places of the box for a black, a middle and a bright surface.
static float TrueError(const RetailLight& l, const Vec3f& eye, float exposure, const HazeBox& b, const HazeFit& fit)
{
    float worst = 0.0f;
    const float colours[] = {0.0f, Colour(0.3f, exposure), Colour(0.7f, exposure)};
    for (int i = 0; i < 27; ++i)
    {
        const float q[3] = {float(i % 3 - 1), float(i / 3 % 3 - 1), float(i / 9 - 1)};
        Vec3f p = b.at;
        for (int k = 0; k < 3; ++k)
            p = {p.x + q[k] * b.half[k].x, p.y + q[k] * b.half[k].y, p.z + q[k] * b.half[k].z};
        Vec3f e, s;
        RetailScatter(l, eye, p, &e, &s);
        float v[6];
        for (int r = 0; r < 6; ++r)
            v[r] = fit.rows[r][0] * p.x + fit.rows[r][1] * p.y + fit.rows[r][2] * p.z + fit.rows[r][3];
        for (const float c : colours)
        {
            const Vec3f a = Shown({c * e.x + s.x, c * e.y + s.y, c * e.z + s.z}, exposure);
            const Vec3f o = Shown({c * v[0] + v[3], c * v[1] + v[4], c * v[2] + v[5]}, exposure);
            worst = std::max({worst, fabsf(a.x - o.x), fabsf(a.y - o.y), fabsf(a.z - o.z)});
        }
    }
    return worst * 255.0f;
}

static HazeBox Box(const Vec3f& at, float yaw, const Vec3f& half)
{
    return {at, {{cosf(yaw) * half.x, 0.0f, -sinf(yaw) * half.x}, {0.0f, half.y, 0.0f}, {sinf(yaw) * half.z, 0.0f, cosf(yaw) * half.z}}};
}

int main()
{
    struct Weather
    {
        const char* name;
        float cloud, fog;
    };
    const Vec3f car = {1.0f, 0.7f, 2.4f}, lorry = {1.3f, 1.7f, 5.5f};
    const Vec3f eye = {-53446.0f, 701.5f, 555.0f}; // as far from the origin as the game's places are
    double under = 0.0;
    // The air near the ground goes with the fourth power of the fog (retail_light.cpp): .3 is hardly to be seen, .97 a wall.
    for (const Weather& w :
         {Weather{"clear", 0.0f, 0.0f}, {"clouds", 1.0f, 0.0f}, {"haze", 0.1f, 0.3f}, {"thin fog", 0.1f, 0.69f}, {"fog", 0.85f, 0.79f}, {"storm", 0.5f, 0.97f}})
        for (const Vec3f& half : {car, lorry})
        {
            float carWorst = 0.0f, carGuess = 0.0f, farWorst = 0.0f;
            for (const float hour : {0.0f, 7.33f, 12.0f, 19.33f, 21.0f, 21.8f})
            {
                RetailLightInputs in;
                in.hour = hour;
                in.eye = eye;
                in.minGroundY = 690.0f;
                in.weather.cloud = w.cloud;
                in.weather.fog = w.fog;
                RetailLight l;
                EvaluateRetailLight(in, &l);
                for (const float d : {0.5f, 3.0f, 5.0f, 8.0f, 20.0f, 60.0f, 150.0f, 400.0f})
                    for (int i = 0; i < 64; ++i)
                    {
                        const float a = 0.3927f * float(i % 16), yaw = 0.7854f * float(i / 16);
                        const float reach = d + fabsf(sinf(yaw - a)) * half.x + fabsf(cosf(yaw - a)) * half.z;
                        const HazeBox box = Box({eye.x + sinf(a) * reach, 700.0f + half.y, eye.z + cosf(a) * reach}, yaw, half);
                        HazeFit fit;
                        // The game's races showed 0.25 to 0.35 of screenLum; an eye used to the dark takes more.
                        const float exposure = (i & 1 ? 0.3f : 1.0f) * l.screenLum;
                        FitHaze(l, eye, exposure, box, &fit);
                        const float real = TrueError(l, eye, exposure, box, fit);
                        if (fit.error <= 6.0f && (d > 0.5f || half.z < 3.0f)) // not a lorry half a metre away
                            under = std::max(under, double(real - fit.error));
                        carWorst = std::max(carWorst, real);
                        carGuess = std::max(carGuess, fit.error);
                        if (d >= 60.0f)
                            farWorst = std::max(farWorst, real);
                    }
            }
            printf("object haze: %-8s half length %.1f: largest error %5.1f, by its own estimate %5.1f, from 60 m %4.1f\n", w.name,
                   double(half.z), double(carWorst), double(carGuess), double(farWorst));
            if (w.fog == 0.0f && half.z < 3.0f)
                Check(carWorst < 5.0f, "a car in clear air", carWorst);
            if (w.fog >= 0.75f)
                Check(carGuess > 6.0f, "near and in fog it is refused", carGuess);
        }
    printf("object haze: at most %.2f steps more than the estimate where that is up to 6\n", under);
    Check(under < 2.5, "the estimate is about as large as the error", under); // a lorry 3 m away, beside its corners

    // Scopes
    RetailLight l;
    RetailLightInputs in;
    in.eye = eye;
    in.minGroundY = 690.0f;
    EvaluateRetailLight(in, &l);
    const HazeBox box = Box({eye.x + 10.0f, 700.0f, eye.z}, 0.3f, car), other = Box({eye.x + 20.0f, 700.0f, eye.z}, 0.3f, car);
    {
        const HazeScope off(box, 4, &box);
        Check(!CurrentObjectHaze(), "none before a picture is begun");
    }
    tune::Set("carhaze", 4, false);
    BeginObjectHaze(l, eye, 0.0f);
    {
        const HazeScope vehicle(box, 4, &box);
        const float* rows = CurrentObjectHaze();
        Check(rows != nullptr, "a car in clear air takes it");
        {
            const HazeScope lost(nullptr);
            Check(!CurrentObjectHaze(), "a part that came off does not");
        }
        Check(CurrentObjectHaze() == rows, "back to the vehicle");
        {
            const HazeScope second(other, 4, &other);
            Check(CurrentObjectHaze() && CurrentObjectHaze() != rows, "another object has its own");
        }
        const HazeScope rider(box, 4, &box);
        Check(CurrentObjectHaze() == rows, "the rider shares the vehicle's");
        const HazeScope strict(box, 0, &box);
        Check(!CurrentObjectHaze(), "limit 0: never");
    }
    Check(!CurrentObjectHaze(), "none after the scope");
    Check(TakeObjectHazeCounts().taken == 2u, "two objects");

    // A car that comes nearer in thin fog changes over once, and one that stays at the limit stays with what it had.
    in.weather.fog = 0.69f;
    EvaluateRetailLight(in, &l);
    const auto picture = [&](float metres) {
        BeginObjectHaze(l, eye, 0.12f);
        const HazeScope scope(Box({eye.x + metres, 700.7f, eye.z}, 0.3f, car), 4, &car);
        return CurrentObjectHaze() != nullptr;
    };
    float in4 = 0.0f, out4 = 0.0f; // where it takes the rows going away, where it gives them up coming back
    for (float m = 3.0f; m < 200.0f && in4 == 0.0f; m += 0.1f)
        in4 = picture(m) ? m : 0.0f;
    for (float m = in4; m > 3.0f && out4 == 0.0f; m -= 0.1f)
        out4 = picture(m) ? 0.0f : m;
    TakeObjectHazeCounts();
    for (int i = 0; i < 100; ++i)
        picture(in4 + (i & 1 ? 0.3f : -0.3f));
    printf("object haze: limit 4, thin fog: takes it from %.1f m, gives it up at %.1f m\n", double(in4), double(out4));
    Check(in4 > out4 + 1.0f && out4 > 0.0f, "a margin between in and out", in4 - out4);
    Check(TakeObjectHazeCounts().changed <= 1u, "no going to and fro");
    EndObjectHaze();
    printf("object_haze_test: %d failures\n", g_fail);
    return g_fail != 0;
}
