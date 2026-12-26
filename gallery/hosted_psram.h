// The Wi-Fi driver's receive buffers in PSRAM instead of internal RAM (see lib/hacore/src/hosted_alloc.h). Built with -DHOSTED_PSRAM, which also
// needs -Wl,--wrap=heap_caps_aligned_alloc (env:panel has both). Off, this file is empty.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef HOSTED_PSRAM
void* hosted_try_psram(size_t align, size_t size, uint32_t caps);   // a PSRAM block when the request is the driver's receive buffer and there is room, else nullptr
uint32_t hosted_psram_count();     // buffers placed in PSRAM so far
uint32_t hosted_psram_bytes();     // their total size
uint32_t hosted_psram_fallbacks(); // driver requests that PSRAM could not serve (they went to internal RAM as before)
#else
inline void* hosted_try_psram(size_t, size_t, uint32_t) { return nullptr; }
inline uint32_t hosted_psram_count() { return 0; }
inline uint32_t hosted_psram_bytes() { return 0; }
inline uint32_t hosted_psram_fallbacks() { return 0; }
#endif
