// film_clock.h - which picture of a film decoded on the console is due, and when the console is too slow for it.
// No SDK in here: tests/film_rules_test.cpp. The decoder is src/bink_pipeline.h.
#pragma once

#include <algorithm>
#include <cstdint>

namespace fuelgx
{

// The time of the film is that of its sound, which never waits for a picture. Without sound, or after its end, it is the
// clock of the console, in which a pause (the console was suspended) counts as a tenth of a second.
class FilmClock
{
public:
    // Once a picture. `soundAt`: seconds of the film that have been heard, negative: there is no sound (any more).
    double Step(double soundAt, double dt)
    {
        if (soundAt >= 0.0)
            time_ = std::max(time_, soundAt);
        else
            time_ += std::clamp(dt, 0.0, 0.1);
        return time_;
    }
    double Time() const { return time_; }

private:
    double time_ = 0.0;
};

// The picture to show at `time`, or -1 to leave the present one. `shown`: the present one, -1 before the first.
// `finished`: so many pictures are decoded. One after the other as long as they are late by less than one and a half, for an
// even motion; then those that are too late are left out.
inline int64_t NextFilmPicture(double time, double period, int64_t shown, int64_t finished)
{
    const int64_t next = shown + 1;
    if (next >= finished)
        return -1;
    if (shown < 0)
        return next;
    constexpr double kEarly = 0.008; // half a picture of the screen
    const double late = time + kEarly - static_cast<double>(next) * period;
    if (late < 0.0)
        return -1;
    if (late <= 1.5 * period)
        return next;
    return std::min(next + static_cast<int64_t>(late / period), finished - 1);
}

// Every picture of a Bink film builds on the one before it, so a console that falls behind cannot jump ahead. A little is
// caught up again; a second and a half is not, and a sound without its pictures is worse than no film.
class FilmLag
{
public:
    static constexpr double kGiveUp = 1.5;

    // `finished` of `total` pictures are decoded.
    bool TooSlow(double time, double period, int64_t finished, int64_t total)
    {
        const double lag = finished < total ? time - static_cast<double>(finished) * period : 0.0;
        worst_ = std::max(worst_, lag);
        return lag > kGiveUp;
    }
    double Worst() const { return worst_; }

private:
    double worst_ = 0.0;
};

} // namespace fuelgx
