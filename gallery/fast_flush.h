#pragma once
#include <lvgl.h>
#include <stdint.h>

// Rotating copy of an LVGL strip straight into the panel's frame buffer, instead of M5GFX's per-pixel pushImage. Built only
// with -DFAST_FLUSH. The panel is 720 x 1280 and the UI is landscape (rotation 1): landscape pixel (x, y) is at frame buffer
// row x, column 719 - y. ff_init checks that against what M5GFX itself writes and refuses to start if they differ.
#ifdef FAST_FLUSH
bool ff_ppa_active();   // the pixel accelerator is doing the strips (it falls back to the CPU for good if it ever stalls)
bool ff_init();                                           // false: use pushImage
void ff_blit(const lv_area_t* area, const uint16_t* px);  // px: the strip, row-major, stride = area width
void ff_sync();                                           // after the last strip of a refresh
extern uint32_t g_ff_copy_us, g_ff_sync_us;               // time spent copying and writing the cache back
#endif
