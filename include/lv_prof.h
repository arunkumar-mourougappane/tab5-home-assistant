#pragma once
/* Hooks for LVGL's profiler macros (see lv_conf.h, -DLVGL_PROFILE): every instrumented LVGL function reports its name and
 * when it starts and ends; gallery/prof.cpp adds the times up per function. */
#ifdef __cplusplus
extern "C" {
#endif
void prof_begin(const char* tag);
void prof_end(const char* tag);
void prof_reset(void);
void prof_dump(const char* title, int frames);   /* the biggest functions by their own time, per frame */
#ifdef __cplusplus
}
#endif
#define LV_PROFILER_BEGIN prof_begin(__func__)
#define LV_PROFILER_END prof_end(__func__)
#define LV_PROFILER_BEGIN_TAG(tag) prof_begin(tag)
#define LV_PROFILER_END_TAG(tag) prof_end(tag)
