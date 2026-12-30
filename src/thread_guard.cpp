// Guards of function-local statics (ARM C++ ABI 3.2.3: one word, bit 0 = initialised). The ones of libstdc++ only lock
// with pthread, and our threads come from sceKernelCreateThread: two threads could run the same initialiser at once.
// CMakeLists.txt makes the linker take these before libstdc++.a for every target.
#include <stdint.h>

#include <psp2/kernel/threadmgr.h>

namespace
{
enum : uint32_t
{
    kFree = 0u,
    kDone = 1u,
    kBusy = 0x100u,
};
constexpr SceUInt kWaitMicros = 100u; // Asleep, so that an initialising thread of lower priority gets on
} // namespace

extern "C" int __cxa_guard_acquire(uint32_t* guard)
{
    for (;;)
    {
        uint32_t state = kFree;
        if (__atomic_compare_exchange_n(guard, &state, static_cast<uint32_t>(kBusy), false, __ATOMIC_ACQUIRE, __ATOMIC_ACQUIRE))
            return 1;
        if (state & kDone)
            return 0;
        sceKernelDelayThread(kWaitMicros);
    }
}

extern "C" void __cxa_guard_release(uint32_t* guard) { __atomic_store_n(guard, static_cast<uint32_t>(kDone), __ATOMIC_RELEASE); }
extern "C" void __cxa_guard_abort(uint32_t* guard) { __atomic_store_n(guard, static_cast<uint32_t>(kFree), __ATOMIC_RELEASE); }
