// fuelgx/race_weather.h
//
// Weather and hour of a race as the original makes them (docs/LIGHTING.md, "Weather of the races"): the texts of the line
// AddMissionParam in GameTsc/Story/hubinfos.tsc (0x005759C0, 0x00575B00; started by 0x00631BD0, hour 0x00631AA0).
// The scripts of the races also have bits, EMD_SetWeatherScenario; the command does nothing in the shipped game (0x00551F50).
#pragma once

#include <stdint.h>

namespace fuelgx
{

struct MissionParamInfo;

// An amount below 0 is open: the race does not say it, and the original takes that of the weather maps of the world.
constexpr float kOpenAmount = -1.0f;

struct WeatherAmounts
{
    float cloud = kOpenAmount;
    float rain = kOpenAmount;
    float snow = kOpenAmount;
    float wind = kOpenAmount;     // 1 is 27 m/s (Param 5460)
    float humidity = kOpenAmount; // G; no text of the game has it. Not the wetness of the ground, which is the rain (0x005B9668)
    float fog = kOpenAmount;      // the number behind the text
};

// The weather maps of the world at one place, 0..1 (SampleWeatherMaps of world_terrain.h). They do not change with time.
struct WeatherMapSample
{
    float cloud = 0.0f, wind = 0.0f, fog = 0.0f;
    float falling = 0.0f; // rain or snow, by the height
};

// The maps of fog, rain and snow, and clouds are read like this (end of 0x005B9E50, 0x005BA530, 0x005BAC10): a tenth is nothing, .9 is all.
// Wind (0x006B4BB0) and humidity are taken as they are.
constexpr float WeatherMapAmount(float map)
{
    const float amount = (map - 0.1f) * 1.25f;
    return amount > 1.0f ? 1.0f : amount > 0.0f ? amount : 0.0f;
}

struct WeatherText
{
    WeatherAmounts amounts; // without fog
    bool tornado = false;
};

struct RaceWeather
{
    WeatherAmounts start, end; // an amount is given in both or open in both
    float startHour = kOpenAmount, endHour = kOpenAmount;
    bool tornado = false;
};

// The clock of the game (0x005B89E0): 8:00 when the game starts and 96 seconds a second (Param 371), a day in 15 minutes. It goes on
// in a race, whose own hour hides it, and stands while the game is paused (0x005573F0) and while something loads.
struct DayClock
{
    static constexpr float kStartHour = 8.0f;
    static constexpr float kHoursPerSec = 96.0f / 3600.0f;
    // Where the film of a zone sets it (0x00481E40, 0x0046AB10): 48 whole days, 8:00 again
    static constexpr double kFilmSeconds = 43200.0;
    float hour = kStartHour;
    double seconds = 0.0; // Running time. The loops of the traffic go by it too (0x004E0CF0)
    void Step(float dt);
    void SetByFilm();
};

// "C#30_R#0_W#40", "SUN", "C#0_TOR_W#100", "NONE"
WeatherText ParseWeatherText(const char* text);

// `mission` may be null (no line).
RaceWeather ResolveRaceWeather(const MissionParamInfo* mission);

// How far the race has come for its weather (0x00632250): the square of the straight way from the start, as a share of that to the
// finish, up to 1. 0 all the way when both are the same place.
float RaceWeatherShare(float startX, float startZ, float finishX, float finishZ, float x, float z);

// The weather between start and finish. Snow keeps its amount of the start, as in the original.
WeatherAmounts RaceWeatherAt(const RaceWeather& weather, float share);

// The hour, 0..24; `share` the greatest so far, as the clock never goes back.
float RaceHourAt(const RaceWeather& weather, float greatestShare);

// Shares of what falls that are rain and snow at this height (Param 5440 to 5443): rain up to 2300 m, snow from 2700 to 6000 m,
// both between them, nothing above 10000 m.
void FallingByHeight(float y, float* rain, float* snow);

// The amounts to draw (0x005B89E0): what is open comes from the maps at the camera, whose height is `eyeY`. Open fog is at least what
// rain and snow bring by themselves (0.4 of the amount, Param 5444 and 5445).
WeatherAmounts CloseAmounts(const WeatherAmounts& amounts, const WeatherMapSample& map = {}, float eyeY = 0.0f);

} // namespace fuelgx
