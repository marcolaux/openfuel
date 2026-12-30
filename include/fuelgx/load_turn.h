#pragma once
// While the game loads, two threads use the renderer: the one that loads, and the one that shows the title and the menu
// (start_screen.h). Everything both of them touch (GXM, the tables of textures and buffers, the handles of the pictures)
// belongs to whoever has the turn. The functions that change those tables take it themselves, so the code that loads needs
// to know nothing of this; a picture has it from its first draw to the hand-over to the display.
//
// Outside the start nothing is loaded this way, and a Hold is one read of a flag. The submit thread (submit_ahead.h) is
// not used while this is active: a picture is through when its turn ends.
#include <stdint.h>

namespace fuelgx
{
namespace load_turn
{

// The calling thread loads from here on, another one shows pictures. `basePriority`: that of the game's thread, for
// LoadPriority; the loader itself runs below it. End: the other thread has ended.
void Begin(int basePriority);
void End();
bool Active();

// A second thread that loads beside the first one: while it lives, the calling thread counts as the loader.
class Beside
{
public:
    Beside();
    ~Beside();
    Beside(const Beside&) = delete;
    Beside& operator=(const Beside&) = delete;
};
bool IsBeside(); // the calling thread

// The priority to count from for a thread made now. The loader makes threads that live on after it: they get their
// distance to the game, not to the loader. `current`: the priority of the calling thread.
int LoadPriority(int current);

// First come, first served: neither side can take the turn twice while the other one waits. May be nested.
class Hold
{
public:
    explicit Hold(const char* what);
    ~Hold();
    Hold(const Hold&) = delete;
    Hold& operator=(const Hold&) = delete;

private:
    bool held_ = false;
};

// For what may only happen with the turn and does not take it itself (drawing, state, scenes, programs): a caller without it
// gets into the log as FAIL, as with FinishSubmitFor. Cheap: one read of a flag outside the start.
bool RequireSlow(const char* what);
inline bool Require(const char* what) { return !Active() || RequireSlow(what); }

struct Stats
{
    uint32_t missing = 0; // Require without the turn
    uint32_t loaderHolds = 0;
    uint32_t loaderWaitMicros = 0;    // all it waited for the other thread
    uint32_t loaderLongestMicros = 0; // the longest time a picture could have to wait
    const char* loaderLongestWhat = "";
    uint32_t pictures = 0;
    uint32_t pictureLongestMicros = 0; // of a turn of the other thread
    uint32_t pictureLongestWaitMicros = 0;
};
Stats GetStats(); // after End, or with the turn

// Who is at the turn this moment, for a line in boot_steps.txt; read without it.
struct TurnNow
{
    uint32_t next = 0u, serving = 0u;
    bool held = false, loader = false;
    const char* what = "";
};
TurnNow Peek();

} // namespace load_turn
} // namespace fuelgx
