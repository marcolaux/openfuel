#pragma once
// The world behind a menu stands (tunable `menustill`, docs/MENUS.md): it is drawn once more into the full size world
// surfaces, and from then on only that picture is enlarged, so that no world is queued. Grade, tint and horizon glow are
// laid over it in every picture as before.

#include <cstddef>
#include <cstdint>

namespace fuelgx
{

enum class WorldStill : uint8_t
{
    Off,  // the world is queued and drawn as usual
    Take, // queued and drawn full size, and kept
    Show, // not queued: the kept picture stands in for it
};

// Of the picture that is being queued. Every picture starts at Off.
void SetWorldStill(WorldStill still);
// A kept picture is there to be shown. Ask only while nothing is being drawn (after FinishSubmit).
bool WorldStillHeld();
// `menustill`. A scripted run draws its world unless perf.cfg or the line of the list asks for the still picture.
bool MenuStillAllowed();

// Which of the three a picture is. `key` stands for everything the world is seen with: another one and the picture is
// taken anew.
class MenuStillGate
{
public:
    static constexpr uint32_t kSettle = 4u;    // pictures of the same key before it is taken
    static constexpr uint32_t kPatience = 90u; // then it is taken although the world is not whole

    WorldStill Step(bool wanted, uint64_t key, bool whole, bool held)
    {
        if (!wanted)
        {
            same_ = 0u;
            taken_ = false;
            key_ = 0u;
            return WorldStill::Off;
        }
        if (key != key_)
        {
            key_ = key;
            same_ = 0u;
            taken_ = false;
        }
        else if (same_ < kPatience)
            ++same_;
        if (taken_ && held)
            return WorldStill::Show;
        taken_ = same_ >= kPatience || (same_ >= kSettle && whole);
        return taken_ ? WorldStill::Take : WorldStill::Off;
    }

private:
    uint64_t key_ = 0u;
    uint32_t same_ = 0u;
    bool taken_ = false;
};

// FNV-1a over the bytes of what the world is seen with.
class MenuStillKey
{
public:
    void Add(const void* data, size_t size)
    {
        const uint8_t* p = static_cast<const uint8_t*>(data);
        for (size_t i = 0; i < size; ++i)
            hash_ = (hash_ ^ p[i]) * 1099511628211ull;
    }
    template <class T> void Add(const T& value) { Add(&value, sizeof(value)); }
    // Coarse, for what creeps: a change under 1/64 keeps the picture.
    void Step(float value) { Add(static_cast<int32_t>(value * 64.0f)); }
    uint64_t value() const { return hash_; }

private:
    uint64_t hash_ = 14695981039346656037ull;
};

} // namespace fuelgx
