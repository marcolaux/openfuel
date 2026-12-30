#pragma once
// At the start two threads read the memory card (load_turn.h, Beside), and the card serves them side by side: what the garage
// waits for came later by all that the other thread read meanwhile. While a Window is open the second loader reads in small
// pieces, and only while nobody else reads: it uses the time in which the first one unpacks and builds.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <stddef.h>
#include <stdint.h>
#include <thread>

#include "fuelgx/load_turn.h"
#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#endif

namespace fuelgx
{
namespace card_first
{

constexpr size_t kPiece = 128u * 1024u;     // about 10 ms: what a read of the first loader waits for at most
constexpr uint32_t kQuietMicros = 3000u;    // so long after a read of another thread: the next one often follows at once

inline std::atomic<bool> g_open{false};
inline std::atomic<int> g_reading{0};       // calls of all threads but the second loader
inline std::atomic<uint32_t> g_lastEnd{0u};
inline std::atomic<uint32_t> g_waits{0u}, g_waitedMicros{0u};

inline uint32_t Now()
{
#ifdef __vita__
    return static_cast<uint32_t>(sceKernelGetProcessTimeWide());
#else
    return static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
}

inline void Pause()
{
#ifdef __vita__
    sceKernelDelayThread(1000);
#else
    std::this_thread::sleep_for(std::chrono::microseconds(200));
#endif
}

class Window
{
public:
    explicit Window(bool on) : on_(on)
    {
        if (on_)
            g_open.store(true);
    }
    ~Window() { Close(); }
    void Close() // whoever waits goes on
    {
        if (on_)
            g_open.store(false);
        on_ = false;
    }
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

private:
    bool on_;
};

// How much of `bytes` one call may read.
inline size_t Piece(size_t bytes) { return g_open.load() && load_turn::IsBeside() ? std::min(bytes, kPiece) : bytes; }

// Around each call that reads the card (part of card_priority::Hold).
class Read
{
public:
    Read()
    {
        if (!g_open.load(std::memory_order_relaxed))
            return;
        if (!load_turn::IsBeside())
        {
            counted_ = true;
            g_reading.fetch_add(1);
            return;
        }
        const uint32_t since = Now();
        bool waited = false;
        while (g_open.load() && (g_reading.load() > 0 || Now() - g_lastEnd.load() < kQuietMicros))
        {
            waited = true;
            Pause();
        }
        if (waited)
        {
            g_waits.fetch_add(1u);
            g_waitedMicros.fetch_add(Now() - since);
        }
    }
    ~Read()
    {
        if (!counted_)
            return;
        g_lastEnd.store(Now()); // before the count: the second loader must not slip in between
        g_reading.fetch_sub(1);
    }
    Read(const Read&) = delete;
    Read& operator=(const Read&) = delete;

private:
    bool counted_ = false;
};

} // namespace card_first
} // namespace fuelgx
