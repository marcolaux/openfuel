// The size the world is drawn with, chosen before each picture from the GPU times of the pictures before and from what
// the queue of the coming one already holds (docs/CONSOLE_TESTING.md, "Automatic resolution"). No console code here:
// gxm_autores.cpp applies it, tests/auto_res_test.cpp checks it.
#pragma once

namespace fuelgx
{
namespace autores
{

// Step 0 is the whole screen. The others are drawn into a surface of their own and enlarged (the HUD follows at 960x544).
// The last step is used only where Table::lowest allows it (tunable resmin).
constexpr int kSteps = 4;
constexpr int kPercent[kSteps] = {100, 87, 75, 67};
constexpr int kWidth[kSteps] = {960, 832, 720, 640};
constexpr int kHeight[kSteps] = {544, 472, 408, 368};
constexpr int kUsualLowest = 2; // the smallest step without resmin

int StepOfPercent(int percent); // the step of kPercent closest to it

// What the draw queue of a picture holds for the world.
struct Load
{
    float draws = 0.0f;  // meshes
    float ktris = 0.0f;  // thousands of their triangles
    float cards = 0.0f;  // quads of dust, smoke, spray and water (quad pool and batches)
    float mist = 0.0f;   // quads of the turned billboards (mist, camp smoke)
    float splats = 0.0f; // mud and water on the lens that bend a copy of the picture
};

constexpr float kFrameMs = 33.367f; // two blanks

// The numbers of the rule, one set for every place and for Performance and Quality. Two ways to decide: with debtMs 0 the
// picture to come alone (above downMs, smaller); else, as built, the time in hand, the running sum of what the pictures
// took over frameMs.
struct Table
{
    float frameMs;     // the time a picture may take on average (debt rule)
    int startStep;     // after a load, and while nothing is measured
    float downMs;      // single picture rule: predicted above this, drawn smaller
    float upMs;        // and larger again only when the larger one is predicted below this (both rules)
    float debtMs;      // debt rule: smaller when the debt, with the pictures not yet timed, would pass this
    float calmDebtMs;  // and larger again only when it would stay below this
    float missMs;      // for the log: a picture above this missed the aim
    float pixelShare;  // part of the GPU time of a picture that goes with the number of its pixels
    float upscaleMs;   // the enlarging quad with the grade
    float msPerDraw, msPerKtri, msPerCard, msPerMist, msPerSplat; // the look ahead
    int upAfter;       // pictures in a row that must fit before one step up
    int upAfterMost;   // a step up that is taken back within upWindow pictures doubles that number, up to this one
    int upWindow;
    int settle;        // samples left out after a load: shaders and streaming make them long
    float clearMs;     // the larger size predicted at or below this: upAfter pictures are enough, whatever failed before
    int lowest = kUsualLowest; // the smallest step the rule may take
};

const Table& Rule(); // 30 pictures a second

int LowestStepFor(int resmin); // the smallest step of the tunable resmin: kUsualLowest or smaller

class Controller
{
public:
    void Reset(const Table& table);
    // A finished picture: its GPU time, the step it was drawn with and what it held.
    void Sample(float gpuMs, int step, const Load& load);
    // The step for the picture that is about to be drawn.
    int Decide(const Load& coming);
    float PredictedMs(int step, const Load& load) const; // 0 while nothing is measured
    void Rest() { debt_ = 0.0f; } // the world stands behind a menu: no time is owed afterwards
    float debtMs() const { return debt_; }
    int step() const { return step_; }
    const Table& table() const { return *table_; }

private:
    float LoadMs(const Load& load) const;
    float Level() const; // full size GPU time without the load part
    bool Over(int step, const Load& load) const;
    bool Fits(int step, const Load& load) const;
    const Table* table_ = &Rule();
    float base_[3] = {};
    float debt_ = 0.0f;
    int count_ = 0, at_ = 0, step_ = 0, calm_ = 0, settle_ = 0;
    int clear_ = 0;              // pictures in a row with room to spare
    int need_[kSteps] = {};      // pictures that must fit before a step up to this size
    int sinceUp_ = 0;            // pictures since the last step up
};

// The detail step (tunable detailstep), one rung below the sizes: far objects fade out sooner. Only for a load that lasts
// at the smallest size, and back only after a long quiet time, so it does not pulse.
constexpr int kDetailAfter = 150;  // pictures over the aim at the trigger size, net of the others: 5 s
constexpr int kDetailBack = 3600;  // pictures in a row with room (87 % or better) before the detail comes back: 2 min
constexpr int kDetailRamp = 300;   // pictures from full detail to the reduced one and back: 10 s

class DetailStep
{
public:
    void Reset() { *this = DetailStep(); } // a load: full detail
    // One picture: the size chosen for it, the smallest size at which a lasting load counts, and whether it is predicted to
    // take longer than the aim.
    void Picture(int step, int trigger, bool over);
    bool on() const { return on_; }
    float ramp() const { return static_cast<float>(at_) / static_cast<float>(kDetailRamp); } // 0 full detail, 1 reduced

private:
    bool on_ = false;
    int heavy_ = 0, quiet_ = 0, at_ = 0;
};

// The detail of the world's objects (tunable objauto): the per cent of the original's distances at which a coarser part is taken,
// from the value of `lodscale` over 35 to 25. The sizes answer single pictures, this one answers what lasts: to 35 when the
// picture has been smaller for a while, to 25 when even the smallest size does not suffice, and back only after a long quiet
// time. It slides, so that objects change one after the other as they do when one drives past; the view distance of DetailStep
// comes after its last rung.
constexpr int kRungs = 3;
constexpr float kRungPercent[kRungs] = {50.0f, 35.0f, 25.0f};
constexpr int kRungAfter = 300;      // pictures below full size, net of the others, before 35: 10 s
constexpr int kLastRungAfter = 150;  // pictures over the aim at the smallest size, net of the others, before 25: 5 s
constexpr int kRungDown = 240;       // pictures of a slide of one rung: 8 s
constexpr int kRungUp = 480;         // and back: 16 s
constexpr int kRungBack = 1800;      // pictures with room, net of four times the others, before one rung back: 1 min
constexpr int kRungBackMost = 14400; // a step back that did not hold doubles that time, up to this
constexpr int kRungHeld = 3600;      // it held when nothing asked for less in this many pictures after the slide

// The last rung that is allowed when no coarser parts than `percent` are wanted.
constexpr int LastRung(int percent)
{
    return percent >= 50 ? 0 : percent >= 35 ? 1 : 2;
}

class DetailLadder
{
public:
    void Reset() { *this = DetailLadder(); } // a load: full detail
    // One picture: the size chosen for it, the smallest size allowed, whether it is predicted to take longer than the aim, and
    // whether DetailStep is down (it goes back first).
    // `last`: the rung after which there is none (tunable objautoleast).
    void Picture(int step, int smallest, bool over, bool viewIsDown, int last = kRungs - 1);
    int rung() const { return rung_; }                         // where it goes to
    float at() const { return static_cast<float>(at_) / kUnits; } // 0 full detail .. kRungs - 1
    bool sliding() const { return at_ != rung_ * kUnits; }
    bool lowest(int last = kRungs - 1) const { return at_ >= last * kUnits; }
    // The factor for WorldCullView::lodScale; `full` is that of lodscale. Never above it.
    float Scale(float full) const;

private:
    static constexpr int kUnits = kRungUp;
    int rung_ = 0, at_ = 0;
    int small_ = 0, heavy_ = 0, quiet_ = 0;
    int back_[kRungs] = {kRungBack, kRungBack, kRungBack}; // before a step back to this rung
    int sinceBack_ = kRungHeld;
};

} // namespace autores
} // namespace fuelgx
