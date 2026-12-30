// The size of the world of each picture: the tunables, the GPU times that come back and the log. The choice itself is
// auto_res.cpp, the surfaces and the enlarging quad are in gxm_targets.cpp and gxm_queue.cpp.
#include "fuelgx/auto_res.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/gxm_targets.h"
#include "fuelgx/menu_still.h"
#include "fuelgx/perf_probe.h"
#include "fuelgx/tunable.h"
#include "gxm_internal.h"
#include "gxm_postfx.h"
#include "gxm_targets_internal.h"

#include <psp2/kernel/processmgr.h>

#include <algorithm>

namespace fuelgx
{
namespace gxm
{
namespace
{
tune::Tunable g_autoRes("autores", 0); // 1: the size of the world follows the GPU time (set by Performance and Quality)
tune::Tunable g_resMin("resmin", 67);        // the smallest size the rule may take, per cent: 67, or 75 without the fourth step
// 100, 87, 75 or 67: every world is drawn this size in surfaces of its own and enlarged, whatever the time (measurements and
// pictures; 100 shows what the step alone costs). 0: off.
tune::Tunable g_resStep("resstep", 0);
tune::Tunable g_quality("quality", 0);
// 1: in Quality, when even the smallest size stays over the aim for some seconds, far objects fade out sooner
// (autores::DetailStep). 0: off.
tune::Tunable g_detailStep("detailstep", 0);
// 1: the parts of the world's objects follow a load that lasts, from lodscale over 35 to objautoleast (autores::DetailLadder); a fixed
// objlod wins. Tests, whatever the times and also without autores: 2 slides to 35 after ten seconds, 3 to 25 five seconds later.
tune::Tunable g_objAuto("objauto", 0);
// Its last rung, 35 or 25. At 25 a hall near the road in CR57 has no windows and a fire engine in CR20 turns dark.
tune::Tunable g_objAutoLeast("objautoleast", 35);
tune::Tunable g_objLod("objlod", 0);
// Test: this GPU time in ms instead of the mode's rule (down above it, up 3 ms below), to make autores change sizes.
tune::Tunable g_resBudget("resbudget", 0);
tune::Tunable g_menuStill("menustill", 1); // the world stands behind a menu (menu_still.h); 0: drawn in every picture

constexpr uint32_t kRing = 16u;
constexpr uint64_t kGapMicros = 400000u; // no picture for this long: a load

struct State
{
    autores::Controller control;
    int mode = -1, budget = 0, lowest = autores::kUsualLowest;
    bool retry = false; // a place was loaded after a size could not be made: it is tried again
    autores::Table table = autores::Rule();
    autores::DetailStep detail;
    autores::DetailLadder ladder;
    uint32_t rungPictures[autores::kRungs] = {}, slides = 0u; // the same
    uint32_t detailPictures = 0u; // of the race or the measurement, for the log
    uint32_t picture = 0u, nextSample = 1u;
    struct
    {
        uint32_t id;
        int step; // -1: not a picture to learn from
        autores::Load load;
    } drawn[kRing] = {};
    uint64_t lastAt = 0u;
    // of the race or the measurement, for the log
    uint32_t pictures = 0u, at[autores::kSteps] = {}, changes = 0u, missed = 0u, missedSmaller = 0u, timed = 0u;
    int lastStep = 0;
    float lastGpuMs = 0.0f;
} g_res;

// A scripted run keeps its size unless perf.cfg or the line of the list asks for autores: its pictures are compared.
bool g_scripted = false;
bool On()
{
    return g_autoRes.get() > 0 && (!g_scripted || tune::HasOverride("autores", tune::Layer::Config) ||
                                   tune::HasOverride("autores", tune::Layer::Segment));
}

void ResetCounts()
{
    g_res.pictures = g_res.changes = g_res.missed = g_res.missedSmaller = g_res.timed = g_res.detailPictures = 0u;
    for (uint32_t& n : g_res.at)
        n = 0u;
    for (uint32_t& n : g_res.rungPictures)
        n = 0u;
    g_res.slides = 0u;
}

// The times of the pictures that are through, one or two behind the one that is about to be drawn.
void TakeTimes()
{
    while (g_res.nextSample < g_res.picture) // not the one that is about to be drawn
    {
        const auto& d = g_res.drawn[g_res.nextSample % kRing];
        float ms = 0.0f;
        if (g_res.picture - g_res.nextSample >= kRing / 2u) // lost
        {
            ++g_res.nextSample;
            continue;
        }
        if (d.id != g_res.nextSample)
        {
            ++g_res.nextSample;
            continue;
        }
        if (!perf::GpuPictureMs(g_res.nextSample, &ms))
            return;
        if (d.step >= 0)
        {
            g_res.control.Sample(ms, d.step, d.load);
            ++g_res.timed;
            g_res.lastGpuMs = ms;
            if (ms > g_res.control.table().missMs)
                ++(d.step == 0 ? g_res.missed : g_res.missedSmaller);
        }
        ++g_res.nextSample;
    }
}
} // namespace

void AutoResFrame()
{
    const bool on = On();
    perf::GpuClock(on);
    static int prepared = -1;
    // The smallest step this picture may need: its surfaces are made ahead, and the fourth only when it is allowed.
    int want = on ? autores::LowestStepFor(g_resMin.get()) : -1;
    if (g_resStep.get() > 0)
        want = std::max(want, autores::StepOfPercent(g_resStep.get()));
    if (want >= 0)
        want = std::max(want, autores::kUsualLowest);
    if (want > prepared && postfx::DirectBackBufferEnabled())
    {
        if (prepared < 0) // at once, not at the first picture that is drawn smaller: a program compiles for a second
            postfx::PrepareUpscale();
        prepared = want;
        WorldPrepare(want);
    }
    if (!on)
        return;
    perf::GpuPicture(++g_res.picture);
    g_res.drawn[g_res.picture % kRing] = {};
}

int AutoResLowestStep()
{
    // at least the usual sizes: where even those fail, the picture stays at full size anyway
    return std::max(autores::kUsualLowest, std::min(autores::LowestStepFor(g_resMin.get()), WorldMostStep()));
}

void AutoResState(int* step, float* gpuMs, bool* scripted)
{
    const bool on = On() && g_res.mode >= 0;
    *step = on ? g_res.lastStep : -1;
    *gpuMs = on ? g_res.lastGpuMs : 0.0f;
    *scripted = g_scripted;
}

// After a place was loaded a size that could not be made is tried again, before the choice of the picture, so that the
// log and the csv say what is drawn. Not after any gap between pictures: a race start has several.
static void RetryAfterLoad()
{
    if (!g_res.retry)
        return;
    g_res.retry = false;
    const int want = g_resStep.get() > 0 ? autores::StepOfPercent(g_resStep.get())
                     : On()             ? autores::LowestStepFor(g_resMin.get())
                                        : -1;
    if (want > WorldMostStep() && postfx::DirectBackBufferEnabled())
    {
        WorldRetrySteps();
        WorldPrepare(want);
    }
}

static int LastRung() { return g_objAuto.get() >= 3 ? autores::kRungs - 1 : autores::LastRung(g_objAutoLeast.get()); }

static void StepLadder(int step, int smallest, bool over)
{
    const int before = g_res.ladder.rung();
    g_res.ladder.Picture(step, smallest, over, g_res.detail.ramp() > 0.0f, LastRung());
    g_res.slides += g_res.ladder.rung() != before;
    ++g_res.rungPictures[static_cast<int>(g_res.ladder.at() + 0.5f)];
}

int AutoResDecide(const autores::Load& load, bool menuOverPicture)
{
    RetryAfterLoad();
    const int objAuto = g_objLod.get() > 0 ? 0 : g_objAuto.get();
    if (objAuto <= 0 || (objAuto == 1 && !On()) || (objAuto == 1 && g_resStep.get() > 0))
        g_res.ladder.Reset();
    else if (objAuto >= 2 && !menuOverPicture)
        StepLadder(autores::kUsualLowest, autores::kUsualLowest, objAuto >= 3);
    perf::NoteDetail(static_cast<uint32_t>(100.0f * g_res.ladder.Scale(0.01f * autores::kRungPercent[0]) + 0.5f));
    if (g_resStep.get() > 0)
    {
        const int step = std::min(autores::StepOfPercent(g_resStep.get()), std::max(autores::kUsualLowest, WorldMostStep()));
        perf::NoteResolution(autores::kPercent[step]);
        return step;
    }
    perf::NoteResolution(100u);
    if (!On())
    {
        g_res.mode = -1;
        g_res.detail.Reset();
        return -1;
    }
    const uint64_t now = sceKernelGetProcessTimeWide();
    const int mode = g_quality.get();
    const int lowest = AutoResLowestStep();
    if (mode != g_res.mode || lowest != g_res.lowest || g_resBudget.get() != g_res.budget ||
        now - g_res.lastAt > kGapMicros)
    {
        if (mode != g_res.mode) // not for a gap between pictures: a race start has several
        {
            g_res.detail.Reset();
            if (objAuto == 1)
                g_res.ladder.Reset();
        }
        g_res.mode = mode;
        g_res.lowest = lowest;
        g_res.budget = g_resBudget.get();
        g_res.table = autores::Rule();
        g_res.table.lowest = lowest;
        if (g_res.budget > 0)
        {
            g_res.table.debtMs = 0.0f;
            g_res.table.downMs = static_cast<float>(g_res.budget);
            g_res.table.upMs = g_res.table.downMs - 3.0f;
        }
        g_res.control.Reset(g_res.table);
        g_res.nextSample = g_res.picture; // times from before are of another place
        g_res.lastStep = g_res.control.step();
    }
    g_res.lastAt = now;
    TakeTimes();
    if (menuOverPicture) // a menu over a standing world: full size, and nothing to learn from
    {
        g_res.control.Rest();
        return -1;
    }
    const int step = g_res.control.Decide(load);
    const bool over = g_res.control.PredictedMs(step, load) > autores::kFrameMs;
    if (objAuto == 1)
        StepLadder(step, g_res.table.lowest, over);
    if (g_detailStep.get() > 0 && mode == 1) // Performance is at these values already
    {
        if (objAuto != 1 || g_res.ladder.lowest(LastRung()) || g_res.detail.on() || g_res.detail.ramp() > 0.0f) // after the ladder's last rung
            g_res.detail.Picture(step, g_res.table.lowest, over);
        g_res.detailPictures += g_res.detail.on();
    }
    else
        g_res.detail.Reset();
    g_res.drawn[g_res.picture % kRing] = {g_res.picture, step, load};
    ++g_res.pictures;
    ++g_res.at[step];
    g_res.changes += step != g_res.lastStep;
    g_res.lastStep = step;
    perf::NoteResolution(autores::kPercent[step]);
    return step > 0 ? step : -1; // full size is today's path
}
} // namespace gxm

void AutoResScripted() { gxm::g_scripted = true; }

bool MenuStillAllowed()
{
    return gxm::g_menuStill.get() > 0 && postfx::DirectBackBufferEnabled() &&
           (!gxm::g_scripted || tune::HasOverride("menustill", tune::Layer::Config) ||
            tune::HasOverride("menustill", tune::Layer::Segment));
}

void AutoResRaceStart()
{
    gameshader::DropDrawMemo();
    gxm::ResetCounts();
}

bool AutoResLoad(bool* smallest, float* gpuMs, float* cpuMs)
{
    int step = -1;
    bool scripted = false;
    gxm::AutoResState(&step, gpuMs, &scripted);
    *smallest = step >= gxm::AutoResLowestStep();
    *cpuMs = postfx::PictureCpuMs();
    return step >= 0 && *gpuMs > 0.0f && *cpuMs > 0.0f;
}

float AutoResDetail() { return gxm::g_res.detail.ramp(); }
float AutoResPartScale(float full) { return gxm::g_res.ladder.Scale(full); }

void AutoResPlaceLoaded()
{
    gameshader::DropDrawMemo();
    gxm::g_res.detail.Reset();
    gxm::g_res.ladder.Reset();
    // Only for a size that had failed before this load: one that fails at the first load is said once, not twice.
    gxm::g_res.retry = gxm::WorldMostStep() < autores::kSteps - 1;
}

void AutoResReport(const char* what)
{
    using namespace gxm;
    if (g_res.pictures == 0u)
        return;
    const double of = 100.0 / g_res.pictures;
    FUELGX_LOG("AUTORES %s: quality %d, %u pictures: %.1f %% at 100, %.1f %% at 87, %.1f %% at 75, %.1f %% at 67, "
               "%u changes; "
               "over %.1f ms of %u timed: %u at full size (wrong guesses), %u drawn smaller\n",
               what, g_res.mode, (unsigned)g_res.pictures, g_res.at[0] * of, g_res.at[1] * of,
               g_res.at[2] * of, g_res.at[3] * of,
               (unsigned)g_res.changes, static_cast<double>(g_res.control.table().missMs), (unsigned)g_res.timed,
               (unsigned)g_res.missed, (unsigned)g_res.missedSmaller);
    if (g_objAuto.get() > 0)
        FUELGX_LOG("AUTORES %s: parts of objects at 50: %.1f %%, at 35: %.1f %%, at 25: %.1f %%, %u slides\n", what, g_res.rungPictures[0] * of,
                   g_res.rungPictures[1] * of, g_res.rungPictures[2] * of, (unsigned)g_res.slides);
    if (g_detailStep.get() > 0)
        FUELGX_LOG("AUTORES %s: detail step down in %u of %u pictures\n", what, (unsigned)g_res.detailPictures,
                   (unsigned)g_res.pictures);
    ResetCounts();
}
} // namespace fuelgx
