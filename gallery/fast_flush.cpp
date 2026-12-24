#include "fast_flush.h"

#ifdef FAST_FLUSH
#include <M5Unified.h>
#include <esp_cache.h>
#include <esp_heap_caps.h>
#include <lgfx/v1/platforms/esp32p4/Panel_DSI.hpp>
#ifdef FAST_PPA
#include <driver/ppa.h>
#include <esp_attr.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#endif

static constexpr int PW = 720, PH = 1280, STRIDE = PW * 2, LINE = 128;   // the cache line of the PSRAM cache
static uint8_t* g_fb = nullptr;
uint32_t g_ff_copy_us = 0, g_ff_sync_us = 0;

static int g_dmin = 0x7fffffff, g_dmax = -1;   // frame buffer rows written since the last write-back

#ifdef FAST_PPA
// The PPA's scale-rotate-mirror engine does the rotation by DMA, so the CPU is idle while a strip goes in. The strip is the
// input picture; the output block is a window of the whole frame buffer (a strip of w x h landscape pixels becomes h columns
// and w rows). Landscape to the panel's portrait is a clockwise quarter turn, which the driver spells as 270 degrees
// counter-clockwise.
static ppa_client_handle_t g_ppa = nullptr;
static bool g_use_ppa = false;
static bool g_ppa_timed_out = false;
static SemaphoreHandle_t g_ppa_sem = nullptr;
// How long a strip may take before the engine is given up on. A strip takes a few milliseconds; the driver's own blocking mode
// waits for ever, and on the panel it was seen to never return (the display froze, see 05-implementation-map.md).
static constexpr uint32_t kPpaTimeoutMs = 200;
static bool IRAM_ATTR ppa_done(ppa_client_handle_t, ppa_event_data_t*, void*) {
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(g_ppa_sem, &woken);
  return woken == pdTRUE;
}
static bool ppa_blit(const lv_area_t* a, const uint16_t* src) {
  const int w = a->x2 - a->x1 + 1, h = a->y2 - a->y1 + 1;
  ppa_srm_oper_config_t c = {};
  c.in.buffer = src;
  c.in.pic_w = c.in.block_w = w;
  c.in.pic_h = c.in.block_h = h;
  c.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
  c.out.buffer = g_fb;
  c.out.buffer_size = PW * PH * 2;
  c.out.pic_w = PW;
  c.out.pic_h = PH;
  c.out.block_offset_x = PW - 1 - a->y2;
  c.out.block_offset_y = a->x1;
  c.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
  c.rotation_angle = PPA_SRM_ROTATION_ANGLE_270;
  c.scale_x = c.scale_y = 1.0f;
  c.mode = PPA_TRANS_MODE_NON_BLOCKING;
  xSemaphoreTake(g_ppa_sem, 0);   // forget a completion that came after an earlier wait was given up
#ifdef PPA_FAULT   // debug build only: strip 500 is never handed to the engine, as if it had never answered
  static int n = 0;
  if (++n != 500)
#endif
  if (ppa_do_scale_rotate_mirror(g_ppa, &c) != ESP_OK) return false;
  if (xSemaphoreTake(g_ppa_sem, pdMS_TO_TICKS(kPpaTimeoutMs)) == pdTRUE) return true;
  g_ppa_timed_out = true;
  // Say whether the engine was only late (an interrupt that came after the wait) or never finished. Also keeps the strip's source
  // untouched until the hardware is done with it, which the CPU copy that follows needs.
  const uint32_t t0 = millis();
  const bool late = xSemaphoreTake(g_ppa_sem, pdMS_TO_TICKS(2000)) == pdTRUE;
  if (late) Serial.printf("[port] PPA strip %d x %d finished %u ms after the %u ms limit\n", w, h, (unsigned)(millis() - t0), (unsigned)kPpaTimeoutMs);
  else Serial.printf("[port] PPA strip %d x %d did not finish in %u ms more: the engine is stuck\n", w, h, (unsigned)(millis() - t0));
  return false;
}
#endif

bool ff_ppa_active() {
#ifdef FAST_PPA
  return g_use_ppa;
#else
  return false;
#endif
}

void ff_blit(const lv_area_t* a, const uint16_t* src) {
  const uint32_t t0 = micros();
#ifdef FAST_PPA
  if (g_use_ppa) {
    if (ppa_blit(a, src)) { g_ff_copy_us += micros() - t0; return; }
    g_use_ppa = false;   // the engine refused or did not answer: copy by CPU from now on (this strip too)
    Serial.println(g_ppa_timed_out ? "[port] PPA did not finish a strip in time; copying by CPU from now on"
                                   : "[port] PPA refused a strip; copying by CPU from now on");
  }
#endif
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
#ifdef DRAW_BUF_PSRAM
  const uint32_t pat_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;   // like the strips, so the check covers the PPA reading PSRAM
#else
  const uint32_t pat_caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
#endif
  uint16_t* pat = (uint16_t*)heap_caps_aligned_alloc(64, (size_t)W * H * 2, pat_caps);   // like the strips
  uint8_t* snap = (uint8_t*)heap_caps_malloc((size_t)PH * H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!pat || !snap) { Serial.println("[port] fast flush: no memory for the check"); heap_caps_free(pat); heap_caps_free(snap); g_fb = nullptr; return false; }
  uint32_t seed = 12345;
  for (int i = 0; i < W * H; i++) { seed = seed * 1664525u + 1013904223u; pat[i] = (uint16_t)(seed >> 16); }
  const int ys[3] = {0, 200, 720 - H};
  auto check = [&](const char* what) {
    size_t bad = 0;
    for (int y1 : ys) {
      lv_area_t a{0, y1, W - 1, y1 + H - 1};
      M5.Display.startWrite();
      M5.Display.pushImage(0, y1, W, H, reinterpret_cast<const lgfx::rgb565_t*>(pat));
      M5.Display.endWrite();
      const int col_lo = PW - 1 - a.y2;
      for (int r = 0; r < PH; r++) memcpy(snap + (size_t)r * H * 2, g_fb + (size_t)r * STRIDE + col_lo * 2, H * 2);
      for (int r = 0; r < PH; r++) memset(g_fb + (size_t)r * STRIDE + col_lo * 2, 0, H * 2);
      esp_cache_msync(g_fb, PW * PH * 2, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
      ff_blit(&a, pat);
      ff_sync();
      esp_cache_msync(g_fb, PW * PH * 2, ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_TYPE_DATA);   // read what is in memory
      for (int r = 0; r < PH; r++) if (memcmp(snap + (size_t)r * H * 2, g_fb + (size_t)r * STRIDE + col_lo * 2, H * 2)) bad++;
    }
    Serial.printf("[port] fast flush check (%s): %u of %u framebuffer rows differ from M5GFX's\n", what, (unsigned)bad, (unsigned)(PH * 3));
    return bad;
  };
  size_t bad = 0;
#ifdef FAST_PPA
  {
    ppa_client_config_t cc = {};
    cc.oper_type = PPA_OPERATION_SRM;
    cc.max_pending_trans_num = 1;
    g_ppa_sem = xSemaphoreCreateBinary();
    ppa_event_callbacks_t cbs = {};
    cbs.on_trans_done = ppa_done;
    if (g_ppa_sem && ppa_register_client(&cc, &g_ppa) == ESP_OK && ppa_client_register_event_callbacks(g_ppa, &cbs) == ESP_OK) {
      g_use_ppa = true;
      if (check("PPA") != 0) { g_use_ppa = false; ppa_unregister_client(g_ppa); g_ppa = nullptr; }
    } else {
      Serial.println("[port] PPA client not available");
    }
  }
  Serial.printf("[port] PPA: %s\n", g_use_ppa ? "used" : "not used");
#endif
  if (!g_use_ppa) bad = check("CPU copy");
  heap_caps_free(pat);
  heap_caps_free(snap);
  g_ff_copy_us = g_ff_sync_us = 0;
  if (bad) g_fb = nullptr;
  return bad == 0;
}
#endif
