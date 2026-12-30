#include "fuelgx/race_end.h"

#include <algorithm>
#include <cmath>

namespace fuelgx {

bool LoadRaceEndFilm(const char* dpcPath, RaceEndFilm* film)
{
    *film = RaceEndFilm();
    if (!LoadRtcSceneFromFile(dpcPath, &film->scene) || film->scene.sequences.empty())
        return false;
    const RtcSequence& sequence = film->scene.sequences[0];
    film->loopTo = sequence.durationSec;
    for (const RtcMessageTimeKey& key : sequence.globalMsgs)
        for (const RtcMsg20& message : key.messages)
        {
            if (message.msgId == 0x0Cu)
                film->loopFrom = key.timeSec;
            else if (message.msgId == 0x0Du)
                film->loopTo = key.timeSec;
        }
    film->loaded = film->loopTo > 0.0f;
    return film->loaded;
}

void RaceEnd::Begin(const Vec3f& vehiclePlace, float vehicleYawRad)
{
    running = true;
    sec = fade = 0.0f;
    place = vehiclePlace;
    yawRad = vehicleYawRad;
}

void RaceEnd::Step(float dt, bool page)
{
    if (!(dt > 0.0f))
        return;
    if (running)
        sec += dt;
    const float step = dt / kFadeSec;
    fade = page ? std::min(1.0f, fade + step) : std::max(0.0f, fade - step);
}

float RaceEndFilmTime(const RaceEndFilm& film, float sec)
{
    if (!(sec > 0.0f))
        return 0.0f;
    const float loop = film.loopTo - film.loopFrom;
    if (sec < film.loopTo)
        return sec;
    return loop > 0.0f ? film.loopFrom + std::fmod(sec - film.loopFrom, loop) : film.loopTo;
}

bool EvaluateRaceEndCamera(const RaceEnd& end, const RaceEndFilm& film, RtcCameraPose* out)
{
    if (!end.running || !film.loaded || !EvaluateRtcCamera(film.scene, 0u, RaceEndFilmTime(film, end.sec), out) || !out->valid)
        return false;
    // The film lies in the frame of the vehicle: +Z ahead, +X to the left.
    const float s = std::sin(end.yawRad), c = std::cos(end.yawRad);
    const auto put = [&](const Vec3f& v) {
        return Vec3f{end.place.x + v.x * c + v.z * s, end.place.y + v.y, end.place.z + v.z * c - v.x * s};
    };
    out->eye = put(out->eye);
    out->target = put(out->target);
    return true;
}

} // namespace fuelgx
