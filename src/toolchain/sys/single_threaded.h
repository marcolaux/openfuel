// libstdc++ asks this header (in <ext/atomicity.h>) whether reference counts need atomic instructions. The vitasdk has none,
// so it falls back to "is pthread linked?". Our threads come from sceKernelCreateThread, the answer was no, and every
// std::shared_ptr count was a plain load and store: a cell shared by two workers could be freed while in use.
#pragma once

static const char __libc_single_threaded __attribute__((unused)) = 0;
