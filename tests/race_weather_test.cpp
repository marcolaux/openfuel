// Weather and hour of the races: the rules of 0x005759C0 and 0x00631BD0 on lines of our own, and on all 262 races of the game
// where its data lies (skipped elsewhere). `--table` prints what each race gets.

#include "fuelgx/race_weather.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>

#include "fuelgx/ingame_hud_menu.h"
#include "fuelgx/weather_daylight.h"
#include "retail_path.h"

namespace
{

using namespace fuelgx;

int g_checks = 0, g_failures = 0;

void Check(bool cond, const char* msg, int line)
{
    ++g_checks;
    if (!cond)
    {
        std::fprintf(stderr, "FAIL [line %d]: %s\n", line, msg);
        ++g_failures;
    }
}
#define CHECK(expr) Check((expr), #expr, __LINE__)

bool Near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

MissionParamInfo Line(const char* text1, float fog1, const char* text2, float fog2, float start = -1.0f, float end = -1.0f)
{
    MissionParamInfo m;
    m.weatherStr1 = text1, m.weatherVal1 = fog1;
    m.weatherStr2 = text2, m.weatherVal2 = fog2;
    m.startHour = start, m.endHour = end;
    return m;
}

void TestTexts()
{
    WeatherText t = ParseWeatherText("C#30_R#0_W#40");
    CHECK(Near(t.amounts.cloud, 0.3f) && t.amounts.rain == 0.0f && Near(t.amounts.wind, 0.4f));
    CHECK(t.amounts.snow < 0.0f && t.amounts.humidity < 0.0f && !t.tornado);
    t = ParseWeatherText("sun");
    CHECK(t.amounts.cloud == 0.0f && t.amounts.rain == 0.0f && t.amounts.snow == 0.0f && t.amounts.wind == 0.0f);
    t = ParseWeatherText("C#0_TOR_W#100_S#005_G#50");
    CHECK(t.tornado && t.amounts.wind == 1.0f && Near(t.amounts.snow, 0.05f) && Near(t.amounts.humidity, 0.5f));
    CHECK(ParseWeatherText("NONE").amounts.cloud < 0.0f && ParseWeatherText(nullptr).amounts.cloud < 0.0f);
}

void TestRules()
{
    // Nothing said: all open
    RaceWeather w = ResolveRaceWeather(nullptr);
    CHECK(w.start.cloud < 0.0f && w.start.fog < 0.0f && w.startHour < 0.0f && !w.tornado);

    // An amount only with both ends
    MissionParamInfo m = Line("C#60_R#85", 0.3f, "C#60_R#10", 0.3f, 11.0f, 12.0f);
    w = ResolveRaceWeather(&m);
    CHECK(Near(w.start.rain, 0.85f) && Near(w.end.rain, 0.1f) && w.startHour == 11.0f && w.endHour == 12.0f);
    m = Line("C#60", 0.1f, "C#80_R#55", 0.3f);
    w = ResolveRaceWeather(&m);
    CHECK(w.start.rain < 0.0f && w.end.rain < 0.0f && Near(w.end.cloud, 0.8f));

    // A tornado in the second text is not read; no end hour is 1.2 hours later; one fog alone is none
    m = Line("SUN", 0.2f, "TOR", -1.0f, 10.0f);
    w = ResolveRaceWeather(&m);
    CHECK(!w.tornado && Near(w.endHour, 11.2f) && w.start.fog < 0.0f);

    WeatherAmounts a;
    a.snow = 0.5f;
    const WeatherAmounts c = CloseAmounts(a);
    CHECK(c.cloud == 0.0f && c.rain == 0.0f && Near(c.fog, 0.2f) && c.humidity == 0.0f);

    float rain = 0.0f, snow = 0.0f;
    for (const auto& [y, r, s] : {std::array<float, 3>{0.0f, 1.0f, 0.0f}, {2300.0f, 1.0f, 0.0f}, {2500.0f, 0.5f, 0.5f},
                                  {2700.0f, 0.0f, 1.0f}, {6000.0f, 0.0f, 1.0f}, {8000.0f, 0.0f, 0.5f}, {10001.0f, 0.0f, 0.0f}})
    {
        FallingByHeight(y, &rain, &snow);
        CHECK(Near(rain, r) && Near(snow, s));
    }
}

void TestClock()
{
    DayClock c;
    for (int i = 0; i < 300 * 30; ++i) // five minutes at 30 a second
        c.Step(1.0f / 30.0f);
    CHECK(std::fabs(c.hour - 16.0f) < 0.01f);
    for (int i = 0; i < 600 * 30; ++i)
        c.Step(1.0f / 30.0f);
    CHECK(std::fabs(c.hour - 8.0f) < 0.03f);
    c.Step(-1.0f);
    CHECK(c.hour > 7.9f);
    CHECK(std::fabs(c.seconds - 900.0) < 0.05);
    c.SetByFilm();
    CHECK(c.hour == 8.0f && c.seconds == 43200.0);
    CHECK(std::fmod(c.seconds * static_cast<double>(DayClock::kHoursPerSec), 24.0) < 0.01 ||
          std::fmod(c.seconds * static_cast<double>(DayClock::kHoursPerSec), 24.0) > 23.99);
}

void TestOnTheWay()
{
    // Square of the straight way: half way is a quarter, beyond the finish is 1
    CHECK(Near(RaceWeatherShare(100.0f, 0.0f, 100.0f, 1000.0f, 100.0f, 500.0f), 0.25f));
    CHECK(RaceWeatherShare(0.0f, 0.0f, 1000.0f, 0.0f, -2000.0f, 0.0f) == 1.0f);
    CHECK(RaceWeatherShare(5.0f, 5.0f, 5.0f, 5.0f, 900.0f, 5.0f) == 0.0f); // a circuit

    MissionParamInfo m = Line("C#20_S#100_R#80", 0.4f, "C#60_S#30_R#0", 0.0f, 23.0f, 25.0f);
    const RaceWeather w = ResolveRaceWeather(&m);
    const WeatherAmounts a = RaceWeatherAt(w, 0.25f);
    CHECK(Near(a.cloud, 0.3f) && Near(a.rain, 0.6f) && a.snow == 1.0f && Near(a.fog, 0.3f) && a.wind < 0.0f);
    CHECK(Near(RaceHourAt(w, 0.25f), 23.5f) && Near(RaceHourAt(w, 1.0f), 1.0f));
    CHECK(Near(RaceWeatherAt(w, 0.0f).cloud, 0.2f) && Near(RaceWeatherAt(w, 1.0f).cloud, 0.6f));
}

bool ReadText(const std::string& path, std::string* out)
{
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
        return false;
    char buffer[65536];
    for (size_t n; (n = std::fread(buffer, 1, sizeof(buffer), f)) > 0u;)
        out->append(buffer, n);
    std::fclose(f);
    return true;
}

bool IsCareer(const std::string& name) { return name.size() > 2u && name[0] == 'C' && name[1] == 'R' && name[2] >= '0' && name[2] <= '9'; }

void TestAllRaces(bool table)
{
    std::string hub;
    if (!ReadText(RetailPath("GameTsc/Story/hubinfos.tsc"), &hub))
    {
        std::printf("INFO: no game data, the table of all races is skipped\n");
        return;
    }
    CareerCatalog catalog;
    ParseHubInfosFromTscText(hub.data(), hub.size(), &catalog);

    uint32_t career = 0u, challenges = 0u, careerTornado = 0u, challengeTornado = 0u, rain = 0u, snow = 0u, moving = 0u;
    std::unordered_map<std::string, RaceWeather> byName;
    for (const MissionParamInfo& m : catalog.missionParams)
    {
        const RaceWeather w = ResolveRaceWeather(&m);
        const bool isCareer = IsCareer(m.raceName);
        ++(isCareer ? career : challenges);
        if (w.tornado)
            ++(isCareer ? careerTornado : challengeTornado);
        const WeatherAmounts a = CloseAmounts(w.start), b = CloseAmounts(w.end);
        for (const WeatherAmounts* x : {&a, &b})
            for (float v : {x->cloud, x->rain, x->snow, x->wind, x->fog, x->humidity})
                CHECK(v >= 0.0f && v <= 1.0f);
        CHECK(w.startHour >= 0.0f && w.startHour < 24.0f && w.endHour >= 0.0f && w.endHour < 24.0f);
        CHECK((w.start.cloud < 0.0f) == (w.end.cloud < 0.0f) && (w.start.rain < 0.0f) == (w.end.rain < 0.0f));
        rain += isCareer && (a.rain > 0.0f || b.rain > 0.0f) ? 1u : 0u;
        snow += isCareer && a.snow > 0.0f ? 1u : 0u;
        moving += isCareer && w.startHour != w.endHour ? 1u : 0u;
        byName[m.raceName.substr(0, m.raceName.find('-'))] = w;
        if (table)
            std::printf("%s|%.2f|%.2f|%.2f|%.2f|%.2f|%.2f|%.2f|%.2f|%.2f|%.2f|%.2f|%.2f|%d\n", m.raceName.c_str(), w.startHour, w.endHour,
                        w.start.cloud, w.end.cloud, w.start.rain, w.end.rain, w.start.snow, w.end.snow, w.start.wind, w.end.wind,
                        w.start.fog, w.end.fog, w.tornado ? 1 : 0);
    }
    std::printf("INFO: %u career races (%u rain, %u snow, %u tornado, %u with a moving hour), %u challenges (%u tornado)\n",
                career, rain, snow, careerTornado, moving, challenges, challengeTornado);
    CHECK(career == 72u && challenges == 190u);
    CHECK(careerTornado == 2u && byName["CR21"].tornado && byName["CR36"].tornado);
    CHECK(byName["CR1"].start.cloud == 0.0f && std::fabs(byName["CR1"].startHour - 7.773f) < 0.01f);
    CHECK(Near(byName["CR2"].start.cloud, 0.3f) && byName["CR2"].start.rain == 0.0f);
    CHECK(Near(byName["CR48"].start.rain, 0.85f) && Near(byName["CR48"].end.rain, 0.1f));
    CHECK(byName["CR72"].start.snow == 1.0f && Near(byName["CR72"].end.fog, 0.95f));
    // Rain only at one end: that of the maps, in the original too (ordered rain 0 in the memory of the running game). Its script has the
    // bits for rain all the way, which count for nothing.
    CHECK(byName["CR47"].start.rain < 0.0f && Near(byName["CR47"].start.fog, 0.1f));
    CHECK(byName["CR10"].start.cloud < 0.0f && byName["CR10"].start.wind < 0.0f); // "NONE"
}

} // namespace

int main(int argc, char** argv)
{
    TestTexts();
    TestRules();
    TestOnTheWay();
    TestClock();
    TestAllRaces(argc > 1 && std::strcmp(argv[1], "--table") == 0);
    std::printf("race_weather_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
