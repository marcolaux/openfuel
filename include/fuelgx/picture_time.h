// The processor's time of a picture: from the end of the picture before to the end of this one, without what the game thread waited for the
// display. The same number as `cpu` in the csv. Both times are of the game thread: with `submitahead` the picture is handed to the
// display on the submit thread, which hardly waits there, and the wait shows on the game thread only. Knows no renderer (tests/picture_time_test.cpp).
#pragma once

#include <cstdint>

namespace fuelgx
{

class PictureTime
{
public:
    // At the end of a picture, on the game thread. `now`, `waited`: microseconds.
    void End(uint64_t now, uint32_t waited)
    {
        const uint64_t since = m_last != 0u ? now - m_last : 0u;
        m_cpuMs = since > waited ? static_cast<float>(since - waited) * 0.001f : 0.0f;
        m_last = now;
    }
    float cpuMs() const { return m_cpuMs; } // of the last picture; 0: not known

private:
    uint64_t m_last = 0u;
    float m_cpuMs = 0.0f;
};

} // namespace fuelgx
