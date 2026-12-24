/* LVGL 9.6 configuration for the Tab5 UI. Only options that differ from the defaults are listed;
 * lv_conf_internal.h fills in the rest. */
#if 1 /* enable */

#define LV_COLOR_DEPTH 16

/* Memory: LVGL allocations go through malloc(), which uses PSRAM only for blocks over 4 KB on the Tab5. With -DLVGL_PSRAM
 * gallery/lv_alloc.cpp puts all of them in PSRAM. */
#ifdef LVGL_PSRAM
#define LV_USE_STDLIB_MALLOC  LV_STDLIB_CUSTOM
#else
#define LV_USE_STDLIB_MALLOC  LV_STDLIB_CLIB
#endif
#define LV_USE_STDLIB_STRING  LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB

/* -DLVGL_PROFILE: time every LVGL function that has profiler macros (gallery/prof.cpp, prof_dump in the perf run). */
#ifdef LVGL_PROFILE
#define LV_USE_PROFILER 1
#define LV_PROFILER_INCLUDE "lv_prof.h"
#define LV_PROFILER_DRAW 1
#define LV_PROFILER_REFR 1
#define LV_PROFILER_STYLE 1
#define LV_PROFILER_LAYOUT 1
#define LV_PROFILER_FONT 1
#define LV_PROFILER_DECODER 1
#endif

/* The clock caches its time label as an image (CLOCK_CACHE, gallery/clock.cpp). */
#define LV_USE_SNAPSHOT 1

#define LV_DEF_REFR_PERIOD 10   /* ms between refresh attempts; frame rate is limited by render time */
#define LV_DEF_INDEV_READ_PERIOD 10
#define LV_DRAW_BUF_ALIGN 64
#define LV_DRAW_BUF_STRIDE_ALIGN 1

#define LV_USE_LOG 1
#ifndef LV_LOG_LEVEL   // env:prod sets LV_LOG_LEVEL_NONE
#define LV_LOG_LEVEL LV_LOG_LEVEL_WARN
#endif
#define LV_LOG_PRINTF 1

/* On-screen CPU / FPS readout */
#define LV_USE_SYSMON 1
#define LV_USE_PERF_MONITOR 1

#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_DEFAULT &lv_font_montserrat_14

#endif
