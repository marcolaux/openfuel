// Host test of include/fuelgx/tunable.h: which value holds, and the text form of a measured segment.
#include <stdio.h>

#include "fuelgx/perf_config.h"
#include "fuelgx/tunable.h"

using namespace fuelgx;

static int g_checks = 0;
static int g_fails = 0;
#define CHECK(cond)                                                \
    do                                                             \
    {                                                              \
        ++g_checks;                                                \
        if (!(cond))                                               \
        {                                                          \
            ++g_fails;                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                          \
    } while (0)

static tune::Tunable reads("shadowreads", 9);
static tune::Tunable view("objview", 1000);
static tune::Tunable directBb("directbb", 0);
static tune::Tunable groundLod("groundlod", 0);
static tune::Tunable groundSplit("groundsplit", 100);
static tune::Tunable waterLod("waterlod", 0);
static tune::Tunable groundFade("groundfade", 100);
static tune::Tunable fastShade("fastshade", 0);
static tune::Tunable softShadow("softshadow", 0);
static tune::Tunable pace("pace", 1);
static tune::Tunable spare("spare", 0);
static tune::Tunable submitAhead("submitahead", 0);
static tune::Tunable dryWet("drywet", 1);
static tune::Tunable screenDrops("screendrops", 0);
static tune::Tunable hazeReach("hazereach", 0);
static tune::Tunable mistOff("mistoff", 0);
static tune::Tunable treeReach("treereach", 0);
static tune::Tunable menuTint("menutint", 0);
static tune::Tunable autoRes("autores", 0);
static tune::Tunable mistFull("mistfull", 0);
static tune::Tunable nightShift("nightshift", 1);
static tune::Tunable quality("quality", tune::kQualityOriginal);
static tune::Tunable landHide("landhide", 0), coarseShadow("coarseshadow", 0), detailStep("detailstep", 0), headPlants("headplants", 0),
    shadowMask("shadowmask", 0), cutBig("cutbig", 0);

// What the console decided on 2026-12-28. landhide, coarseshadow and cutbig (added 2026-12-29) are read while something loads, so they must not differ between
// Performance and Quality: a jump and the option in the pause change the mode.
static bool SwitchesOf(int preset)
{
    const bool fast = preset != tune::kQualityOriginal, rich = preset == tune::kQualityBalanced;
    return landHide.get() == (fast ? 3 : 0) && coarseShadow.get() == (fast ? 20 : 0) && detailStep.get() == (rich ? 1 : 0) &&
           headPlants.get() == (rich ? 1 : 0) && shadowMask.get() == (fast ? 1 : 0) &&
           cutBig.get() == (fast ? 3 : 0);
}

static int Late()
{
    static tune::Tunable late("late", 3);
    return late.get();
}

int main()
{
    CHECK(reads.get() == 9 && view.get() == 1000);

    // Quality presets (Preset layer) and clamping.
    tune::ApplyQualityPreset(tune::kQualityPerformance);
    CHECK(quality.get() == tune::kQualityPerformance);
    CHECK(directBb.get() == 1 && reads.get() == 1 && view.get() == 300 && groundLod.get() == 1 && groundSplit.get() == 70 &&
          waterLod.get() == 2);
    CHECK(groundFade.get() == 30 && fastShade.get() == 63 && softShadow.get() == 10);
    static tune::Tunable glow("hglow", 0), dusk("headdusk", 0), area("partarea", 0);
    CHECK(glow.get() == 120 && dusk.get() == 0 && area.get() == 240);
    static tune::Tunable regMask("regmask", 0), carHaze("carhaze", 0), groundExt("groundext", 0), drawMemo("drawmemo", 0);
    const auto measured = [&](int mask, int haze, int ext) { // drawmemo: with regmask in both, in Original neither
        return drawMemo.get() == mask && regMask.get() == mask && carHaze.get() == haze && groundExt.get() == ext;
    };
    CHECK(measured(1, 4, 1));
    tune::ApplyQualityPreset(tune::kQualityBalanced);
    CHECK(glow.get() == 120 && dusk.get() == 0 && area.get() == 0);
    static tune::Tunable rows("shadowrows", 1024);
    CHECK(rows.get() == 512 && measured(1, 4, 1));
    tune::ApplyQualityPreset(tune::kQualityOriginal);
    CHECK(glow.get() == 0 && dusk.get() == 0 && area.get() == 0 && rows.get() == 1024 && measured(0, 0, 0));
    tune::ApplyQualityPreset(tune::kQualityPerformance);
    CHECK(pace.get() == 2 && spare.get() == 8 && submitAhead.get() == 1 && dryWet.get() == 20 && screenDrops.get() == 1 &&
          hazeReach.get() == 3 && mistOff.get() == 1 && treeReach.get() == 100);
    CHECK(menuTint.get() == 1); // the pause in Performance takes the tint of the original

    CHECK(autoRes.get() == 1 && mistFull.get() == 1);
    CHECK(nightShift.get() == 0); // it would draw the world into a texture first

    // Quality is the Performance table plus its extras.
    tune::ApplyQualityPreset(tune::kQualityBalanced);
    CHECK(quality.get() == tune::kQualityBalanced && menuTint.get() == 1 && autoRes.get() == 1 && mistFull.get() == 0 &&
          nightShift.get() == 0);
    CHECK(directBb.get() == 1 && reads.get() == 1 && view.get() == 600 && groundLod.get() == 1 && groundSplit.get() == 70 &&
          waterLod.get() == 2);
    CHECK(groundFade.get() == 30 && fastShade.get() == 63 && softShadow.get() == 10);
    CHECK(pace.get() == 2 && spare.get() == 8 && submitAhead.get() == 1 && dryWet.get() == 20 && screenDrops.get() == 1 &&
          hazeReach.get() == 3 && mistOff.get() == 0 && treeReach.get() == 100);
    CHECK(tune::SetSegment("quality=1")); // as a segment over another preset it holds the same values
    CHECK(mistOff.get() == 0 && fastShade.get() == 63);
    tune::ClearSegment();

    // Switching back to Performance restores Performance values (e.g. groundsplit=70).
    tune::ApplyQualityPreset(-7);
    CHECK(quality.get() == tune::kQualityPerformance && groundSplit.get() == 70 && groundLod.get() == 1);

    // Original clears preset overrides back to retail standards.
    tune::ApplyQualityPreset(99);
    CHECK(autoRes.get() == 0 && nightShift.get() == 1);
    CHECK(quality.get() == tune::kQualityOriginal && directBb.get() == 0 && reads.get() == 9 && view.get() == 1000 &&
          groundLod.get() == 0 && waterLod.get() == 0);
    CHECK(groundFade.get() == 100 && fastShade.get() == 0 && softShadow.get() == 0);
    CHECK(pace.get() == 1 && spare.get() == 0 && submitAhead.get() == 0 && dryWet.get() == 1 && screenDrops.get() == 0 &&
          hazeReach.get() == 0 && mistOff.get() == 0 && treeReach.get() == 0);

    for (int below = tune::kQualityPerformance; below <= tune::kQualityOriginal; ++below)
    {
        tune::ApplyQualityPreset(below);
        CHECK(SwitchesOf(below));
        for (int line = tune::kQualityPerformance; line <= tune::kQualityOriginal; ++line)
        {
            CHECK(tune::SetSegment(line == 0 ? "quality=0" : line == 1 ? "quality=1" : "quality=2") && SwitchesOf(line));
            tune::ClearSegment();
        }
        CHECK(SwitchesOf(below));
    }
    tune::ApplyQualityPreset(tune::kQualityOriginal);

    // Config (perf.cfg) beats Preset; Segment beats both.
    CHECK(tune::Set("shadowreads", 4, false));
    CHECK(tune::Set("quality", tune::kQualityPerformance, false)); // applies Preset layer; Config shadowreads=4 still wins
    CHECK(tune::HasOverride("quality", tune::Layer::Config));
    CHECK(quality.get() == tune::kQualityPerformance && directBb.get() == 1 && view.get() == 300 && reads.get() == 4);
    CHECK(tune::SetSegment("quality=2")); // Segment Original overrides Preset, Config shadowreads=4 is overridden by Segment
    CHECK(quality.get() == tune::kQualityOriginal && directBb.get() == 0 && reads.get() == 9 && view.get() == 1000 &&
          nightShift.get() == 1);
    CHECK(groundFade.get() == 100 && fastShade.get() == 0 && softShadow.get() == 0);
    CHECK(pace.get() == 1 && spare.get() == 0 && submitAhead.get() == 0 && dryWet.get() == 1 && screenDrops.get() == 0 &&
          hazeReach.get() == 0 && mistOff.get() == 0 && treeReach.get() == 0);
    tune::ClearSegment();
    CHECK(quality.get() == tune::kQualityPerformance && directBb.get() == 1 && reads.get() == 4 && view.get() == 300);

    // Reset layers for legacy precedence checks.
    tune::ClearLayer(tune::Layer::Config);
    tune::ClearLayer(tune::Layer::Preset);
    tune::ResolveAll();
    CHECK(reads.get() == 9 && view.get() == 1000);

    // perf.cfg, then a segment on top of it.
    CHECK(tune::Set("shadowreads", 4, false));
    CHECK(reads.get() == 4 && view.get() == 1000);
    CHECK(tune::SetSegment("shadowreads=1,objview=-5"));
    CHECK(reads.get() == 1 && view.get() == -5);
    CHECK(tune::Set("shadowreads", 6, false)); // the segment still wins
    CHECK(reads.get() == 1);
    tune::ClearSegment();
    CHECK(reads.get() == 6 && view.get() == 1000);

    // A value set before the code that uses it runs for the first time.
    CHECK(!tune::Known("late"));
    CHECK(tune::SetSegment("late=8"));
    CHECK(Late() == 8 && tune::Known("late"));
    tune::ClearSegment();
    CHECK(Late() == 3);

    // Text that cannot be read.
    CHECK(!tune::SetSegment("objview"));
    CHECK(!tune::SetSegment("=4"));
    CHECK(!tune::SetSegment("objview="));
    CHECK(!tune::SetSegment("objview=4x"));
    CHECK(!tune::SetSegment("a_name_that_is_far_too_long=1"));
    tune::ClearSegment();
    CHECK(view.get() == 1000);

    // The presets a player can choose ask for the same programs, so that the pre-built cache holds them after a change in the
    // menu: these values pick the program of a draw (MainSceneVariant and PrebuildShaders in src/gxm_drawgame.cpp).
    {
        static tune::Tunable slices("shadowslices", 4), flat("trackcheap", 0), marks("softmarks", 0), wide("softwide", 0), wet("nowetness", 1),
            half("halfps", 1), o3("ccopt", 1);
        const tune::Tunable* deciding[] = {&directBb, &reads, &fastShade, &softShadow, &slices, &flat, &marks, &wide, &wet, &half, &o3};
        constexpr int kCount = sizeof(deciding) / sizeof(deciding[0]);
        int performance[kCount];
        tune::ApplyQualityPreset(tune::kQualityPerformance);
        for (int i = 0; i < kCount; ++i)
            performance[i] = deciding[i]->get();
        CHECK(directBb.get() == 1); // PrebuildShaders lists no off-screen program for them
        tune::ApplyQualityPreset(tune::kQualityBalanced);
        for (int i = 0; i < kCount; ++i)
            CHECK(deciding[i]->get() == performance[i]);
    }

    // The preset is the player's choice, the same in races and free ride.
    static_assert(tune::PresetOfOption(false) == tune::kQualityBalanced, "Quality");
    static_assert(tune::PresetOfOption(true) == tune::kQualityPerformance, "Performance");
    {
        // Quality, Performance and back leaves nothing behind: the same values, and no more entries.
        static tune::Tunable grass("grassreach", 100), smoke("partarea", 0);
        tune::ApplyQualityPreset(tune::PresetOfOption(false));
        const uint32_t entries = tune::Reg().count;
        CHECK(grass.get() == 100 && smoke.get() == 0 && view.get() == 600);
        for (int i = 0; i < 6; ++i)
        {
            tune::ApplyQualityPreset(tune::PresetOfOption(true));
            CHECK(grass.get() == 50 && smoke.get() == 240 && view.get() == 300);
            tune::ApplyQualityPreset(tune::PresetOfOption(false));
            CHECK(grass.get() == 100 && smoke.get() == 0 && view.get() == 600 && tune::Reg().count == entries);
        }
    }

    {
        // A whole preset in a line of a pose list, over the one that runs and some lines of perf.cfg: all of it has to fit.
        static tune::Tunable shade("farshade", 0), exposure("directexpfix", 0);
        tune::ApplyQualityPreset(tune::kQualityBalanced);
        for (int i = 0; i < 40; ++i)
        {
            char name[24];
            snprintf(name, sizeof(name), "cfg%d", i);
            CHECK(tune::Set(name, i, false));
        }
        CHECK(tune::SetSegment("quality=2,directexpfix=562,hglowthings=0") && exposure.get() == 562 && shade.get() == 0);
        tune::ClearSegment();
        CHECK(tune::SetSegment("quality=1,directexpfix=562,hglowthings=0") && exposure.get() == 562 && shade.get() == 1);
        CHECK(tune::Reg().count < tune::kMaxOverrides - 30u);
        tune::ClearSegment();
        CHECK(exposure.get() == 0);
    }

    // `set novsync 1` in perf.cfg is a FAIL line; the numbers of the program are none of its own keys.
    CHECK(perf::IsConfigKey("novsync") && perf::IsConfigKey("off") && perf::IsConfigKey("gpu"));
    CHECK(!perf::IsConfigKey("autores") && !perf::IsConfigKey("quality") && !perf::IsConfigKey("") && !perf::IsConfigKey("novsyn"));

    printf("tunable_test: %d checks, %d failures\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
