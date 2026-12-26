#ifdef HOSTED_PSRAM
#include "hosted_psram.h"

#include <esp_heap_caps.h>

#include "hosted_alloc.h"

extern "C" void* __real_heap_caps_aligned_alloc(size_t, size_t, uint32_t);

namespace {
constexpr uint32_t kDriverCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT;   // what hosted_malloc_align asks for after its PSRAM try is skipped
volatile uint32_t g_n = 0, g_bytes = 0, g_fallbacks = 0;   // plain counters: read for a log line, never for a decision
}  // namespace

void* hosted_try_psram(size_t align, size_t size, uint32_t caps) {
  if (!hacore::hosted_rx_wants_psram(align, size, caps, kDriverCaps)) return nullptr;
  void* p = __real_heap_caps_aligned_alloc(align, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
  if (p) { g_n = g_n + 1; g_bytes = g_bytes + (uint32_t)size; } else g_fallbacks = g_fallbacks + 1;
  return p;
}
uint32_t hosted_psram_count() { return g_n; }
uint32_t hosted_psram_bytes() { return g_bytes; }
uint32_t hosted_psram_fallbacks() { return g_fallbacks; }

#ifndef HEAP_LEDGER   // the ledger build has its own wrapper of this symbol, which calls hosted_try_psram too
extern "C" void* __wrap_heap_caps_aligned_alloc(size_t align, size_t size, uint32_t caps) {
  void* p = hosted_try_psram(align, size, caps);
  return p ? p : __real_heap_caps_aligned_alloc(align, size, caps);
}
#endif
#endif  // HOSTED_PSRAM
