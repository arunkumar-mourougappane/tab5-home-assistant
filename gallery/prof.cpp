// Per-function time for the LVGL functions that carry profiler macros. One thread only (the one that renders). Built only with
// -DLVGL_PROFILE.
#ifdef LVGL_PROFILE
#include <Arduino.h>

#include <string.h>

#include "lv_prof.h"

namespace {
struct Entry { const char* tag; uint32_t count; uint64_t self_us, incl_us; };
struct Frame { int idx; uint32_t start; uint64_t child; };
Entry g_e[160];
int g_n = 0;
Frame g_stack[40];
int g_depth = 0;

int find(const char* tag) {
  for (int i = 0; i < g_n; i++) if (g_e[i].tag == tag) return i;
  if (g_n >= (int)(sizeof g_e / sizeof g_e[0])) return -1;
  g_e[g_n] = Entry{tag, 0, 0, 0};
  return g_n++;
}
}  // namespace

extern "C" void prof_begin(const char* tag) {
  if (g_depth >= (int)(sizeof g_stack / sizeof g_stack[0])) { g_depth++; return; }
  g_stack[g_depth++] = Frame{find(tag), (uint32_t)micros(), 0};
}
extern "C" void prof_end(const char*) {
  if (g_depth > (int)(sizeof g_stack / sizeof g_stack[0])) { g_depth--; return; }
  if (g_depth <= 0) return;
  const Frame f = g_stack[--g_depth];
  const uint64_t dur = (uint32_t)micros() - f.start;
  if (f.idx >= 0) {
    Entry& e = g_e[f.idx];
    e.count++;
    e.incl_us += dur;
    e.self_us += dur > f.child ? dur - f.child : 0;
  }
  if (g_depth > 0) g_stack[g_depth - 1].child += dur;
}
extern "C" void prof_reset(void) {
  for (int i = 0; i < g_n; i++) g_e[i].count = 0, g_e[i].self_us = g_e[i].incl_us = 0;
  g_depth = 0;
}
extern "C" void prof_dump(const char* title, int frames) {
  // Names can be the same function from two places; add them up by name.
  static Entry m[160];
  int n = 0;
  for (int i = 0; i < g_n; i++) {
    if (!g_e[i].count) continue;
    int k = 0;
    while (k < n && strcmp(m[k].tag, g_e[i].tag)) k++;
    if (k == n) m[n++] = Entry{g_e[i].tag, 0, 0, 0};
    m[k].count += g_e[i].count; m[k].self_us += g_e[i].self_us; m[k].incl_us += g_e[i].incl_us;
  }
  uint64_t total = 0;
  for (int i = 0; i < n; i++) total += m[i].self_us;
  Serial.printf("[prof] %s: %.1f ms per frame in instrumented functions (%d frames)\n", title, total / 1000.0 / frames, frames);
  for (int shown = 0; shown < 14; shown++) {
    int best = -1;
    for (int i = 0; i < n; i++) if (m[i].count && (best < 0 || m[i].self_us > m[best].self_us)) best = i;
    if (best < 0 || m[best].self_us < 300) break;
    Serial.printf("[prof]   %-34s self %6.2f ms  incl %6.2f ms  calls %5.0f\n", m[best].tag, m[best].self_us / 1000.0 / frames, m[best].incl_us / 1000.0 / frames, (double)m[best].count / frames);
    m[best].count = 0;
  }
}
#endif
