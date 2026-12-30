// How much of its stack a thread has used. The pattern has to be written by the thread itself: what is written before
// sceKernelStartThread was gone on the console (28 December 2026), and everything looked used.
#pragma once

#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#include <stdint.h>
#include <string.h>

namespace fuelgx
{

class StackUse
{
public:
    // First thing in the thread
    __attribute__((noinline)) void Paint()
    {
        SceKernelThreadInfo info;
        memset(&info, 0, sizeof(info));
        info.size = sizeof(info);
        const uintptr_t here = reinterpret_cast<uintptr_t>(__builtin_frame_address(0));
        if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) < 0 || !info.stack)
            return;
        const uintptr_t base = reinterpret_cast<uintptr_t>(info.stack);
        if (here <= base + kAway || here > base + static_cast<uint32_t>(info.stackSize))
            return;
        base_ = static_cast<volatile uint32_t*>(info.stack);
        size_ = static_cast<uint32_t>(info.stackSize);
        found_ = base_[0];
        words_ = static_cast<uint32_t>(here - kAway - base) / 4u; // This function and what it calls lie above that
        for (uint32_t i = 0u; i < words_; ++i)
            base_[i] = kPattern;
    }
    // In the same thread. 0: it could not be measured
    uint32_t Used() const
    {
        uint32_t i = 0u;
        while (i < words_ && base_[i] == kPattern)
            ++i;
        return words_ ? size_ - i * 4u : 0u;
    }
    uint32_t Size() const { return size_; }
    uint32_t Found() const { return found_; } // The lowest word before Paint

private:
    static constexpr uint32_t kPattern = 0x5a3cc3a5u, kAway = 1024u;
    volatile uint32_t* base_ = nullptr;
    uint32_t size_ = 0u, words_ = 0u, found_ = 0u;
};

} // namespace fuelgx
#endif
