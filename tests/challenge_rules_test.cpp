// All 190 challenges of the game data, driven to the end: kind, time limit, the time the opponents plan by and who wins, for a
// player who keeps 90, 115 or 160 km/h along the course (hunts: straight at the nearest target). Career races keep their limits
// and plans. Skipped without the game data. `challenge_rules_test table` prints every challenge.
//
// The player is a point that speeds up with 5 m/s^2 and drives the corridor of the opponents, so a time here is that average speed on
// the real road; the opponents are the port's drivers without their vehicles. What 160 km/h does not win is tried again at
// the top speed of the fastest vehicle the challenge admits, along the road and straight from gate to gate: none may be impossible.
//
// In a race with a tornado it lifts the opponents, and the player it holds for more than a second stands for 2 s and starts again 10 m
// back. The career races with a tornado are driven too, against the hardest plan. `challenge_rules_test calm` leaves the tornado out.

#include "fuelgx/ai_traffic.h"
#include "fuelgx/ingame_hud_menu.h"
#include "fuelgx/race_rtc.h"
#include "fuelgx/race_weather.h"
#include "fuelgx/tornado.h"
#include "fuelgx/vehicle_specs.h"
#include "fuelgx/world_terrain.h"
#include "retail_ground.h"
#include "retail_path.h"

#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace fuelgx;

namespace
{

int g_failures = 0;
uint32_t g_checks = 0u;
#define CHECK(cond, ...)              \
    do                                \
    {                                 \
        ++g_checks;                   \
        if (!(cond))                  \
        {                             \
            ++g_failures;             \
            std::printf("FAIL: ");    \
            std::printf(__VA_ARGS__); \
            std::printf("\n");        \
        }                             \
    } while (0)

struct Player
{
    float kmh, accel; // m/s^2
    bool straight;    // From gate to gate instead of along the road
};
constexpr uint32_t kRuns = 5u; // The last two: the fastest vehicle
constexpr Player kPlayers[3] = {{90.0f, 5.0f, false}, {115.0f, 5.0f, false}, {160.0f, 5.0f, false}};
constexpr float kDt = 1.0f / 30.0f;

struct Outcome
{
    bool won = false;
    uint8_t place = 0u;
    float seconds = 0.0f;  // When it ended
    float metres = 0.0f;   // Driven by the player
    uint8_t caught = 0u, lifted = 0u; // How often the tornado took the player; opponents it lifted
};

std::string ReadText(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// Place on the corridor after `arc` metres; circuits go on from the first gate
Vec3f OnCorridor(const AiCorridorPath& path, float arc)
{
    if (path.isClosedLoop && !path.gateArcLengths.empty() && arc > path.totalLengthMeters)
        arc = path.gateArcLengths[0] + std::fmod(arc - path.gateArcLengths[0], path.totalLengthMeters - path.gateArcLengths[0]);
    const size_t last = path.points.size() - 1u;
    size_t i = static_cast<size_t>(std::upper_bound(path.cumulativeLengths.begin(), path.cumulativeLengths.end(), arc) -
                                   path.cumulativeLengths.begin());
    i = std::min(std::max<size_t>(i, 1u), last);
    const Vec3f &a = path.points[i - 1u], &b = path.points[i];
    const float span = path.cumulativeLengths[i] - path.cumulativeLengths[i - 1u];
    const float t = span > 1.0e-4f ? (arc - path.cumulativeLengths[i - 1u]) / span : 0.0f; // Beyond both ends: straight on
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}

// The fastest vehicle a challenge admits; dragsters and the other bonus vehicles only where they are asked for by name
bool Admitted(const VehicleSpecEntry& v, const MissionNeededVehicleInfo* needed)
{
    if (v.retailParams.size() <= 623u || v.retailParams[623] <= 0.0f)
        return false;
    const bool bonus = v.meshId.find("BONUS") != std::string::npos;
    if (needed ? !DoesVehicleMatchMissionRequirement(*needed, v.vehClass.c_str(), v.terrainType.c_str(), v.meshId.c_str()) : bonus)
        return false;
    return !bonus || needed->exactMeshId == v.meshId;
}

Player FastestVehicle(const VehicleSpecDatabase& specs, const MissionNeededVehicleInfo* needed, std::string* outName)
{
    Player best = {0.0f, 0.0f, false};
    for (const VehicleSpecEntry& v : specs.entries)
    {
        if (!Admitted(v, needed))
            continue;
        if (v.retailParams[619] > best.kmh)
        {
            best = {v.retailParams[619], 100.0f / 3.6f / v.retailParams[623], false};
            *outName = v.meshId;
        }
    }
    return best;
}

Outcome Drive(const RaceCourse& course, const WorldTerrain& terrain, const VehicleCatalog& cat, uint32_t listed,
              const OpponentPlan& plan, const Player& how, bool stormy)
{
    Outcome out;
    RaceSession session;
    InitRaceSession(&session, course, 0.0f);
    AiRacePack pack;
    InitAiRacePack(&pack, course, &terrain, cat, nullptr, 3u, nullptr, nullptr, listed);
    SetAiRacePackSchedule(&pack, course, plan.difficulty, plan.seconds);
    if (pack.corridor.points.size() < 2u)
        return out;

    const tornado::Ground land = [](float x, float z, void* user)
    {
        float y = 0.0f;
        SampleMapHeight(*static_cast<const WorldTerrain*>(user), x, z, &y);
        return y;
    };
    void* const landUser = const_cast<WorldTerrain*>(&terrain);
    tornado::State whirl;
    tornado::Start(&whirl, tornado::PathOfRace(course.startPos, course.startYawRad, course.finishGate.center), 0.0f, land, landUser);
    RetailStorm storm;
    RetailSurfaceSource surfaces;
    surfaces.storm = stormy ? &storm : nullptr;
    ComputerVehicleContext context;
    context.surfaces = &surfaces;
    float within = 0.0f, stands = 0.0f;
    bool wasLifted[kMaxAiOpponents] = {};

    const float speed = how.kmh / 3.6f;
    const bool hunt = session.ruleMode == ChallengeRuleMode::SeekAndDestroy;
    VehicleState player;
    player.position = pack.playerStart;
    player.headingRad = course.startYawRad;
    float arc = -std::hypot(pack.playerStart.x - course.startPos.x, pack.playerStart.z - course.startPos.z);
    for (float v = 0.0f; session.phase == RacePhase::Racing && session.elapsedRaceSec < 3600.0f;)
    {
        tornado::Step(&whirl, 0.0f, land, landUser, kDt);
        storm.at[0] = whirl.foot.x;
        storm.at[1] = whirl.foot.y;
        storm.at[2] = whirl.foot.z;
        v = std::min(speed, v + how.accel * kDt);
        const Vec3f before = player.position;
        const bool inside = stormy && std::hypot(before.x - whirl.foot.x, before.z - whirl.foot.z) < storm.radius;
        within = inside && stands <= 0.0f ? within + kDt : 0.0f;
        if (within > 1.0f)
        {
            ++out.caught;
            stands = 2.0f;
            arc -= 10.0f;
        }
        if (stands > 0.0f)
        {
            stands -= kDt;
            v = 0.0f;
        }
        Vec3f to = before;
        if (hunt || how.straight)
        {
            if (session.hasActiveDopplerTarget)
                to = session.nearestDopplerPos;
            else if (!hunt)
                GetActiveRaceWaypoint(session, course, &to);
            const float dx = to.x - before.x, dz = to.z - before.z, far = std::max(0.01f, std::hypot(dx, dz));
            const float step = std::min(far, v * kDt);
            player.position = {before.x + dx / far * step, to.y, before.z + dz / far * step};
        }
        else
            player.position = OnCorridor(pack.corridor, arc += v * kDt);
        const float dx = player.position.x - before.x, dz = player.position.z - before.z;
        out.metres += std::hypot(dx, dz);
        if (std::hypot(dx, dz) > 0.01f)
            player.headingRad = std::atan2(dx, dz);
        player.speedMps = v;
        StepAiRacePack(&pack, course, &terrain, cat, player, session, kDt, nullptr, nullptr, &context);
        for (uint32_t i = 0u; i < kMaxAiOpponents; ++i)
        {
            const bool lifted = pack.opponents[i].active && pack.opponents[i].driver.lifted;
            out.lifted += lifted && !wasLifted[i] ? 1u : 0u;
            wasLifted[i] = lifted;
        }
        StepRaceSession(&session, course, before, player.position, player.headingRad, kDt);
        for (AiOpponentState& ai : pack.opponents) // the vehicles have no bodies here: middles 4 m apart touch
            ai.touched = ai.active && std::hypot(ai.vehState.position.x - player.position.x, ai.vehState.position.z - player.position.z) < 4.0f;
        StepChallengeAiRules(&session, course, &pack, player, &terrain, kDt);
        EvaluateRaceStandings(pack, course, player, session, &pack.standings);
    }
    out.place = static_cast<uint8_t>(pack.standings.playerRank);
    out.seconds = session.elapsedRaceSec;
    out.won = session.phase == RacePhase::Finished && ChallengeWon(session.ruleMode, pack.standings.playerRank);
    return out;
}

// The same with the opponents' own driver at the wheel of a simulated vehicle on the real ground, without the objects of the map. It
// plans for `share` of the opponents' time.
Outcome DriveModel(const RaceCourse& course, const WorldTerrain& terrain, const VehicleCatalog& cat, uint32_t listed,
                   const OpponentPlan& plan, const VehicleSpecEntry& spec, float share, bool stormy)
{
    Outcome out;
    const TerrainSampleFn ground = [](float x, float z, float* y, Vec3f* normal, bool* onRoad, void* user)
    { SampleTerrainHeight(*static_cast<const WorldTerrain*>(user), x, z, y, normal, onRoad); };
    void* const user = const_cast<WorldTerrain*>(&terrain);
    const tornado::Ground land = [](float x, float z, void* at)
    {
        float y = 0.0f;
        SampleMapHeight(*static_cast<const WorldTerrain*>(at), x, z, &y);
        return y;
    };
    RaceSession session;
    InitRaceSession(&session, course, 0.0f);
    AiRacePack pack;
    InitAiRacePack(&pack, course, &terrain, cat, nullptr, 3u, nullptr, nullptr, listed);
    SetAiRacePackSchedule(&pack, course, plan.difficulty, plan.seconds);
    VehicleState player;
    InitVehicleState(&player, &cat.vehicles[0], pack.playerStart, course.startYawRad, ground, user);
    AiOpponentState driver;
    StartPlayerDriver(pack, course, player, plan.seconds * share, &driver);
    tornado::State whirl;
    tornado::Start(&whirl, tornado::PathOfRace(course.startPos, course.startYawRad, course.finishGate.center), 0.0f, land, user);
    RetailStorm storm;
    static RetailSurfaceBlend gravel;
    gravel.weights[0] = 1.0f;
    RetailSurfaceSource surfaces = UniformRetailSurface(&gravel);
    surfaces.storm = stormy ? &storm : nullptr;
    ComputerVehicleContext context;
    context.surfaces = &surfaces;
    context.playerSpec = &spec;
    context.playerDriver = &driver;
    bool wasLifted[kMaxAiOpponents] = {}, carried = false;
    while (session.phase == RacePhase::Racing && session.elapsedRaceSec < 600.0f)
    {
        constexpr float dt = 1.0f / 60.0f;
        tornado::Step(&whirl, 0.0f, land, user, dt);
        storm.at[0] = whirl.foot.x;
        storm.at[1] = whirl.foot.y;
        storm.at[2] = whirl.foot.z;
        if (driver.driver.resetWanted)
        {
            InitVehicleState(&player, &cat.vehicles[0], driver.corridorPoint,
                             std::atan2(driver.path.points[0].dirX, driver.path.points[0].dirZ), ground, user);
            ResumePlayerDriver(&driver, player);
        }
        const Vec3f before = player.position;
        VehicleStepBatch batch;
        context.batch = &batch;
        batch.AddDriven(0, &player, &cat.vehicles[0], &spec, DrivePlayer(driver, &player), ground, user, &surfaces);
        StepAiRacePack(&pack, course, &terrain, cat, player, session, dt, nullptr, nullptr, &context);
        batch.Run(dt);
        out.caught += player.retail.carried && !carried ? 1u : 0u;
        carried = player.retail.carried;
        for (uint32_t i = 0u; i < kMaxAiOpponents; ++i)
        {
            const bool lifted = pack.opponents[i].active && pack.opponents[i].driver.lifted;
            out.lifted += lifted && !wasLifted[i] ? 1u : 0u;
            wasLifted[i] = lifted;
        }
        StepRaceSession(&session, course, before, player.position, player.headingRad, dt);
        StepChallengeAiRules(&session, course, &pack, player, &terrain, dt);
        EvaluateRaceStandings(pack, course, player, session, &pack.standings);
    }
    out.place = static_cast<uint8_t>(pack.standings.playerRank);
    out.seconds = session.elapsedRaceSec;
    out.won = session.phase == RacePhase::Finished && ChallengeWon(session.ruleMode, pack.standings.playerRank);
    return out;
}

} // namespace

int main(int argc, char** argv)
{
    const bool table = argc > 1 && std::strcmp(argv[1], "table") == 0;
    const bool calm = argc > 1 && std::strcmp(argv[1], "calm") == 0;
    CareerCatalog catalog;
    const std::string hubInfos = ReadText(RetailPath("GameTsc/Story/hubinfos.tsc"));
    ParseHubInfosFromTscText(hubInfos.data(), hubInfos.size(), &catalog);
    std::vector<RaceCourse> career, courses;
    ParseEmdCoursesFromTscFile(RetailPath("GameTsc/Story/miss_official.tsc").c_str(), &career);
    ParseEmdCoursesFromTscFile(RetailPath("GameTsc/Story/missChallenge.tsc").c_str(), &courses);
    WorldTerrain terrain;
    const WorldTerrainBuildOptions options;
    if (hubInfos.empty() || career.empty() || courses.empty() ||
        !LoadWorldTerrainFromFile(RetailPath("WORLD/USA1.DPC").c_str(), &terrain, &options) || !terrain.ground)
    {
        std::printf("challenge_rules_test: no game data, skipped\n");
        return 0;
    }

    // Career races: no limit comes in, and every difficulty has its own time
    const std::vector<RaceCourse> careerBefore = career;
    ApplyMissionTimes(catalog, &career);
    for (size_t i = 0u; i < career.size(); ++i)
    {
        CHECK(career[i].timeLimitSec == careerBefore[i].timeLimitSec, "%s has another limit", career[i].name.c_str());
        PlayableEvent ev;
        ev.nameCrc = career[i].nameCrc;
        ev.mode = PlayableEventMode::EmdCareerRace;
        ev.sourceCourseIndex = static_cast<int32_t>(i);
        const MissionTimeInfo* times = catalog.FindMissionTimeByCrc(ev.nameCrc);
        for (uint8_t d = 0u; times && d < 3u; ++d)
        {
            const OpponentPlan plan = OpponentPlanOf(catalog, ev, static_cast<CareerDifficulty>(d));
            CHECK(plan.difficulty == d && plan.seconds == (d == 2u ? times->goldSec : d == 1u ? times->silverSec : times->bronzeSec),
                  "%s: plan of difficulty %u", career[i].name.c_str(), d);
        }
    }

    std::vector<RaceCourse> before = courses;
    ApplyMissionTimes(catalog, &courses);
    CHECK(courses.size() == 190u, "%zu challenges", courses.size());
    std::vector<OpponentPlan> plans;
    std::vector<uint32_t> listed;
    VehicleSpecDatabase specs;
    ParseVehiclesParamFromTscText(ReadText(RetailPath("Param/VehiclesParam.tsc")), &specs);
    ParseVehiclesDefFromTscText(ReadText(RetailPath("GameTsc/Story/VehiclesDef.tsc")), &specs);
    std::vector<Player> fastest;
    std::vector<std::string> fastestName(courses.size());
    uint32_t newLimits = 0u;
    for (size_t i = 0u; i < courses.size(); ++i)
    {
        PlayableEvent ev;
        ev.nameCrc = courses[i].nameCrc;
        ev.mode = PlayableEventMode::EmdChallengeRace;
        ev.isChallenge = true;
        ev.sourceCourseIndex = static_cast<int32_t>(i);
        plans.push_back(OpponentPlanOf(catalog, ev, CareerDifficulty::Rookie));
        const MissionParamInfo* mission = catalog.FindMissionParamByCrc(ev.nameCrc);
        listed.push_back(mission ? static_cast<uint32_t>(mission->aiVehicleIds.size()) : 0u);
        fastest.push_back(FastestVehicle(specs, catalog.FindMissionNeededVehicleByCrc(ev.nameCrc), &fastestName[i]));
        CHECK(fastest[i].kmh > 100.0f, "%s admits no vehicle", courses[i].name.c_str());
        newLimits += courses[i].timeLimitSec != before[i].timeLimitSec ? 1u : 0u;
        CHECK(ClassifyCourseRuleMode(courses[i]) == ClassifyCourseRuleMode(before[i]), "%s is of another kind", courses[i].name.c_str());
    }
    CHECK(newLimits == 47u, "%u new limits", newLimits);

    const size_t challenges = courses.size();
    for (size_t i = 0u; i < career.size(); ++i)
    {
        const MissionParamInfo* mission = catalog.FindMissionParamByCrc(career[i].nameCrc);
        if (!ResolveRaceWeather(mission).tornado)
            continue;
        PlayableEvent ev;
        ev.nameCrc = career[i].nameCrc;
        ev.mode = PlayableEventMode::EmdCareerRace;
        ev.sourceCourseIndex = static_cast<int32_t>(i);
        plans.push_back(OpponentPlanOf(catalog, ev, static_cast<CareerDifficulty>(2)));
        listed.push_back(mission ? static_cast<uint32_t>(mission->aiVehicleIds.size()) : 0u);
        fastestName.emplace_back();
        fastest.push_back(FastestVehicle(specs, nullptr, &fastestName.back()));
        before.push_back(career[i]);
        courses.push_back(career[i]);
    }
    CHECK(courses.size() == challenges + 2u, "%zu career races with a tornado", courses.size() - challenges);
    std::vector<uint8_t> stormy(courses.size());
    for (size_t i = 0u; i < courses.size(); ++i)
    {
        stormy[i] = ResolveRaceWeather(catalog.FindMissionParamByCrc(courses[i].nameCrc)).tornado;
        CHECK((stormy[i] != 0u) == (i >= challenges), "%s has a tornado: %d", courses[i].name.c_str(), stormy[i]);
    }

    // The helicopter follows the ground. Its slow climb after the start lets it touch a slope on two courses, as the original's would.
    for (const RaceCourse& course : courses)
    {
        if (ClassifyCourseRuleMode(course) != ChallengeRuleMode::HelicoChase)
            continue;
        RaceSession session;
        InitRaceSession(&session, course, 1.0f);
        const Vec3f player = course.startPos;
        float lowest = 1.0e9f, highest = 0.0f, ground = 0.0f, first = 0.0f, swayMost = 0.0f, noseMost = 0.0f;
        while (session.phase == RacePhase::Countdown || session.phase == RacePhase::Racing)
        {
            const bool waits = session.phase == RacePhase::Countdown;
            StepHelicopterHeight(&session, course, terrain, kDt);
            SampleMarkerHeight(terrain, session.helicoPos.x, session.helicoPos.z, &ground);
            const float over = session.helicoPos.y - ground;
            if (waits)
                first = over;
            lowest = std::min(lowest, over);
            highest = std::max(highest, over);
            const Vec3f& sway = session.helicoSway;
            const float beside = std::sqrt(sway.x * sway.x + sway.y * sway.y + sway.z * sway.z);
            swayMost = std::max(swayMost, beside);
            noseMost = std::max(noseMost, std::fabs(session.helicoNoseRad));
            CHECK(!waits || beside + std::fabs(session.helicoNoseRad) == 0.0f, "%s: it sways before the start", course.name.c_str());
            StepRaceSession(&session, course, player, player, 0.0f, kDt);
        }
        // One metre to each of two sides, and 0.2 rad of rocking with up to 0.2 rad for climbing
        CHECK(swayMost > 1.3f && swayMost < 2.01f && noseMost > 0.19f && noseMost < 0.41f, "%s: sways by %.2f m, %.2f rad",
              course.name.c_str(), swayMost, noseMost);
        CHECK(std::fabs(first - 3.0f) < 0.01f && lowest > -2.0f, "%s: helicopter %.1f m over the ground at the start, lowest %.1f m",
              course.name.c_str(), first, lowest);
        if (table)
            std::printf("%-34s helicopter %.1f to %.1f m over the ground\n", course.name.c_str(), lowest, highest);
    }

    // Processes, not threads: the drivers share buffers
    const size_t bytes = courses.size() * kRuns * sizeof(Outcome);
    Outcome* outcomes = static_cast<Outcome*>(mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0));
    CHECK(outcomes != MAP_FAILED, "mmap");
    if (outcomes == MAP_FAILED)
        return 1;
    VehicleCatalog cat; // One vehicle: only its size matters here
    cat.vehicles.resize(1u);
    cat.vehicles[0].dimensions = {1.85f, 1.45f, 4.30f};
    cat.vehicles[0].wheelbase = 2.5f;
    cat.vehicles[0].trackWidth = 1.55f;
    cat.vehicles[0].wheelRadius = 0.38f;
    constexpr size_t kWorkers = 6u;
    pid_t workers[kWorkers];
    std::fflush(stdout);
    for (size_t w = 0u; w < kWorkers; ++w)
    {
        workers[w] = fork();
        if (workers[w] != 0)
            continue;
        for (size_t i = w; i < courses.size(); i += kWorkers)
        {
            Outcome* o = outcomes + i * kRuns;
            for (uint32_t s = 0u; s < kRuns; ++s)
            {
                // Won at 160 km/h says nothing where every vehicle is slower
                if (s >= 3u && o[s - 1u].won && (s == 4u || fastest[i].kmh >= kPlayers[2].kmh))
                    break;
                Player player = s < 3u ? kPlayers[s] : fastest[i];
                player.straight = s == 4u;
                o[s] = Drive(courses[i], terrain, cat, listed[i], plans[i], player, !calm && stormy[i] != 0u);
            }
        }
        _exit(0);
    }
    for (pid_t worker : workers)
    {
        int status = 1;
        CHECK(worker > 0 && waitpid(worker, &status, 0) == worker && status == 0, "worker ended with %d", status);
    }

    constexpr uint32_t kKinds = 8u;
    uint32_t count[kKinds] = {}, won[kKinds][3] = {};
    for (size_t i = 0u; i < courses.size(); ++i)
    {
        const RaceCourse& course = courses[i];
        const uint32_t kind = static_cast<uint32_t>(ClassifyCourseRuleMode(course));
        const Outcome* o = outcomes + i * kRuns;
        ++count[kind];
        for (int s = 0; s < 3; ++s)
            won[kind][s] += o[s].won ? 1u : 0u;
        uint32_t s = fastest[i].kmh >= kPlayers[2].kmh ? 2u : 3u;
        while (s < kRuns && !o[s].won)
            ++s;
        CHECK(s < kRuns, "%s cannot be won, not even with %s at %.0f km/h", course.name.c_str(), fastestName[i].c_str(), fastest[i].kmh);
        if (s > 2u && s < kRuns)
            std::printf("%s: %s at 160 km/h, won with %s at %.0f km/h%s (%.0f s)\n", course.name.c_str(), o[2].won ? "won" : "lost",
                        fastestName[i].c_str(), fastest[i].kmh, s == 4u ? ", straight from gate to gate" : "", o[s].seconds);
        if (table)
            std::printf("%-34s kind %u limit %4.0f was %4.0f plan %4.0f s %5.0f m | %c%u %4.0f s | %c%u %4.0f s | %c%u %4.0f s\n",
                        course.name.c_str(), kind, course.timeLimitSec, before[i].timeLimitSec, plans[i].seconds, o[2].metres,
                        o[0].won ? 'W' : '-', o[0].place, o[0].seconds, o[1].won ? 'W' : '-', o[1].place, o[1].seconds,
                        o[2].won ? 'W' : '-', o[2].place, o[2].seconds);
    }
    // The same races with the opponents' driver in every vehicle that is admitted, at every difficulty, with the
    // tornado and without it. Takes minutes: only with `challenge_rules_test drivers`.
    if (argc > 1 && std::strcmp(argv[1], "drivers") == 0)
    {
        struct Entry
        {
            size_t race;
            const VehicleSpecEntry* spec;
            uint8_t difficulty;
        };
        std::vector<Entry> list;
        for (size_t i = 0u; i < courses.size(); ++i)
        {
            if (stormy[i] == 0u)
                continue;
            const MissionNeededVehicleInfo* needed = i < challenges ? catalog.FindMissionNeededVehicleByCrc(courses[i].nameCrc) : nullptr;
            std::vector<const VehicleSpecEntry*> may;
            for (const VehicleSpecEntry& v : specs.entries)
                if (Admitted(v, needed))
                    may.push_back(&v);
            for (const VehicleSpecEntry* v : may)
                for (uint8_t d = 0u; d < (i < challenges ? 1u : 3u); ++d)
                    list.push_back({i, v, d});
        }
        Outcome* const driven = static_cast<Outcome*>(
            mmap(nullptr, list.size() * 2u * sizeof(Outcome), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0));
        CHECK(driven != MAP_FAILED, "mmap");
        std::fflush(stdout);
        constexpr size_t kWorkers = 8u;
        std::vector<pid_t> racing;
        for (size_t w = 0u; w < kWorkers; ++w)
        {
            racing.push_back(fork());
            if (racing.back() != 0)
                continue;
            for (size_t k = w; k < list.size() * 2u; k += kWorkers)
            {
                const Entry& what = list[k / 2u];
                OpponentPlan plan = plans[what.race];
                if (what.race >= challenges)
                {
                    PlayableEvent ev;
                    ev.nameCrc = courses[what.race].nameCrc;
                    ev.mode = PlayableEventMode::EmdCareerRace;
                    plan = OpponentPlanOf(catalog, ev, static_cast<CareerDifficulty>(what.difficulty));
                }
                driven[k] = DriveModel(courses[what.race], terrain, cat, listed[what.race], plan, *what.spec, 0.9f, k % 2u == 0u);
            }
            _exit(0);
        }
        for (pid_t child : racing)
        {
            int status = 0;
            waitpid(child, &status, 0);
            CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0, "a worker died");
        }
        for (size_t k = 0u; k < list.size(); ++k)
        {
            const Outcome &with = driven[k * 2u], &without = driven[k * 2u + 1u];
            std::printf("drive|%s|%u|%s|%c|%u|%.1f|%u|%u|%c|%u|%.1f\n", courses[list[k].race].name.c_str(), list[k].difficulty,
                        list[k].spec->meshId.c_str(), with.won ? 'W' : '-', with.place, with.seconds, with.caught, with.lifted,
                        without.won ? 'W' : '-', without.place, without.seconds);
        }
    }

    uint32_t storms = 0u, stormWon[3] = {}, caught = 0u, lifted = 0u;
    for (size_t i = 0u; i < courses.size(); ++i)
        if (stormy[i] != 0u)
        {
            const Outcome* o = outcomes + i * kRuns;
            ++storms;
            for (int s = 0; s < 3; ++s)
                stormWon[s] += o[s].won ? 1u : 0u;
            caught += o[2].caught != 0u ? 1u : 0u;
            lifted += o[2].lifted;
            if (i >= challenges || table)
                std::printf("%-34s tornado: place %u, %u, %u at 90, 115, 160 km/h; at 160 took the player %u times, lifted %u opponents\n",
                            courses[i].name.c_str(), o[0].place, o[1].place, o[2].place, o[2].caught, o[2].lifted);
        }
    std::printf("%u races with a tornado%s: won %u, %u, %u at 90, 115, 160 km/h; at 160 it took the player in %u and lifted %u opponents\n",
                storms, calm ? " (left out)" : "", stormWon[0], stormWon[1], stormWon[2], caught, lifted);
    for (uint32_t k = 0u; k < kKinds; ++k)
        std::printf("%-20s %3u: won %3u at 90, %3u at 115, %3u at 160 km/h\n",
                    ChallengeRuleModeLabel(static_cast<ChallengeRuleMode>(k)), count[k], won[k][0], won[k][1], won[k][2]);
    std::printf("challenge_rules_test: %u checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
