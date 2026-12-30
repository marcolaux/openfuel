// tests/ingame_hud_menu_test.cpp
//
// Host unit tests for Stage E5c: CareerCatalog (hubinfos.tsc & poi.tsc parsers), PlayableEventList
// builder, binary PlayerProfileSave persistence & corruption rejection, RaceMedal time limits, Main/Pause menu input handling, and player-up clipped MapHUD radar projection.

#include "test_tmp.h"
#include "fuelgx/ingame_hud_menu.h"
#include "fuelgx/menu_editor.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "fuelgx/world_scene.h"
#include "retail_path.h"

using namespace fuelgx;

namespace
{

int g_passed = 0;
int g_failed = 0;

void Check(bool cond, const char* msg)
{
    if (cond)
    {
        ++g_passed;
    }
    else
    {
        ++g_failed;
        std::printf("FAIL: %s\n", msg);
    }
}

bool Near(float a, float b, float eps = 1e-3f)
{
    return std::fabs(a - b) <= eps;
}

bool ReadDiskFile(const char* path, std::string* out)
{
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open())
        return false;
    std::ostringstream ss;
    ss << ifs.rdbuf();
    *out = ss.str();
    return true;
}

void TestSyntheticCareerAndPoi()
{
    const char* hubTsc =
        "// Synthetic test script\n"
        "SetHubTargetInfos \"AlphaHub\" 0 1001 1 0 \"NONE\"\n"
        "SetHubTargetInfos \"BetaHub\" 1 1002 2 10 \"NONE\"\n"
        "AddHubCareerRaces \"AlphaHub\" \"RACE-01\" 5000 NONE\n"
        "AddHubCHallengeRaces \"BetaHub\" \"CHAL-01\" 2500 6001\n"
        "AddMissionTime \"RACE-01\" 60 75 95 NONE\n"
        "AddMissionTime \"CHAL-01\" NONE 0 0 120\n"
        "AddMissionFuel \"RACE-01\" 300 200 100\n";

    CareerCatalog cat;
    const uint32_t parsed = ParseHubInfosFromTscText(hubTsc, std::strlen(hubTsc), &cat);
    Check(parsed == 7u, "synthetic hubinfos parsed count == 7");
    Check(cat.hubs.size() == 2u, "synthetic hubs == 2");
    Check(cat.careerRaces.size() == 1u, "synthetic careerRaces == 1");
    Check(cat.challengeRaces.size() == 1u, "synthetic challengeRaces == 1");
    Check(cat.missionTimes.size() == 2u, "synthetic missionTimes == 2");
    Check(cat.missionFuels.size() == 1u, "synthetic missionFuels == 1");

    const uint32_t raceCrc = ConstZounaNameId("race-01"); // case-insensitive check
    const CareerRaceInfo* ri = cat.FindRaceByCrc(raceCrc);
    Check(ri != nullptr && ri->titleTtId == 5000u && ri->fuelReward == 300u && ri->hubName == "AlphaHub",
          "career race lookup (titleTtId=5000, fuelReward=300 from AddMissionFuel)");
    const MissionTimeInfo* mt = cat.FindMissionTimeByCrc(raceCrc);
    Check(mt != nullptr && Near(mt->goldSec, 60.0f) && Near(mt->silverSec, 75.0f) && Near(mt->bronzeSec, 95.0f),
          "mission time lookup");
    const MissionFuelInfo* mf = cat.FindMissionFuelByCrc(raceCrc);
    Check(mf != nullptr && mf->goldFuel == 300u && mf->bronzeFuel == 100u, "mission fuel lookup");

    std::vector<RaceCourse> timed(2);
    timed[0].nameCrc = raceCrc;
    timed[1].nameCrc = ConstZounaNameId("CHAL-01");
    timed[0].timeLimitSec = timed[1].timeLimitSec = 90.0f;
    ApplyMissionTimes(cat, &timed);
    Check(Near(timed[0].missionTimeSec, 60.0f) && Near(timed[0].timeLimitSec, 90.0f), "NONE keeps the limit of the course");
    Check(Near(timed[1].timeLimitSec, 120.0f), "fourth number of AddMissionTime replaces the limit");

    PlayableEvent career, challenge;
    career.mode = challenge.mode = PlayableEventMode::EmdCareerRace;
    career.sourceCourseIndex = challenge.sourceCourseIndex = 0;
    career.nameCrc = challenge.nameCrc = raceCrc;
    challenge.isChallenge = true;
    const float careerPlan[3] = {95.0f, 75.0f, 60.0f};
    for (uint8_t d = 0u; d < 3u; ++d)
    {
        const OpponentPlan c = OpponentPlanOf(cat, career, static_cast<CareerDifficulty>(d));
        const OpponentPlan h = OpponentPlanOf(cat, challenge, static_cast<CareerDifficulty>(d));
        Check(c.difficulty == d && Near(c.seconds, careerPlan[d]), "career: the opponents plan by the time of the difficulty");
        Check(h.difficulty == 2u && Near(h.seconds, 60.0f), "challenge: always by the first time");
    }

    const char* poiTsc =
        "AddTypePointOfInterest \"Teleport\" 127 1000 -2000 \"AlphaHub_TP_1\" \"AlphaHub\"\n"
        "AddTypePointOfInterest \"VP\" 3900 3500 -4200 \"BetaHub_VP_1\" \"BetaHub\"\n";
    const uint32_t poiCount = ParsePoiFromTscText(poiTsc, std::strlen(poiTsc), &cat);
    Check(poiCount == 2u && cat.pois.size() == 2u, "synthetic poi count == 2");
    Check(cat.pois[0].type == "Teleport" && Near(cat.pois[0].pos.x, 1000.0f) && Near(cat.pois[0].pos.z, -2000.0f),
          "synthetic poi[0] coords");
    Check(cat.pois[1].hubName == "BetaHub" && cat.pois[1].id == 3900u, "synthetic poi[1] hub/id");
}

void TestRetailCareerAndPoiIfPresent()
{
    const std::string hubPathText = RetailPath("GameTsc/Story/hubinfos.tsc");
    const char* hubPath = hubPathText.c_str();
    const std::string poiPathText = RetailPath("GameTsc/Story/poi.tsc");
    const char* poiPath = poiPathText.c_str();
    std::string hubText, poiText;
    if (!ReadDiskFile(hubPath, &hubText) || !ReadDiskFile(poiPath, &poiText))
    {
        std::printf("INFO: retail hubinfos.tsc/poi.tsc not present, skipping retail check\n");
        return;
    }

    CareerCatalog cat;
    ParseHubInfosFromTscText(hubText.data(), hubText.size(), &cat);
    ParsePoiFromTscText(poiText.data(), poiText.size(), &cat);

    std::printf("INFO: retail parsed hubs=%zu career=%zu challenge=%zu times=%zu fuels=%zu pois=%zu\n",
                cat.hubs.size(), cat.careerRaces.size(), cat.challengeRaces.size(),
                cat.missionTimes.size(), cat.missionFuels.size(), cat.pois.size());

    Check(cat.hubs.size() == 19u, "retail hubs == 19");
    Check(cat.careerRaces.size() == 72u, "retail careerRaces == 72");
    Check(cat.challengeRaces.size() == 190u, "retail challengeRaces == 190");
    Check(cat.missionTimes.size() == 262u, "retail missionTimes == 262");
    Check(cat.missionFuels.size() == 262u, "retail missionFuels == 262");
    Check(cat.pois.size() == 285u, "retail pois == 285");

    const HubInfo* yellHub = cat.FindHubByCrc(ConstZounaNameId("YellowStone"));
    Check(yellHub != nullptr && yellHub->tier == 1u && IsHubUnlocked(*yellHub, 0u),
          "retail YellowStone hub found & unlocked at 0 stars");
    const HubInfo* rainierHub = cat.FindHubByCrc(ConstZounaNameId("Mount Rainier"));
    Check(rainierHub != nullptr && !IsHubUnlocked(*rainierHub, 169u) && IsHubUnlocked(*rainierHub, 170u),
          "retail Mount Rainier gate at 170 stars");

    const uint32_t cr1Crc = ConstZounaNameId("CR1-Yell-CP");
    const CareerRaceInfo* cr1 = cat.FindRaceByCrc(cr1Crc);
    const MissionTimeInfo* cr1Time = cat.FindMissionTimeByCrc(cr1Crc);
    const MissionParamInfo* cr1Param = cat.FindMissionParamByCrc(cr1Crc);
    const MissionNeededVehicleInfo* cr1Need = cat.FindMissionNeededVehicleByCrc(cr1Crc);
    Check(cr1 != nullptr && cr1->hubName == "YellowStone" && cr1->titleTtId == 15100u && cr1->fuelReward == 440u,
          "retail CR1-Yell-CP hub, titleTtId=15100 & fuelReward=440");
    Check(cr1Param != nullptr && cr1Param->aiVehicleIds.size() == 7u && cr1Param->weatherStr1 == "SUN",
          "retail CR1-Yell-CP AddMissionParam parsed AI vehicles & weather");
    Check(cr1Need != nullptr && DoesVehicleMatchMissionRequirement(*cr1Need, "BIKE", "OFF") &&
              !DoesVehicleMatchMissionRequirement(*cr1Need, "TRUCK", "ROAD"),
          "retail CR1-Yell-CP AddMissionNeededVehicle filter");
    const MissionNeededVehicleInfo* cr55Need = cat.FindMissionNeededVehicleByCrc(ConstZounaNameId("CR55-Fiel-AB"));
    Check(cr55Need != nullptr && cr55Need->terrainFilter == "OFF_ALL" && DoesVehicleMatchMissionRequirement(*cr55Need, "MUSCLE", "OFF") &&
              DoesVehicleMatchMissionRequirement(*cr55Need, "MUSCLE", "ALL") && !DoesVehicleMatchMissionRequirement(*cr55Need, "MUSCLE", "ROAD"),
          "OFF_ALL admits the kinds OFF and ALL, not ROAD");
    MissionNeededVehicleInfo onlyAll;
    onlyAll.terrainFilter = "ALL";
    Check(DoesVehicleMatchMissionRequirement(onlyAll, "BUGGY", "ALL") && !DoesVehicleMatchMissionRequirement(onlyAll, "BUGGY", "OFF") &&
              DoesVehicleMatchMissionRequirement(MissionNeededVehicleInfo(), "BUGGY", "OFF"),
          "ALL is a kind of vehicle, NONE admits every one");
    Check(cr1Time != nullptr && Near(cr1Time->goldSec, 92.0f) && Near(cr1Time->silverSec, 110.0f) &&
              Near(cr1Time->bronzeSec, 162.0f),
          "retail CR1-Yell-CP 92/110/162 s times");
    Check(cat.missionParams.size() == 262u, "retail missionParams == 262");
    Check(cat.missionNeededVehicles.size() == 262u, "retail missionNeededVehicles == 262");
    Check(cat.vehicleLiveries.size() == 227u, "retail vehicleLiveries == 227");
    Check(cat.pilotLiveries.size() == 78u, "retail pilotLiveries == 78");
    Check(cat.CountRadarTrucks() == 57u, "retail Doppler Radar Trucks == 57");
    Check(cat.CountMavericks() == 15u, "retail Mavericks == 15");

    std::string trophyText;
    if (ReadDiskFile(RetailPath("GameTsc/Story/Trophy.tsc").c_str(), &trophyText))
    {
        ParseTrophiesFromTscText(trophyText.data(), trophyText.size(), &cat);
        Check(cat.trophies.size() == 45u && cat.CountOfflineTrophies() == 42u,
              "retail Trophy.tsc == 45 total / 42 offline trophies");
    }
}

void TestBuildPlayableEventList()
{
    CareerCatalog cat;
    const char* hubTsc =
        "AddHubCareerRaces \"YellowStone\" \"CR1-Yell-CP\" 15100 NONE\n"
        "AddMissionFuel \"CR1-Yell-CP\" 440 440 440\n"
        "AddMissionTime \"CR1-Yell-CP\" 92 110 162 NONE\n";
    ParseHubInfosFromTscText(hubTsc, std::strlen(hubTsc), &cat);

    std::vector<RaceCourse> usa1Courses;
    {
        RaceCourse c;
        c.name = "CR1-Yell-CP";
        c.nameCrc = ConstZounaNameId("CR1-Yell-CP");
        c.startPos = {-50000.0f, 100.0f, -30000.0f};
        usa1Courses.push_back(c);
    }

    std::vector<RaceCourse> emdCourses;
    for (int i = 0; i < 75; ++i)
    {
        RaceCourse c;
        c.name = "EMD_COURSE_" + std::to_string(i);
        c.nameCrc = ConstZounaNameId(c.name.c_str());
        c.startPos = {100.0f * i, 0.0f, 0.0f};
        RaceCheckpointGate g;
        g.center = {100.0f * i + 800.0f, 0.0f, 0.0f};
        c.checkpoints.push_back(g);
        emdCourses.push_back(c);
    }

    std::vector<PlayableEvent> events;
    BuildPlayableEventList(cat, usa1Courses, emdCourses, &events);

    // Stage R1c: 60-event cap removed! All 75 emdCourses included.
    Check(events.size() == 4u + 1u + 75u, "event list uncapped: 4 presets + 1 usa1 + 75 emd");
    Check(events[0].idName == "CHALGE1 HIGHWAY" && events[0].worldKind == PlayableWorldKind::Chalge1 &&
              events[0].mode == PlayableEventMode::RoadRace,
          "entry 0 == CHALGE1 HIGHWAY");
    Check(events[1].idName == "USA1 SALT LAKE" && events[1].mode == PlayableEventMode::FreeRideHub &&
              Near(events[1].spawnPos.x, 50824.1f),
          "entry 1 == USA1 SALT LAKE");
    Check(events[2].idName == "USA1 BOYSEN CANYON" && events[2].mode == PlayableEventMode::FreeRideHub,
          "entry 2 == USA1 BOYSEN CANYON");
    Check(events[3].idName == "USA1 YELLOWSTONE" && events[3].mode == PlayableEventMode::FreeRideHub,
          "entry 3 == USA1 YELLOWSTONE");
    Check(events[4].idName == "CR1-Yell-CP" && events[4].hubName == "YellowStone" &&
              Near(events[4].goldSec, 92.0f) && events[4].titleTtId == 15100u && events[4].fuelReward == 440u,
          "usa1 mission cross-referenced with CareerCatalog (titleTtId & fuelReward)");
    Check(events[5].mode == PlayableEventMode::EmdCareerRace && events[5].goldSec > 0.0f &&
              events[5].silverSec > events[5].goldSec && events[5].bronzeSec > events[5].silverSec,
          "emd course synthesized par times");
}

void TestProfileSaveAndMedals()
{
    PlayerProfileSave p;
    p.totalFuel = 1200u;
    p.totalStars = 2u;
    p.totalDistanceMeters = 4567.5f;
    p.selectedVehicleIdx = 3u;
    p.selectedEventIdx = 4u;
    p.selectedWeatherIdx = 2u;
    p.preferredHour = 17.25f;

    CourseRecordSave r0;
    r0.courseCrc = 0x12345678u;
    r0.bestTimeSec = 101.5f;
    r0.medal = static_cast<uint8_t>(RaceMedal::Silver);
    r0.completions = 2u;
    p.records.push_back(r0);

    const char* tmpPath = fuelgx::test::TmpFile("fuel_e5c_profile_test.sav");
    Check(SavePlayerProfileToFile(tmpPath, p), "save profile succeeds");

    PlayerProfileSave loaded;
    Check(LoadPlayerProfileFromFile(tmpPath, &loaded), "load profile succeeds");
    Check(loaded.totalFuel == 1200u && loaded.totalStars == 2u && Near(loaded.totalDistanceMeters, 4567.5f),
          "profile totals round-trip");
    Check(loaded.selectedVehicleIdx == 3u && loaded.selectedEventIdx == 4u && loaded.selectedWeatherIdx == 2u &&
              Near(loaded.preferredHour, 17.25f),
          "profile selections round-trip");
    Check(loaded.records.size() == 1u && loaded.records[0].courseCrc == 0x12345678u &&
              Near(loaded.records[0].bestTimeSec, 101.5f) && loaded.records[0].medal == 2u &&
              loaded.records[0].completions == 2u,
          "profile record round-trip");

    // Corrupt a payload byte and verify rejection without modifying destination struct
    {
        std::fstream fs(tmpPath, std::ios::in | std::ios::out | std::ios::binary);
        fs.seekg(36);
        char b = 0;
        fs.get(b);
        b ^= 0x5Au;
        fs.seekp(36);
        fs.put(b);
        fs.flush();
    }
    PlayerProfileSave sentinel;
    sentinel.totalFuel = 777u;
    Check(!LoadPlayerProfileFromFile(tmpPath, &sentinel), "corrupted save rejected");
    Check(sentinel.totalFuel == 777u, "corrupted load leaves output untouched");
    std::remove(tmpPath);

    // Time medals of a course.
    PlayableEvent ev;
    ev.idName = "TEST_RACE";
    ev.goldSec = 60.0f;
    ev.silverSec = 80.0f;
    ev.bronzeSec = 100.0f;
    Check(EvaluateCourseMedal(ev, 55.0f) == RaceMedal::Gold && EvaluateCourseMedal(ev, 72.0f) == RaceMedal::Silver &&
              EvaluateCourseMedal(ev, 95.0f) == RaceMedal::Bronze,
          "time medals");

}

void TestMenuControllers()
{
    IngameMenuState menu;
    platform::PadState pad;

    // Main menu wrap up from 0 -> 3
    pad.pressed = platform::kPadUp;
    Check(StepMainMenuInput(&menu, pad, 5u, 10u, 4u) == MenuAction::None && menu.cursorRow == 3u,
          "main menu up wrap 0->3");

    // Weather left wrap 0 -> 3
    pad.pressed = platform::kPadLeft;
    Check(StepMainMenuInput(&menu, pad, 5u, 10u, 4u) == MenuAction::SelectionChanged && menu.selectedWeatherIdx == 3u,
          "main menu weather wrap 0->3");

    // Down wrap 3 -> 0
    pad.pressed = platform::kPadDown;
    Check(StepMainMenuInput(&menu, pad, 5u, 10u, 4u) == MenuAction::None && menu.cursorRow == 0u,
          "main menu down wrap 3->0");

    // Row 0 Right cycles vehicle conveniently
    pad.pressed = platform::kPadR1;
    Check(StepMainMenuInput(&menu, pad, 5u, 10u, 4u) == MenuAction::SelectionChanged && menu.selectedVehicleIdx == 1u,
          "main menu row 0 R1 cycles vehicle");

    // Row 2 cycles event
    menu.cursorRow = 2u;
    pad.pressed = platform::kPadRight;
    Check(StepMainMenuInput(&menu, pad, 5u, 10u, 4u) == MenuAction::SelectionChanged && menu.selectedEventIdx == 1u,
          "main menu row 2 right cycles event");

    // Launch
    pad.pressed = platform::kPadConfirm;
    Check(StepMainMenuInput(&menu, pad, 5u, 10u, 4u) == MenuAction::LaunchEvent, "main menu cross launches event");

    // Pause menu
    pad.pressed = platform::kPadStart;
    Check(StepPauseMenuInput(&menu, pad, 5u, 10u, 4u) == PauseAction::None && menu.pauseOpen && menu.pauseCursorRow == 0u,
          "pause menu opens on Start");

    pad.pressed = platform::kPadUp;
    StepPauseMenuInput(&menu, pad, 5u, 10u, 4u);
    Check(menu.pauseCursorRow == 5u, "pause menu up wrap 0->5");

    pad.pressed = platform::kPadConfirm;
    Check(StepPauseMenuInput(&menu, pad, 5u, 10u, 4u) == PauseAction::ReturnToMainMenu && !menu.pauseOpen,
          "pause row 5 returns to main menu and closes");

    // Reopen and switch vehicle via row 3 left
    pad.pressed = platform::kPadStart;
    StepPauseMenuInput(&menu, pad, 5u, 10u, 4u);
    menu.pauseCursorRow = 3u;
    pad.pressed = platform::kPadLeft;
    Check(StepPauseMenuInput(&menu, pad, 5u, 10u, 4u) == PauseAction::SwitchVehicle && menu.selectedVehicleIdx == 0u,
          "pause row 3 switches vehicle");
}

void TestHudProjections()
{
    const float kPi = 3.14159265358979323846f;
    Check(Near(HudCompassAzimuth(0.0f, -1.0f), 0.0f, 1e-5f) && Near(HudCompassAzimuth(1.0f, 0.0f), 0.5f * kPi, 1e-5f),
          "compass azimuth: -Z is north, +X is east");
    Check(Near(HudCompassX(0.0f, 480.0f, 456.0f), 480.0f, 1e-3f) &&
              Near(HudCompassX(0.25f * kPi, 480.0f, 456.0f), 936.0f, 0.01f),
          "compass marks use the perspective projection");

    // Right-handed world: looking south, east is on the left.
    const Vec2f east = HudRadarOffset(100.0f, 0.0f, kPi, 1.0f);
    Check(Near(east.x, -100.0f, 1e-3f) && Near(east.y, 0.0f, 1e-3f), "heading south: east maps to the left");
    const Vec2f ahead = HudRadarOffset(50.0f, 0.0f, 0.5f * kPi, 2.0f);
    Check(Near(ahead.x, 0.0f, 1e-3f) && Near(ahead.y, -100.0f, 1e-3f), "heading east: a point east maps up");

    Check(Near(HudRadarScale(0.0f), 101.8f / 633.0f, 1e-4f) && HudRadarScale(21.0f) < HudRadarScale(0.0f),
          "minimap zooms out with speed");
    Check(Near(HudRadarStrokeScale(21.0f) / HudRadarStrokeScale(0.0f), 4.84f / 8.16f, 0.004f) &&
              Near(HudRadarStrokeScale(21.0f) / HudRadarStrokeScale(0.0f), 8.04f / 13.6f, 0.004f) &&
              Near(HudRadarStrokeScale(21.0f) / HudRadarStrokeScale(0.0f), 11.28f / 19.07f, 0.004f),
          "minimap stroke widths shrink like the trace quads at 47 mph");
    Check(Near(HudRoadMetres(12u) * 0.2264f, 19.07f, 0.1f) &&
              Near(HudRoadMetres(6u) * 0.2264f, 13.6f, 0.1f) &&
              Near(HudRoadMetres(14u) * 0.2264f, 8.16f, 0.1f) &&
              HudRoadMetres(3u) == 24.0f && HudRoadMetres(5u) == 36.0f && HudRoadMetres(18u) == 120.0f,
          "minimap stroke widths in metres");
    Check(HudRadarMaskAlpha(0.0f) == 1.0f && Near(HudRadarMaskAlpha(70.0f), 0.48f, 1e-4f) &&
              HudRadarMaskAlpha(90.0f) == 0.0f,
          "minimap radial mask");
    {
        // Navigator arrows (0x004C1BF0): three mirrored chevrons, running outwards, only off the compass.
        HudNavArrow l[3], rr[3];
        Check(HudNavArrows(-1, 0.05f, l) == 1u && HudNavArrows(1, 0.25f, rr) == 3u, "navigator arrows step 1..3 every 0.1 s");
        const uint32_t nl = HudNavArrows(-1, 0.25f, l);
        Check(nl == 3u && Near(l[0].x + rr[0].x + l[0].size, 1280.0f, 0.01f) && l[0].x < l[1].x && rr[0].x > rr[1].x &&
                  l[0].alpha > l[2].alpha && Near(l[0].y + 0.5f * l[0].size, 48.6f, 0.01f) && Near(l[0].size, 21.6f, 0.01f),
              "navigator arrows mirror each other, leading one outermost and brightest, on the compass line");
        Check(HudNavSide(0.0f, 100.0f, 456.0f, 960.0f) == 0 && HudNavSide(-200.0f, 100.0f, 456.0f, 960.0f) == -1 &&
                  HudNavSide(200.0f, 100.0f, 456.0f, 960.0f) == 1 && HudNavSide(-1.0f, -100.0f, 456.0f, 960.0f) == -1,
              "navigator arrows point to the side the objective is off the compass");
    }
    Check(Near(HudIconAlpha(789.0f, 0.13f), 0.84f, 0.01f) && HudIconAlpha(4550.0f, 0.47f) < 0.12f,
          "compass icons fade with distance and angle");
    // MeterHUD 0x004B1260: -100 degrees at 0 rpm, +80 at the engine's maximum, held above it. Trace of the buggy (maximum 7000):
    // standing at 1987 rpm the needle quad points -48.9 degrees, at 47 mph (2606 rpm) -33.0 degrees.
    Check(Near(HudRpmNeedleDeg(0.0f, 7000.0f), -100.0f) && Near(HudRpmNeedleDeg(7000.0f, 7000.0f), 80.0f) &&
              Near(HudRpmNeedleDeg(9000.0f, 7000.0f), 80.0f) && Near(HudRpmNeedleDeg(2000.0f, 7000.0f), -48.571f, 1e-2f) &&
              Near(HudRpmNeedleDeg(1987.0f, 7000.0f), -48.9f, 0.1f) && Near(HudRpmNeedleDeg(2606.0f, 7000.0f), -33.0f, 0.1f),
          "rpm needle: -100 + 180 * rpm / maximum");
    Check(Near(HudDamageNeedleDeg(0.0f), -130.0f) && Near(HudDamageNeedleDeg(1.0f), 100.0f) &&
              Near(HudDamageNeedleDeg(0.164f), -92.3f, 0.1f),
          "damage needle: -130 + 230 * damage (trace: -130 at the start, -92.3 after the drive)");
    {
        // A 16x16 DXT5 picture with one opaque 4x4 block in the middle.
        std::vector<uint8_t> dxt(16u * 16u, 0u);
        uint8_t* block = dxt.data() + (1u * 4u + 1u) * 16u;
        block[0] = 255u; // alpha 0 is 255, every texel uses it
        HudAlphaShape shape;
        float u0 = 0.0f, u1 = 0.0f;
        Check(BuildHudAlphaShape(dxt.data(), dxt.size(), 16, 16, 16u, &shape) && shape.first[4] == 4 &&
                  shape.last[7] == 7 && shape.last[3] < shape.first[3],
              "HUD alpha shape of a DXT5 block");
        Check(HudAlphaSpan(shape, 0.25f, 0.5f, &u0, &u1) && std::fabs(u0 - 3.0f / 16.0f) < 1e-6f &&
                  std::fabs(u1 - 9.0f / 16.0f) < 1e-6f,
              "HUD alpha span keeps one texel around");
        Check(!HudAlphaSpan(shape, 0.75f, 0.9f, &u0, &u1), "HUD alpha span of empty rows");
        Check(!BuildHudAlphaShape(dxt.data(), dxt.size(), 16, 16, 14u, &shape), "HUD alpha shape only for DXT5");
        // The block's colour is pure red: half the size keeps it, the clear surroundings do not darken it.
        block[8] = block[10] = 0x00u;
        block[9] = block[11] = 0xF8u;
        std::vector<uint8_t> half;
        const size_t texel = (2u * 8u + 2u) * 4u;
        Check(HalveDxt5Picture(dxt.data(), dxt.size(), 16, 16, &half) && half.size() == 8u * 8u * 4u &&
                  half[texel] == 0u && half[texel + 2u] == 255u && half[texel + 3u] == 255u && half[3] == 0u,
              "HUD half-size copy of a DXT5 picture");
        Check(BuildHudAlphaShape(half.data(), half.size(), 8, 8, 12u, &shape) && shape.first[2] == 2 && shape.last[3] == 3,
              "HUD alpha shape of the copy");
    }
    Check(HudDialSkin(4500.0f) == 2 && HudDialSkin(5000.0f) == 2 && HudDialSkin(7000.0f) == 3 &&
              HudDialSkin(7500.0f) == 4 && HudDialSkin(8000.0f) == 4 && HudDialSkin(8200.0f) == 5,
          "dial face by engine maximum: 5000 / 7000 / 8000");
    Check(HudDialFaceSlot(5000.0f) == SharedUiHudSlot::DialFace5000 && HudDialFaceSlot(7000.0f) == SharedUiHudSlot::DialFace &&
              HudDialFaceSlot(7500.0f) == SharedUiHudSlot::DialFace8000 && HudDialFaceSlot(9000.0f) == SharedUiHudSlot::DialFaceOver,
          "each dial face is drawn for its engines");

    // Speed: |v| * 1.15 * 3.6, times 0.621371 for miles, cut off.
    Check(HudSpeedValue({0.0f, 0.0f, 0.0f}, true) == 0u && HudSpeedValue({0.0f, 0.0f, 10.0f}, false) == 41u &&
              HudSpeedValue({6.0f, 0.0f, -8.0f}, true) == 25u && HudSpeedValue({0.0f, -10.0f, 0.0f}, false) == 41u &&
              HudSpeedValue({0.0f, 0.0f, 16.5f}, true) == 42u,
          "speed shown: 1.15 times the velocity, truncated");

    // Odometer: kilometres and the hundred-metre digit, or miles and the tenth of a mile; nothing for a new profile.
    uint32_t whole = 9u, tenth = 9u;
    HudOdometerDigits(0.0f, true, &whole, &tenth);
    Check(whole == 0u && tenth == 0u, "odometer of a new profile reads 0");
    HudOdometerDigits(12345.0f, false, &whole, &tenth);
    Check(whole == 12u && tenth == 3u, "odometer km: 12345 m = 12 km, 3 hundred metres");
    HudOdometerDigits(12345.0f, true, &whole, &tenth);
    Check(whole == 7u && tenth == 6u, "odometer miles: 12345 m = 7.67 mi");
    HudOdometerDigits(399.0f, false, &whole, &tenth);
    Check(whole == 0u && tenth == 3u, "odometer km: 399 m shows 0.3 (cut off)");
    Check(Near(HudOdometerStep({3.0f, 0.0f, 4.0f}, 0.5f), 2.5f) && HudOdometerStep({0.0f, 0.0f, 0.0f}, 1.0f) == 0.0f,
          "odometer step: speed times time, a teleport adds nothing");

    // Camp name banner (MapHUD 0x004A54B0): group fade 1 until 3 s, then 4 - t.
    Check(HudBannerAlpha(0.0f) == 1.0f && HudBannerAlpha(2.99f) == 1.0f && Near(HudBannerAlpha(3.5f), 0.5f) &&
              HudBannerAlpha(4.0f) == 0.0f && HudBannerAlpha(30.0f) == 0.0f,
          "camp name: 3 s, then a one second fade");

    // Colours of the small map by road class: made roads white, 14 blue, 0 to 3 dim, the others earth.
    static const char kLayers[22] = "DDDDOOOOOOWWWOBWOWWWO";
    bool layersOk = true;
    for (uint32_t t = 0u; t < 21u; ++t)
    {
        const HudRoadLayer l = HudRoadLayerOfType(t);
        layersOk &= kLayers[t] == (l == HudRoadLayer::Dim ? 'D' : l == HudRoadLayer::Orange ? 'O' : l == HudRoadLayer::Blue ? 'B' : 'W');
    }
    Check(layersOk,
          "minimap line layers by road type");
}


// Minimal read-only host catalog helper for testing InspectSharedUiCatalog against DATAS/SHARED.DPC
// without linking world_streaming.cpp (tools/run_host_tests.sh links only ingame_hud_menu.cpp + vita_platform.cpp).
struct HostTestSharedUiCatalog
{
    std::unordered_map<uint32_t, std::vector<uint32_t>> groups;
    std::unordered_map<uint32_t, uint32_t> animToMat;
    std::unordered_map<uint32_t, DpcMaterial> materials;
    std::unordered_map<uint32_t, DpcBitmap> bitmaps;

    bool FindMaterialObjGroup(uint32_t groupNameCrc, std::vector<uint32_t>* outMaterialLinkIds) const
    {
        auto it = groups.find(groupNameCrc);
        if (it == groups.end() || !outMaterialLinkIds)
            return false;
        *outMaterialLinkIds = it->second;
        return true;
    }

    bool FindMaterialByLinkId(uint32_t linkId, DpcMaterial* out) const
    {
        auto ait = animToMat.find(linkId);
        const uint32_t matId = (ait != animToMat.end()) ? ait->second : linkId;
        auto it = materials.find(matId);
        if (it == materials.end() || !out)
            return false;
        *out = it->second;
        return true;
    }

    bool FetchBitmapByLinkId(uint32_t linkId, DpcBitmap* out) const
    {
        auto it = bitmaps.find(linkId);
        if (it == bitmaps.end() || !out)
            return false;
        *out = it->second;
        return true;
    }
};

uint32_t ReadLeU32(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

bool DecodeHostRS(const uint8_t* src, size_t srcSize, std::vector<uint8_t>* out)
{
    if (!src || !out || srcSize < 8u)
        return false;
    const uint32_t unpSize = ReadLeU32(src + 0);
    const uint32_t pakSize = ReadLeU32(src + 4);
    if (pakSize > srcSize || unpSize > (64u * 1024u * 1024u))
        return false;
    out->assign(unpSize, 0u);
    size_t inPos = 8u;
    size_t outPos = 0u;
    int bitStep = 30;
    uint32_t flags = 0u;
    uint32_t shift = 14u;
    uint32_t mask = 0x3FFFu;

    while (outPos < unpSize)
    {
        if (bitStep >= 30)
        {
            if (inPos + 4u > srcSize)
                return false;
            flags = (static_cast<uint32_t>(src[inPos + 0]) << 24) |
                    (static_cast<uint32_t>(src[inPos + 1]) << 16) |
                    (static_cast<uint32_t>(src[inPos + 2]) << 8) |
                    static_cast<uint32_t>(src[inPos + 3]);
            inPos += 4u;
            shift = 14u - (flags & 3u);
            mask = 0x3FFFu >> (flags & 3u);
            bitStep = 0;
        }
        else
        {
            flags <<= 1;
        }
        ++bitStep;

        if ((flags & 0x80000000u) == 0u)
        {
            if (inPos >= srcSize)
                return false;
            (*out)[outPos++] = src[inPos++];
        }
        else
        {
            if (inPos + 2u > srcSize)
                return false;
            const uint32_t temp = (static_cast<uint32_t>(src[inPos]) << 8) |
                                  static_cast<uint32_t>(src[inPos + 1]);
            inPos += 2u;
            const size_t dist = static_cast<size_t>(temp & mask) + 1u;
            const size_t len = static_cast<size_t>(temp >> shift) + 3u;
            if (dist > outPos || len > (unpSize - outPos))
                return false;
            size_t copySrc = outPos - dist;
            for (size_t k = 0u; k < len; ++k)
                (*out)[outPos++] = (*out)[copySrc++];
        }
    }
    return outPos == unpSize;
}

std::vector<uint8_t> MakeSolidDxt5Block(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    std::vector<uint8_t> blk(16u, 0u);
    blk[0] = a;
    blk[1] = a;
    const uint16_t c565 = static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
    blk[8] = static_cast<uint8_t>(c565 & 0xFFu);
    blk[9] = static_cast<uint8_t>((c565 >> 8) & 0xFFu);
    blk[10] = blk[8];
    blk[11] = blk[9];
    return blk;
}

std::vector<uint8_t> MakeSolidDxt5Pixels(int32_t w, int32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    const size_t blocks = static_cast<size_t>((w + 3) / 4) * static_cast<size_t>((h + 3) / 4);
    const std::vector<uint8_t> blk = MakeSolidDxt5Block(r, g, b, a);
    std::vector<uint8_t> px(blocks * 16u, 0u);
    for (size_t i = 0u; i < blocks; ++i)
        std::memcpy(px.data() + i * 16u, blk.data(), 16u);
    return px;
}

void TestSharedUiCatalogFallback()
{
    HostTestSharedUiCatalog cat;
    std::vector<uint32_t> groupLinks;

    auto addEntry = [&](uint32_t matId, uint32_t bmId, int32_t w, int32_t h,
                        uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        DpcMaterial m;
        m.linkId = matId;
        m.textureLinkIds[0] = bmId;
        cat.materials[matId] = m;

        DpcBitmap bm;
        bm.linkId = bmId;
        bm.width = w;
        bm.height = h;
        bm.formatCode = 16u; // DXT5
        bm.pixels = MakeSolidDxt5Pixels(w, h, r, g, b, a);
        cat.bitmaps[bmId] = std::move(bm);
        groupLinks.push_back(matId);
    };

    // Intentionally synthetic linkIds (none match retail CRCs) to exercise dimension/color fallback resolver!
    addEntry(0x1001u, 0x2001u, 1024, 128,   8,   7,   6, 240); // top banner
    addEntry(0x1002u, 0x2002u, 1024,  64,  14,  13,  12, 200); // bottom banner
    addEntry(0x1003u, 0x2003u, 1024, 128,  26,  22,  16, 185); // row strip / info box
    addEntry(0x1004u, 0x2004u,  512,  64,  96,  66,  28, 185); // warm amber select bar
    addEntry(0x1005u, 0x2005u,  128, 128, 250, 112,  24, 195); // warm orange halo
    addEntry(0x1006u, 0x2006u,  256,  32,  82,  30,  12, 210); // warm amber rank banner
    addEntry(0x1007u, 0x2007u,  256,  32,  20,  20,  20, 210); // dark timer bar
    addEntry(0x1008u, 0x2008u,  512,  32,  30,  30,  30, 240); // dark wide bar
    addEntry(0x1009u, 0x2009u,  128, 256,   4,   2,   2, 110); // dark radar vignette
    addEntry(0x100Au, 0x200Au,   64, 128, 224, 224, 224, 225); // fuel icon
    cat.groups[kSharedUiGroupCrc] = groupLinks;

    SharedUiCatalogReport rep;
    Check(InspectSharedUiCatalog(cat, &rep), "synthetic InspectSharedUiCatalog succeeds");
    Check(rep.groupFound && rep.groupEntryCount == 10u && rep.resolvedBitmapCount == 10u,
          "synthetic UI catalog entry counts");
    Check(rep.resolvedSlotCount == kSharedUiSlotCount, "synthetic fallback resolves all 11 semantic UI slots");
    Check(rep.slotBmLinkId[static_cast<size_t>(SharedUiSlot::MenuTopBanner)] == 0x2001u, "fallback top banner");
    Check(rep.slotBmLinkId[static_cast<size_t>(SharedUiSlot::MenuBottomBanner)] == 0x2002u, "fallback bottom banner");
    Check(rep.slotBmLinkId[static_cast<size_t>(SharedUiSlot::MenuSelectBar)] == 0x2004u, "fallback select bar");
    Check(rep.slotBmLinkId[static_cast<size_t>(SharedUiSlot::MenuSelectHalo)] == 0x2005u, "fallback select halo");
    Check(rep.slotBmLinkId[static_cast<size_t>(SharedUiSlot::HudRankBanner)] == 0x2006u, "fallback rank banner");
    Check(rep.slotBmLinkId[static_cast<size_t>(SharedUiSlot::HudTimerBar)] == 0x2007u, "fallback timer bar");
    Check(rep.slotBmLinkId[static_cast<size_t>(SharedUiSlot::HudWideBar)] == 0x2008u, "fallback wide bar");
    Check(rep.slotBmLinkId[static_cast<size_t>(SharedUiSlot::RadarVignette)] == 0x2009u, "fallback radar vignette");
    Check(rep.slotBmLinkId[static_cast<size_t>(SharedUiSlot::FuelIcon)] == 0x200Au, "fallback fuel icon");
}

void TestRetailSharedUiCatalogIfPresent()
{
    const std::string sharedPathText = RetailPath("DATAS/SHARED.DPC");
    const char* sharedPath = sharedPathText.c_str();
    std::FILE* fp = std::fopen(sharedPath, "rb");
    if (!fp)
    {
        std::printf("INFO: retail DATAS/SHARED.DPC not present, skipping retail UI catalog check\n");
        return;
    }

    uint8_t hdr[0x800] = {};
    if (std::fread(hdr, 1u, sizeof(hdr), fp) != sizeof(hdr))
    {
        std::fclose(fp);
        Check(false, "read SHARED.DPC header");
        return;
    }

    const uint32_t blockCount = ReadLeU32(hdr + 0x104u);
    HostTestSharedUiCatalog cat;
    std::vector<uint8_t> blockBuf;
    std::vector<uint8_t> unpackBuf;

    for (uint32_t bi = 0u; bi < blockCount && bi < 64u; ++bi)
    {
        const uint32_t objCount = ReadLeU32(hdr + 0x120u + bi * 24u + 0u);
        const uint32_t padBytes = ReadLeU32(hdr + 0x120u + bi * 24u + 4u);
        const uint32_t datBytes = ReadLeU32(hdr + 0x120u + bi * 24u + 8u);
        blockBuf.resize(padBytes);
        if (std::fread(blockBuf.data(), 1u, padBytes, fp) != padBytes)
            break;

        size_t pos = 0u;
        for (uint32_t oi = 0u; oi < objCount && pos + 0x18u <= datBytes; ++oi)
        {
            const uint32_t dataSize   = ReadLeU32(blockBuf.data() + pos + 0x00u);
            const uint32_t headerSize = ReadLeU32(blockBuf.data() + pos + 0x04u);
            const uint32_t unpSize    = ReadLeU32(blockBuf.data() + pos + 0x08u);
            const uint32_t cmpSize    = ReadLeU32(blockBuf.data() + pos + 0x0Cu);
            const uint32_t classCrc   = ReadLeU32(blockBuf.data() + pos + 0x10u);
            const uint32_t linkId     = ReadLeU32(blockBuf.data() + pos + 0x14u);
            if (pos + 0x18u + dataSize > blockBuf.size() || headerSize > dataSize)
                break;

            const uint8_t* recHdr = blockBuf.data() + pos + 0x18u;
            const uint8_t* rawBody = recHdr + headerSize;
            const uint32_t rawBodySize = dataSize - headerSize;
            pos += 0x18u + dataSize;

            if (classCrc != kClassCrcMaterialObjZ && classCrc != kClassCrcMaterialAnimZ &&
                classCrc != kClassCrcMaterialZ && classCrc != kClassCrcBitmapZ)
                continue;

            const uint8_t* bodyPtr = rawBody;
            size_t bodySize = rawBodySize;
            if (cmpSize != 0u)
            {
                if (!DecodeHostRS(rawBody, rawBodySize, &unpackBuf))
                    continue;
                bodyPtr = unpackBuf.data();
                bodySize = unpackBuf.size();
            }
            else if (unpSize <= rawBodySize)
            {
                bodySize = unpSize;
            }

            if (classCrc == kClassCrcMaterialObjZ && bodySize >= 4u)
            {
                size_t p = 0u;
                const uint32_t entryCount = ReadLeU32(bodyPtr + p); p += 4u;
                for (uint32_t ei = 0u; ei < entryCount && p + 8u <= bodySize; ++ei)
                {
                    const uint32_t nameCrc = ReadLeU32(bodyPtr + p); p += 4u;
                    const uint32_t cnt = ReadLeU32(bodyPtr + p); p += 4u;
                    if (p + static_cast<size_t>(cnt) * 4u > bodySize)
                        break;
                    if (nameCrc == kSharedUiGroupCrc)
                    {
                        std::vector<uint32_t> links(cnt, 0u);
                        for (uint32_t k = 0u; k < cnt; ++k)
                            links[k] = ReadLeU32(bodyPtr + p + k * 4u);
                        cat.groups[nameCrc] = std::move(links);
                    }
                    p += static_cast<size_t>(cnt) * 4u;
                }
            }
            else if (classCrc == kClassCrcMaterialAnimZ && bodySize >= 9u)
            {
                // Retail MaterialAnim_Z tail: u32 matLinkId, f32 maxTime, u8 playFlags.
                cat.animToMat[linkId] = ReadLeU32(bodyPtr + bodySize - 9u);
            }
            else if (classCrc == kClassCrcMaterialZ && bodySize == 0x88u + 9u * 4u)
            {
                DpcMaterial mat;
                mat.linkId = linkId;
                mat.nameCrc = (headerSize >= 4u) ? ReadLeU32(recHdr) : 0u;
                for (uint32_t s = 0u; s < 9u; ++s)
                    mat.textureLinkIds[s] = ReadLeU32(bodyPtr + 0x88u + s * 4u);
                cat.materials[linkId] = mat;
            }
            else if (classCrc == kClassCrcBitmapZ && headerSize >= 0x20u && bodySize > 0u)
            {
                DpcBitmap bm;
                bm.linkId = linkId;
                bm.nameCrc = ReadLeU32(recHdr + 0x00u);
                std::memcpy(&bm.width, recHdr + 0x06u, 4);
                std::memcpy(&bm.height, recHdr + 0x0Au, 4);
                bm.formatCode = recHdr[0x1Eu];
                bm.pixels.assign(bodyPtr, bodyPtr + bodySize);
                cat.bitmaps[linkId] = std::move(bm);
            }
        }
    }
    std::fclose(fp);

    SharedUiCatalogReport rep;
    const bool ok = InspectSharedUiCatalog(cat, &rep);
    std::printf("INFO: retail SHARED.DPC UI group entries=%u bitmaps=%u slots=%u/%u\n",
                static_cast<unsigned>(rep.groupEntryCount),
                static_cast<unsigned>(rep.resolvedBitmapCount),
                static_cast<unsigned>(rep.resolvedSlotCount),
                static_cast<unsigned>(kSharedUiSlotCount));
    Check(ok, "retail InspectSharedUiCatalog succeeds");
    Check(rep.groupFound && rep.groupEntryCount == 148u, "retail interface group has 148 entries");
    Check(rep.resolvedBitmapCount >= 120u, "retail interface group resolves >= 120 inline bitmaps");
    Check(rep.resolvedSlotCount == kSharedUiSlotCount, "retail interface group resolves all 11 semantic slots");
    Check(rep.slotBmLinkId[static_cast<size_t>(SharedUiSlot::MenuRowStrip)] == kUiBmMenuRowStrip,
          "retail menu row strip matched 0x99879B4A");
    Check(rep.slotBmLinkId[static_cast<size_t>(SharedUiSlot::MenuSelectHalo)] == kUiBmMenuSelectHalo,
          "retail selection halo matched 0x301F6D93");
    Check(rep.slotBmLinkId[static_cast<size_t>(SharedUiSlot::HudRankBanner)] == kUiBmHudRankBanner,
          "retail rank banner matched 0x047230CC");
    Check(rep.slotBmLinkId[static_cast<size_t>(SharedUiSlot::HudTimerBar)] == kUiBmHudTimerBar,
          "retail timer bar matched 0x01FC6BEF");
    Check(rep.slotBmLinkId[static_cast<size_t>(SharedUiSlot::HudWideBar)] == kUiBmHudWideBar,
          "retail wide bar matched 0x3CF66598");
    Check(rep.slotBmLinkId[static_cast<size_t>(SharedUiSlot::RadarVignette)] == kUiBmRadarVignette,
          "retail radar vignette matched 0xA26BA166");
    Check(rep.slotBmLinkId[static_cast<size_t>(SharedUiSlot::FuelIcon)] == kUiBmFuelIcon,
          "retail fuel icon matched 0x58E081B7");
    Check(rep.resolvedIconCount >= 9u,
          "retail interface group resolves all 9 inline TopMenu/Garage icon slots (MapFuelIcon is external)");
    Check(rep.iconBmLinkId[static_cast<size_t>(SharedUiIconSlot::TopMenuLastIcon)] == kUiBmTopMenuLastIcon,
          "retail TOP_MENU_LAST_ICON matched");
    Check(rep.iconBmLinkId[static_cast<size_t>(SharedUiIconSlot::TopMenuGarageIcon)] == kUiBmTopMenuGarageIcon,
          "retail TOP_MENU_GARAGE_ICON matched");
    Check(rep.iconBmLinkId[static_cast<size_t>(SharedUiIconSlot::TopMenuMapIcon)] == kUiBmTopMenuMapIcon,
          "retail TOP_MENU_MAP_ICON matched");
    Check(rep.iconBmLinkId[static_cast<size_t>(SharedUiIconSlot::TopMenuProfileIcon)] == kUiBmTopMenuProfileIcon,
          "retail TOP_MENU_PROFILE_ICON matched");
    Check(rep.iconBmLinkId[static_cast<size_t>(SharedUiIconSlot::TopMenuOptionsIcon)] == kUiBmTopMenuOptionsIcon,
          "retail TOP_MENU_OPTIONS_ICON matched");
    Check(rep.iconBmLinkId[static_cast<size_t>(SharedUiIconSlot::TopMenuEditorIcon)] == kUiBmTopMenuEditorIcon,
          "retail TOP_MENU_EDITOR_ICON matched");
    Check(rep.iconBmLinkId[static_cast<size_t>(SharedUiIconSlot::HaloIconeHaut)] == kUiBmHaloIconeHaut,
          "retail HALO_ICONE_HAUT matched");
    Check(rep.iconBmLinkId[static_cast<size_t>(SharedUiIconSlot::GaragePerfGrey)] == kUiBmGaragePerfGrey,
          "retail BARRE_GARAGE_PERFORMANCES_PART_GRIS matched");
    Check(rep.iconBmLinkId[static_cast<size_t>(SharedUiIconSlot::GaragePerfYellow)] == kUiBmGaragePerfYellow,
          "retail BARRE_GARAGE_PERFORMANCES_PART_JAUNE matched");
    std::printf("INFO: retail SHARED.DPC HUD sprites resolved=%u/%u\n",
                static_cast<unsigned>(rep.resolvedHudCount),
                static_cast<unsigned>(kSharedUiHudSlotCount));
    Check(rep.resolvedHudCount == kSharedUiHudSlotCount, "retail SHARED.DPC resolves every HUD material");
}

void TestStuntTracker()
{
    StuntTracker st;
    InitStuntTracker(&st);

    auto makeGroundVeh = [](float speedKmh) {
        VehicleState v;
        v.groundY = 0.0f;
        v.position = {0.0f, 0.0f, 0.0f};
        v.up = {0.0f, 1.0f, 0.0f};
        v.left = {1.0f, 0.0f, 0.0f};
        v.velocity = {0.0f, 0.0f, speedKmh / 3.6f};
        v.speedKmh = speedKmh;
        v.wheelGrounded[0] = v.wheelGrounded[1] = v.wheelGrounded[2] = v.wheelGrounded[3] = true;
        return v;
    };

    // 1. SmallJump
    {
        VehicleState air = makeGroundVeh(36.0f); // 10 m/s
        air.wheelGrounded[0] = air.wheelGrounded[1] = air.wheelGrounded[2] = air.wheelGrounded[3] = false;
        air.position.y = 1.0f;
        StepStuntTracker(&st, air, 0.5f);
        Check(st.isAirborne, "small jump airborne");
        StepStuntTracker(&st, makeGroundVeh(36.0f), 0.1f);
        Check(st.totalJumpsCompleted == 1u && st.totalStuntsCompleted == 1u && st.boostRechargeBonusSec == 0.5f, "small jump counted");
    }

    // 2. Jump
    {
        VehicleState air = makeGroundVeh(90.0f); // 25 m/s
        air.wheelGrounded[0] = air.wheelGrounded[1] = air.wheelGrounded[2] = air.wheelGrounded[3] = false;
        air.position.y = 2.0f;
        StepStuntTracker(&st, air, 1.0f); // 25m, 1.0s
        StepStuntTracker(&st, makeGroundVeh(90.0f), 0.1f);
        Check(st.totalJumpsCompleted == 2u && st.boostRechargeBonusSec == 1.5f, "medium jump counted");
    }

    // 3. BigJump
    {
        VehicleState air = makeGroundVeh(144.0f); // 40 m/s
        air.wheelGrounded[0] = air.wheelGrounded[1] = air.wheelGrounded[2] = air.wheelGrounded[3] = false;
        air.position.y = 5.0f;
        StepStuntTracker(&st, air, 1.6f); // 64m, 1.6s
        StepStuntTracker(&st, makeGroundVeh(144.0f), 0.1f);
        Check(st.totalJumpsCompleted == 3u && st.longestJumpMeters > 60.0f && st.boostRechargeBonusSec == 3.0f, "big jump counted");
    }

    // 4. Upside-down wipeout rejected
    {
        const uint32_t prevCount = st.totalJumpsCompleted;
        VehicleState air = makeGroundVeh(108.0f);
        air.wheelGrounded[0] = air.wheelGrounded[1] = air.wheelGrounded[2] = air.wheelGrounded[3] = false;
        air.position.y = 3.0f;
        StepStuntTracker(&st, air, 1.2f);
        VehicleState land = makeGroundVeh(60.0f);
        land.up = {0.0f, 0.2f, 0.98f};
        StepStuntTracker(&st, land, 0.1f);
        Check(st.totalJumpsCompleted == prevCount, "wipeout landing rejected");
    }

    // 5. Wheelie
    {
        VehicleState w = makeGroundVeh(72.0f); // 20 m/s
        w.wheelGrounded[0] = false;
        w.wheelGrounded[1] = false;
        StepStuntTracker(&st, w, 1.0f); // 20m, 1.0s
        StepStuntTracker(&st, makeGroundVeh(72.0f), 0.1f);
        Check(st.totalStuntsCompleted == 4u, "wheelie counted");
    }

    // 6. Drift
    {
        VehicleState d = makeGroundVeh(72.0f);
        d.velocity = {14.0f, 0.0f, 14.0f}; // ~45 deg lateral slip
        StepStuntTracker(&st, d, 0.9f);
        StepStuntTracker(&st, makeGroundVeh(72.0f), 0.1f);
        Check(st.totalStuntsCompleted == 5u, "drift counted");
    }

    // 7. HighSpeed + cooldown
    {
        VehicleState hs = makeGroundVeh(150.0f);
        const uint32_t before = st.totalStuntsCompleted;
        StepStuntTracker(&st, hs, 0.6f);
        Check(st.totalStuntsCompleted == before, "high speed hold < 1s");
        StepStuntTracker(&st, hs, 0.5f);
        Check(st.totalStuntsCompleted == before + 1u, "high speed counted");
        StepStuntTracker(&st, hs, 2.0f);
        Check(st.totalStuntsCompleted == before + 1u, "high speed respects cooldown");
    }
}

void TestChallengeListPagingAndHelicoBlip()
{
    // L1/R1 paging by +-10 when eventCount > 20
    IngameMenuState menu;
    menu.cursorRow = 2u;
    menu.selectedEventIdx = 5u;
    platform::PadState pad;
    pad.pressed = platform::kPadR1;
    Check(StepMainMenuInput(&menu, pad, 4u, 50u, 3u) == MenuAction::SelectionChanged &&
              menu.selectedEventIdx == 15u,
          "Main menu R1 pages +10 when eventCount > 20");
    pad.pressed = platform::kPadL1;
    Check(StepMainMenuInput(&menu, pad, 4u, 50u, 3u) == MenuAction::SelectionChanged &&
              menu.selectedEventIdx == 5u,
          "Main menu L1 pages -10 when eventCount > 20");
    pad.pressed = platform::kPadRight;
    Check(StepMainMenuInput(&menu, pad, 4u, 50u, 3u) == MenuAction::SelectionChanged &&
              menu.selectedEventIdx == 6u,
          "Main menu Right still steps +1");

    menu.pauseOpen = true;
    menu.pauseCursorRow = 2u;
    pad.pressed = platform::kPadR1;
    Check(StepPauseMenuInput(&menu, pad, 4u, 50u, 3u) == PauseAction::SwitchEvent &&
              menu.selectedEventIdx == 16u,
          "Pause menu R1 pages +10 when eventCount > 20");

    // Retail missChallenge.tsc (190/190 matching hubinfos.tsc case-insensitively).
    // Parsed locally so tools/run_host_tests.sh can keep linking ingame_hud_menu_test without race_rtc.cpp.
    std::string hubText, chalText;
    if (ReadDiskFile(RetailPath("GameTsc/Story/hubinfos.tsc").c_str(), &hubText) &&
        ReadDiskFile(RetailPath("GameTsc/Story/missChallenge.tsc").c_str(), &chalText))
    {
        CareerCatalog cat;
        ParseHubInfosFromTscText(hubText.data(), hubText.size(), &cat);
        std::vector<RaceCourse> challenges;
        std::istringstream ss(chalText);
        std::string line;
        bool inBlock = false;
        RaceCourse cur;
        while (std::getline(ss, line))
        {
            if (line.find("EMD_Begin") != std::string::npos)
            {
                inBlock = true;
                cur = RaceCourse();
                cur.source = RaceCourseSource::EmdScript;
            }
            else if (inBlock && line.find("EMD_End") != std::string::npos)
            {
                inBlock = false;
                if (!cur.name.empty())
                {
                    cur.nameCrc = ConstZounaNameId(cur.name.c_str());
                    challenges.push_back(cur);
                }
            }
            else if (inBlock)
            {
                size_t p = line.find("EMD_SetName");
                if (p != std::string::npos)
                {
                    size_t q1 = line.find('"', p);
                    size_t q2 = (q1 != std::string::npos) ? line.find('"', q1 + 1u) : std::string::npos;
                    if (q1 != std::string::npos && q2 != std::string::npos)
                        cur.name = line.substr(q1 + 1u, q2 - q1 - 1u);
                }
                else if ((p = line.find("EMD_SetRaceMode")) != std::string::npos)
                    cur.raceMode = static_cast<uint32_t>(std::strtoul(line.c_str() + p + 15u, nullptr, 10));
                else if ((p = line.find("EMD_SetRaceScenario")) != std::string::npos)
                    cur.raceScenario = static_cast<uint32_t>(std::strtoul(line.c_str() + p + 19u, nullptr, 10));
                else if ((p = line.find("EMD_SetTimerCheckBonus")) != std::string::npos)
                    cur.checkpointBonusSec = std::strtof(line.c_str() + p + 22u, nullptr);
                else if ((p = line.find("EMD_SetCheckpointTimerBonus")) != std::string::npos)
                    cur.checkpointBonusesSec.push_back(std::strtof(line.c_str() + p + 27u, nullptr));
                else if ((p = line.find("EMD_SetNbIA")) != std::string::npos)
                    cur.nbAiHint = static_cast<int32_t>(std::strtol(line.c_str() + p + 11u, nullptr, 10));
                else if ((p = line.find("EMD_SetTimer")) != std::string::npos)
                    cur.timeLimitSec = std::strtof(line.c_str() + p + 12u, nullptr);
            }
        }
        Check(challenges.size() == 190u, "retail missChallenge parsed 190 courses");

        std::vector<RaceCourse> empty;
        std::vector<PlayableEvent> events;
        BuildPlayableEventListWithChallenges(cat, empty, empty, challenges, &events);
        Check(events.size() == 1u + 19u + 190u, "BuildPlayableEventListWithChallenges == 1 + 19 hubs + 190 challenges");

        uint32_t matchedHubs = 0u;
        for (size_t i = 20u; i < events.size(); ++i)
        {
            const PlayableEvent& ev = events[i];
            if (ev.mode == PlayableEventMode::EmdChallengeRace && ev.isChallenge && ev.hubName != "USA1")
                ++matchedHubs;
        }
        Check(matchedHubs == 190u, "all 190/190 missChallenge events matched hubinfos.tsc case-insensitively");
        Check(Near(events[1].spawnPos.x, -51231.97f, 0.1f) && Near(events[1].spawnPos.z, -30271.92f, 0.1f),
              "Hub 0 YellowStone/Offshore Shack camp coords set as default");
    }
}

void TestTrTextCatalog()
{
    // 1. Synthetic FreeLanguage + UTF-8 punctuation sanitization
    const char* synth =
        "FreeLanguage\r\n"
        "TT 1 \"FUEL\xE2\x84\xA2\"\r\n"
        "TT 100 \"PROFILE\"\r\n"
        "TT 101 \"GARAGE\"\r\n"
        "TT 102 \"DRIVER\"\r\n"
        "TT 103 \"MAP\"\r\n"
        "TT 105 \"OPTIONS\"\r\n"
        "TT 109 \"SHOP\"\r\n"
        "TT 110 \"CAREER\"\r\n"
        "TT 111 \"CHALLENGES\"\r\n"
        "TT 123 \"VISTA POINT\"\r\n"
        "TT 126 \"HELIPORT\"\r\n"
        "TT 200 \"^940Don\xE2\x80\x99t stop \xE2\x80\x94 go\xE2\x80\xA6^000\"\r\n"
        "TT 201 \"Back\xC2\xB2\xC2\xB2\xC2\xB2Start\"\r\n"
        "TT 202 \"Caf\xC3\xA9 \xC2\xA9 2009\"\r\n";

    TrTextCatalog cat;
    const uint32_t n = LoadTrTextCatalogFromMemory(synth, std::strlen(synth), &cat);
    Check(n == 14u && cat.Count() == 14u, "synthetic TrTextCatalog parsed 14 entries");
    Check(std::strcmp(cat.GetText(1u), "FUEL") == 0, "TM symbol stripped cleanly");
    Check(std::strcmp(cat.GetProfileLabel(), "PROFILE") == 0, "TT 100 PROFILE");
    Check(std::strcmp(cat.GetGarageLabel(), "GARAGE") == 0, "TT 101 GARAGE");
    Check(std::strcmp(cat.GetText(200u), "Don't stop - go...") == 0, "UTF-8 smart quote, dash, ellipsis, ^ddd stripped");
    Check(std::strcmp(cat.GetText(201u), "Back | Start") == 0, "button separator sanitized to ' | '");
    Check(std::strcmp(cat.GetText(202u), "Caf\xE9 (C) 2009") == 0, "accented letters stay as Latin-1, (C) spelled out");
    Check(std::strcmp(cat.GetText(999999u, "FALLBACK"), "FALLBACK") == 0, "missing TT returns fallback");

    // 2. Real retail trtext/tt01.pc + VehiclesDef.tsc (read-only; skip if absent)
    const std::string ttPathText = RetailPath("trtext/tt01.pc");
    const char* ttPath = ttPathText.c_str();
    TrTextCatalog retail;
    if (!LoadTrTextCatalogFromFile(ttPath, &retail))
    {
        std::printf("INFO: retail trtext/tt01.pc not present, skipping retail localization check\n");
        return;
    }

    std::printf("INFO: retail trtext/tt01.pc loaded %zu strings\n", retail.Count());
    Check(retail.Count() > 1500u, "retail tt01.pc parsed > 1500 localized strings");
    Check(std::strcmp(retail.GetText(100u), "PROFILE") == 0, "retail TT 100 == PROFILE");
    Check(std::strcmp(retail.GetText(101u), "GARAGE") == 0, "retail TT 101 == GARAGE");
    Check(std::strcmp(retail.GetText(102u), "DRIVER") == 0, "retail TT 102 == DRIVER");
    Check(std::strcmp(retail.GetText(103u), "MAP") == 0, "retail TT 103 == MAP");
    Check(std::strcmp(retail.GetText(105u), "OPTIONS") == 0, "retail TT 105 == OPTIONS");
    Check(std::strcmp(retail.GetText(109u), "SHOP") == 0, "retail TT 109 == SHOP");
    Check(std::strcmp(retail.GetText(110u), "CAREER") == 0, "retail TT 110 == CAREER");
    Check(std::strcmp(retail.GetText(111u), "CHALLENGES") == 0, "retail TT 111 == CHALLENGES");
    Check(std::strcmp(retail.GetText(123u), "VISTA POINT") == 0, "retail TT 123 == VISTA POINT");
    Check(std::strcmp(retail.GetText(126u), "HELIPORT") == 0, "retail TT 126 == HELIPORT");
    Check(std::strcmp(retail.GetText(128u), "CAREER") == 0, "retail TT 128 == CAREER");
    Check(std::strcmp(retail.GetText(9u), "FUEL") == 0, "retail TT 9 FUEL(TM) sanitized cleanly");

    Check(Latin1ToUtf8("COURSE CR\xC9" "\xC9" "E %02u") == "COURSE CR\xC3\x89\xC3\x89" "E %02u", "a race's name back to UTF-8");

    // Verify all parsed strings are printable: ASCII or one of the fonts' accented letters
    bool allPrintableAscii = true;
    for (const auto& kv : retail.entries)
    {
        for (unsigned char ch : kv.second)
        {
            if (ch < 32u || (ch >= 127u && ch < 0xC0u))
                allPrintableAscii = false;
        }
    }
    Check(allPrintableAscii, "all retail tt01.pc strings sanitized to printable letters");

    // Verify hub names (1071..1089) & VehiclesDef.tsc binding
    std::string hubText;
    if (ReadDiskFile(RetailPath("GameTsc/Story/hubinfos.tsc").c_str(), &hubText))
    {
        CareerCatalog cc;
        ParseHubInfosFromTscText(hubText.data(), hubText.size(), &cc);
        Check(cc.hubs.size() == 19u, "19 hubs for localization check");
        Check(std::strcmp(retail.GetHubDisplayName(cc.hubs[0]), "Offshore Shack") == 0,
              "hub 0 localized via uid 1071 -> Offshore Shack");
        Check(std::strcmp(retail.GetHubDisplayName(cc.hubs[18]), "Rainier Peak") == 0,
              "hub 18 localized via uid 1089 -> Rainier Peak");
    }

    if (ParseVehicleDefTtIdsFromFile(RetailPath("GameTsc/Story/VehiclesDef.tsc").c_str(), &retail))
    {
        Check(retail.vehicleNameTtIds.size() >= 30u, "VehiclesDef.tsc bound >= 30 vehicle TT IDs");
        Check(std::strcmp(retail.GetVehicleDisplayName("MESH_ID_MUSCLE_ROAD_6"), "The Bullet") == 0,
              "MESH_ID_MUSCLE_ROAD_6 localized -> The Bullet");
    }
}

void TestFullMultiScreenMenu()
{
    CareerCatalog career;
    const char* hubTsc =
        "SetHubTargetInfos \"YellowStone\" 0 1071 1 0 \"NONE\"\n"
        "SetHubTargetInfos \"Islands\" 1 1072 2 10 \"NONE\"\n"
        "SetHubTargetInfos \"Salt Lake\" 2 1087 5 120 \"NONE\"\n"
        "AddHubCareerRaces \"YellowStone\" \"CR1\" 5000 NONE\n"
        "AddHubCHallengeRaces \"YellowStone\" \"CH1\" 2000 6001\n"
        "AddHubCareerRaces \"Islands\" \"CR2\" 6000 NONE\n";
    ParseHubInfosFromTscText(hubTsc, std::strlen(hubTsc), &career);
    const char* poiTsc =
        "AddTypePointOfInterest \"Teleport\" 1 -48000 -29000 \"Y_TP\" \"YellowStone\"\n"
        "AddTypePointOfInterest \"Teleport\" 2 -50000 -49000 \"I_TP\" \"Islands\"\n"
        "AddTypePointOfInterest \"Teleport\" 3 53000 -53000 \"S_TP\" \"Salt Lake\"\n";
    ParsePoiFromTscText(poiTsc, std::strlen(poiTsc), &career);

    std::vector<PlayableEvent> events;
    {
        PlayableEvent e;
        e.idName = "CR1"; e.hubName = "YellowStone"; e.nameCrc = ConstZounaNameId("CR1");
        e.mode = PlayableEventMode::EmdCareerRace; e.goldSec = 60.0f; e.silverSec = 80.0f; e.bronzeSec = 100.0f;
        events.push_back(e);
        e.idName = "CH1"; e.hubName = "YellowStone"; e.nameCrc = ConstZounaNameId("CH1");
        e.mode = PlayableEventMode::EmdChallengeRace; e.isChallenge = true;
        events.push_back(e);
        e.idName = "CR2"; e.hubName = "Islands"; e.nameCrc = ConstZounaNameId("CR2");
        e.mode = PlayableEventMode::EmdCareerRace; e.isChallenge = false;
        events.push_back(e);
    }

    PlayerProfileSave profile;
    profile.totalFuel = 3000u;
    profile.totalStars = 0u;
    profile.purchasedVehiclesMask = 0x01u; // Only vehicle 0 owned initially

    IngameMenuState menu;
    menu.screen = MenuScreen::TitlePressStart;
    platform::PadState pad;

    // 1. TitlePressStart -> TopMenu
    pad.pressed = platform::kPadStart;
    Check(StepFullMenuInput(&menu, pad, 10u, events, career, 6u, &profile) == MenuAction::TabChanged &&
              menu.screen == MenuScreen::TopMenu && menu.activeTab == TopMenuTab::QuickPlay,
          "TitlePressStart transitions to TopMenu QuickPlay");

    // 2. Cycle all 6 tabs with R1 and wrap back
    for (int i = 1; i <= 6; ++i)
    {
        pad.pressed = platform::kPadR1;
        Check(StepFullMenuInput(&menu, pad, 10u, events, career, 6u, &profile) == MenuAction::TabChanged,
              "R1 switches TopMenu tab");
        Check(static_cast<uint32_t>(menu.activeTab) == static_cast<uint32_t>(i % 6),
              "TopMenu tab index advances cleanly");
    }

    // 3. Garage & Driver: Vehicle purchase with Fuel deduction + Driver 3-part outfit
    menu.activeTab = TopMenuTab::GarageDriver;
    menu.garageSubMode = GarageSubMode::VehiclesShop;
    menu.selectedVehicleIdx = 2u; // Not yet purchased
    HudVehicleMenuInfo lockedVeh;
    lockedVeh.unlocked = false;
    lockedVeh.unlockFuelCost = 1800u;
    lockedVeh.requiredStars = 0u;
    pad.pressed = platform::kPadConfirm;
    Check(StepFullMenuInput(&menu, pad, 10u, events, career, 6u, &profile, &lockedVeh) == MenuAction::PurchaseVehicle &&
              profile.totalFuel == 1200u && IsVehiclePurchased(profile, 2u),
          "Garage purchase deducts Fuel and marks vehicle owned");

    // Insufficient fuel check
    menu.selectedVehicleIdx = 3u;
    lockedVeh.unlockFuelCost = 5000u;
    pad.pressed = platform::kPadConfirm;
    Check(StepFullMenuInput(&menu, pad, 10u, events, career, 6u, &profile, &lockedVeh) == MenuAction::None &&
              !IsVehiclePurchased(profile, 3u) && profile.totalFuel == 1200u,
          "Garage rejects purchase when Fuel is insufficient");

    // Switch to LiveryColor then DriverOutfit via Triangle
    pad.pressed = platform::kPadTriangle;
    StepFullMenuInput(&menu, pad, 10u, events, career, 6u, &profile);
    Check(menu.garageSubMode == GarageSubMode::LiveryColor, "Triangle -> LiveryColor");
    pad.pressed = platform::kPadTriangle;
    StepFullMenuInput(&menu, pad, 10u, events, career, 6u, &profile);
    Check(menu.garageSubMode == GarageSubMode::DriverOutfit, "Triangle -> DriverOutfit");

    // Customize Helmet, Torso, Legs, SuitColor
    pad.pressed = platform::kPadRight;
    Check(StepFullMenuInput(&menu, pad, 10u, events, career, 6u, &profile) == MenuAction::OutfitChanged &&
              menu.pilotHelmetVariant == 1u && profile.driverOutfit.helmetVariant == 1u,
          "Driver outfit helmet variant updated");
    menu.garageCursorRow = 1u;
    StepFullMenuInput(&menu, pad, 10u, events, career, 6u, &profile);
    Check(menu.pilotTorsoVariant == 1u && profile.driverOutfit.torsoVariant == 1u,
          "Driver outfit torso variant updated");
    menu.garageCursorRow = 2u;
    StepFullMenuInput(&menu, pad, 10u, events, career, 6u, &profile);
    Check(menu.pilotLegsVariant == 1u && profile.driverOutfit.legsVariant == 1u,
          "Driver outfit legs variant updated");
    menu.garageCursorRow = 3u;
    StepFullMenuInput(&menu, pad, 10u, events, career, 6u, &profile);
    Check(menu.pilotSuitColorIdx == 1u && profile.driverOutfit.suitColorIdx == 1u,
          "Driver outfit suit color updated");

    // 4. World Map: 3 hub nodes plotted, filter cycling, locked hub blocked
    std::vector<WorldMapHubNode> mapNodes;
    ComputeHubMapNodes(career, profile, &mapNodes);
    Check(mapNodes.size() == 3u && mapNodes[0].unlocked && !mapNodes[1].unlocked,
          "World Map hub nodes compute unlock gates from totalStars");
    menu.activeTab = TopMenuTab::WorldMap;
    menu.mapSelectedHubIdx = 1u; // Islands (needs 10 stars)
    pad.pressed = platform::kPadConfirm;
    Check(StepFullMenuInput(&menu, pad, 10u, events, career, 6u, &profile) == MenuAction::None,
          "World Map blocks launching locked hub");
    menu.mapSelectedHubIdx = 0u; // YellowStone (unlocked)
    pad.pressed = platform::kPadTriangle;
    StepFullMenuInput(&menu, pad, 10u, events, career, 6u, &profile);
    Check(menu.mapFilter == MapEventFilter::Career, "World Map Triangle cycles filter to Career");
    pad.pressed = platform::kPadConfirm;
    Check(StepFullMenuInput(&menu, pad, 10u, events, career, 6u, &profile) == MenuAction::LaunchEvent,
          "World Map Cross launches unlocked hub event");

    // 5. Profile screen stats & save trigger
    {
        PlayableEvent won = events[0];
        won.mode = PlayableEventMode::EmdCareerRace;
        won.isChallenge = false;
        const uint32_t fuel[3] = {300u, 200u, 100u};
        RecordRaceResult(&profile, won, true, 55.0f, CareerDifficulty::Legend, fuel); // Gold
    }
    ProfileCompletionStats pStats;
    ComputeProfileStats(career, profile, &pStats);
    Check(pStats.careerCompleted == 1u && pStats.goldCount == 1u && pStats.completionPct > 0.0f,
          "ProfileCompletionStats tracks gold medal and career progress");
    menu.activeTab = TopMenuTab::Profile;
    pad.pressed = platform::kPadConfirm;
    Check(StepFullMenuInput(&menu, pad, 10u, events, career, 6u, &profile) == MenuAction::SaveProfile &&
              menu.requestSaveProfile,
          "Profile tab triggers save request");

    // 6. Options toggles incl. KM/H vs MPH formatting
    menu.activeTab = TopMenuTab::Options;
    menu.optionsCursorRow = 0u;
    pad.pressed = platform::kPadConfirm;
    Check(StepFullMenuInput(&menu, pad, 10u, events, career, 6u, &profile) == MenuAction::OptionsChanged &&
              !menu.options.useMph && !profile.options.useMph,
          "Options toggles MPH -> KM/H");
    char spdBuf[32] = {};
    FormatSpeedDisplay(100.0f, false, spdBuf, sizeof(spdBuf));
    Check(std::strcmp(spdBuf, "100 KMH") == 0, "FormatSpeedDisplay KMH");
    FormatSpeedDisplay(100.0f, true, spdBuf, sizeof(spdBuf));
    Check(std::strcmp(spdBuf, "62 MPH") == 0, "FormatSpeedDisplay MPH");

    // 7. Race Editor custom race synthesis
    menu.activeTab = TopMenuTab::RaceEditor;
    menu.editorCursorRow = 1u;
    pad.pressed = platform::kPadRight;
    StepFullMenuInput(&menu, pad, 10u, events, career, 6u, &profile); // ruleMode advances
    pad.pressed = platform::kPadConfirm;
    Check(StepFullMenuInput(&menu, pad, 10u, events, career, 6u, &profile) == MenuAction::LaunchCustomRace,
          "Race Editor launches custom race");
    RaceCourse customCourse;
    PlayableEvent customEvent;
    Check(BuildCustomRaceCourseFromEditor(menu.editor, career, profile, &customCourse, &customEvent) &&
              customCourse.hasFinishGate && customCourse.checkpoints.size() >= 4u,
          "BuildCustomRaceCourseFromEditor synthesizes valid course & event");

    // 8. Extended 7-row Pause Menu routing
    menu.pauseOpen = false;
    pad.pressed = platform::kPadStart;
    StepPauseMenuInputExtended(&menu, pad);
    Check(menu.pauseOpen && menu.extendedPauseMode, "Extended Pause opens on Start");
    menu.pauseCursorRow = 2u; // World Map
    pad.pressed = platform::kPadConfirm;
    Check(StepPauseMenuInputExtended(&menu, pad) == PauseAction::OpenWorldMap &&
              !menu.pauseOpen && menu.activeTab == TopMenuTab::WorldMap,
          "Extended Pause routes to World Map");
    menu.pauseOpen = true;
    menu.pauseCursorRow = 3u; // Garage & Driver
    pad.pressed = platform::kPadConfirm;
    Check(StepPauseMenuInputExtended(&menu, pad) == PauseAction::OpenGarage &&
              menu.activeTab == TopMenuTab::GarageDriver,
          "Extended Pause routes to Garage & Driver");
    menu.pauseOpen = true;
    menu.pauseCursorRow = 4u; // Helicopter Teleport
    pad.pressed = platform::kPadConfirm;
    Check(StepPauseMenuInputExtended(&menu, pad) == PauseAction::TeleportToCamp &&
              menu.requestTeleportToCamp,
          "Extended Pause triggers Helicopter Teleport");

}

void TestProfileSaveV1BackwardCompatAndV2Persistence()
{
    // 1. Write a genuine legacy v1 'FSV1' save file by hand and verify LoadPlayerProfileFromFile accepts it
    const char* v1Path = fuelgx::test::TmpFile("fuel_e9c_legacy_v1.sav");
    {
        std::vector<uint8_t> buf(32u + 28u + 12u, 0u);
        uint8_t* p = buf.data() + 32u;
        const uint32_t fuel = 4200u, stars = 7u, veh = 2u, ev = 5u;
        const float dist = 1234.5f, hour = 16.0f;
        std::memcpy(p + 0, &fuel, 4);
        std::memcpy(p + 4, &stars, 4);
        std::memcpy(p + 8, &dist, 4);
        std::memcpy(p + 12, &veh, 4);
        std::memcpy(p + 16, &ev, 4);
        p[20] = 3u;
        std::memcpy(p + 24, &hour, 4);
        const uint32_t crc32_rec = 0xAABBCCDDu;
        const float best = 88.5f;
        std::memcpy(p + 28u + 0, &crc32_rec, 4);
        std::memcpy(p + 28u + 4, &best, 4);
        p[28u + 8] = 2u;
        p[28u + 9] = 1u;

        // Compute IEEE CRC32 over payload
        uint32_t crc = 0xFFFFFFFFu;
        for (size_t i = 32u; i < buf.size(); ++i)
        {
            crc ^= buf[i];
            for (int b = 0; b < 8; ++b)
                crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
        }
        crc = ~crc;

        const uint32_t magic = kProfileSaveMagic, ver = kProfileSaveVersion, recCnt = 1u, paySz = 40u;
        std::memcpy(buf.data() + 0, &magic, 4);
        std::memcpy(buf.data() + 4, &ver, 4);
        std::memcpy(buf.data() + 8, &recCnt, 4);
        std::memcpy(buf.data() + 12, &crc, 4);
        std::memcpy(buf.data() + 16, &paySz, 4);

        std::ofstream ofs(v1Path, std::ios::binary);
        ofs.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    }

    PlayerProfileSave loadedV1;
    Check(LoadPlayerProfileFromFile(v1Path, &loadedV1), "legacy FSV1 v1 save loads cleanly");
    Check(loadedV1.totalFuel == 4200u && loadedV1.totalStars == 7u && loadedV1.records.size() == 1u &&
              loadedV1.records[0].courseCrc == 0xAABBCCDDu && loadedV1.driverOutfit.helmetVariant == 0u &&
              loadedV1.options.useMph && loadedV1.options.musicChoice == MusicChoice::Original,
          "legacy v1 values preserved with safe v2 defaults");
    std::remove(v1Path);

    // 2. Round-trip v2 outfit, options, purchasedVehiclesMask, livery/color, stunt records
    const char* v2Path = fuelgx::test::TmpFile("fuel_e9c_v2.sav");
    PlayerProfileSave v2;
    v2.totalFuel = 9999u;
    v2.purchasedVehiclesMask = 0x105ULL;
    v2.driverOutfit.helmetVariant = 6u;
    v2.driverOutfit.torsoVariant = 3u;
    v2.driverOutfit.legsVariant = 2u;
    v2.driverOutfit.suitColorIdx = 5u;
    v2.options.useMph = true;
    v2.options.musicVolumePct = 40u;
    v2.options.sfxVolumePct = 70u;
    v2.options.voiceVolumePct = 30u;
    v2.options.hdrBloomEnabled = false;
    v2.options.navigator3dEnabled = false;
    v2.options.cameraDistance = CameraDistancePreset::Far;
    v2.options.showControlsCard = true;
    v2.options.musicChoice = MusicChoice::All;
    v2.options.navigatorShown = false;
    v2.selectedLiveryIdx = 4u;
    v2.selectedColorIdx = 7u;
    v2.totalStuntsCompleted = 19u;
    v2.longestJumpMeters = 62.5f;
    v2.maxAirTimeSec = 2.4f;

    Check(SavePlayerProfileToFile(v2Path, v2), "v2 save succeeds");
    PlayerProfileSave loadedV2;
    Check(LoadPlayerProfileFromFile(v2Path, &loadedV2), "v2 load succeeds");
    Check(loadedV2.purchasedVehiclesMask == 0x105ULL &&
              loadedV2.driverOutfit.helmetVariant == 6u &&
              loadedV2.driverOutfit.torsoVariant == 3u &&
              loadedV2.driverOutfit.legsVariant == 2u &&
              loadedV2.driverOutfit.suitColorIdx == 5u,
          "v2 outfit & purchased vehicles persist");
    Check(loadedV2.options.useMph && loadedV2.options.musicVolumePct == 40u &&
              loadedV2.options.sfxVolumePct == 70u && loadedV2.options.voiceVolumePct == 30u &&
              !loadedV2.options.hdrBloomEnabled && !loadedV2.options.navigator3dEnabled &&
              loadedV2.options.cameraDistance == CameraDistancePreset::Far &&
              loadedV2.options.showControlsCard &&
              loadedV2.options.musicChoice == MusicChoice::All && !loadedV2.options.navigatorShown,
          "v2 options persist");
    Check(loadedV2.selectedLiveryIdx == 4u && loadedV2.selectedColorIdx == 7u &&
              loadedV2.totalStuntsCompleted == 19u && Near(loadedV2.longestJumpMeters, 62.5f) &&
              Near(loadedV2.maxAirTimeSec, 2.4f),
          "v2 livery, color, and stunt records persist");

    // Option bit 0x10 is reserved: a save that has it set loads with everything else unchanged, and it is written as 0.
    const auto bytes = [&] {
        std::ifstream in(v2Path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    };
    const std::string written = bytes();
    std::string old = written;
    constexpr size_t kHeader = 32u, kFlags = kHeader + 28u + 12u; // ext[12]
    Check(old.size() > kFlags && (old[kFlags] & 0x10) == 0, "reserved option bit is written as 0");
    old[kFlags] = static_cast<char>(old[kFlags] | 0x10);
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = kHeader; i < old.size(); ++i)
    {
        crc ^= static_cast<uint8_t>(old[i]);
        for (int k = 0; k < 8; ++k)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
    }
    crc = ~crc;
    for (size_t i = 0u; i < 4u; ++i)
        old[12u + i] = static_cast<char>(crc >> (8u * i));
    std::ofstream(v2Path, std::ios::binary | std::ios::trunc) << old;
    PlayerProfileSave withBit;
    Check(LoadPlayerProfileFromFile(v2Path, &withBit) && SavePlayerProfileToFile(v2Path, withBit) && bytes() == written,
          "a save with the reserved bit set loads, all else unchanged");
    std::remove(v2Path);
}

void TestStageR1cCampaignSaveDiscoveryAndTrophies()
{
    // 1. 3-tier Career Difficulty -> 72 * 3 = 216 max stars!
    PlayerProfileSave camp;
    camp.totalFuel = 100u;
    PlayableEvent careerEv;
    careerEv.idName = "CR1-Yell-CP";
    careerEv.nameCrc = ConstZounaNameId("CR1-Yell-CP");
    careerEv.mode = PlayableEventMode::EmdCareerRace;
    const uint32_t fuel[3] = {700u, 500u, 300u}; // legend, expert, rookie
    Check(RewardKindOfEvent(careerEv) == RaceRewardKind::Career, "a career course pays as career");

    RaceReward r = RecordRaceResult(&camp, careerEv, false, 90.0f, CareerDifficulty::Legend, fuel);
    Check(r.stars == 0u && r.fuel == 0u && camp.totalFuel == 100u && camp.totalStars == 0u && camp.records.size() == 1u &&
              camp.records[0].medal == 0u && camp.records[0].completions == 1u && Near(camp.records[0].bestTimeSec, 90.0f),
          "a lost race pays nothing and keeps its time");
    r = RecordRaceResult(&camp, careerEv, true, 88.0f, CareerDifficulty::Rookie, fuel);
    Check(r.stars == 1u && r.fuel == 300u && r.tierBefore == 0 && r.tierAfter == 1 && r.newBest && camp.totalFuel == 400u &&
              camp.totalStars == 1u,
          "a Rookie win pays one star and the Rookie fuel");
    r = RecordRaceResult(&camp, careerEv, true, 89.0f, CareerDifficulty::Rookie, fuel);
    Check(r.stars == 0u && r.fuel == 0u && !r.newBest && camp.totalFuel == 400u && camp.totalStars == 1u,
          "a repeated win pays nothing");

    // The same after a save and a load, with a profile of its own.
    const char* path = fuelgx::test::TmpFile("fuel_race_reward_test.sav");
    Check(SavePlayerProfileToFile(path, camp), "reward profile saves");
    PlayerProfileSave again;
    Check(LoadPlayerProfileFromFile(path, &again) && again.totalFuel == 400u && again.totalStars == 1u &&
              again.records.size() == 1u && again.records[0].careerStarsEarned == 1u,
          "stars, fuel and the won flags load back");
    r = RecordRaceResult(&again, careerEv, true, 87.0f, CareerDifficulty::Rookie, fuel);
    Check(r.stars == 0u && r.fuel == 0u && again.totalFuel == 400u, "a win already saved pays nothing");
    r = RecordRaceResult(&again, careerEv, true, 85.0f, CareerDifficulty::Legend, fuel);
    Check(r.stars == 2u && r.fuel == 1200u && r.tierBefore == 1 && r.tierAfter == 3 && again.totalFuel == 1600u &&
              again.totalStars == 3u,
          "a Legend win pays Legend and Expert, not Rookie again");
    r = RecordRaceResult(&again, careerEv, true, 95.0f, CareerDifficulty::Experienced, fuel);
    Check(r.stars == 0u && r.fuel == 0u && again.totalStars == 3u && again.records[0].medal == 3u,
          "a lower difficulty after Legend pays nothing");
    Check(SavePlayerProfileToFile(path, again) && LoadPlayerProfileFromFile(path, &camp) && camp.totalFuel == 1600u &&
              camp.totalStars == 3u && camp.records[0].careerStarsEarned == 3u,
          "the upgrade loads back");
    std::remove(path);

    PlayerProfileSave fresh;
    r = RecordRaceResult(&fresh, careerEv, true, 80.0f, CareerDifficulty::Legend, fuel);
    Check(r.stars == 3u && r.fuel == 1500u, "a first win on Legend pays all three");
    fresh.totalFuel = 99999000u;
    PlayableEvent other = careerEv;
    other.nameCrc = ConstZounaNameId("CR2");
    r = RecordRaceResult(&fresh, other, true, 80.0f, CareerDifficulty::Legend, fuel);
    Check(r.fuel == 999u && fresh.totalFuel == 99999999u, "fuel stops at 99999999");

    // 72 distinct career races beaten on Legend == 216 Stars exact!
    PlayerProfileSave full;
    for (int i = 0; i < 72; ++i)
    {
        PlayableEvent e = careerEv;
        e.idName = "CR_" + std::to_string(i);
        e.nameCrc = ConstZounaNameId(e.idName.c_str());
        RecordRaceResult(&full, e, true, 60.0f, CareerDifficulty::Legend, fuel);
    }
    Check(full.totalStars == kMaxCareerStars && kMaxCareerStars == 216u,
          "72 Legend victories == 216 max stars");

    // A challenge: the first fuel amount once, no stars.
    PlayableEvent chalEv;
    chalEv.idName = "CH_1";
    chalEv.nameCrc = ConstZounaNameId("CH_1");
    chalEv.mode = PlayableEventMode::EmdChallengeRace;
    chalEv.isChallenge = true;
    chalEv.sourceCourseIndex = 0;
    camp.records.resize(1u);
    r = RecordRaceResult(&camp, chalEv, false, 50.0f, CareerDifficulty::Legend, fuel);
    Check(r.fuel == 0u && r.stars == 0u, "a lost challenge pays nothing");
    r = RecordRaceResult(&camp, chalEv, true, 45.0f, CareerDifficulty::Legend, fuel);
    Check(r.fuel == 700u && r.stars == 0u && r.tierBefore == 0 && r.tierAfter == 3 && camp.totalStars == 3u &&
              camp.totalFuel == 2300u,
          "a challenge win pays its fuel without stars");
    r = RecordRaceResult(&camp, chalEv, true, 44.0f, CareerDifficulty::Legend, fuel);
    Check(r.fuel == 0u && r.tierBefore == 3 && camp.totalFuel == 2300u, "a challenge pays once");

    // An edited race pays nothing.
    PlayableEvent edited = chalEv;
    edited.nameCrc = ConstZounaNameId("EDITED");
    edited.sourceCourseIndex = -1;
    r = RecordRaceResult(&camp, edited, true, 45.0f, CareerDifficulty::Legend, fuel);
    Check(RewardKindOfEvent(edited) == RaceRewardKind::None && r.fuel == 0u && r.stars == 0u && camp.totalFuel == 2300u &&
              camp.totalStars == 3u,
          "an edited race pays nothing");

    // 2. v3 save round-trip (128-bit vehicle ownership + discovery bitmasks + 42 trophies)
    PlayerProfileSave v3;
    v3.SetVehicleOwned(0u, true);
    v3.SetVehicleOwned(70u, true);
    v3.SetVehicleOwned(127u, true);
    v3.MarkHubVisited(18u);
    v3.MarkHeliportDiscovered(189u);
    v3.MarkVistaDiscovered(94u);
    v3.MarkLiveryDiscovered(226u);
    v3.MarkRadarDiscovered(56u);
    v3.MarkMaverickDiscovered(14u);
    v3.UnlockTrophy(1u);
    v3.UnlockTrophy(42u);
    v3.records = camp.records;
    RecomputeTotalStars(&v3);

    const char* v3Path = fuelgx::test::TmpFile("fuel_r1c_v3.sav");
    Check(SavePlayerProfileToFile(v3Path, v3), "v3 save succeeds");
    PlayerProfileSave loadedV3;
    Check(LoadPlayerProfileFromFile(v3Path, &loadedV3), "v3 load succeeds");
    Check(loadedV3.IsVehicleOwned(0u) && loadedV3.IsVehicleOwned(70u) && loadedV3.IsVehicleOwned(127u) &&
              !loadedV3.IsVehicleOwned(71u),
          "v3 128-bit vehicle ownership round-trips");
    Check(loadedV3.IsHubVisited(18u) && loadedV3.IsHeliportDiscovered(189u) &&
              loadedV3.IsVistaDiscovered(94u) && loadedV3.IsLiveryDiscovered(226u) &&
              loadedV3.IsRadarDiscovered(56u) && loadedV3.IsMaverickDiscovered(14u) &&
              loadedV3.IsTrophyUnlocked(1u) && loadedV3.IsTrophyUnlocked(42u) &&
              loadedV3.totalStars == 3u,
          "v3 discovery bitmasks, trophies & careerStarsEarned round-trip");
    std::remove(v3Path);

    // 3. Free-Roam POI proximity discovery & offline trophy evaluation
    CareerCatalog cat;
    const char* miniTsc =
        "SetHubTargetInfos \"YellowStone\" 0 1071 1 0 \"NONE\"\n"
        "AddVehicleLivery MESH_ID_BUGGY_OFF_3 2 \"YellowStone\" 3000 POI NONE 500 500\n";
    ParseHubInfosFromTscText(miniTsc, std::strlen(miniTsc), &cat);
    const char* miniPoi =
        "AddTypePointOfInterest \"Teleport\" 1 100 100 \"YS_TP1\" \"YellowStone\"\n"
        "AddTypePointOfInterest \"VP\" 2 300 300 \"YS_VP1\" \"YellowStone\"\n";
    ParsePoiFromTscText(miniPoi, std::strlen(miniPoi), &cat);
    const char* miniTrophy =
        "AddNewTROPHY 3 Bronze 20 Show TRUE TRUE\n"
        "AddConditionTROPHY 3 FIND Vistapoint \"1\" \"NONE\"\n"
        "AddNewTROPHY 42 Silver 30 Show FALSE TRUE\n"
        "AddConditionTROPHY 42 WON RACE_ONLINE \"30\" \"NONE\"\n";
    ParseTrophiesFromTscText(miniTrophy, std::strlen(miniTrophy), &cat);

    PlayerProfileSave disc;
    disc.MarkVistaDiscovered(0u);
    Check(EvaluateOfflineTrophies(cat, &disc) == 1u && disc.IsTrophyUnlocked(3u) && !disc.IsTrophyUnlocked(42u),
          "offline trophy unlocked & online trophy skipped");

    // The other conditions, each from the line Trophy.tsc has for it.
    {
        CareerCatalog c;
        const char* text = "AddNewTROPHY 5 Bronze 15 Show TRUE TRUE\nAddConditionTROPHY 5 CREATE Race \"1\" \"NONE\"\n"
                           "AddNewTROPHY 7 Bronze 15 Show TRUE TRUE\nAddConditionTROPHY 7 WON racegold \"CR9\" \"NONE\"\n"
                           "AddNewTROPHY 10 Bronze 15 Show TRUE TRUE\nAddConditionTROPHY 10 OWN ALL_TYPE_VEHICLE \"none\" \"NONE\"\n"
                           "AddNewTROPHY 29 Bronze 15 Show TRUE TRUE\nAddConditionTROPHY 29 FIND fuel \"1\" \"NONE\"\n"
                           "AddNewTROPHY 35 Bronze 15 Show TRUE TRUE\nAddConditionTROPHY 35 JUMP none \"80\" \"NONE\"\n"
                           "AddNewTROPHY 36 Bronze 15 Hide TRUE TRUE\nAddConditionTROPHY 36 GOTO Hub \"A\" \"B\"\n"
                           "AddNewTROPHY 37 Silver 30 Show TRUE TRUE\nAddConditionTROPHY 37 WON CAREER_NO_CRASH \"none\" \"NONE\"\n"
                           "AddNewTROPHY 38 Bronze 15 Hide TRUE TRUE\nAddConditionTROPHY 38 WON CAREER_NO_GPS \"none\" \"NONE\"\n"
                           "AddNewTROPHY 39 Bronze 15 Hide TRUE TRUE\nAddConditionTROPHY 39 FALL none \"150\" \"NONE\"\n"
                           "AddNewTROPHY 41 Bronze 15 Hide TRUE TRUE\nAddConditionTROPHY 41 USE HELIPORT \"100\" \"NONE\"\n";
        Check(ParseTrophiesFromTscText(text, std::strlen(text), &c) == 10u, "ten trophy lines");
        for (uint32_t i = 0u; i < 2u; ++i)
        {
            HubInfo h;
            h.name = i ? "B" : "A";
            h.nameCrc = ConstZounaNameId(h.name.c_str());
            h.index = i;
            h.campPos = {1000.0f * static_cast<float>(i), 0.0f, 0.0f};
            h.hasCampPos = true;
            c.hubs.push_back(h);
        }
        CareerRaceInfo race;
        race.raceName = "CR9";
        race.raceNameCrc = 9u;
        c.careerRaces.push_back(race);

        PlayerProfileSave p;
        TrophyFacts none;
        Check(EvaluateOfflineTrophies(c, &p, none) == 0u, "a new game has earned nothing");

        TrophyFacts f;
        f.vehicleTypesAll = 0x3Fu;
        f.vehicleTypes = 0x1Fu;
        Check(EvaluateOfflineTrophies(c, &p, f) == 0u, "one type is missing");
        f.vehicleTypes = 0x3Fu;
        std::vector<uint32_t> won;
        Check(EvaluateOfflineTrophies(c, &p, f, &won) == 1u && won.size() == 1u && won[0] == 10u, "a vehicle of each type");

        f = TrophyFacts();
        f.wonWithoutCrash = true;
        Check(EvaluateOfflineTrophies(c, &p, f) == 1u && p.IsTrophyUnlocked(37u) && !p.IsTrophyUnlocked(38u), "no wreck");
        f = TrophyFacts();
        f.wonWithoutGps = true;
        Check(EvaluateOfflineTrophies(c, &p, f) == 1u && p.IsTrophyUnlocked(38u), "no GPS");
        f = TrophyFacts();
        f.fallMeters = 149.0f;
        Check(EvaluateOfflineTrophies(c, &p, f) == 0u, "149 m are not 150");
        f.fallMeters = 151.0f;
        Check(EvaluateOfflineTrophies(c, &p, f) == 1u && p.IsTrophyUnlocked(39u), "fall");

        p.stats.heliportUses = 99u;
        p.longestJumpMeters = 79.0f;
        Check(EvaluateOfflineTrophies(c, &p) == 0u, "99 flights, 79 m");
        p.stats.heliportUses = 100u;
        p.longestJumpMeters = 80.0f;
        Check(EvaluateOfflineTrophies(c, &p) == 2u && p.IsTrophyUnlocked(35u) && p.IsTrophyUnlocked(41u), "flights and jump");

        CourseRecordSave rec;
        rec.courseCrc = 9u;
        rec.careerStarsEarned = 2u;
        p.records.push_back(rec);
        Check(EvaluateOfflineTrophies(c, &p) == 0u, "two stars are not gold");
        p.records.back().careerStarsEarned = 3u;
        p.fuelDrumsCollected = 1u;
        Check(EvaluateOfflineTrophies(c, &p) == 2u && p.IsTrophyUnlocked(7u) && p.IsTrophyUnlocked(29u), "gold and fuel");

        CustomRaceSlotSave slot;
        slot.used = true;
        slot.checkpointCount = 2u;
        p.SaveCustomRaceSlot(0u, slot);
        Check(EvaluateOfflineTrophies(c, &p) == 1u && p.IsTrophyUnlocked(5u), "a race was made");

        // The watcher: camp A, a ride to camp B; then the same with a teleport between.
        const auto ride = [&c](TrophyWatch& w, float from, float to, TrophyFacts* out) {
            bool got = false;
            for (float x = from; x <= to; x += 20.0f)
            {
                TrophyFacts step;
                w.Step(c, {x, 0.0f, 0.0f}, false, 0u, true, 0u, &step);
                if (step.tripFromHub >= 0)
                    *out = step, got = true;
            }
            return got;
        };
        TrophyWatch w;
        TrophyFacts trip;
        Check(ride(w, 0.0f, 1000.0f, &trip) && trip.tripFromHub == 0 && trip.tripToHub == 1, "rode from A to B");
        Check(EvaluateOfflineTrophies(c, &p, trip) == 1u && p.IsTrophyUnlocked(36u), "camp to camp");
        TrophyWatch jumped;
        TrophyFacts step;
        jumped.Step(c, {0.0f, 0.0f, 0.0f}, false, 0u, true, 0u, &step);
        jumped.Step(c, {600.0f, 0.0f, 0.0f}, false, 0u, true, 0u, &step);
        TrophyFacts other;
        Check(!ride(jumped, 600.0f, 1000.0f, &other), "a flight on the way ends the trip");

        {
            // Driving into a camp's ring, here a square of 20 m at 40 m from where one arrives.
            CareerCatalog camps = c;
            camps.hubs[1].index = 7u; // the answer is the place in the list
            const int32_t b = 1;
            for (HubInfo& h : camps.hubs)
                h.campRing.clear();
            SetHubCampRing(&camps, camps.hubs[1].name.c_str(),
                           {{30.0f, 7.0f, -10.0f}, {50.0f, 7.0f, -10.0f}, {50.0f, 7.0f, 10.0f}, {30.0f, 7.0f, 10.0f}});
            int32_t inside = kCampUnknown;
            const auto at = [&](float x, float y = 0.0f) { return CampEntered(camps, {x, y, 0.0f}, &inside); };
            Check(at(40.0f) == -1 && inside == b, "put into the ring: only noted");
            Check(at(40.0f) == -1 && at(29.0f) == -1 && inside == -1, "standing there, and out");
            Check(at(31.0f) == b, "driving in");
            Check(at(45.0f) == -1 && at(49.0f) == -1, "once, not while inside");
            Check(at(55.0f) == -1 && at(45.0f) == b, "again after leaving");
            Check(at(0.0f) == -1 && at(40.0f, 200.0f) == -1, "not from high above");
            inside = kCampUnknown;
            Check(at(0.0f) == -1 && at(40.0f) == b, "from where one arrives");
        }

        TrophyWatch fall;
        fall.Step(c, {5000.0f, 200.0f, 0.0f}, false, 0u, true, 0u, &step);
        for (float y = 200.0f; y > 0.0f; y -= 10.0f)
            fall.Step(c, {5000.0f, y, 0.0f}, true, 0u, true, 0u, &step);
        Check(fall.Step(c, {5000.0f, 0.0f, 0.0f}, false, 0u, true, 0u, &step) && Near(step.fallMeters, 200.0f), "a fall of 200 m");
        fall.Step(c, {5000.0f, 200.0f, 0.0f}, true, 0u, true, 0u, &step);
        fall.Step(c, {5000.0f, 0.0f, 0.0f}, false, 0u, true, 0u, &step);
        Check(Near(step.fallMeters, 0.0f), "put back on the ground is no fall");
    }

    // 4. Text measurement ignores Zouna inline control codes
    Check(Near(MeasureTextWidthPx(nullptr, "\xB5" "^940FUEL"), 32.0f),
          "MeasureTextWidthPx strips 0xB5 and ^rgb tags");

    // 5. WorldMap GPS pin + difficulty cycle via StepFullMenuInput
    IngameMenuState menu;
    menu.activeTab = TopMenuTab::WorldMap;
    std::vector<PlayableEvent> evs;
    evs.push_back(careerEv);
    platform::PadState pad;
    pad.pressed = platform::kPadSelect;
    Check(StepFullMenuInput(&menu, pad, 10u, evs, cat, 4u, &disc) == MenuAction::SelectionChanged &&
              menu.selectedDifficulty == CareerDifficulty::Experienced,
          "WorldMap Select cycles difficulty Rookie -> Experienced");
    pad.pressed = platform::kPadSquare;
    Check(StepFullMenuInput(&menu, pad, 10u, evs, cat, 4u, &disc) == MenuAction::SetGpsPin && menu.gpsPinActive,
          "WorldMap Square sets Free-Roam GPS pin");
}

void TestStageR2bV4SaveEditorAndPopups()
{
    // 1. 'FSV1' v3 -> v4 migration: construct a genuine synthetic v3 binary buffer and load into v4 profile
    const char* v3Path = fuelgx::test::TmpFile("fuel_r2b_legacy_v3.sav");
    {
        constexpr uint32_t kHdr = 32u, kV1 = 28u, kV2 = 40u, kV3 = 104u, kFixedV3 = kV1 + kV2 + kV3, kRec = 12u;
        const uint32_t paySz = kFixedV3 + kRec;
        std::vector<uint8_t> buf(kHdr + paySz, 0u);
        uint8_t* p = buf.data() + kHdr;

        // v1 fields
        const uint32_t fuel = 8123u, stars = 3u, veh = 4u, ev = 9u;
        const float dist = 9876.5f, hour = 14.5f;
        std::memcpy(p + 0, &fuel, 4);
        std::memcpy(p + 4, &stars, 4);
        std::memcpy(p + 8, &dist, 4);
        std::memcpy(p + 12, &veh, 4);
        std::memcpy(p + 16, &ev, 4);
        p[20] = 2u;
        std::memcpy(p + 24, &hour, 4);

        // v2 fields
        uint8_t* ext2 = p + kV1;
        const uint64_t ownedLo = 0x55ULL;
        std::memcpy(ext2 + 0, &ownedLo, 8);
        ext2[8] = 4u; ext2[9] = 2u; ext2[10] = 1u; ext2[11] = 3u;
        ext2[12] = 0x07u; // useMph + hdrBloom + nav3d
        ext2[13] = 55u; ext2[14] = 65u; ext2[15] = 75u; ext2[16] = 2u;

        // v3 fields
        uint8_t* ext3 = p + kV1 + kV2;
        const uint64_t ownedHi = 0xAAULL;
        const uint32_t hubs = 0x1Fu, mavs = 0x03u;
        const uint64_t heli0 = 0x11ULL, vista0 = 0x22ULL, liv0 = 0x33ULL, radar = 0x44ULL, troph = 0x66ULL;
        std::memcpy(ext3 + 0, &ownedHi, 8);
        std::memcpy(ext3 + 8, &hubs, 4);
        std::memcpy(ext3 + 12, &heli0, 8);
        std::memcpy(ext3 + 36, &vista0, 8);
        std::memcpy(ext3 + 52, &liv0, 8);
        std::memcpy(ext3 + 84, &radar, 8);
        std::memcpy(ext3 + 92, &mavs, 4);
        std::memcpy(ext3 + 96, &troph, 8);

        // 1 CourseRecordSave
        uint8_t* rp = p + kFixedV3;
        const uint32_t crcRec = 0x13579BDFu;
        const float bestSec = 71.25f;
        std::memcpy(rp + 0, &crcRec, 4);
        std::memcpy(rp + 4, &bestSec, 4);
        rp[8] = 3u; rp[9] = 4u; rp[10] = 3u; rp[11] = 0u;

        // IEEE CRC32 over payload
        uint32_t crc = 0xFFFFFFFFu;
        for (size_t i = kHdr; i < buf.size(); ++i)
        {
            crc ^= buf[i];
            for (int b = 0; b < 8; ++b)
                crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
        }
        crc = ~crc;

        const uint32_t magic = kProfileSaveMagic, ver = kProfileSaveVersionV3, recCnt = 1u;
        std::memcpy(buf.data() + 0, &magic, 4);
        std::memcpy(buf.data() + 4, &ver, 4);
        std::memcpy(buf.data() + 8, &recCnt, 4);
        std::memcpy(buf.data() + 12, &crc, 4);
        std::memcpy(buf.data() + 16, &paySz, 4);

        std::ofstream ofs(v3Path, std::ios::binary);
        ofs.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    }

    PlayerProfileSave migrated;
    Check(LoadPlayerProfileFromFile(v3Path, &migrated), "v3 -> v4 save migration loads cleanly");
    Check(migrated.totalFuel == 8123u && migrated.totalStars == 3u && Near(migrated.totalDistanceMeters, 9876.5f) &&
              migrated.selectedVehicleIdx == 4u && migrated.selectedEventIdx == 9u && migrated.selectedWeatherIdx == 2u,
          "v3 -> v4 preserves v1 fields");
    Check(migrated.purchasedVehiclesMask == 0x55ULL && migrated.driverOutfit.helmetVariant == 4u &&
              migrated.options.useMph && migrated.options.musicVolumePct == 55u &&
              migrated.options.cameraDistance == CameraDistancePreset::Far,
          "v3 -> v4 preserves v2 fields");
    Check(migrated.ownedVehiclesMaskHi == 0xAAULL && migrated.visitedHubsMask == 0x1Fu &&
              migrated.discoveredHeliportsMask[0] == 0x11ULL && migrated.discoveredVistasMask[0] == 0x22ULL &&
              migrated.discoveredLiveriesMask[0] == 0x33ULL && migrated.discoveredRadarsMask == 0x44ULL &&
              migrated.discoveredMavericksMask == 0x03u && migrated.unlockedTrophiesMask == 0x66ULL &&
              migrated.records.size() == 1u && migrated.records[0].careerStarsEarned == 3u,
          "v3 -> v4 preserves all v3 fields & careerStarsEarned");
    Check(migrated.fuelDrumsCollected == 0u && migrated.CountSavedCustomRaces() == 0u &&
              migrated.FindFirstFreeCustomRaceSlot() == 0,
          "v3 -> v4 has no fuel drums and all 10 custom race slots");
    std::remove(v3Path);

    // 2. 'FSV1' v4 full round-trip with 10 custom races + fuel drums + IEEE CRC32 corruption rejection
    PlayerProfileSave v4;
    v4.totalFuel = 25000u;
    v4.fuelDrumsCollected = 1234u; // more than the 256 bits of old saves could hold

    for (uint32_t s = 0u; s < kMaxSavedCustomRaces; ++s)
    {
        CustomRaceSlotSave slot;
        slot.zoneIdx = static_cast<uint8_t>(s % 19u);
        slot.ruleMode = static_cast<uint8_t>(s % 8u);
        slot.aiCount = static_cast<uint8_t>(s % 8u);
        slot.weatherIdx = static_cast<uint8_t>(s % 6u);
        slot.hourOfDay = static_cast<uint8_t>((s * 2u) % 24u);
        slot.lapCount = static_cast<uint8_t>((s % 5u) + 1u);
        slot.checkpointCount = static_cast<uint8_t>(kMaxCustomRaceWaypoints - s); // 23..32
        for (uint32_t w = 0u; w < slot.checkpointCount; ++w)
        {
            slot.waypointsXZ[w][0] = static_cast<float>(s * 1000u + w * 40u);
            slot.waypointsXZ[w][1] = static_cast<float>(-static_cast<int32_t>(s * 500u) + static_cast<int32_t>(w * 25u));
        }
        std::snprintf(slot.name, sizeof(slot.name), "EDITED RACE %02u", static_cast<unsigned>(s + 1u));
        Check(v4.SaveCustomRaceSlot(s, slot), "SaveCustomRaceSlot succeeds for slot 0..9");
    }
    Check(!v4.SaveCustomRaceSlot(10u, CustomRaceSlotSave()), "SaveCustomRaceSlot rejects out-of-range slot 10");
    {
        PlayerProfileSave p = v4;
        p.customRaces[1].ruleMode = static_cast<uint8_t>(ChallengeRuleMode::CircuitRace);
        MenuEditorData editor;
        FillEditorRaces(p, &editor);
        Check(editor.races[1].used && editor.races[1].loop && editor.races[1].points.size() == p.customRaces[1].checkpointCount,
              "a saved race comes into the editor with its points");
        EditorRaceInfo edited = editor.races[1];
        edited.points = {{1.0f, 2.0f}, {3.0f, 4.0f}};
        Check(StoreEditedRace(edited, 1u, CareerCatalog(), &p) && p.customRaces[1].checkpointCount == 2u &&
                  p.customRaces[1].lapCount == v4.customRaces[1].lapCount && p.customRaces[1].aiCount == v4.customRaces[1].aiCount &&
                  p.customRaces[1].ruleMode == static_cast<uint8_t>(ChallengeRuleMode::CircuitRace),
              "an edited race keeps what the pages do not show");
        p.DeleteCustomRaceSlot(3u);
        Check(StoreEditedRace(edited, 3u, CareerCatalog(), &p) && p.customRaces[3].aiCount == 5u &&
                  p.customRaces[3].ruleMode == static_cast<uint8_t>(ChallengeRuleMode::CareerCheckpoint),
              "a new race is a run with five opponents");
        edited.points.resize(1u);
        Check(!StoreEditedRace(edited, 3u, CareerCatalog(), &p), "one point is no race");
    }
    Check(v4.CountSavedCustomRaces() == 10u && v4.FindFirstFreeCustomRaceSlot() == -1,
          "10 saved custom races fill all slots (TT 5955)");

    const char* v4Path = fuelgx::test::TmpFile("fuel_r2b_v4.sav");
    Check(SavePlayerProfileToFile(v4Path, v4), "v4 save succeeds");
    PlayerProfileSave loadedV4;
    Check(LoadPlayerProfileFromFile(v4Path, &loadedV4), "v4 load succeeds");
    Check(loadedV4.fuelDrumsCollected == 1234u, "the count of the fuel drums round-trips");
    {
        // An old save has a bit for each place instead of the count: the page goes on from as many
        std::string bytes;
        Check(ReadDiskFile(v4Path, &bytes), "the save on the disk");
        const size_t at = bytes.find("FUELDRUM");
        Check(at != std::string::npos, "the mark of the count");
        if (at != std::string::npos)
        {
            const uint64_t bits[4] = {0x8000000000000001u, 0x8000000000000001u, uint64_t{1} << 63, uint64_t{1} << 63};
            std::memcpy(&bytes[at], bits, sizeof(bits));
            uint32_t crc = 0xFFFFFFFFu;
            for (size_t i = 32u; i < bytes.size(); ++i)
            {
                crc ^= static_cast<uint8_t>(bytes[i]);
                for (int b = 0; b < 8; ++b)
                    crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
            }
            crc = ~crc;
            std::memcpy(&bytes[12], &crc, 4);
            const char* oldPath = fuelgx::test::TmpFile("fuel_r2b_old_drums.sav");
            std::ofstream(oldPath, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            PlayerProfileSave old, again;
            Check(LoadPlayerProfileFromFile(oldPath, &old) && old.fuelDrumsCollected == 6u, "six drums of an old save");
            old.fuelDrumsCollected += 4u;
            Check(SavePlayerProfileToFile(oldPath, old) && LoadPlayerProfileFromFile(oldPath, &again) && again.fuelDrumsCollected == 10u,
                  "and a group more");
            std::remove(oldPath);
        }
    }
    Check(loadedV4.CountSavedCustomRaces() == 10u, "v4 all 10 custom race slots persist");
    bool allSlotsMatch = true;
    for (uint32_t s = 0u; s < kMaxSavedCustomRaces; ++s)
    {
        const CustomRaceSlotSave& a = v4.customRaces[s];
        const CustomRaceSlotSave& b = loadedV4.customRaces[s];
        if (a.used != b.used || a.zoneIdx != b.zoneIdx || a.ruleMode != b.ruleMode ||
            a.aiCount != b.aiCount || a.weatherIdx != b.weatherIdx || a.hourOfDay != b.hourOfDay ||
            a.lapCount != b.lapCount || a.checkpointCount != b.checkpointCount ||
            std::strcmp(a.name, b.name) != 0)
        {
            allSlotsMatch = false;
            break;
        }
        for (uint32_t w = 0u; w < a.checkpointCount; ++w)
        {
            if (!Near(a.waypointsXZ[w][0], b.waypointsXZ[w][0]) || !Near(a.waypointsXZ[w][1], b.waypointsXZ[w][1]))
                allSlotsMatch = false;
        }
    }
    Check(allSlotsMatch, "v4 all 10 custom race slot fields & waypoints round-trip identically");

    // Corrupt a byte inside custom race slot payload & verify IEEE CRC32 rejection
    {
        std::fstream fs(v4Path, std::ios::in | std::ios::out | std::ios::binary);
        fs.seekg(32 + 28 + 40 + 104 + 64);
        char b = 0;
        fs.get(b);
        b ^= 0x3Cu;
        fs.seekp(32 + 28 + 40 + 104 + 64);
        fs.put(b);
        fs.flush();
    }
    PlayerProfileSave sentinel;
    sentinel.totalFuel = 4321u;
    Check(!LoadPlayerProfileFromFile(v4Path, &sentinel) && sentinel.totalFuel == 4321u,
          "v4 corruption rejected without overwriting output");
    std::remove(v4Path);

    // 3. TT 5955 10-slot cap enforcement + Create/Delete via StepFullMenuInput
    CareerCatalog cat;
    std::vector<PlayableEvent> evs;
    IngameMenuState menu;
    menu.activeTab = TopMenuTab::RaceEditor;
    menu.editorCursorRow = 7u; // CREATE RACE
    platform::PadState pad;
    pad.pressed = platform::kPadConfirm;
    Check(StepFullMenuInput(&menu, pad, 10u, evs, cat, 4u, &loadedV4) == MenuAction::None &&
              menu.editor.maxSlotsReachedNoticeTimer > 0.0f,
          "CREATE RACE when 10/10 slots used surfaces TT 5955 cap notice");
    menu.editor.activeSlot = 4u;
    menu.editorCursorRow = 9u; // DELETE RACE
    pad.pressed = platform::kPadConfirm;
    Check(StepFullMenuInput(&menu, pad, 10u, evs, cat, 4u, &loadedV4) == MenuAction::SaveProfile &&
              loadedV4.CountSavedCustomRaces() == 9u && loadedV4.FindFirstFreeCustomRaceSlot() == 4,
          "DELETE RACE frees slot 4");
    menu.editorCursorRow = 7u; // CREATE RACE now succeeds in slot 4
    pad.pressed = platform::kPadConfirm;
    Check(StepFullMenuInput(&menu, pad, 10u, evs, cat, 4u, &loadedV4) == MenuAction::SaveProfile &&
              loadedV4.CountSavedCustomRaces() == 10u && menu.editor.activeSlot == 4u,
          "CREATE RACE claims freed slot 4");

    // 4. 2D Map Waypoint Placement Mode via StepFullMenuInput (Square -> pan -> add -> undo -> zoom -> Circle save)
    menu.editor.checkpointCount = 0u;
    pad.pressed = platform::kPadSquare;
    StepFullMenuInput(&menu, pad, 10u, evs, cat, 4u, &loadedV4);
    Check(menu.editor.editorMapPlacementActive, "Square enters 2D map waypoint placement mode");
    const float z0 = menu.editor.mapZoom;
    pad.pressed = platform::kPadR1;
    StepFullMenuInput(&menu, pad, 10u, evs, cat, 4u, &loadedV4);
    Check(menu.activeTab == TopMenuTab::RaceEditor && menu.editor.mapZoom > z0,
          "R1 zooms map in without switching tabs");
    pad.pressed = platform::kPadL1;
    StepFullMenuInput(&menu, pad, 10u, evs, cat, 4u, &loadedV4);
    Check(Near(menu.editor.mapZoom, z0, 1e-2f), "L1 zooms map back out");
    pad.pressed = platform::kPadConfirm;
    StepFullMenuInput(&menu, pad, 10u, evs, cat, 4u, &loadedV4);
    pad.pressed = platform::kPadRight;
    StepFullMenuInput(&menu, pad, 10u, evs, cat, 4u, &loadedV4);
    pad.pressed = platform::kPadConfirm;
    StepFullMenuInput(&menu, pad, 10u, evs, cat, 4u, &loadedV4);
    pad.pressed = platform::kPadUp;
    StepFullMenuInput(&menu, pad, 10u, evs, cat, 4u, &loadedV4);
    pad.pressed = platform::kPadConfirm;
    StepFullMenuInput(&menu, pad, 10u, evs, cat, 4u, &loadedV4);
    Check(menu.editor.checkpointCount == 3u, "Map Cross added 3 waypoints");
    pad.pressed = platform::kPadTriangle;
    StepFullMenuInput(&menu, pad, 10u, evs, cat, 4u, &loadedV4);
    Check(menu.editor.checkpointCount == 2u, "Map Triangle undid last waypoint");
    pad.pressed = platform::kPadBack; // Circle SAVE & BACK
    Check(StepFullMenuInput(&menu, pad, 10u, evs, cat, 4u, &loadedV4) == MenuAction::SaveProfile &&
              !menu.editor.editorMapPlacementActive &&
              loadedV4.customRaces[menu.editor.activeSlot].checkpointCount == 2u,
          "Map Circle saves slot to profile and exits map mode");

    // 5. Live Free-Roam Physical Checkpoint Drop API (18m min spacing, <=16 cap, undo, finalize)
    CustomRaceEditorState frEd;
    PlayerProfileSave frProf;
    Check(BeginFreeRoamEditorPlacement(frEd, 2, {0.0f, 5.0f, 0.0f}) &&
              frEd.freeRoamPlacement.active && frEd.checkpointCount == 0u,
          "BeginFreeRoamEditorPlacement activates slot 2");
    Check(DropFreeRoamEditorCheckpoint(frEd, {0.0f, 5.0f, 0.0f}) && frEd.checkpointCount == 1u,
          "First free-roam checkpoint dropped");
    Check(!DropFreeRoamEditorCheckpoint(frEd, {10.0f, 5.0f, 5.0f}) && frEd.checkpointCount == 1u,
          "Free-roam checkpoint < 18m from previous point rejected");
    Check(!FinalizeFreeRoamEditorToProfile(frEd, frProf),
          "Finalize rejects < 2 checkpoints");
    Check(DropFreeRoamEditorCheckpoint(frEd, {0.0f, 5.0f, 100.0f}) && frEd.checkpointCount == 2u,
          "Second checkpoint >= 18m accepted");
    Check(UndoFreeRoamEditorCheckpoint(frEd) && frEd.checkpointCount == 1u,
          "UndoFreeRoamEditorCheckpoint removes last point");
    Check(!DropFreeRoamEditorCheckpoint(frEd, {5.0f, 5.0f, 5.0f}),
          "After undo, spacing check uses restored previous waypoint");
    for (uint32_t i = 1u; i < kMaxCustomRaceWaypoints; ++i)
        Check(DropFreeRoamEditorCheckpoint(frEd, {static_cast<float>(i * 30u), 5.0f, 0.0f}),
              "Drop checkpoint up to the cap");
    Check(!DropFreeRoamEditorCheckpoint(frEd, {900.0f, 5.0f, 0.0f}) &&
              frEd.checkpointCount == kMaxCustomRaceWaypoints,
          "the checkpoint beyond the cap is rejected");
    Check(FinalizeFreeRoamEditorToProfile(frEd, frProf) && frProf.customRaces[2].used == 1u &&
              frProf.customRaces[2].checkpointCount == kMaxCustomRaceWaypoints,
          "FinalizeFreeRoamEditorToProfile saves a full race into slot 2");

    // 6. BuildCustomRaceCourseFromEditor & BuildCustomRaceCourseFromProfileSlot exact waypoint generation
    CustomRaceEditorState circEd;
    circEd.ruleMode = ChallengeRuleMode::CircuitRace;
    circEd.lapCount = 2u;
    std::snprintf(circEd.raceName, sizeof(circEd.raceName), "MY CIRCUIT");
    AddEditorWaypointXZ(&circEd, 0.0f, 0.0f);
    AddEditorWaypointXZ(&circEd, 0.0f, 200.0f);
    AddEditorWaypointXZ(&circEd, 200.0f, 200.0f);
    AddEditorWaypointXZ(&circEd, 200.0f, 0.0f);
    auto hCb = [](float x, float z, void*) -> float { return 20.0f + x * 0.05f + z * 0.02f; };
    RaceCourse builtCirc;
    PlayableEvent builtEv;
    Check(BuildCustomRaceCourseFromEditor(circEd, cat, frProf, &builtCirc, &builtEv, hCb, nullptr),
          "BuildCustomRaceCourseFromEditor exact circuit build succeeds");
    Check(builtCirc.isCircuit && builtCirc.lapCount == 2u && builtCirc.checkpoints.size() == 3u &&
              builtCirc.hasFinishGate && builtCirc.GatesPerLap() == 4u,
          "Exact circuit gate counts match 4 waypoints");
    Check(Near(builtCirc.checkpoints[0].center.x, 0.0f) &&
              Near(builtCirc.checkpoints[0].center.z, 200.0f) &&
              Near(builtCirc.checkpoints[0].center.y, hCb(0.0f, 200.0f, nullptr)) &&
              Near(builtCirc.checkpoints[0].headingYawRad, std::atan2(200.0f, 0.0f)),
          "Exact circuit cp0 position, sampled height & tangent match");
    const float expectedLen = 800.0f * 2.0f; // 4 x 200m x 2 laps
    Check(Near(builtEv.goldSec, expectedLen / 28.0f, 0.1f) &&
              builtEv.silverSec > builtEv.goldSec && builtEv.bronzeSec > builtEv.silverSec,
          "Par medal times match true polyline length");

    // Save into slot 0 and rebuild via BuildCustomRaceCourseFromProfileSlot
    SaveEditorToProfileSlot(circEd, &frProf, 0u);
    RaceCourse slotCourse;
    PlayableEvent slotEv;
    Check(BuildCustomRaceCourseFromProfileSlot(frProf, 0u, cat, &slotCourse, &slotEv, hCb, nullptr) &&
              slotCourse.checkpoints.size() == 3u && Near(slotEv.goldSec, builtEv.goldSec, 0.1f),
          "BuildCustomRaceCourseFromProfileSlot rebuilds exact saved course");

    // Point-to-point fallback (< 2 waypoints) still yields legacy 6-gate course
    CustomRaceEditorState legacyEd;
    legacyEd.checkpointCount = 0u;
    RaceCourse legacyCourse;
    PlayableEvent legacyEv;
    Check(BuildCustomRaceCourseFromEditor(legacyEd, cat, frProf, &legacyCourse, &legacyEv) &&
              legacyCourse.checkpoints.size() == 5u && legacyCourse.hasFinishGate,
          "Editor with < 2 waypoints falls back cleanly to 6-gate procedural loop");
}

} // namespace

// The save cut off after every single step of the writing and of the reading (the game closed, the battery empty): what
// loads afterwards is whole, and never older than the last save that was finished.
void TestProfileSaveCutAnywhere()
{
    const std::string path = fuelgx::test::TmpFile("fuel_save_cut_test.sav");
    const std::string bak = path + ".bak", fresh = path + ".new", aside = path + ".unreadable";
    const auto clear = [&] {
        for (const std::string& p : {path, bak, fresh, aside})
            std::remove(p.c_str());
    };
    const auto save = [&](uint32_t fuel) {
        PlayerProfileSave p;
        p.totalFuel = fuel;
        return SavePlayerProfileToFile(path.c_str(), p);
    };
    const auto load = [&] { // the fuel of what loads, 0: a new game
        PlayerProfileSave p;
        return LoadPlayerProfileFromFile(path.c_str(), &p) ? p.totalFuel : 0u;
    };
    const auto garbage = [](const std::string& p) {
        if (FILE* out = std::fopen(p.c_str(), "wb"))
        {
            std::fputs("not a save", out);
            std::fclose(out);
        }
    };
    // What is on the card before; returns the fuel of the newest save that was finished.
    const auto setUp = [&](int state) -> uint32_t {
        clear();
        if (state == 0) // nothing yet
            return 0u;
        save(100u);
        if (state == 1) // one save
            return 100u;
        save(200u);
        if (state == 2) // a save and the one before
            return 200u;
        if (state == 3) // cut between the two renames, as the version before this one could leave it
        {
            std::rename(path.c_str(), fresh.c_str());
            return 200u;
        }
        garbage(path); // a broken save
        if (state == 5) // and one was put aside before
            garbage(aside);
        return 100u;
    };

    constexpr int kAll = 64; // more than a save or a reading has
    uint32_t bad = 0u, cuts = 0u;
    for (int state = 0; state < 6; ++state)
        for (int first = 0; first < kAll; ++first)
        {
            bool done = false;
            for (int second = -2; second < 12; ++second) // -2: nothing more, -1: the reading cut, else a second save cut
            {
                const uint32_t had = setUp(state);
                CutSaveAfterForTest(first);
                done = save(300u);
                uint32_t newest = done ? 300u : had;
                if (second >= 0)
                {
                    CutSaveAfterForTest(second);
                    if (save(400u))
                        newest = 400u;
                }
                else if (second == -1)
                    for (int m = 0; m < 6; ++m)
                    {
                        CutSaveAfterForTest(m);
                        load();
                    }
                CutSaveAfterForTest(-1);
                const uint32_t got = load();
                ++cuts;
                if (got < newest || (got != 0u && got != 100u && got != 200u && got != 300u && got != 400u))
                {
                    std::printf("save cut: state %d, cut %d then %d: loaded %u, had %u\n", state, first, second, got, newest);
                    ++bad;
                }
                // And the game goes on: the next save is the one that loads.
                if (!save(500u) || load() != 500u)
                    ++bad;
            }
            if (done)
                break;
        }
    Check(bad == 0u && cuts > 300u, "a save cut at any step loses nothing that was finished");

    // A whole ".new" is taken only without a whole save, and put in its place; a half-written one never.
    setUp(2);
    std::rename(path.c_str(), fresh.c_str());
    Check(load() == 200u && load() == 200u && std::remove(fresh.c_str()) != 0, "the whole .new is put in place");
    setUp(2);
    garbage(fresh);
    std::remove(path.c_str());
    Check(load() == 100u, "a half-written .new is never taken");

    // A broken save never takes the place of the backup.
    setUp(5);
    CutSaveAfterForTest(-1);
    Check(save(300u), "saves over a broken one");
    std::remove(path.c_str());
    Check(load() == 100u, "the backup is still the whole one");
    clear();
}

int main()
{
    TestSyntheticCareerAndPoi();
    TestRetailCareerAndPoiIfPresent();
    TestBuildPlayableEventList();
    TestStuntTracker();
    TestChallengeListPagingAndHelicoBlip();
    TestTrTextCatalog();
    TestFullMultiScreenMenu();
    TestProfileSaveV1BackwardCompatAndV2Persistence();
    TestStageR1cCampaignSaveDiscoveryAndTrophies();
    TestStageR2bV4SaveEditorAndPopups();
    TestProfileSaveAndMedals();
    TestProfileSaveCutAnywhere();
    TestMenuControllers();
    TestHudProjections();
    TestSharedUiCatalogFallback();
    TestRetailSharedUiCatalogIfPresent();

    std::printf("PlayerProfileSave: %zu bytes\n", sizeof(PlayerProfileSave));
    std::printf("ingame_hud_menu_test: %d passed, %d failed\n", g_passed, g_failed);
    return (g_failed == 0) ? 0 : 1;
}
