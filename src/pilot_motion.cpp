#include "fuelgx/pilot_motion.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "fuelgx/dpc_mesh.h"

namespace fuelgx
{

namespace
{

// 0x005D3660. `rank`: a new clip gives way to one of higher rank. `order`: which layer lies on top. `mode`: what the
// new clip does to a lower one: 0 plays beside it, 1 waits for it to fade, 2 lets it move to the other layer.
struct Priority
{
    int8_t rank, order, mode;
};
constexpr Priority kPriority[kPilotStateCount] = {
    {0, 1, 2},  {1, 2, 2},  {1, 2, 2},  {6, 3, 1},  {6, 3, 1},   {5, 5, 1},   {5, 5, 1},   {12, 9, 1},
    {3, 3, 2},  {3, 3, 0},  {3, 2, 0},  {3, 2, 0},  {3, 2, 0},   {7, 4, 1},   {10, 7, 0},  {10, 7, 0},
    {10, 7, 0}, {8, 4, 1},  {8, 4, 1},  {8, 4, 1},  {8, 4, 1},   {9, 6, 1},   {9, 6, 1},   {9, 6, 1},
    {9, 6, 1},  {9, 6, 1},  {9, 6, 1},  {9, 6, 1},  {9, 6, 1},   {9, 6, 1},   {9, 6, 1},   {9, 6, 1},
    {9, 6, 1},  {9, 6, 1},  {9, 6, 1},  {9, 6, 1},  {9, 6, 1},   {14, 10, 1}, {16, 10, 1}, {15, 10, 1},
    {17, 10, 1}, {6, 3, 1}, {6, 3, 1},  {4, 3, 1},  {4, 3, 2},   {14, 9, 0},  {13, 9, 0},
};

constexpr float kAtOnce = -1.0f; // As a speed
constexpr float kFadeOut = 1.5f; // Per second, layers nobody asks for

const char* const kClassNames[kDriverClassCount] = {nullptr, "BUGGY", "BUGGYROAD", "BIKE", "BIKEROAD", "BIKECHOPPER",
                                                    "BIKETRAIL", "MUSCLE", "QUAD", "QUADTRAIL", "SUV", "TRUCK"};

const char* StateSuffix(DriverClass cls, int state)
{
    static const char* const kNames[kPilotStateCount] = {
        "IDLE",       "FRONT",      "BACK",       "RIGHT",      "LEFT",          "DRIFTRIGHT",    "DRIFTLEFT",
        "RECUL",      "IDLE0",      "STOPTOWAIT", "IDLE1",      "IDLE2",         "IDLE3",         "JUMP",
        "JUMP1",      "JUMP2",      "JUMP3",      "JUMPRIGHT",  "JUMPLEFT",      "JUMPFRONT",     "JUMPBACK",
        "IDLE",       "OVERTAKERIGHT1", "OVERTAKERIGHT2", "OVERTAKERIGHT3", "IDLE", "OVERTAKELEFT1", "OVERTAKELEFT2",
        "OVERTAKELEFT3", "IDLE",    "ANGRYRIGHT1", "ANGRYRIGHT2", "ANGRYRIGHT3", "IDLE",         "ANGRYLEFT1",
        "ANGRYLEFT2", "ANGRYLEFT3", "WIN",        "LOSE",       "LOSE",          "LOSE",          "RIGHTSPEED",
        "LEFTSPEED",  "OFFROAD",    "BOOST",      "LAND",       "IMPACT"};

    if (!IsRiderClass(cls))
    {
        switch (state)
        {
        case kPilotRight: case kPilotDriftRight: case kPilotJumpRight: case kPilotRightSpeed: return "RIGHT";
        case kPilotLeft: case kPilotDriftLeft: case kPilotJumpLeft: case kPilotLeftSpeed: return "LEFT";
        case kPilotWin: return "1ST";
        case kPilotWin + 1: case kPilotWin + 2: case kPilotWin + 3: return "LOSE";
        default: return "IDLE";
        }
    }
    switch (cls)
    {
    case DriverClass::Bike:
        if (state == kPilotStand1)
            return "IDLE2";
        if (state > kPilotWin && state <= kPilotWin + 3)
            return "IDLE0";
        break;
    case DriverClass::BikeSport:
        if (state >= kPilotTrick1 && state < kPilotTrick1 + 3)
            return "JUMP";
        break;
    case DriverClass::BikeChopper:
        if (state == kPilotTrick1 + 1)
            return "JUMP3";
        if (state == kPilotTuck || state == kPilotLand)
            return "IDLE";
        break;
    case DriverClass::Quad:
    case DriverClass::QuadTrail:
        if (state == kPilotDriftRight)
            return "RIGHT";
        if (state == kPilotDriftLeft)
            return "LEFT";
        break;
    default: break;
    }
    if (cls != DriverClass::Bike && cls != DriverClass::BikeSport && cls != DriverClass::BikeTrail)
    {
        if (state == kPilotRightSpeed)
            return "RIGHT";
        if (state == kPilotLeftSpeed)
            return "LEFT";
    }
    return kNames[state];
}

// States of a class that play the same animation, by the first of them. The original numbers its animations; some of
// one name have several numbers, which count as different (0x005D6950).
int ClipKey(DriverClass cls, int state)
{
    if (state < 0)
        return -1;
    const bool gesture = state >= kPilotPassedRight && state < kPilotWin;
    if (gesture && (state - kPilotPassedRight) % 4 == 0)
        return kPilotIdle;
    const bool bike = IsBikeClass(cls), rider = IsRiderClass(cls);
    if (!bike && (state == kPilotDriftRight || state == kPilotRightSpeed || (!rider && state == kPilotJumpRight)))
        return kPilotRight;
    if (!bike && (state == kPilotDriftLeft || state == kPilotLeftSpeed || (!rider && state == kPilotJumpLeft)))
        return kPilotLeft;
    if (!rider && state > kPilotLeft && (state < kPilotWin || state > kPilotWin + 3))
        return kPilotIdle;
    return state;
}

float Clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
float Excess(float v) { return Clamp01(2.0f * (std::fabs(v) - 0.5f)); } // How far a control is past its middle

// Up to two states that the situation asks for (0x005D5BB0): the first two win.
struct Wishes
{
    int state[2] = {kPilotFree, kPilotFree};
    float weight[2] = {}, speed[2] = {};

    void Add(int s, float w, float v)
    {
        const int i = state[0] == kPilotFree ? 0 : 1;
        if (i == 1 && state[1] != kPilotFree)
            return;
        state[i] = s;
        weight[i] = w;
        speed[i] = v;
    }
};

float Approach(float now, float target, float speed, float dt)
{
    if (now > target)
        return std::max(target, speed == kAtOnce ? 0.0f : now - speed * dt);
    if (now < target || now == 0.0f)
        return std::min(target, speed == kAtOnce ? 100.0f : now + speed * dt);
    return target;
}

// The clip of layer `from` starts again at full weight on the free layer `to` (0x005D4520).
void MoveLayer(PilotMotion* m, int from, int to)
{
    m->state[to] = m->state[from];
    m->weight[to] = 1.0f;
    m->time[to] = 0.0f;
    m->state[from] = kPilotFree;
}

// The layer for a new clip while layer `free` (1 or 2) is unused; 0 = none now (0x005D4430).
int ChooseLayer(PilotMotion* m, int state, int free)
{
    m->waiting = kPilotFree;
    const int other = 3 - free;
    const int playing = m->state[other];
    if (playing == kPilotFree)
        return 1;
    const Priority& mine = kPriority[state];
    const Priority& theirs = kPriority[playing];
    if (mine.rank < theirs.rank)
    {
        if (theirs.mode != 2)
            return 0;
        if (free == 1)
            return 1;
        MoveLayer(m, 1, 2);
        return 1;
    }
    switch (mine.mode)
    {
    case 0: return other; // Takes its place
    case 1:
        m->waiting = static_cast<int8_t>(playing);
        return free;
    default:
        if (free == 1)
            MoveLayer(m, 2, 1);
        return 2;
    }
}

// Brings the two layers closer to what is asked for (0x005D3B40). Returns what is left of the gesture, -1 = unknown.
float Mix(PilotMotion* m, const PilotClipSet* clips, Wishes want, float dt, bool gestureStarted)
{
    const auto duration = [&](int state)
    {
        const PilotClip* c = clips ? clips->Find(m->cls, state) : nullptr;
        return c ? c->duration : 0.0f;
    };
    int clip[2] = {-1, -1};
    for (int i = 0; i < 2; ++i)
    {
        if (want.state[i] != kPilotFree && want.state[i] != m->waiting)
            clip[i] = ClipKey(m->cls, want.state[i]);
        if (clip[i] == kPilotIdle) // Plays anyway
            clip[i] = -1;
    }
    if (clip[0] == clip[1])
        clip[1] = -1;
    for (int i = 0; i < 2; ++i)
        if (want.weight[i] == 0.0f)
            clip[i] = -1;

    bool playing[2] = {};
    bool showsGesture = gestureStarted;
    for (int layer = 1; layer < 3; ++layer)
    {
        if (m->state[layer] == kPilotFree)
        {
            m->weight[layer] = 0.0f;
            continue;
        }
        if (m->gesture == m->state[layer])
            showsGesture = true;
        const int c = ClipKey(m->cls, m->state[layer]);
        const int i = c == clip[0] ? 0 : (c == clip[1] ? 1 : -1);
        if (i >= 0)
        {
            m->weight[layer] = Approach(m->weight[layer], want.weight[i], want.speed[i], dt);
            playing[i] = true;
            continue;
        }
        const double weight = static_cast<double>(m->weight[layer]) - static_cast<double>(dt) * kFadeOut;
        m->weight[layer] = static_cast<float>(weight);
        if (weight <= 0.0)
        {
            if (m->waiting == m->state[layer])
                m->waiting = kPilotFree;
            m->state[layer] = kPilotFree;
            m->weight[layer] = 0.0f;
        }
    }

    float left = -1.0f;
    if (showsGesture)
        left = m->gestureTime >= 0.0f ? m->gestureTime : duration(m->gesture);

    for (int layer = 1; layer < 3; ++layer)
    {
        if (m->state[layer] != kPilotFree)
            continue;
        const int i = (!playing[0] && clip[0] >= 0) ? 0 : ((!playing[1] && clip[1] >= 0) ? 1 : -1);
        if (i < 0)
            continue;
        const int chosen = ChooseLayer(m, want.state[i], layer);
        if (chosen == 0)
            continue;
        layer = chosen;
        m->state[layer] = static_cast<int8_t>(want.state[i]);
        m->weight[layer] = want.speed[i] == kAtOnce ? 1.0f : 0.0f;
        m->time[layer] = 0.0f;
        playing[i] = true;
        if (m->gesture == want.state[i])
            left = duration(want.state[i]);
    }
    return left;
}

// Lean and steering in the air (0x005D4AA0). Returns true when a trick starts, which plays at its own speed.
bool WishesInAir(PilotMotion* m, const PilotMotionInput& in, Wishes* want)
{
    if (in.airTime <= 0.8f || m->trick)
        return false;
    m->landing = true;
    if (in.airTime > 2.0f && in.climbSpeed > 8.0f && m->cls != DriverClass::BikeSport)
    {
        StartPilotGesture(m, kPilotTrick1, 3);
        m->trick = true;
        return true;
    }
    const bool leans = std::fabs(in.lean) > 0.5f, steers = std::fabs(in.steer) > 0.5f;
    if (leans)
        want->Add(in.lean < 0.0f ? kPilotJumpBack : kPilotJumpFront, Excess(in.lean), 3.0f);
    if (steers)
        want->Add(in.steer > 0.0f ? kPilotJumpRight : kPilotJumpLeft, Excess(in.steer), 4.0f);
    if (!leans && !steers)
    {
        m->gesture = kPilotFree;
        want->Add(kPilotJump, Clamp01(2.0f * in.airTime), 4.0f);
    }
    return false;
}

// Standing still: engine running, foot down after five seconds, small moves, ready when a pedal is pressed. Returns
// how fast the gesture comes in.
float Stand(PilotMotion* m, const PilotMotionInput& in)
{
    const bool none = m->gesture == kPilotFree;
    switch (m->phase)
    {
    case 0:
        if (m->timer >= 5.0f && IsRiderClass(m->cls))
        {
            if (!none)
                return 3.0f;
            m->phase = 1u;
            StartPilotGesture(m, kPilotStopToWait, 1);
            return kAtOnce;
        }
        m->timer += in.dt;
        if (none)
            StartPilotGesture(m, kPilotStand0, 1);
        return 1.0f;
    case 1:
        if (none)
        {
            m->phase = 2u;
            StartPilotGesture(m, kPilotStand1, 1);
        }
        return kAtOnce;
    case 2:
        if (in.player && in.pedal)
        {
            m->phase = 3u;
            StartPilotGesture(m, kPilotStand0, 1);
            m->timer = 0.0f;
            return 1.0f;
        }
        if (none)
            StartPilotGesture(m, kPilotStand1, 3);
        return kAtOnce;
    case 3:
        if (in.player && !in.pedal)
        {
            m->phase = 0u;
            m->timer = 0.0f;
            return 3.0f;
        }
        if (m->timer > 0.5f)
        {
            m->phase = 0u;
            m->timer = 0.0f;
            m->gesture = kPilotFree;
            m->gestureTime = -1.0f;
            return 3.0f;
        }
        if (none)
            StartPilotGesture(m, kPilotStand0, 1);
        m->timer += in.dt;
        return 1.0f;
    default:
        m->phase = 0u;
        StartPilotGesture(m, kPilotStand0, 1);
        return 1.0f;
    }
}

// How fast turning comes in; drivers of the other vehicles have no speed of their own.
float TurnSpeed(DriverClass cls, float otherwise)
{
    switch (cls)
    {
    case DriverClass::Bike: return 2.0f;
    case DriverClass::BikeSport:
    case DriverClass::BikeTrail: return 1.75f;
    case DriverClass::BikeChopper: return 1.5f;
    default: return otherwise;
    }
}

} // namespace

uint32_t PilotClipName(DriverClass cls, int state)
{
    const uint32_t c = static_cast<uint32_t>(cls);
    if (c == 0u || c >= kDriverClassCount || state < 0 || state >= kPilotStateCount)
        return 0u;
    char text[48];
    std::snprintf(text, sizeof(text), "PILOT_%s%s", kClassNames[c], StateSuffix(cls, state));
    return DpcNameId(text);
}

PilotClipSet::PilotClipSet()
{
    for (uint32_t c = 0u; c < kDriverClassCount; ++c)
        for (int s = 0; s < kPilotStateCount; ++s)
        {
            names_[c][s] = PilotClipName(static_cast<DriverClass>(c), s);
            index_[c][s] = -1;
        }
}

PilotClip* PilotClipSet::Add(uint32_t nameCrc)
{
    if (nameCrc == 0u)
        return nullptr;
    if (nameCrc == kPilotStandingClipName)
        return &standing;
    int16_t at = -1;
    for (uint32_t c = 1u; c < kDriverClassCount; ++c)
        for (int s = 0; s < kPilotStateCount; ++s)
        {
            if (names_[c][s] != nameCrc)
                continue;
            if (at < 0)
                at = index_[c][s] >= 0 ? index_[c][s] : static_cast<int16_t>(clips_.size());
            index_[c][s] = at;
        }
    if (at < 0)
        return nullptr;
    if (static_cast<size_t>(at) == clips_.size())
        clips_.emplace_back();
    return &clips_[static_cast<size_t>(at)];
}

const PilotClip* PilotClipSet::Find(DriverClass cls, int state) const
{
    const uint32_t c = static_cast<uint32_t>(cls);
    if (c >= kDriverClassCount || state < 0 || state >= kPilotStateCount || index_[c][state] < 0)
        return nullptr;
    const PilotClip& clip = clips_[static_cast<size_t>(index_[c][state])];
    return clip.tracks.empty() ? nullptr : &clip;
}

size_t PilotClipSet::bytes() const
{
    size_t n = sizeof(*this) + clips_.capacity() * sizeof(PilotClip);
    const auto add = [&n](const PilotClip& c) {
        n += c.rotations.capacity() * sizeof(PilotClip::RotKey) + c.tracks.capacity() * sizeof(PilotClip::Track) +
             (c.scales.capacity() + c.moves.capacity()) * sizeof(PilotClip::VecKey);
    };
    add(standing);
    for (const PilotClip& c : clips_)
        add(c);
    return n;
}

void ResetPilotMotion(PilotMotion* motion, DriverClass cls)
{
    if (!motion)
        return;
    const uint32_t random = motion->randomState;
    *motion = PilotMotion();
    motion->randomState = random;
    motion->cls = cls;
}

int StartPilotGesture(PilotMotion* m, int first, int count)
{
    m->randomState = m->randomState * 1664525u + 1013904223u;
    int state = first + static_cast<int>((m->randomState >> 16) % static_cast<uint32_t>(count));
    if (count > 1 && state == m->lastGesture && ++state >= first + count)
        state = first;
    m->gesture = m->lastGesture = static_cast<int8_t>(state);
    return state;
}

void PilotRankGesture(PilotMotion* m, bool gained, bool rightSide)
{
    StartPilotGesture(m, gained ? (rightSide ? kPilotPassedRight : kPilotPassedLeft)
                                : (rightSide ? kPilotAngryRight : kPilotAngryLeft), 4);
}

void PilotFinishGesture(PilotMotion* m, int rank)
{
    StartPilotGesture(m, kPilotWin + (rank >= 0 && rank < 3 ? rank : 3), 1);
}

void StepPilotMotion(PilotMotion* m, const PilotClipSet* clips, const PilotMotionInput& in)
{
    if (!m || m->cls == DriverClass::None)
        return;
    for (float& t : m->time)
        t += in.dt;
    m->noContactTime = in.wheelContact ? 0.0f : m->noContactTime + in.dt;

    const bool rider = IsRiderClass(m->cls);
    const bool quad = m->cls == DriverClass::Quad || m->cls == DriverClass::QuadTrail;
    Wishes want;
    float gestureSpeed = 3.0f;
    bool level = quad;
    const auto shows = [m](int s) { return m->state[1] == s || m->state[2] == s; };

    if (in.race == PilotRace::Over)
    {
        m->trick = m->landing = false;
        m->phase = 4u;
    }
    else if (in.race == PilotRace::Countdown)
    {
        StartPilotGesture(m, kPilotStand0, 1);
        m->timer = 0.0f;
        m->phase = 4u;
        level = false;
    }
    else
    {
        if (m->phase != 4u && in.speed > 1.0f)
        {
            m->gesture = kPilotFree;
            m->timer = 0.0f;
            m->phase = 4u;
        }
        if (m->noContactTime > 0.1f)
        {
            level = false;
            if (WishesInAir(m, in, &want))
                gestureSpeed = 5.0f;
        }
        else
        {
            if (m->landing)
            {
                gestureSpeed = kAtOnce;
                StartPilotGesture(m, kPilotLand, 1);
                m->trick = m->landing = false;
            }
            else if (in.hitSpeed > 4.0f)
            {
                gestureSpeed = kAtOnce;
                StartPilotGesture(m, kPilotImpact, 1);
                m->trick = false;
            }
            else if (in.speed > 1.0f)
            {
                m->timer = 0.0f;
                if (in.reversing)
                {
                    level = quad || !rider;
                    m->gesture = kPilotFree;
                    want.Add(kPilotReverse, 1.0f, 4.0f);
                }
                const float rough = std::min(1.0f, in.roughness * 50.0f) * std::min(1.0f, in.speed * 0.04f);
                if (m->noContactTime < 0.1f && rough > 0.0f)
                    want.Add(kPilotOffroad, rough, 3.0f);
            }
            else
            {
                level = quad || !rider;
                gestureSpeed = Stand(m, in);
            }

            float speed = shows(kPilotRight) || shows(kPilotLeft) ? 1.0f : 3.0f;
            if (in.rearSliding && in.sideSpeed > 0.2f && in.steer > 0.5f && !shows(kPilotDriftLeft))
            {
                level = true;
                want.Add(kPilotDriftRight, 1.0f, speed);
            }
            else if (in.rearSliding && in.sideSpeed < -0.2f && in.steer < -0.5f && !shows(kPilotDriftRight))
            {
                level = true;
                want.Add(kPilotDriftLeft, 1.0f, speed);
            }

            const float lean = Excess(in.lean), steer = Excess(in.steer);
            const bool driving = m->phase == 4u;
            const bool fast = in.topSpeedKmh > 0.0f && in.speed >= 0.85f * in.topSpeedKmh * 0.869565f * 0.277778f;
            if (in.lean > 0.5f || (fast && !shows(kPilotOffroad)))
            {
                speed = 3.0f;
                if (fast)
                    want.Add(kPilotTuck, 1.0f, 3.0f);
                else // Standing it only takes the place
                    want.Add(driving ? kPilotFront : kPilotIdle, lean, 3.0f);
            }
            if (fast && !shows(kPilotOffroad) && !shows(kPilotLeft) && !shows(kPilotRight))
            {
                // At top speed only a hard turn moves the driver.
                const bool sharp = driving && !in.rearSliding && std::fabs(in.steer) > 0.95f;
                if (sharp)
                    level = false;
                want.Add(!sharp ? kPilotIdle : (in.steer > 0.0f ? kPilotRightSpeed : kPilotLeftSpeed), 1.0f,
                         TurnSpeed(m->cls, speed));
            }
            else
            {
                if (in.lean < -0.5f && m->gesture != kPilotLand)
                {
                    speed = 3.0f;
                    want.Add(driving ? kPilotBack : kPilotIdle, lean, speed);
                }
                if ((driving || !rider) && std::fabs(in.steer) > 0.95f)
                    want.Add(in.steer > 0.0f ? kPilotRight : kPilotLeft, steer, TurnSpeed(m->cls, speed));
            }
        }
    }

    if (m->gesture == kPilotFree)
    {
        m->gestureTime = Mix(m, clips, want, in.dt, false);
    }
    else
    {
        // The gesture takes the layer of the weaker wish.
        const int g = m->gesture;
        Wishes with;
        const int kept = want.state[0] == kPilotFree ? 1 : (want.state[1] == kPilotFree || want.weight[0] >= want.weight[1] ? 0 : 1);
        const bool second = want.state[0] != kPilotFree && want.state[1] != kPilotFree && kept == 0;
        const int own = second ? 1 : 0;
        with.state[own] = g;
        with.weight[own] = 1.0f;
        with.speed[own] = gestureSpeed;
        with.state[1 - own] = want.state[kept];
        with.weight[1 - own] = want.weight[kept];
        with.speed[1 - own] = want.speed[kept];
        m->gestureTime = Mix(m, clips, with, in.dt, m->gestureTime > 0.0f);
        if (m->gestureTime > 0.0f)
        {
            m->gestureTime -= in.dt;
            if (m->gestureTime <= in.dt)
            {
                m->gesture = kPilotFree;
                m->gestureTime = -1.0f;
            }
        }
    }

    m->levelChest = level;
    m->chestRate = level ? 1.05f : (m->phase != 4u ? 1.8f : 1.1f);
    m->chestFree = !rider || (!level && m->chestKnown && m->trick);
    m->chestDt += in.dt;
}

uint32_t PilotLayers(const PilotMotion& m, const PilotClipSet& clips, PilotLayer out[3])
{
    uint32_t count = 0u;
    int8_t order[3];
    for (int l = 0; l < 3; ++l)
    {
        const PilotClip* clip = m.state[l] == kPilotFree ? nullptr : clips.Find(m.cls, m.state[l]);
        if (!clip || (l > 0 && m.weight[l] <= 0.0f))
            continue;
        const int8_t o = kPriority[m.state[l]].order;
        uint32_t at = count++;
        for (; at > 1u && order[at - 1u] > o; --at) // Layer 0 stays below
        {
            out[at] = out[at - 1u];
            order[at] = order[at - 1u];
        }
        out[at] = {clip, m.time[l], l == 0 ? 1.0f : std::min(1.0f, m.weight[l])};
        order[at] = o;
    }
    return count;
}

} // namespace fuelgx
