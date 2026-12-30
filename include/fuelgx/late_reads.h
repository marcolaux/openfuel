#pragma once
// Files that a picture asks for and does not wait for: the drawing thread asks, one other thread reads, and a later picture
// takes the result. No lock: a place belongs to the side its state names.

#include <atomic>
#include <cstdint>
#include <utility>

namespace fuelgx
{

template <class Job, uint32_t kPlaces = 48u>
class LateReads
{
public:
    enum class Answer : uint8_t
    {
        Unknown, // never asked for, or taken already
        Reading,
        Ready,
    };

    // The drawing thread.
    Answer Look(uint64_t key) const
    {
        const Place* p = Find(key);
        return !p ? Answer::Unknown : p->state.load(std::memory_order_acquire) == kReady ? Answer::Ready : Answer::Reading;
    }
    // False: every place is taken, ask again in the next picture.
    bool Ask(uint64_t key, Job job)
    {
        for (Place& p : m_places)
            if (p.state.load(std::memory_order_acquire) == kFree)
            {
                p.key = key;
                p.order = m_order++;
                p.job = std::move(job);
                p.state.store(kAsked, std::memory_order_release);
                return true;
            }
        return false;
    }
    // Only when Look says Ready.
    Job Take(uint64_t key)
    {
        Place* p = Find(key);
        Job job = std::move(p->job);
        p->job = Job();
        p->state.store(kFree, std::memory_order_release);
        return job;
    }
    // One that is Ready: when Ask finds no place, results that no picture came back for have to go.
    bool AnyReady(uint64_t* key) const
    {
        for (const Place& p : m_places)
            if (p.state.load(std::memory_order_acquire) == kReady)
            {
                *key = p.key;
                return true;
            }
        return false;
    }
    bool Idle() const // nothing is left to read
    {
        for (const Place& p : m_places)
            if (p.state.load(std::memory_order_acquire) == kAsked)
                return false;
        return true;
    }

    // The reading thread: the job that was asked for first, or null; Done when its result is in it.
    Job* Next()
    {
        m_now = nullptr;
        for (Place& p : m_places)
            if (p.state.load(std::memory_order_acquire) == kAsked && (!m_now || static_cast<int32_t>(p.order - m_now->order) < 0))
                m_now = &p;
        return m_now ? &m_now->job : nullptr;
    }
    void Done() { m_now->state.store(kReady, std::memory_order_release); }

private:
    enum : uint32_t
    {
        kFree,
        kAsked,
        kReady,
    };
    struct Place
    {
        std::atomic<uint32_t> state{kFree};
        uint32_t order = 0u;
        uint64_t key = 0u;
        Job job;
    };
    const Place* Find(uint64_t key) const
    {
        for (const Place& p : m_places)
            if (p.state.load(std::memory_order_acquire) != kFree && p.key == key)
                return &p;
        return nullptr;
    }
    Place* Find(uint64_t key) { return const_cast<Place*>(static_cast<const LateReads*>(this)->Find(key)); }

    Place m_places[kPlaces];
    Place* m_now = nullptr; // the reading thread's
    uint32_t m_order = 0u;  // the drawing thread's
};

} // namespace fuelgx
