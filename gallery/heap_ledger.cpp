#ifdef HEAP_LEDGER
#include "heap_ledger.h"

#include <esp_heap_caps.h>
#include <esp_memory_utils.h>
#include <freertos/FreeRTOS.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "applog.h"
#include "hosted_psram.h"
#include "ptr_table.h"

// The real allocators, as the linker names them under --wrap.
extern "C" {
void* __real_malloc(size_t);
void* __real_calloc(size_t, size_t);
void* __real_realloc(void*, size_t);
void __real_free(void*);
void* __real__malloc_r(void*, size_t);
void* __real__calloc_r(void*, size_t, size_t);
void* __real__realloc_r(void*, void*, size_t);
void __real__free_r(void*, void*);
void* __real_heap_caps_malloc(size_t, uint32_t);
void* __real_heap_caps_calloc(size_t, size_t, uint32_t);
void* __real_heap_caps_realloc(void*, size_t, uint32_t);
void __real_heap_caps_free(void*);
void* __real_heap_caps_aligned_alloc(size_t, size_t, uint32_t);
void* __real_heap_caps_aligned_calloc(size_t, size_t, size_t, uint32_t);
void __real_heap_caps_aligned_free(void*);
void* __real_heap_caps_malloc_default(size_t);
void* __real_heap_caps_realloc_default(void*, size_t);
extern int _instruction_reserved_start, _instruction_reserved_end;   // the flash text, from the linker script
}

namespace {

struct Entry {
  uint32_t ptr;      // 0 = empty
  uint32_t pc[3];    // the nearest return addresses above the wrapper, 0 when fewer were found
  uint16_t size;     // clamped to 65535
  uint8_t phase;
  uint8_t pad;
};
static_assert(sizeof(Entry) == 20, "entry size");

constexpr uint32_t kSlots = 16384;   // 320 KB in PSRAM; the panel holds some two thousand blocks in internal RAM
constexpr int kPhases = 16;

hacore::PtrTable<Entry> g_t;   // kSlots entries in PSRAM (see ptr_table.h); the lock below guards it
Entry* g_tab = nullptr;      // its memory
Entry* g_snap = nullptr;     // a copy for the dump, so the lock is held for the copy only
volatile uint8_t g_phase = 0;
const char* g_names[kPhases] = {"boot"};
uint8_t g_nphase = 1;
volatile uint32_t g_dropped = 0;   // adds that found no room in a probe run
portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;

// Is `a` the address after a call? A RISC-V call is jal/jalr with rd = ra (4 bytes), or c.jal / c.jalr (2 bytes). Cuts stack words that only look like code.
bool after_call(uint32_t a) {
  if ((a & 1) || a < (uint32_t)&_instruction_reserved_start + 4 || a >= (uint32_t)&_instruction_reserved_end) return false;
  const uint16_t h2 = *(const uint16_t*)(a - 2);
  if ((h2 & 0xF07F) == 0x9002 && ((h2 >> 7) & 0x1F) != 0) return true;   // c.jalr
  if ((h2 & 0xE003) == 0x2001) return true;                              // c.jal (RV32)
  const uint32_t w = (uint32_t)*(const uint16_t*)(a - 4) | ((uint32_t)h2 << 16);
  const uint32_t op = w & 0x7F;
  return (op == 0x6F || op == 0x67) && ((w >> 7) & 0x1F) == 1;
}

// The first three call-return addresses found on the stack above this frame. No frame pointers in the precompiled libraries, so the stack is scanned.
void __attribute__((noinline)) callers(uint32_t* out) {
  out[0] = out[1] = out[2] = 0;
  const uint32_t* sp = (const uint32_t*)__builtin_frame_address(0);
  int n = 0;
  for (int i = 0; i < 160 && n < 3; i++) {
    const uint32_t v = sp[i];
    if (after_call(v) && (n == 0 || out[n - 1] != v)) out[n++] = v;
  }
}

void add(void* p, size_t size) {
  if (!g_tab || !p || !esp_ptr_internal(p)) return;
  Entry e;
  callers(e.pc);
  e.ptr = (uint32_t)p;
  e.size = size > 65535 ? 65535 : (uint16_t)size;
  e.phase = g_phase;
  e.pad = 0;
  portENTER_CRITICAL_SAFE(&g_mux);
  const bool ok = g_t.put(e);   // the outer wrapper's add comes last and wins
  portEXIT_CRITICAL_SAFE(&g_mux);
  if (!ok) g_dropped++;
}

void del(void* p) {
  if (!g_tab || !p || !esp_ptr_internal(p)) return;
  portENTER_CRITICAL_SAFE(&g_mux);
  g_t.erase((uint32_t)p);
  portEXIT_CRITICAL_SAFE(&g_mux);
}

}  // namespace

extern "C" {
// A macro per shape; every wrapper calls the real function, then records. An allocation that fails records nothing.
void* __wrap_malloc(size_t n) { void* p = __real_malloc(n); add(p, n); return p; }
void* __wrap_calloc(size_t a, size_t b) { void* p = __real_calloc(a, b); add(p, a * b); return p; }
void* __wrap_realloc(void* o, size_t n) { void* p = __real_realloc(o, n); if (p || n == 0) del(o); add(p, n); return p; }
void __wrap_free(void* p) { del(p); __real_free(p); }
void* __wrap__malloc_r(void* r, size_t n) { void* p = __real__malloc_r(r, n); add(p, n); return p; }
void* __wrap__calloc_r(void* r, size_t a, size_t b) { void* p = __real__calloc_r(r, a, b); add(p, a * b); return p; }
void* __wrap__realloc_r(void* r, void* o, size_t n) { void* p = __real__realloc_r(r, o, n); if (p || n == 0) del(o); add(p, n); return p; }
void __wrap__free_r(void* r, void* p) { del(p); __real__free_r(r, p); }
void* __wrap_heap_caps_malloc(size_t n, uint32_t c) { void* p = __real_heap_caps_malloc(n, c); add(p, n); return p; }
void* __wrap_heap_caps_calloc(size_t a, size_t b, uint32_t c) { void* p = __real_heap_caps_calloc(a, b, c); add(p, a * b); return p; }
void* __wrap_heap_caps_realloc(void* o, size_t n, uint32_t c) { void* p = __real_heap_caps_realloc(o, n, c); if (p || n == 0) del(o); add(p, n); return p; }
void __wrap_heap_caps_free(void* p) { del(p); __real_heap_caps_free(p); }
void* __wrap_heap_caps_aligned_alloc(size_t al, size_t n, uint32_t c) {
  void* p = hosted_try_psram(al, n, c);   // the Wi-Fi driver's receive buffers (a no-op without -DHOSTED_PSRAM)
  if (!p) p = __real_heap_caps_aligned_alloc(al, n, c);
  add(p, n);
  return p;
}
void* __wrap_heap_caps_aligned_calloc(size_t al, size_t a, size_t b, uint32_t c) { void* p = __real_heap_caps_aligned_calloc(al, a, b, c); add(p, a * b); return p; }
void __wrap_heap_caps_aligned_free(void* p) { del(p); __real_heap_caps_aligned_free(p); }
void* __wrap_heap_caps_malloc_default(size_t n) { void* p = __real_heap_caps_malloc_default(n); add(p, n); return p; }
void* __wrap_heap_caps_realloc_default(void* o, size_t n) { void* p = __real_heap_caps_realloc_default(o, n); if (p || n == 0) del(o); add(p, n); return p; }
}

void heap_ledger_begin() {
  if (g_tab) return;
  g_tab = (Entry*)__real_heap_caps_calloc(kSlots, sizeof(Entry), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  g_snap = (Entry*)__real_heap_caps_malloc(kSlots * sizeof(Entry), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!g_tab || !g_snap) { g_tab = nullptr; LOGE("ledger", "no PSRAM for the table"); return; }
  g_t.init(g_tab, kSlots);
  LOGI("ledger", "recording internal-RAM blocks, %u slots", (unsigned)kSlots);
}

uint8_t heap_ledger_phase(const char* n) {
  for (uint8_t i = 0; i < g_nphase; i++)
    if (g_names[i] == n || !strcmp(g_names[i], n)) { g_phase = i; return i; }
  if (g_nphase >= kPhases) return g_phase;
  g_names[g_nphase] = n;   // the caller's literal; it outlives the run
  g_phase = g_nphase;
  return g_nphase++;
}

namespace {
int by_key(const void* a, const void* b) {
  const Entry* x = (const Entry*)a;
  const Entry* y = (const Entry*)b;
  if (x->phase != y->phase) return x->phase < y->phase ? -1 : 1;
  for (int i = 0; i < 3; i++) if (x->pc[i] != y->pc[i]) return x->pc[i] < y->pc[i] ? -1 : 1;
  return 0;
}
struct Group { Entry first; uint32_t n, bytes; uint16_t max; };
int by_bytes(const void* a, const void* b) {
  const Group* x = (const Group*)a;
  const Group* y = (const Group*)b;
  return x->bytes == y->bytes ? 0 : x->bytes > y->bytes ? -1 : 1;
}
}  // namespace

void heap_ledger_dump(const char* label, int phase, int top) {
  if (!g_tab) return;
  portENTER_CRITICAL_SAFE(&g_mux);
  memcpy(g_snap, g_tab, kSlots * sizeof(Entry));
  portEXIT_CRITICAL_SAFE(&g_mux);
  uint32_t m = 0;
  uint32_t cnt[kPhases] = {}, byt[kPhases] = {};
  for (uint32_t i = 0; i < kSlots; i++) {
    if (!g_snap[i].ptr) continue;
    cnt[g_snap[i].phase]++;
    byt[g_snap[i].phase] += g_snap[i].size;
    if (phase < 0 || g_snap[i].phase == phase) g_snap[m++] = g_snap[i];
  }
  LOGI("ledger", "== %s: dropped adds %u", label, (unsigned)g_dropped);
  for (uint8_t p = 0; p < g_nphase; p++) LOGI("ledger", "phase %-10s live %5u blocks, %7u bytes", g_names[p], (unsigned)cnt[p], (unsigned)byt[p]);
  if (!m) return;
  qsort(g_snap, m, sizeof(Entry), by_key);
  // Fold runs of the same key into groups, in place at the front of a second array carved from the unused tail of the snapshot.
  Group* g = (Group*)(g_snap + m);
  const uint32_t room = (kSlots - m) * sizeof(Entry) / sizeof(Group);
  uint32_t ng = 0;
  for (uint32_t i = 0; i < m && ng < room; i++) {
    if (ng && !by_key(&g[ng - 1].first, &g_snap[i])) {
      g[ng - 1].n++; g[ng - 1].bytes += g_snap[i].size;
      if (g_snap[i].size > g[ng - 1].max) g[ng - 1].max = g_snap[i].size;
    } else {
      g[ng].first = g_snap[i]; g[ng].n = 1; g[ng].bytes = g_snap[i].size; g[ng].max = g_snap[i].size; ng++;
    }
  }
  qsort(g, ng, sizeof(Group), by_bytes);
  for (uint32_t i = 0; i < ng && (int)i < top; i++)
    LOGI("ledger", "G %-10s n=%-4u bytes=%-6u max=%-5u pc=%08x %08x %08x", g_names[g[i].first.phase], (unsigned)g[i].n, (unsigned)g[i].bytes,
         (unsigned)g[i].max, (unsigned)g[i].first.pc[0], (unsigned)g[i].first.pc[1], (unsigned)g[i].first.pc[2]);
}
#endif  // HEAP_LEDGER
