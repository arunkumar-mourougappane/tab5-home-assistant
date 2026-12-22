// LVGL's allocator on the Tab5's PSRAM, built only with -DLVGL_PSRAM (see include/lv_conf.h). ESP-IDF's own malloc sends
// anything of 4 KB or less to internal RAM, which is where every LVGL object (about 350 B) would otherwise go. Falls back to
// internal RAM when PSRAM is full.
#ifdef LVGL_PSRAM
#include <esp_heap_caps.h>
#include <lvgl.h>
#include <stdlib.h>

static constexpr uint32_t kCaps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;

extern "C" {
void lv_mem_init(void) {}
void lv_mem_deinit(void) {}
lv_mem_pool_t lv_mem_add_pool(void*, size_t) { return nullptr; }
void lv_mem_remove_pool(lv_mem_pool_t) {}
void* lv_malloc_core(size_t size) {
  void* p = heap_caps_malloc(size, kCaps);
  return p ? p : malloc(size);
}
void* lv_realloc_core(void* p, size_t size) {
  void* q = heap_caps_realloc(p, size, kCaps);
  return q ? q : realloc(p, size);
}
void lv_free_core(void* p) { heap_caps_free(p); }
void lv_mem_monitor_core(lv_mem_monitor_t*) {}
lv_result_t lv_mem_test_core(void) { return LV_RESULT_OK; }
}
#endif
