// The choice of the resolution (auto_res.h): heavy stretches, spikes, slow recovery, no swinging, after a load.
#include <cmath>
#include <cstdio>
#include <initializer_list>

#include "fuelgx/auto_res.h"

using namespace fuelgx::autores;

namespace
{
int gFails = 0, gChecks = 0;
#define CHECK(cond, ...)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        ++gChecks;                                                                                                     \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            ++gFails;                                                                                                  \
            printf("FAIL %d: ", __LINE__);                                                                             \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
        }                                                                                                              \
    } while (0)

// A console that answers two pictures late. `share` is the true part of the time that goes with the pixels.
struct Run
{
    Controller c;
    float share = 0.45f;
    Load load;
    int stepWas[2] = {0, 0};
    float msWas[2] = {0, 0};
    Load loadWas[2];
    int changes = 0, last = 0, lowest = 0;
    Run() { c.Reset(Rule()); }
    // As gxm_autores.cpp does after a load: a new start, and no time from before.
    void Restart()
    {
        c.Reset(Rule());
        msWas[0] = msWas[1] = 0.0f;
        last = 0;
        changes = lowest = 0;
    }
    float True(int step, float full) const
    {
        const float area = static_cast<float>(kWidth[step] * kHeight[step]) / (960.0f * 544.0f);
        return step == 0 ? full : full * (1.0f - share * (1.0f - area)) + 1.5f;
    }
    // one picture whose full size GPU time is `full`
    int Picture(float full)
    {
        if (msWas[0] > 0.0f)
            c.Sample(msWas[0], stepWas[0], loadWas[0]);
        const int step = c.Decide(load);
        msWas[0] = msWas[1];
        stepWas[0] = stepWas[1];
        loadWas[0] = loadWas[1];
        msWas[1] = True(step, full);
        stepWas[1] = step;
        loadWas[1] = load;
        changes += step != last;
        last = step;
        lowest = step > lowest ? step : lowest;
        return step;
    }
    int Pictures(int n, float full)
    {
        int step = 0;
        for (int i = 0; i < n; ++i)
            step = Picture(full);
        return step;
    }
};

void Light()
{
    Run r;
    r.Pictures(600, 28.0f);
    CHECK(r.changes == 0, "light: %d changes", r.changes);
}

void Spike()
{
    Run r;
    r.Pictures(100, 28.0f);
    r.Picture(80.0f);
    r.Pictures(100, 28.0f);
    CHECK(r.changes == 0, "one spike made %d changes", r.changes);
}

void LongHeavy()
{
    Run r;
    r.Pictures(100, 28.0f);
    int firstSmall = -1;
    for (int i = 0; i < 20 && firstSmall < 0; ++i)
        if (r.Picture(36.0f) > 0)
            firstSmall = i;
    // 2.6 ms over a picture: the debt that counts is there after about five, seen two pictures late
    CHECK(firstSmall >= 3 && firstSmall <= 10, "down after %d pictures", firstSmall);
    int small = 0;
    for (int i = 0; i < 600; ++i)
        small += r.Picture(36.0f) > 0;
    CHECK(small >= 450, "long heavy: only %d of 600 pictures smaller", small);
    CHECK(r.c.debtMs() < 25.0f, "long heavy: %.1f ms owed", r.c.debtMs());
    r.Pictures(100, 60.0f);
    CHECK(r.c.step() == 2, "60 ms: step %d", r.c.step());
}

// A heavy stretch that the queue shows: more draws and splashes, known before any picture of it is measured.
void ComingLoad()
{
    Run r;
    r.load.draws = 250.0f;
    r.load.cards = 100.0f;
    r.Pictures(100, 30.0f);
    CHECK(r.c.step() == 0, "before the load: step %d", r.c.step());
    r.load.draws = 420.0f;
    r.load.splats = 70.0f;
    r.load.cards = 500.0f;
    // so much that three of them would take the time in hand
    const int step = r.Picture(34.0f);
    CHECK(r.c.PredictedMs(0, r.load) > 40.4f && step > 0, "the first picture of the stretch: step %d (predicted %.1f ms)", step,
          r.c.PredictedMs(0, r.load));
}

void SlowRecovery()
{
    Run r;
    r.Pictures(100, 45.0f);
    CHECK(r.c.step() == 2, "45 ms: step %d", r.c.step());
    int n = 0, at87 = -1, at100 = -1;
    for (; n < 400 && at100 < 0; ++n)
    {
        const int step = r.Picture(24.0f);
        if (step == 1 && at87 < 0)
            at87 = n;
        if (step == 0)
            at100 = n;
    }
    CHECK(at87 >= 10 && at100 >= at87 + 10, "up too fast: 87 %% after %d, 100 %% after %d pictures", at87, at100);
    CHECK(at100 >= 0 && at100 < 200, "not back up: %d", at100);
}

// The time in hand: long pictures now and then cost nothing, the same number of them in a row does.
void SlackUsedUp()
{
    Run r;
    r.Pictures(100, 31.0f);
    for (int i = 0; i < 600; ++i)
        r.Picture(i % 3 == 0 ? 38.0f : 31.0f); // every third is long, the two after it make up for it
    CHECK(r.changes == 0, "long pictures apart: %d changes", r.changes);
    r.Pictures(30, 38.0f);
    CHECK(r.c.step() > 0, "long pictures in a row: step %d", r.c.step());
    r.c.Rest();
    CHECK(r.c.debtMs() == 0.0f, "Rest keeps the debt");
}

// The debt rule changes size now and then at loads just over a picture; it must not do so picture by picture.
void NoSwinging()
{
    // loads at and between the limits, with noise, and a console that scales better or worse than the table says
    int most = 0, first = 0;
    for (float share : {0.25f, 0.45f, 0.65f})
        for (float full = 29.0f; full <= 38.0f; full += 0.25f)
        {
            Run r;
            r.share = share;
            r.Pictures(100, full);
            int changes = r.changes;
            for (int i = 0; i < 1800; ++i) // the first minute: the waits grow
                r.Picture(full + 0.6f * static_cast<float>((i * 7) % 5 - 2)); // +-1.2 ms
            first = r.changes - changes > first ? r.changes - changes : first;
            changes = r.changes;
            for (int i = 0; i < 1800; ++i)
                r.Picture(full + 0.6f * static_cast<float>((i * 7) % 5 - 2));
            most = r.changes - changes > most ? r.changes - changes : most;
            // under the frame time nothing moves
            CHECK(full > 32.0f || r.changes == changes, "swinging: share %.2f, %.2f ms: %d changes", share, full,
                  r.changes - changes);
        }
    CHECK(most <= 12, "swinging: up to %d changes in a minute", most);
    printf("most changes in a minute at a steady load: first %d, later %d\n", first, most);
    CHECK(first <= 24, "swinging in the first minute: %d changes", first);
}

void AfterALoad()
{
    Run r;
    for (int i = 0; i < Rule().settle; ++i)
        r.Picture(120.0f); // shaders and streaming
    CHECK(r.changes == 0, "went down on the pictures after a load");
    r.Pictures(100, 28.0f);
    CHECK(r.changes == 0 && r.c.step() == 0, "after the load: %d changes", r.changes);
    r.Pictures(100, 45.0f);
    r.c.Reset(Rule());
    CHECK(r.c.step() == 0 && r.c.PredictedMs(0, r.load) == 0.0f, "Reset keeps the step or the times");
}
// One rule in every place: the choice has no input for race or free ride. A load starts again as fresh, so the same times
// give the same sizes before and after one.
void SameEverywhere()
{
    Run fresh, again;
    again.Pictures(200, 50.0f); // a heavy place before
    again.Restart();
    CHECK(again.c.step() == 0 && again.c.debtMs() == 0.0f && again.c.PredictedMs(0, again.load) == 0.0f, "not a clean start");
    int differ = 0;
    for (int i = 0; i < 1200; ++i)
    {
        const float full = i < 300 ? 31.0f : i < 700 ? 36.0f : i < 900 ? 45.0f : 26.0f;
        differ += fresh.Picture(full) != again.Picture(full);
    }
    CHECK(differ == 0, "after a load: %d pictures of another size", differ);
    CHECK(fresh.changes > 0 && fresh.lowest == 2, "the load did not move the size");
    // 28 pictures a second is under the aim: smaller
    Run r;
    r.Pictures(Rule().settle + 300, 36.0f);
    CHECK(r.c.step() > 0, "28 a second: step %d", r.c.step());
}
// A standing picture that the larger size cannot hold: tried ever more rarely. A real drop of the load is taken at once.
void NoPulsing()
{
    Run r;
    r.Pictures(100, 28.0f);
    for (int i = 0; i < 1800; ++i)
        r.Picture(38.0f + 0.6f * static_cast<float>((i * 7) % 5 - 2));
    const int changes = r.changes;
    for (int i = 0; i < 5400; ++i)
        r.Picture(38.0f + 0.6f * static_cast<float>((i * 7) % 5 - 2));
    CHECK(r.changes - changes <= 18, "standing picture: %d changes in three minutes", r.changes - changes);
    CHECK(r.c.step() > 0, "standing picture: step %d", r.c.step());
    int up = -1;
    for (int i = 0; i < 100 && up < 0; ++i)
        if (r.Picture(24.0f) == 0)
            up = i;
    CHECK(up >= 10 && up <= 40, "load gone: full size after %d pictures", up);
}

// A wait that has grown is short again once a step up to that size has held.
void HeldStepUpForgiven()
{
    Run r;
    r.Pictures(100, 28.0f);
    for (int i = 0; i < 5400; ++i) // fails over and over: the wait is long now
        r.Picture(38.0f + 0.6f * static_cast<float>((i * 7) % 5 - 2));
    r.Pictures(900, 24.0f); // room to spare: up, and it holds
    CHECK(r.c.step() == 0, "room to spare: step %d", r.c.step());
    r.Pictures(100, 55.0f);
    CHECK(r.c.step() == 2, "heavy: step %d", r.c.step());
    r.Pictures(150, 34.5f); // 87 % fits (32.1 ms), but not with room to spare
    CHECK(r.c.step() < 2, "after a held step up the wait is still long: step %d", r.c.step());
}

// The detail step: only for a load that lasts at the smallest size, slowly, and it stays long.
void Detail()
{
    DetailStep d;
    for (int i = 0; i < 3000; ++i) // spikes, and a heavy load at a larger size
        d.Picture(i % 100 < 40 ? 3 : 2, 3, i % 100 < 40);
    CHECK(!d.on() && d.ramp() == 0.0f, "down for spikes");
    for (int i = 0; i < 3000; ++i)
        d.Picture(2, 3, true);
    CHECK(!d.on(), "down although a smaller size is left");
    int after = -1;
    float was = d.ramp(), most = 0.0f;
    for (int i = 0; i < 1000; ++i)
    {
        d.Picture(3, 3, true);
        if (d.on() && after < 0)
            after = i + 1;
        most = fabsf(d.ramp() - was) > most ? fabsf(d.ramp() - was) : most;
        was = d.ramp();
    }
    CHECK(after == kDetailAfter && d.ramp() == 1.0f, "lasting load: down after %d pictures", after);
    CHECK(most < 1.5f / kDetailRamp, "the ramp jumps by %.4f", most);
    for (int i = 0; i < 20 * kDetailBack; ++i) // room for almost two minutes, then heavy again
        d.Picture(i % kDetailBack == 0 ? 3 : 1, 3, false);
    CHECK(d.on(), "back although never two minutes of room");
    d.Picture(3, 3, true); // the two minutes start again
    for (int i = 0; i < kDetailBack - 1; ++i)
        d.Picture(1, 3, false);
    CHECK(d.on(), "back too early");
    d.Picture(0, 3, false);
    CHECK(!d.on(), "no detail back after two minutes of room");
    for (int i = 0; i < kDetailRamp; ++i)
        d.Picture(0, 3, false);
    CHECK(d.ramp() == 0.0f, "ramp back: %.3f", d.ramp());
    d.Reset();
    CHECK(!d.on() && d.ramp() == 0.0f, "a load: all as before");
}

// objauto: 50, then 35 while pictures are smaller, 25 only at the smallest size and over the aim; slides, and no pulsing.
void Ladder()
{
    DetailLadder l;
    for (int i = 0; i < 6000; ++i) // spikes of a third of the pictures
        l.Picture(i % 30 < 10 ? 2 : 0, 3, false, false);
    CHECK(l.rung() == 0 && l.at() == 0.0f && l.Scale(0.5f) == 0.5f && l.Scale(1.0f) == 1.0f, "down for spikes");
    int after = -1, there = -1;
    float was = 0.5f, most = 0.0f;
    bool falls = true;
    for (int i = 1; i <= 3000; ++i)
    {
        l.Picture(3, 3, false, false); // small, but in time
        after = after < 0 && l.sliding() ? i : after;
        there = after > 0 && there < 0 && !l.sliding() && l.rung() == 1 ? i : there;
        const float now = l.Scale(0.5f);
        falls = falls && now <= was;
        most = fmaxf(most, was - now);
        was = now;
    }
    CHECK(after < 0 || (after >= kRungAfter - 1 && after <= kRungAfter + 1), "35 after %d pictures", after);
    CHECK(there >= after + kRungDown - 1 && there <= after + kRungDown + 1, "there after %d", there);
    CHECK(falls && most < 0.16f / kRungDown, "one picture changes the distances by %.4f", most);
    CHECK(l.rung() == 1 && fabsf(l.Scale(0.5f) - 0.35f) < 1e-5f && !l.lowest(), "35 is not kept: %.3f", l.Scale(0.5f));
    CHECK(fabsf(l.Scale(0.3f) - 0.3f) < 1e-5f, "above lodscale");
    for (int i = 0; i < 3000; ++i)
        l.Picture(2, 3, true, false); // over, but a smaller size is left
    CHECK(l.rung() == 1, "25 although a smaller size is left");
    for (int i = 0; i < kLastRungAfter + kRungDown + 2; ++i)
        l.Picture(3, 3, true, false);
    CHECK(l.lowest() && fabsf(l.Scale(0.5f) - 0.25f) < 1e-5f, "25: %.3f", l.Scale(0.5f));
    for (int i = 0; i < 20000; ++i)
        l.Picture(0, 3, false, true);
    CHECK(l.lowest(), "back before the view distance");
    for (int i = 0; i < kRungBack - 1; ++i)
        l.Picture(1, 3, false, false);
    CHECK(l.rung() == 2, "back too early");
    for (int i = 0; i < 20000; ++i)
        l.Picture(1, 3, false, false);
    CHECK(l.rung() == 1 && !l.sliding(), "87 %% is room for 35 and not for full detail");

    // objautoleast 35: never 25, and the view distance may follow.
    l.Reset();
    for (int i = 0; i < 20000; ++i)
        l.Picture(3, 3, true, false, LastRung(35));
    CHECK(l.rung() == 1 && !l.sliding() && l.lowest(LastRung(35)) && !l.lowest() && fabsf(l.Scale(0.5f) - 0.35f) < 1e-5f, "below 35: %.3f", l.Scale(0.5f));
    CHECK(LastRung(25) == kRungs - 1 && LastRung(50) == 0, "last rungs");

    // A place where the coarser parts are just enough: each way back waits longer.
    l.Reset();
    int slides = 0, rung = 0;
    for (int i = 0; i < 30 * 60 * 60; ++i)
    {
        l.Picture(l.rung() == 0 && !l.sliding() ? 1 : 0, 3, false, false);
        slides += l.rung() != rung;
        rung = l.rung();
    }
    CHECK(slides >= 5 && slides <= 21, "%d slides in an hour", slides);
    l.Reset();
    CHECK(l.at() == 0.0f && l.rung() == 0, "a load: full detail");
}

// The fourth step (640x368) is taken only where resmin allows it.
void FourSteps()
{
    CHECK(LowestStepFor(75) == 2 && LowestStepFor(67) == 3 && LowestStepFor(100) == 2 && LowestStepFor(50) == 3 &&
              LowestStepFor(87) == 2,
          "lowest step of resmin");
    CHECK(kWidth[3] % 16 == 0 && kHeight[3] % 8 == 0, "640x368: alignment");
    Run three;
    three.Pictures(600, 55.0f);
    CHECK(three.c.step() == 2 && three.lowest == 2, "resmin 75: step %d", three.c.step());
    Table heavy = Rule();
    heavy.lowest = 3;
    Run four;
    four.c.Reset(heavy);
    four.Pictures(600, 55.0f);
    CHECK(four.c.step() == 3, "resmin 67, heavy: step %d", four.c.step());
    CHECK(four.c.PredictedMs(3, four.load) < four.c.PredictedMs(2, four.load), "67 not cheaper");
    int up = -1;
    for (int i = 0; i < 600; ++i)
        if (four.Picture(24.0f) == 0 && up < 0)
            up = i;
    CHECK(up > 0, "not back up from 67");
    Table t = Rule();
    t.lowest = 3;
    int most = 0;
    for (float full = 29.0f; full <= 60.0f; full += 0.25f)
    {
        Run r;
        r.c.Reset(t);
        r.Pictures(100, full);
        const int changes = r.changes;
        for (int i = 0; i < 1800; ++i)
            r.Picture(full + 0.6f * static_cast<float>((i * 7) % 5 - 2));
        most = r.changes - changes > most ? r.changes - changes : most;
    }
    CHECK(most <= 105, "swinging with four steps: up to %d changes in a minute", most);
}
} // namespace

int main()
{
    CHECK(StepOfPercent(100) == 0 && StepOfPercent(87) == 1 && StepOfPercent(75) == 2 && StepOfPercent(67) == 3, "steps");
    Light();
    Spike();
    LongHeavy();
    ComingLoad();
    SlackUsedUp();
    SlowRecovery();
    NoSwinging();
    AfterALoad();
    SameEverywhere();
    Detail();
    NoPulsing();
    HeldStepUpForgiven();
    FourSteps();
    Ladder();
    printf("auto_res_test: %d checks, %d failures\n", gChecks, gFails);
    return gFails ? 1 : 0;
}
