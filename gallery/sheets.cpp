#include "sheets.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <stdio.h>

#include "lv_port.h"
#include "scenes.h"
#include "ui.h"

// ---- scene plumbing -------------------------------------------------------------------------------------
// One sheet at a time. The driver timer ticks every 150 ms and calls the sheet's step function with the tick
// number, so every sheet is a script of taps and drags. The first ~500 ms (slide-in) and the remaining time
// are logged separately, because opening and using a sheet are different loads.
static Sheet* g_sh = nullptr;
static lv_draw_buf_t* g_strips[6];
static int g_nstrips = 0;
static const char* g_name = "";
static void (*g_step)(int) = nullptr;
static uint32_t g_t0 = 0, g_open_end = 0;
static bool g_open_logged = false, g_drive_logged = false;
static int g_tick = 0;

void sheets_cleanup() {
  for (int i = 0; i < g_nstrips; i++) { lv_image_cache_drop(g_strips[i]); lv_draw_buf_destroy(g_strips[i]); }
  g_nstrips = 0;
  if (g_sh) { lv_free(g_sh); g_sh = nullptr; }
  g_step = nullptr;
}

static lv_draw_buf_t* strip(int w, int kind, int hue) {
  lv_draw_buf_t* b = ui_strip(w, kind, hue);
  if (g_nstrips < 6) g_strips[g_nstrips++] = b;
  return b;
}

static int tri(int n, int period, int lo, int hi) {  // triangle wave, a finger dragging back and forth
  const int m = n % period, h = period / 2;
  const int f = m < h ? m : period - m;
  return lo + (hi - lo) * f / h;
}

static void log_phase(const char* phase, uint32_t ms) {
  FrameStats& s = lv_port_stats();
  Serial.printf("[sheet] %-12s %-6s %4u ms  fps=%5.1f  refresh avg=%6.2f max=%6.2f ms  area avg=%2u%%\n", g_name, phase, (unsigned)ms,
                ms ? s.frames * 1000.0f / ms : 0, s.frames ? s.refresh_us / 1000.0f / s.frames : 0, s.max_refresh_us / 1000.0f,
                s.frames ? (unsigned)(s.pixels / s.frames * 100ULL / (1280 * 720)) : 0);
}

static void driver(lv_timer_t* t) {
  (void)t;
  const uint32_t now = millis();
  if (!g_open_logged && now - g_t0 >= 500) {
    log_phase("open", now - g_t0);
    lv_port_stats_reset();
    g_open_end = now;
    g_open_logged = true;
  }
  if (g_open_logged && !g_drive_logged && now - g_open_end >= 3600) {
    log_phase("drive", now - g_open_end);
    g_drive_logged = true;
  }
  if (g_step && now - g_t0 > 350) g_step(g_tick++);
}

// Runs setup (which fills g_sh), measures it, slides the sheet in and starts the driver.
static void run_sheet(lv_obj_t* root, const char* name, void (*setup)(lv_obj_t*), void (*step)(int)) {
  g_name = name;
  const size_t hi0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL), hp0 = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  const uint32_t t0 = micros();
  ui_backdrop(root);
  setup(root);
  const uint32_t us = micros() - t0;
  const size_t hi1 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL), hp1 = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  Serial.printf("[sheet] %-12s build %6u us  objects=%d  heap internal %+d B  psram %+d B\n", name, (unsigned)us, ui_count(root),
                (int)hi1 - (int)hi0, (int)hp1 - (int)hp0);
  sheet_open(g_sh);
  ui_open_mode = 0;
  g_step = step;
  g_open_logged = g_drive_logged = false;
  g_tick = 0;
  g_t0 = millis();
  scene_timer(driver, 150, nullptr);
}

// ---- shared parts (the overlaps) ---------------------------------------------------------------------------
static void fmt_cb(lv_event_t* e) {
  lv_obj_t* s = lv_event_get_target_obj(e);
  char b[24];
  snprintf(b, sizeof b, (const char*)lv_event_get_user_data(e), (int)lv_slider_get_value(s));
  lv_label_set_text(ui_slider_val(s), b);
}

// Labelled slider whose read-out follows the value (fmt is a printf format with one %d).
static lv_obj_t* lslider(lv_obj_t* p, int x, int y, int w, const char* label, int mn, int mx, int v, lv_color_t c, lv_draw_buf_t* st,
                         const char* fmt) {
  lv_obj_t* s = ui_lslider(p, x, y, w, label, mn, mx, v, c, st, fmt_cb, (void*)fmt);
  lv_obj_send_event(s, LV_EVENT_VALUE_CHANGED, nullptr);
  return s;
}

static lv_obj_t* power_btn(lv_obj_t* p, int x, int y, int w, int h, bool on, lv_color_t c) {
  return ui_button(p, x, y, w, h, on ? "Turn off" : "Turn on", "power", on, c, nullptr, nullptr);
}

static void set_sw(lv_obj_t* sw, bool on) {
  if (on) lv_obj_add_state(sw, LV_STATE_CHECKED); else lv_obj_remove_state(sw, LV_STATE_CHECKED);
}

// Stepper rows keep their value in a small context (one per stepper on screen).
struct StepCtx { lv_obj_t* label; int v, mn, mx, step; const char* fmt; };
static StepCtx g_steps[4];
static int g_nsteps = 0;
static void step_show(StepCtx* c) { lv_label_set_text_fmt(c->label, c->fmt, c->v); }
static void step_cb(lv_event_t* e) {
  StepCtx* c = (StepCtx*)lv_event_get_user_data(e);
  const int d = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target_obj(e));
  c->v += d * c->step;
  if (c->v < c->mn) c->v = c->mn;
  if (c->v > c->mx) c->v = c->mx;
  step_show(c);
}
static StepCtx* stepper(lv_obj_t* p, int x, int y, int w, const char* label, int v, int mn, int mx, int step, const char* fmt) {
  StepCtx* c = &g_steps[g_nsteps++ % 4];
  *c = StepCtx{nullptr, v, mn, mx, step, fmt};
  ui_stepper_row(p, x, y, w, label, step_cb, c, &c->label);
  step_show(c);
  return c;
}

// Settings pane: a spec list laid out in two columns. This one routine builds the Settings tabs of the
// thermostat, the humidifier and the vacuum.
enum RowKind { R_SWITCH, R_STEP, R_SLIDER, R_BAR, R_SEG };
struct Row {
  RowKind k; const char* label; const char* sub;
  int a, b, c, d;                // switch: on | step: v,min,max,step | slider: v,min,max | bar: pct | seg: sel, n
  const char* fmt;               // stepper / slider format, bar value text
  const Item* items;             // segment items
  lv_color_t color;
};
struct Built { lv_obj_t* w[8]; };
static void settings_rows(lv_obj_t* pane, const Row* rows, int n, int split, Built* out) {
  int y[2] = {16, 16};
  for (int i = 0; i < n; i++) {
    const Row& r = rows[i];
    const int col = i < split ? 0 : 1;
    const int x = 32 + col * 624, w = 592;
    int h = 72;
    lv_obj_t* o = nullptr;
    switch (r.k) {
      case R_SWITCH: o = ui_switch_row(pane, x, y[col], w, r.label, r.sub, r.a, r.color, nullptr, nullptr); break;
      case R_STEP: stepper(pane, x, y[col], w, r.label, r.a, r.b, r.c, r.d, r.fmt); break;
      case R_SLIDER: {
        h = 96;
        ui_box(pane, x, y[col], w, h, K_SURF, 20);
        o = lslider(pane, x + 22, y[col] + 6, w - 44, r.label, r.b, r.c, r.a, r.color, nullptr, r.fmt);
        break;
      }
      case R_BAR: h = 84; o = ui_bar_row(pane, x, y[col], w, r.label, r.fmt, r.a, r.color); break;
      case R_SEG: {
        ui_box(pane, x, y[col], w, h, K_SURF, 20);
        ui_label(pane, r.label, &tab5_inter_b_26, K_TEXT, x + 22, y[col] + 19);
        GroupSpec g;
        g.w = r.d * 112 + 12 - 6; g.x = x + w - 14 - g.w; g.y = y[col] + 8; g.bh = 56; g.bw = 106; g.gx = 6; g.well = true; g.radius = 16;
        g.accent = r.color;
        o = ui_group(pane, r.items, r.d, r.a, g, nullptr, nullptr);
        break;
      }
    }
    if (i < 8) out->w[i] = o;
    y[col] += h + 10;
  }
}

static void tab_to(int i) { sheet_tab(g_sh, i); }
static void click_tab(int i) { if (g_sh->tabs) ui_group_click(g_sh->tabs, i); }

// ---- lamp and light group (one builder: only the third tab differs) --------------------------------------------
static lv_obj_t *s_bri[2], *s_kel, *s_hue, *s_sat, *s_swatch, *s_eff;
static lv_draw_buf_t* s_sat_strip;
static bool s_is_group;

static void paint_swatch() {
  lv_obj_set_style_bg_color(s_swatch, lv_color_hsv_to_rgb((uint16_t)lv_slider_get_value(s_hue), (uint8_t)lv_slider_get_value(s_sat), 100), 0);
}
static void hue_cb(lv_event_t*) {
  ui_strip_fill(s_sat_strip, 2, lv_slider_get_value(s_hue));
  lv_obj_invalidate(s_sat);
  paint_swatch();
}
static void sat_cb(lv_event_t*) { paint_swatch(); }

static void build_lamp_panes(bool group) {
  lv_obj_t* p0 = g_sh->panes[0];
  s_bri[0] = lslider(p0, 32, 16, 840, "Brightness", 1, 100, 80, K_AMBER, nullptr, "%d%%");
  s_kel = lslider(p0, 32, 120, 840, "Colour temperature", 2000, 6535, 2700, K_AMBER, strip(840, 0, 0), "%d K");
  static const Item pre[] = {{"Relax", nullptr, nullptr}, {"Concentrate", nullptr, nullptr}, {"Read", nullptr, nullptr}, {"Energize", nullptr, nullptr}};
  GroupSpec g;
  g.x = 32; g.y = 232; g.w = 840; g.cols = 4; g.bh = 72;
  ui_group(p0, pre, 4, 0, g, nullptr, nullptr);
  power_btn(p0, 912, 16, 336, 98, true, K_AMBER);
  ui_box(p0, 912, 130, 336, 174, K_SURF, 22);
  ui_label(p0, group ? "5 lights" : "Zigbee · Hue", &tab5_inter_b_26, K_TEXT, 936, 150);
  ui_label(p0, group ? "All on" : "Last changed 2 min ago", &tab5_inter_m_22, K_DIM, 936, 190);

  lv_obj_t* p1 = g_sh->panes[1];
  s_bri[1] = lslider(p1, 32, 16, 840, "Brightness", 1, 100, 80, K_AMBER, nullptr, "%d%%");
  s_sat_strip = strip(840, 2, 30);
  s_hue = lslider(p1, 32, 120, 840, "Hue", 0, 359, 30, K_AMBER, strip(840, 1, 0), "%d°");
  s_sat = lslider(p1, 32, 224, 840, "Saturation", 0, 100, 60, K_AMBER, s_sat_strip, "%d%%");
  lv_obj_add_event_cb(s_hue, hue_cb, LV_EVENT_VALUE_CHANGED, nullptr);
  lv_obj_add_event_cb(s_sat, sat_cb, LV_EVENT_VALUE_CHANGED, nullptr);
  s_swatch = ui_box(p1, 912, 16, 336, 150, K_AMBER, 22);
  power_btn(p1, 912, 182, 336, 98, true, K_AMBER);
  paint_swatch();

  lv_obj_t* p2 = g_sh->panes[2];
  if (group) {
    static const Item sc[] = {{"Relax", "Bedroom", "moon"}, {"Concentrate", "Bedroom", "light"}, {"Read", "Bedroom", "layers"},
                              {"Energize", "Bedroom", "sun"}, {"Nightlight", "Bedroom", "moon"}, {"Bright", "Bedroom", "sun"}};
    GroupSpec s;
    s.x = 32; s.y = 16; s.w = 1216; s.cols = 3; s.bh = 150; s.gx = 16; s.gy = 16; s.vertical = true; s.radius = 24;
    s_eff = ui_group(p2, sc, 6, 0, s, nullptr, nullptr);
  } else {
    static const Item fx[] = {{"Off", nullptr, nullptr},     {"Candle", nullptr, nullptr},   {"Fire", nullptr, nullptr},     {"Prism", nullptr, nullptr},
                              {"Sparkle", nullptr, nullptr}, {"Opal", nullptr, nullptr},     {"Glisten", nullptr, nullptr}, {"Underwater", nullptr, nullptr},
                              {"Cosmos", nullptr, nullptr},  {"Sunbeam", nullptr, nullptr},  {"Enchant", nullptr, nullptr},  {"Sunrise", nullptr, nullptr},
                              {"Sunset", nullptr, nullptr}};
    GroupSpec s;
    s.x = 32; s.y = 16; s.w = 1216; s.cols = 5; s.bh = 84; s.gx = 12; s.gy = 12;
    s_eff = ui_group(p2, fx, 13, 0, s, nullptr, nullptr);
  }
}

static void lamp_setup(lv_obj_t* root) {
  static const char* tabs[3];
  tabs[0] = "White"; tabs[1] = "Colour"; tabs[2] = s_is_group ? "Scenes" : "Effects";
  g_sh = sheet_new(root, s_is_group ? "light" : "light", K_AMBER, s_is_group ? "Bedroom" : "Hue Essential lamp 2", tabs, 3, nullptr);
  sheet_sub(g_sh, s_is_group ? "Light group · 5 lights · On · 80%%" : "Light · On · 80%% · 2700 K");
  build_lamp_panes(s_is_group);
}

static void lamp_step(int n) {
  // tab changes at 0 / 9 / 18 / 27 -> White, Colour, third tab, White
  const int ph = (n / 9) % 4;
  if (n % 9 == 0) click_tab(ph == 3 ? 0 : ph);
  const int k = n % 9;
  if (ph == 0 || ph == 3) {
    ui_slider_set(s_bri[0], tri(n, 9, 10, 100));
    ui_slider_set(s_kel, tri(n + 3, 12, 2000, 6535));
  } else if (ph == 1) {
    ui_slider_set(s_bri[1], tri(n, 9, 20, 100));
    ui_slider_set(s_hue, (k * 40 + n * 13) % 360);
    ui_slider_set(s_sat, tri(n, 8, 10, 100));
  } else {
    ui_group_click(s_eff, (k * 2 + n) % (s_is_group ? 6 : 13));
  }
}

void scene_sh_lamp(lv_obj_t* root) { s_is_group = false; run_sheet(root, "lamp", lamp_setup, lamp_step); }
void scene_sh_group(lv_obj_t* root) { s_is_group = true; run_sheet(root, "light_group", lamp_setup, lamp_step); }

// ---- thermostat -----------------------------------------------------------------------------------------------
static lv_obj_t *t_arc, *t_val, *t_mode, *t_fan, *t_slider, *t_sw[3];
static void arc_show() { lv_label_set_text_fmt(t_val, "%d°", (int)lv_arc_get_value(t_arc)); }
static void arc_cb(lv_event_t*) { arc_show(); }
static void arc_step(lv_event_t* e) {
  const int d = (int)(intptr_t)lv_event_get_user_data(e);
  lv_arc_set_value(t_arc, lv_arc_get_value(t_arc) + d);
  arc_show();
}

static void thermo_setup(lv_obj_t* root) {
  static const char* tabs[2] = {"Control", "Settings"};
  g_sh = sheet_new(root, "gauge", K_CORAL, "Thermostat", tabs, 2, nullptr);
  sheet_sub(g_sh, "Heating to 72°F · Indoor 71°F · 44%% humidity");
  lv_obj_t* p = g_sh->panes[0];
  t_arc = lv_arc_create(p);
  lv_obj_set_size(t_arc, 290, 290);
  lv_obj_set_pos(t_arc, 36, 4);
  lv_arc_set_rotation(t_arc, 135);
  lv_arc_set_bg_angles(t_arc, 0, 270);
  lv_arc_set_range(t_arc, 45, 80);
  lv_arc_set_value(t_arc, 72);
  lv_obj_set_style_arc_width(t_arc, 22, LV_PART_MAIN);
  lv_obj_set_style_arc_width(t_arc, 22, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(t_arc, K_RAISE, LV_PART_MAIN);
  lv_obj_set_style_arc_color(t_arc, K_CORAL, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(t_arc, lv_color_white(), LV_PART_KNOB);
  lv_obj_set_style_pad_all(t_arc, 2, LV_PART_KNOB);
  lv_obj_add_event_cb(t_arc, arc_cb, LV_EVENT_VALUE_CHANGED, nullptr);
  t_val = ui_label(p, "72°", &tab5_inter_b_56, K_TEXT, 0, 0);
  lv_obj_set_width(t_val, 290);
  lv_obj_set_style_text_align(t_val, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(t_val, 36, 110);
  ui_label(p, "Target", &tab5_inter_m_22, K_DIM, 36 + 100, 78);
  ui_button(p, 36, 304, 138, 72, "", "minus", false, K_CORAL, arc_step, (void*)(intptr_t)-1);
  ui_button(p, 188, 304, 138, 72, "", "plus", false, K_CORAL, arc_step, (void*)(intptr_t)1);

  static const Item modes[] = {{"Off", nullptr, "power"}, {"Heat", nullptr, "flame"}, {"Cool", nullptr, "snow"}, {"Auto", nullptr, "auto"}};
  GroupSpec m;
  m.x = 380; m.y = 16; m.w = 868; m.cols = 4; m.bh = 120; m.gx = 12; m.vertical = true; m.radius = 24; m.accent = K_CORAL;
  t_mode = ui_group(p, modes, 4, 1, m, nullptr, nullptr);

  ui_label(p, "Fan", &tab5_inter_b_26, K_TEXT, 380, 168);
  static const Item fan[] = {{"Auto", nullptr, nullptr}, {"On", nullptr, nullptr}, {"Circulate", nullptr, nullptr}};
  GroupSpec f;
  f.x = 480; f.y = 152; f.w = 768; f.bh = 60; f.well = true; f.gx = 6; f.radius = 17; f.accent = K_RAISE; f.on_fg = K_TEXT; f.off_fg = K_DIM;
  t_fan = ui_group(p, fan, 3, 0, f, nullptr, nullptr);

  lv_obj_t* c1 = ui_box(p, 380, 250, 424, 126, K_SURF, 22);
  ui_label(c1, "Indoor", &tab5_inter_m_22, K_DIM, 24, 18);
  ui_label(c1, "71°F", &tab5_disp_b_56, K_TEXT, 24, 52);
  lv_obj_t* c2 = ui_box(p, 824, 250, 424, 126, K_SURF, 22);
  ui_label(c2, "Humidity", &tab5_inter_m_22, K_DIM, 24, 18);
  ui_label(c2, "44%", &tab5_disp_b_56, K_TEXT, 24, 52);

  static const Row rows[] = {
    {R_STEP, "Temperature offset", nullptr, 0, -5, 5, 1, "%+d °F", nullptr, K_CORAL},
    {R_STEP, "Humidity offset", nullptr, 0, -25, 25, 5, "%+d %%", nullptr, K_CORAL},
    {R_SWITCH, "Keypad lockout", "Lock the thermostat's own buttons", 0, 0, 0, 0, nullptr, nullptr, K_CORAL},
    {R_SLIDER, "Circulating fan duty cycle", nullptr, 30, 10, 100, 0, "%d%%", nullptr, K_CORAL},
    {R_SWITCH, "Continuous backlight", nullptr, 1, 0, 0, 0, nullptr, nullptr, K_CORAL},
    {R_SWITCH, "Humidification", nullptr, 1, 0, 0, 0, nullptr, nullptr, K_CORAL},
  };
  Built b;
  g_nsteps = 0;
  settings_rows(g_sh->panes[1], rows, 6, 3, &b);
  t_sw[0] = b.w[2]; t_slider = b.w[3]; t_sw[1] = b.w[4]; t_sw[2] = b.w[5];
}

static void thermo_step(int n) {
  const int ph = (n / 10) % 3;
  if (n % 10 == 0) click_tab(ph == 1 ? 1 : 0);
  if (ph != 1) {
    lv_arc_set_value(t_arc, tri(n, 14, 55, 78));
    arc_show();
    lv_obj_send_event(t_arc, LV_EVENT_VALUE_CHANGED, nullptr);
    if (n % 4 == 0) ui_group_click(t_mode, (n / 4) % 4);
    if (n % 3 == 0) ui_group_click(t_fan, (n / 3) % 3);
  } else {
    ui_slider_set(t_slider, tri(n, 10, 10, 100));
    if (n % 3 == 0) set_sw(t_sw[n / 3 % 3], (n / 3) % 2);
    if (n % 2 == 0) g_steps[n % 4 < 2 ? 0 : 1].v += (n % 8 < 4 ? 1 : -1), step_show(&g_steps[n % 4 < 2 ? 0 : 1]);
  }
}
void scene_sh_thermostat(lv_obj_t* root) { run_sheet(root, "thermostat", thermo_setup, thermo_step); }

// ---- humidifier -----------------------------------------------------------------------------------------------
static lv_obj_t *h_target, *h_mode, *h_sw[4], *h_mist, *h_night;
static void humid_setup(lv_obj_t* root) {
  static const char* tabs[2] = {"Control", "Settings"};
  g_sh = sheet_new(root, "drop", K_SKY, "Sprout humidifier", tabs, 2, nullptr);
  sheet_sub(g_sh, "On · Auto · now 48%%");
  lv_obj_t* p = g_sh->panes[0];
  h_target = lslider(p, 32, 16, 1216, "Target humidity", 30, 80, 55, K_SKY, nullptr, "%d%%");
  ui_slider_marker(h_target, 1216, 30, 80, 48);
  ui_label(p, "now 48%", &tab5_inter_m_22, K_DIM, 32 + (1216 - 52) * 18 / 50 - 8, 94);
  static const Item modes[] = {{"Auto", "Holds the target", "auto"}, {"Normal", "Mist level 1 or 2", "drop"}, {"Sleep", "Quiet, dim light", "moon"}};
  GroupSpec m;
  m.x = 32; m.y = 140; m.w = 840; m.cols = 3; m.bh = 150; m.gx = 14; m.vertical = true; m.radius = 24; m.accent = K_SKY;
  h_mode = ui_group(p, modes, 3, 0, m, nullptr, nullptr);
  power_btn(p, 912, 140, 336, 98, true, K_SKY);
  ui_box(p, 912, 252, 336, 38, K_SURF, 19);
  ui_label(p, "Water OK", &tab5_inter_m_22, K_MINT, 936, 258);

  static const Item mist[] = {{"1", nullptr, nullptr}, {"2", nullptr, nullptr}};
  static const Item night[] = {{"Bright", nullptr, nullptr}, {"Dim", nullptr, nullptr}, {"Off", nullptr, nullptr}};
  static const Row rows[] = {
    {R_SEG, "Mist level", nullptr, 0, 0, 0, 2, nullptr, mist, K_SKY},
    {R_SEG, "Night light", nullptr, 1, 0, 0, 3, nullptr, night, K_SKY},
    {R_BAR, "Filter life", nullptr, 89, 0, 0, 0, "89%", nullptr, K_MINT},
    {R_SWITCH, "Display", nullptr, 1, 0, 0, 0, nullptr, nullptr, K_SKY},
    {R_SWITCH, "Child lock", nullptr, 0, 0, 0, 0, nullptr, nullptr, K_SKY},
    {R_SWITCH, "Auto off", "When the tank is empty", 1, 0, 0, 0, nullptr, nullptr, K_SKY},
    {R_SWITCH, "Dry after power off", nullptr, 1, 0, 0, 0, nullptr, nullptr, K_SKY},
  };
  Built b;
  settings_rows(g_sh->panes[1], rows, 7, 3, &b);
  h_mist = b.w[0]; h_night = b.w[1]; h_sw[0] = b.w[3]; h_sw[1] = b.w[4]; h_sw[2] = b.w[5]; h_sw[3] = b.w[6];
}
static void humid_step(int n) {
  const int ph = (n / 11) % 3;
  if (n % 11 == 0) click_tab(ph == 1 ? 1 : 0);
  if (ph != 1) {
    ui_slider_set(h_target, tri(n, 12, 30, 80));
    if (n % 3 == 0) ui_group_click(h_mode, (n / 3) % 3);
    if (n == 20) { sheet_status(g_sh, "Low water", true); sheet_icon_color(g_sh, K_CORAL); }
    if (n == 32) { sheet_status(g_sh, "Connected", false); sheet_icon_color(g_sh, K_SKY); }
  } else {
    if (n % 3 == 0) ui_group_click(h_night, (n / 3) % 3);
    if (n % 4 == 0) ui_group_click(h_mist, (n / 4) % 2);
    if (n % 2 == 0) set_sw(h_sw[(n / 2) % 4], (n / 2) % 3 != 0);
  }
}
void scene_sh_humidifier(lv_obj_t* root) { run_sheet(root, "humidifier", humid_setup, humid_step); }

// ---- air purifier ---------------------------------------------------------------------------------------------
static lv_obj_t *a_mode, *a_speed, *a_fan, *a_sw[2], *a_pm;
static void purifier_setup(lv_obj_t* root) {
  g_sh = sheet_new(root, "fan", K_MINT, "Core 400S purifier", nullptr, 0, nullptr);
  sheet_sub(g_sh, "On · Auto · Air quality good");
  lv_obj_t* p = g_sh->panes[0];
  static const Item modes[] = {{"Manual", nullptr, "hand"}, {"Auto", nullptr, "auto"}, {"Sleep", nullptr, "moon"}};
  GroupSpec m;
  m.x = 32; m.y = 16; m.w = 760; m.well = true; m.bh = 72; m.gx = 6; m.radius = 20; m.accent = K_MINT;
  a_mode = ui_group(p, modes, 3, 1, m, nullptr, nullptr);
  ui_label(p, "Fan speed", &tab5_inter_b_26, K_TEXT, 32, 118);
  static const Item sp[] = {{"1", "25%", nullptr}, {"2", "50%", nullptr}, {"3", "75%", nullptr}, {"4", "100%", nullptr}};
  GroupSpec s;
  s.x = 32; s.y = 156; s.w = 760; s.cols = 4; s.bh = 100; s.gx = 12; s.vertical = true; s.accent = K_MINT;
  a_speed = ui_group(p, sp, 4, 1, s, nullptr, nullptr);
  a_sw[0] = ui_switch_row(p, 32, 280, 372, "Child lock", nullptr, false, K_MINT, nullptr, nullptr);
  a_sw[1] = ui_switch_row(p, 420, 280, 372, "Display", nullptr, true, K_MINT, nullptr, nullptr);
  lv_obj_t* card = ui_box(p, 832, 16, 416, 240, K_SURF, 24);
  a_fan = ui_icon(card, "fan", 72, K_MINT, 24, 24);
  ui_anim_spin(a_fan, 1800);
  ui_label(card, "Air quality", &tab5_inter_m_22, K_DIM, 124, 22);
  ui_label(card, "Good", &tab5_inter_b_40, K_MINT, 124, 52);
  a_pm = ui_label(card, "7 µg/m³", &tab5_disp_b_56, K_TEXT, 24, 120);
  ui_label(card, "PM2.5", &tab5_inter_m_22, K_DIM, 24, 188);
  power_btn(p, 832, 280, 416, 84, true, K_MINT);
}
static void purifier_step(int n) {
  if (n % 3 == 0) ui_group_click(a_mode, (n / 3) % 3);
  if (n % 2 == 0) ui_group_click(a_speed, (n / 2) % 4);
  if (n % 4 == 0) set_sw(a_sw[(n / 4) % 2], (n / 4) % 3 != 0);
  lv_label_set_text_fmt(a_pm, "%d µg/m³", 5 + tri(n, 16, 0, 22));
}
void scene_sh_purifier(lv_obj_t* root) { run_sheet(root, "purifier", purifier_setup, purifier_step); }

// ---- robot vacuum ---------------------------------------------------------------------------------------------
static lv_obj_t *v_prog, *v_suction, *v_rooms, *v_clean, *v_status, *v_vol, *v_dnd, *v_mop;
static void vac_setup(lv_obj_t* root) {
  static const char* tabs[3] = {"Control", "Rooms", "Settings"};
  g_sh = sheet_new(root, "vac", K_VIOLET, "Qrevo S Pro", tabs, 3, nullptr);
  sheet_sub(g_sh, "Cleaning · Living room");
  lv_obj_t* p = g_sh->panes[0];
  v_status = ui_label(p, "Cleaning", &tab5_inter_b_40, K_TEXT, 32, 10);
  ui_label(p, "Living room · 18 min", &tab5_inter_m_26, K_DIM, 240, 20);
  lv_obj_t* bat = ui_box(p, 1040, 10, 208, 52, K_SURF, 26);
  ui_icon(bat, "battery", 32, K_MINT, 16, 10);
  ui_label(bat, "82%", &tab5_inter_b_26, K_TEXT, 62, 12);
  v_prog = ui_bar_row(p, 32, 76, 1216, "Progress", "35%", 35, K_VIOLET);
  ui_button(p, 32, 176, 292, 72, "Pause", "pause", true, K_VIOLET, nullptr, nullptr);
  ui_button(p, 340, 176, 292, 72, "Dock", "dock", false, K_VIOLET, nullptr, nullptr);
  ui_button(p, 648, 176, 292, 72, "Locate", "pin", false, K_VIOLET, nullptr, nullptr);
  ui_button(p, 956, 176, 292, 72, "Spot", "wave", false, K_VIOLET, nullptr, nullptr);
  static const Item su[] = {{"Quiet", nullptr, nullptr}, {"Balanced", nullptr, nullptr}, {"Turbo", nullptr, nullptr}, {"Max", nullptr, nullptr},
                            {"Max+", nullptr, nullptr},  {"Smart", nullptr, nullptr},    {"Custom", nullptr, nullptr}, {"Off", nullptr, nullptr}};
  GroupSpec s;
  s.x = 32; s.y = 268; s.w = 1216; s.cols = 4; s.bh = 54; s.gx = 12; s.gy = 10; s.accent = K_VIOLET; s.radius = 16;
  v_suction = ui_group(p, su, 8, 1, s, nullptr, nullptr);

  lv_obj_t* r = g_sh->panes[1];
  static const Item rooms[] = {{"Bedroom", "Bedroom", nullptr}, {"Bathroom", "Not linked", nullptr}, {"Bathroom1", "Not linked", nullptr},
                               {"Living room", "Living Room", nullptr}, {"Kitchen", "Kitchen", nullptr}, {"Corridor1", "Not linked", nullptr}};
  GroupSpec rs;
  rs.x = 32; rs.y = 16; rs.w = 1216; rs.cols = 3; rs.bh = 100; rs.gx = 14; rs.gy = 14; rs.multi = true; rs.accent = K_VIOLET; rs.radius = 22;
  v_rooms = ui_group(r, rooms, 6, -1, rs, nullptr, nullptr);
  const int unl[3] = {1, 2, 5};
  for (int i = 0; i < 3; i++) ui_group_enable(v_rooms, unl[i], false);
  v_clean = ui_button(r, 32, 262, 1216, 84, "Clean 0 rooms", "play", true, K_VIOLET, nullptr, nullptr);
  ui_label(r, "Rooms without a Home Assistant area can't be sent to the vacuum", &tab5_inter_m_22, K_DIM, 32, 358);

  lv_obj_t* s3 = g_sh->panes[2];
  ui_label(s3, "Mop mode", &tab5_inter_b_26, K_TEXT, 32, 10);
  static const Item mm[] = {{"Standard", nullptr, nullptr}, {"Deep", nullptr, nullptr}, {"Deep+", nullptr, nullptr}, {"Fast", nullptr, nullptr},
                            {"Smart", nullptr, nullptr},    {"Custom", nullptr, nullptr}};
  GroupSpec c;
  c.x = 32; c.y = 46; c.w = 592; c.bh = 56; c.bw = 150; c.scroll = true; c.accent = K_VIOLET; c.radius = 16; c.gx = 10;
  v_mop = ui_group(s3, mm, 6, 0, c, nullptr, nullptr);
  ui_label(s3, "Mop intensity", &tab5_inter_b_26, K_TEXT, 32, 126);
  static const Item mi[] = {{"Off", nullptr, nullptr}, {"Mild", nullptr, nullptr}, {"Moderate", nullptr, nullptr}, {"Intense", nullptr, nullptr},
                            {"Max", nullptr, nullptr}, {"Smart", nullptr, nullptr}, {"Custom", nullptr, nullptr}};
  c.y = 162;
  ui_group(s3, mi, 7, 2, c, nullptr, nullptr);
  ui_box(s3, 32, 240, 592, 96, K_SURF, 20);
  v_vol = lslider(s3, 54, 246, 548, "Volume", 0, 100, 60, K_VIOLET, nullptr, "%d%%");
  v_dnd = ui_switch_row(s3, 656, 16, 592, "Do not disturb", "22:00 to 08:00", true, K_VIOLET, nullptr, nullptr);
  ui_bar_row(s3, 656, 100, 592, "Main brush", "86%", 86, K_MINT);
  ui_bar_row(s3, 656, 194, 592, "Filter", "64%", 64, K_MINT);
  ui_bar_row(s3, 656, 288, 592, "Side brush", "41%", 41, K_AMBER);
}
static void vac_step(int n) {
  const int ph = (n / 10) % 3;
  if (n % 10 == 0) click_tab(ph);
  if (ph == 0) {
    const int pct = 35 + n * 2 % 60;
    lv_bar_set_value(v_prog, pct, LV_ANIM_OFF);
    lv_label_set_text_fmt(lv_obj_get_child(lv_obj_get_parent(v_prog), 1), "%d%%", pct);
    if (n % 2 == 0) ui_group_click(v_suction, (n / 2) % 8);
  } else if (ph == 1) {
    ui_group_click(v_rooms, (int[]){0, 3, 4}[n % 3]);
    int sel[6];
    const int k = ui_group_selected(v_rooms, sel, 6);
    ui_button_set(v_clean, k == 1 ? "Clean 1 room" : (k ? "Clean selected rooms" : "Clean 0 rooms"), nullptr, k > 0);
  } else {
    ui_slider_set(v_vol, tri(n, 10, 0, 100));
    if (n % 3 == 0) ui_group_click(v_mop, (n / 3) % 6);
    if (n % 4 == 0) set_sw(v_dnd, (n / 4) % 2);
    if (n % 5 == 0) lv_obj_scroll_by(v_mop, -60, 0, LV_ANIM_ON);
  }
}
void scene_sh_vacuum(lv_obj_t* root) { run_sheet(root, "vacuum", vac_setup, vac_step); }

// ---- media player (adaptive: feature flags decide which blocks exist) -----------------------------------------------
struct MediaCaps { bool seek, vol_slider, vol_step, source, shuffle; };
static MediaCaps m_caps;
static lv_obj_t *m_seek, *m_vol, *m_src, *m_play;
static void media_setup(lv_obj_t* root) {
  g_sh = sheet_new(root, m_caps.source ? "tv" : "speaker", K_SKY, m_caps.source ? "Living room TV" : "Soundwave", nullptr, 0, nullptr);
  sheet_sub(g_sh, m_caps.source ? "On · HDMI 1" : "Playing · Spotify");
  lv_obj_t* p = g_sh->panes[0];
  const int right = m_caps.source ? 940 : 1248;   // content width ends here
  lv_obj_t* art = ui_box(p, 32, 16, 200, 200, K_RAISE, 24);
  ui_icon(art, m_caps.source ? "tv" : "media", 40, K_SKY, 80, 80);
  ui_label(p, m_caps.source ? "Living room TV" : "Blue in Green", &tab5_inter_b_40, K_TEXT, 262, 16);
  ui_label(p, m_caps.source ? "HDMI 1" : "Miles Davis · Kind of Blue", &tab5_inter_m_26, K_DIM, 262, 68);
  int y = 112;
  if (m_caps.seek) {
    m_seek = ui_slider(p, 262, y, right - 262, 0, 100, 30, K_SKY, nullptr, nullptr, nullptr);
    ui_label(p, "1:48", &tab5_inter_m_22, K_DIM, 262, y + 44);
    lv_obj_t* tl = ui_label(p, "5:37", &tab5_inter_m_22, K_DIM, right - 80, y + 44);
    lv_obj_set_width(tl, 80);
    lv_obj_set_style_text_align(tl, LV_TEXT_ALIGN_RIGHT, 0);
    y += 84;
  }
  if (m_caps.seek || m_caps.shuffle) {
    ui_button(p, 262, y, 120, 72, "", "prev", false, K_SKY, nullptr, nullptr);
    m_play = ui_button(p, 398, y, 160, 72, "", "pause", true, K_SKY, nullptr, nullptr);
    ui_button(p, 574, y, 120, 72, "", "next", false, K_SKY, nullptr, nullptr);
    if (m_caps.shuffle) ui_button(p, 710, y, 120, 72, "", "shuffle", false, K_SKY, nullptr, nullptr);
    y += 92;
  }
  if (m_caps.vol_slider) {
    m_vol = lslider(p, 262, y, right - 262 - 100, "Volume", 0, 100, 40, K_SKY, nullptr, "%d%%");
    ui_button(p, right - 80, y + 6, 80, 64, "", "mute", false, K_SKY, nullptr, nullptr);
  } else if (m_caps.vol_step) {
    ui_label(p, "Volume", &tab5_inter_b_26, K_TEXT, 262, y + 22);
    ui_button(p, 400, y, 140, 72, "", "minus", false, K_SKY, nullptr, nullptr);
    ui_button(p, 556, y, 140, 72, "", "plus", false, K_SKY, nullptr, nullptr);
    ui_button(p, 712, y, 140, 72, "", "mute", false, K_SKY, nullptr, nullptr);
  }
  if (m_caps.source) {
    power_btn(p, 972, 16, 276, 98, true, K_SKY);
    static const Item src[] = {{"HDMI 1", nullptr, nullptr}, {"HDMI 2", nullptr, nullptr}, {"Netflix", nullptr, nullptr}, {"YouTube", nullptr, nullptr}};
    GroupSpec s;
    s.x = 972; s.y = 130; s.w = 276; s.cols = 1; s.bh = 60; s.gy = 8; s.accent = K_SKY;
    m_src = ui_group(p, src, 4, 0, s, nullptr, nullptr);
  }
}
static void media_step(int n) {
  if (m_caps.seek) ui_slider_set(m_seek, 30 + n % 60), lv_slider_set_value(m_seek, 30 + n % 60, LV_ANIM_OFF);
  if (m_caps.vol_slider) ui_slider_set(m_vol, tri(n, 12, 0, 100));
  if (m_caps.source && n % 3 == 0) ui_group_click(m_src, (n / 3) % 4);
  if (m_play && n % 6 == 0) ui_button_set(m_play, nullptr, (n / 6) % 2 ? "play" : "pause", true);
}
void scene_sh_media(lv_obj_t* root) { m_caps = {true, true, false, false, true}; m_play = nullptr; run_sheet(root, "media_full", media_setup, media_step); }
void scene_sh_tv(lv_obj_t* root) { m_caps = {false, false, true, true, false}; m_play = nullptr; run_sheet(root, "media_tv", media_setup, media_step); }

// ---- status sheet: door sensor and on/off plug share it ----------------------------------------------------------------
static bool d_plug;
static lv_obj_t *d_state, *d_icon, *d_sw, *d_card;
static void door_setup(lv_obj_t* root) {
  g_sh = sheet_new(root, d_plug ? "plug" : "door", d_plug ? K_AMBER : K_MINT, d_plug ? "Desk smart plug" : "Front door", nullptr, 0, nullptr);
  sheet_sub(g_sh, d_plug ? "Switch · On" : "Door sensor · Closed");
  lv_obj_t* p = g_sh->panes[0];
  d_card = ui_box(p, 32, 16, 600, 340, K_SURF, 28);
  d_icon = ui_icon(d_card, d_plug ? "plug" : "check", 72, d_plug ? K_AMBER : K_MINT, 40, 40);
  d_state = ui_label(d_card, d_plug ? "On" : "Closed", &tab5_inter_b_56, K_TEXT, 40, 140);
  ui_label(d_card, d_plug ? "Since 7:30 AM" : "Last opened 2 h ago", &tab5_inter_m_26, K_DIM, 40, 220);
  if (d_plug) {
    power_btn(p, 672, 16, 576, 120, true, K_AMBER);
    d_sw = ui_switch_row(p, 672, 160, 576, "Turn off at 11 PM", "Schedule from Home Assistant", false, K_AMBER, nullptr, nullptr);
  } else {
    ui_bar_row(p, 672, 16, 576, "Battery", "91%", 91, K_MINT);
    lv_obj_t* t = ui_box(p, 672, 116, 576, 72, K_SURF, 20);
    ui_label(t, "Tamper", &tab5_inter_b_26, K_TEXT, 22, 19);
    lv_obj_t* tv = ui_label(t, "Clear", &tab5_inter_b_26, K_MINT, 0, 19);
    lv_obj_set_width(tv, 200);
    lv_obj_set_style_text_align(tv, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_x(tv, 576 - 222);
    lv_obj_t* o = ui_box(p, 672, 204, 576, 72, K_SURF, 20);
    ui_label(o, "Opened today", &tab5_inter_b_26, K_TEXT, 22, 19);
    lv_obj_t* ov = ui_label(o, "3 times", &tab5_inter_b_26, K_TEXT, 0, 19);
    lv_obj_set_width(ov, 200);
    lv_obj_set_style_text_align(ov, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_x(ov, 576 - 222);
  }
}
static void door_step(int n) {
  const bool open = (n / 6) % 2;
  if (n % 6 == 0) {
    if (d_plug) {
      lv_label_set_text(d_state, open ? "Off" : "On");
      lv_obj_set_style_image_recolor(d_icon, open ? K_DIM : K_AMBER, 0);
      set_sw(d_sw, open);
    } else {
      lv_label_set_text(d_state, open ? "Open" : "Closed");
      ui_icon_set(d_icon, open ? "alert" : "check", 72);
      lv_obj_set_style_image_recolor(d_icon, open ? K_CORAL : K_MINT, 0);
      sheet_status(g_sh, open ? "Open" : "Connected", open);
    }
  }
}
void scene_sh_door(lv_obj_t* root) { d_plug = false; run_sheet(root, "door", door_setup, door_step); }
void scene_sh_plug(lv_obj_t* root) { d_plug = true; run_sheet(root, "plug", door_setup, door_step); }

// Open-animation variants, measured on the heaviest sheet.
void scene_sh_vac_slide(lv_obj_t* root) { ui_open_mode = 1; run_sheet(root, "vac_slide", vac_setup, vac_step); }
void scene_sh_vac_cut(lv_obj_t* root) { ui_open_mode = 2; run_sheet(root, "vac_cut", vac_setup, vac_step); }
