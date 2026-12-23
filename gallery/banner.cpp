#include "banner.h"

#include <Arduino.h>

#include <string>
#include <vector>

#include "ui.h"

namespace {

constexpr int kW = 1000, kH = 88, kY = 16, kMaxWaiting = 3;
constexpr uint32_t kShowMs = 7000, kSlideMs = 250;

struct Pending {
  std::string text, icon, hint;
  BannerTone tone;
  bool animate;
  uint32_t show_ms;
  void (*on_tap)();
};
std::vector<Pending> g_queue;   // the one on screen is the first
lv_obj_t* g_banner = nullptr;
lv_timer_t* g_timer = nullptr;
void (*g_tap_cb)() = nullptr;   // the tapped banner's action, run once the banner is gone

void build();

void next() {
  if (g_timer) { lv_timer_delete(g_timer); g_timer = nullptr; }
  if (g_banner) { lv_obj_delete(g_banner); g_banner = nullptr; }
  if (!g_queue.empty()) g_queue.erase(g_queue.begin());
  if (!g_queue.empty()) build();
}
// Not from inside the banner's own event: the object is deleted later, by LVGL, once the event is done.
void next_async(void*) {
  void (*cb)() = g_tap_cb;
  g_tap_cb = nullptr;
  next();
  if (cb) cb();
}
void tapped(lv_event_t*) {
  g_tap_cb = g_queue.empty() ? nullptr : g_queue.front().on_tap;
  lv_obj_add_flag(g_banner, LV_OBJ_FLAG_HIDDEN);   // gone at once; the delete follows
  lv_async_call(next_async, nullptr);
}
// A one-shot timer is deleted by LVGL itself after this returns: forget it here, and do not delete it.
void expired(lv_timer_t*) {
  g_timer = nullptr;
  next();
}

void slide_y(void* o, int32_t y) { lv_obj_set_y((lv_obj_t*)o, y); }

void build() {
  const Pending& it = g_queue.front();
  const lv_color_t c = it.tone == kBannerCoral ? K_CORAL : it.tone == kBannerAmber ? K_AMBER : K_MINT;
  g_banner = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(g_banner);
  lv_obj_set_size(g_banner, kW, kH);
  lv_obj_set_pos(g_banner, (1280 - kW) / 2, kY);
  lv_obj_set_style_radius(g_banner, 24, 0);
  lv_obj_set_style_bg_opa(g_banner, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(g_banner, lv_color_mix(c, K_SURF, 56), 0);
  lv_obj_set_style_border_width(g_banner, 2, 0);
  lv_obj_set_style_border_color(g_banner, c, 0);
  lv_obj_remove_flag(g_banner, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(g_banner, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(g_banner, tapped, LV_EVENT_CLICKED, nullptr);
  ui_icon(g_banner, it.icon.c_str(), 40, K_TEXT, 24, 22);
  lv_obj_t* t = ui_label(g_banner, it.text.c_str(), &tab5_inter_b_32, K_TEXT, 84, 22);
  lv_obj_set_size(t, 660, 40);
  lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
  ui_label(g_banner, it.hint.empty() ? "Tap to close" : it.hint.c_str(), &tab5_inter_m_26, K_TEXT, 780, 27);   // words: the way out is not a guess
  g_timer = lv_timer_create(expired, it.show_ms, nullptr);
  lv_timer_set_repeat_count(g_timer, 1);
  if (it.animate) {   // settles down 16 px
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_banner);
    lv_anim_set_exec_cb(&a, slide_y);
        lv_anim_set_values(&a, 0, kY);   // not from above the screen: an object partly above the top edge hung the panel (found with this banner)
    lv_anim_set_duration(&a, kSlideMs);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
  }
}

}  // namespace

void banner_show(const char* text, BannerTone tone, const char* icon, bool animate, uint32_t show_ms, const char* hint, void (*on_tap)()) {
  if (!text) return;
  for (const Pending& q : g_queue) if (q.text == text) return;   // the same words already showing or waiting
  if ((int)g_queue.size() > kMaxWaiting) return;
  g_queue.push_back(Pending{text, icon ? icon : "door", hint ? hint : "", tone, animate, show_ms, on_tap});
  if (!g_banner) { build(); return; }
  // One that stays long gives way to the one that has arrived: seven seconds more, then the next.
  if (g_timer && g_queue.front().show_ms > kShowMs) {
    lv_timer_set_period(g_timer, kShowMs);
    lv_timer_reset(g_timer);
  }
}

bool banner_visible() { return g_banner != nullptr; }
