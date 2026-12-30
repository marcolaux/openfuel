#pragma once

// What the original shows from the finish on (race states 6 "ending won" and 7 "ending lost" of 0x00633190): the page of
// the result comes at once and fades in while the world goes on under it, the player's vehicle brakes by itself, and the
// film RTC/VI_BIKE.DPC circles the place of the finish until the race is left. See docs/MENUS.md, "Race end".

#include "fuelgx/race_rtc.h"

namespace fuelgx {

struct RaceEndFilm
{
    RtcScene scene;
    bool loaded = false;
    // Messages 0x0C and 0x0D of the file: at `loopTo` it goes on from `loopFrom`, without end (0x00729B30).
    float loopFrom = 0.0f, loopTo = 0.0f;
};

bool LoadRaceEndFilm(const char* dpcPath, RaceEndFilm* film);

struct RaceEnd
{
    static constexpr float kFadeSec = 1.0f; // 0x00632F89, 0x004B6050

    bool running = false; // from the finish until the race is left
    float sec = 0.0f;     // since the finish
    float fade = 0.0f;    // of the page and of the tint over the picture, 0..1
    Vec3f place = {0.0f, 0.0f, 0.0f};
    float yawRad = 0.0f;

    // The film stands where the vehicle was at the finish, turned to its heading only (message 0xE9, 0x00535260), and
    // does not follow it.
    void Begin(const Vec3f& vehiclePlace, float vehicleYawRad);
    // `page`: a page of the result is open.
    void Step(float dt, bool page);
    void Stop() { running = false; } // the tint still fades out
};

// Where in the film `sec` seconds after its start are.
float RaceEndFilmTime(const RaceEndFilm& film, float sec);

// The camera of the film in the world. False without the film or outside the end of a race.
bool EvaluateRaceEndCamera(const RaceEnd& end, const RaceEndFilm& film, RtcCameraPose* out);

} // namespace fuelgx
