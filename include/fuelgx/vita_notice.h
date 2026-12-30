#pragma once
// Messages of the system's dialog on a black screen, for what must be said when the game's own drawing cannot be used yet.
#ifdef __vita__
#include <cstdint>
#include <functional>
#include <string>

namespace fuelgx
{
// Until the player confirms it, on a picture of its own. End the program after it.
void ShowNotice(const char* text);

struct NoticeBar
{
    std::string text;
    uint32_t percent = 0u;
};
// Runs `work` on a thread of its own and shows a message with a bar until it is done, if it takes longer than
// `patienceMs`. `bar` is asked for every picture. With the renderer alive, whose display buffer it uses: between two pictures.
// `work` may use the renderer, this thread does not in the meantime.
void ShowWhile(uint32_t patienceMs, const std::function<void()>& work, const std::function<NoticeBar()>& bar);
}
#endif
