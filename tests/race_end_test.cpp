// The end of a race: film loop and place, fade of the page (race_end.h).
#include "fuelgx/race_end.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace fuelgx;

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                  \
    do {                                                          \
        ++g_checks;                                               \
        if (!(c)) { ++g_failed; std::printf("FAIL %d: %s\n", __LINE__, #c); } \
    } while (0)

static bool Near(float a, float b, float eps = 0.01f) { return std::fabs(a - b) < eps; }

static void TestFade()
{
    RaceEnd end;
    end.Step(0.5f, false); // driving
    CHECK(!end.running && end.fade == 0.0f && end.sec == 0.0f);
    end.Begin({1.0f, 2.0f, 3.0f}, 0.5f);
    CHECK(end.running && end.fade == 0.0f);
    for (int i = 0; i < 30; ++i)
        end.Step(1.0f / 60.0f, true);
    CHECK(Near(end.fade, 0.5f) && Near(end.sec, 0.5f));
    for (int i = 0; i < 60; ++i)
        end.Step(1.0f / 60.0f, true);
    CHECK(end.fade == 1.0f && Near(end.sec, 1.5f));
    end.Step(0.0f, true);
    end.Step(-1.0f, true);
    end.Step(NAN, true);
    CHECK(end.fade == 1.0f && Near(end.sec, 1.5f));
    end.Stop();
    end.Step(0.25f, false);
    CHECK(!end.running && Near(end.fade, 0.75f) && Near(end.sec, 1.5f));
    end.Step(5.0f, false);
    CHECK(end.fade == 0.0f);
    end.Begin({}, 0.0f); // the next race
    CHECK(end.running && end.sec == 0.0f && end.fade == 0.0f);
}

static void TestLoop()
{
    RaceEndFilm film;
    film.loopFrom = 4.0f;
    film.loopTo = 34.0f;
    CHECK(RaceEndFilmTime(film, -1.0f) == 0.0f);
    CHECK(RaceEndFilmTime(film, 3.0f) == 3.0f);
    CHECK(Near(RaceEndFilmTime(film, 34.5f), 4.5f)); // not from the beginning
    CHECK(Near(RaceEndFilmTime(film, 64.5f), 4.5f));
    for (float t = 0.0f; t < 200.0f; t += 0.37f)
        CHECK(RaceEndFilmTime(film, t) >= 0.0f && RaceEndFilmTime(film, t) <= 34.0f);
    film.loopFrom = film.loopTo; // nothing to repeat: the last picture stays
    CHECK(RaceEndFilmTime(film, 99.0f) == 34.0f);

    RaceEnd end;
    end.Begin({}, 0.0f);
    RtcCameraPose pose;
    CHECK(!EvaluateRaceEndCamera(end, RaceEndFilm(), &pose)); // no file: the player's view stays
    CHECK(!LoadRaceEndFilm("/nowhere/VI_BIKE.DPC", &film) && !film.loaded);
}

static void TestGameFile()
{
    const char* dir = std::getenv("FUEL_GAME_DIR");
    const char* home = std::getenv("HOME");
    const std::string path = (dir && dir[0] ? std::string(dir) : std::string(home ? home : "") + "/Projects/fuel-game") + "/RTC/VI_BIKE.DPC";
    RaceEndFilm film;
    if (!LoadRaceEndFilm(path.c_str(), &film))
    {
        std::printf("race_end_test: no game data, film not checked\n");
        return;
    }
    CHECK(Near(film.loopFrom, 4.667f) && Near(film.loopTo, 34.667f));
    RaceEnd end;
    end.Begin({100.0f, 10.0f, 200.0f}, 0.0f);
    RtcCameraPose p;
    CHECK(EvaluateRaceEndCamera(end, film, &p));
    CHECK(Near(p.eye.x, 103.97f, 0.05f) && Near(p.eye.y, 11.66f, 0.05f) && Near(p.eye.z, 209.81f, 0.05f)); // ahead, left
    CHECK(Near(p.fovRadians, 1.487f, 0.01f));
    CHECK(Near(p.fovDeg, 69.2f, 0.3f)); // vertical
    end.yawRad = 1.5707963f; // facing +X, the left side is -Z
    CHECK(EvaluateRaceEndCamera(end, film, &p));
    CHECK(Near(p.eye.x, 109.81f, 0.05f) && Near(p.eye.z, 196.03f, 0.05f));
    // Round the place at the same height, also across the loop, without a jump.
    Vec3f last = {};
    for (int i = 0; i < 4200; ++i)
    {
        end.sec = 5.0f + static_cast<float>(i) / 60.0f;
        CHECK(EvaluateRaceEndCamera(end, film, &p));
        CHECK(Near(p.eye.y, 25.59f, 0.1f) && Near(std::hypot(p.eye.x - 100.0f, p.eye.z - 200.0f), 9.82f, 0.15f));
        if (i > 0)
            CHECK(std::hypot(p.eye.x - last.x, p.eye.z - last.z) < 0.2f);
        last = p.eye;
    }
    end.Stop();
    CHECK(!EvaluateRaceEndCamera(end, film, &p));
}

int main()
{
    TestFade();
    TestLoop();
    TestGameFile();
    std::printf("race_end_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
