#include "fast_flush.h"

#ifdef FAST_FLUSH
#include <M5Unified.h>
#include <esp_cache.h>
#include <esp_heap_caps.h>
#include <lgfx/v1/platforms/esp32p4/Panel_DSI.hpp>

static constexpr int PW = 720, PH = 1280, STRIDE = PW * 2, LINE = 128;   // the cache line of the PSRAM cache
static uint8_t* g_fb = nullptr;
uint32_t g_ff_copy_us = 0, g_ff_sync_us = 0;

static int g_dmin = 0x7fffffff, g_dmax = -1;   // frame buffer rows written since the last write-back

void ff_blit(const lv_area_t* a, const uint16_t* src) {
  const uint32_t t0 = micros();
  const int w = a->x2 - a->x1 + 1, h = a->y2 - a->y1 + 1;
  const int col_lo = PW - 1 - a->y2;   // the strip's last source row is the lowest column
  const bool pairs = (col_lo & 1) == 0 && (h & 1) == 0;   // 32-bit stores: two source rows per store
  for (int sx = 0; sx < w; sx++) {
    uint16_t* d = (uint16_t*)(g_fb + (size_t)(a->x1 + sx) * STRIDE) + col_lo;
    const uint16_t* s = src + (size_t)(h - 1) * w + sx;
    if (pairs) {
      uint32_t* d32 = (uint32_t*)d;
      for (int k = 0; k < h; k += 2, s -= 2 * w) d32[k >> 1] = (uint32_t)s[0] | ((uint32_t)s[-w] << 16);
    } else {
      for (int k = 0; k < h; k++, s -= w) d[k] = *s;
    }
  }
  if (a->x1 < g_dmin) g_dmin = a->x1;
  if (a->x2 > g_dmax) g_dmax = a->x2;
  g_ff_copy_us += micros() - t0;
}

// Once per refresh, after the last strip: the DPI scan-out reads PSRAM, so the cache has to be written back. The rows are
// written back as one range (the lines of the untouched columns in between are clean).
void ff_sync() {
  if (g_dmax < 0) return;
  const uint32_t t0 = micros();
  const uintptr_t lo = (uintptr_t)(g_fb + (size_t)g_dmin * STRIDE) & ~(uintptr_t)(LINE - 1);
  const uintptr_t hi = ((uintptr_t)(g_fb + (size_t)(g_dmax + 1) * STRIDE) + LINE - 1) & ~(uintptr_t)(LINE - 1);
  esp_cache_msync((void*)lo, hi - lo, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
  g_dmin = 0x7fffffff;
  g_dmax = -1;
  g_ff_sync_us += micros() - t0;
}

// Draw a pattern with M5GFX, snapshot the frame buffer, draw it again with ff_blit, compare.
bool ff_init() {
  auto* panel = static_cast<lgfx::Panel_DSI*>(M5.Display.getPanel());
  g_fb = panel ? (uint8_t*)panel->config_detail().buffer : nullptr;
  if (!g_fb || M5.Display.width() != PH || M5.Display.height() != PW) {
    Serial.printf("[port] fast flush: not used (fb %p, display %d x %d)\n", g_fb, (int)M5.Display.width(), (int)M5.Display.height());
    g_fb = nullptr;
    return false;
  }
  const int W = 1280, H = 36;
  uint16_t* pat = (uint16_t*)heap_caps_malloc((size_t)W * H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  uint8_t* snap = (uint8_t*)heap_caps_malloc((size_t)PH * H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!pat || !snap) { Serial.println("[port] fast flush: no memory for the check"); heap_caps_free(pat); heap_caps_free(snap); g_fb = nullptr; return false; }
  uint32_t seed = 12345;
  for (int i = 0; i < W * H; i++) { seed = seed * 1664525u + 1013904223u; pat[i] = (uint16_t)(seed >> 16); }
  size_t bad = 0, total = 0;
  const int ys[3] = {0, 200, 720 - H};
  for (int y1 : ys) {
    lv_area_t a{0, y1, W - 1, y1 + H - 1};
    M5.Display.startWrite();
    M5.Display.pushImage(0, y1, W, H, reinterpret_cast<const lgfx::rgb565_t*>(pat));
    M5.Display.endWrite();
    const int col_lo = PW - 1 - a.y2;
    for (int r = 0; r < PH; r++) memcpy(snap + (size_t)r * H * 2, g_fb + (size_t)r * STRIDE + col_lo * 2, H * 2);
    for (int r = 0; r < PH; r++) memset(g_fb + (size_t)r * STRIDE + col_lo * 2, 0, H * 2);
    ff_blit(&a, pat);
    ff_sync();
    for (int r = 0; r < PH; r++) { total += H * 2; if (memcmp(snap + (size_t)r * H * 2, g_fb + (size_t)r * STRIDE + col_lo * 2, H * 2)) bad++; }
  }
  heap_caps_free(pat);
  heap_caps_free(snap);
  g_ff_copy_us = g_ff_sync_us = 0;
  Serial.printf("[port] fast flush check: %u of %u framebuffer rows differ from M5GFX's\n", (unsigned)bad, (unsigned)(PH * 3));
  if (bad) g_fb = nullptr;
  return bad == 0;
}
#endif
