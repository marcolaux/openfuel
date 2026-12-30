#include "fuelgx/race_weather.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "fuelgx/ingame_hud_menu.h"

namespace fuelgx
{
namespace
{

constexpr float kOpenEndHours = 0.05f * 24.0f; // a start without an end

// Given only when both ends are (0x00575E2C and on)
void TakePair(float a, float b, float* start, float* end)
{
    if (a >= 0.0f && b >= 0.0f)
        *start = a, *end = b;
}

} // namespace

void DayClock::Step(float dt)
{
    if (dt <= 0.0f)
        return;
    seconds += dt;
    hour = std::fmod(hour + dt * kHoursPerSec, 24.0f);
}

void DayClock::SetByFilm()
{
    hour = kStartHour;
    seconds = kFilmSeconds;
}

WeatherText ParseWeatherText(const char* text)
{
    WeatherText out;
    if (!text)
        return out;
    char upper[128];
    size_t n = 0u;
    for (; text[n] != '\0' && n + 1u < sizeof(upper); ++n)
        upper[n] = (text[n] >= 'a' && text[n] <= 'z') ? static_cast<char>(text[n] - 'a' + 'A') : text[n];
    upper[n] = '\0';

    WeatherAmounts& a = out.amounts;
    if (std::strstr(upper, "SUN"))
        a.cloud = a.rain = a.snow = a.wind = 0.0f;
    out.tornado = std::strstr(upper, "TOR") != nullptr;
    const auto amount = [&](const char* key, float* value) {
        if (const char* at = std::strstr(upper, key))
            *value = static_cast<float>(std::atoi(at + 2)) * 0.01f;
    };
    amount("C#", &a.cloud);
    amount("R#", &a.rain);
    amount("S#", &a.snow);
    amount("W#", &a.wind);
    amount("G#", &a.humidity);
    return out;
}

RaceWeather ResolveRaceWeather(const MissionParamInfo* mission)
{
    RaceWeather out;
    WeatherAmounts &s = out.start, &e = out.end;

    if (mission)
    {
        const WeatherText a = ParseWeatherText(mission->weatherStr1.c_str()), b = ParseWeatherText(mission->weatherStr2.c_str());
        TakePair(a.amounts.cloud, b.amounts.cloud, &s.cloud, &e.cloud);
        TakePair(a.amounts.rain, b.amounts.rain, &s.rain, &e.rain);
        TakePair(a.amounts.snow, b.amounts.snow, &s.snow, &e.snow);
        TakePair(a.amounts.wind, b.amounts.wind, &s.wind, &e.wind);
        TakePair(a.amounts.humidity, b.amounts.humidity, &s.humidity, &e.humidity);
        TakePair(mission->weatherVal1, mission->weatherVal2, &s.fog, &e.fog);
        out.tornado = a.tornado; // that of the second text is not read
        if (mission->startHour >= 0.0f)
        {
            out.startHour = mission->startHour;
            out.endHour = mission->endHour >= 0.0f ? mission->endHour : mission->startHour + kOpenEndHours;
        }
    }
    return out;
}

float RaceWeatherShare(float startX, float startZ, float finishX, float finishZ, float x, float z)
{
    const float wayX = finishX - startX, wayZ = finishZ - startZ, atX = x - startX, atZ = z - startZ;
    const float way = wayX * wayX + wayZ * wayZ;
    return way > 0.0f ? std::min((atX * atX + atZ * atZ) / way, 1.0f) : 0.0f;
}

WeatherAmounts RaceWeatherAt(const RaceWeather& weather, float share)
{
    const WeatherAmounts &s = weather.start, &e = weather.end;
    const auto mix = [share](float a, float b) { return a < 0.0f ? kOpenAmount : (1.0f - share) * a + share * b; };
    WeatherAmounts out;
    out.cloud = mix(s.cloud, e.cloud);
    out.rain = mix(s.rain, e.rain);
    out.snow = s.snow;
    out.wind = mix(s.wind, e.wind);
    out.humidity = mix(s.humidity, e.humidity);
    out.fog = mix(s.fog, e.fog);
    return out;
}

float RaceHourAt(const RaceWeather& weather, float greatestShare)
{
    return std::fmod((1.0f - greatestShare) * weather.startHour + greatestShare * weather.endHour, 24.0f);
}

void FallingByHeight(float y, float* rain, float* snow)
{
    constexpr float kRainFull = 2300.0f, kRainNone = 2700.0f, kSnowFull = 6000.0f, kSnowNone = 10000.0f;
    const float mixed = std::clamp((y - kRainFull) / (kRainNone - kRainFull), 0.0f, 1.0f);
    *rain = 1.0f - mixed;
    *snow = y <= kSnowFull ? mixed : std::clamp((kSnowNone - y) / (kSnowNone - kSnowFull), 0.0f, 1.0f);
}

WeatherAmounts CloseAmounts(const WeatherAmounts& amounts, const WeatherMapSample& map, float eyeY)
{
    float rain = 0.0f, snow = 0.0f;
    FallingByHeight(eyeY, &rain, &snow);
    const auto close = [](float given, float ofMap) { return std::clamp(given >= 0.0f ? given : ofMap, 0.0f, 1.0f); };
    WeatherAmounts out;
    out.cloud = close(amounts.cloud, map.cloud);
    out.rain = close(amounts.rain, map.falling * rain);
    out.snow = close(amounts.snow, map.falling * snow);
    out.wind = close(amounts.wind, map.wind);
    out.humidity = close(amounts.humidity, 0.0f);
    out.fog = close(amounts.fog, std::max(map.fog, 0.4f * std::max(out.snow, out.rain)));
    return out;
}

} // namespace fuelgx
