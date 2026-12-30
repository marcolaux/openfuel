// Host test of src/vita_platform.* and src/tsc_console.* (Stage E3.3 + E3.4).
//
// 1. Unit-tests platform::Vfs (case-insensitive path resolution, backslash normalization, save dir),
//    controller deadzone / edge transitions, and middleware stubs (SecuROM, XLive, Bink, DirectSound, ODBC, AVI).
// 2. Unit-tests Console_Z (Name_Z CRC32 + acronym aliases, tokenizer, quotes, numeric/bool parsing, comments,
//    #SET/#UNSET/#IF/#IFDEF/#IFNDEF/#ELSE/#ENDIF/#define, BSource/Source recursion & cycle guard, %1/%2 expansion,
//    BigFile & PlayMovie telemetry, graceful unknown commands) on synthetic in-memory scripts.
// 3. When $FUEL_GAME_DIR or $HOME/Projects/fuel-game exists on disk, runs "BSource User.tsc" against the real
//    retail install at runtime (never embeds or quotes retail files). Exits 0 with "SKIPPED" if absent.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include "fuelgx/tsc_console.h"
#include "fuelgx/vita_platform.h"

using namespace fuelgx::platform;
using namespace fuelgx::console;

namespace
{

int g_checks = 0;
int g_fails = 0;

#define CHECK(cond)                                                \
    do                                                             \
    {                                                              \
        ++g_checks;                                                \
        if (!(cond))                                               \
        {                                                          \
            ++g_fails;                                             \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                          \
    } while (0)

bool Near(float a, float b, float eps = 1e-4f)
{
    return std::fabs(a - b) <= eps;
}

bool WriteTextFile(const std::string& path, const std::string& text)
{
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f)
        return false;
    const size_t wr = std::fwrite(text.data(), 1, text.size(), f);
    std::fclose(f);
    return wr == text.size();
}

void TestVfsAndPlatform()
{
    // Path normalization tests.
    CHECK(Vfs::NormalizeVirtualPath("User.tsc") == "User.tsc");
    CHECK(Vfs::NormalizeVirtualPath("GameTsc\\Story\\Init.tsc") == "GameTsc/Story/Init.tsc");
    CHECK(Vfs::NormalizeVirtualPath("/./DATAS//..//DATAS\\\\LMENU.DPC") == "DATAS/LMENU.DPC");
    CHECK(Vfs::NormalizeVirtualPath("DB:>FONTES\\SMALL_FONT") == "FONTES/SMALL_FONT");
    CHECK(Vfs::NormalizeVirtualPath("../../etc/passwd") == "etc/passwd");

    // Temporary synthetic directory tree for case-insensitive VFS tests.
    char tmpl[] = "/tmp/fuelgx_vfs_test_XXXXXX";
    char* tmpRoot = mkdtemp(tmpl);
    CHECK(tmpRoot != nullptr);
    if (!tmpRoot)
        return;

    const std::string root(tmpRoot);
    const std::string subDir = root + "/SubDir";
    const std::string nestedDir = subDir + "/Nested";
    CHECK(mkdir(subDir.c_str(), 0755) == 0);
    CHECK(mkdir(nestedDir.c_str(), 0755) == 0);
    CHECK(WriteTextFile(root + "/user.tsc", "BSource SubDir\\Nested\\Child.tsc ArgOne ArgTwo\n"));
    CHECK(WriteTextFile(nestedDir + "/child.tsc", "PutParameter greeting \"hello %1 %2\"\n"));

    Vfs vfs(root.c_str());
    std::string resolved;
    CHECK(vfs.ResolvePath("User.tsc", &resolved));
    CHECK(vfs.FileExists("USER.TSC"));
    CHECK(vfs.DirExists("subdir/NESTED"));
    CHECK(vfs.FileExists("SUBDIR\\nested\\CHILD.TSC"));
    CHECK(!vfs.FileExists("does_not_exist.tsc"));

    std::string text;
    CHECK(vfs.ReadFileText("User.tsc", &text));
    CHECK(text.find("Child.tsc") != std::string::npos);

    std::vector<uint8_t> bytes;
    CHECK(vfs.ReadFileBytes("subdir\\nested\\CHILD.TSC", &bytes));
    CHECK(bytes.size() == 36);

    CHECK(vfs.EnsureSaveDir("saves"));
    CHECK(vfs.DirExists("SAVES"));

    // High-resolution timer monotonic sanity check.
    const uint64_t t0 = GetProcessTimeMicros();
    const double s0 = GetTimeSeconds();
    SleepMicros(1000);
    const uint64_t t1 = GetProcessTimeMicros();
    const double s1 = GetTimeSeconds();
    CHECK(t1 >= t0);
    CHECK(s1 >= s0);

    // Controller deadzone & edge transition checks.
    float sx = 1.0f, sy = 1.0f;
    ApplyStickDeadzone(128, 128, kDefaultStickDeadzone, &sx, &sy);
    CHECK(Near(sx, 0.0f) && Near(sy, 0.0f));
    ApplyStickDeadzone(140, 128, kDefaultStickDeadzone, &sx, &sy); // inside 0.20 deadzone
    CHECK(Near(sx, 0.0f) && Near(sy, 0.0f));
    ApplyStickDeadzone(255, 128, kDefaultStickDeadzone, &sx, &sy); // full right
    CHECK(Near(sx, 1.0f) && Near(sy, 0.0f));
    ApplyStickDeadzone(128, 1, kDefaultStickDeadzone, &sx, &sy); // full up
    CHECK(Near(sx, 0.0f) && Near(sy, -1.0f));

    CHECK(InitController());
    PadState pad;
    InjectHostPadInput(kPadConfirm | kPadDown, 128, 255);
    CHECK(PollPadState(&pad));
    CHECK(pad.connected);
    CHECK(pad.IsHeld(kPadConfirm) && pad.WasPressed(kPadConfirm));
    CHECK(pad.NavDown() && !pad.NavUp());
    InjectHostPadInput(kPadConfirm, 128, 128);
    CHECK(PollPadState(&pad));
    CHECK(pad.IsHeld(kPadConfirm) && !pad.WasPressed(kPadConfirm));
    CHECK((pad.released & kPadDown) != 0);
    InjectHostPadInput(0, 128, 128);
    CHECK(PollPadState(&pad));

    // Middleware stubs checks.
    stubs::ResetAllMiddlewareStubs();
    CHECK(stubs::InitAllMiddlewareStubs("TEST_PILOT"));
    CHECK(stubs::SecuRomCheck());
    CHECK(stubs::RunningCheck() == 0u);
    CHECK(stubs::IsXLiveSignedIn(0));
    CHECK(!stubs::IsXLiveSignedIn(1));
    CHECK(stubs::GetXLivePeerCount() == 0u);
    CHECK(stubs::GetXLiveState().gamerTag == "TEST_PILOT");
    CHECK(!stubs::IsOdbcEnabled());
    CHECK(!stubs::IsAviCaptureEnabled());
    CHECK(stubs::BinkPlayMovie("VIDEOS\\720P\\Intro.bik"));
    CHECK(stubs::GetBinkState().skippedCount == 1u);
    CHECK(stubs::GetBinkState().skippedMovies.size() == 1u);
    stubs::UpdateDirectSound(1.0f / 60.0f);
    CHECK(stubs::GetSoundState().initialized && stubs::GetSoundState().silentMode);
    CHECK(stubs::GetSoundState().updateTicks == 1u);

    // Cleanup synthetic temp files.
    unlink((nestedDir + "/child.tsc").c_str());
    unlink((root + "/user.tsc").c_str());
    rmdir((root + "/saves").c_str());
    rmdir(nestedDir.c_str());
    rmdir(subDir.c_str());
    rmdir(root.c_str());
}

struct CustomCapture
{
    int calls = 0;
    std::string lastArg1;
    float lastFloat = 0.0f;
    bool lastWasNum = false;
};

bool CmdCustomCapture(Console&, const std::vector<CommandArg>& args, void* ud)
{
    CustomCapture* cap = static_cast<CustomCapture*>(ud);
    ++cap->calls;
    if (args.size() >= 2)
        cap->lastArg1 = args[1].text;
    if (args.size() >= 3)
    {
        cap->lastFloat = args[2].floatVal;
        cap->lastWasNum = args[2].isNumeric;
    }
    return true;
}

void TestSyntheticConsole()
{
    // Hash & acronym extraction parity with 0x00669160 / 0x0069A400.
    CHECK(HashCommandName("BSource") == HashCommandName("bsource"));
    CHECK(HashCommandName("AddJoyStick") == HashCommandName("ADDJOYSTICK"));
    CHECK(ExtractCommandAcronym("AddJoyStick") == "AJS");
    CHECK(ExtractCommandAcronym("BSouRCe") == "BSRC");
    CHECK(ExtractCommandAcronym("DisableAssert") == "DA");
    CHECK(ExtractCommandAcronym("LoadFOnt") == "LFO");

    float f = 0.0f;
    CHECK(ParseZounaFloat("42", &f) && Near(f, 42.0f));
    CHECK(ParseZounaFloat("-3.25f", &f) && Near(f, -3.25f));
    CHECK(ParseZounaFloat("0.05", &f) && Near(f, 0.05f));
    CHECK(!ParseZounaFloat("12f", &f)); // 'f' requires decimal point (0x0069ACF8)
    CHECK(!ParseZounaFloat("1.2.3", &f));
    CHECK(!ParseZounaFloat("abc", &f));

    stubs::ResetAllMiddlewareStubs();
    stubs::InitAllMiddlewareStubs();

    Console con;
    con.InitializeDefaults();
    CHECK(con.HasFlag("_MASTER"));
    CHECK(con.HasFlag("_BIGFILE"));
    CHECK(con.HasFlag("_PC"));

    CustomCapture cap;
    con.RegisterCommand("TestCustomCmd", CmdCustomCapture, &cap);

    const std::string script =
        "// Full line comment\n"
        "/* Multi-line\n"
        "   block comment */\n"
        "TestCustomCmd /* inline comment */ \"quoted \\\"val\\\"\" -12.5f ; AJS 0\n"
        "#SET FEATURE_A\n"
        "#IF FEATURE_A && _PC\n"
        "  OpenBF ARCHIVES\\SYNTH_ONE\n"
        "  LoadFont FONTS\\MAIN\n"
        "  CloseBF\n"
        "#ELSE\n"
        "  OpenBF ARCHIVES\\SHOULD_SKIP\n"
        "#ENDIF\n"
        "#IFNDEF MISSING_SYM\n"
        "  PutParameter mode \\\n"
        "    %1\n"
        "#ENDIF\n"
        "#UNSET FEATURE_A\n"
        "#IFDEF FEATURE_A\n"
        "  PutParameter bad_branch 1\n"
        "#ENDIF\n"
        "#define MENU_SCALE 1.5\n"
        "PlayMovie VIDEOS\\Intro.bik\n"
        "TCC via_acronym TRUE\n"
        "SomeFutureUnknownCommand arg1 arg2\n";

    CHECK(con.ExecuteScriptBuffer("synthetic.tsc", script, {"STORY_ARG"}));
    CHECK(con.Stats().fatalErrors == 0u);
    CHECK(con.Stats().scriptsExecuted == 1u);
    CHECK(cap.calls == 2); // TestCustomCmd + acronym TCC
    CHECK(cap.lastArg1 == "via_acronym");
    CHECK(cap.lastWasNum && Near(cap.lastFloat, 1.0f)); // TRUE -> 1.0f
    CHECK(con.State().joysticks.size() == 1 && con.State().joysticks[0] == 0);
    CHECK(con.State().bigFiles.size() == 1);
    CHECK(con.State().bigFiles[0].dpcPath == "ARCHIVES/SYNTH_ONE.DPC");
    CHECK(con.State().bigFiles[0].closed);
    CHECK(con.State().fonts.size() == 1 && con.State().fonts[0] == "FONTS\\MAIN");
    CHECK(con.State().parameters["mode"] == "STORY_ARG");
    CHECK(con.State().parameters.find("bad_branch") == con.State().parameters.end());
    CHECK(con.State().defines["MENU_SCALE"] == "1.5");
    CHECK(!con.HasFlag("FEATURE_A"));
    CHECK(stubs::GetBinkState().skippedCount == 1u);
    CHECK(con.Stats().unknownCommandExecutions == 1u);
    CHECK(con.Stats().unknownCommands["somefutureunknowncommand"] == 1u);
    CHECK(con.Stats().skippedInactiveCommands == 2u);

    // Structured level, loading-screen, character, vehicle, and menu-style definitions (Stage E3c/E4a).
    {
        Console metaCon;
        metaCon.InitializeDefaults();
        const std::string metaScript =
            "AddCharacter PILOT_SYNTH\n"
            "AddLevel SYNTH_MAIN SMAIN 1 42\n"
            "AddStreamLevel SYNTH_OPEN SOPEN 0 7\n"
            "AddMaterialLib sopen DPC_LOAD LOAD\\PATH LOADING\n"
            "AddVehicleInfo VEH_ALPHA CAT_A TYPE_R 2 LOC_ALPHA 12000 3 CLASS_A\n"
            "AddVehicleParams veh_alpha ALPHA_DYN ALPHA_SKEL ALPHA_PILOT NULL NULL NULL\n"
            "AddVehicleGPS VEH_ALPHA GPS_STD\n"
            "AddVehicleUnlock VEH_ALPHA 500 \"NONE\" \"NONE\"\n"
            "AddVehicleInterfaceParams VEH_ALPHA 0.5 0.5 0.5 0.5 0.5 0.5 0.5\n"
            "AddVehicleColor VEH_ALPHA R10G20B30\n"
            "AddVehicleColor veh_alpha R40G50B60\n"
            "AddVehicleUnlock VEH_ONLY_UNLOCK 900 \"NONE\" \"NONE\"\n"
            "StartMENUDefinition\n"
            "MENUSTyleTextStruct txt_a 1.0 FALSE BIG r255g255b255a255 r0g0b0a255\n"
            "MENUSTyleTextStructDim txt_a 0.1 0.1 0.8 0.8\n"
            "MENUStyleBitmapColor bmp_a r1g2b3a4 r1g2b3a4 r1g2b3a4 r1g2b3a4 r1g2b3a4 r1g2b3a4\n"
            "MENUStyleBox box_a MSGBOX r255g255b255a255\n"
            "EndMENURessourceParsing\n";

        CHECK(metaCon.ExecuteScriptBuffer("synthetic_meta.tsc", metaScript));
        CHECK(metaCon.Stats().fatalErrors == 0u);
        CHECK(metaCon.Stats().unknownCommandExecutions == 0u);

        CHECK(metaCon.State().characters.size() == 1u);
        CHECK(metaCon.State().characters[0] == "PILOT_SYNTH");
        CHECK(metaCon.State().levels.size() == 2u);
        CHECK(metaCon.State().levelDefs.size() == 2u);
        CHECK(metaCon.State().materialLibs.size() == 1u);
        CHECK(metaCon.State().materialLibs[0] == "DPC_LOAD");

        const LevelDef* mainLvl = metaCon.FindLevelDef("synth_main");
        CHECK(mainLvl != nullptr);
        if (mainLvl)
        {
            CHECK(mainLvl->name == "SYNTH_MAIN");
            CHECK(mainLvl->shortName == "SMAIN");
            CHECK(mainLvl->inMaster);
            CHECK(!mainLvl->streamed);
            CHECK(mainLvl->descriptionId == 42);
            CHECK(mainLvl->loadingDpc.empty());
        }

        const LevelDef* openLvl = metaCon.FindLevelDef("SOPEN");
        CHECK(openLvl != nullptr);
        if (openLvl)
        {
            CHECK(openLvl->name == "SYNTH_OPEN");
            CHECK(!openLvl->inMaster);
            CHECK(openLvl->streamed);
            CHECK(openLvl->descriptionId == 7);
            CHECK(openLvl->loadingDpc == "DPC_LOAD");
            CHECK(openLvl->loadingPath == "LOAD\\PATH");
        }
        CHECK(metaCon.FindLevelDef("MISSING_LEVEL") == nullptr);

        CHECK(metaCon.State().vehicleDefs.size() == 2u);
        const VehicleDef* vehA = metaCon.FindVehicleDef("VEH_ALPHA");
        CHECK(vehA != nullptr);
        if (vehA)
        {
            CHECK(vehA->category == "CAT_A");
            CHECK(vehA->roadType == "TYPE_R");
            CHECK(vehA->variant == 2);
            CHECK(vehA->locKey == "LOC_ALPHA");
            CHECK(vehA->price == 12000);
            CHECK(vehA->unlockTier == 3);
            CHECK(vehA->vehicleClass == "CLASS_A");
            CHECK(vehA->dynName == "ALPHA_DYN");
            CHECK(vehA->skelName == "ALPHA_SKEL");
            CHECK(vehA->pilotSkin == "ALPHA_PILOT");
            CHECK(vehA->gpsType == "GPS_STD");
            CHECK(vehA->colors.size() == 2u);
            CHECK(vehA->colors[0] == "R10G20B30");
            CHECK(vehA->colors[1] == "R40G50B60");
        }
        const VehicleDef* vehU = metaCon.FindVehicleDef("veh_only_unlock");
        CHECK(vehU != nullptr);
        if (vehU)
            CHECK(vehU->price == 900);
        CHECK(metaCon.FindVehicleDef("MISSING_VEH") == nullptr);
    }

    // Cycle detection test on VFS-backed recursive script.
    char tmpl[] = "/tmp/fuelgx_cycle_test_XXXXXX";
    char* tmpRoot = mkdtemp(tmpl);
    CHECK(tmpRoot != nullptr);
    if (tmpRoot)
    {
        const std::string root(tmpRoot);
        CHECK(WriteTextFile(root + "/a.tsc", "BSource b.tsc\n"));
        CHECK(WriteTextFile(root + "/b.tsc", "BSource A.tsc\n"));
        Vfs vfs(root.c_str());
        Console cycleCon(&vfs);
        cycleCon.InitializeDefaults();
        cycleCon.ExecuteCommand("BSource a.tsc");
        CHECK(cycleCon.Stats().fatalErrors == 1u);

        Console skipCon(&vfs); // b.tsc is not read, so there is no cycle
        skipCon.InitializeDefaults();
        skipCon.SkipScript("B.tsc");
        CHECK(skipCon.ExecuteCommand("BSource .\\b.tsc") && skipCon.ExecuteCommand("BSource a.tsc"));
        CHECK(skipCon.Stats().fatalErrors == 0u && skipCon.Stats().scriptsExecuted == 1u);
        skipCon.SkipScript("c.tsc"); // one that is missing stays an error
        CHECK(!skipCon.ExecuteCommand("BSource c.tsc") && skipCon.Stats().fatalErrors == 1u);
        unlink((root + "/a.tsc").c_str());
        unlink((root + "/b.tsc").c_str());
        rmdir(root.c_str());
    }
}

std::string FindRetailGameDir()
{
    const char* envDir = std::getenv("FUEL_GAME_DIR");
    if (envDir && envDir[0])
        return std::string(envDir);
    const char* home = std::getenv("HOME");
    if (home && home[0])
        return std::string(home) + "/Projects/fuel-game";
    return std::string();
}

void TestRetailBootChain()
{
    const std::string gameDir = FindRetailGameDir();
    Vfs vfs(gameDir.c_str());
    if (gameDir.empty() || !vfs.FileExists("User.tsc"))
    {
        std::printf("tsc_console_test: retail FUEL data absent at '%s' -> SKIPPED\n",
                    gameDir.empty() ? "<unset>" : gameDir.c_str());
        return;
    }

    stubs::ResetAllMiddlewareStubs();
    stubs::InitAllMiddlewareStubs("FUEL_HOST");

    Console con(&vfs);
    con.InitializeDefaults();

    const bool ok = con.ExecuteCommand("BSource User.tsc");
    const ConsoleStats& st = con.Stats();
    const BootState& bs = con.State();

    CHECK(ok);
    CHECK(st.fatalErrors == 0u);
    CHECK(st.scriptsExecuted >= 10u);
    CHECK(st.commandsExecuted > 1000u);
    CHECK(st.maxScriptDepthReached >= 3u);
    CHECK(!bs.gameTscFolder.empty());
    CHECK(bs.bfMode == "Read");
    CHECK(bs.joysticks.size() >= 1u);
    CHECK(bs.bigFiles.size() >= 3u);
    CHECK(con.CountExistingBigFiles() == bs.bigFiles.size());
    CHECK(bs.fonts.size() >= 3u); // includes _PC conditional font
    CHECK(bs.gameMgrInitialized);
    CHECK(bs.emptySaveInitialized);
    CHECK(bs.networkStarted);
    CHECK(!bs.playLevel.empty());
    CHECK(bs.levelMenus.size() >= 4u);
    CHECK(bs.levels.size() >= 10u);
    CHECK(bs.levelDefs.size() >= 5u);
    CHECK(con.FindLevelDef("MENU") != nullptr);
    CHECK(con.FindLevelDef("USA1") != nullptr);
    CHECK(con.FindLevelDef("Chalge1") != nullptr);
    CHECK(bs.vehicleDefs.size() >= 50u);
    CHECK(con.HasFlag("CD_VERSION"));

    // The game leaves out VehiclesParam.tsc: nothing but its commands is missing. (Its last line also leaves consoleDisabled set,
    // which nothing in the port reads.)
    Console game(&vfs);
    game.InitializeDefaults();
    game.SkipScript("Param/VehiclesParam.tsc");
    CHECK(game.ExecuteCommand("BSource User.tsc"));
    const ConsoleStats& gs = game.Stats();
    const BootState& gb = game.State();
    CHECK(gs.fatalErrors == 0u && gs.scriptsExecuted + 1u == st.scriptsExecuted && gs.commandsExecuted + 50000u < st.commandsExecuted);
    CHECK(gs.unknownCommandExecutions == st.unknownCommandExecutions && gb.levels == bs.levels && gb.bigFiles.size() == bs.bigFiles.size() &&
          gb.fonts == bs.fonts && gb.playLevel == bs.playLevel && gb.parameters == bs.parameters && gb.defines == bs.defines);
    CHECK(gb.levelDefs.size() == bs.levelDefs.size() && gb.vehicleDefs.size() == bs.vehicleDefs.size() &&
          gb.exitRequested == bs.exitRequested);

    std::printf("tsc_console_test: retail BSource User.tsc -> scripts=%u lines=%u cmds=%u known=%u unknown=%u(%zu distinct) "
                "directives=%u bigfiles=%zu(%u on disk) fonts=%zu levels=%zu levelDefs=%zu vehicleDefs=%zu chars=%zu "
                "menus=%zu fatal=%u\n",
                st.scriptsExecuted, st.linesProcessed, st.commandsExecuted, st.knownCommandsExecuted,
                st.unknownCommandExecutions, st.unknownCommands.size(), st.directivesExecuted,
                bs.bigFiles.size(), con.CountExistingBigFiles(), bs.fonts.size(), bs.levels.size(),
                bs.levelDefs.size(), bs.vehicleDefs.size(), bs.characters.size(),
                bs.levelMenus.size(), st.fatalErrors);
}

} // namespace

int main()
{
    TestVfsAndPlatform();
    TestSyntheticConsole();
    TestRetailBootChain();

    std::printf("tsc_console_test: %d/%d checks passed\n", g_checks - g_fails, g_checks);
    return g_fails ? 1 : 0;
}
