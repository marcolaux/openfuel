// Background threads read the memory card at a low priority. Only one call at a time gets at the card, and the call keeps it
// when its thread loses the processor in the middle: in a race that uses all three cores, one read of a few KiB took up to
// 6 s, and the music, which has half a second in store, waited behind it (docs/GAME_AUDIO.md, "Gaps in a full race").
// So a thread reads at the priority of the music and goes back to its own afterwards. `cardprio 0` turns it off. Not during
// the start: there the loader reads megabytes in one call, and the title has to keep moving; card_first.h orders those reads.
#pragma once
#include <atomic>

#include "fuelgx/tunable.h"

#ifdef __vita__
#include "fuelgx/card_first.h"
#include "fuelgx/load_turn.h"
#include <psp2/kernel/threadmgr.h>
#endif

namespace fuelgx
{
namespace card_priority
{

inline std::atomic<int> g_level{0}; // 0: no music thread yet, nothing is changed
inline tune::Tunable g_switch("cardprio", 1);

inline void SetLevel(int priority) { g_level.store(priority, std::memory_order_relaxed); }

// The priority to read at, or `own` when it stays. Small numbers go first. One step below the music is the game itself: only
// the threads below it can lose the processor to it.
inline int ForRead(int own, int level) { return level > 0 && own > level + 1 ? level : own; }

// Around each call that reads the card.
class Hold
{
public:
    Hold()
    {
#ifdef __vita__
        const int level = g_switch.get() > 0 ? g_level.load(std::memory_order_relaxed) : 0;
        if (level <= 0 || load_turn::Active())
            return;
        const int own = sceKernelGetThreadCurrentPriority();
        const int wanted = ForRead(own, level);
        if (wanted != own && sceKernelChangeThreadPriority(sceKernelGetThreadId(), wanted) >= 0)
            back_ = own;
#endif
    }
    ~Hold()
    {
#ifdef __vita__
        if (back_ > 0)
            sceKernelChangeThreadPriority(sceKernelGetThreadId(), back_);
#endif
    }
    Hold(const Hold&) = delete;
    Hold& operator=(const Hold&) = delete;

#ifdef __vita__
private:
    const card_first::Read first_;
    int back_ = 0;
#endif
};

} // namespace card_priority
} // namespace fuelgx
