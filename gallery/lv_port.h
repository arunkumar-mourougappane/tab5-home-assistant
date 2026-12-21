#pragma once
#include <lvgl.h>

// Display and touch glue between LVGL and M5GFX/M5Unified, plus frame-time counters.
struct FrameStats {
  uint32_t frames = 0;        // completed refresh cycles (a cycle may flush several strips)
  uint64_t refresh_us = 0;    // REFR_START to REFR_READY: render + flush
  uint64_t flush_us = 0;      // time inside the flush callback (pushImage)
  uint64_t pixels = 0;        // pixels flushed
  uint32_t max_refresh_us = 0;
  uint32_t touches = 0;       // press events seen
};

void lv_port_init();
FrameStats& lv_port_stats();
void lv_port_stats_reset();
