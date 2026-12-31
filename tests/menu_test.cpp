// Interpreter, data and flow of the menus (menu_script, menu_game_data, menu_screens) on made-up scripts and texts.

#include "test_tmp.h"
#include "fuelgx/menu_game_data.h"
#include "fuelgx/menu_stage.h"
#include "fuelgx/race_display.h"
#include "fuelgx/race_results.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace fuelgx;

namespace
{

int g_checks = 0, g_fails = 0;

#define CHECK(c)                                                       \
    do                                                                 \
    {                                                                  \
        ++g_checks;                                                    \
        if (!(c))                                                      \
        {                                                              \
            ++g_fails;                                                 \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);   \
        }                                                              \
    } while (0)

bool Near(float a, float b) { return std::fabs(a - b) < 0.01f; }

std::string Image(const char* page, const char* item, const char* group, const char* box, bool visible = true)
{
    return std::string("AddMenuItemImage ") + page + " " + item + " " + group + " \"MAT_ON\" \"MAT_OFF\" " + box +
           " 0 0 255:10:20:30 255:255:255:255 128:255:0:0 1 " + (visible ? "1" : "0") + " 0 0 \"MAT_ON\"\r\n";
}

std::string Label(const char* kind, const char* page, const char* item, const char* box, int tt)
{
    const bool button = std::strstr(kind, "Button") != nullptr;
    const std::string colours = button ? " 0:0:0:0 0:0:0:0 0:0:0:0 255:1:1:1 255:2:2:2 255:255:255:255 " : " 0:0:0:0 0:0:0:0 255:1:1:1 255:255:255:255 ";
    return std::string("AddMenuItem") + kind + " " + page + " " + item + " GROUP_GLOBAL " + box + " 0 2 0" + colours + std::to_string(tt) + " 1 1 0 0 0 0 0 0 0\r\n";
}

// Every page the flow touches, with a few items each.
std::string Script()
{
    std::string s = "// made up\r\n";
    for (const char* page : {"tache_tout_menu", "TopTitle", "TopTitleDyn", "economy_hud", "BandeauHelp", "PopUpHelp", "PopUpInput_YesNo",
                             "PopUpInput_Continue", "GearSelecteur", "GarageVehiclePerformanceInfos", "GarageVehiclePriceInfos", "DriverSlotsAndLiveriesInfos",
                             "HubSelectCareerInfo", "HubSelectChallengeInfo", "HubChallengesDescription", "TemplateLeftMenu"})
        s += std::string("CreatePage ") + page + "\r\n" + Image(page, "ITEM_ID_BACK", "GROUP_GLOBAL", "0 0 100 50");
    s += "CreatePage TopMenu\r\n";
    for (const char* icon : {"LAST", "GARAGE", "MAP", "PROFILE", "OPTIONS", "EDITOR", "ONLINE"})
        s += Image("TopMenu", (std::string("ITEM_ID_TOP_MENU_") + icon).c_str(), "GROUP_TOP_MENU", "500 100 54 45");
    const auto left = [&s](const char* page, std::initializer_list<const char*> items) {
        s += std::string("CreatePage ") + page + "\r\n";
        int tt = 100;
        for (const char* i : items)
            {
            std::string line = Label("ButtonTT", page, i, "60 400 200 30", tt++);
            line.replace(line.find("GROUP_GLOBAL"), 12u, "GROUP_LEFT_MENU");
            s += line;
        }
    };
    left("HubNeutre", {"ITEM_ID_TOPMENU_HUB_CAREER", "ITEM_ID_TOPMENU_HUB_CHALLENGES", "ITEM_ID_TOPMENU_HUB_GOTO_CAMPS", "ITEM_ID_TOPMENU_HUB_QUIT_GAME"});
    left("Editor", {"ITEM_ID_TOPMENU_EDITOR_CREATE_RACE", "ITEM_ID_TOPMENU_EDITOR_EDIT_RACE", "ITEM_ID_TOPMENU_EDITOR_DELETE_RACE", "ITEM_ID_TOPMENU_EDITOR_TRY_RACE"});
    left("Race", {"ITEM_ID_TOPMENU_RACE_CONTINUE", "ITEM_ID_TOPMENU_RACE_RESTART", "ITEM_ID_TOPMENU_RACE_GO_FREE_RIDE"});
    left("Garage", {"ITEM_ID_TOPMENU_GARAGE_DRIVER", "ITEM_ID_TOPMENU_GARAGE_VEHICLE", "ITEM_ID_TOPMENU_GARAGE_LIVERY", "ITEM_ID_TOPMENU_GARAGE_COLOR"});
    s += "AddMenuItemListBoxTT Garage ITEM_ID_TOPMENU_GARAGE_START_RACE GROUP_LEFT_MENU 60 400 200 30 0 1 0 0:0:0:0 0:0:0:0 0:0:0:0 255:1:1:1 255:2:2:2 255:255:255:255 1 1 0 0 0 0 0 0 0\r\n"
         "AddTTInfos Garage ITEM_ID_TOPMENU_GARAGE_START_RACE TT_START_CAREER_OFFLINE 300 False\r\n";
    for (const char* page : {"HubSelectCareer", "HubSelectCareerMood", "HubSelectChallenges", "HubSelectCamps"})
    {
        s += std::string("CreatePage ") + page + "\r\n";
        for (int i = 1; i <= 3; ++i)
        {
            s += Image(page, ("ITEM_ID_HALO" + std::to_string(i)).c_str(), "GROUP_GLOBAL", "300 300 700 40");
            s += Label("LabelDyn", page, ("ITEM_ID_RACE_NAME" + std::to_string(i)).c_str(), "300 300 700 20", 0);
        }
    }
    left("Options", {"ITEM_ID_TOPMENU_OPTIONS_CONTROLLER", "ITEM_ID_TOPMENU_OPTIONS_DISPLAY", "ITEM_ID_TOPMENU_OPTIONS_AUDIO", "ITEM_ID_TOPMENU_OPTIONS_BONUS_CODES", "ITEM_ID_TOPMENU_OPTIONS_CREDITS"});
    left("PageOptionsController", {"ITEM_ID_CONTROLLER_MENU_OPTIONS_CONFIGURATION", "ITEM_ID_CONTROLLER_MENU_OPTIONS_SETTINGS"});
    const auto list = [](const char* page, const char* item, int off, int on) {
        std::string line = Label("ButtonTT", page, item, "700 300 200 22", 0);
        line.replace(0u, std::strlen("AddMenuItemButtonTT"), "AddMenuItemListBoxTT");
        line.replace(line.find("255:255:255:255 0 1 1"), 18u, "255:255:255:255 "); // a list has no text of its own
        const std::string info = std::string("AddTTInfos ") + page + " " + item;
        return line + info + " TT_OFF " + std::to_string(off) + " False\r\n" + info + " TT_ON " + std::to_string(on) + " False\r\n";
    };
    const auto rows = [&](const char* page, std::initializer_list<const char*> items) {
        s += std::string("CreatePage ") + page + "\r\n";
        int n = 1;
        for (const char* i : items)
        {
            const std::string box = "226 " + std::to_string(200 + 50 * n) + " 700 40";
            s += Image(page, ("ITEM_ID_HALO" + std::to_string(n)).c_str(), "GROUP_GLOBAL", box.c_str());
            s += Label("LabelTT", page, ("ITEM_ID_SOUND_NAME" + std::to_string(n)).c_str(), box.c_str(), 1);
            s += Image(page, ("ITEM_ID_RECT" + std::to_string(n)).c_str(), "GROUP_GLOBAL", box.c_str());
            s += std::strstr(i, "PERCENT") ? Image(page, i, "GROUP_GLOBAL", box.c_str()) : list(page, i, 279, 937);
            ++n;
        }
        std::string bar = Image(page, "ITEM_ID_UNDEFINED", "GROUP_GLOBAL", "240 300 700 34");
        for (size_t at; (at = bar.find("MAT_ON")) != std::string::npos;)
            bar.replace(at, 6u, "BARRE_SOUS_TITRE");
        s += bar + Image(page, "ITEM_ID_FLECHE_GAUCHE", "GROUP_GLOBAL", "680 0 20 20") + Image(page, "ITEM_ID_FLECHE_DROITE", "GROUP_GLOBAL", "900 0 20 20");
    };
    rows("PageOptionsControllerSettings", {"ITEM_ID_VIBRATION_STATE", "ITEM_ID_DISPLAY_OPTIONS_CAMERA_X_AXIS", "ITEM_ID_DISPLAY_OPTIONS_CAMERA_Y_AXIS"});
    rows("PageOptionsDisplay", {"ITEM_ID_DISPLAY_OPTIONS_RACE_INFOS_STATE", "ITEM_ID_DISPLAY_OPTIONS_RANKING_INFOS_STATE", "ITEM_ID_DISPLAY_OPTIONS_GPS_MAP_STATE",
                                "ITEM_ID_DISPLAY_OPTIONS_SPEED_METER_STATE", "ITEM_ID_DISPLAY_OPTIONS_RACE_KM_MILES", "ITEM_ID_DISPLAY_OPTIONS_RECT_BRIGHTNESS_PERCENT"});
    s += Label("LabelTT", "PageOptionsDisplay", "ITEM_ID_BRIGHTNESS_LABEL", "272 500 356 22", 1);
    rows("PageOptionsAudio", {"ITEM_ID_SOUND_VOLUME_PERCENT", "ITEM_ID_MUSIC_VOLUME_PERCENT"});
    s += "CreatePage PageOptionsControllerConfigS\r\n" + Label("LabelTT", "PageOptionsControllerConfigS", "ITEM_ID_CROSS", "900 400 200 20", 1239) +
         Label("LabelTT", "PageOptionsControllerConfigS", "ITEM_ID_LEFT_BACK", "100 230 200 20", 1240);
    s += "CreatePage PageOptionsBonusCodes\r\n";
    for (const char* n : {"1", "2"})
        s += Image("PageOptionsBonusCodes", (std::string("ITEM_ID_BONUS_CODE_PICT") + n).c_str(), "GROUP_GLOBAL", "267 299 83 26") +
             list("PageOptionsBonusCodes", (std::string("ITEM_ID_BONUS_CODE_STATE") + n).c_str(), 406, 265) +
             list("PageOptionsBonusCodes", (std::string("ITEM_ID_BONUS_CODE_NAME") + n).c_str(), 270, 540);
    s += "CreatePage PageOptionsBonusCodesKeyboard\r\n" + Label("LabelDyn", "PageOptionsBonusCodesKeyboard", "ITEM_ID_BONUS_CODE_ENTERED", "279 347 643 37", 0);
    for (int i = 0; i < 10; ++i)
        s += Label("ButtonDyn", "PageOptionsBonusCodesKeyboard", ("ITEM_ID_KEY_" + std::to_string(i)).c_str(), "282 303 32 32", 0);
    s += Label("ButtonTT", "PageOptionsBonusCodesKeyboard", "ITEM_ID_KEY_VALID", "861 303 32 32", 280);
    s += "CreatePage PageOptionsBonusCodesResult\r\n" + list("PageOptionsBonusCodesResult", "ITEM_ID_BONUS_CODE_RESULT", 260, 254);
    s += "CreatePage PageOptionsCredits\r\n" + Image("PageOptionsCredits", "ITEM_ID_CREDITS_RECT", "GROUP_GLOBAL", "300 200 600 300", false);
    s += "CreatePage GearSelecteurCache\r\n" + Image("GearSelecteurCache", "ITEM_ID_VEHICLE_REF_ITEM", "GROUP_GLOBAL", "576 500 128 100", false) +
         Image("GearSelecteurCache", "ITEM_ID_BIDON_BASE", "GROUP_GLOBAL", "600 500 80 140", false) +
         Image("GearSelecteurCache", "ITEM_ID_LIVERIES_REF_ITEM", "GROUP_GLOBAL", "600 500 80 120", false);
    return s;
}

MenuFont Font()
{
    MenuFont f;
    std::vector<MenuGlyph> g;
    for (uint32_t c = 33u; c < 127u; ++c)
        g.push_back({c, 0u, 0.0f, 0.0f, 0.0f, 10.0f, 20.0f});
    f.Set(std::move(g));
    return f;
}

const char* TextOf(void* user, int32_t id) { return static_cast<const MenuTexts*>(user)->Get(id); }

void TestScript()
{
    const std::string text = "CreatePage A\r\n" + Image("A", "ITEM_X", "G", "100 200 50 40") + Label("ButtonTT", "A", "ITEM_B", "10 20 200 30", 7) + "Nonsense A 1 2\r\nCreatePage B\r\n";
    MenuScript s;
    CHECK(s.OpenMemory(text.data(), text.size()));
    CHECK(s.pageCount() == 2u);
    MenuPage p;
    CHECK(s.Load("A", &p) && p.items.size() == 2u && s.unknownLines() == 1u);
    CHECK(!s.Load("C", &p));
    s.Load("A", &p);
    MenuItem* x = p.Find("ITEM_X");
    CHECK(x && Near(x->fill[0].r * 255.0f, 10.0f) && Near(x->fill[2].a, 128.0f / 255.0f));
    CHECK(MenuNameIdAppend(MenuNameId("HEAD"), "12") == MenuNameId("HEAD12"));
    CHECK(MenuNameId("abc") == MenuNameId("ABC"));

    const MenuFont font = Font();
    MenuTexts texts;
    CHECK(texts.Load("TT 9 \"nine\"\r\nTT 7 \"AB\"\r\nrubbish\r\nTT 8 \"say \"hi\"\"\r\n") == 3u);
    CHECK(std::strcmp(texts.Get(8), "say \"hi\"") == 0 && texts.Get(6) == nullptr && std::strcmp(texts.Get(9), "nine") == 0);
    MenuLayout l;
    l.screenW = 640.0f;
    l.screenH = 400.0f; // 20 px above and below
    l.small = l.big = &font;
    l.text = &TextOf;
    l.user = &texts;
    std::vector<MenuQuad> q;
    BuildMenuItem(l, p, *x, &q);
    CHECK(q.size() == 1u && Near(q[0].x[0], 50.0f) && Near(q[0].y[0], 120.0f) && Near(q[0].x[1], 75.0f) && q[0].id == MenuNameId("MAT_ON"));
    x->focused = true; // focused pictures are 1.3 times as large
    q.clear();
    BuildMenuItem(l, p, *x, &q);
    CHECK(q.size() == 1u && Near(q[0].x[1] - q[0].x[0], 32.5f) && Near(q[0].y[0], 120.0f));
    MenuItem* b = p.Find("ITEM_B");
    q.clear();
    BuildMenuItem(l, p, *b, &q);
    CHECK(q.size() == 2u && Near(q[0].y[2], 20.0f + 25.0f)); // two letters, foot of the box at 20 + 30
    b->focused = true; // focused texts are 1.2 times as large and stand on the same line
    q.clear();
    BuildMenuItem(l, p, *b, &q);
    CHECK(q.size() == 2u && Near(q[0].y[2], 45.0f) && Near(q[0].y[2] - q[0].y[0], 18.0f));
    b->visible = false;
    q.clear();
    BuildMenuItem(l, p, *b, &q);
    CHECK(q.empty());
}

void TestRaceTypes()
{
    RaceCourse c;
    const auto type = [&c](uint32_t scenario, uint32_t mode) {
        c.raceScenario = scenario;
        c.raceMode = mode;
        return MenuRaceType(c);
    };
    CHECK(type(1u, 0u) == 12 && type(2u, 0u) == 9 && type(3u, 0u) == 7 && type(6u, 0u) == 8 && type(11u, 0u) == 2 && type(13u, 0u) == 3 && type(10u, 0u) == 0);
    CHECK(type(9u, 1u) == 9 && type(9u, 5u) == 11 && type(9u, 6u) == 4);
    CHECK(type(4u, 0u) == 1);
    c.checkpoints.resize(1u);
    CHECK(type(4u, 0u) == 6 && type(9u, 3u) == 6);
    c.checkpointBonusSec = 5.0f;
    CHECK(type(5u, 0u) == 5);
    CHECK(MenuCareerTypeText(9) == 6008 && MenuCareerTypeText(8) == 6007 && MenuCareerTypeText(12) == 6003);
    CHECK(MenuChallengeTypeText(0) == 6000 && MenuChallengeTypeText(1) == 6000 && MenuChallengeTypeText(11) == 6010 && MenuChallengeTypeText(12) == 6012);
}

struct World
{
    CareerCatalog career;
    PlayerProfileSave profile;
    VehicleSpecDatabase specs;
    MenuTexts texts;
    std::vector<PlayableEvent> events;
    std::vector<RaceCourse> careerCourses, challengeCourses;
    std::vector<int32_t> playable;
    MenuGameSources src;

    World()
    {
        const std::string hubs =
            "SetHubTargetInfos \"First\" 0 1071 1 0 \"NONE\"\nSetHubTargetInfos \"Second\" 1 1072 2 4 \"NONE\"\n"
            "AddHubCareerRaces \"First\" \"Race A\" 200 NONE\nAddHubCareerRaces \"First\" \"Race B\" 201 NONE\nAddHubCareerRaces \"Second\" \"Race C\" 202 NONE\n"
            "AddHubCHallengeRaces \"First\" \"Near\" 210 211\nAddHubCHallengeRaces \"First\" \"Far\" 212 213\nAddHubCHallengeRaces \"Second\" \"Closed\" 214 215\n"
            "AddMissionFuel \"Race A\" 30 20 10\nAddMissionSurfaceType \"Race A\" 930 2953\nAddMissionNeededVehicle \"Race A\" NONE OFF BIKE NONE\n"
            "AddMissionPARAM \"Race B\" \"1_2_3\" 7 7 \"SUN\" 0 \"SUN\" 0 NONE NONE\n"
            "AddVehicleLivery MESH_ID_BIKE_X 1 \"First\" 3000 ALWAYS NONE\nAddVehicleLivery MESH_ID_BIKE_X 2 \"First\" 3001 POI NONE 10 20\nAddVehicleLivery MESH_ID_BIKE_X 4 \"First\" 3002 CHEAT 777\n"
            "AddPilotLivery HEAD1 1 3300 \"ALWAYS\" NONE\nAddPilotLivery HEAD1 2 3301 \"Race B\" NONE\nAddPilotLivery HEAD1 3 3302 \"NONE\" 42\n";
        ParseHubInfosFromTscText(hubs.data(), hubs.size(), &career);
        const std::string def =
            "AddVehicleInfo MESH_ID_CAR_X MUSCLE ROAD 1 VEH_CAR_X 15000 1 MUSCLE\nAddVehicleInfo MESH_ID_BIKE_X BIKE OFF 1 VEH_BIKE_X 15001 1 BIKE\n"
            "AddVehicleInfo MESH_ID_QUAD_X QUAD OFF 1 VEH_QUAD_X 15002 1 QUAD\nAddVehicleInfo MESH_ID_NONE_X QUAD OFF 1 VEH_NONE_X 15003 1 QUAD\n"
            "AddVehicleColor MESH_ID_BIKE_X R255G0B51\nAddVehicleColor MESH_ID_BIKE_X R0G0B0\nAddVehicleUnlock MESH_ID_CAR_X 500\n"
            "AddVehicleInterfaceParams MESH_ID_BIKE_X 0.1 0.2 0.3 0.4 0.5 0.6 0.7\n";
        ParseVehiclesDefFromTscText(def, &specs);
        ParseVehiclesUnlockFromTscText(std::string("UnlockNeed VEHICLE MESH_ID_BIKE_X ALWAYS\nUnlockNeed VEHICLE MESH_ID_CAR_X HUB \"First\"\nUnlockNeed VEHICLE MESH_ID_QUAD_X HUB \"Second\"\n"), &specs);
        texts.Load("TT 3401 \"MESH_ID_BIKE_X\"\nTT 3402 \"MESH_ID_CAR_X\"\nTT 3403 \"MESH_ID_GONE\"\nTT 3404 \"MESH_ID_QUAD_X\"\nTT 15000 \"The Car\"\nTT 15001 \"The Bike\"\nTT 14001 \"First\"\nTT 14002 \"$\"\nTT 14003 \"BITMAP_BINK\"\n");
        const auto course = [](const char* name, float x, int32_t ai) {
            RaceCourse c;
            c.name = name;
            c.nameCrc = ConstZounaNameId(name);
            c.startPos = {x, 900.0f, 0.0f};
            c.raceScenario = 2u;
            c.nbAiHint = ai;
            return c;
        };
        careerCourses = {course("Race A", 0.0f, 5), course("Race B", 0.0f, -1)};
        challengeCourses = {course("Near", 4900.0f, 0), course("Far", 5100.0f, 0), course("Closed", 0.0f, 0)};
        PlayableEvent e;
        e.nameCrc = ConstZounaNameId("Race A");
        e.sourceCourseIndex = 0;
        events = {PlayableEvent(), e};
        for (size_t i = 0; i < specs.entries.size(); ++i)
            playable.push_back(static_cast<int32_t>(i) + 10);
        src.career = &career;
        src.profile = &profile;
        src.specs = &specs;
        src.texts = &texts;
        src.events = &events;
        src.careerCourses = &careerCourses;
        src.challengeCourses = &challengeCourses;
        src.playableOfSpec = &playable;
        GiveStarterVehicles(src, &profile);
    }
};

void TestGameData()
{
    World w;
    CHECK(w.specs.entries.size() == 4u);
    CHECK(!w.profile.IsVehicleOwned(10u) && w.profile.IsVehicleOwned(11u) && !w.profile.IsVehicleOwned(12u));

    // The first visit of a camp tells of the first three challenges of its zone.
    CareerCatalog zoneOf;
    zoneOf.hubs.resize(2u);
    zoneOf.hubs[0].nameCrc = 5u;
    zoneOf.hubs[1].nameCrc = 6u;
    zoneOf.challengeRaces.resize(6u);
    for (size_t i = 0u; i < 6u; ++i)
        zoneOf.challengeRaces[i].hubNameCrc = i == 0u ? 5u : 6u;
    PlayerProfileSave visitor;
    VisitCamp(zoneOf, 1u, &visitor);
    CHECK(visitor.IsHubVisited(1u) && visitor.knownChallengesMask[0] == 0xEu);
    VisitCamp(zoneOf, 7u, &visitor); // none of the zones
    CHECK(!visitor.IsHubVisited(7u));
    w.profile.MarkChallengeKnown(0u);

    // A caught challenge truck reveals the whole zone, however far, and nothing of another zone.
    PlayerProfileSave caught;
    const uint32_t zone = w.career.challengeRaces[0].hubNameCrc;
    uint32_t ofZone = 0u;
    for (const CareerRaceInfo& c : w.career.challengeRaces)
        ofZone += c.hubNameCrc == zone;
    CHECK(RevealHubChallenges(w.career, zone, &caught) == ofZone && caught.IsChallengeKnown(0u));
    CHECK(RevealHubChallenges(w.career, zone, &caught) == 0u);
    CHECK(ofZone < w.career.challengeRaces.size());

    // Vista and livery trucks: their zone's points become known, not found, and only theirs.
    CareerCatalog field;
    field.hubTrafficVehicles.resize(2u);
    field.hubTrafficVehicles[0].kind = "Radar_VistaPoint";
    field.hubTrafficVehicles[1].kind = "Radar_VehicleLivery";
    field.hubTrafficVehicles[0].hubNameCrc = field.hubTrafficVehicles[1].hubNameCrc = 7u;
    field.pois.resize(3u);
    field.pois[0].type = "teleport";
    field.pois[1].type = field.pois[2].type = "vp";
    field.pois[1].hubNameCrc = 7u;
    field.pois[2].hubNameCrc = 8u;
    field.vehicleLiveries.resize(2u);
    field.vehicleLiveries[0].hubNameCrc = field.vehicleLiveries[1].hubNameCrc = 7u;
    field.vehicleLiveries[1].isPoi = true;
    PlayerProfileSave seen;
    CHECK(!IsVistaKnown(field, seen, 0u) && !IsLiveryKnown(field, seen, 1u));
    seen.MarkRadarDiscovered(0u);
    CHECK(IsVistaKnown(field, seen, 0u) && !IsVistaKnown(field, seen, 1u) && !IsLiveryKnown(field, seen, 1u));
    seen.MarkRadarDiscovered(1u);
    CHECK(IsLiveryKnown(field, seen, 1u) && !IsLiveryKnown(field, seen, 0u) && !seen.IsVistaDiscovered(0u));
    PlayerProfileSave told;
    RevealByTruck(field, HubSpecialVehicleKind::DopplerVista, 7u, &told);
    CHECK(told.IsVistaSpotted(0u) && !told.IsVistaSpotted(1u) && told.spottedLiveriesMask[0] == 0u && !told.IsVistaDiscovered(0u));
    RevealByTruck(field, HubSpecialVehicleKind::DopplerLivery, 7u, &told);
    CHECK(told.spottedLiveriesMask[0] == 2u && IsLiveryKnown(field, told, 1u) && IsVistaKnown(field, told, 0u));

    MenuGameData d;
    BuildMenuGameData(w.src, MenuMode::Camp, 0u, 11u, &d);
    CHECK(d.career.size() == 2u && d.challenges.size() == 1u && d.camps.size() == 1u && d.maxStars == 9);
    CHECK(d.campNameTt == 938 && d.campOpen && d.campVisited);
    CHECK(d.vehicles.size() == 3u && d.vehicle == 0);
    CHECK(d.vehicles[0].name == "The Bike" && d.vehicles[0].owned && d.vehicles[0].available);
    CHECK(d.vehicles[1].name == "The Car" && !d.vehicles[1].owned && d.vehicles[1].available && d.vehicles[1].price == 500);
    CHECK(!d.vehicles[2].available); // its zone is closed
    CHECK(d.vehicles[0].liverySets == 1 && d.vehicles[0].paints.size() == 2u && Near(d.vehicles[0].paints[0].b, 0.2f));
    CHECK(Near(d.vehicles[0].values[4], 0.7f) && Near(d.vehicles[0].values[5], 0.5f) && Near(d.vehicles[0].values[6], 0.6f));
    CHECK(d.career[0].event == 1 && d.career[0].entrants == 6 && d.career[0].fuel[2] == 10 && d.career[0].surfaceTt == 930 && d.career[0].medal == kMenuMedalNone);
    CHECK(d.career[0].fits.size() == 3u && d.career[0].fits[0] == 1u && d.career[0].fits[1] == 0u && d.career[1].fits[1] == 1u);
    CHECK(d.career[1].event == -1 && d.career[1].entrants == 4);
    CHECK(d.driver.liveries.size() == 3u && d.driver.liveries[0].unlocked && !d.driver.liveries[1].unlocked);

    // Progress opens zones, vehicles, liveries.
    w.profile.totalStars = 4u;
    w.profile.MarkLiveryDiscovered(1u);
    CourseRecordSave r;
    r.courseCrc = ConstZounaNameId("Race B");
    r.careerStarsEarned = 2u;
    w.profile.records.push_back(r);
    BuildMenuGameData(w.src, MenuMode::FreeRide, 0u, 11u, &d);
    CHECK(d.camps.size() == 2u && d.vehicles[2].available && d.vehicles[0].liverySets == 3 && d.career[1].medal == 1 && d.driver.liveries[1].unlocked);
}

void TestRaceUnlocks()
{
    World w;
    const std::string trucks = "AddHubTrafficVehicle \"First\" Radar_Challenge MESH_ID_T 0 1 0 1 Race-B\n"
                               "AddHubTrafficVehicle \"First\" Vehicle MESH_ID_T 0 1 0 1 Race-B\n"
                               "AddHubTrafficVehicle \"First\" Radar_VehicleLivery MESH_ID_T 0 1 0 1 Race-B\n";
    ParseHubInfosFromTscText(trucks.data(), trucks.size(), &w.career);
    for (HubTrafficVehicleInfo& tv : w.career.hubTrafficVehicles)
        tv.triggerRaceName = "Race B";
    w.specs.entries[2].unlockReq1 = "Race B"; // MESH_ID_QUAD_X: given for the race
    w.profile.totalStars = 4u;

    RaceUnlockQuery q = {ConstZounaNameId("Race B"), 3u, true, true, true};
    RaceResultData d;
    std::vector<int32_t> bonus;
    ListRaceUnlocks(w.src, q, &d, &bonus);
    using K = RaceUnlockKind;
    const K all[] = {K::Vehicles, K::Camps, K::Gear, K::LiveryTruck, K::ChallengeTruck, K::Maverick, K::BonusVehicle};
    CHECK(d.unlocks.size() == std::size(all));
    for (size_t i = 0; i < d.unlocks.size() && i < std::size(all); ++i)
        CHECK(d.unlocks[i].kind == all[i]);
    CHECK(d.newCamps.size() == 1u && d.newCamps[0] == "Second" && d.campLevel == 1);
    CHECK(bonus.size() == 1u && bonus[0] == 2);

    // Again: nothing new, and the vehicle that is owned is not given twice. A challenge brings no truck.
    w.profile.SetVehicleOwned(12u, true);
    q.starsBefore = 4u;
    q.firstWin = false;
    d = RaceResultData();
    ListRaceUnlocks(w.src, q, &d, &bonus);
    CHECK(d.unlocks.empty() && bonus.empty());
    q.firstWin = true;
    q.career = false;
    ListRaceUnlocks(w.src, q, &d, &bonus);
    CHECK(d.unlocks.size() == 1u && d.unlocks[0].kind == K::Gear);
}

// A saved profile keeps what the garage and the challenge list need.
void TestProfile()
{
    PlayerProfileSave p;
    p.MarkChallengeKnown(189u);
    p.vehicleLivery[73] = 8u;
    p.vehiclePaint[2] = 5u;
    p.driverLivery[1] = 7u;
    p.driverSkin = 3u;
    p.records.resize(2u);
    const std::string path = fuelgx::test::TmpFile("fuelgx_menu_test_profile.sav");
    PlayerProfileSave q;
    CHECK(SavePlayerProfileToFile(path.c_str(), p) && LoadPlayerProfileFromFile(path.c_str(), &q));
    std::remove(path.c_str());
    CHECK(q.IsChallengeKnown(189u) && !q.IsChallengeKnown(188u) && q.vehicleLivery[73] == 8u && q.vehiclePaint[2] == 5u);
    CHECK(q.driverLivery[0] == 1u && q.driverLivery[1] == 7u && q.driverSkin == 3u && q.records.size() == 2u);

    // The line of the screen of the jumps in the game: seven statistics, in miles or kilometres.
    World w;
    w.profile.stats.peakSpeedMps = 10.0f;
    w.profile.stats.offRoadMeters = 2500u;
    CHECK(LoadingStatistic(w.src, 0u, false) == "Peak speed : 36.0 km/h");
    CHECK(LoadingStatistic(w.src, 1u, true) == "Longest jump (length) : 0.0 m");
    CHECK(LoadingStatistic(w.src, 6u, true) == "Distance covered off road : 1.6 mi");
    CHECK(LoadingStatistic(w.src, 13u, false) == "Distance covered off road : 2.5 km");
}

void TestFlow()
{
    World w;
    const std::string text = Script();
    MenuScript script;
    CHECK(script.OpenMemory(text.data(), text.size()));
    const MenuFont font = Font();
    MenuLayout l;
    l.small = l.big = &font;
    l.text = &TextOf;
    l.user = &w.texts;
    MenuScreens m(&script, &TextOf, &w.texts);
    MenuGameData d;
    BuildMenuGameData(w.src, MenuMode::Camp, 0u, 11u, &d);
    d.career[1].medal = 1;
    m.Open(std::move(d));
    const auto press = [&](uint32_t key) { return m.Step(l, key, 1.0f / 30.0f); };
    std::vector<MenuQuad> q;
    std::vector<uint32_t> mats;
    const auto drawn = [&] { // every material that is drawn has been announced
        m.Build(l, &q);
        m.CollectMaterials(&mats);
        for (const MenuQuad& k : q)
            if (k.source == MenuQuadSource::Material && std::find(mats.begin(), mats.end(), k.id) == mats.end())
                return false;
        return !q.empty();
    };
    CHECK(m.isOpen() && m.tab() == MenuTab::Race && m.screen() == MenuView::Tab && drawn());

    // Career, race, difficulty (starts at the easiest), garage, back again.
    CHECK(press(kMenuAccept).sound == MenuSoundCue::Confirm && m.screen() == MenuView::Career && drawn());
    CHECK(press(kMenuUp).sound == MenuSoundCue::Move && m.selection() == 1 && press(kMenuDown).sound == MenuSoundCue::Move && m.selection() == 0);
    press(kMenuAccept);
    CHECK(m.screen() == MenuView::Mood && m.selection() == 2 && drawn());
    CHECK(press(kMenuDown).sound != MenuSoundCue::Move && m.selection() == 2); // stops at the ends
    press(kMenuUp);
    press(kMenuUp);
    CHECK(press(kMenuUp).sound != MenuSoundCue::Move && m.selection() == 0);
    press(kMenuBack);
    press(kMenuDown); // a race won as EXPERT opens on LEGEND
    press(kMenuAccept);
    CHECK(m.screen() == MenuView::Mood && m.selection() == 0);
    press(kMenuBack);
    press(kMenuUp);
    press(kMenuAccept);
    CHECK(m.selection() == 2);
    press(kMenuAccept);
    CHECK(m.tab() == MenuTab::Garage && m.screen() == MenuView::Tab && drawn());
    CHECK(press(kMenuNextTab).kind == MenuEventKind::None && m.tab() == MenuTab::Garage); // no other tabs before a race
    CHECK(m.showsVehicle()); // starts at VEHICLE
    press(kMenuDown);
    {
        // The world arrives behind the menu with a vehicle that does not fit: the one chosen for the race stays
        const int32_t chosen = m.data().vehicle;
        MenuGameData fresh = m.data();
        fresh.vehicle = 1 - chosen;
        m.Update(std::move(fresh));
        CHECK(m.data().vehicle == chosen);
    }
    press(kMenuDown);
    press(kMenuDown);
    MenuEvent ev = press(kMenuAccept);
    CHECK(ev.kind == MenuEventKind::StartCareer && ev.value == 1 && ev.extra == 2);
    press(kMenuBack);
    CHECK(m.tab() == MenuTab::Race && press(0u).kind == MenuEventKind::None);
    while (m.screen() != MenuView::Tab)
        press(kMenuBack);
    CHECK(press(kMenuBack).kind == MenuEventKind::Close);

    // Garage: too expensive, then bought.
    CHECK(press(kMenuNextTab).sound == MenuSoundCue::TabNext && m.tab() == MenuTab::Garage && m.showsVehicle());
    press(kMenuUp);
    CHECK(m.showsDriver());
    press(kMenuDown);
    press(kMenuAccept);
    CHECK(m.screen() == MenuView::Vehicle && m.previewVehicle() == 0 && drawn());
    CHECK(press(kMenuLeft).sound == MenuSoundCue::None); // ends at the left
    press(kMenuRight);
    CHECK(m.previewVehicle() == 1);
    CHECK(press(kMenuRight).sound == MenuSoundCue::None); // the closed one is not listed
    press(kMenuAccept);
    CHECK(m.popup() == MenuPopup::TooExpensive && drawn());
    press(kMenuAccept);
    CHECK(m.popup() == MenuPopup::None);
    m.data().fuel = 500;
    press(kMenuAccept);
    CHECK(m.popup() == MenuPopup::BuyVehicle);
    CHECK(press(kMenuAccept).kind == MenuEventKind::None); // NO is preselected
    press(kMenuAccept);
    press(kMenuLeft);
    ev = press(kMenuAccept);
    CHECK(ev.kind == MenuEventKind::BuyVehicle && ev.value == 1);
    press(kMenuLeft);
    ev = press(kMenuAccept);
    CHECK(ev.kind == MenuEventKind::UseVehicle && ev.value == 0 && m.screen() == MenuView::Tab);

    // Livery and paint of the bike.
    press(kMenuAccept);
    CHECK(m.screen() == MenuView::Livery && drawn());
    press(kMenuRight);
    CHECK(m.previewLivery() == 1);
    ev = press(kMenuAccept);
    CHECK(ev.kind == MenuEventKind::SetLivery && ev.value == 1 && ev.extra == 0 && m.data().vehicles[0].livery == 1);
    press(kMenuAccept);
    CHECK(m.screen() == MenuView::Paint);
    press(kMenuRight);
    ev = press(kMenuAccept);
    CHECK(ev.kind == MenuEventKind::SetPaint && ev.value == 1);

    // No QUIT GAME: the PS button closes the game, so every choice is written at once.
    BuildMenuGameData(w.src, MenuMode::Camp, 0u, 11u, &d);
    m.Open(std::move(d));
    for (int i = 0; i < 3; ++i) // where it stood, the fourth entry of the script
        press(kMenuDown);
    press(kMenuAccept);
    CHECK(m.popup() == MenuPopup::None && (m.screen() == MenuView::Career || m.screen() == MenuView::Camps));
    for (const MenuEventKind k : {MenuEventKind::GoToCamp, MenuEventKind::FlyToHeliport, MenuEventKind::UseVehicle, MenuEventKind::SetLivery,
                                  MenuEventKind::SetPaint, MenuEventKind::SetDriver})
        CHECK(MenuEventWritesProfile(k));
    CHECK(!MenuEventWritesProfile(MenuEventKind::None) && !MenuEventWritesProfile(MenuEventKind::Close));

    { // Another camp is asked about first; "no" stays on the list. The alert of a closed zone's camp closes the menu.
        MenuScreens m2(&script, &TextOf, &w.texts);
        const auto step = [&](uint32_t key) { return m2.Step(l, key, 1.0f / 30.0f); };
        BuildMenuGameData(w.src, MenuMode::Camp, 0u, 11u, &d);
        MenuCamp other = d.camps.at(0);
        other.id = 7;
        d.camps.push_back(other);
        m2.Open(std::move(d));
        step(kMenuDown); // career, challenges, the camps
        step(kMenuDown);
        step(kMenuAccept);
        CHECK(m2.screen() == MenuView::Camps);
        step(kMenuDown);
        CHECK(step(kMenuAccept).kind == MenuEventKind::None && m2.popup() == MenuPopup::GoThere);
        CHECK(step(kMenuAccept).kind == MenuEventKind::None && m2.popup() == MenuPopup::None && m2.screen() == MenuView::Camps);
        step(kMenuAccept);
        step(kMenuLeft);
        const MenuEvent go = step(kMenuAccept);
        CHECK(go.kind == MenuEventKind::GoToCamp && go.value == 7);
        const auto quads = [&] {
            std::vector<MenuQuad> q;
            m2.Build(l, &q);
            return q.size();
        };
        m2.ShowPopup(MenuPopup::HubLocked);
        const size_t overMenu = quads();
        CHECK(step(kMenuAccept).kind == MenuEventKind::Close && m2.popup() == MenuPopup::None);
        // Driven into: the box alone, any of the three buttons closes it, and no page shows for the frame after.
        for (const uint32_t key : {kMenuAccept, kMenuBack, kMenuStart})
        {
            BuildMenuGameData(w.src, MenuMode::FreeRide, 0u, 11u, &d);
            m2.Open(std::move(d));
            m2.ShowAlone(MenuPopup::HubLocked);
            CHECK(m2.alone() && quads() > 0u && quads() < overMenu);
            CHECK(step(kMenuDown).kind == MenuEventKind::None && m2.popup() == MenuPopup::HubLocked);
            CHECK(step(key).kind == MenuEventKind::Close && m2.popup() == MenuPopup::None && quads() == 0u);
        }
        BuildMenuGameData(w.src, MenuMode::FreeRide, 0u, 11u, &d);
        m2.Open(std::move(d));
        CHECK(!m2.alone() && quads() > overMenu / 2u);
    }

    // The Damocles: refused with the game's own pop-up, but for its challenge, and then for that race only.
    for (int own = 0; own < 2; ++own)
    {
        BuildMenuGameData(w.src, MenuMode::Camp, 0u, 11u, &d);
        d.vehicles[1].owned = true;
        d.vehicles[1].meshId = kDamoclesMesh;
        d.career[0].fits = {1u, 1u, 0u};
        d.career[0].damocles = own == 1;
        CHECK(!w.career.careerRaces.empty() && w.career.careerRaces[0].raceNameCrc != kDamoclesRace);
        m.Open(std::move(d));
        press(kMenuNextTab);
        CHECK(m.tab() == MenuTab::Garage);
        press(kMenuAccept);
        press(kMenuRight);
        CHECK(m.screen() == MenuView::Vehicle && m.previewVehicle() == 1);
        ev = press(kMenuAccept);
        CHECK(ev.kind == MenuEventKind::None && ev.sound == MenuSoundCue::PopupOpen && m.popup() == MenuPopup::Damocles && drawn());
        press(kMenuAccept);
        CHECK(m.popup() == MenuPopup::None && m.screen() == MenuView::Vehicle && m.data().vehicle == 0);

        BuildMenuGameData(w.src, MenuMode::Camp, 0u, 11u, &d); // before a race that every vehicle fits
        d.vehicles[1].owned = true;
        d.vehicles[1].meshId = kDamoclesMesh;
        d.career[0].fits = {static_cast<uint8_t>(own == 0), 1u, 0u};
        d.career[0].damocles = own == 1;
        m.Open(std::move(d));
        for (int i = 0; i < 3; ++i)
            press(kMenuAccept);
        CHECK(m.tab() == MenuTab::Garage && m.data().vehicle == own); // only its own challenge offers it at once
        press(kMenuAccept);
        press(kMenuRight);
        CHECK(m.screen() == MenuView::Vehicle && m.previewVehicle() == 1);
        ev = press(kMenuAccept);
        CHECK(ev.kind == MenuEventKind::None && m.popup() == (own ? MenuPopup::None : MenuPopup::Damocles) && m.data().vehicle == own);
        while (m.isOpen() && m.screen() != MenuView::Tab)
            press(kMenuBack);
    }

    // Pause in a race: garage and editor are closed.
    BuildMenuGameData(w.src, MenuMode::CareerRace, 0u, 11u, &d);
    m.Open(std::move(d));
    press(kMenuNextTab);
    CHECK(m.tab() == MenuTab::Map);
    press(kMenuPrevTab);
    press(kMenuDown);
    CHECK(press(kMenuAccept).kind == MenuEventKind::RestartRace);
    press(kMenuDown);
    press(kMenuAccept);
    CHECK(m.popup() == MenuPopup::LeaveRace);
    press(kMenuLeft);
    CHECK(press(kMenuAccept).kind == MenuEventKind::LeaveRace);
    m.Close();
    m.Build(l, &q);
    CHECK(!m.isOpen() && q.empty());
}

void TestMapOutlineAndMarkers()
{
    // A square from loose edges, in any order and either way round.
    const MapPoint p0{0, 0}, p1{10, 0}, p2{10, 10}, p3{0, 10};
    std::vector<MapPoint> outline;
    CHECK(MapOutlineFromEdges({{p0, p1}, {p3, p2}, {p0, p3}, {p1, p2}}, &outline) && outline.size() == 4u);
    CHECK(!MapOutlineFromEdges({{p0, p1}, {p1, p2}, {p2, p3}}, &outline)); // open

    World w;
    HubTrafficVehicleInfo truck;
    truck.hubName = "First";
    truck.hubNameCrc = w.career.hubs[0].nameCrc;
    truck.kind = "Radar_VehicleLivery";
    truck.triggerRaceName = "Race A";
    HubTrafficVehicleInfo maverick = truck;
    maverick.kind = "Vehicle";
    w.career.hubTrafficVehicles = {truck, maverick};
    const auto count = [&](MapItemKind kind) {
        MenuMapData m;
        BuildMenuMapData(w.src, &m);
        int n = 0;
        for (const MapItem& it : m.items)
            n += it.kind == kind ? 1 : 0;
        return n;
    };
    CHECK(count(MapItemKind::Doppler) == 0 && count(MapItemKind::Maverick) == 0); // the race is not won yet
    CourseRecordSave won;
    won.courseCrc = ConstZounaNameId("Race A");
    won.careerStarsEarned = 1;
    w.profile.records.push_back(won);
    MenuMapData m;
    BuildMenuMapData(w.src, &m);
    CHECK(count(MapItemKind::Doppler) == 1 && count(MapItemKind::Maverick) == 1);
    for (const MapItem& it : m.items)
        if (it.kind == MapItemKind::Doppler)
            CHECK(!it.placed && it.truck == 1u && it.number == 0u);
    MenuMapData hidden;
    MapItem unplaced;
    unplaced.kind = MapItemKind::Doppler;
    unplaced.placed = false;
    hidden.items = {unplaced};
    CHECK(MapItemAt(hidden, {0.0f, 0.0f}, 1.0f, true) == -1); // not placed, not to be picked
    w.profile.MarkRadarDiscovered(0u);
    CHECK(count(MapItemKind::Doppler) == 0 && count(MapItemKind::Maverick) == 1);

    // The gates of the race that runs, from the next one on.
    RaceCourse race;
    race.checkpoints.resize(3);
    race.hasFinishGate = true;
    w.src.running = &race;
    w.src.nextGate = 1u;
    CHECK(count(MapItemKind::Checkpoint) == 2 && count(MapItemKind::Finish) == 1);
}

void TestMapArithmetic()
{
    // The camps of the retail world (hub root nodes of USA1.DPC), in the order of SetHubTargetInfos.
    const MapPoint camps[kMapZones] = {{-51232, -30272}, {-53148, -57556}, {4725, -27565}, {204, -2571}, {-53548, 517},
                                       {-35619, -2172},  {-51126, 32692},  {-28168, 46637}, {27960, 50236}, {48014, 9663},
                                       {48318, 29682},   {45899, -6271},   {18298, 852},    {4239, 35519},  {40280, -22351},
                                       {57804, -31080},  {50580, -55458},  {23905, -50399}, {-615, -47680}};
    for (uint32_t z = 0u; z < kMapZones; ++z)
    {
        CHECK(MapZoneAt(camps[z]) == static_cast<int32_t>(z));
        CHECK(MapZoneAt(MapZoneCentre(z)) == static_cast<int32_t>(z));
        CHECK(MapZoneExtent(z) > kMapCloseExtent && MapZoneExtent(z) <= kMapFollowExtent);
        // The triangles cover the outline once.
        const MapPoint* p = nullptr;
        const size_t n = MapZoneOutline(z, &p);
        double outline = 0.0, filled = 0.0;
        for (size_t i = 0u; i < n; ++i)
            outline += 0.5 * (static_cast<double>(p[i].x) * p[(i + 1u) % n].z - static_cast<double>(p[(i + 1u) % n].x) * p[i].z);
        std::vector<MapPoint> t;
        MapZoneTriangles(z, &t);
        for (size_t i = 0u; i + 2u < t.size(); i += 3u)
            filled += 0.5 * std::fabs((static_cast<double>(t[i + 1u].x) - t[i].x) * (static_cast<double>(t[i + 2u].z) - t[i].z) -
                                      (static_cast<double>(t[i + 2u].x) - t[i].x) * (static_cast<double>(t[i + 1u].z) - t[i].z));
        CHECK(std::fabs(filled - std::fabs(outline)) < std::fabs(outline) * 0.001);
    }
    CHECK(MapZoneAt({-69000.0f, 0.0f}) == -1);

    MapPoint cut[16];
    const MapPoint square[4] = {{0, 0}, {10, 0}, {10, 10}, {0, 10}};
    CHECK(MapClipPolygon(square, 4u, 2.0f, 2.0f, 5.0f, 5.0f, cut) == 4u);
    CHECK(MapClipPolygon(square, 4u, 20.0f, 20.0f, 25.0f, 25.0f, cut) == 0u);
    const MapPoint triangle[3] = {{0, 0}, {10, 0}, {0, 10}};
    CHECK(MapClipPolygon(triangle, 3u, -1.0f, -1.0f, 6.0f, 6.0f, cut) == 5u);

    CHECK(MapTileNumber({0u, 0u, 0u}) == 378u && MapTileNumber({1u, 1u, 1u}) == 382u);
    CHECK(MapTileNumber({2u, 1u, 2u}) == 392u && MapTileNumber({4u, 15u, 15u}) == 718u);
    CHECK(MapTileLevel(286.0f / 140000.0f) == 0u && MapTileLevel(286.0f / 35000.0f) == 1u);
    CHECK(MapTileLevel(286.0f / kMapCloseExtent) == 4u);
    std::vector<MapTile> wanted, resident;
    MapVisibleTiles(1u, -70000.0f, -70000.0f, 70000.0f, 70000.0f, 12u, &wanted);
    CHECK(wanted.size() == 4u);
    MapVisibleTiles(4u, -70000.0f, -70000.0f, 70000.0f, 70000.0f, 12u, &wanted);
    CHECK(wanted.size() == 12u);
    // One tile a step; the base tile stays.
    MapVisibleTiles(1u, -100.0f, -100.0f, 100.0f, 100.0f, 12u, &wanted);
    CHECK(wanted.size() == 4u && MapStepTiles(wanted, 1u, &resident) && resident.size() == 2u);
    CHECK(MapStepTiles(wanted, 1u, &resident) && resident.size() == 3u);
    CHECK(MapStepTiles(wanted, kMapMaxTiles, &resident) && resident.size() == 5u);
    CHECK(!MapStepTiles(wanted, 1u, &resident));
    for (int i = 0; i < 40; ++i)
    {
        MapVisibleTiles(4u, -60000.0f + 3000.0f * i, -100.0f, -40000.0f + 3000.0f * i, 100.0f, 11u, &wanted);
        MapStepTiles(wanted, 1u, &resident);
        CHECK(resident.size() <= kMapMaxTiles && resident.front() == MapTile());
    }

    const MapPoint cursor = {30000.0f, -20000.0f};
    CHECK(Near(MapViewFor(kMapOverviewExtent, cursor).centre.x, 0.0f));
    CHECK(Near(MapViewFor(35000.0f, cursor).centre.x, 30000.0f) && Near(MapViewFor(35000.0f, cursor).centre.z, -20000.0f));
    CHECK(Near(MapViewFor(10.0f, cursor).extent, kMapCloseExtent));
}

void TestMapPage()
{
    World w;
    const std::string text = Script();
    MenuScript script;
    script.OpenMemory(text.data(), text.size());
    MenuTexts texts;
    MenuScreens m(&script, &TextOf, &texts);
    const MenuFont font = Font();
    MenuLayout l;
    l.small = l.big = &font;
    const auto press = [&](uint32_t key) { return m.Step(l, key, 1.0f / 30.0f); };
    const auto wait = [&] { for (int i = 0; i < 90; ++i) press(0u); };

    MenuGameData d;
    BuildMenuGameData(w.src, MenuMode::Camp, 0u, 11u, &d);
    d.map = MenuMapData();
    d.campId = 0;
    d.map.zones[0].open = true;
    d.map.zones[1].starsNeeded = 4;
    d.map.hasPlayer = true;
    d.map.player = {-51232.0f, -30272.0f};
    const auto item = [&d](MapItemKind kind, uint8_t zone, float x, float z) {
        MapItem it;
        it.kind = kind;
        it.zone = zone;
        it.pos = {x, z};
        d.map.items.push_back(it);
    };
    item(MapItemKind::Camp, 0u, -51232.0f, -30272.0f);
    item(MapItemKind::Camp, 1u, -53148.0f, -57556.0f);
    item(MapItemKind::Heliport, 0u, MapZoneCentre(0u).x, MapZoneCentre(0u).z);
    MenuGameData race = d;
    race.mode = MenuMode::CareerRace;

    m.Open(std::move(d));
    press(kMenuNextTab);
    press(kMenuNextTab);
    CHECK(m.tab() == MenuTab::Map && m.mapZone() == 0u && m.mapHover() == 0);
    std::vector<uint32_t> materials;
    m.CollectMaterials(&materials);
    CHECK(std::find(materials.begin(), materials.end(), MenuNameId("CLIPMAPS_378")) != materials.end());
    std::vector<MenuQuad> q;
    m.Build(l, &q);
    CHECK(q.size() > 100u);

    // The camp one is in: nothing to travel to.
    CHECK(press(kMenuAccept).kind == MenuEventKind::None && m.popup() == MenuPopup::AlreadyInCamp);
    press(kMenuAccept);
    CHECK(m.popup() == MenuPopup::None);
    // A locked zone.
    press(kMenuRight);
    CHECK(m.mapZone() == 1u && m.mapHover() == 1);
    CHECK(press(kMenuAccept).kind == MenuEventKind::None);
    press(kMenuLeft);
    press(kMenuLeft);
    CHECK(m.mapZone() == kMapZones - 1u);
    press(kMenuRight);

    // Zoom on the zone, further in, and out again.
    press(kMenuUp);
    wait();
    CHECK(Near(m.mapView().extent, MapZoneExtent(0u)) && Near(m.mapView().centre.x, MapZoneCentre(0u).x));
    press(kMenuUp);
    wait();
    CHECK(Near(m.mapView().extent, MapZoneExtent(0u) * 0.5f));
    press(kMenuDown);
    press(kMenuDown);
    wait();
    CHECK(Near(m.mapView().extent, kMapOverviewExtent) && Near(m.mapView().centre.x, 0.0f));
    m.SetMapSticks(0.0f, 0.0f, -1.0f);
    wait();
    CHECK(Near(m.mapView().extent, kMapCloseExtent));
    m.SetMapSticks(0.0f, 0.0f, 1.0f);
    wait();
    CHECK(Near(m.mapView().extent, kMapOverviewExtent));

    // The cursor moves with the stick and takes the zone it is over.
    m.SetMapSticks(1.0f, 0.0f, 0.0f);
    wait();
    m.SetMapSticks(0.0f, 0.0f, 0.0f);
    CHECK(Near(m.mapCursor().x, kMapHalf) && m.mapZone() != 0u);

    // A GPS target on a free place, taken away again.
    press(kMenuLeft);
    press(kMenuRight);
    m.SetMapSticks(0.0f, 1.0f, 0.0f);
    press(0u);
    m.SetMapSticks(0.0f, 0.0f, 0.0f);
    const MapPoint at = m.mapCursor();
    MenuEvent ev = press(kMenuTarget);
    CHECK(ev.kind == MenuEventKind::SetGpsTarget && std::fabs(static_cast<float>(ev.value) - at.x) <= 1.0f &&
          std::fabs(static_cast<float>(ev.extra) - at.z) <= 1.0f && m.data().map.hasTarget);
    CHECK(press(kMenuTarget).kind == MenuEventKind::ClearGpsTarget && !m.data().map.hasTarget);

    // The heliport in the middle of zone 0.
    while (m.mapZone() != 0u)
        press(kMenuRight);
    press(kMenuUp);
    wait();
    m.SetMapSticks(1e-3f, 0.0f, 0.0f); // the cursor appears where the view is
    press(0u);
    m.SetMapSticks(0.0f, 0.0f, 0.0f);
    CHECK(m.mapHover() == 2);
    ev = press(kMenuAccept);
    CHECK(ev.kind == MenuEventKind::FlyToHeliport && ev.zone == 0 && std::abs(ev.value - static_cast<int32_t>(MapZoneCentre(0u).x)) <= 1);
    CHECK(press(kMenuBack).kind == MenuEventKind::Close);
    m.Close();

    // In a race the map only shows.
    m.Open(std::move(race));
    press(kMenuNextTab);
    CHECK(m.tab() == MenuTab::Map);
    CHECK(press(kMenuAccept).kind == MenuEventKind::None && m.popup() == MenuPopup::None);
    CHECK(press(kMenuTarget).kind == MenuEventKind::None && !m.data().map.hasTarget);
    m.Close();
}

// Roads along the x axis every 1000 m of z.
struct LineRoads final : EditorRoads
{
    void Collect(float, float, float, float, uint32_t, float, size_t, std::vector<MapPoint>* points,
                 std::vector<uint32_t>* counts) const override
    {
        *points = {{-70000.0f, -30000.0f}, {70000.0f, -30000.0f}};
        *counts = {2u};
    }
    bool Nearest(MapPoint p, float radius, MapPoint* out) const override
    {
        const float z = std::round(p.z / 1000.0f) * 1000.0f;
        if (std::fabs(z - p.z) > radius)
            return false;
        *out = {p.x, z};
        return true;
    }
};

// Two road pieces around a corner.
struct CornerRoads final : RouteRoads
{
    bool Nearest(RouteVec p, float radius, uint32_t* line, uint32_t* segment, RouteVec* on) const override
    {
        const RouteVec a = {std::fmin(std::fmax(p.x, 0.0f), 1000.0f), 0.0f}, b = {1000.0f, std::fmin(std::fmax(p.z, 0.0f), 1000.0f)};
        const float da = std::hypot(a.x - p.x, a.z - p.z), db = std::hypot(b.x - p.x, b.z - p.z);
        if (std::fmin(da, db) > radius)
            return false;
        *line = da <= db ? 0u : 1u;
        *segment = 0u;
        *on = da <= db ? a : b;
        return true;
    }
    void Points(uint32_t line, std::vector<RouteVec>* out) const override
    {
        *out = line == 0u ? std::vector<RouteVec>{{0.0f, 0.0f}, {1000.0f, 0.0f}}
                          : std::vector<RouteVec>{{1000.0f, 0.0f}, {1000.0f, 1000.0f}};
    }
    void AtEnd(uint32_t line, bool atLast, std::vector<uint32_t>* out) const override
    {
        out->clear();
        if (atLast == (line == 0u))
            out->push_back(1u - line);
    }
};

void TestEditorRoadsAndLength()
{
    CHECK(EditorRoadLevel(9500.0f) == 0u && EditorRoadLevel(9501.0f) == 1u && EditorRoadLevel(20501.0f) == 3u &&
          EditorRoadLevel(35500.0f) == 4u);
    CHECK(EditorRoadShown(0u, 0u) && !EditorRoadShown(0u, 1u) && EditorRoadShown(10u, 2u) && !EditorRoadShown(10u, 3u));
    CHECK(EditorRoadShown(12u, 3u) && !EditorRoadShown(12u, 4u) && !EditorRoadShown(21u, 0u));

    const CornerRoads roads;
    const std::vector<MapPoint> two = {{0.0f, 0.0f}, {1000.0f, 1000.0f}};
    EditorLength length;
    CHECK(Near(length.Update(&roads, two, false, 0u), 1414.21f));      // not searched yet: straight
    CHECK(Near(length.Update(nullptr, two, false, UINT32_MAX), 1414.21f));
    CHECK(Near(length.Update(&roads, two, false, UINT32_MAX), 2000.0f)); // along the road
    CHECK(Near(length.Update(&roads, two, false, 0u), 2000.0f));       // and kept
    length.Clear();
    float meters = 0.0f;
    for (int i = 0; i < 50 && meters < 1999.0f; ++i)
        meters = length.Update(&roads, two, false, 1u);
    CHECK(Near(meters, 2000.0f)); // a piece at a time
    const std::vector<MapPoint> round = {{0.0f, 0.0f}, {1000.0f, 0.0f}, {1000.0f, 1000.0f}};
    CHECK(Near(length.Update(&roads, round, true, UINT32_MAX), 4000.0f)); // and back to the start by road
}

void TestEditor()
{
    TestEditorRoadsAndLength();
    CHECK(EditorLengthKm(0.0f) == 0 && EditorLengthKm(1499.0f) == 1 && EditorLengthKm(1500.0f) == 2);
    CHECK(EditorLengthMiles(150) == 93 && EditorLengthMiles(11) == 6);
    EditorSession s;
    CHECK(CheckEditorRace(s, 0.0f) == EditorCheck::Empty);
    s.mode = EditorMode::Edit;
    CHECK(CheckEditorRace(s, 0.0f) == EditorCheck::Invalid);
    const LineRoads roads;
    const auto place = [&](float x, float z) { return EditorPlace(&s, &roads, {x, z}, 100.0f, 50.0f); };
    CHECK(!place(0.0f, 400.0f) && s.points.empty()); // no road there
    CHECK(place(0.0f, 40.0f) && s.points.size() == 1u && s.points[0].z == 0.0f);
    CHECK(!place(0.0f, 0.0f)); // on the point
    CHECK(place(3000.0f, 0.0f) && CheckEditorRace(s, 3000.0f) == EditorCheck::Valid);
    CHECK(place(200000.0f, 0.0f) && CheckEditorRace(s, 200000.0f) == EditorCheck::Invalid);
    CHECK(!place(3010.0f, 0.0f) && s.points.size() == 3u); // on another point
    CHECK(place(10.0f, 10.0f) && s.points.size() == 4u && s.points[3].x == 0.0f && s.points[3].z == 0.0f); // on the start
    CHECK(EditorRemove(&s, {-9000.0f, 0.0f}, 50.0f) && s.points.size() == 3u); // none there: the last one
    CHECK(EditorSelect(&s, &roads, {10.0f, 0.0f}, 100.0f, 50.0f) && s.picked == 0);
    CHECK(!place(1000.0f, 0.0f)); // nothing is added with a point in hand
    CHECK(!EditorSelect(&s, &roads, {1000.0f, 5400.0f}, 100.0f, 50.0f) && s.picked == 0); // no road: stays in hand
    CHECK(EditorSelect(&s, &roads, {0.0f, 2040.0f}, 100.0f, 50.0f) && s.picked < 0 && s.points.size() == 3u &&
          s.points[0].z == 2000.0f);
    CHECK(EditorRemove(&s, {3000.0f, 0.0f}, 50.0f) && s.points.size() == 2u && s.points[1].x == 200000.0f);
    CHECK(EditorRemove(&s, {-9000.0f, 0.0f}, 50.0f) && s.points.size() == 1u);
    for (uint32_t i = 1u; i < kEditorMaxPoints; ++i)
        CHECK(EditorPlace(&s, nullptr, {static_cast<float>(i) * 100.0f, 0.0f}, 100.0f, 50.0f));
    CHECK(!EditorPlace(&s, nullptr, {9999.0f, 0.0f}, 100.0f, 50.0f) && s.full);

    World w;
    const std::string text = Script();
    MenuScript script;
    script.OpenMemory(text.data(), text.size());
    MenuTexts texts;
    MenuScreens m(&script, &TextOf, &texts);
    const MenuFont font = Font();
    MenuLayout l;
    l.small = l.big = &font;
    MenuEvent ev;
    const auto press = [&](uint32_t key) { return ev = m.Step(l, key, 1.0f / 30.0f); };

    MenuGameData d;
    BuildMenuGameData(w.src, MenuMode::Camp, 0u, 11u, &d);
    d.map = MenuMapData();
    d.map.zones[0].open = true;
    d.map.hasPlayer = true;
    d.map.player = {-51232.0f, -30000.0f};
    d.editor.roads = std::make_shared<LineRoads>();
    m.Open(std::move(d));
    for (int i = 0; i < 5; ++i)
        press(kMenuNextTab);
    CHECK(m.tab() == MenuTab::Editor && !m.showsMap());
    press(kMenuNextTab); // the last one: online play is not in the port
    CHECK(m.tab() == MenuTab::Race);
    press(kMenuPrevTab);
    CHECK(m.tab() == MenuTab::Editor);
    press(kMenuAccept); // create
    CHECK(m.screen() == MenuView::EditorList && m.selection() == 0);
    press(kMenuAccept);
    CHECK(m.screen() == MenuView::EditorMap && m.showsMap() && m.mapZone() == 0u && m.editor().points.empty());
    press(kMenuBack); // nothing placed: straight back
    CHECK(m.screen() == MenuView::Tab && m.popup() == MenuPopup::None);
    press(kMenuAccept);
    press(kMenuAccept);
    press(kMenuAccept);
    CHECK(m.editor().points.size() == 1u);
    press(kMenuBack);
    CHECK(m.popup() == MenuPopup::EditorInvalid);
    press(kMenuBack); // resume
    CHECK(m.popup() == MenuPopup::None && m.screen() == MenuView::EditorMap);
    for (int i = 0; i < 30; ++i)
    {
        m.SetMapSticks(1.0f, 0.0f, 0.0f);
        press(0u);
    }
    m.SetMapSticks(0.0f, 0.0f, 0.0f);
    press(kMenuAccept);
    CHECK(m.editor().points.size() == 2u && m.editor().points[1].x > m.editor().points[0].x);
    std::vector<MenuQuad> q;
    m.Build(l, &q);
    CHECK(q.size() > 100u);
    press(kMenuBack);
    CHECK(m.popup() == MenuPopup::EditorValid);
    press(kMenuAccept);
    CHECK(ev.kind == MenuEventKind::EditorSave && ev.value == 0 && m.screen() == MenuView::Tab);
    CHECK(m.data().editor.races[0].used && m.data().editor.races[0].points.size() == 2u &&
          m.data().editor.races[0].name == "EDITED RACE 01");
    press(kMenuDown);
    press(kMenuDown);
    press(kMenuDown);
    press(kMenuAccept); // try
    press(kMenuAccept);
    CHECK(ev.kind == MenuEventKind::EditorTry && ev.value == 0);
    press(kMenuBack);
    CHECK(m.screen() == MenuView::Tab);
    press(kMenuUp);
    press(kMenuAccept); // delete
    press(kMenuAccept);
    CHECK(m.popup() == MenuPopup::EditorDelete);
    press(kMenuLeft);
    press(kMenuAccept);
    CHECK(ev.kind == MenuEventKind::EditorDelete && !m.data().editor.races[0].used && m.popup() == MenuPopup::EditorDeleted);
    press(kMenuAccept);
    CHECK(m.popup() == MenuPopup::None);
}

// GRAPHICS lies in the two bits where older versions had a choice of their own, and nothing else of the save moves.
void TestQualityBits(const std::string& path, PlayerProfileSave profile)
{
    const auto saved = [&](bool performance) {
        std::vector<uint8_t> bytes;
        profile.options.performance = performance;
        CHECK(SavePlayerProfileToFile(path.c_str(), profile));
        if (FILE* f = std::fopen(path.c_str(), "rb"))
        {
            for (int c = std::fgetc(f); c != EOF; c = std::fgetc(f))
                bytes.push_back(static_cast<uint8_t>(c));
            std::fclose(f);
        }
        std::remove(path.c_str());
        return bytes;
    };
    std::vector<uint8_t> quality = saved(false), simple = saved(true);
    constexpr size_t kCrcAt = 12u, kHeader = 32u, kFlags = kHeader + 28u + 12u; // ext[12]
    CHECK(quality.size() == simple.size() && quality.size() > kFlags && (quality[kFlags] & 0x60u) == 0x20u && simple[kFlags] == (quality[kFlags] | 0x40u));
    for (size_t i = kHeader; i < quality.size() && i < simple.size(); ++i)
        CHECK(i == kFlags || quality[i] == simple[i]);
    // Saves from before: 0 (nobody chose it), 1 and 2 are Quality; only 3 is Performance.
    for (uint8_t old = 0u; old < 4u; ++old)
    {
        std::vector<uint8_t> save = quality;
        save[kFlags] = static_cast<uint8_t>((save[kFlags] & ~0x60u) | (old << 5));
        uint32_t crc = 0xFFFFFFFFu;
        for (size_t i = kHeader; i < save.size(); ++i)
        {
            crc ^= save[i];
            for (int b = 0; b < 8; ++b)
                crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
        }
        crc = ~crc;
        for (int i = 0; i < 4; ++i)
            save[kCrcAt + static_cast<size_t>(i)] = static_cast<uint8_t>(crc >> (8 * i));
        if (FILE* f = std::fopen(path.c_str(), "wb"))
        {
            std::fwrite(save.data(), 1u, save.size(), f);
            std::fclose(f);
        }
        PlayerProfileSave q;
        CHECK(LoadPlayerProfileFromFile(path.c_str(), &q) && q.options.performance == (old == 3u) &&
              q.options.musicChoice == profile.options.musicChoice);
        std::remove(path.c_str());
    }
}

void TestOptions()
{
    World w;
    const std::string text = Script();
    MenuScript script;
    CHECK(script.OpenMemory(text.data(), text.size()));
    const MenuFont font = Font();
    MenuLayout l;
    l.small = l.big = &font;
    l.text = &TextOf;
    l.user = &w.texts;
    MenuScreens m(&script, &TextOf, &w.texts);
    MenuGameData d;
    BuildMenuGameData(w.src, MenuMode::Camp, 0u, 11u, &d);
    CHECK(d.options.musicChoice == 0 && d.bonuses.size() == 2u && d.bonuses[0].code == "777" && d.bonuses[1].code == "42" && !d.bonuses[1].unlocked);
    CHECK(d.vehicles[0].liverySets == 1 && !d.driver.liveries[2].unlocked);
    m.Open(std::move(d));
    const auto press = [&](uint32_t key) { return m.Step(l, key, 1.0f / 30.0f); };
    const auto quads = [&] {
        std::vector<MenuQuad> q;
        m.Build(l, &q);
        return q.size();
    };
    press(kMenuPrevTab); // online
    m.Show(MenuTab::Options, MenuView::Tab, 0);
    {
        // New data for the menu does not undo what was changed on the open page
        const MenuOptions kept = m.data().options;
        MenuGameData fresh = m.data();
        fresh.options.weather = kept.weather + 1;
        fresh.appliedDaytime = m.data().appliedDaytime + 5;
        const int32_t daytime = m.data().appliedDaytime;
        m.Update(std::move(fresh));
        CHECK(m.data().options.weather == kept.weather && m.data().appliedDaytime == daytime);
    }

    // Audio: ends without going round, volumes from 0 to 16, the port's rows follow the two volumes.
    press(kMenuDown);
    press(kMenuDown);
    press(kMenuAccept);
    CHECK(m.screen() == MenuView::Audio && quads() > 0u && press(kMenuUp).sound == MenuSoundCue::None);
    MenuEvent ev = press(kMenuRight);
    const int32_t volume = MenuOptionsOf(w.profile.options).sound;
    CHECK(ev.kind == MenuEventKind::SetOptions && ev.value == 0 && m.data().options.sound == volume + 1);
    for (int i = 0; i < 20; ++i)
        press(kMenuRight);
    CHECK(m.data().options.sound == 16 && press(kMenuRight).kind == MenuEventKind::None);
    press(kMenuDown);
    for (int i = 0; i < 20; ++i)
        press(kMenuLeft);
    CHECK(m.data().options.music == 0);
    press(kMenuDown);
    CHECK(m.selection() == 2 && press(kMenuDown).sound == MenuSoundCue::None);
    ev = press(kMenuRight);
    CHECK(ev.kind == MenuEventKind::SetOptions && m.data().options.musicChoice == 1);
    press(kMenuRight);
    CHECK(m.data().options.musicChoice == 3); // MY MUSIC, then ALL as the last one
    press(kMenuRight);
    CHECK(m.data().options.musicChoice == 2);
    press(kMenuRight);
    CHECK(m.data().options.musicChoice == 0);
    press(kMenuLeft);
    CHECK(m.data().options.musicChoice == 2);
    ev = press(kMenuAccept);
    CHECK(ev.kind == MenuEventKind::SetOptions && ev.value == 1 && m.screen() == MenuView::Tab &&
          m.data().options.musicChoice == 2);

    // Without procedural music PROCEDURAL is not offered. What is stored stays until the row is changed.
    {
        const auto drawn = [&](int32_t choice, bool packs) {
            const int32_t was = m.data().options.musicChoice;
            m.data().options.musicChoice = choice;
            m.data().musicPacks = packs;
            m.Refresh();
            std::vector<MenuQuad> q;
            m.Build(l, &q);
            m.data().options.musicChoice = was;
            std::vector<float> look;
            for (const MenuQuad& at : q)
                for (const float v : {at.x[0], at.y[0], at.x[2], at.y[2], at.u0, at.v0})
                    look.push_back(v);
            return look;
        };
        const auto toRow = [&] {
            press(kMenuAccept);
            CHECK(m.screen() == MenuView::Audio);
            for (int i = 0; i < 4; ++i)
                press(kMenuDown);
        };
        int32_t& choice = m.data().options.musicChoice;
        toRow();
        CHECK(drawn(1, false) == drawn(0, false) && drawn(1, true) != drawn(0, true)); // Shown as ORIGINAL
        CHECK(drawn(0, false) == drawn(0, true) && drawn(1, true) != drawn(3, true));
        CHECK(drawn(2, false) == drawn(2, true) && drawn(3, false) == drawn(3, true)); // Offered in both kinds of release
        CHECK(drawn(2, true).size() > drawn(0, true).size() + 60u && drawn(3, true).size() > drawn(0, true).size() + 60u); // With the hint
        m.data().musicPacks = false;
        choice = 1;
        m.Refresh();
        press(kMenuAccept);
        CHECK(m.data().options.musicChoice == 1); // Accepted without a change
        toRow();
        for (const int32_t next : {3, 2, 0, 3})
        {
            press(kMenuRight);
            CHECK(choice == next);
        }
        for (const int32_t next : {0, 2, 3, 0})
        {
            press(kMenuLeft);
            CHECK(choice == next);
        }
        m.data().musicPacks = true; // They are back
        for (const int32_t next : {1, 3, 2})
        {
            press(kMenuRight);
            CHECK(choice == next);
        }
        press(kMenuAccept);
        CHECK(m.data().options.musicChoice == 2);

        // MY MUSIC VOLUME below: only with ALL and with files of the player.
        int32_t& volume = m.data().options.mineVolume;
        const auto rows = [&] { // The last row that Down reaches; ends on MUSIC
            for (int i = 0; i < 8; ++i)
                press(kMenuDown);
            const int32_t last = m.selection();
            while (m.selection() > 2)
                press(kMenuUp);
            return last;
        };
        toRow();
        CHECK(rows() == 2 && volume == 0);
        for (const uint32_t place : {0u, 1u})
        {
            m.data().musicFiles[place] = 2u;
            m.Refresh();
            CHECK(m.selection() == 2 && rows() == 3);
            for (const int32_t other : {0, 1, 3})
            {
                choice = other;
                m.Refresh();
                CHECK(rows() == 2);
            }
            CHECK(drawn(2, true).size() > drawn(3, true).size() + 60u);
            choice = 2;
            m.data().musicFiles[place] = 0u;
            m.Refresh();
            CHECK(rows() == 2);
        }
        m.data().musicFiles[0] = 5u;
        m.Refresh();
        press(kMenuRight); // ORIGINAL, and back: the selection stays on MUSIC
        CHECK(choice == 0 && m.selection() == 2 && rows() == 2);
        press(kMenuLeft);
        CHECK(choice == 2 && m.selection() == 2 && rows() == 3);
        press(kMenuDown);
        CHECK(press(kMenuRight).kind == MenuEventKind::None && volume == 0); // Not above 100 %
        const auto loud = drawn(2, true);
        for (int32_t i = 1; i < kMineVolumeCount; ++i)
        {
            ev = press(kMenuLeft);
            CHECK(ev.kind == MenuEventKind::SetOptions && ev.value == 0 && volume == i && choice == 2 && m.selection() == 3);
            const float step = 20.0f * std::log10(MineVolume(MusicChoice::All, i) / MineVolume(MusicChoice::All, i - 1));
            CHECK(step < -1.75f && step > -2.35f); // Even to the ear
        }
        CHECK(press(kMenuLeft).kind == MenuEventKind::None && volume == kMineVolumeCount - 1 && drawn(2, true) != loud);
        CHECK(MineVolume(MusicChoice::All, 0) == 1.0f && MineVolume(MusicChoice::Mine, 9) == 1.0f && MineVolume(MusicChoice::Procedural, 9) == 1.0f &&
              Near(MineVolume(MusicChoice::All, kMineVolumeCount - 1), 0.1f));
        m.data().musicFiles[0] = 0u; // The files are gone while the row is selected
        m.Refresh();
        CHECK(m.selection() == 2 && volume == kMineVolumeCount - 1);
        m.data().musicFiles[0] = 5u;
        m.Refresh();
        press(kMenuDown);
        press(kMenuRight);
        CHECK(volume == kMineVolumeCount - 2);
        press(kMenuBack); // Not accepted: YES takes it back
        CHECK(m.popup() == MenuPopup::Unsaved);
        press(kMenuLeft);
        press(kMenuAccept);
        CHECK(volume == 0 && m.screen() == MenuView::Tab);
        m.data().musicFiles[0] = 0u;
    }

    // Display: leaving without accepting asks, NO stays, YES takes everything back.
    press(kMenuUp);
    press(kMenuAccept);
    CHECK(m.screen() == MenuView::Display);
    press(kMenuRight);
    for (int i = 0; i < 5; ++i)
        press(kMenuDown);
    for (int i = 0; i < 100; ++i)
        press(kMenuRight);
    CHECK(!m.data().options.raceInfo && Near(m.data().options.brightness, 2.0f));
    for (int i = 0; i < 100; ++i)
        press(kMenuLeft);
    CHECK(Near(m.data().options.brightness, 0.5f));
    // The port's row below, "Graphics": Quality at the start. Its two lines are there only while it is selected.
    const size_t without = quads();
    press(kMenuDown);
    CHECK(m.selection() == 6 && !m.data().options.performance && quads() > without + 60u);
    ev = press(kMenuRight);
    CHECK(ev.kind == MenuEventKind::SetOptions && m.data().options.performance);
    // "Hide/Show 3D GPS" below it: shown at the start.
    press(kMenuDown);
    CHECK(m.selection() == 7 && m.data().options.navigator && quads() < without + 60u);
    CHECK(press(kMenuRight).kind == MenuEventKind::SetOptions && !m.data().options.navigator);
    CHECK(press(kMenuBack).sound == MenuSoundCue::PopupOpen && m.popup() == MenuPopup::Unsaved && quads() > 0u);
    press(kMenuAccept);
    CHECK(m.popup() == MenuPopup::None && m.screen() == MenuView::Display && !m.data().options.raceInfo);
    press(kMenuBack);
    press(kMenuLeft);
    ev = press(kMenuAccept);
    CHECK(ev.kind == MenuEventKind::SetOptions && ev.value == 0 && m.screen() == MenuView::Tab);
    CHECK(m.data().options.raceInfo && Near(m.data().options.brightness, 1.0f) && m.data().options.music == 0 && !m.data().options.performance);

    // Controls: the picture of the pad, then the three switches.
    press(kMenuUp);
    press(kMenuAccept);
    press(kMenuAccept);
    CHECK(m.screen() == MenuView::PadLayout);
    // "Custom Config": Square opens it, Circle goes back to the picture.
    press(kMenuTarget);
    CHECK(m.screen() == MenuView::CustomConfig && m.selection() == 0 && m.data().controls.IsDefault());
    press(kMenuAccept);
    CHECK(m.capturingButton());
    const auto take = [&](uint32_t button, uint32_t key) {
        m.SetPadPressed(button);
        const MenuEvent e = press(key);
        m.SetPadPressed(0u);
        return e;
    };
    CHECK(press(kMenuBack).kind == MenuEventKind::None && m.capturingButton()); // no button seen: it goes on waiting
    CHECK(take(platform::kPadL1, kMenuPrevTab).kind == MenuEventKind::None && m.popup() == MenuPopup::KeyUsed && !m.capturingButton() &&
          m.data().controls.IsDefault()); // the brake has it
    press(kMenuAccept);
    CHECK(m.popup() == MenuPopup::None && m.screen() == MenuView::CustomConfig);
    press(kMenuAccept);
    CHECK(take(platform::kPadStart, kMenuStart).kind == MenuEventKind::None && !m.capturingButton() && m.data().controls.IsDefault());
    CHECK(m.screen() == MenuView::CustomConfig); // START cancels, it does not close the menu
    press(kMenuAccept);
    CHECK(take(platform::kPadBack, kMenuBack).kind == MenuEventKind::None); // Circle is the GPS button: refused
    press(kMenuAccept);
    press(kMenuAccept);
    CHECK(take(platform::kPadUp, kMenuUp).kind == MenuEventKind::SetControls &&
          m.data().controls.Of(ControlAction::Accelerate) == platform::kPadUp && m.selection() == 0);
    press(kMenuUp); // goes round: "Default controls"
    CHECK(m.selection() == kControlActions);
    CHECK(press(kMenuAccept).kind == MenuEventKind::SetControls && m.data().controls.IsDefault());
    CHECK(press(kMenuAccept).kind == MenuEventKind::None);
    press(kMenuBack);
    CHECK(m.screen() == MenuView::PadLayout);
    // "L + START: Change camera" is on the picture until the view has a button of its own
    const size_t withPair = quads();
    CHECK(withPair > 0u);
    press(kMenuTarget);
    while (m.selection() != static_cast<int32_t>(ControlAction::View)) // the list opens where it was left
        press(kMenuDown);
    press(kMenuAccept);
    CHECK(take(platform::kPadUp, kMenuUp).kind == MenuEventKind::SetControls && m.data().controls.Of(ControlAction::View) == platform::kPadUp);
    press(kMenuBack);
    CHECK(m.screen() == MenuView::PadLayout && quads() < withPair);
    press(kMenuTarget);
    while (m.selection() != kControlActions)
        press(kMenuDown);
    press(kMenuAccept);
    press(kMenuBack);
    CHECK(m.screen() == MenuView::PadLayout && quads() == withPair);
    press(kMenuBack);
    press(kMenuDown);
    press(kMenuAccept);
    press(kMenuDown);
    press(kMenuLeft);
    CHECK(m.screen() == MenuView::ControlSettings && m.data().options.invertCameraX && !m.data().options.invertCameraY);
    press(kMenuAccept);
    CHECK(m.screen() == MenuView::Controls);
    press(kMenuBack);

    // Bonus codes: wrong, erased, right.
    m.Show(MenuTab::Options, MenuView::BonusCodes, 0);
    press(kMenuAccept);
    CHECK(m.screen() == MenuView::BonusEntry && m.selection() == 0 && press(kMenuErase).sound == MenuSoundCue::Invalid);
    for (int i = 0; i < 8; ++i)
        press(kMenuAccept);
    CHECK(press(kMenuAccept).sound == MenuSoundCue::Invalid); // eight digits at most
    press(kMenuLeft);                                         // round to VALID
    CHECK(press(kMenuAccept).kind == MenuEventKind::None && m.popup() == MenuPopup::BonusFailed);
    press(kMenuLeft);
    press(kMenuAccept);
    CHECK(m.popup() == MenuPopup::None && m.screen() == MenuView::BonusEntry); // once more
    for (int i = 0; i < 8; ++i)
        press(kMenuErase);
    for (int i = 0; i < 5; ++i)
        press(kMenuRight);
    press(kMenuAccept); // 4
    press(kMenuLeft);
    press(kMenuLeft);
    press(kMenuAccept); // 2
    for (int i = 0; i < 3; ++i)
        press(kMenuLeft);
    ev = press(kMenuAccept);
    CHECK(ev.kind == MenuEventKind::BonusCode && ev.value == 1 && m.popup() == MenuPopup::BonusWon && m.data().bonuses[1].unlocked && quads() > 0u);
    press(kMenuAccept);
    CHECK(m.popup() == MenuPopup::None && m.screen() == MenuView::Tab);
    UnlockBonus(w.src, 0u, &w.profile);
    UnlockBonus(w.src, 1u, &w.profile);
    BuildMenuGameData(w.src, MenuMode::Camp, 0u, 11u, &d);
    CHECK(w.profile.bonusCodes == 3u && d.vehicles[0].liverySets == 9 && d.driver.liveries[2].unlocked && d.bonuses[0].unlocked);

    // Credits: only the button that accepts leaves them, or their end.
    m.Show(MenuTab::Options, MenuView::Credits, 0);
    press(0u);
    const size_t before = quads();
    for (int i = 0; i < 60; ++i)
        press(0u);
    CHECK(quads() > before);
    press(kMenuBack);
    CHECK(m.screen() == MenuView::Credits);
    press(kMenuAccept);
    CHECK(m.screen() == MenuView::Tab);
    m.Show(MenuTab::Options, MenuView::Credits, 0);
    m.Step(l, 0u, 1000.0f);
    CHECK(m.screen() == MenuView::Tab);

    // Every volume step survives the profile's percent, and the profile keeps all of it.
    MenuOptions o;
    o.raceInfo = o.speedMeter = o.vibration = o.navigator = false;
    o.invertCameraY = true;
    o.performance = true;
    o.brightness = 1.5f;
    for (int32_t i = 0; i <= 16; ++i)
    {
        o.sound = i;
        o.music = 16 - i;
        o.musicChoice = i % 4;
        o.mineVolume = i % kMineVolumeCount;
        StoreMenuOptions(o, &w.profile.options);
        CHECK(MenuOptionsOf(w.profile.options) == o);
    }
    const std::string path = fuelgx::test::TmpFile("fuelgx_menu_test_options.sav");
    PlayerProfileSave q;
    CHECK(SavePlayerProfileToFile(path.c_str(), w.profile) && LoadPlayerProfileFromFile(path.c_str(), &q));
    std::remove(path.c_str());
    MenuOptions r = MenuOptionsOf(q.options);
    CHECK(Near(r.brightness, 1.5f) && q.bonusCodes == 3u);
    r.brightness = o.brightness;
    CHECK(r == o);
    TestQualityBits(path, w.profile);
}

// The save before is kept, and one that cannot be read is put aside instead of being written over.
void TestSaveIsSafe()
{
    const std::string path = fuelgx::test::TmpFile("fuelgx_menu_test_safe.sav");
    const auto clean = [&] {
        for (const char* end : {"", ".new", ".bak", ".unreadable"})
            std::remove((path + end).c_str());
    };
    const auto put = [&](const std::string& at, const char* text) {
        if (FILE* f = std::fopen(at.c_str(), "wb"))
        {
            std::fputs(text, f);
            std::fclose(f);
        }
    };
    const auto exists = [](const std::string& at) {
        FILE* f = std::fopen(at.c_str(), "rb");
        if (f)
            std::fclose(f);
        return f != nullptr;
    };
    clean();
    PlayerProfileSave p, q;
    CHECK(!LoadPlayerProfileFromFile(path.c_str(), &q) && !exists(path + ".unreadable"));
    p.totalFuel = 1u;
    CHECK(SavePlayerProfileToFile(path.c_str(), p));
    p.totalFuel = 2u;
    CHECK(SavePlayerProfileToFile(path.c_str(), p) && !exists(path + ".new"));
    CHECK(LoadPlayerProfileFromFile(path.c_str(), &q) && q.totalFuel == 2u);
    put(path + ".new", "cut off"); // the power went while the next save was written
    CHECK(LoadPlayerProfileFromFile(path.c_str(), &q) && q.totalFuel == 2u);
    std::remove(path.c_str()); // or between the two moves
    CHECK(LoadPlayerProfileFromFile(path.c_str(), &q) && q.totalFuel == 1u);
    put(path, "of another version");
    CHECK(LoadPlayerProfileFromFile(path.c_str(), &q) && q.totalFuel == 1u);
    CHECK(exists(path + ".unreadable") && !exists(path));
    clean();
}

// The port's entries: the page "Weather" in the options and the custom race in the pause menu of the free ride.
void TestPortEntries()
{
    World w;
    const std::string text = Script();
    MenuScript script;
    CHECK(script.OpenMemory(text.data(), text.size()));
    const MenuFont font = Font();
    MenuLayout l;
    l.small = l.big = &font;
    l.text = &TextOf;
    l.user = &w.texts;
    MenuScreens m(&script, &TextOf, &w.texts);
    MenuGameData d;
    BuildMenuGameData(w.src, MenuMode::FreeRide, 0u, 11u, &d);
    d.options.daytime = 23 * 60;
    m.Open(std::move(d));
    const auto press = [&](uint32_t key) { return m.Step(l, key, 1.0f / 30.0f); };

    // Pause in the free ride: CREATE RACE after CHANGE CAMP.
    for (int i = 0; i < 3; ++i)
        press(kMenuDown);
    CHECK(press(kMenuAccept).kind == MenuEventKind::PlaceRace);
    // Not in a camp's menu: the entry there is the next one of the original.
    BuildMenuGameData(w.src, MenuMode::Camp, 0u, 11u, &d);
    d.options.daytime = 23 * 60;
    m.Open(std::move(d));
    for (int i = 0; i < 3; ++i)
        press(kMenuDown);
    CHECK(press(kMenuAccept).kind != MenuEventKind::PlaceRace);
    press(kMenuBack);

    // Options: WEATHER after AUDIO; the weather goes round, the time in steps of an hour and a half past midnight.
    m.Show(MenuTab::Options, MenuView::Tab, 0);
    for (int i = 0; i < 3; ++i)
        press(kMenuDown);
    press(kMenuAccept);
    CHECK(m.screen() == MenuView::Conditions && m.selection() == 0);
    MenuEvent ev = press(kMenuLeft);
    CHECK(ev.kind == MenuEventKind::SetOptions && ev.extra == 0 && m.data().options.weather == 6);
    press(kMenuRight);
    CHECK(m.data().options.weather == 0);
    press(kMenuDown);
    CHECK(press(kMenuDown).sound == MenuSoundCue::None && m.selection() == 1); // two rows
    press(kMenuRight);
    CHECK(m.data().options.daytime == 30);
    press(kMenuBack);
    press(kMenuLeft);
    ev = press(kMenuAccept);
    CHECK(ev.kind == MenuEventKind::SetOptions && ev.extra == 1 && m.screen() == MenuView::Tab && m.data().options.daytime == 23 * 60);
}

// Values, camera and follower of the garage preview.
void TestStage()
{
    MenuStageValues v;
    const char text[] = "// comment\r\nPP 62 0.5\r\nPP 68 .25\r\nPP 301 -2\r\nPP 314 3.5\r\nPP 64 nonsense\r\nPP 9999 1\r\nPX 65 9\r\nPP 72 .1\r\nPP 63 9.5\r\nPP 73 4";
    v.Parse(text, sizeof(text) - 1u);
    CHECK(Near(v.lift, 0.5f) && Near(v.vehicleRect[0], 0.25f) && Near(v.driver[0][1], -2.0f) && Near(v.driver[4][2], 3.5f));
    CHECK(Near(v.direct, 0.4f) && Near(v.sky, 0.6f) && Near(v.vehicleTilt, 0.1f) && Near(v.hour, 9.5f)); // unreadable and foreign lines change nothing

    // The object's origin lands in the middle of the rectangle, at its distance.
    const auto project = [](const MenuStageCamera& c, const Vec3f& p, float out[3]) {
        const float* w = c.world.m;
        const float d[3] = {p.x - w[12], p.y - w[13], p.z - w[14]};
        float view[3];
        for (int i = 0; i < 3; ++i)
            view[i] = d[0] * w[4 * i] + d[1] * w[4 * i + 1] + d[2] * w[4 * i + 2];
        const float* m = c.projection.m;
        const float q = view[2] * m[11];
        out[0] = (view[0] * m[0] + view[2] * m[8]) / q;
        out[1] = (view[1] * m[5] + view[2] * m[9]) / q;
        out[2] = view[2];
    };
    const float rect[4] = {0.4f, 1.0f, 0.0f, 0.9f};
    float p[3];
    for (float tilt : {0.0f, 0.35f})
    {
        const MenuStageCamera c = MakeMenuStageCamera({0.0f, 0.0f, 4.0f}, tilt, 1.65f, rect, 1280.0f, 720.0f);
        project(c, {0.0f, 0.0f, 0.0f}, p);
        CHECK(Near(p[0], 0.4f) && Near(p[1], 0.1f) && Near(p[2], 4.0f)); // x = 70 %, y = 45 % from the top
        project(c, {0.0f, 1.0f, 0.0f}, p);
        CHECK(p[1] > 0.1f && (tilt == 0.0f ? Near(p[2], 4.0f) : p[2] < 4.0f)); // the top leans towards the camera
    }
    // A taller screen keeps the 16:9 picture: same x, y nearer to the middle.
    project(MakeMenuStageCamera({0.0f, 0.0f, 4.0f}, 0.0f, 1.65f, rect, 960.0f, 720.0f), {0.0f, 0.0f, 0.0f}, p);
    CHECK(Near(p[0], 0.4f) && Near(p[1], 0.075f));

    // Depth: in front of anything the world has drawn (its near plane is at 0.5 m), and nearer points stay nearer.
    const Mat4 stage = MakeMenuStageCamera({0.0f, 0.0f, 4.0f}, 0.0f, 1.65f, rect, 960.0f, 544.0f).projection;
    const auto depth = [](const Mat4& m, float z) { return (z * m.m[10] + m.m[14]) / (z * m.m[11] + m.m[15]); };
    CHECK(depth(stage, 1.0f) > 0.0f && depth(stage, 2.0f) < depth(stage, 8.0f) && depth(stage, 100.0f) <= kMenuStageDepthShare);
    CHECK(depth(axes::PerspectiveProjection(1.0f, 1.0f, 0.5f, 1000.0f), 0.6f) > kMenuStageDepthShare);

    CHECK(Near(MenuStageFollow(1.1f, 0.0f), 0.0f) && MenuStageFollow(1.1f, 10.0f) > 0.999f);
    const float once = MenuStageFollow(1.1f, 1.0f / 30.0f), half = MenuStageFollow(1.1f, 1.0f / 60.0f);
    CHECK(Near(1.0f - (1.0f - half) * (1.0f - half), once)); // does not depend on the frame rate
}

void TestRaceDisplay()
{
    CHECK(RaceInfoPageFor(1u) == RaceInfoPage::AtoB && RaceInfoPageFor(2u) == RaceInfoPage::Checkpoint);
    CHECK(RaceInfoPageFor(6u) == RaceInfoPage::Circuit && RaceInfoPageFor(13u) == RaceInfoPage::CatchIA);

    const float metres[8] = {100.0f, 150.0f, 200.0f, 250.0f, 300.0f, 350.0f, 400.0f, 450.0f};
    RaceRankingRow rows[4];
    SelectRaceRankingRows(1u, metres, 8u, rows); // leading: the player and the one behind
    CHECK(rows[0].player && rows[0].metres == 100 && rows[1].rank == 2u && rows[1].metres == 50 && rows[2].rank == 0u);
    SelectRaceRankingRows(2u, metres, 8u, rows);
    CHECK(rows[0].rank == 1u && rows[1].player && rows[2].rank == 3u && rows[3].rank == 0u);
    SelectRaceRankingRows(7u, metres, 8u, rows);
    CHECK(rows[0].rank == 1u && rows[1].rank == 6u && rows[2].player && rows[3].rank == 8u);
    CHECK(rows[0].metres == 300 && rows[1].metres == 50 && rows[2].metres == 400 && rows[3].metres == 50);
    SelectRaceRankingRows(8u, metres, 8u, rows); // last: nobody behind
    CHECK(rows[2].player && rows[3].rank == 0u);

    // Anchor 3 is the safe edge of the screen itself: on 16:9 the same as anchor 1.
    MenuLayout layout;
    MenuPage page;
    MenuItem item;
    item.kind = MenuItemKind::FillRect;
    item.w = item.h = 10.0f;
    item.fill[0] = {1.0f, 1.0f, 1.0f, 1.0f};
    std::vector<MenuQuad> quads;
    item.anchorV = 3u;
    BuildMenuItem(layout, page, item, &quads);
    CHECK(quads.size() == 1u && Near(quads[0].y[0], layout.MarginY()));

    // A scrolling text built once and shifted is the same as one built at that scroll position.
    MenuFont font;
    std::vector<MenuGlyph> glyphs;
    for (uint32_t ch : {'A', 'B', 'E'})
        glyphs.push_back({ch, 0u, 0.0f, 0.0f, 0.0f, 20.0f, 30.0f});
    font.Set(std::move(glyphs));
    layout.small = layout.big = &font;
    MenuItem name;
    name.kind = MenuItemKind::Label;
    name.clip = true;
    name.style = 6; // plain italic
    name.x = 100.0f, name.w = 60.0f, name.h = 30.0f;
    name.ink[0] = {1.0f, 1.0f, 1.0f, 1.0f};
    name.hasText = true;
    name.text = "ABABAB";
    for (const float scroll : {60.0f, 12.5f, 0.0f, -33.0f, -90.0f})
    {
        name.scroll = scroll;
        std::vector<MenuQuad> direct, base, shifted;
        BuildMenuItem(layout, page, name, &direct);
        layout.scrollBase = true;
        BuildMenuItem(layout, page, name, &base);
        layout.scrollBase = false;
        ScrollMenuQuads(layout, page, name, base, &shifted);
        CHECK(base.size() == 6u && direct.size() == shifted.size());
        for (size_t i = 0u; i < std::min(direct.size(), shifted.size()); ++i)
        {
            CHECK(Near(direct[i].u0, shifted[i].u0) && Near(direct[i].u1, shifted[i].u1));
            for (int k = 0; k < 4; ++k)
                CHECK(Near(direct[i].x[k], shifted[i].x[k]) && Near(direct[i].y[k], shifted[i].y[k]));
        }
    }

    char text[32];
    FormatRaceDistance(12345.6f, false, text, sizeof(text));
    CHECK(std::strcmp(text, "12.345 km") == 0);
    FormatRaceTime(0.93f, text, sizeof(text));
    CHECK(std::strcmp(text, "00:00:00:93") == 0);
}

// The pages after a race: their order and what the reward page shows (0x004BA590, 0x004B4220).
void TestResults()
{
    std::string s = "// made up\r\n";
    for (const char* page : {"endrace_tache_tribal", "end_race_infos", "BandeauHelp", "CareerRaceYouWin2", "CareerRaceYouLose2",
                             "ChallengeYouWin2", "ChallengeYouLose2", "EditedRaceYouWin", "EndRaceFuelChallengeReward", "EndRace_WhatNext2"})
    {
        s += std::string("CreatePage ") + page + "\r\n" + Image(page, "ITEM_ID_BACK", "GROUP_GLOBAL", "0 0 100 50");
        if (std::strcmp(page, "end_race_infos") == 0)
            s += "AddMenuItemImage end_race_infos ITEM_ID_PANEL GROUP_GLOBAL \"PANEL\" \"PANEL\" 0 0 100 50 0 0 255:10:20:30 255:255:255:255 128:255:0:0 1 1 0 0 \"PANEL\"\r\n";
        if (std::strcmp(page, "EndRaceFuelChallengeReward") == 0)
            s += Label("LabelDyn", page, "ITEM_ID_FUEL_WON", "0 0 100 20", 1309);
    }
    s += "CreatePage race_reward\r\n";
    for (int i = 1; i <= 4; ++i)
    {
        const std::string n = std::to_string(i), group = "GROUP_BARRE" + n;
        s += Image("race_reward", ("ITEM_ID_BARRE_STATE" + n).c_str(), group.c_str(), "0 0 100 30");
        s += Image("race_reward", ("ITEM_ID_MEDAL_SLOT" + n).c_str(), group.c_str(), "0 0 50 50");
        s += Label("LabelDyn", "race_reward", ("ITEM_ID_FUEL_REWARD" + n).c_str(), "0 0 100 20", 0);
    }
    s += "CreatePage race_ranking_win\r\n";
    for (int i = 1; i <= RaceResults::kRankingRows; ++i)
        s += Image("race_ranking_win", ("ITEM_ID_PLAYER_VEHICLE" + std::to_string(i)).c_str(), ("GROUP_PLAYER" + std::to_string(i)).c_str(), "0 0 100 30");
    MenuScript script;
    CHECK(script.OpenMemory(s.data(), s.size()));
    RaceResults results(&script, nullptr, nullptr);

    RaceResultData d;
    d.won = true;
    d.reward[0] = RaceRewardState::NotWon;
    d.reward[1] = RaceRewardState::New;
    d.reward[2] = RaceRewardState::Earlier;
    d.fuel[0] = 900, d.fuel[1] = 600, d.fuel[2] = 300;
    CHECK(d.FuelWon() == 600 && d.StarsWon() == 1);
    results.Open(RaceResultData(d));
    CHECK(results.phase() == RaceResultPhase::Summary);
    CHECK(results.Step(kMenuBack) == RaceResultAction::None && results.phase() == RaceResultPhase::Summary);
    results.Step(kMenuAccept);
    CHECK(results.phase() == RaceResultPhase::Ranking);
    results.Step(kMenuAccept);
    CHECK(results.phase() == RaceResultPhase::Reward);
    std::vector<uint32_t> onPage;
    results.CollectMaterials(&onPage);
    CHECK(std::find(onPage.begin(), onPage.end(), MenuNameId("PANEL")) != onPage.end());
    const auto item = [&results](const char* name) { return results.Page("race_reward")->Find(name); };
    CHECK(!item("ITEM_ID_BARRE_STATE1")->visible && !item("ITEM_ID_MEDAL_SLOT1")->visible);
    CHECK(item("ITEM_ID_BARRE_STATE2")->visible && item("ITEM_ID_MEDAL_SLOT2")->visible);
    CHECK(item("ITEM_ID_MEDAL_SLOT2")->material[0] == MenuNameId("MAP_CAREER_SILVER_ICON"));
    // Won before: the grey medal without the lit row.
    CHECK(!item("ITEM_ID_BARRE_STATE3")->visible && item("ITEM_ID_MEDAL_SLOT3")->visible);
    CHECK(item("ITEM_ID_MEDAL_SLOT3")->material[0] == MenuNameId("MEDAL_BRONZE_GRISE"));
    CHECK(item("ITEM_ID_BARRE_STATE4")->visible && item("ITEM_ID_FUEL_REWARD4")->text == "600");
    results.Step(kMenuAccept);
    CHECK(results.phase() == RaceResultPhase::WhatNext);
    CHECK(results.Step(kMenuAlt) == RaceResultAction::Camp && !results.isOpen());

    // A lost career race has its ranking and its reward page too, without anything new on it.
    d.won = false;
    d.reward[1] = RaceRewardState::NotWon;
    results.Open(RaceResultData(d));
    CHECK(results.Step(kMenuAccept, true) == RaceResultAction::None && results.phase() == RaceResultPhase::Summary); // film of a wreck
    results.Step(kMenuAccept);
    CHECK(results.phase() == RaceResultPhase::Ranking);
    results.Step(kMenuAccept);
    CHECK(results.phase() == RaceResultPhase::Reward);
    CHECK(!item("ITEM_ID_BARRE_STATE2")->visible && !item("ITEM_ID_MEDAL_SLOT2")->visible && !item("ITEM_ID_BARRE_STATE4")->visible);
    CHECK(item("ITEM_ID_MEDAL_SLOT3")->visible);
    results.Step(kMenuAccept);
    CHECK(results.phase() == RaceResultPhase::WhatNext);
    CHECK(results.Step(kMenuErase) == RaceResultAction::Retry);
    d.reward[1] = RaceRewardState::New;

    // What the win opens comes between the reward and "what next", one page each.
    d.won = true;
    d.unlocks = {{RaceUnlockKind::Camps, ""}, {RaceUnlockKind::Gear, "HELMET"}};
    d.newCamps = {"ONE", "TWO"};
    d.campLevel = 3;
    results.Open(RaceResultData(d));
    for (int i = 0; i < 3; ++i)
        results.Step(kMenuAccept);
    CHECK(results.phase() == RaceResultPhase::Unlock);
    const auto map = [&results](const char* name) { return results.Page("EndRace_Event_Unlocked2")->Find(name); };
    if (map("ITEM_ID_MAP"))
    {
        CHECK(map("ITEM_ID_MAP")->material[0] == MenuNameId("3A") && map("ITEM_ID_MAP_2")->material[0] == MenuNameId("3B"));
        CHECK(map("ITEM_ID_HUB_NAME2")->visible && !map("ITEM_ID_HUB_NAME3")->visible);
        results.Animate(0.3926991f); // half a turn of the pulse
        CHECK(map("ITEM_ID_MAP_2")->alpha < 0.01f);
    }
    results.Step(kMenuAccept);
    CHECK(results.phase() == RaceResultPhase::Unlock);
    results.Step(kMenuAccept);
    CHECK(results.phase() == RaceResultPhase::WhatNext);
    d.unlocks.clear();

    // A challenge never shows a ranking. Its fuel page comes only when it pays now, alone and with the plain amount.
    d.won = true;
    d.kind = RaceResultKind::Challenge;
    for (RaceRewardState& state : d.reward)
        state = RaceRewardState::NotWon;
    d.reward[0] = RaceRewardState::New;
    d.fuel[0] = 4000, d.fuelTotal = 4500;
    results.Open(RaceResultData(d));
    results.Step(kMenuAccept);
    CHECK(results.phase() == RaceResultPhase::Reward);
    CHECK(results.Page("EndRaceFuelChallengeReward")->Find("ITEM_ID_FUEL_WON")->text == "+4000");
    results.CollectMaterials(&onPage);
    CHECK(std::find(onPage.begin(), onPage.end(), MenuNameId("PANEL")) == onPage.end());
    results.Step(kMenuAccept);
    CHECK(results.phase() == RaceResultPhase::WhatNext);
    d.won = false;
    results.Open(RaceResultData(d));
    results.Step(kMenuAccept);
    CHECK(results.phase() == RaceResultPhase::WhatNext);
    d.won = true;
    d.reward[0] = RaceRewardState::Earlier;
    CHECK(d.StarsWon() == 0);
    results.Open(RaceResultData(d));
    results.Step(kMenuAccept);
    CHECK(results.phase() == RaceResultPhase::WhatNext);
    CHECK(results.Step(kMenuAccept) == RaceResultAction::FreeRide);
    d.kind = RaceResultKind::Custom;
    results.Open(RaceResultData(d));
    results.Step(kMenuAccept);
    CHECK(results.phase() == RaceResultPhase::WhatNext);
    results.Close();

    // Prepared at the start of the race: every picture of every page is named, and the pages come out the same afterwards.
    RaceResultData lost;
    d.kind = RaceResultKind::Career;
    d.reward[0] = RaceRewardState::NotWon;
    d.reward[1] = RaceRewardState::New;
    d.reward[2] = RaceRewardState::Earlier;
    d.unlocks = {{RaceUnlockKind::Camps, ""}};
    for (uint32_t i = 0u; i < 8u; ++i)
        d.ranking.push_back({"R", 0.0f, i == 1u, 900u + i});
    MenuLayout layout;
    std::vector<uint32_t> materials, shown;
    std::vector<MenuQuad> quads, before, after;
    const auto walk = [&](const RaceResultData& r, std::vector<MenuQuad>* out) {
        std::vector<MenuQuad> page;
        out->clear();
        results.Open(RaceResultData(r));
        for (;;)
        {
            results.CollectMaterials(&shown);
            for (uint32_t id : shown)
                CHECK(materials.empty() || std::find(materials.begin(), materials.end(), id) != materials.end());
            results.Build(layout, &page);
            out->insert(out->end(), page.begin(), page.end());
            if (results.phase() == RaceResultPhase::WhatNext)
                break;
            results.Step(kMenuAccept);
        }
        results.Close();
    };
    walk(d, &before);
    RaceResultData atStart = d; // the player is last on the grid
    std::swap(atStart.ranking[1], atStart.ranking[7]);
    results.Prepare({lost, atStart}, layout, &materials, &quads);
    CHECK(!results.isOpen() && !materials.empty());
    for (uint32_t i = 0u; i < 8u; ++i)
        CHECK(std::find(materials.begin(), materials.end(), 900u + i) != materials.end());
    CHECK(std::find(materials.begin(), materials.end(), MenuNameId("MAP_CAREER_SILVER_ICON")) != materials.end());
    CHECK(std::find(materials.begin(), materials.end(), MenuNameId("MEDAL_BRONZE_GRISE")) != materials.end());
    script.OpenMemory("", 0u); // nothing is read any more
    walk(lost, &after);
    walk(d, &after);
    CHECK(after.size() == before.size());
    for (size_t i = 0u; i < std::min(after.size(), before.size()); ++i)
        CHECK(after[i].id == before[i].id && Near(after[i].x[1], before[i].x[1]) && Near(after[i].color.a, before[i].color.a));
}

// A save from before the profile pages (version 5): everything is kept, the new counters start at zero.
void TestProfileOldSave()
{
    PlayerProfileSave p;
    p.totalFuel = 4321u;
    p.totalDistanceMeters = 98765.5f;
    p.longestJumpMeters = 61.5f;
    p.maxAirTimeSec = 2.25f;
    p.MarkVistaDiscovered(94u);
    p.vehiclePaint[127] = 4u;
    p.driverSkin = 2u;
    CourseRecordSave r;
    r.courseCrc = 77u;
    r.careerStarsEarned = 3u;
    p.records = {r};
    p.stats.playedSeconds = 7322u;
    p.stats.freeRideMeters = 11u;
    p.stats.raceMeters = 12u;
    p.stats.onRoadMeters = 13u;
    p.stats.offRoadMeters = 14u;
    p.stats.peakSpeedMps = 41.5f;
    p.stats.heliportUses = 6u;
    p.stats.vehicleMeters[127] = 15u;
    const std::string path = fuelgx::test::TmpFile("fuelgx_menu_test_old.sav");
    PlayerProfileSave q;
    CHECK(SavePlayerProfileToFile(path.c_str(), p) && LoadPlayerProfileFromFile(path.c_str(), &q));
    CHECK(q.stats.playedSeconds == 7322u && q.stats.freeRideMeters == 11u && q.stats.raceMeters == 12u && q.stats.onRoadMeters == 13u);
    CHECK(q.stats.offRoadMeters == 14u && Near(q.stats.peakSpeedMps, 41.5f) && q.stats.heliportUses == 6u && q.stats.vehicleMeters[127] == 15u);

    // The same profile as version 5 wrote it: without the block of the counters.
    std::string file;
    if (FILE* f = std::fopen(path.c_str(), "rb"))
    {
        char b[8192];
        for (size_t n; (n = std::fread(b, 1u, sizeof(b), f)) > 0u;)
            file.append(b, n);
        std::fclose(f);
    }
    constexpr size_t kHeader = 32u, kFixedV5 = 2096u, kRecord = 12u;
    // Version 7 has race slots 128 bytes longer, and behind the v5 block the counters, the seen tutorials and the reserve.
    constexpr size_t kGrowth = 10u * 128u, kSince = kProfileStatsBytes + 4u + kProfileReserveBytes;
    CHECK(file.size() == kHeader + kFixedV5 + kGrowth + kSince + kRecord);
    if (file.size() != kHeader + kFixedV5 + kGrowth + kSince + kRecord)
        return;
    file.erase(kHeader + kFixedV5 + kGrowth, kSince);
    for (size_t slot = 10u; slot-- > 0u;)
        file.erase(kHeader + 172u + 32u + slot * 288u + 8u + 128u, 128u);
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = kHeader; i < file.size(); ++i)
    {
        crc ^= static_cast<uint8_t>(file[i]);
        for (int b = 0; b < 8; ++b)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
    }
    const uint32_t version = kProfileSaveVersionV5, size = static_cast<uint32_t>(kFixedV5 + kRecord);
    crc = ~crc;
    std::memcpy(&file[4], &version, 4u);
    std::memcpy(&file[12], &crc, 4u);
    std::memcpy(&file[16], &size, 4u);
    if (FILE* f = std::fopen(path.c_str(), "wb"))
    {
        std::fwrite(file.data(), 1u, file.size(), f);
        std::fclose(f);
    }
    PlayerProfileSave old;
    CHECK(LoadPlayerProfileFromFile(path.c_str(), &old));
    std::remove(path.c_str());
    CHECK(old.totalFuel == 4321u && Near(old.totalDistanceMeters, 98765.5f) && Near(old.longestJumpMeters, 61.5f) && Near(old.maxAirTimeSec, 2.25f));
    CHECK(old.IsVistaDiscovered(94u) && old.vehiclePaint[127] == 4u && old.driverSkin == 2u);
    CHECK(old.records.size() == 1u && old.records[0].courseCrc == 77u && old.records[0].careerStarsEarned == 3u);
    CHECK(old.stats.playedSeconds == 0u && old.stats.freeRideMeters == 0u && old.stats.peakSpeedMps == 0.0f &&
          old.stats.heliportUses == 0u && old.stats.vehicleMeters[127] == 0u);
}

void TestProfileCounters()
{
    ProfileStats s;
    for (int i = 0; i < 600; ++i)
    {
        CountPlayedTime(s, 1.0f / 30.0f);
        CountDriving(s, 0.4f, 12.0f, 3u, i >= 300, i % 2 == 0);
    }
    CountDriving(s, -5.0f, 9.0f, 500u, false, false);
    CHECK(s.playedSeconds >= 19u && s.playedSeconds <= 20u);
    CHECK(s.freeRideMeters >= 119u && s.freeRideMeters <= 120u && s.raceMeters >= 119u && s.raceMeters <= 120u);
    CHECK(s.onRoadMeters >= 119u && s.offRoadMeters >= 119u && s.vehicleMeters[3] >= 239u && Near(s.peakSpeedMps, 12.0f));
}

void TestProfilePages()
{
    World w;
    const std::string pois = "AddTypePointOfInterest \"VP\" 3900 1 2 \"First_VP_1\" \"First\"\n"
                             "AddTypePointOfInterest \"VP\" 3901 3 4 \"Second_VP_1\" \"Second\"\n";
    CHECK(ParsePoiFromTscText(pois.data(), pois.size(), &w.career) == 2u);
    const auto build = [&w]() {
        MenuGameData d;
        BuildMenuGameData(w.src, MenuMode::FreeRide, 0u, 11u, &d);
        return d;
    };
    const auto list = [](const MenuGameData& d, MenuList l) { return d.profile.lists[static_cast<int>(l)]; };
    MenuGameData d = build();
    const MenuProfile& m = d.profile;
    // Vehicles without a livery that is not a bonus are not counted; the zone of the quad is closed.
    CHECK(m.vehicles.have == 1 && m.vehicles.of == 1 && m.liveries.have == 1 && m.liveries.of == 2);
    CHECK(m.zones.have == 1 && m.zones.of == 2 && m.racesFinished.of == 3 && m.stars.of == 9 && m.challenges.of == 3);
    CHECK(m.gear.have == 1 && m.gear.of == 3 && m.vistas.have == 0 && m.vistas.of == 2);
    CHECK(m.favourite && std::strcmp(m.favourite, "The Bike") == 0); // nothing driven yet: the one in use
    CHECK(list(d, MenuList::Vehicles).size() == 4u && list(d, MenuList::Vehicles)[0].heading && list(d, MenuList::Vehicles)[0].bright != 0u);
    CHECK(list(d, MenuList::Vehicles)[1].bright != 0u && list(d, MenuList::Vehicles)[2].left == nullptr && list(d, MenuList::Vehicles)[2].right == nullptr);
    CHECK(list(d, MenuList::Career).size() == 5u && list(d, MenuList::Career)[1].left && list(d, MenuList::Career)[4].left == nullptr);
    CHECK(list(d, MenuList::Challenges).size() == 5u && list(d, MenuList::Vista).size() == 4u && list(d, MenuList::Vista)[1].left == nullptr);
    CHECK(list(d, MenuList::Pilot).size() == 2u && list(d, MenuList::Pilot)[1].left == nullptr);
    { // Spotted, not found: name and zone, dim; the counts stay.
        const uint64_t was = w.profile.spottedLiveriesMask[0];
        w.profile.spottedLiveriesMask[0] = ~uint64_t{0u};
        const MenuGameData seen = build();
        const MenuListLine line = list(seen, MenuList::Vehicles)[2];
        CHECK(line.left && line.right && line.bright == 0u && seen.profile.liveries.have == 1);
        w.profile.spottedLiveriesMask[0] = was;
    }

    w.profile.stats.vehicleMeters[10] = 5u;
    w.profile.stats.playedSeconds = 90u;
    w.profile.MarkVistaDiscovered(0u);
    CourseRecordSave a, b;
    a.courseCrc = ConstZounaNameId("Race A");
    a.careerStarsEarned = 2u;
    b.courseCrc = ConstZounaNameId("Race B");
    b.careerStarsEarned = 3u;
    b.medal = 3u;
    b.completions = 1u;
    w.profile.records = {a, b};
    w.profile.totalStars = 5u;
    d = build();
    CHECK(std::strcmp(d.profile.favourite, "The Car") == 0 && d.profile.playedSeconds == 90u);
    CHECK(d.profile.racesFinished.have == 2 && d.profile.racesGold.have == 1 && d.profile.vistas.have == 1 && d.profile.gear.have == 2);
    CHECK(list(d, MenuList::Career)[1].medal == 1 && list(d, MenuList::Career)[2].medal == 0 && list(d, MenuList::Career)[4].left != nullptr);
    CHECK(list(d, MenuList::Pilot)[1].left == nullptr || list(d, MenuList::Pilot)[1].bright != 0u);

    MenuScript script;
    const std::string text = Script();
    CHECK(script.OpenMemory(text.data(), text.size()));
    MenuScreens menu(&script, &TextOf, &w.texts);
    menu.Open(std::move(d));
    menu.Show(MenuTab::Profile, MenuView::Tab, 0);
    MenuLayout layout;
    menu.Show(MenuTab::Profile, MenuView::ProfileGeneral, 0);
    menu.Step(layout, kMenuLeft, 0.03f);
    CHECK(menu.selection() == 6); // the pages go round
    menu.Step(layout, kMenuRight, 0.03f);
    CHECK(menu.selection() == 0);
    CHECK(menu.Step(layout, kMenuDown, 0.03f).sound == MenuSoundCue::None); // nothing to scroll
    // A list of seven lines shows six and moves once.
    std::vector<MenuListLine>& career = menu.data().profile.lists[static_cast<int>(MenuList::Career)];
    career.resize(7u);
    menu.Show(MenuTab::Profile, MenuView::ProfileCompletion, 0);
    CHECK(menu.Step(layout, kMenuDown, 0.03f).sound == MenuSoundCue::Move);
    CHECK(menu.Step(layout, kMenuDown, 0.03f).sound == MenuSoundCue::None);
    CHECK(menu.Step(layout, kMenuUp, 0.03f).sound == MenuSoundCue::Move);
    CHECK(menu.Step(layout, kMenuUp, 0.03f).sound == MenuSoundCue::None);
    menu.Step(layout, kMenuBack, 0.03f);
    CHECK(menu.screen() == MenuView::Tab && menu.tab() == MenuTab::Profile);
}

} // namespace

int main()
{
    TestRaceDisplay();
    TestScript();
    TestRaceTypes();
    TestGameData();
    TestProfile();
    TestProfileOldSave();
    TestProfileCounters();
    TestProfilePages();
    TestFlow();
    TestMapOutlineAndMarkers();
    TestMapArithmetic();
    TestMapPage();
    TestEditor();
    TestOptions();
    TestSaveIsSafe();
    TestPortEntries();
    TestStage();
    TestResults();
    TestRaceUnlocks();
    std::printf("menu_test: %d checks, %d failures\n", g_checks, g_fails);
    return g_fails == 0 ? 0 : 1;
}
