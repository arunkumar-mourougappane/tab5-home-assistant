#include "lv_port.h"

#include "fast_flush.h"

#include <M5Unified.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <cstring>

#include "applog.h"

static constexpr int W = 1280, H = 720;
// Rows per draw-buffer strip. Two strips are allocated. Override with -DSTRIP_ROWS=n.
#ifndef STRIP_ROWS
#define STRIP_ROWS 72
#endif

static FrameStats g_stats;
static uint32_t g_refr_start;

FrameStats& lv_port_stats() { return g_stats; }
void lv_port_stats_reset() {
  g_stats = FrameStats();
#ifdef FAST_FLUSH
  g_ff_copy_us = g_ff_sync_us = 0;
#endif
}

#ifdef FAST_FLUSH
static bool g_ff_ok = false;
#endif
static void push(const lv_area_t* a, uint8_t* px, bool last) {
  const uint32_t t0 = micros();
  const int w = a->x2 - a->x1 + 1, h = a->y2 - a->y1 + 1;
#ifdef FAST_FLUSH
  if (g_ff_ok) {
    ff_blit(a, reinterpret_cast<const uint16_t*>(px));
    if (last) ff_sync();
  } else
#endif
  {
    M5.Display.startWrite();
    M5.Display.pushImage(a->x1, a->y1, w, h, reinterpret_cast<const lgfx::rgb565_t*>(px));
    M5.Display.endWrite();
  }
  g_stats.flush_us += micros() - t0;
  g_stats.pixels += (uint32_t)w * h;
}

#ifdef FLUSH_TASK
// The strip is pushed to the panel by a task on the other core, so LVGL renders the next strip meanwhile. Only this task
// touches the display's pixels after lv_port_init (LVGL is the only thing that draws).
struct FlushJob { lv_display_t* disp; lv_area_t area; uint8_t* px; bool last; };
static QueueHandle_t g_flush_q;
#ifdef FLUSH_WATCH   // debug build only: say which strip the flush task is stuck on
static volatile uint32_t g_w_start = 0, g_w_count = 0;
static volatile int g_w_x1, g_w_y1, g_w_x2, g_w_y2;
static TaskHandle_t g_flush_h;

static void watch_task(void*) {
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(500));
    const uint32_t st = g_w_start;
    if (st && (int32_t)(millis() - st) > 1500)
      LOGI("watch", "flush stuck %u ms on strip #%u x %d..%d y %d..%d (task state %d, %u queued)", (unsigned)(millis() - st),
           (unsigned)g_w_count, g_w_x1, g_w_x2, g_w_y1, g_w_y2, (int)eTaskGetState(g_flush_h), (unsigned)uxQueueMessagesWaiting(g_flush_q));
  }
}
#endif
static void flush_task(void*) {
  FlushJob j;
  for (;;) {
    if (xQueueReceive(g_flush_q, &j, portMAX_DELAY) != pdTRUE) continue;
#ifdef FLUSH_WATCH
    g_w_x1 = j.area.x1; g_w_y1 = j.area.y1; g_w_x2 = j.area.x2; g_w_y2 = j.area.y2; g_w_count = g_w_count + 1; g_w_start = millis() | 1;
#endif
    push(&j.area, j.px, j.last);
#ifdef FLUSH_WATCH
    g_w_start = 0;
#endif
    lv_display_flush_ready(j.disp);
  }
}
static void flush_cb(lv_display_t* disp, const lv_area_t* a, uint8_t* px) {
  FlushJob j{disp, *a, px, lv_display_flush_is_last(disp)};
  xQueueSend(g_flush_q, &j, portMAX_DELAY);
}
#else
static void flush_cb(lv_display_t* disp, const lv_area_t* a, uint8_t* px) {
  push(a, px, lv_display_flush_is_last(disp));
  lv_display_flush_ready(disp);
}
#endif

static void refr_start_cb(lv_event_t*) { g_refr_start = micros(); }
static void refr_ready_cb(lv_event_t*) {
  const uint32_t dt = micros() - g_refr_start;
#ifdef SLOW_LOG   // debug build only: every refresh over 40 ms, with the time it ended
  if (dt > 40000) LOGI("slow", "refresh %u ms, touch %d at %u", (unsigned)(dt / 1000), (int)M5.Touch.getCount(), (unsigned)millis());
#endif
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

// LVGL's lines arrive finished: "[Warn]<TAB>(11.876, +11876)<TAB> func: text file.c:447\n". Re-emitted through LOGx so they carry the same
// uptime and level as everything else, without LVGL's own clock. LVGL 9.6 warns once per deprecated call we still make
// (lv_obj_add_flag and friends); those are hidden unless built with -DLVGL_SHOW_DEPRECATED. They will have to be renamed before LVGL 10.
static void lvgl_log_cb(lv_log_level_t level, const char* msg) {
#ifndef LVGL_SHOW_DEPRECATED
  if (strstr(msg, "Deprecated:")) {
    static bool said = false;
    if (!said) { said = true; LOGI("lvgl", "deprecated-API notices are hidden (build with -DLVGL_SHOW_DEPRECATED to see them)"); }
    return;
  }
#endif
  const char* body = msg;
  if (const char* t1 = strchr(msg, '\t')) if (const char* t2 = strchr(t1 + 1, '\t')) body = t2 + 1;  // skip "[Level]<TAB>(time)<TAB>"
  while (*body == ' ') ++body;
  int n = (int)strlen(body);
  while (n > 0 && (body[n - 1] == '\n' || body[n - 1] == '\r')) --n;
  if (level >= LV_LOG_LEVEL_ERROR && level != LV_LOG_LEVEL_USER) LOGE("lvgl", "%.*s", n, body);
  else if (level == LV_LOG_LEVEL_WARN) LOGW("lvgl", "%.*s", n, body);
  else LOGI("lvgl", "%.*s", n, body);
}

void lv_port_init() {
#ifdef FAST_FLUSH
  g_ff_ok = ff_init();
  LOGI("port", "flush: %s", g_ff_ok ? "direct into the frame buffer" : "M5GFX pushImage");
#endif
  lv_init();
  lv_tick_set_cb([]() -> uint32_t { return millis(); });
  lv_log_register_print_cb(lvgl_log_cb);

  const size_t bytes = (size_t)W * STRIP_ROWS * 2;
#ifdef DRAW_BUF_PSRAM
  const uint32_t caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
#else
  const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
#endif
  void* b1 = heap_caps_aligned_alloc(64, bytes, caps);
  void* b2 = heap_caps_aligned_alloc(64, bytes, caps);
  LOGI("port", "draw buffers: 2 x %u KB, %s, ptrs %p %p", (unsigned)(bytes / 1024),
#ifdef DRAW_BUF_PSRAM
       "PSRAM",
#else
       "internal RAM",
#endif
       b1, b2);
  if (!b1 || !b2) {
    LOGE("port", "FATAL: draw buffer allocation failed");
    while (true) delay(1000);
  }

  lv_display_t* disp = lv_display_create(W, H);
  lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(disp, b1, b2, bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
#ifdef FLUSH_TASK
  g_flush_q = xQueueCreate(2, sizeof(FlushJob));
#ifdef FLUSH_WATCH
  xTaskCreatePinnedToCore(flush_task, "lv_flush", 4096, nullptr, 5, &g_flush_h, 0);
  xTaskCreatePinnedToCore(watch_task, "lv_watch", 3072, nullptr, 6, nullptr, 0);
#else
  xTaskCreatePinnedToCore(flush_task, "lv_flush", 4096, nullptr, 5, nullptr, 0);   // the Arduino loop runs on core 1
#endif
#endif
  lv_display_set_flush_cb(disp, flush_cb);
#ifdef FAST_PPA
  // Every redrawn area starts and ends on a multiple of 8 rows. The strip's rows become the frame buffer's columns, so a thin odd strip
  // at the bottom edge (1280 x 5 and 1280 x 7 at y 713 to 719) is a 10 or 14 byte wide block at the left edge, and those were the strips the
  // PPA never finished (three stalls, every one of them). A whole 8 rows is a 16 byte block on a 16 byte boundary. The screen is 720 rows, so
  // the last band ends on row 719 and nothing is clipped.
  lv_display_add_event_cb(disp, [](lv_event_t* e) {
    lv_area_t* a = static_cast<lv_area_t*>(lv_event_get_param(e));
    a->y1 &= ~7;
    a->y2 |= 7;
    if (a->y2 > H - 1) a->y2 = H - 1;
  }, LV_EVENT_INVALIDATE_AREA, nullptr);
#endif
  lv_display_add_event_cb(disp, refr_start_cb, LV_EVENT_REFR_START, nullptr);
  lv_display_add_event_cb(disp, refr_ready_cb, LV_EVENT_REFR_READY, nullptr);

  lv_indev_t* indev = lv_indev_create();
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, touch_cb);
}
