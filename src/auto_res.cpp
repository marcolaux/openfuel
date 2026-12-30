#include "fuelgx/auto_res.h"

#include <algorithm>
#include <cstdlib>

namespace fuelgx
{
namespace autores
{
namespace
{
// Pixel share: step 1 on the console (renderscale 75): the back buffer scene of CR2, the camp
// west and the night got 6.2, 8.2 and 7.8 ms shorter of 34, 33 and 34 ms with 56 % of the pixels, a share of 0.41 to
// 0.56. The cost of the quad is an estimate until measured. Look ahead: a line through the whole races of 2026-12-24
// gives about 0.01 ms per draw and 0.001 per dust quad, and 0.15 to 0.2 per lens splash; it explains little of the
// spread. Triangles and mist are estimates.
// The rule was replayed over the console's whole races with vsync (2026-12-25, docs/CONSOLE_TESTING.md): the debt
// rule keeps nine of ten late pictures of Performance's CR2 away with a quarter of the pictures drawn smaller, the
// single picture rule needs more than a third.
// A step up that does not hold within 10 s makes the next wait to that size twice as long, up to 20 s (600 pictures), so
// that a standing picture does not pulse; one that holds 10 s makes it short again. A larger size predicted at 31 ms or
// less is taken after 10 pictures whatever failed before (replayed 2026-12-28 over camps and races of the console).
//                              frame   start down    up    debt   calm  miss   share quad  draw   ktri   card    mist    splat  after most win settle
constexpr Table kRule = {kFrameMs, 0,   0.0f,  37.0f, 24.0f, 14.0f, 33.3f, 0.45f, 1.5f, 0.01f, 0.01f, 0.001f, 0.002f, 0.15f, 10, 600, 300, 20, 31.0f};

// The times come one or two pictures late: this many, the one to be drawn included, will add to the debt as predicted.
constexpr float kAhead = 3.0f;
constexpr float kMostDebtMs = 30.0f; // past this the picture is late and the debt is paid by waiting
float Area(int step) { return static_cast<float>(kWidth[step] * kHeight[step]) / static_cast<float>(kWidth[0] * kHeight[0]); }

// GPU time at a step, from the time the same picture takes at full size.
float At(const Table& t, int step, float fullMs)
{
    return step == 0 ? fullMs : fullMs * (1.0f - t.pixelShare * (1.0f - Area(step))) + t.upscaleMs;
}
} // namespace

int StepOfPercent(int percent)
{
    int best = 0;
    for (int s = 1; s < kSteps; ++s)
        if (std::abs(kPercent[s] - percent) < std::abs(kPercent[best] - percent))
            best = s;
    return best;
}

int LowestStepFor(int resmin) { return std::max(kUsualLowest, StepOfPercent(resmin)); }

const Table& Rule() { return kRule; }

void Controller::Reset(const Table& table)
{
    table_ = &table;
    count_ = at_ = calm_ = clear_ = 0;
    step_ = table.startStep;
    settle_ = table.settle;
    debt_ = 0.0f;
    std::fill(need_, need_ + kSteps, table.upAfter);
    sinceUp_ = table.upWindow;
}

float Controller::LoadMs(const Load& l) const
{
    const Table& t = *table_;
    return t.msPerDraw * l.draws + t.msPerKtri * l.ktris + t.msPerCard * l.cards + t.msPerMist * l.mist +
           t.msPerSplat * l.splats;
}

void Controller::Sample(float gpuMs, int step, const Load& load)
{
    if (settle_ > 0)
    {
        --settle_;
        return;
    }
    if (gpuMs <= 0.0f || step < 0 || step >= kSteps)
        return;
    const Table& t = *table_;
    const float full =
        step == 0 ? gpuMs : std::max(0.0f, gpuMs - t.upscaleMs) / (1.0f - t.pixelShare * (1.0f - Area(step)));
    debt_ = std::min(std::max(0.0f, debt_ + gpuMs - t.frameMs), kMostDebtMs);
    base_[at_] = full - LoadMs(load);
    at_ = (at_ + 1) % 3;
    count_ = std::min(count_ + 1, 3);
}

// The middle of the last three: one long picture alone changes nothing, two of them do.
float Controller::Level() const
{
    if (count_ == 1)
        return base_[0];
    if (count_ == 2)
        return std::min(base_[0], base_[1]);
    const float a = base_[0], b = base_[1], c = base_[2];
    return std::max(std::min(a, b), std::min(std::max(a, b), c));
}

float Controller::PredictedMs(int step, const Load& load) const
{
    return count_ ? At(*table_, step, std::max(0.0f, Level() + LoadMs(load))) : 0.0f;
}

bool Controller::Over(int step, const Load& load) const
{
    const float ms = PredictedMs(step, load);
    if (table_->debtMs <= 0.0f)
        return ms > table_->downMs;
    return ms > table_->frameMs && debt_ + kAhead * (ms - table_->frameMs) > table_->debtMs;
}

bool Controller::Fits(int step, const Load& load) const
{
    const float ms = PredictedMs(step, load);
    if (ms > table_->upMs)
        return false;
    return table_->debtMs <= 0.0f || debt_ + kAhead * std::max(0.0f, ms - table_->frameMs) <= table_->calmDebtMs;
}

int Controller::Decide(const Load& coming)
{
    if (!count_)
        return step_;
    // a size that has held since the last step up is forgiven, and with it every smaller one
    if (sinceUp_ < table_->upWindow && ++sinceUp_ == table_->upWindow)
        std::fill(need_ + step_, need_ + kSteps, table_->upAfter);
    if (Over(step_, coming))
    {
        // down at once, as far as it takes
        const int was = step_;
        while (step_ < table_->lowest && Over(step_, coming))
            ++step_;
        // a step up that did not hold: wait longer before the next one to this size
        if (step_ != was && sinceUp_ < table_->upWindow)
        {
            need_[was] = std::min(need_[was] * 2, table_->upAfterMost);
            sinceUp_ = table_->upWindow;
        }
        calm_ = clear_ = 0;
    }
    else if (step_ > 0 && Fits(step_ - 1, coming))
    {
        clear_ = PredictedMs(step_ - 1, coming) <= table_->clearMs ? clear_ + 1 : 0;
        if (++calm_ >= need_[step_ - 1] || clear_ >= table_->upAfter)
        {
            --step_;
            sinceUp_ = 0;
            calm_ = clear_ = 0;
        }
    }
    else
        calm_ = clear_ = 0;
    return step_;
}

void DetailStep::Picture(int step, int trigger, bool over)
{
    if (!on_)
    {
        heavy_ = over && step >= trigger ? heavy_ + 1 : std::max(0, heavy_ - 1);
        if (heavy_ >= kDetailAfter)
        {
            on_ = true;
            heavy_ = quiet_ = 0;
        }
    }
    else
    {
        quiet_ = step <= 1 ? quiet_ + 1 : 0;
        if (quiet_ >= kDetailBack)
            on_ = false;
    }
    at_ = on_ ? std::min(at_ + 1, kDetailRamp) : std::max(at_ - 1, 0);
}

void DetailLadder::Picture(int step, int smallest, bool over, bool viewIsDown, int last)
{
    const int to = rung_ * kUnits;
    at_ = at_ < to ? std::min(at_ + kUnits / kRungDown, to) : std::max(at_ - kUnits / kRungUp, to);
    if (sliding())
        return; // what this rung brings is not seen yet
    if (sinceBack_ < kRungHeld && ++sinceBack_ == kRungHeld)
        std::fill(back_ + rung_, back_ + kRungs, kRungBack);
    small_ = step > 0 ? small_ + 1 : std::max(0, small_ - 1);
    heavy_ = over && step >= smallest ? heavy_ + 1 : std::max(0, heavy_ - 1);
    const bool less = rung_ < last && (rung_ == 0 ? small_ >= kRungAfter : heavy_ >= kLastRungAfter);
    // Room for 35 is a size of 87 % or better, for full detail the full size.
    const bool room = !viewIsDown && step < rung_;
    quiet_ = room ? quiet_ + 1 : std::max(0, quiet_ - 4);
    if (less)
    {
        if (sinceBack_ < kRungHeld)
            back_[rung_] = std::min(back_[rung_] * 2, kRungBackMost);
        sinceBack_ = kRungHeld;
        ++rung_;
    }
    else if (rung_ > 0 && quiet_ >= back_[rung_ - 1])
    {
        --rung_;
        sinceBack_ = 0;
    }
    else
        return;
    small_ = heavy_ = quiet_ = 0;
}

float DetailLadder::Scale(float full) const
{
    const int low = std::min(static_cast<int>(at()), kRungs - 2);
    const float part = at() - static_cast<float>(low);
    const float first = std::min(full, 0.01f * kRungPercent[low]), second = std::min(full, 0.01f * kRungPercent[low + 1]);
    return at_ == 0 ? full : (low == 0 ? full : first) * (1.0f - part) + second * part;
}

} // namespace autores
} // namespace fuelgx
