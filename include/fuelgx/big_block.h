#pragma once
// Memory for the few very large tables that stay as long as the game runs: the points of the roads, the heights of the ground,
// the music store. On the Vita they lie in the physically contiguous main memory (26 MiB that nothing else here uses, with the
// cache like the C heap) and leave the 160 MiB of the heap to everything that comes and goes. When that memory is full or
// refused, they are in the heap as before.
#include <stddef.h>
#include <stdint.h>

#include <new>
#include <utility>
#include <vector>

namespace fuelgx
{
constexpr size_t kBigBlockBytes = 1024u * 1024u; // smaller ones stay in the heap; also the unit in which the Vita gives this memory

#ifdef __vita__
void* TakeBigBlock(size_t bytes); // src/heap_watch.cpp; never null (operator new when there is no other place)
void GiveBigBlock(void* block);
void LogBigBlock(const char* name, const void* block, size_t bytes); // where it went
#else
inline void* TakeBigBlock(size_t bytes) { return ::operator new(bytes); }
inline void GiveBigBlock(void* block) { ::operator delete(block); }
inline void LogBigBlock(const char*, const void*, size_t) {}
#endif

// For std::vector. resize() leaves new elements of plain types unset: they are written right afterwards.
template <class T>
struct BigBlockAllocator
{
    using value_type = T;
    BigBlockAllocator() = default;
    template <class U>
    BigBlockAllocator(const BigBlockAllocator<U>&) {}
    T* allocate(size_t count)
    {
        const size_t bytes = count * sizeof(T);
        return static_cast<T*>(bytes < kBigBlockBytes ? ::operator new(bytes) : TakeBigBlock(bytes));
    }
    void deallocate(T* block, size_t count)
    {
        if (count * sizeof(T) < kBigBlockBytes)
            ::operator delete(block);
        else
            GiveBigBlock(block);
    }
    template <class U>
    void construct(U* at) { ::new (static_cast<void*>(at)) U; }
    template <class U, class... Args>
    void construct(U* at, Args&&... args) { ::new (static_cast<void*>(at)) U(std::forward<Args>(args)...); }
    template <class U>
    bool operator==(const BigBlockAllocator<U>&) const { return true; }
    template <class U>
    bool operator!=(const BigBlockAllocator<U>&) const { return false; }
};

using BigBytes = std::vector<uint8_t, BigBlockAllocator<uint8_t>>;
} // namespace fuelgx
