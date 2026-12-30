// What the race music follows when nobody else drives: the clock, or the vehicle that is hunted, stands in for the rival ahead
// (RaceSeen in race_heat.h). Time to spare is distance to it: with three seconds or less it is as near as a rival beside the car, from
// twenty on nobody is near. Nobody is ever "in front" of a clock, so the easy music of a leader does not come.
#pragma once

#include "fuelgx/race_heat.h"

namespace fuelgx
{

inline void AgainstClock(RaceSeen* s, float secondsToSpare)
{
    const float spare = secondsToSpare < 0.0f ? 0.0f : (secondsToSpare > 60.0f ? 60.0f : secondsToSpare);
    s->ahead = 6.0f + 3.0f * spare;
    s->behind = 999.0f;
    s->place = 2;
}

inline void AfterTarget(RaceSeen* s, float metres)
{
    s->ahead = metres;
    s->behind = 999.0f;
    s->place = 2;
}

// Seconds to spare against the best medal that can still be won. `times`: gold, silver, bronze; `done`: part of the course, 0 to 1.
inline float SpareForMedal(const float (&times)[3], float done, float elapsed)
{
    for (const float time : times)
    {
        const float spare = time * done - elapsed;
        if (time > 0.0f && spare > -5.0f)
            return spare;
    }
    return 18.0f; // Nothing is left to win: driving home
}

// Seconds to spare until the next gate, when the time runs out there. `metresPerSecond`: how fast it went so far.
inline float SpareForGate(float secondsLeft, float metres, float metresPerSecond)
{
    return secondsLeft - metres / (metresPerSecond > 12.0f ? metresPerSecond : 12.0f);
}

} // namespace fuelgx
