// Tab5 asset gallery: renders every generated font, glyph, icon and animation, runs automated asset
// checks, and logs per-scene frame timing over USB serial. See docs/design/04-fonts.md.
#include <Arduino.h>
#include <M5Unified.h>
#include <esp_heap_caps.h>

#include "lv_port.h"
#include "scenes.h"
#include "sheets.h"
#include "applog.h"

static int g_scene = -1;
static uint32_t g_scene_start = 0;
static uint32_t g_cycle = 0;
static uint32_t g_max_gap = 0;  // longest time between two loop() entries in the scene
static lv_obj_t* g_root = nullptr;
static lv_obj_t* g_hud = nullptr;


// One-off flush benchmark: what limits full-screen updates? Pushes 10 x (1280x72) = a full frame.
static void flush_bench() {
  const size_t n = 1280 * 72;
  auto* buf = (uint16_t*)heap_caps_aligned_alloc(64, n * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (!buf) return;
  for (size_t i = 0; i < n; i++) buf[i] = (uint16_t)(i * 31);
  auto& d = M5.Display;
  auto run = [&](const char* label, int rot, int w, int h, int reps, bool dma) {
    d.setRotation(rot);
    d.startWrite();
    uint32_t t0 = micros();
    for (int r = 0; r < reps; r++) {
      if (dma) d.pushImageDMA(0, (r * h) % 720, w, h, (const lgfx::rgb565_t*)buf);
      else d.pushImage(0, (r * h) % 720, w, h, (const lgfx::rgb565_t*)buf);
    }
    d.waitDMA();
    uint32_t dt = micros() - t0;
    d.endWrite();
    const float px = (float)w * h * reps;
    LOGI("bench", "%-34s %6.1f ms/frame-equivalent  %5.1f MB/s", label, dt / 1000.0f * (921600.0f / px), px * 2 / dt);
  };
  run("rot1 (landscape) pushImage 1280x72", 1, 1280, 72, 10, false);
  run("rot1 (landscape) pushImageDMA 1280x72", 1, 1280, 72, 10, true);
  run("rot0 (native) pushImage 720x128", 0, 720, 128, 10, false);
  run("rot0 (native) pushImageDMA 720x128", 0, 720, 128, 10, true);
  run("rot1 pushImage 1280x8 (thin strip)", 1, 1280, 8, 90, false);
  void* ps = heap_caps_malloc(n * 2, MALLOC_CAP_SPIRAM);
  if (ps) {
    uint32_t t0 = micros();
    for (int i = 0; i < 10; i++) memcpy(ps, buf, n * 2);
    uint32_t dt = micros() - t0;
    LOGI("bench", "%-34s %6.1f ms/frame-equivalent  %5.1f MB/s", "memcpy internal -> PSRAM (no sync)", dt / 1000.0f, n * 2 * 10.0f / dt);
    heap_caps_free(ps);
  }
  free(buf);
  d.setRotation(1);
}

static void heap_report(const char* tag) {
  LOGI("heap", "%s internal free=%u KB (largest %u KB), psram free=%u KB", tag,
       (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
       (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
       (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
}

static void end_scene() {
  if (g_scene < 0) return;
  FrameStats& s = lv_port_stats();
  const uint32_t ms = millis() - g_scene_start;
  const float fps = ms ? s.frames * 1000.0f / ms : 0;
  const float avg_ref = s.frames ? s.refresh_us / 1000.0f / s.frames : 0;
  const float avg_fl = s.frames ? s.flush_us / 1000.0f / s.frames : 0;
  const uint32_t avg_px = s.frames ? (uint32_t)(s.pixels / s.frames) : 0;
  LOGI("scene", "%-15s %5u ms  frames=%4u  fps=%5.1f  refresh avg=%6.2f ms max=%6.2f ms  flush avg=%6.2f ms  area avg=%7u px (%2u%%)  touches=%u  max_loop_gap=%u ms",
       kScenes[g_scene].name, (unsigned)ms, (unsigned)s.frames, fps, avg_ref, s.max_refresh_us / 1000.0f, avg_fl,
       (unsigned)avg_px, (unsigned)(avg_px * 100ULL / (1280 * 720)), (unsigned)s.touches, (unsigned)g_max_gap);
  g_max_gap = 0;
}

static void start_scene(int i) {
  end_scene();
  if (g_root) { lv_anim_delete_all(); lv_obj_delete(g_root); }
  scenes_cleanup();
  g_root = lv_obj_create(lv_screen_active());
  lv_obj_remove_style_all(g_root);
  lv_obj_set_size(g_root, 1280, 720);
  lv_obj_set_style_bg_color(g_root, lv_color_hex(0x0D1017), 0);
  lv_obj_set_style_bg_opa(g_root, LV_OPA_COVER, 0);
  lv_obj_remove_flag(g_root, LV_OBJ_FLAG_SCROLLABLE);
  g_scene = i;
  kScenes[i].build(g_root);
  lv_obj_t* tag = lv_label_create(g_root);
  lv_label_set_text_fmt(tag, "%d/%d  %s", i + 1, kSceneCount, kScenes[i].name);
  lv_obj_set_style_text_font(tag, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(tag, lv_color_hex(0xFFB02E), 0);
  lv_obj_align(tag, LV_ALIGN_TOP_RIGHT, -12, 6);
  lv_obj_move_foreground(g_hud);
  lv_port_stats_reset();
  g_scene_start = millis();
  LOGI("scene", "start %d/%d %s", i + 1, kSceneCount, kScenes[i].name);
}

void setup() {
  applog::begin();  // never blocks the UI thread when no host is reading the port
  uint32_t t0 = millis();
  while (!Serial && millis() - t0 < 4000) delay(10);
  delay(300);
  LOGI("gallery", "boot");

  auto cfg = M5.config();
  M5.begin(cfg);
  M5.Display.setRotation(1);
  M5.Display.setBrightness(180);
  LOGI("gallery", "display %d x %d, board=%d", (int)M5.Display.width(), (int)M5.Display.height(), (int)M5.getBoard());
  heap_report("boot");

  flush_bench();
  lv_port_init();
  heap_report("after lvgl init");

  const int fails = run_asset_checks();
  LOGI("check", "SUMMARY %s (%d failing)", fails ? "FAIL" : "PASS", fails);
#ifdef THERMO_SHOTS
  thermo_live_shots();
#endif
#ifdef THERMO_SELFTEST
  {
    const int tf = thermo_live_selftest();
    LOGI("check", "THERMO SELFTEST %s (%d failing)", tf ? "FAIL" : "PASS", tf);
  }
#endif

  lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x0D1017), 0);
  g_hud = lv_obj_create(lv_layer_top());  // empty anchor so the perf monitor stays on top
  lv_obj_remove_style_all(g_hud);
  lv_obj_set_size(g_hud, 1, 1);
  lv_sysmon_show_performance(nullptr);
  heap_report("before scenes");
  start_scene(0);
}

void loop() {
  static uint32_t last_loop = 0;
  { const uint32_t n = millis(); if (last_loop && n - last_loop > g_max_gap) g_max_gap = n - last_loop; last_loop = n; }
  M5.update();
  lv_timer_handler();
  static uint32_t last_hb = 0;
  const uint32_t now = millis();
  if (now - last_hb > 2000) {
    last_hb = now;
    LOGI("hb", "t=%lus scene=%s", (unsigned long)(now / 1000), g_scene >= 0 ? kScenes[g_scene].name : "-");
  }
  if (g_scene >= 0 && now - g_scene_start >= kScenes[g_scene].duration_ms) {
    const int next = g_scene + 1;
    if (next >= kSceneCount) {
      end_scene();
      heap_report("cycle end");
      ++g_cycle;
      LOGI("gallery", "CYCLE %u DONE", (unsigned)g_cycle);
      g_scene = -1;
      start_scene(0);
    } else {
      start_scene(next);
    }
  }
  delay(1);
}
