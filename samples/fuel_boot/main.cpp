/*
 * fuel_boot: Native ARM32 Zouna EngineMain boot spine sample for Vita3K (Stage E3a).
 * Title ID: FUEL00001. Status: run in Vita3K (never on a physical console yet).
 *
 * Mirrors EngineMain (0x006891E0) -> Console_Z::ExecuteCommand("BSource User.tsc") (0x0069A590) ->
 * _CoreMainLoop (0x00688BF0):
 *   1. Initializes LIBVITA_Common (case-insensitive VFS rooted at ux0:/data/fuel, save dir ux0:/data/fuel/saves,
 *      Vita analog controller input, SecuROM/XLive/Bink/DirectSound/ODBC/AVI middleware stubs) and GxmRenderer.
 *   2. Executes "BSource User.tsc" against staged retail .tsc scripts on ux0:/data/fuel/ (falling back cleanly to
 *      an in-memory synthetic boot script if retail scripts are not staged yet), verifies mounted .DPC archives,
 *      and routes intro Bink movie playback through platform::stubs::BinkPlayMovie.
 *   3. Runs a 150-frame _CoreMainLoop (delta-time clamping, PollPadState, SoundMgr stub tick, Virtual5 frame reset,
 *      SetupViewport, queued front-end status dashboard & interactive menu rendering, RenderAndPresent).
 *   4. Emits BOOT PROBE <x> <y> <want> <label> lines + STEP 1 PASS / STEP 2 PASS + HOLD start (at frame 60) + done,
 *      checked automatically by tools/check_fuel_boot.py.
 */

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include "fuelgx/gxm_backend.h"
#include "fuelgx/gxm_engine.h"
#include "fuelgx/gxm_targets.h"
#include "fuelgx/renderer.h"
#include "fuelgx/tsc_console.h"
#include "fuelgx/vita_platform.h"

extern "C" {
unsigned int _newlib_heap_size_user = 96u * 1024u * 1024u;
}

#define LOG(...) sceClibPrintf("[fuel_boot] " __VA_ARGS__)

using namespace fuelgx;

namespace
{

struct BootProbe
{
    int x;
    int y;
    const char* want;
    const char* label;
};

struct BootDashboard
{
    bool vfsReady = false;
    bool retailTscRan = false;
    bool tscOk = false;
    bool dpcFoundOnDisk = false;
    bool stubsReady = false;
    uint32_t dpcExistingCount = 0;
    uint32_t scriptsExecuted = 0;
    uint32_t commandsExecuted = 0;
    int selectedMenuItem = 0;
    int menuItemCount = 4;
};

const char* ColorNameForPanel(bool primaryOk, bool fallbackOk, const char* primaryCol, const char* fallbackCol)
{
    if (primaryOk)
        return primaryCol;
    if (fallbackOk)
        return fallbackCol;
    return "red";
}

Vec4f Vec4ForColorName(const char* name)
{
    if (std::string(name) == "green")   return {0.0f, 1.0f, 0.0f, 1.0f};
    if (std::string(name) == "blue")    return {0.0f, 0.0f, 1.0f, 1.0f};
    if (std::string(name) == "cyan")    return {0.0f, 1.0f, 1.0f, 1.0f};
    if (std::string(name) == "magenta") return {1.0f, 0.0f, 1.0f, 1.0f};
    if (std::string(name) == "yellow")  return {1.0f, 1.0f, 0.0f, 1.0f};
    if (std::string(name) == "white")   return {1.0f, 1.0f, 1.0f, 1.0f};
    return {1.0f, 0.0f, 0.0f, 1.0f};
}

void DrawSolidRect(Renderer* r, float x0, float y0, float x1, float y1, const Vec4f& col)
{
    const Vec2f p = {x0, y0};
    const Vec2f q = {x1, y1};
    r->DrawQuadRect(&p, &q, nullptr, nullptr, &col, &col, 0.5f, 0);
}

void DrawBootFrame(Renderer* r, const BootDashboard& dash)
{
    // Matches _CoreMainLoop (0x00688D65): MainRdr->BeginRender() frame reset.
    r->Virtual5();
    r->SetupViewport(0, 0.0f);

    const Vec4f clearCol = {0.2f, 0.2f, 0.2f, 1.0f};
    r->Clear(0, 0, FUELGX_SCREEN_W, FUELGX_SCREEN_H, &clearCol, 1.0f, 0,
             ClearTarget | ClearDepth | ClearStencil);

    // Top header banner: EngineMain + LIBVITA_Common active (cyan).
    DrawSolidRect(r, 40.0f, 24.0f, 920.0f, 84.0f, Vec4ForColorName("cyan"));

    // Row 1: 4 subsystem status panels (y = 110..210).
    const char* colVfs = ColorNameForPanel(dash.vfsReady, false, "green", "red");
    const char* colTsc = ColorNameForPanel(dash.retailTscRan && dash.tscOk, dash.tscOk, "green", "yellow");
    const char* colDpc = ColorNameForPanel(dash.dpcFoundOnDisk, dash.tscOk, "blue", "cyan");
    const char* colStubs = ColorNameForPanel(dash.stubsReady, false, "magenta", "red");

    DrawSolidRect(r,  40.0f, 110.0f, 230.0f, 210.0f, Vec4ForColorName(colVfs));
    DrawSolidRect(r, 266.0f, 110.0f, 456.0f, 210.0f, Vec4ForColorName(colTsc));
    DrawSolidRect(r, 492.0f, 110.0f, 682.0f, 210.0f, Vec4ForColorName(colDpc));
    DrawSolidRect(r, 718.0f, 110.0f, 908.0f, 210.0f, Vec4ForColorName(colStubs));

    // Row 2: Front-end menu entries (4 selectable rows) + active cursor block on left.
    const float menuY0 = 250.0f;
    const float rowH = 44.0f;
    const float rowStride = 58.0f;
    for (int i = 0; i < dash.menuItemCount; ++i)
    {
        const float y0 = menuY0 + static_cast<float>(i) * rowStride;
        const float y1 = y0 + rowH;
        const bool selected = (i == dash.selectedMenuItem);
        if (selected)
        {
            DrawSolidRect(r, 72.0f, y0 + 4.0f, 104.0f, y1 - 4.0f, Vec4ForColorName("white"));
            DrawSolidRect(r, 120.0f, y0, 840.0f, y1, Vec4ForColorName("yellow"));
        }
        else
        {
            DrawSolidRect(r, 120.0f, y0, 840.0f, y1, Vec4ForColorName("white"));
        }
    }

    // Bottom status bar: _CoreMainLoop heartbeat (green).
    DrawSolidRect(r, 40.0f, 500.0f, 920.0f, 520.0f, Vec4ForColorName("green"));
}

void EmitBootProbes(const BootDashboard& dash)
{
    const char* colVfs = ColorNameForPanel(dash.vfsReady, false, "green", "red");
    const char* colTsc = ColorNameForPanel(dash.retailTscRan && dash.tscOk, dash.tscOk, "green", "yellow");
    const char* colDpc = ColorNameForPanel(dash.dpcFoundOnDisk, dash.tscOk, "blue", "cyan");
    const char* colStubs = ColorNameForPanel(dash.stubsReady, false, "magenta", "red");

    const BootProbe probes[] = {
        {480,  54, "cyan",   "header_engine_main_cyan"},
        {135, 160, colVfs,   "panel_vfs_savedir"},
        {361, 160, colTsc,   "panel_tsc_boot_chain"},
        {587, 160, colDpc,   "panel_dpc_archives"},
        {813, 160, colStubs, "panel_middleware_stubs"},
        { 88, 272, "white",  "menu_cursor_item0_white"},
        {480, 272, "yellow", "menu_item0_selected_yellow"},
        {480, 330, "white",  "menu_item1_unselected_white"},
        {480, 388, "white",  "menu_item2_unselected_white"},
        {480, 446, "white",  "menu_item3_unselected_white"},
        {480, 510, "green",  "footer_core_main_loop_green"},
        // Clear dark-grey gaps verifying no strip-join bleed.
        { 15,  15, "clear",  "clear_top_left"},
        {248, 160, "clear",  "clear_gap_vfs_tsc"},
        {474, 160, "clear",  "clear_gap_tsc_dpc"},
        {700, 160, "clear",  "clear_gap_dpc_stubs"},
        {480, 230, "clear",  "clear_gap_panels_menu"},
        {480, 301, "clear",  "clear_gap_menu0_menu1"},
        { 88, 330, "clear",  "clear_no_cursor_item1"},
    };

    for (const BootProbe& p : probes)
        LOG("BOOT PROBE %d %d %s %s\n", p.x, p.y, p.want, p.label);
}

bool HasScriptExecuted(const console::ConsoleStats& st, const char* needleLower)
{
    for (const std::string& name : st.scriptOrder)
    {
        std::string low = name;
        for (char& c : low)
        {
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char>(c - 'A' + 'a');
        }
        if (low.find(needleLower) != std::string::npos)
            return true;
    }
    return false;
}

} // namespace

int main(void)
{
    LOG("start\n");

    // Step 1: Initialize LIBVITA_Common platform layer, middleware stubs, and GxmRenderer.
    platform::Vfs vfs(platform::kDefaultVitaDataRoot);
    const bool saveDirOk = vfs.EnsureSaveDir(platform::kDefaultSaveSubdir);
    const bool ctrlOk = platform::InitController();
    const bool stubsOk = platform::stubs::InitAllMiddlewareStubs("FUEL_VITA");

    Renderer* r = CreateGxmRenderer();
    const bool rdrOk = (r != nullptr) && r->Initialize(FUELGX_SCREEN_W, FUELGX_SCREEN_H, 0, false);

    if (!rdrOk || !saveDirOk || !ctrlOk || !stubsOk)
    {
        LOG("STEP 1 FAIL: rdr=%d saveDir=%d ctrl=%d stubs=%d\n", (int)rdrOk, (int)saveDirOk, (int)ctrlOk, (int)stubsOk);
        if (r)
        {
            r->Shutdown();
            delete r;
        }
        sceKernelDelayThread(1000000);
        sceKernelExitProcess(1);
        return 1;
    }

    ViewportRecord vp = {};
    vp.x = 0;
    vp.y = 0;
    vp.w = FUELGX_SCREEN_W;
    vp.h = FUELGX_SCREEN_H;
    SetViewportRecord(0, vp);

    alignas(16) static uint8_t defaultMat[0xC0] = {};
    {
        const float one = 1.0f;
        std::memcpy(defaultMat + 0x0C, &one, 4);
        std::memcpy(defaultMat + 0x10, &one, 4);
        std::memcpy(defaultMat + 0x14, &one, 4);
        std::memcpy(defaultMat + 0x18, &one, 4);
        std::memcpy(defaultMat + 0x2C, &one, 4);
        std::memcpy(defaultMat + 0x40, &one, 4);
    }
    SetDefaultMaterial(reinterpret_cast<const EngineMaterial*>(defaultMat));

    LOG("STEP 1 PASS: LIBVITA_Common + GxmRenderer initialized (root=%s, saves=%s, xlive=%s, peers=%u)\n",
        vfs.Root().c_str(), vfs.GetSaveDir().c_str(), platform::stubs::GetXLiveState().gamerTag.c_str(),
        (unsigned)platform::stubs::GetXLivePeerCount());

    // Step 2: Execute Zouna Console_Z boot script chain ("BSource User.tsc").
    console::Console con(&vfs);
    con.InitializeDefaults();

    BootDashboard dash;
    dash.vfsReady = saveDirOk;

    if (vfs.FileExists("User.tsc"))
    {
        con.ExecuteCommand("BSource User.tsc");

        // If only root starter .tsc files were staged (without GameTsc/Story/Init.tsc), also run staged root
        // InitLib.tsc / menu.tsc directly so BigFiles and menu entries are still verified.
        if (!HasScriptExecuted(con.Stats(), "initlib.tsc") && vfs.FileExists("InitLib.tsc"))
            con.ExecuteCommand("BSource InitLib.tsc");
        if (!HasScriptExecuted(con.Stats(), "menu.tsc") && vfs.FileExists("menu.tsc"))
            con.ExecuteCommand("BSource menu.tsc");

        dash.retailTscRan = true;
        dash.tscOk = (con.Stats().scriptsExecuted >= 1u && con.Stats().commandsExecuted >= 1u);
    }
    else
    {
        LOG("NOTE: retail User.tsc not staged at %s; running synthetic boot spine check\n", vfs.Root().c_str());
        const std::string fallbackScript =
            "#SET CD_VERSION\n"
            "EnableBF Read\n"
            "AJS 0\n"
            "OpenBF DATAS\\LMENU\n"
            "CloseBF\n"
            "AddLevelMenu MENU_MAIN MENU\n"
            "InitGameMgr\n"
            "InitEmptySave\n"
            "PlayLevel MENU\n";
        dash.tscOk = con.ExecuteScriptBuffer("synthetic_boot.tsc", fallbackScript) && (con.Stats().fatalErrors == 0u);
    }

    // Exercise Bink intro skip stub cleanly (matching EngineMain intro video bypass on first boot).
    con.ExecuteCommand("PlayMovie VIDEOS\\720P\\Intro.bik");

    // Check which .DPC archives exist on ux0:/data/fuel/.
    uint32_t dpcCount = con.CountExistingBigFiles();
    const char* const starterDpcs[] = {"DATAS/LMENU.DPC", "DATAS/FONTES.DPC", "DATAS/RTCSYS.DPC"};
    uint32_t starterFound = 0;
    for (const char* p : starterDpcs)
    {
        if (vfs.FileExists(p))
            ++starterFound;
    }
    if (starterFound > dpcCount)
        dpcCount = starterFound;

    dash.dpcExistingCount = dpcCount;
    dash.dpcFoundOnDisk = (dpcCount > 0u);
    dash.scriptsExecuted = con.Stats().scriptsExecuted;
    dash.commandsExecuted = con.Stats().commandsExecuted;
    dash.stubsReady = platform::stubs::SecuRomCheck() && (platform::stubs::RunningCheck() == 0u) &&
                      platform::stubs::IsXLiveSignedIn(0) && (platform::stubs::GetXLivePeerCount() == 0u) &&
                      (platform::stubs::GetBinkState().skippedCount >= 1u) &&
                      platform::stubs::GetSoundState().initialized &&
                      !platform::stubs::IsOdbcEnabled() && !platform::stubs::IsAviCaptureEnabled();

    const bool step2Ok = dash.tscOk && dash.stubsReady;
    LOG("STEP 2 %s: mode=%s scripts=%u cmds=%u known=%u unknown=%u bigfiles=%u(onDisk=%u) binkSkipped=%u fatal=%u\n",
        step2Ok ? "PASS" : "FAIL", dash.retailTscRan ? "retail" : "synthetic",
        (unsigned)con.Stats().scriptsExecuted, (unsigned)con.Stats().commandsExecuted,
        (unsigned)con.Stats().knownCommandsExecuted, (unsigned)con.Stats().unknownCommandExecutions,
        (unsigned)con.State().bigFiles.size(), (unsigned)dash.dpcExistingCount,
        (unsigned)platform::stubs::GetBinkState().skippedCount, (unsigned)con.Stats().fatalErrors);

    if (!con.Stats().errorMessages.empty())
    {
        for (size_t i = 0; i < con.Stats().errorMessages.size() && i < 8; ++i)
            LOG("  script note[%u]: %s\n", (unsigned)i, con.Stats().errorMessages[i].c_str());
    }

    // Step 3: 150-frame _CoreMainLoop (0x00688BF0 structure).
    platform::PadState pad;
    double prevTime = platform::GetTimeSeconds();
    float smoothedDt = 1.0f / 60.0f;
    constexpr int kTotalFrames = 150;
    constexpr int kHoldStartFrame = 60;

    for (int frame = 0; frame < kTotalFrames; ++frame)
    {
        const uint64_t frameStartUs = platform::GetProcessTimeMicros();
        const double now = platform::GetTimeSeconds();
        float rawDt = static_cast<float>(now - prevTime);
        prevTime = now;

        // Clamp delta time to Zouna's _CoreMainLoop bounds [0.001667s, 0.066667s] (0x006890E3..0x0068910F).
        if (rawDt < 0.00166667f)
            rawDt = 0.00166667f;
        else if (rawDt > 0.0666667f)
            rawDt = 0.0666667f;
        smoothedDt = 0.9f * rawDt + 0.1f * smoothedDt;

        // InputMgr->UpdateInput(dt) + SoundMgr->Update(dt).
        platform::PollPadState(&pad);
        platform::stubs::UpdateDirectSound(smoothedDt);

        if (pad.WasPressed(platform::kPadDown))
            dash.selectedMenuItem = (dash.selectedMenuItem + 1) % dash.menuItemCount;
        else if (pad.WasPressed(platform::kPadUp))
            dash.selectedMenuItem = (dash.selectedMenuItem + dash.menuItemCount - 1) % dash.menuItemCount;

        // MainRdr->BeginRender() -> Draw -> WaitForRetrace / RenderAndPresent.
        DrawBootFrame(r, dash);
        r->RenderAndPresent(smoothedDt);

        if (frame == kHoldStartFrame)
        {
            EmitBootProbes(dash);
            LOG("HOLD start\n");
        }

        // Maintain ~60 Hz pacing so the 90 post-HOLD frames stay visible for host window capture.
        const uint64_t elapsedUs = platform::GetProcessTimeMicros() - frameStartUs;
        if (elapsedUs < 16667ull)
            platform::SleepMicros(static_cast<uint32_t>(16667ull - elapsedUs));
    }

    unsigned stubFuncs = 0, stubCalls = 0;
    GetStubTotals(&stubFuncs, &stubCalls);
    LogStubSummary();

    const bool allOk = step2Ok && (stubFuncs == 0u && stubCalls == 0u);
    LOG("STEP 3 %s: 150-frame _CoreMainLoop finished (soundTicks=%u, gxmStubs=%u/%u)\n",
        allOk ? "PASS" : "FAIL", (unsigned)platform::stubs::GetSoundState().updateTicks, stubFuncs, stubCalls);

    r->Shutdown();
    delete r;

    LOG("done\n");
    sceKernelExitProcess(allOk ? 0 : 1);
    return allOk ? 0 : 1;
}
