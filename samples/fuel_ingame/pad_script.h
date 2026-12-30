#pragma once
// Plays the game by itself for a check: the lines after `play` in refviews.txt take the place of the controller, or those
// after a first line `start`, which play a normal start from the title on, while the game still loads.
//   press <UP|DOWN|LEFT|RIGHT|A|B|X|Y|L|R|START|QUIT> [frames]   one button, then a pause of 20 frames
//         A = Cross, B = Circle, X = Square, Y = Triangle, QUIT = START + SELECT
//   wait <frames>                                             nothing pressed
//   stick <x> <y> [frames]                                    left stick (-1..1, y down), then a pause of 20 frames
//   world                                                     nothing pressed until everything is loaded (`start`)
//   gas <frames>                                              full throttle
//   autodrive <frames> [km/h]                                 the computer drives the player's vehicle, for the gold time or for this
//                                                             speed on average; ends at the finish
//   event <name>                                              starts the race or challenge of that name, as its page does
//   rivals <km/h>                                             the other racers plan for this speed on average instead of the mission's time
//   put <x> <z> <yawRad>                                     sets the player's vehicle down there, in a free ride
//   meet <n>                                                 sets it down where the truck or Maverick of AddHubTrafficVehicle line n (from 0)
//                                                             drives, or if that is there already, 30 m in front of it, head on
//   hunt <frames>                                             the computer drives after the nearest truck or Maverick, in a hunt after
//                                                             the nearest car of it; ends when none is left
//   snap <name>                                               holds until the window picture is taken

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "fuelgx/vita_platform.h"

namespace fuelgx
{

class PadScript
{
public:
    enum class Step : uint8_t
    {
        Run,  // `pad` is filled in
        Snap, // `name()`: show the picture until SnapTaken()
        Done,
    };

    void Start(std::FILE* file) { file_ = file; }
    bool active() const { return file_ != nullptr; }
    const std::string& name() const { return name_; }
    const std::string& line() const { return line_; }
    bool newLine() const { return newLine_; } // a line was finished in this frame
    void SnapTaken() { name_.clear(); }
    void SetWorldLoaded() { worldLoaded_ = true; }
    bool driving() const { return driving_; }
    bool hunting() const { return hunting_; }
    bool TakePut(float at[3]) // once for each `put`: x, z, yaw
    {
        const bool now = put_;
        std::memcpy(at, putAt_, sizeof(putAt_));
        put_ = false;
        return now;
    }
    int TakeMeet() // once for each `meet`, else -1
    {
        const int now = meet_;
        meet_ = -1;
        return now;
    }
    std::string TakeEvent() // once for each `event`, else empty
    {
        std::string now;
        now.swap(event_);
        return now;
    }
    float driveKmh() const { return driveKmh_; } // 0: for the gold time
    float TakeRivalKmh() // once for each `rivals`, else 0
    {
        const float now = rivalKmh_;
        rivalKmh_ = 0.0f;
        return now;
    }
    void Arrived() // the race that was driven or the hunt is over: next line
    {
        if (driving_ || hunting_)
            left_ = 0;
        driving_ = hunting_ = false;
    }

    Step Next(platform::PadState* pad)
    {
        *pad = platform::PadState();
        pad->connected = true;
        newLine_ = false;
        if (!file_)
            return Step::Done;
        if (!name_.empty())
            return Step::Snap;
        if (forWorld_ && !worldLoaded_)
            return Step::Run;
        forWorld_ = false;
        if (left_ == 0)
        {
            newLine_ = !line_.empty();
            if (!Read())
                return Step::Done;
            if (!name_.empty())
                return Step::Snap;
        }
        const bool down = frame_ < hold_;
        if (down)
        {
            pad->lx = lx_;
            pad->ly = ly_;
        }
        if (down)
            pad->held = button_;
        if (down && frame_ == 0)
            pad->pressed = button_;
        if (frame_ == hold_)
            pad->released = button_;
        ++frame_;
        --left_;
        return Step::Run;
    }

private:
    bool Read()
    {
        char text[256];
        while (std::fgets(text, sizeof(text), file_))
        {
            char word[64] = {};
            int frames = 0;
            button_ = 0u;
            lx_ = ly_ = 0.0f;
            frame_ = hold_ = 0;
            driving_ = hunting_ = false;
            driveKmh_ = 0.0f;
            text[std::strcspn(text, "\r\n")] = '\0';
            line_ = text;
            if (std::sscanf(text, " snap %63s", word) == 1)
            {
                name_ = word;
                return true;
            }
            if (std::sscanf(text, " %63s", word) == 1 && std::strcmp(word, "world") == 0)
            {
                forWorld_ = true;
                left_ = 1;
                return true;
            }
            if (std::sscanf(text, " wait %d", &frames) == 1 && frames > 0)
            {
                left_ = frames;
                return true;
            }
            if (std::sscanf(text, " stick %f %f %d", &lx_, &ly_, &frames) >= 2)
            {
                hold_ = frames > 0 ? frames : 3;
                left_ = hold_ + 20;
                return true;
            }
            if (std::sscanf(text, " put %f %f %f", &putAt_[0], &putAt_[1], &putAt_[2]) == 3)
            {
                put_ = true;
                left_ = 1;
                return true;
            }
            if (std::sscanf(text, " event %n%63s", &frames, word) == 1)
            {
                event_ = text + frames;
                left_ = 1;
                return true;
            }
            if (std::sscanf(text, " rivals %f", &rivalKmh_) == 1)
            {
                left_ = 1;
                return true;
            }
            if (std::sscanf(text, " meet %d", &meet_) == 1)
            {
                left_ = 1;
                return true;
            }
            if (std::sscanf(text, " autodrive %d %f", &frames, &driveKmh_) >= 1 && frames > 0)
            {
                left_ = frames;
                driving_ = true;
                return true;
            }
            if (std::sscanf(text, " hunt %d", &frames) == 1 && frames > 0)
            {
                left_ = frames;
                hunting_ = true;
                return true;
            }
            if (std::sscanf(text, " gas %d", &frames) == 1 && frames > 0)
            {
                button_ = platform::kPadConfirm;
                left_ = hold_ = frames;
                return true;
            }
            if (std::sscanf(text, " press %63s %d", word, &frames) >= 1)
            {
                static constexpr struct { const char* name; uint32_t bit; } kButtons[] = {
                    {"UP", platform::kPadUp}, {"DOWN", platform::kPadDown}, {"LEFT", platform::kPadLeft}, {"RIGHT", platform::kPadRight},
                    {"A", platform::kPadConfirm}, {"B", platform::kPadBack}, {"X", platform::kPadSquare}, {"Y", platform::kPadTriangle},
                    {"L", platform::kPadL1}, {"R", platform::kPadR1}, {"START", platform::kPadStart}, {"SELECT", platform::kPadSelect},
                    {"QUIT", platform::kPadStart | platform::kPadSelect}};
                for (const auto& b : kButtons)
                    if (std::strcmp(word, b.name) == 0)
                        button_ = b.bit;
                hold_ = frames > 0 ? frames : 3;
                left_ = hold_ + 20;
                return true;
            }
        }
        std::fclose(file_);
        file_ = nullptr;
        driving_ = hunting_ = false;
        return false;
    }

    std::FILE* file_ = nullptr;
    std::string name_, line_;
    uint32_t button_ = 0u;
    float lx_ = 0.0f, ly_ = 0.0f;
    int frame_ = 0, hold_ = 0, left_ = 0;
    bool newLine_ = false;
    bool worldLoaded_ = false, forWorld_ = false;
    bool driving_ = false, hunting_ = false;
    bool put_ = false;
    int meet_ = -1;
    std::string event_;
    float driveKmh_ = 0.0f, rivalKmh_ = 0.0f;
    float putAt_[3] = {};
};

} // namespace fuelgx
