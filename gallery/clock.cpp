#include "clock.h"

#include <Arduino.h>
#include <time.h>

#include <string>

#include "ui.h"
#include "applog.h"

// -DCLOCK_CACHE=1 or 2: the big time label is drawn once per minute into an image (1: opaque RGB565 on the clock's black, 2: an
// A8 alpha mask in the text colour) and the image is what the screen draws afterwards. 0 draws the label every time.
#ifndef CLOCK_CACHE
#define CLOCK_CACHE 0
#endif

namespace {

lv_obj_t *g_layer, *g_group, *g_time, *g_ampm, *g_date, *g_wicon, *g_wtemp, *g_wcond, *g_wrange, *g_licon, *g_ltext;
bool g_fc_valid = false, g_fc_has_low = false;
int g_fc_high = 0, g_fc_low = 0;
char g_fc_unit = 0;
void (*g_touch_cb)();
hacore::WeatherView g_w;
bool g_have_weather = false, g_weather_missing = false;
int g_last_min = -1;
std::string g_icon = "";

#if CLOCK_CACHE
lv_obj_t* g_timg = nullptr;
lv_draw_buf_t* g_tsnap = nullptr;
// Called after the time text and its position are final.
void cache_time(bool has_text) {
  if (g_tsnap) { lv_image_set_src(g_timg, nullptr); lv_draw_buf_destroy(g_tsnap); g_tsnap = nullptr; }
  if (!has_text) { lv_obj_add_flag(g_timg, LV_OBJ_FLAG_HIDDEN); lv_obj_set_style_text_opa(g_time, LV_OPA_COVER, 0); return; }
  lv_obj_update_layout(g_time);
  lv_obj_set_style_text_opa(g_time, LV_OPA_COVER, 0);
  g_tsnap = lv_snapshot_take(g_time, CLOCK_CACHE == 1 ? LV_COLOR_FORMAT_RGB565 : LV_COLOR_FORMAT_A8);
  if (!g_tsnap) { lv_obj_add_flag(g_timg, LV_OBJ_FLAG_HIDDEN); return; }
  lv_image_set_src(g_timg, g_tsnap);
  lv_obj_set_pos(g_timg, lv_obj_get_x(g_time), lv_obj_get_y(g_time));
  lv_obj_remove_flag(g_timg, LV_OBJ_FLAG_HIDDEN);
  lv_obj_set_style_text_opa(g_time, LV_OPA_TRANSP, 0);   // the label keeps its size and place, and draws nothing
  LOGI("clock", "time cached as %s: %d x %d, %u KB", CLOCK_CACHE == 1 ? "RGB565" : "A8", (int)g_tsnap->header.w, (int)g_tsnap->header.h, (unsigned)(g_tsnap->data_size / 1024));
}
#endif

const lv_color_t kBlack = lv_color_hex(0x05070B);
const char* const kDays[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
const char* const kMonths[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};

// The block drifts a few pixels every three minutes so nothing sits on the same pixels all night.
const int8_t kDrift[6][2] = {{0, 0}, {14, -8}, {-12, 10}, {10, 12}, {-14, -6}, {0, 8}};

void touched(lv_event_t*) {
  clock_hide();
  if (g_touch_cb) g_touch_cb();
}

void centre_row(lv_obj_t* const* items, const int* gaps, int n, int y) {
  lv_obj_update_layout(g_group);
  int total = 0;
  for (int i = 0; i < n; i++) total += lv_obj_get_width(items[i]) + (i < n - 1 ? gaps[i] : 0);
  int x = (1280 - total) / 2;
  for (int i = 0; i < n; i++) {
    lv_obj_set_pos(items[i], x, y);
    x += lv_obj_get_width(items[i]) + (i < n - 1 ? gaps[i] : 0);
  }
}

void layout_weather() {
  const bool show = g_have_weather && g_w.available;
  for (lv_obj_t* o : {g_wicon, g_wtemp, g_wcond}) {
    if (show) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
  }
  if (show && g_fc_valid) lv_obj_remove_flag(g_wrange, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(g_wrange, LV_OBJ_FLAG_HIDDEN);
  if (!show) return;
  ui_icon_set(g_wicon, g_w.icon.c_str(), 72);
  lv_obj_set_style_image_recolor(g_wicon, g_w.icon == "sun" ? K_AMBER : g_w.icon == "moon" ? K_VIOLET : K_SKY, 0);
  char t[16] = "--";
  if (g_w.temp != hacore::WeatherView::kUnknown) snprintf(t, sizeof t, "%d°%s", g_w.temp, g_w.unit ? (g_w.unit == 'F' ? "F" : "C") : "");
  lv_label_set_text(g_wtemp, t);
  std::string c = g_w.condition;
  if (g_w.humidity != hacore::WeatherView::kUnknown) c += " · " + std::to_string(g_w.humidity) + "% humidity";
  lv_label_set_text(g_wcond, c.c_str());
  lv_obj_t* items[] = {g_wicon, g_wtemp, g_wcond};
  const int gaps[] = {20, 28};
  centre_row(items, gaps, 3, 478);
  // Icon and text share a row: line their vertical centres up (the icon is 72 px tall).
  lv_obj_set_y(g_wtemp, 478 + 36 - lv_obj_get_height(g_wtemp) / 2);
  lv_obj_set_y(g_wcond, 478 + 36 - lv_obj_get_height(g_wcond) / 2 + 4);
  if (g_fc_valid) {
    char r[48];
    const char* u = g_fc_unit ? (g_fc_unit == 'F' ? "F" : "C") : "";
    if (g_fc_has_low) snprintf(r, sizeof r, "Today  High %d°%s  ·  Low %d°%s", g_fc_high, u, g_fc_low, u);
    else snprintf(r, sizeof r, "Today  High %d°%s", g_fc_high, u);
    lv_label_set_text(g_wrange, r);
    lv_obj_update_layout(g_wrange);
    lv_obj_set_pos(g_wrange, (1280 - lv_obj_get_width(g_wrange)) / 2, 478 + 72 + 22);
  }
}

void draw_time(const tm* t) {
  if (!t) {
    // The big digit font has no dash, and a guessed time is worse than none: say what is happening.
    lv_label_set_text(g_time, "");
    lv_label_set_text(g_ampm, "");
    lv_label_set_text(g_date, "Waiting for the time…");
  } else {
    const int h12 = t->tm_hour % 12 == 0 ? 12 : t->tm_hour % 12;
    char b[16];
    snprintf(b, sizeof b, "%d:%02d", h12, t->tm_min);
    lv_label_set_text(g_time, b);
    lv_label_set_text(g_ampm, t->tm_hour < 12 ? "AM" : "PM");
    snprintf(b, sizeof b, "%d", t->tm_mday);
    const std::string d = std::string(kDays[t->tm_wday % 7]) + ", " + kMonths[t->tm_mon % 12] + " " + b;
    lv_label_set_text(g_date, d.c_str());
  }
  lv_obj_t* items[] = {g_time, g_ampm};
  const int gaps[] = {18};
  centre_row(items, gaps, 2, 50);
  // AM/PM sits on the digits' baseline: the digit font's descent is small, so bottom-align the two lines.
  lv_obj_set_y(g_ampm, 50 + lv_obj_get_height(g_time) - lv_obj_get_height(g_ampm) - 52);
  lv_obj_t* d[] = {g_date};
  centre_row(d, nullptr, 1, 372);
#if CLOCK_CACHE
  cache_time(t != nullptr);
#endif
}

}  // namespace

void clock_init() {
  g_layer = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(g_layer);
  lv_obj_set_size(g_layer, 1280, 720);
  lv_obj_set_style_bg_color(g_layer, kBlack, 0);
  lv_obj_set_style_bg_opa(g_layer, LV_OPA_COVER, 0);
  lv_obj_remove_flag(g_layer, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(g_layer, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(g_layer, touched, LV_EVENT_PRESSED, nullptr);

  g_group = lv_obj_create(g_layer);
  lv_obj_remove_style_all(g_group);
  lv_obj_set_size(g_group, 1280, 720);
  lv_obj_remove_flag(g_group, LV_OBJ_FLAG_CLICKABLE);
  g_time = ui_label(g_group, "0:00", &tab5_clock_m_210, K_TEXT, 0, 50);
#if CLOCK_CACHE
  g_timg = lv_image_create(g_group);
  lv_obj_remove_flag(g_timg, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(g_timg, LV_OBJ_FLAG_HIDDEN);
#if CLOCK_CACHE == 1
  lv_obj_set_style_bg_color(g_time, kBlack, 0);   // the snapshot is opaque, so the label has the clock's background
  lv_obj_set_style_bg_opa(g_time, LV_OPA_COVER, 0);
#else
  lv_obj_set_style_image_recolor(g_timg, K_TEXT, 0);
  lv_obj_set_style_image_recolor_opa(g_timg, LV_OPA_COVER, 0);
#endif
#endif
  g_ampm = ui_label(g_group, "", &tab5_inter_b_56, K_DIM, 0, 0);
  g_date = ui_label(g_group, "", &tab5_inter_m_40, K_DIM, 0, 372);
  g_wicon = ui_icon(g_group, "cloud", 72, K_SKY, 0, 478);
  g_wtemp = ui_label(g_group, "", &tab5_inter_b_56, K_TEXT, 0, 478);
  g_wcond = ui_label(g_group, "", &tab5_inter_m_32, K_DIM, 0, 478);
  g_wrange = ui_label(g_group, "", &tab5_inter_m_32, K_DIM, 0, 572);
  g_licon = ui_icon(g_group, "light", 40, K_DIM, 0, 646);
  g_ltext = ui_label(g_group, "", &tab5_inter_m_32, K_DIM, 0, 646);
  lv_obj_add_flag(g_licon, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(g_ltext, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(g_wrange, LV_OBJ_FLAG_HIDDEN);
  layout_weather();
  draw_time(nullptr);
  lv_obj_add_flag(g_layer, LV_OBJ_FLAG_HIDDEN);   // built visible so the labels have their sizes for the layout above
}

void clock_show() {
  if (!g_layer || clock_visible()) return;
  g_last_min = -1;
  lv_obj_remove_flag(g_layer, LV_OBJ_FLAG_HIDDEN);
  clock_tick();
}
void clock_hide() { if (g_layer) lv_obj_add_flag(g_layer, LV_OBJ_FLAG_HIDDEN); }
bool clock_visible() { return g_layer && !lv_obj_has_flag(g_layer, LV_OBJ_FLAG_HIDDEN); }
void clock_on_touch(void (*cb)()) { g_touch_cb = cb; }
bool clock_time_valid() { return time(nullptr) > 1700000000; }   // after November 2023: SNTP has set it

void clock_set_weather(const hacore::WeatherView& w) {
  g_w = w;
  g_have_weather = true;
  layout_weather();
}
void clock_set_forecast(bool valid, int high, bool has_low, int low, char unit) {
  g_fc_valid = valid; g_fc_high = high; g_fc_has_low = has_low; g_fc_low = low; g_fc_unit = unit;
  layout_weather();
}
void clock_set_lights(const char* text, bool any_on) {
  if (!g_ltext) return;
  if (!text || !*text) {
    lv_obj_add_flag(g_licon, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_ltext, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  lv_label_set_text(g_ltext, text);
  lv_obj_set_style_image_recolor(g_licon, any_on ? K_AMBER : K_DIM, 0);
  lv_obj_remove_flag(g_licon, LV_OBJ_FLAG_HIDDEN);
  lv_obj_remove_flag(g_ltext, LV_OBJ_FLAG_HIDDEN);
  lv_obj_t* items[] = {g_licon, g_ltext};
  const int gaps[] = {14};
  centre_row(items, gaps, 2, 646);
  lv_obj_set_y(g_ltext, 646 + 20 - lv_obj_get_height(g_ltext) / 2 + 2);   // the text's middle on the icon's
}
void clock_set_weather_missing() { g_have_weather = false; layout_weather(); }

void clock_tick() {
  if (!clock_visible() && g_last_min != -1) return;   // not on screen: nothing to keep current
  tm t;
  const bool ok = clock_time_valid() && getLocalTime(&t, 0);
  const int key = ok ? t.tm_yday * 1440 + t.tm_hour * 60 + t.tm_min : -2;
  if (key == g_last_min) return;
  g_last_min = key;
  draw_time(ok ? &t : nullptr);
  const int slot = ok ? (t.tm_hour * 60 + t.tm_min) / 3 % 6 : 0;
  lv_obj_set_style_translate_x(g_group, kDrift[slot][0], 0);
  lv_obj_set_style_translate_y(g_group, kDrift[slot][1], 0);
}
