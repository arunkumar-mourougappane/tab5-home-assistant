#pragma once
// The alert banner (03-ux-spec.md, Alerts): a card that drops from the top for 7 s over everything, including the clock screen, and goes on a
// tap. Up to three wait their turn. Everything here runs on the LVGL thread.
#include <lvgl.h>

// `coral` is an event in the house, amber a fault of the link. `icon` is a 40 px icon name. `animate` false: it just appears (Reduced motion).
void banner_show(const char* text, bool coral, const char* icon, bool animate);
bool banner_visible();
