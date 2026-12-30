// Host test: when the films play and how one is skipped (film_rules.h).
#include "fuelgx/film_clock.h"
#include "fuelgx/film_rules.h"

#include <cmath>
#include <cstdio>

using namespace fuelgx;

static int g_checks = 0, g_failures = 0;
#define CHECK(c)                                                    \
    do                                                              \
    {                                                               \
        ++g_checks;                                                 \
        if (!(c))                                                   \
        {                                                           \
            ++g_failures;                                           \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); \
        }                                                           \
    } while (0)

// Runs a film with a button held from `from` to `to`; the second at which it is over, or `length`.
static float Ends(float from, float to, float length, bool* skipped = nullptr)
{
    FilmSkip skip;
    int i = 0;
    for (; static_cast<float>(i) / 60.0f < length && !skip.Over(); ++i)
    {
        const float t = static_cast<float>(i) / 60.0f;
        skip.Step(t, t >= from && t < to);
    }
    if (skipped)
        *skipped = skip.Skipped();
    return static_cast<float>(i) / 60.0f;
}
static bool Near(float a, float b) { return a > b - 0.05f && a < b + 0.05f; }

int main()
{
    bool skipped = true;
    CHECK(Near(Ends(-1.0f, -1.0f, 10.0f, &skipped), 10.0f) && !skipped); // nobody touches it
    CHECK(Near(Ends(5.0f, 5.1f, 10.0f, &skipped), 6.0f) && skipped);     // a second of black after the button
    CHECK(Near(Ends(0.5f, 0.6f, 10.0f), 2.5f));                          // early: remembered until 1.5 s
    CHECK(Near(Ends(0.0f, 0.2f, 10.0f), 10.0f));                         // the button that started it does not end it
    CHECK(Near(Ends(0.0f, 0.4f, 10.0f), 2.5f));                          // unless it is held
    CHECK(Near(Ends(9.5f, 9.6f, 10.0f), 10.0f));                         // the end comes first
    {
        FilmSkip skip;
        skip.Step(3.0f, true);
        CHECK(skip.Light() == 1.0f && skip.Skipped() && !skip.Over());
        skip.Step(3.5f, false);
        CHECK(Near(skip.Light(), 0.5f));
        skip.Step(9.0f, false);
        CHECK(skip.Light() == 0.0f && skip.Over());
    }
    CHECK(ZoneFilm("Crater of the Moon") == "Crater_of_the_Moon" && ZoneFilm("YellowStone") == "YellowStone");
    {
        OwedFilms owed;
        CHECK(!owed.Owed(3u) && !owed.DueAt(3u, false) && owed.VisitedToSave(0x9u, 3u) == 0x9u);
        // Two zones at once, each its own: not before a race, and not in the other one
        owed.Owe(3u);
        owed.Owe(18u);
        CHECK(owed.DueAt(3u, false) && owed.DueAt(18u, false) && !owed.DueAt(3u, true) && !owed.DueAt(18u, true) && !owed.DueAt(4u, false));
        // No memory: it stays owed, as often as it takes
        CHECK(!owed.Tried(3u, FilmStart::NotNow) && owed.DueAt(3u, false) && !owed.Tried(3u, FilmStart::NotNow) && owed.DueAt(3u, false));
        // The save leaves out only the zone the next game begins in; a zone elsewhere must not lose its races and marks
        const uint32_t visited = 0x40009u;
        CHECK(owed.VisitedToSave(visited, 3u) == 0x40001u && owed.VisitedToSave(visited, 18u) == 0x9u);
        CHECK(owed.VisitedToSave(visited, 0u) == visited && owed.VisitedToSave(visited, ~0u) == visited);
        // Shown or skipped: never again, and the other zone still owes its own
        CHECK(owed.Tried(3u, FilmStart::Plays) && !owed.Owed(3u) && owed.VisitedToSave(visited, 3u) == visited && owed.DueAt(18u, false));
        // The file is gone or broken: settled as well
        CHECK(owed.Tried(18u, FilmStart::Never) && !owed.Owed(18u) && owed.VisitedToSave(visited, 18u) == visited);
        owed.Owe(32u); // no such zone
        CHECK(!owed.Owed(32u) && !owed.Owed(0u) && owed.VisitedToSave(visited, 32u) == visited);
    }
    CHECK(FilmFile("Intro") == "ux0:data/fuel/VIDEOS/720P/Intro.bik" && FilmFile("Lake_Powell") == "ux0:data/fuel/VIDEOS/720P/Lake_Powell.bik");
    CHECK(FilmAudioTrack("VIDGMPL", 1) == 0 && FilmAudioTrack("VIDGMPL", 2) == 1 && FilmAudioTrack("VIDGMPL", 5) == 4);
    CHECK(FilmAudioTrack("VIDGMPL", 10) == 0 && FilmAudioTrack("Intro", 3) == 0);
    CHECK(FilmsPlay(1, false, false) && !FilmsPlay(0, false, false) && !FilmsPlay(1, false, true)); // no test waits for a film
    CHECK(FilmsPlay(2, false, true) && !FilmsPlay(2, true, false) && !FilmsPlay(3, true, true));
    {
        // The clock is that of the sound; without it, or after its end, that of the console
        FilmClock clock;
        CHECK(clock.Step(0.0, 0.5) == 0.0 && clock.Step(1.25, 0.016) == 1.25 && clock.Step(1.2, 0.016) == 1.25);
        CHECK(std::fabs(clock.Step(-1.0, 0.05) - 1.30) < 1e-9 && std::fabs(clock.Step(-1.0, 3600.0) - 1.40) < 1e-9); // suspended
        const double t = 1.0 / 30.0;
        CHECK(NextFilmPicture(0.0, t, -1, 0) == -1 && NextFilmPicture(0.0, t, -1, 4) == 0);
        CHECK(NextFilmPicture(0.5 * t, t, 0, 9) == -1 && NextFilmPicture(t, t, 0, 9) == 1);
        CHECK(NextFilmPicture(2.0 * t, t, 0, 9) == 1);                                          // a little late: one after the other
        CHECK(NextFilmPicture(6.0 * t, t, 0, 9) == 6 && NextFilmPicture(6.0 * t, t, 0, 4) == 3); // too late: left out, as far as decoded
        // A console that shows every picture of a film misses none
        int64_t shown = -1;
        int left = 0;
        for (double at = 0.0; shown < 299; at += 1.0 / 60.0)
            if (const int64_t next = NextFilmPicture(at, t, shown, 300); next >= 0)
            {
                left += static_cast<int>(next - shown - 1);
                shown = next;
            }
        CHECK(left == 0);
        // Two thirds of the speed: it gives up after about four and a half seconds; nine tenths of a second late is let pass
        FilmLag slow;
        double gaveUp = 0.0;
        for (double at = 0.0; at < 60.0 && gaveUp == 0.0; at += 1.0 / 60.0)
            if (slow.TooSlow(at, t, static_cast<int64_t>(at * 20.0), 1800))
                gaveUp = at;
        CHECK(gaveUp > 4.4 && gaveUp < 4.7);
        FilmLag fine;
        CHECK(!fine.TooSlow(10.0, t, 273, 1800) && std::fabs(fine.Worst() - 0.9) < 1e-9);
        CHECK(!fine.TooSlow(70.0, t, 1800, 1800)); // everything is decoded
    }
    std::printf("film_rules_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
