#pragma once
// The clock screen: the time and date from the system clock (set over Wi-Fi by the firmware) and the weather from a Home
// Assistant weather entity. A full-screen layer above everything, used as the screensaver and, with panel.start "clock",
// as the first screen. A touch hides it and goes to the callback; the touch itself reaches nothing underneath.
// Everything here runs on the LVGL thread.
#include <lvgl.h>

#include "weather_view.h"

void clock_init();                              // builds the layer, hidden
void clock_show();
void clock_hide();
bool clock_visible();
void clock_on_touch(void (*cb)());              // called when a touch hides the screen
void clock_set_weather(const hacore::WeatherView& w);
void clock_set_forecast(bool valid, int high, bool has_low, int low, char unit);   // today's range, shown under the weather row
void clock_set_lights(const char* text, bool any_on);   // the lights line under the weather; empty text hides it
void clock_set_weather_missing();               // no weather entity: show the time and date only
void clock_tick();                              // call every loop: redraws when the minute changes
bool clock_time_valid();                        // false until the clock has been set
