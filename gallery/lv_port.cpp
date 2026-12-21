#include "lv_port.h"

#include <M5Unified.h>
#include <esp_heap_caps.h>

static constexpr int W = 1280, H = 720;
// Rows per draw-buffer strip. Two strips are allocated. Override with -DSTRIP_ROWS=n.
#ifndef STRIP_ROWS
#define STRIP_ROWS 72
#endif

static FrameStats g_stats;
static uint32_t g_refr_start;

FrameStats& lv_port_stats() { return g_stats; }
void lv_port_stats_reset() { g_stats = FrameStats(); }

static void flush_cb(lv_display_t* disp, const lv_area_t* a, uint8_t* px) {
  const uint32_t t0 = micros();
  const int w = a->x2 - a->x1 + 1, h = a->y2 - a->y1 + 1;
  M5.Display.startWrite();
  M5.Display.pushImage(a->x1, a->y1, w, h, reinterpret_cast<const lgfx::rgb565_t*>(px));
  M5.Display.endWrite();
  g_stats.flush_us += micros() - t0;
  g_stats.pixels += (uint32_t)w * h;
  lv_display_flush_ready(disp);
}

static void refr_start_cb(lv_event_t*) { g_refr_start = micros(); }
static void refr_ready_cb(lv_event_t*) {
  const uint32_t dt = micros() - g_refr_start;
  g_stats.frames++;
  g_stats.refresh_us += dt;
  if (dt > g_stats.max_refresh_us) g_stats.max_refresh_us = dt;
}

static void touch_cb(lv_indev_t*, lv_indev_data_t* data) {
  static bool was = false;
  if (M5.Touch.getCount() > 0) {
    const auto t = M5.Touch.getDetail(0);
    data->point.x = t.x;
    data->point.y = t.y;
    data->state = LV_INDEV_STATE_PRESSED;
    if (!was) g_stats.touches++;
    was = true;
  } else {
    data->state = LV_INDEV_STATE_RELEASED;
    was = false;
  }
}

void lv_port_init() {
  lv_init();
  lv_tick_set_cb([]() -> uint32_t { return millis(); });
  lv_log_register_print_cb([](lv_log_level_t, const char* msg) { Serial.print(msg); });

  const size_t bytes = (size_t)W * STRIP_ROWS * 2;
#ifdef DRAW_BUF_PSRAM
  const uint32_t caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
#else
  const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
#endif
  void* b1 = heap_caps_aligned_alloc(64, bytes, caps);
  void* b2 = heap_caps_aligned_alloc(64, bytes, caps);
  Serial.printf("[port] draw buffers: 2 x %u KB, %s, ptrs %p %p\n", (unsigned)(bytes / 1024),
#ifdef DRAW_BUF_PSRAM
                "PSRAM",
#else
                "internal RAM",
#endif
                b1, b2);
  if (!b1 || !b2) {
    Serial.println("[port] FATAL: draw buffer allocation failed");
    while (true) delay(1000);
  }

  lv_display_t* disp = lv_display_create(W, H);
  lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(disp, b1, b2, bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(disp, flush_cb);
  lv_display_add_event_cb(disp, refr_start_cb, LV_EVENT_REFR_START, nullptr);
  lv_display_add_event_cb(disp, refr_ready_cb, LV_EVENT_REFR_READY, nullptr);

  lv_indev_t* indev = lv_indev_create();
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, touch_cb);
}
