#pragma once
// Whether the C heap can still take something that may be left out (a texture, a prop, a sound). A failed operator new ends
// the program, so what is optional asks first; what is not is not asked.
#include <stdint.h>

namespace fuelgx
{
#ifdef __vita__
bool HeapHasRoom(uint32_t bytes, const char* what); // src/heap_watch.cpp; false: logged with `what`
bool GpuHasRoom(uint32_t bytes); // src/livery_wreck.cpp; the same for the memory of textures and meshes
#else
inline bool HeapHasRoom(uint32_t, const char*) { return true; }
inline bool GpuHasRoom(uint32_t) { return true; }
#endif
} // namespace fuelgx
