#pragma once
// Finds a pointer by a 64-bit key without a division: open addressing in a power of two places, at most half of them taken. Beside a
// std::unordered_map, which keeps the order and owns the values. The Vita's processor has no instruction for a division, and the map
// needs one for the key and one for every neighbour it passes.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace fuelgx
{

template <typename T> class KeyTable
{
public:
    T* Find(uint64_t key) const
    {
        if (m_places.empty())
            return nullptr;
        for (uint32_t i = Home(key);; i = (i + 1u) & m_mask)
            if (m_places[i].value == nullptr || m_places[i].key == key)
                return m_places[i].value;
    }
    // Adds the key or replaces its value; never null.
    void Set(uint64_t key, T* value)
    {
        if (2u * (m_count + 1u) > m_places.size())
            Grow();
        uint32_t i = Home(key);
        while (m_places[i].value != nullptr && m_places[i].key != key)
            i = (i + 1u) & m_mask;
        m_count += m_places[i].value == nullptr ? 1u : 0u;
        m_places[i] = {key, value};
    }
    void Erase(uint64_t key)
    {
        if (Find(key) == nullptr)
            return;
        uint32_t gap = Home(key);
        while (m_places[gap].key != key)
            gap = (gap + 1u) & m_mask;
        // Those behind it that would no longer be found move up.
        for (uint32_t i = (gap + 1u) & m_mask; m_places[i].value != nullptr; i = (i + 1u) & m_mask)
            if (((i - Home(m_places[i].key)) & m_mask) >= ((i - gap) & m_mask))
            {
                m_places[gap] = m_places[i];
                gap = i;
            }
        m_places[gap] = {};
        --m_count;
    }
    size_t Size() const { return m_count; }

private:
    struct Place
    {
        uint64_t key = 0u;
        T* value = nullptr; // null: free
    };
    std::vector<Place> m_places;
    uint32_t m_count = 0u, m_mask = 0u, m_shift = 0u;

    uint32_t Home(uint64_t key) const
    {
        const uint32_t mixed = static_cast<uint32_t>(key) ^ static_cast<uint32_t>(key >> 32) * 0x85EBCA6Bu;
        return (mixed * 0x9E3779B1u) >> m_shift;
    }
    void Grow()
    {
        std::vector<Place> old;
        old.swap(m_places);
        m_places.resize(old.empty() ? 256u : 2u * old.size());
        m_mask = static_cast<uint32_t>(m_places.size()) - 1u;
        m_shift = 32u;
        for (size_t n = m_places.size(); n > 1u; n >>= 1)
            --m_shift;
        m_count = 0u;
        for (const Place& p : old)
            if (p.value != nullptr)
                Set(p.key, p.value);
    }
};

} // namespace fuelgx
