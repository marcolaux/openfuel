// How hectic a race is, from 0 to 3, for RaceMusicPlayer. Worked out ten times a second from what the game knows. The rules are
// those the race music was tuned with (tools/own_music/live.py `Rules` and band.py `Start`): the start is a push forward but not the
// peak, the peak belongs to a rival beside the car and to the last metres, alone in front it is easy, and after a crash the
// music has to be earned back.
#pragma once

#include <math.h>
#include <stdint.h>

namespace fuelgx
{

struct RaceSeen
{
    float ahead = 999.0f, behind = 999.0f; // Metres to the nearest rival on either side; 999: nobody
    float left = 1.0e6f;                   // Metres to the finish
    int place = 1;
    bool going = false, over = false;
    bool down = false;     // On its roof, or about to be put back
    bool lastPart = false; // The last lap
};

class RaceHeat
{
public:
    void Reset() { *this = RaceHeat(); }
    float Heat() const { return heat_; }
    uint32_t Hits() const { return hits_; } // Places won so far
    const RaceSeen& Seen() const { return was_; }

    void Step(const RaceSeen& s, float dt)
    {
        const auto part = [](float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); };
        if (!s.down && was_.down)
        {
            chase_ = s.ahead > 60.0f ? s.ahead : 60.0f;
            heat_ = 0.3f;
        }
        const float near = s.ahead < s.behind ? s.ahead : s.behind;
        const bool alone = s.place == 1 && s.behind > 60.0f;
        float want = 0.0f;
        if (s.going)
        {
            want = 1.0f + 1.3f * part((60.0f - near) / 45.0f) + 0.9f * part((16.0f - near) / 8.0f);
            want = alone ? 0.8f : want;
            if (chase_ > 0.0f)
            {
                want = s.ahead < 30.0f ? want : 0.7f + 1.7f * powf(1.0f - part(s.ahead / chase_), 0.8f);
                chase_ = s.ahead < 30.0f ? 0.0f : chase_;
            }
            out_ += dt; // On the grid everybody is near
            want *= 0.55f + 0.45f * part((out_ - 6.0f) / 18.0f);
            want = s.lastPart && want < 1.9f ? 1.9f : want;
            want = s.left < 500.0f && s.place <= 3 ? 3.0f : want;
        }
        want = s.down || s.over ? 0.0f : want;
        heat_ += (want - heat_) * (1.0f - expf(-dt / (want > heat_ ? 1.2f : 4.0f)));
        heat_ = s.down ? 0.0f : heat_;
        if (s.going && !s.down)
        {
            if (s.lastPart && !was_.lastPart)
                heat_ = heat_ > 2.1f ? heat_ : 2.1f; // After the roll the whole band is there at once
            else if (s.place < was_.place)
                ++hits_;
            if (chase_ == 0.0f)
            {
                const float launch = out_ < 11.0f ? 2.15f : 2.15f - 0.95f * part((out_ - 11.0f) / 6.0f);
                const float top = out_ < 26.0f ? 2.3f : 3.0f;
                heat_ = heat_ > launch ? heat_ : launch;
                heat_ = heat_ < top ? heat_ : top;
                if (alone && !s.lastPart && heat_ > 1.2f)
                    heat_ = heat_ - 0.6f * dt > 1.2f ? heat_ - 0.6f * dt : 1.2f; // The band lets go at once
            }
            else
                heat_ = heat_ > 0.9f ? heat_ : 0.9f;
        }
        was_ = s;
    }

private:
    RaceSeen was_;
    float heat_ = 0.0f, chase_ = 0.0f, out_ = 0.0f;
    uint32_t hits_ = 0u;
};

} // namespace fuelgx
