#include "sheets.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <stdio.h>

#include "capabilities.h"
#include "climate_view.h"
#include "thermo_range.h"
#include "light_view.h"
#include "lv_port.h"
#include "scenes.h"
#include "ui.h"
#include "applog.h"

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
static int g_npwr = 0;   // power buttons made by the current sheet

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
  LOGI("sheet", "%-12s %-6s %4u ms  fps=%5.1f  refresh avg=%6.2f max=%6.2f ms  area avg=%2u%%", g_name, phase, (unsigned)ms,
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
  if (g_step && now - g_t0 > 350) {
    if (g_tick == 29) {   // close the sheet the way a person would: alternate the close button and a tap on the scrim
      static int closes = 0;
      lv_obj_send_event((closes++ & 1) ? g_sh->scrim : g_sh->close, LV_EVENT_CLICKED, nullptr);
    }
    if (g_tick < 29) g_step(g_tick);
    g_tick++;
  }
}

// Runs setup (which fills g_sh), measures it, slides the sheet in and starts the driver.
static void run_sheet(lv_obj_t* root, const char* name, void (*setup)(lv_obj_t*), void (*step)(int)) {
  g_name = name;
  g_npwr = 0;
  const size_t hi0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL), hp0 = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  const uint32_t t0 = micros();
  ui_backdrop(root);
  setup(root);
  const uint32_t us = micros() - t0;
  const size_t hi1 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL), hp1 = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  LOGI("sheet", "%-12s build %6u us  objects=%d  heap internal %+d B  psram %+d B", name, (unsigned)us, ui_count(root),
       (int)hi1 - (int)hi0, (int)hp1 - (int)hp0);
  // touch-target audit: every clickable object, including hidden tabs, must be at least UI_MIN_TOUCH px both ways
  const int small = ui_audit(g_sh->sheet, UI_MIN_TOUCH, [](lv_obj_t* o, int w, int h) {
    LOGI("a11y", "%s: touch target %dx%d px at (%d,%d) is under %d px", g_name, w, h, (int)lv_obj_get_style_x(o, LV_PART_MAIN),
         (int)lv_obj_get_style_y(o, LV_PART_MAIN), UI_MIN_TOUCH);
  });
  LOGI("a11y", "%s: %s (%d targets under %d px)", g_name, small ? "FAIL" : "PASS", small, UI_MIN_TOUCH);
  sheet_open(g_sh);
  ui_open_mode = 1;   // back to the default (static scrim + 220 ms slide) after a variant scene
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

struct PwrCtx { lv_color_t accent; void (*changed)(bool); };
static PwrCtx g_pwr[4];
static void power_cb(lv_event_t* e) {
  PwrCtx* c = (PwrCtx*)lv_event_get_user_data(e);
  lv_obj_t* b = lv_event_get_target_obj(e);
  const bool on = !lv_obj_has_state(b, LV_STATE_CHECKED);
  if (on) lv_obj_add_state(b, LV_STATE_CHECKED); else lv_obj_remove_state(b, LV_STATE_CHECKED);
  ui_button_set(b, on ? "Turn off" : "Turn on", nullptr, on, c->accent);
  if (c->changed) c->changed(on);
}
static lv_obj_t* power_btn(lv_obj_t* p, int x, int y, int w, int h, bool on, lv_color_t c, void (*changed)(bool) = nullptr) {
  PwrCtx* ctx = &g_pwr[g_npwr++ % 4];
  *ctx = PwrCtx{c, changed};
  lv_obj_t* b = ui_button(p, x, y, w, h, on ? "Turn off" : "Turn on", "power", on, c, power_cb, ctx);
  if (on) lv_obj_add_state(b, LV_STATE_CHECKED);
  return b;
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
    int h = 80;
    lv_obj_t* o = nullptr;
    switch (r.k) {
      case R_SWITCH: o = ui_switch_row(pane, x, y[col], w, r.label, r.sub, r.a, r.color, nullptr, nullptr); break;
      case R_STEP: h = 88; stepper(pane, x, y[col], w, r.label, r.a, r.b, r.c, r.d, r.fmt); break;
      case R_SLIDER: {
        h = 100;
        ui_box(pane, x, y[col], w, h, K_SURF, 20);
        o = lslider(pane, x + 22, y[col] + 8, w - 44, r.label, r.b, r.c, r.a, r.color, nullptr, r.fmt);
        break;
      }
      case R_BAR: h = 84; o = ui_bar_row(pane, x, y[col], w, r.label, r.fmt, r.a, r.color); break;
      case R_SEG: {
        h = 88;
        ui_box(pane, x, y[col], w, h, K_SURF, 20);
        ui_label(pane, r.label, &tab5_inter_b_26, K_TEXT, x + 22, y[col] + 28);
        GroupSpec g;
        g.w = r.d * 112 + 12 - 6; g.x = x + w - 14 - g.w; g.y = y[col] + 2; g.bh = 72; g.bw = 106; g.gx = 6; g.well = true; g.radius = 16;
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
  g.x = 32; g.y = 232; g.w = 840; g.cols = 4; g.bh = 80;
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
// One dial, two setpoints in Auto. Heat and Cool show one handle; Auto shows two (target_temp_low and target_temp_high,
// at least GAP apart) and the middle of the dial becomes two selector chips that say which one the dial and the
// +/- buttons move. Two display-only arcs draw the bands (Heat: coral up to the handle, Cool: sky from the handle, Auto: both,
// with the quiet middle between them) under two knob-only arcs. Touch is handled here, not by lv_arc, so the nearest handle can
// be picked up.
//
// What the dial spans and what each handle may take come from the thermostat (the entity's min_temp / max_temp, and in Auto
// what was learned in Heat and Cool), cut to the panel's own 65 to 85: hacore::handle_range / dial_scale (thermo_range.h). The arcs
// all run 0 to 270 and hold an angle, so the scale can change (a mode change) while the handle glides to its new place.
//
// A mode change goes out alone. The dial then waits for the thermostat to report the new mode ("switching": it is locked and
// says the mode's name, not a number, because the target and the range of the new mode are not known yet) and only then
// can a setpoint be set, inside the limits that report brought. A number is shown only once the thermostat has reported it.
static const int T_GAP = 2;
static const int T_UNKNOWN = hacore::ClimateView::kUnknown;
static lv_obj_t *t_band, *t_band2, *t_klo, *t_khi, *t_hit, *t_val, *t_lead, *t_pair, *t_now, *t_mode, *t_fan, *t_slider, *t_sw[3];
static lv_obj_t *t_end_lo, *t_end_hi, *t_ring, *t_wdot, *t_bminus, *t_bplus;
static int t_lo = 72, t_hi = 74, t_cur = 73, t_m = 1, t_sel = 0, t_drag = 0;   // t_m: the mode the dial shows: 0 off, 1 heat, 2 cool, 3 auto
static bool t_start_auto = false;

// Live mode (see thermo_live_show): the same sheet, fed by Home Assistant and reporting the user's changes through hooks.
static ThermoHooks t_hk;
static bool t_live_on = false;
static lv_obj_t *t_in, *t_hum;
static int t_act = -1;                  // live: 0 idle, 1 heating, 2 cooling, 3 other, -1 unknown (hacore::shown_action). Demo derives it from the temperatures.
static uint32_t t_hold_until = 0;       // after a local edit HA's state does not overwrite the edit until this time or its echo
// A thermostat that has been asked for heat or cool and is not delivering it (hacore::unmet_demand), and since when. Shown as "Waiting to
// start" once it has lasted T_WAIT_AFTER_MS and until T_WAIT_UNTIL_MS: an HVAC protection delay (Sensi's A/C Protection, a compressor's
// minimum off time) looks like this, and an idle thermostat would otherwise read as a command that did nothing.
static hacore::LearnedLimits t_learned;                       // the limits last seen in Heat and in Cool
static int t_ent_min = T_UNKNOWN, t_ent_max = T_UNKNOWN;      // the entity's min_temp / max_temp for the mode the dial shows
static int t_switch = -1;               // a mode change has gone out and the thermostat has not reported it yet: the mode asked for, else -1
static bool t_sent = false;             // the pending edit has been sent (it is not waiting for the 700 ms of +/- taps)
static int t_unmet = 0;
static uint32_t t_unmet_since = 0;
static const uint32_t T_WAIT_AFTER_MS = 4000, T_WAIT_UNTIL_MS = 300000;
static bool t_dirty = false;            // a setpoint was changed locally and not yet sent
static lv_timer_t* t_commit_timer = nullptr;
// After the user changes something, what HA reports is ignored for this long or until it matches the edit. If it still
// differs when the time is up, the thermostat did not take the change: the sheet goes back to what HA says and says so.
// Real echoes took 0.4 to 2.5 s on a Sensi (a refusal 1.8 s); this is four times the slowest, because reverting just before a slow
// echo reads as a failure and then jumps. The echo time is logged ("[sheet] echo") to tune it.
static const uint32_t T_HOLD_MS = 10000;
// The thermostat's own hold is longer. A Sensi answers "accepted" at once and its cloud then reports the OLD state until the thermostat
// itself has taken the change: seen 2026-12-24, Cool to Heat then 76: Heat echoed in 0.4 s, 6 s later the state flipped back to Cool 71, and
// the furnace started 33 s after the setpoint with the state matching again. A 10 s hold reverted to Cool and said "did not apply" 22 s
// before it did. A refusal does not wait for this: HA reports it at once (thermo_live_rejected).
static const uint32_t T_HOLD_THERMO_MS = 60000;
static const uint32_t T_NOTE_MS = 5000;
static bool t_online = false;           // the session is live; until then the controls are under a veil
static bool t_waiting() {
  if (!t_live_on || !t_online || !t_unmet) return false;
  const uint32_t d = millis() - t_unmet_since;
  return d >= T_WAIT_AFTER_MS && d < T_WAIT_UNTIL_MS;
}
static bool t_pending = false;          // an edit has been made and HA has not yet shown it
static uint32_t t_edit_at = 0;
static lv_obj_t* t_veil = nullptr;
static lv_timer_t* t_tick_timer = nullptr;
static hacore::ClimateView t_last;      // the last state HA reported
static bool t_have_last = false;
static char t_note_text[48];
static uint32_t t_note_until = 0;
static void t_refresh();
static void t_edit() {
  if (!t_pending) t_edit_at = millis();
  t_pending = true;
  t_hold_until = millis() + T_HOLD_THERMO_MS;
}
// A line in the sub-title position, in coral, for a few seconds: what happened to the user's last action.
static void t_note(const char* text) {
  snprintf(t_note_text, sizeof t_note_text, "%s", text);
  t_note_until = millis() + T_NOTE_MS;
  LOGI("sheet", "note: %s", t_note_text);
  t_refresh();
}
static bool t_note_on() { return t_note_until && (int32_t)(t_note_until - millis()) > 0; }

static int t_hand() { return t_m == 3 ? t_sel : (t_m == 2 ? 1 : 0); }
static hacore::Range t_range(int h) { return hacore::handle_range(t_m, h, t_ent_min, t_ent_max, t_learned); }
// What the dial spans now, and the angle (0 to 270 degrees round the arc) of a setpoint on it.
static int t_s_lo = hacore::kPanelMin, t_s_hi = hacore::kPanelMax;
static int t_ang(int v) {
  const int span = LV_MAX(1, t_s_hi - t_s_lo);
  return LV_CLAMP(0, ((v - t_s_lo) * 270 + span / 2) / span, 270);
}
// While a mode change is on its way, or the thermostat is Off, the dial and the +/- buttons do nothing (live only: the demo has no thermostat to wait for).
static bool t_locked() { return t_live_on && (t_switch >= 0 || t_m == 0); }

static void t_set(int h, int v) {
  const hacore::Range r = t_range(h);
  if (t_live_on && (v < r.lo || v > r.hi) && !t_note_on()) {   // a drag past the end: say why the handle stops, and whose limit it is
    char text[48];
    if (v < r.lo) snprintf(text, sizeof text, r.lo_panel ? "Lowest allowed here is %d°" : "Thermostat's lowest is %d°", r.lo);
    else snprintf(text, sizeof text, r.hi_panel ? "Highest allowed here is %d°" : "Thermostat's highest is %d°", r.hi);
    t_note(text);
  }
  const hacore::Setpoints s = hacore::move_setpoint({t_lo, t_hi}, h, v, t_range(0), t_range(1), t_m == 3, T_GAP);
  t_lo = s.lo;
  t_hi = s.hi;
}

// ---- motion: the handle glides, the colour cross-fades, an unanswered command pulses a ring, an answer pops the handle ------------
// 220 ms glide and 200 ms colour fade, a 1.3 s ring while waiting, a 240 ms pop on the answer (docs/design/03-ux-spec.md, "Thermostat dial").
// The pulse is only an eye-catcher: the header line and the lead word ("Setting to", "Switching to") carry the meaning. With Reduced motion
// on, everything lands at once and the ring stays on, still.
static int t_a1 = 0, t_a2 = 270;                 // the angles the two handles are drawn at, mid-glide while they move
static int t_f1 = 0, t_f2 = 270, t_g1 = -1, t_g2 = -1;   // a glide's start and end (t_g1 is also the animation's variable)
static bool t_snap = true;                       // true while a finger drags the handle: it follows at once
struct TBand { lv_obj_t* arc; lv_color_t from, to, cur; bool init; };
static TBand t_bc[2];
static int t_ring_size = 28, t_ring_opa = 0;
static bool t_pulsing = false, t_popping = false;
static lv_obj_t* t_mp_btn = nullptr;             // the mode button that is pulsing

static void t_ring_place(int size, int opa) {
  t_ring_size = size;
  t_ring_opa = opa;
  const int a = (t_m == 3 && t_sel == 1) ? t_a2 : t_a1;
  const float th = (135 + a) * 0.0174533f;
  const int cx = 36 + 145 + (int)lroundf(134.0f * cosf(th)), cy = 4 + 145 + (int)lroundf(134.0f * sinf(th));
  lv_obj_set_size(t_ring, size, size);
  lv_obj_set_pos(t_ring, cx - size / 2, cy - size / 2);
  lv_obj_set_style_border_opa(t_ring, (lv_opa_t)opa, 0);
}
static void t_paint() {
  const bool aut = t_m == 3, off = t_m == 0;
  lv_arc_set_value(t_klo, t_a1);
  lv_arc_set_value(t_khi, t_a2);
  lv_obj_set_style_arc_opa(t_band, off ? LV_OPA_TRANSP : LV_OPA_COVER, LV_PART_INDICATOR);
  lv_obj_set_style_arc_opa(t_band2, aut ? LV_OPA_COVER : LV_OPA_TRANSP, LV_PART_INDICATOR);
  if (t_m == 2) lv_arc_set_angles(t_band, t_a1, 270); else lv_arc_set_angles(t_band, 0, t_a1);
  lv_arc_set_angles(t_band2, t_a2, 270);
  if (t_ring_opa) t_ring_place(t_ring_size, t_ring_opa);
}
static void t_glide_exec(void*, int32_t k) {
  t_a1 = t_f1 + (t_g1 - t_f1) * k / 1000;
  t_a2 = t_f2 + (t_g2 - t_f2) * k / 1000;
  t_paint();
}
static void t_go(int to1, int to2, bool glide) {
  if (to1 == t_g1 && to2 == t_g2) { if (!lv_anim_get(&t_g1, t_glide_exec)) t_paint(); return; }   // there already (the mode may still have changed which bands show), or on the way
  lv_anim_delete(&t_g1, t_glide_exec);
  t_f1 = t_a1; t_f2 = t_a2; t_g1 = to1; t_g2 = to2;
  if (!glide || !ui_motion_on() || (t_f1 == t_g1 && t_f2 == t_g2)) { t_a1 = to1; t_a2 = to2; t_paint(); return; }
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, &t_g1);
  lv_anim_set_exec_cb(&a, t_glide_exec);
  lv_anim_set_values(&a, 0, 1000);
  lv_anim_set_duration(&a, 220);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_start(&a);
}
static void t_band_exec(void* v, int32_t k) {
  TBand* b = (TBand*)v;
  b->cur = lv_color_mix(b->to, b->from, (lv_opa_t)k);
  lv_obj_set_style_arc_color(b->arc, b->cur, LV_PART_INDICATOR);
}
static void t_band_color(int i, lv_color_t to) {
  TBand* b = &t_bc[i];
  if (b->init && lv_color_eq(b->to, to)) return;
  lv_anim_delete(b, t_band_exec);
  const bool first = !b->init;
  b->from = first ? to : b->cur;
  b->to = to;
  b->init = true;
  if (first || !ui_motion_on()) { b->cur = to; lv_obj_set_style_arc_color(b->arc, to, LV_PART_INDICATOR); return; }
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, b);
  lv_anim_set_exec_cb(&a, t_band_exec);
  lv_anim_set_values(&a, 0, 255);
  lv_anim_set_duration(&a, 200);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_start(&a);
}
static void t_pulse_exec(void*, int32_t k) { t_ring_place(28 + k * 36 / 1000, 190 * (1000 - k) / 1000); }
static void t_pulse(bool on) {
  if (on == t_pulsing) return;
  t_pulsing = on;
  lv_anim_delete(&t_pulsing, t_pulse_exec);
  if (!on) { t_ring_place(28, 0); return; }
  if (!ui_motion_on()) { t_ring_place(48, 150); return; }   // Reduced motion: the ring stays on, still
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, &t_pulsing);
  lv_anim_set_exec_cb(&a, t_pulse_exec);
  lv_anim_set_values(&a, 0, 1000);
  lv_anim_set_duration(&a, 1300);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
  lv_anim_start(&a);
}
static void t_pop_exec(void* o, int32_t k) { lv_obj_set_style_pad_all((lv_obj_t*)o, k, LV_PART_KNOB); }
static void t_pop_done(lv_anim_t*) { t_popping = false; }
static void t_pop() {   // the answer arrived: the handle swells once and settles
  if (!ui_motion_on() || !t_klo) return;
  lv_obj_t* k = (t_m == 3 && t_sel == 1) ? t_khi : t_klo;
  const int base = (t_m == 3 && t_sel == (k == t_khi ? 1 : 0)) ? 5 : 2;
  t_popping = true;
  lv_anim_delete(k, t_pop_exec);
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, k);
  lv_anim_set_exec_cb(&a, t_pop_exec);
  lv_anim_set_values(&a, base, base + 9);
  lv_anim_set_duration(&a, 120);
  lv_anim_set_reverse_duration(&a, 120);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_set_completed_cb(&a, t_pop_done);
  lv_anim_start(&a);
}
static void t_breathe_exec(void*, int32_t k) { if (t_wdot) lv_obj_set_style_bg_opa(t_wdot, (lv_opa_t)k, 0); }
static bool t_breathing = false;
static void t_dot(bool on, lv_color_t col) {
  if (!t_wdot || !g_sh) return;
  lv_obj_set_style_bg_color(t_wdot, col, 0);
  lv_obj_set_style_pad_left(g_sh->sub, on ? 24 : 0, 0);
  if (on == t_breathing) return;
  t_breathing = on;
  lv_anim_delete(&t_breathing, t_breathe_exec);
  if (!on) { lv_obj_add_flag(t_wdot, LV_OBJ_FLAG_HIDDEN); return; }
  lv_obj_remove_flag(t_wdot, LV_OBJ_FLAG_HIDDEN);
  if (!ui_motion_on()) { lv_obj_set_style_bg_opa(t_wdot, LV_OPA_COVER, 0); return; }
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, &t_breathing);
  lv_anim_set_exec_cb(&a, t_breathe_exec);
  lv_anim_set_values(&a, 90, 255);
  lv_anim_set_duration(&a, 800);
  lv_anim_set_reverse_duration(&a, 800);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
  lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
  lv_anim_start(&a);
}
static void t_modepulse_exec(void* b, int32_t k) {   // the border breathes between its own colour and white
  lv_obj_set_style_border_color((lv_obj_t*)b, lv_color_mix(lv_color_white(), K_EDGE, (uint8_t)(k * 255 / 1000)), 0);
}
static void t_modepulse_end(lv_obj_t* b) {
  lv_obj_remove_local_style_prop(b, LV_STYLE_BORDER_COLOR, 0);
  lv_obj_remove_local_style_prop(b, LV_STYLE_BORDER_WIDTH, 0);
}
static void t_modepulse(int idx) {   // the mode button of a change that has not been answered; -1 stops it
  lv_obj_t* b = idx >= 0 ? lv_obj_get_child(t_mode, idx) : nullptr;
  if (b == t_mp_btn) return;
  if (t_mp_btn) { lv_anim_delete(t_mp_btn, t_modepulse_exec); t_modepulse_end(t_mp_btn); }
  t_mp_btn = b;
  if (!b) return;
  lv_obj_set_style_border_width(b, 4, 0);
  lv_obj_set_style_border_color(b, lv_color_white(), 0);
  if (!ui_motion_on()) return;   // Reduced motion: a still white border
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, b);
  lv_anim_set_exec_cb(&a, t_modepulse_exec);
  lv_anim_set_values(&a, 1000, 0);
  lv_anim_set_duration(&a, 650);
  lv_anim_set_reverse_duration(&a, 650);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
  lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
  lv_anim_start(&a);
}
static void t_motion_stop() {   // before the sheet's objects go
  lv_anim_delete(&t_g1, t_glide_exec);
  lv_anim_delete(&t_pulsing, t_pulse_exec);
  lv_anim_delete(&t_breathing, t_breathe_exec);
  lv_anim_delete(&t_bc[0], t_band_exec);
  lv_anim_delete(&t_bc[1], t_band_exec);
  if (t_klo) lv_anim_delete(t_klo, t_pop_exec);
  if (t_khi) lv_anim_delete(t_khi, t_pop_exec);
  if (t_mp_btn) lv_anim_delete(t_mp_btn, t_modepulse_exec);
  t_pulsing = t_breathing = t_popping = false;
  t_mp_btn = nullptr;
}

// The selected mode button wears the mode's colour, the same as the dial's: Heat coral, Cool sky, Auto the light neutral of the other selected
// controls (the dial has both colours in Auto), Off grey.
static lv_color_t t_mode_colour(int m) { return m == 0 ? K_DIM : m == 1 ? K_CORAL : m == 2 ? K_SKY : K_TEXT; }
static void t_mode_paint() { if (t_mode) ui_group_accent(t_mode, t_mode_colour(t_m)); }
static void t_refresh() {
  const bool aut = t_m == 3, off = t_m == 0, sw = t_switch >= 0;
  static const char* const kModeName[] = {"Off", "Heat", "Cool", "Auto"};
  static const char* const kLead[] = {"Thermostat", "Heat to", "Cool to", "Cool to"};
  {
    const hacore::Range s = hacore::dial_scale(t_m, t_ent_min, t_ent_max, t_learned, t_lo, t_hi);
    if (s.lo != t_s_lo || s.hi != t_s_hi) { t_s_lo = s.lo; t_s_hi = s.hi; LOGI("sheet", "dial range %d to %d", s.lo, s.hi); }
  }
  const int h = t_hand(), v = h ? t_hi : t_lo;
  const bool busy = t_pending || sw;
  // the bands: Heat and Auto's low side are coral, Cool and Auto's high side sky
  // While a mode change waits for the thermostat the dial is greyed: its range, handle and colour belong to the old mode and nothing on it can be set.
  const lv_color_t muted = lv_color_mix(K_DIM, K_SHEET, 100);   // text grey is brighter than the track; this one is only just above it
  t_band_color(0, off ? K_DIM : sw ? muted : t_m == 2 ? K_SKY : K_CORAL);
  t_band_color(1, sw ? muted : K_SKY);
  const int one = aut ? t_lo : v;
  t_go(one == T_UNKNOWN ? 0 : t_ang(one), t_hi == T_UNKNOWN ? 270 : t_ang(t_hi), !t_snap);
  lv_obj_set_style_opa(t_klo, one == T_UNKNOWN || off ? LV_OPA_TRANSP : sw ? 70 : LV_OPA_COVER, LV_PART_KNOB);
  lv_obj_set_style_opa(t_khi, t_hi == T_UNKNOWN ? LV_OPA_TRANSP : sw ? 70 : LV_OPA_COVER, LV_PART_KNOB);
  if (aut) lv_obj_remove_flag(t_khi, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(t_khi, LV_OBJ_FLAG_HIDDEN);
  lv_obj_set_style_border_width(t_klo, aut ? 6 : 0, LV_PART_KNOB);
  if (!t_popping) {
    lv_obj_set_style_pad_all(t_klo, aut && t_sel == 0 ? 5 : 2, LV_PART_KNOB);
    lv_obj_set_style_pad_all(t_khi, t_sel == 1 ? 5 : 2, LV_PART_KNOB);
  }
  // the middle of the dial: the number, or in Auto the two chips; while a mode change is on its way the mode's name
  const bool pair = aut && !sw;
  if (pair) { lv_obj_add_flag(t_val, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(t_lead, LV_OBJ_FLAG_HIDDEN); lv_obj_remove_flag(t_pair, LV_OBJ_FLAG_HIDDEN); }
  else { lv_obj_remove_flag(t_val, LV_OBJ_FLAG_HIDDEN); lv_obj_remove_flag(t_lead, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(t_pair, LV_OBJ_FLAG_HIDDEN); }
  if (sw) lv_label_set_text(t_val, kModeName[t_switch]);
  else if (off) lv_label_set_text(t_val, "Off");
  else if (v == T_UNKNOWN) lv_label_set_text(t_val, "--°");
  else lv_label_set_text_fmt(t_val, "%d°", v);
  lv_label_set_text(t_lead, sw ? "Switching to" : off ? kLead[0] : busy ? "Setting to" : kLead[t_m]);
  lv_obj_set_style_text_opa(t_val, busy ? 158 : LV_OPA_COVER, 0);   // 62%: not yet the thermostat's number
  lv_obj_set_style_opa(t_pair, busy ? 190 : LV_OPA_COVER, 0);
  if (aut) {
    if (t_lo == T_UNKNOWN) lv_label_set_text(lv_obj_get_child(lv_obj_get_child(t_pair, 0), 1), "--°");
    else lv_label_set_text_fmt(lv_obj_get_child(lv_obj_get_child(t_pair, 0), 1), "%d°", t_lo);   // children: [label, value]
    if (t_hi == T_UNKNOWN) lv_label_set_text(lv_obj_get_child(lv_obj_get_child(t_pair, 1), 1), "--°");
    else lv_label_set_text_fmt(lv_obj_get_child(lv_obj_get_child(t_pair, 1), 1), "%d°", t_hi);
    ui_group_set(t_pair, t_sel, true);
  }
  // the ends of the arc, so the scale is read and not guessed
  lv_label_set_text_fmt(t_end_lo, "%d", t_s_lo);
  lv_label_set_text_fmt(t_end_hi, "%d", t_s_hi);
  lv_obj_set_style_text_opa(t_end_lo, sw ? 90 : LV_OPA_COVER, 0);
  lv_obj_set_style_text_opa(t_end_hi, sw ? 90 : LV_OPA_COVER, 0);
  if (off) { lv_obj_add_flag(t_end_lo, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(t_end_hi, LV_OBJ_FLAG_HIDDEN); }
  else { lv_obj_remove_flag(t_end_lo, LV_OBJ_FLAG_HIDDEN); lv_obj_remove_flag(t_end_hi, LV_OBJ_FLAG_HIDDEN); }
  const bool lock = t_locked();
  lv_obj_set_style_opa(t_bminus, lock ? 115 : LV_OPA_COVER, 0);
  lv_obj_set_style_opa(t_bplus, lock ? 115 : LV_OPA_COVER, 0);

  static const char* const kAct[] = {"Idle", "Heating", "Cooling", "Fan"};
  const char* act = off ? "Off" : t_live_on ? (t_waiting() ? "Waiting to start" : t_act >= 0 && t_act < 4 ? kAct[t_act] : "")
                                           : (t_cur < t_lo && t_m != 2) ? "Heating" : (t_cur > t_hi && t_m != 1) ? "Cooling" : "Idle";
  // Inside the ring there are only about 170 px at this height (the ring's open bottom is 204 px between its end caps and the
  // rows above are 192 wide): "Now 71° · Cooling" ran over the ring's end (seen on the panel) and "Waiting to start" would not
  // fit at all. So the dial says only the room temperature; what the thermostat is doing is in the sub-title, which has the width.
  if (t_live_on && t_cur == T_UNKNOWN) lv_label_set_text(t_now, "No data yet");
  else if (t_live_on && !t_online) lv_label_set_text_fmt(t_now, "Last %d°", t_cur);
  else if (t_cur == T_UNKNOWN) lv_label_set_text(t_now, "Now --°");
  else lv_label_set_text_fmt(t_now, "Now %d°", t_cur);
  lv_obj_set_y(t_now, pair ? 252 : 204);   // in Auto it shares a baseline with the scale's end numbers

  // the ring pulses on the handle that is waiting for its answer, the mode button pulses while the mode is
  lv_obj_set_style_border_color(t_ring, sw ? (t_switch == 0 ? K_DIM : t_switch == 2 ? K_SKY : K_CORAL) : (aut ? (t_sel ? K_SKY : K_CORAL) : (off ? K_DIM : t_m == 2 ? K_SKY : K_CORAL)), 0);
  t_pulse(busy && t_online);
  t_modepulse(sw && t_online ? t_switch : -1);
  bool dot = false;
  lv_color_t dotc = K_TEXT;
  if (g_sh) {
    if (t_note_on()) {
      lv_label_set_text(g_sh->sub, t_note_text);
      lv_obj_set_style_text_color(g_sh->sub, K_CORAL, 0);
    } else if (sw) {
      lv_obj_set_style_text_color(g_sh->sub, K_TEXT, 0);
      sheet_sub(g_sh, "Switching to %s. Waiting for the thermostat", kModeName[t_switch]);
      dot = true;
    } else if (t_pending) {
      lv_obj_set_style_text_color(g_sh->sub, K_TEXT, 0);
      sheet_sub(g_sh, t_sent ? "Setting. Waiting for the thermostat" : "Setting. Not sent yet");
      dot = true;
    } else {
      lv_obj_set_style_text_color(g_sh->sub, K_DIM, 0);
      const bool known = aut ? (t_lo != T_UNKNOWN && t_hi != T_UNKNOWN) : v != T_UNKNOWN;
      if (off) sheet_sub(g_sh, "Thermostat is off. Choose a mode");
      else if (!known) sheet_sub(g_sh, "%s", *act ? act : "On");
      else if (aut) sheet_sub(g_sh, "%s · target %d to %d°F", *act ? act : "On", t_lo, t_hi);
      else sheet_sub(g_sh, "%s · target %d°F", *act ? act : "On", v);
      if (t_live_on && t_waiting() && !off) { dot = true; dotc = K_CORAL; }
    }
  }
  t_mode_paint();
  t_dot(dot, dotc);
}
static int t_nearest(int v) { return hacore::nearest_handle({t_lo, t_hi}, v) == hacore::Handle::Lo ? 0 : 1; }

// Logic checks for the setpoint rules, without touching any widget. Returns failures. (The rules themselves are tested on the host,
// test_climate; this runs them through the sheet's own state, with no thermostat limits known: the panel's 65 to 85.)
int sheets_selftest() {
  int f = 0;
  const int sm = t_m, sl = t_lo, sh = t_hi, se = t_ent_min, sx = t_ent_max;
  const hacore::LearnedLimits slearn = t_learned;
  t_ent_min = t_ent_max = T_UNKNOWN;
  t_learned = hacore::LearnedLimits{};
  struct C { int mode, lo, hi, which, v, expect_lo, expect_hi; const char* what; };
  const C cases[] = {
    {3, 72, 74, 0, 100, 83, 85, "auto: heat tops out at 85 and cool gives way"},   {3, 72, 74, 1, 0, 65, 67, "auto: cool floors at 65 and heat gives way"},
    {3, 72, 74, 0, 0, 65, 74, "auto: heat floors at 65"},                           {3, 72, 74, 1, 200, 72, 85, "auto: cool caps at 85"},
    {3, 60, 70, 0, 69, 69, 71, "auto: heat pushes cool 2 above"},                   {1, 72, 74, 0, 100, 85, 74, "heat: single target caps at 85"},
    {2, 72, 74, 1, 10, 72, 65, "cool: single target floors at 65"},
  };
  for (const C& c : cases) {
    t_m = c.mode; t_lo = c.lo; t_hi = c.hi;
    t_set(c.which, c.v);
    if (t_lo != c.expect_lo || t_hi != c.expect_hi) { f++; LOGE("check", "FAIL thermostat %s: got %d/%d want %d/%d", c.what, t_lo, t_hi, c.expect_lo, c.expect_hi); }
  }
  t_lo = 72; t_hi = 76;
  const int near[][2] = {{60, 0}, {73, 0}, {75, 1}, {74, 0}, {80, 1}};
  for (auto& n : near) if (t_nearest(n[0]) != n[1]) { f++; LOGE("check", "FAIL thermostat nearest handle for %d: got %d want %d", n[0], t_nearest(n[0]), n[1]); }
  t_m = sm; t_lo = sl; t_hi = sh; t_ent_min = se; t_ent_max = sx; t_learned = slearn;
  LOGI("check", "%s thermostat setpoint rules (gap %d, panel range %d to %d, nearest handle)", f ? "FAIL" : "PASS", T_GAP, hacore::kPanelMin, hacore::kPanelMax);
  return f;
}

// Sends the local setpoint edit to Home Assistant. A mode change is not sent from here: it goes out the moment it is tapped (t_mode_cb), alone,
// and the setpoint can only be edited once the thermostat has reported the mode. The panel does not wait for an answer; the state HA
// reports back is what the sheet ends up showing.
static void t_commit() {
  if (!t_live_on) return;
  if (t_commit_timer) { lv_timer_delete(t_commit_timer); t_commit_timer = nullptr; }
  if (!t_dirty || t_switch >= 0 || t_m == 0) return;
  if ((t_m != 2 && t_lo == T_UNKNOWN) || (t_m != 1 && t_hi == T_UNKNOWN)) { t_dirty = false; t_pending = false; return; }   // nothing the thermostat reported to build on
  t_edit();
  if (t_hk.setpoint) t_hk.setpoint(t_m, t_lo, t_hi);
  t_sent = true;
  t_dirty = false;
  t_refresh();
}
static void t_commit_cb(lv_timer_t*) { t_commit_timer = nullptr; t_commit(); }
static void t_commit_soon() {   // +/- taps: wait for the last one
  if (!t_live_on) return;
  t_dirty = true;
  t_sent = false;
  t_edit();
  t_refresh();   // at once: the header says "Not sent yet" and the number dims, not 0.7 s later
  if (t_commit_timer) { lv_timer_reset(t_commit_timer); return; }
  t_commit_timer = lv_timer_create(t_commit_cb, 700, nullptr);
  lv_timer_set_repeat_count(t_commit_timer, 1);
}

// A touch or drag at a dial value: pick the nearest handle on press (Auto), then move it.
static void t_locked_note() {   // a touch on a dial that cannot be set: say why, instead of a dead control
  if (t_switch >= 0 && !t_note_on()) {
    static const char* const kName[] = {"Off", "Heat", "Cool", "Auto"};
    char text[48];
    snprintf(text, sizeof text, "Switching to %s. Wait for the thermostat", kName[t_switch]);
    t_note(text);
  }
}
static void t_pick(int v, bool press) {
  if (t_locked()) { if (press) t_locked_note(); return; }
  if (press) {
    if (t_m == 0) { t_m = 1; ui_group_set(t_mode, 1, true); }   // demo only: live is locked while Off
    if (t_m == 3) t_sel = t_nearest(v);
    t_drag = t_hand();
  }
  t_set(t_drag, v);
  if (t_live_on) { t_dirty = true; t_sent = false; t_edit(); }
  t_snap = true;   // under a finger the handle follows at once
  t_refresh();
  t_snap = false;
}
static void t_touch(lv_event_t* e) {
  lv_indev_t* in = lv_indev_active();
  if (!in) return;
  lv_point_t pt;
  lv_indev_get_point(in, &pt);
  lv_area_t a;
  lv_obj_get_coords(t_hit, &a);
  const float dx = pt.x - (a.x1 + a.x2) / 2.0f, dy = pt.y - (a.y1 + a.y2) / 2.0f;
  if (dx * dx + dy * dy < 90.0f * 90.0f) return;   // the middle belongs to the chips
  float rel = fmodf(atan2f(dy, dx) * 57.29578f - 135.0f + 720.0f, 360.0f);
  if (rel > 270) rel = rel > 315 ? 0 : 270;
  t_pick(t_s_lo + (int)lroundf(rel / 270.0f * (t_s_hi - t_s_lo)), lv_event_get_code(e) == LV_EVENT_PRESSED);
}
static void t_release(lv_event_t*) { t_commit(); }   // the finger left the dial: send where it stopped
static void t_step_by(int d) {
  if (t_locked()) { t_locked_note(); return; }
  if (t_m == 0) { t_m = 1; ui_group_set(t_mode, 1, true); }   // demo only
  const int h = t_hand();
  if ((h ? t_hi : t_lo) == T_UNKNOWN) return;                 // nothing the thermostat reported to step from
  t_set(h, (h ? t_hi : t_lo) + d);
  if (t_live_on) t_commit_soon(); else t_refresh();   // live: commit_soon repaints with the edit marked pending
}
static void t_step(lv_event_t* e) { t_step_by((int)(intptr_t)lv_event_get_user_data(e)); }
// Live: the mode goes out now, alone, and the dial waits for the thermostat to report it. Demo: it simply changes.
static void t_mode_cb(int idx, bool, void*) {
  if (!t_live_on) { t_m = idx; t_refresh(); return; }
  if (t_switch >= 0) { ui_group_set(t_mode, t_switch, true); return; }   // one change at a time
  if (idx == t_m) { ui_group_set(t_mode, t_m, true); return; }
  t_switch = idx;
  t_dirty = false;
  if (t_commit_timer) { lv_timer_delete(t_commit_timer); t_commit_timer = nullptr; }
  t_edit();
  t_sent = true;
  if (t_hk.mode) t_hk.mode(idx);
  t_refresh();
}
static void t_fan_cb(int idx, bool, void*) { if (t_live_on) { t_edit(); if (t_hk.fan) t_hk.fan(idx); } }
static void t_sel_cb(int idx, bool, void*) { if (t_locked()) return; t_sel = idx; t_refresh(); }

// Does the sheet show what HA reports? Fields HA leaves out (the setpoint it does not use in this mode) are not compared.
// While a mode change is on its way only the mode counts: the new mode's target is the thermostat's to report.
static bool t_matches(const hacore::ClimateView& v) {
  if (t_switch >= 0) return v.mode == t_switch;
  if (v.mode != T_UNKNOWN && v.mode != t_m) return false;
  if (v.lo != T_UNKNOWN && v.lo != t_lo) return false;
  if (v.hi != T_UNKNOWN && v.hi != t_hi) return false;
  if (v.fan != T_UNKNOWN && v.fan != ui_group_sel(t_fan)) return false;
  return true;
}
// Make the controls show what HA reports. A setpoint outside the panel's range is shown as it is (the scale widens to hold it).
static void t_adopt(const hacore::ClimateView& v) {
  if (v.mode != T_UNKNOWN) { t_m = v.mode; t_ent_min = v.min_t; t_ent_max = v.max_t; ui_group_set(t_mode, t_m, true); }
  if (v.lo != T_UNKNOWN) t_lo = v.lo;
  if (v.hi != T_UNKNOWN) t_hi = v.hi;
  if (t_m == 3 && t_lo != T_UNKNOWN && t_hi != T_UNKNOWN && t_hi < t_lo + T_GAP) t_hi = t_lo + T_GAP;
  if (v.fan != T_UNKNOWN) ui_group_set(t_fan, v.fan, true);
}
// 4 times a second: end a note, and judge an edit whose time ran out without HA showing it.
static void t_tick(lv_timer_t*) {
  static bool was_waiting = false;
  if (t_waiting() != was_waiting) { was_waiting = !was_waiting; t_refresh(); }   // the wait starts and ends by the clock, not by a message
  if (t_note_until && !t_note_on()) { t_note_until = 0; t_refresh(); }
  if (t_pending && t_online && (int32_t)(t_hold_until - millis()) <= 0) {
    t_pending = false;
    t_sent = false;
    const bool was_switch = t_switch >= 0;
    if (t_have_last && !t_matches(t_last)) {
      LOGI("sheet", "%s not applied after %u ms: showing what the thermostat reports", was_switch ? "mode change" : "edit", (unsigned)(millis() - t_edit_at));
      t_switch = -1;
      t_adopt(t_last);
      t_note("Thermostat didn't apply that change. Try again");
    }
    t_switch = -1;
    t_refresh();
  }
}

static lv_obj_t* t_arc_make(lv_obj_t* p, bool knob_only) {
  lv_obj_t* a = lv_arc_create(p);
  lv_obj_set_size(a, 290, 290);
  lv_obj_set_pos(a, 36, 4);
  lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
  lv_arc_set_rotation(a, 135);
  lv_arc_set_bg_angles(a, 0, 270);
  lv_arc_set_range(a, 0, 270);   // an angle: the scale (what degrees it stands for) changes with the mode
  lv_obj_set_style_arc_width(a, 22, LV_PART_MAIN);
  lv_obj_set_style_arc_width(a, 22, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(a, K_RAISE, LV_PART_MAIN);
  lv_obj_set_style_bg_color(a, lv_color_white(), LV_PART_KNOB);
  lv_obj_set_style_bg_opa(a, LV_OPA_COVER, LV_PART_KNOB);
  lv_obj_set_style_pad_all(a, 2, LV_PART_KNOB);
  lv_obj_set_style_arc_rounded(a, true, LV_PART_MAIN);
  lv_obj_set_style_arc_rounded(a, true, LV_PART_INDICATOR);
  lv_obj_set_style_border_width(a, 0, LV_PART_KNOB);
  if (knob_only) {
    lv_obj_set_style_arc_opa(a, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(a, LV_OPA_TRANSP, LV_PART_INDICATOR);
  } else {
    lv_obj_set_style_opa(a, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_bg_opa(a, LV_OPA_TRANSP, LV_PART_KNOB);
  }
  return a;
}

// Header of a sheet that is the whole app: a larger status line with room for "Reconnecting…", a larger sub-title for
// notes, and no close button. The dot stays where the sheet frame puts it (x 966, right of the tab bar, which ends at 950)
// and the text starts right after it; the label runs to the right edge now that the close button is gone.
//
// A sheet opened over the home screen (not pinned) keeps its close button, so the status keeps the frame's 22 px font and
// the 184 px up to that button; the home screen's top bar shows the connection in 26 px above the sheet.
static bool live_pinned = true;
static int g_status_w = 270;
// A sheet opened over the home screen leaves the connection to the top ribbon and speaks up only when it is not live.
static void live_status(Sheet* s, const char* text, bool online) {
  sheet_status(s, text, !online);
  const bool hide = !live_pinned && online;
  if (hide) { lv_obj_add_flag(s->status, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(s->dot, LV_OBJ_FLAG_HIDDEN); }
  else { lv_obj_remove_flag(s->status, LV_OBJ_FLAG_HIDDEN); lv_obj_remove_flag(s->dot, LV_OBJ_FLAG_HIDDEN); }
}
static void live_header(Sheet* s) {
  g_status_w = live_pinned ? 270 : 184;
  if (live_pinned) lv_obj_set_style_text_font(s->status, &tab5_inter_m_26, 0);
  lv_obj_set_pos(s->status, 990, live_pinned ? 28 : 30);
  lv_obj_set_width(s->status, g_status_w);
  lv_obj_set_style_text_align(s->status, LV_TEXT_ALIGN_LEFT, 0);
  lv_obj_set_style_text_font(s->sub, &tab5_inter_m_26, 0);
  if (live_pinned) sheet_pin(s);
}

static void thermo_setup(lv_obj_t* root) {
  static const char* tabs[2] = {"Control", "Settings"};
  // Live: one tab. The Settings rows are the demo's; the thermostat's own switches need sibling entities, not wired yet.
  g_sh = sheet_new(root, "gauge", K_CORAL, "Thermostat", tabs, t_live_on ? 1 : 2, nullptr);
  lv_obj_update_layout(g_sh->sheet);
  t_wdot = ui_box(g_sh->sheet, lv_obj_get_x(g_sh->sub) + 2, lv_obj_get_y(g_sh->sub) + (lv_obj_get_height(g_sh->sub) - 12) / 2, 12, 12, K_TEXT, LV_RADIUS_CIRCLE);
  lv_obj_add_flag(t_wdot, LV_OBJ_FLAG_HIDDEN);
  // A number is shown only once the thermostat has reported it, so a live sheet starts with none (the demo has made-up ones).
  t_m = t_start_auto ? 3 : 1; t_lo = t_live_on ? T_UNKNOWN : 72; t_hi = t_live_on ? T_UNKNOWN : 74; t_sel = 0; t_cur = t_live_on ? T_UNKNOWN : 73; t_act = -1; t_unmet = 0; t_unmet_since = 0; t_hold_until = 0; t_dirty = false;
  t_learned = hacore::LearnedLimits{}; t_ent_min = t_ent_max = T_UNKNOWN; t_switch = -1; t_sent = false;
  t_pending = false; t_online = false; t_have_last = false; t_note_until = 0; t_veil = nullptr; t_tick_timer = nullptr; t_commit_timer = nullptr;
  t_s_lo = hacore::kPanelMin; t_s_hi = hacore::kPanelMax; t_a1 = 0; t_a2 = 270; t_g1 = t_g2 = -1; t_snap = true;
  t_pulsing = t_breathing = t_popping = false; t_mp_btn = nullptr; t_ring_opa = 0; t_ring_size = 28; t_klo = t_khi = nullptr;
  lv_obj_t* p = g_sh->panes[0];
  t_band = t_arc_make(p, false);
  lv_obj_set_style_bg_opa(t_band, LV_OPA_TRANSP, LV_PART_KNOB);
  t_band2 = t_arc_make(p, true);   // Auto's high side: an indicator only
  lv_obj_set_style_bg_opa(t_band2, LV_OPA_TRANSP, LV_PART_KNOB);
  t_bc[0] = TBand{t_band, K_CORAL, K_CORAL, K_CORAL, false};
  t_bc[1] = TBand{t_band2, K_SKY, K_SKY, K_SKY, false};
  lv_obj_t* lo = t_arc_make(p, true);  t_klo = lo;  lv_obj_set_style_border_color(lo, K_CORAL, LV_PART_KNOB);
  lv_obj_t* hi = t_arc_make(p, true);  t_khi = hi;  lv_obj_set_style_border_color(hi, K_SKY, LV_PART_KNOB);
  lv_obj_set_style_radius(hi, 8, LV_PART_KNOB);   // a rounded square, so heat and cool differ by shape and not only by colour
  t_ring = ui_box(p, 0, 0, 28, 28, K_SHEET, LV_RADIUS_CIRCLE);   // the ring that pulses on the handle while its command is unanswered
  lv_obj_set_style_bg_opa(t_ring, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(t_ring, 4, 0);
  lv_obj_set_style_border_opa(t_ring, LV_OPA_TRANSP, 0);
  lv_obj_remove_flag(t_ring, LV_OBJ_FLAG_CLICKABLE);
  t_hit = ui_box(p, 36, 4, 290, 290, K_BG, LV_RADIUS_CIRCLE);
  lv_obj_set_style_bg_opa(t_hit, LV_OPA_TRANSP, 0);
  lv_obj_add_flag(t_hit, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(t_hit, t_touch, LV_EVENT_PRESSED, nullptr);
  lv_obj_add_event_cb(t_hit, t_touch, LV_EVENT_PRESSING, nullptr);
  lv_obj_add_event_cb(t_hit, t_release, LV_EVENT_RELEASED, nullptr);
  lv_obj_add_event_cb(t_hit, t_release, LV_EVENT_PRESS_LOST, nullptr);
  t_lead = ui_label(p, "Heat to", &tab5_inter_m_26, K_DIM, 36, 80);
  lv_obj_set_width(t_lead, 290);
  lv_obj_set_style_text_align(t_lead, LV_TEXT_ALIGN_CENTER, 0);
  t_val = ui_label(p, "72°", &tab5_inter_b_56, K_TEXT, 36, 112);
  lv_obj_set_width(t_val, 290);
  lv_obj_set_style_text_align(t_val, LV_TEXT_ALIGN_CENTER, 0);
  static const Item pair[] = {{"72°", "Heat", nullptr}, {"74°", "Cool", nullptr}};
  GroupSpec ps;
  // Two stacked rows inside the dial: label left, value right. They must clear the ring, whose inner radius is 123 px.
  // A 72 px row keeps the touch floor, so the rows are 192 wide: the rounded corner (radius 20) then reaches
  // sqrt((96-20)^2 + (76-20)^2) + 20 = 114 px from the centre, 9 px inside the ring. At 216 wide it reached 124 and
  // covered the ring (seen on the panel).
  ps.x = 85; ps.y = 73; ps.w = 192; ps.cols = 1; ps.bh = 72; ps.gy = 8; ps.font = &tab5_inter_b_40; ps.accent = K_TEXT; ps.on_fg = K_DARK; ps.radius = 20;
  ps.sub_first = true; ps.spread = true;
  t_pair = ui_group(p, pair, 2, 0, ps, t_sel_cb, nullptr);
  t_now = ui_label(p, "", &tab5_inter_m_26, K_DIM, 36, 204);
  lv_obj_set_width(t_now, 290);
  lv_obj_set_style_text_align(t_now, LV_TEXT_ALIGN_CENTER, 0);
  t_end_lo = ui_label(p, "", &tab5_inter_m_22, K_DIM, 36 + 20, 4 + 252);   // the two ends of the scale
  t_end_hi = ui_label(p, "", &tab5_inter_m_22, K_DIM, 36 + 210, 4 + 252);
  for (lv_obj_t* l : {t_end_lo, t_end_hi}) { lv_obj_set_width(l, 60); lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0); }
  t_bminus = ui_button(p, 36, 300, 138, 80, "", "minus", false, K_CORAL, t_step, (void*)(intptr_t)-1);
  t_bplus = ui_button(p, 188, 300, 138, 80, "", "plus", false, K_CORAL, t_step, (void*)(intptr_t)1);

  static const Item modes[] = {{"Off", nullptr, "power"}, {"Heat", nullptr, "flame"}, {"Cool", nullptr, "snow"}, {"Auto", nullptr, "auto"}};
  GroupSpec m;
  m.x = 380; m.y = 16; m.w = 868; m.cols = 4; m.bh = 120; m.gx = 12; m.vertical = true; m.radius = 24; m.accent = K_CORAL; m.font = &tab5_inter_b_26;
  t_mode = ui_group(p, modes, 4, t_m, m, t_mode_cb, nullptr);

  ui_label(p, "Fan", &tab5_inter_b_26, K_TEXT, 380, 181);
  static const Item fan[] = {{"Auto", nullptr, nullptr}, {"On", nullptr, nullptr}, {"Circulate", nullptr, nullptr}};
  GroupSpec f;
  f.x = 480; f.y = 148; f.w = 768; f.bh = 88; f.font = &tab5_inter_b_26; f.well = true; f.gx = 6; f.radius = 17; f.accent = K_TEXT; f.on_fg = K_DARK; f.off_fg = K_DIM;
  t_fan = ui_group(p, fan, 3, 0, f, t_live_on ? t_fan_cb : nullptr, nullptr);

  // The cards sit on the same 12 px grid as the rows above (mode buttons 12 apart, 12 to the Fan row, 12 to the cards), each as wide as two
  // mode buttons and the gap between them, and end level with the +/- buttons (380).
  lv_obj_t* c1 = ui_box(p, 380, 260, 428, 120, K_SURF, 22);
  ui_label(c1, "Indoor", &tab5_inter_m_26, K_DIM, 24, 9);
  t_in = ui_label(c1, t_live_on ? "--" : "71°F", &tab5_disp_b_56, K_TEXT, 24, 47);
  lv_obj_t* c2 = ui_box(p, 820, 260, 428, 120, K_SURF, 22);
  ui_label(c2, "Humidity", &tab5_inter_m_26, K_DIM, 24, 9);
  t_hum = ui_label(c2, t_live_on ? "--" : "44%", &tab5_disp_b_56, K_TEXT, 24, 47);

  if (t_live_on) {
    live_header(g_sh);
    // The veil: while the session is not live it dims the controls and readings and says why a tap did nothing.
    t_veil = ui_box(p, 0, 0, 1280, 392, K_SHEET, 0);
    lv_obj_set_style_bg_opa(t_veil, 140, 0);
    lv_obj_add_flag(t_veil, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(t_veil, [](lv_event_t*) { t_note("Not sent: no connection"); }, LV_EVENT_CLICKED, nullptr);
    ui_on_blocked = [](lv_obj_t*, int) { t_note("Not available on this thermostat"); };
    t_tick_timer = lv_timer_create(t_tick, 250, nullptr);
    t_refresh();
    t_snap = false;
    return;
  }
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
  t_refresh();
  t_snap = false;
}

static void thermo_step(int n) {
  const int ph = (n / 10) % 3;
  if (n % 10 == 0) click_tab(ph == 1 ? 1 : 0);
  if (ph != 1) {
    const int k = n % 10;
    if (t_start_auto) {
      // Auto only: alternate the two handles, each picked up where it is and dragged back and forth
      if (n % 2 == 0) ui_group_click(t_pair, (n / 2) % 2);
      const int h = t_sel;
      const int centre = h ? t_hi : t_lo;
      t_pick(LV_CLAMP(t_s_lo, centre + tri(n, 8, -3, 3), t_s_hi), true);
      t_pick(LV_CLAMP(t_s_lo, centre + tri(n + 1, 8, -4, 4), t_s_hi), false);
    } else {
      // Heat, then Cool, then Auto with both handles, so the three looks are all exercised
      if (k == 0 || k == 3 || k == 5) ui_group_click(t_mode, k == 0 ? 1 : k == 3 ? 2 : 3);
      if (t_m == 3) {
        if (k >= 5 && k % 2 == 1) ui_group_click(t_pair, (k / 2) % 2);
        t_pick(tri(n, 12, 62, 84), true);
      } else {
        t_pick(tri(n, 14, 62, 86), true);
      }
    }
    if (n % 3 == 0) ui_group_click(t_fan, (n / 3) % 3);
  } else {
    ui_slider_set(t_slider, tri(n, 10, 10, 100));
    if (n % 3 == 0) set_sw(t_sw[n / 3 % 3], (n / 3) % 2);
    if (n % 2 == 0) g_steps[n % 4 < 2 ? 0 : 1].v += (n % 8 < 4 ? 1 : -1), step_show(&g_steps[n % 4 < 2 ? 0 : 1]);
  }
}
void scene_sh_thermostat(lv_obj_t* root) { t_start_auto = false; run_sheet(root, "thermostat", thermo_setup, thermo_step); }
void scene_sh_thermo_auto(lv_obj_t* root) { t_start_auto = true; run_sheet(root, "thermo_auto", thermo_setup, thermo_step); }

// ---- thermostat, live ---------------------------------------------------------------------------------------
// ---- opening and closing a live sheet over another screen ---------------------------------------------------------
static int g_live_kind = 0;                  // 0 none, 1 thermostat, 2 lamp, 3 media player, 4 control sheet (humidifier, purifier, vacuum)
static void media_cleanup();
static void ctl_cleanup();
static void (*g_closed_cb)() = nullptr;
void live_sheet_on_closed(void (*cb)()) { g_closed_cb = cb; }
bool live_sheet_open() { return g_live_kind != 0; }
void live_sheet_close() { if (g_live_kind != 0 && g_sh && !g_sh->closed) sheet_close(g_sh); }

static void live_closed(Sheet*);

void thermo_live_show(lv_obj_t* root, const char* name, const ThermoHooks& hooks, bool pinned) {
  live_pinned = pinned;
  t_hk = hooks;
  t_live_on = true;
  t_start_auto = false;
  thermo_setup(root);
  lv_label_set_text(g_sh->name, name);
  g_live_kind = 1;
  if (!pinned) g_sh->on_closed = live_closed;
  thermo_live_status("Connecting…", false);
  sheet_open(g_sh);
}

void thermo_live_status(const char* text, bool online) {
  if (!g_sh || !t_live_on) return;
  if (online != t_online) {
    t_online = online;
    if (online) lv_obj_add_flag(t_veil, LV_OBJ_FLAG_HIDDEN);
    else {
      lv_obj_remove_flag(t_veil, LV_OBJ_FLAG_HIDDEN);
      // An edit that was not sent is gone: show what the thermostat last reported, not the edit.
      t_pending = false; t_dirty = false; t_sent = false; t_switch = -1; t_hold_until = 0;
      if (t_commit_timer) { lv_timer_delete(t_commit_timer); t_commit_timer = nullptr; }
      if (t_have_last) t_adopt(t_last);
    }
  }
  live_status(g_sh, text ? text : "Connected", online);
  t_refresh();
}

#ifdef LIVE_SELFTEST
// Stand-ins for touches, so the paths a finger takes can be run without one.
void thermo_live_simulate(int what) {
  if (!g_sh || !t_live_on) return;
  if (what == 0) lv_obj_send_event(t_veil, LV_EVENT_CLICKED, nullptr);               // a tap on the veil
  else if (what == 1) t_step_by(1);                                                   // the + button
  else if (what == 2) { if (ui_on_blocked) ui_on_blocked(t_mode, 0); }                // a tap on an unavailable chip
}
#endif

#if defined(THERMO_SELFTEST) || defined(THERMO_SHOTS)
// ---- the thermostat sheet driven by a script: fake states in, recording hooks out. Nothing reaches Home Assistant or a thermostat. ----
// Runs in real time (about 2 minutes: the 60 s hold is part of it) with the sheet on screen, so the animations run too.
static struct { int n_mode, n_sp, n_fan; int mode[8]; int sp[8][3]; } T_rec;
static void tr_mode(int m) { if (T_rec.n_mode < 8) T_rec.mode[T_rec.n_mode] = m; T_rec.n_mode++; }
static void tr_sp(int m, int lo, int hi) { if (T_rec.n_sp < 8) { T_rec.sp[T_rec.n_sp][0] = m; T_rec.sp[T_rec.n_sp][1] = lo; T_rec.sp[T_rec.n_sp][2] = hi; } T_rec.n_sp++; }
static void tr_fan(int) { T_rec.n_fan++; }
static void tr_pump(uint32_t ms) { const uint32_t t = millis(); while (millis() - t < ms) { lv_timer_handler(); delay(5); } }
static hacore::ClimateView tr_view(int mode, int lo, int hi, int cur, int act, int mn, int mx) {
  hacore::ClimateView v;
  v.mode = mode; v.lo = lo; v.hi = hi; v.cur = cur; v.humidity = 40; v.action = act; v.fan = 0; v.min_t = mn; v.max_t = mx;
  return v;
}
static const char* tr_sub() { return lv_label_get_text(g_sh->sub); }
static const char* tr_val() { return lv_label_get_text(t_val); }

#endif
#ifdef THERMO_SELFTEST
int thermo_live_selftest() {
  int f = 0;
  auto ck = [&](bool ok, const char* what) { if (!ok) { f++; LOGE("check", "FAIL thermostat live: %s (sub '%s', value '%s')", what, g_sh ? tr_sub() : "-", g_sh ? tr_val() : "-"); } };
  const ThermoHooks hk = {tr_mode, tr_sp, tr_fan};
  lv_obj_t* root = lv_obj_create(lv_screen_active());
  lv_obj_remove_style_all(root);
  lv_obj_set_size(root, 1280, 720);
  lv_obj_set_style_bg_color(root, lv_color_hex(0x0D1017), 0);
  lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
  lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
  t_learned = hacore::LearnedLimits{};
  memset(&T_rec, 0, sizeof T_rec);
  thermo_live_show(root, "Thermostat", hk, false);
  thermo_live_status("Connected", true);
  tr_pump(400);

  // 0. Layout the pixels showed to be off: the Fan pills sit centred in their well, the cards are 12 px under it and level with +/-.
  {
    lv_obj_update_layout(t_fan);
    lv_obj_t *a = lv_obj_get_child(t_fan, 0), *z = lv_obj_get_child(t_fan, 2);
    const int cw = lv_obj_get_content_width(t_fan), chh = lv_obj_get_content_height(t_fan);
    ck(lv_obj_get_x(a) == cw - (lv_obj_get_x(z) + lv_obj_get_width(z)), "Fan pills have the same inset left and right");
    ck(lv_obj_get_y(a) == chh - (lv_obj_get_y(a) + lv_obj_get_height(a)), "Fan pills have the same inset above and below");
    lv_obj_t* card = lv_obj_get_parent(t_in);
    lv_area_t fa, ca, ba;
    lv_obj_get_coords(t_fan, &fa); lv_obj_get_coords(card, &ca); lv_obj_get_coords(t_bplus, &ba);
    ck(ca.y1 - fa.y2 - 1 == 12, "the cards are 12 px under the Fan row");
    ck(ca.y2 == ba.y2, "the cards end level with the +/- buttons");
  }

  // 1. Nothing the thermostat has reported yet: no number, nothing to send.
  ck(!strcmp(tr_val(), "--°"), "no number before the thermostat reports");
  t_step_by(1);
  tr_pump(1000);
  ck(T_rec.n_sp == 0, "no setpoint sent without a reported one");

  // 2. Cool, the thermostat's limits 65 to 99: the dial shows 65 to 85 (the panel's cap) and the thermostat's number.
  thermo_live_apply(tr_view(2, hacore::ClimateView::kUnknown, 71, 70, 0, 65, 99));
  tr_pump(300);
  ck(!strcmp(tr_val(), "71°"), "Cool shows the reported target");
  ck(t_s_lo == 65 && t_s_hi == 85, "Cool scale is 65 to 85");
  ck(!strncmp(tr_sub(), "Idle", 4), "Cool idle reads Idle");
  auto sel = [&](int m, lv_color_t c) { return lv_color_eq(lv_obj_get_style_bg_color(lv_obj_get_child(t_mode, m), LV_PART_MAIN), c); };
  ck(sel(2, K_SKY), "the selected Cool button is sky, like its arc");

  // 3. A + tap: it says it is not sent yet, goes out after 0.7 s, waits for the echo, and the echo settles it.
  t_step_by(1);
  tr_pump(150);
  ck(!strcmp(tr_sub(), "Setting. Not sent yet") && T_rec.n_sp == 0, "a tap is not sent at once");
  tr_pump(900);
  ck(T_rec.n_sp == 1 && T_rec.sp[0][0] == 2 && T_rec.sp[0][2] == 72, "one Cool setpoint of 72 went out");
  ck(!strcmp(tr_sub(), "Setting. Waiting for the thermostat"), "sent, waiting for the thermostat");
  thermo_live_apply(tr_view(2, hacore::ClimateView::kUnknown, 72, 70, 0, 65, 99));
  tr_pump(400);
  ck(!t_pending && !strncmp(tr_sub(), "Idle", 4), "the echo settles the edit");

  // 4. A drag past the end stops at 85 and says whose limit it is.
  t_set(1, 200);
  ck(t_hi == 85 && !strcmp(tr_sub(), "Highest allowed here is 85°"), "Cool stops at the panel's 85 and says so");
  thermo_live_apply(tr_view(2, hacore::ClimateView::kUnknown, 72, 70, 0, 65, 99));   // put the dial back; this edit was never made
  tr_pump(6000);   // the note ends

  // 5. A mode change goes out alone, the dial locks and names the mode, and no setpoint can go out until the thermostat has reported it.
  const int sp0 = T_rec.n_sp;
  t_mode_cb(1, true, nullptr);
  tr_pump(200);
  ck(T_rec.n_mode == 1 && T_rec.mode[0] == 1, "the mode went out");
  ck(!strcmp(tr_val(), "Heat") && !strcmp(lv_label_get_text(t_lead), "Switching to"), "the dial names the mode while switching");
  ck(!strcmp(tr_sub(), "Switching to Heat. Waiting for the thermostat"), "header says the mode change is waiting");
  ck(t_ring_opa > 0 && lv_anim_get(&t_pulsing, t_pulse_exec), "the ring pulses while the mode change is unanswered");
  ck(t_wdot && !lv_obj_has_flag(t_wdot, LV_OBJ_FLAG_HIDDEN) && lv_obj_get_style_pad_left(g_sh->sub, LV_PART_MAIN) == 24, "the waiting dot is shown and the text makes room for it");
  ck(lv_obj_get_style_opa(t_klo, LV_PART_KNOB) < 100 && lv_obj_get_style_text_opa(t_end_lo, LV_PART_MAIN) < 100, "the dial is greyed while the mode change waits");
  t_step_by(1);
  ck(!strcmp(tr_sub(), "Switching to Heat. Wait for the thermostat"), "a tap while switching says why nothing happened");
  t_pick(80, true);
  tr_pump(1000);
  ck(T_rec.n_sp == sp0, "no setpoint goes out while the mode change is unanswered");
  thermo_live_apply(tr_view(1, 68, hacore::ClimateView::kUnknown, 70, 0, 45, 80));
  tr_pump(400);
  ck(!strcmp(tr_val(), "68°") && t_switch < 0, "Heat shows the thermostat's number after its echo");
  ck(lv_obj_get_style_opa(t_klo, LV_PART_KNOB) == LV_OPA_COVER && lv_obj_get_style_text_opa(t_end_lo, LV_PART_MAIN) == LV_OPA_COVER, "the dial is back in colour after the echo");
  ck(t_s_lo == 65 && t_s_hi == 80, "Heat scale is 65 to the thermostat's 80");
  ck(sel(1, K_CORAL), "the selected Heat button is coral");
  ck(T_rec.n_sp == sp0, "the mode echo sent no setpoint");

  // 6. An action left over from the previous mode reads Idle.
  thermo_live_apply(tr_view(1, 68, hacore::ClimateView::kUnknown, 70, 2, 45, 80));
  tr_pump(200);
  ck(!strncmp(tr_sub(), "Idle", 4), "Cooling while in Heat reads Idle");

  // 7. Auto: each handle keeps what was learned in Heat (max 80) and Cool (min 65), and the other handle gives way.
  t_mode_cb(3, true, nullptr);
  thermo_live_apply(tr_view(3, 70, 74, 70, 0, 45, 99));
  tr_pump(400);
  ck(t_range(0).hi == 80 && t_range(1).lo == 65 && t_range(1).hi == 85, "Auto handle ranges come from what was learned");
  ck(sel(3, K_TEXT), "the selected Auto button is the light neutral");
  t_set(0, 79);
  ck(t_lo == 79 && t_hi == 81, "the cool handle gives way to keep the 2 degree gap");
  thermo_live_apply(tr_view(3, 70, 74, 70, 0, 45, 99));
  ck(t_lo == 70 && t_hi == 74, "an unsent edit gives way to the thermostat's numbers");

  // 7b. What a Sensi did on 2026-12-24: Heat echoes at once, then the cloud flips back to the old state while the thermostat takes the change,
  // and the state matches the edit again 30 s later. The sheet must keep showing the edit, say nothing failed, and settle when it matches.
  t_mode_cb(1, true, nullptr);
  thermo_live_apply(tr_view(1, 74, hacore::ClimateView::kUnknown, 70, 0, 45, 85));
  tr_pump(300);
  t_step_by(1);
  t_step_by(1);
  tr_pump(1000);
  ck(T_rec.n_sp > 0 && T_rec.sp[(T_rec.n_sp - 1) % 8][0] == 1 && T_rec.sp[(T_rec.n_sp - 1) % 8][1] == 76, "Heat 76 went out");
  thermo_live_apply(tr_view(2, hacore::ClimateView::kUnknown, 71, 70, 0, 65, 99));   // the stale state
  tr_pump(500);
  ck(t_pending && !strcmp(tr_val(), "76°") && !strcmp(tr_sub(), "Setting. Waiting for the thermostat"), "a flip back to the old mode does not undo the edit");
  tr_pump(20000);
  ck(t_pending && !t_note_on(), "20 s on it is still waiting, with no failure note");
  thermo_live_apply(tr_view(1, 76, hacore::ClimateView::kUnknown, 70, 1, 45, 85));
  tr_pump(400);
  ck(!t_pending && !t_note_on() && !strncmp(tr_sub(), "Heating", 7), "the thermostat's late answer settles it as Heating");
  t_mode_cb(3, true, nullptr);
  thermo_live_apply(tr_view(3, 70, 74, 70, 0, 45, 99));
  tr_pump(400);

  // 8. An edit the thermostat never shows reverts after the 60 s hold, with a note.
  const int sp1 = T_rec.n_sp;
  const uint32_t t0 = millis();
  t_step_by(1);
  tr_pump(1000);
  ck(T_rec.n_sp == sp1 + 1 && T_rec.sp[(sp1) % 8][0] == 3 && T_rec.sp[sp1 % 8][1] == 71, "the Auto edit went out as 71 to 74");
  while (t_pending && millis() - t0 < 64000) tr_pump(100);
  const uint32_t held = millis() - t0;
  ck(held > 59500 && held < 61500, "the hold lasts about 60 s");
  ck(!t_pending && t_lo == 70 && !strcmp(tr_sub(), "Thermostat didn't apply that change. Try again"), "it reverts and says so");
  LOGI("check", "thermostat live: unanswered edit reverted after %u ms", (unsigned)held);
  tr_pump(5500);

  // 9. A refusal reverts at once.
  t_step_by(1);
  tr_pump(1000);
  thermo_live_rejected("service_validation_error");
  ck(!t_pending && t_lo == 70 && !strcmp(tr_sub(), "Thermostat won't take that value. Try another"), "a refusal reverts at once");
  tr_pump(5500);

  // 10. Off: no number, and the dial does nothing.
  thermo_live_apply(tr_view(0, hacore::ClimateView::kUnknown, hacore::ClimateView::kUnknown, 70, 0, 45, 99));
  tr_pump(300);
  const int sp2 = T_rec.n_sp;
  t_step_by(1);
  tr_pump(1000);
  ck(!strcmp(tr_val(), "Off") && T_rec.n_sp == sp2, "Off locks the dial");
  ck(sel(0, K_DIM), "the selected Off button is grey");
  ck(!strcmp(tr_sub(), "Thermostat is off. Choose a mode"), "Off says why the dial is empty and what to do");
  ck(lv_obj_get_style_arc_opa(t_band, LV_PART_INDICATOR) == LV_OPA_TRANSP && lv_obj_get_style_arc_opa(t_band2, LV_PART_INDICATOR) == LV_OPA_TRANSP, "Off draws no band, even when the handles have not moved");

  // 11. Reduced motion: the same states, landing at once (the ring stays on, still).
  const bool motion = ui_motion_on();
  ui_press_scale_enable(false);
  thermo_live_apply(tr_view(2, hacore::ClimateView::kUnknown, 72, 70, 0, 65, 99));
  t_mode_cb(1, true, nullptr);
  tr_pump(100);
  ck(t_ring_opa > 0 && !lv_anim_get(&t_pulsing, t_pulse_exec), "reduced motion: the ring is on and does not pulse");
  thermo_live_apply(tr_view(1, 68, hacore::ClimateView::kUnknown, 70, 0, 45, 80));
  tr_pump(100);
  ui_press_scale_enable(motion);

  live_sheet_close();
  tr_pump(800);
  ck(!live_sheet_open(), "the sheet closes and is deleted");
  lv_obj_delete(root);
  LOGI("check", "%s thermostat on live data, scripted (mode first, limits, hold, refusal, Off, reduced motion): %d hooks mode, %d setpoint", f ? "FAIL" : "PASS", T_rec.n_mode, T_rec.n_sp);
  return f;
}
#endif
#ifdef THERMO_SHOTS
#include "../live/screen_dump.h"
// The sheet in each state it can be in, as pixels over serial (SHOT_BEGIN ... SHOT_END, in this order), for a tool to turn into pictures.
// Fake states only; nothing is sent anywhere.
void thermo_live_shots() {
  const ThermoHooks hk = {tr_mode, tr_sp, tr_fan};
  lv_obj_t* root = lv_obj_create(lv_screen_active());
  lv_obj_remove_style_all(root);
  lv_obj_set_size(root, 1280, 720);
  lv_obj_set_style_bg_color(root, lv_color_hex(0x0D1017), 0);
  lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
  lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
  thermo_live_show(root, "Thermostat", hk, false);
  thermo_live_status("Connected", true);
  tr_pump(800);
  auto shot = [&](const char* what, uint32_t settle) { tr_pump(settle); LOGI("shots", "dump: %s", what); live::dump_screen(); };
  auto cool = [&](int fan) { hacore::ClimateView v = tr_view(2, hacore::ClimateView::kUnknown, 72, 70, 0, 65, 99); v.fan = fan; return v; };
  thermo_live_apply(cool(0));              shot("1 cool, fan Auto", 700);
  thermo_live_apply(cool(1));              shot("2 cool, fan On", 700);
  thermo_live_apply(cool(2));              shot("3 cool, fan Circulate", 700);
  { hacore::ClimateView v = cool(0); v.fan_ok[2] = false; thermo_live_apply(v); }   shot("4 cool, Circulate not available", 700);
  { hacore::ClimateView v = tr_view(1, 68, hacore::ClimateView::kUnknown, 70, 1, 45, 80); v.fan = 0; thermo_live_apply(v); }   shot("5 heat 68, heating", 700);
  { hacore::ClimateView v = tr_view(3, 70, 74, 70, 0, 45, 99); v.fan = 0; thermo_live_apply(v); }   shot("6 auto 70 to 74", 700);
  t_sel = 1; t_refresh();                  shot("7 auto, cool handle selected", 500);
  thermo_live_apply(tr_view(2, hacore::ClimateView::kUnknown, 72, 70, 0, 65, 99));
  tr_pump(500);
  t_step_by(1);                            shot("8 cool, +1 not sent yet", 200);
  tr_pump(1200);                           shot("9 cool, sent, waiting for the thermostat", 100);
  thermo_live_apply(tr_view(2, hacore::ClimateView::kUnknown, 73, 70, 0, 65, 99));
  tr_pump(500);
  t_mode_cb(1, true, nullptr);             shot("10 switching to Heat", 500);
  thermo_live_apply(tr_view(1, 68, hacore::ClimateView::kUnknown, 70, 0, 45, 80));
  tr_pump(300);
  t_set(0, 200);                           shot("11 heat at the top, note", 400);
  thermo_live_apply(tr_view(0, hacore::ClimateView::kUnknown, hacore::ClimateView::kUnknown, 70, 0, 45, 99));
  t_note_until = 0; t_refresh();   // the note from shot 11 would cover the line this shot is for
  shot("12 off", 700);
  t_note("Thermostat didn't apply that change. Try again");   shot("14 longest failure note", 400);
  thermo_live_status("Reconnecting…", false);
  shot("13 offline", 700);
  LOGI("shots", "DONE");
}
#endif

int thermo_live_status_width(const char* text) {
  if (!g_sh) return -1;
  const char* old = lv_label_get_text(g_sh->status);
  char keep[48];
  snprintf(keep, sizeof keep, "%s", old);
  lv_obj_set_width(g_sh->status, LV_SIZE_CONTENT);
  lv_label_set_text(g_sh->status, text);
  lv_obj_update_layout(g_sh->status);
  const int w = lv_obj_get_width(g_sh->status);
  lv_label_set_text(g_sh->status, keep);
  lv_obj_set_width(g_sh->status, g_status_w);
  return w;
}

void thermo_live_rejected(const char* code) {
  if (!g_sh || !t_live_on || !t_pending) return;
  t_pending = false;
  t_sent = false;
  t_switch = -1;
  t_hold_until = 0;
  t_dirty = false;
  if (t_have_last) t_adopt(t_last);
  LOGI("sheet", "edit refused (%s) after %u ms: showing what the thermostat reports", code, (unsigned)(millis() - t_edit_at));
  t_note(!strcmp(code, "service_validation_error") ? "Thermostat won't take that value. Try another"
         : !strcmp(code, "home_assistant_error")   ? "Thermostat didn't accept that. Try again"
                                                   : "Home Assistant didn't accept that change");
}

void thermo_live_apply(const hacore::ClimateView& v) {
  if (!g_sh || !t_live_on) return;
  using hacore::ClimateView;
  t_last = v;
  t_have_last = true;
  const bool holding = (int32_t)(t_hold_until - millis()) > 0;
  t_cur = v.cur;
  const int act = hacore::shown_action(v);   // an action that cannot be true of the mode (the previous mode's, still being reported) reads as Idle
  t_act = act == ClimateView::kUnknown ? -1 : act;
  hacore::learn_limits(t_learned, v);          // Heat's maximum and Cool's minimum are only reported in their own mode: keep the last seen
  const int unmet = hacore::unmet_demand(v);
  if (unmet != t_unmet) {
    t_unmet = unmet;
    t_unmet_since = unmet ? millis() : 0;
    LOGI("sheet", "unmet demand: %s", unmet == 1 ? "heat" : unmet == 2 ? "cool" : "none");
  }
  if (v.humidity != ClimateView::kUnknown) lv_label_set_text_fmt(t_hum, "%d%%", v.humidity); else lv_label_set_text(t_hum, "--");
  if (v.cur != ClimateView::kUnknown) lv_label_set_text_fmt(t_in, "%d°F", v.cur); else lv_label_set_text(t_in, "--");
  for (int i = 0; i < 4; i++) ui_group_enable(t_mode, i, v.mode_ok[i]);
  for (int i = 0; i < 3; i++) ui_group_enable(t_fan, i, v.fan_ok[i]);

  // Does what HA reports match what the user just set? Then its echo has arrived and the hold can end.
  const bool echo = t_matches(v);
  bool answered = false;
  if (holding && t_pending && echo) {
    LOGI("sheet", "echo after %u ms%s", (unsigned)(millis() - t_edit_at), t_switch >= 0 ? " (mode)" : "");
    t_hold_until = 0;
    t_pending = false;
    t_sent = false;
    if (t_switch >= 0) t_note_until = 0;   // "Switching to X. Wait for the thermostat" is over
    t_switch = -1;
    answered = true;
  }
  if (!holding || echo) t_adopt(v);
  t_refresh();
  if (answered) t_pop();
}

// The bookkeeping every live sheet needs, in one place: a veil while offline, a hold after an edit so Home Assistant's old
// value does not overwrite it, a verdict when it still has not shown the edit, and a note line. The owner supplies what
// differs: whether the last view matches the edit, how to paint the last view, and how to write the sub line. The lamp, media
// and control sheets use it; the thermostat keeps its own, with the commit timer.
struct LiveCore {
  bool online = false, pending = false, have_last = false;
  int kind = 0;                                   // what the pending edit changed (the owner's number)
  uint32_t hold_until = 0, edit_at = 0, note_until = 0;
  char note[48] = {};
  lv_obj_t* veil = nullptr;
  lv_timer_t* timer = nullptr;
  const char* verdict = "";
  bool (*matches)(int kind) = nullptr;
  void (*adopt)() = nullptr;
  void (*refresh)() = nullptr;
  bool (*last_ok)() = nullptr;                    // the last view says the device is there
};
static bool lc_note_on(const LiveCore& c) { return c.note_until && (int32_t)(c.note_until - millis()) > 0; }
static void lc_note(LiveCore& c, const char* text) {
  snprintf(c.note, sizeof c.note, "%s", text);
  c.note_until = millis() + T_NOTE_MS;
  LOGI("sheet", "note: %s", c.note);
  if (c.refresh) c.refresh();
}
static void lc_edit(LiveCore& c, int kind, uint32_t hold_ms) {
  if (!c.pending) c.edit_at = millis();
  c.pending = true;
  c.kind = kind;
  c.hold_until = millis() + hold_ms;
}
static void lc_tick(lv_timer_t* t) {
  LiveCore& c = *(LiveCore*)lv_timer_get_user_data(t);
  if (c.note_until && !lc_note_on(c)) { c.note_until = 0; if (c.refresh) c.refresh(); }
  if (c.pending && c.online && (int32_t)(c.hold_until - millis()) <= 0) {
    c.pending = false;
    if (c.have_last && c.last_ok() && !c.matches(c.kind)) {
      LOGI("sheet", "edit not applied after %u ms: showing what the device reports", (unsigned)(millis() - c.edit_at));
      c.adopt();
      lc_note(c, c.verdict);
    }
  }
}
// Call once the sheet is built: adds the veil over its body and starts the timer.
static void lc_start(LiveCore& c) {
  c.veil = ui_box(g_sh->sheet, 0, 88, 1280, 392, K_SHEET, 0);
  lv_obj_set_style_bg_opa(c.veil, 60, 0);   // dims, and the text under it stays readable (4.7:1 for dim text)
  lv_obj_add_flag(c.veil, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(c.veil, [](lv_event_t* e) { lc_note(*(LiveCore*)lv_event_get_user_data(e), "Not sent: no connection"); }, LV_EVENT_CLICKED, &c);
  c.timer = lv_timer_create(lc_tick, 250, &c);
}
static void lc_stop(LiveCore& c) {
  if (c.timer) lv_timer_delete(c.timer);
  c.timer = nullptr;
  c.veil = nullptr;
  c.pending = false;
}
static void lc_status(LiveCore& c, const char* text, bool online) {
  if (!g_sh || !c.veil) return;
  if (online != c.online) {
    c.online = online;
    if (online) lv_obj_add_flag(c.veil, LV_OBJ_FLAG_HIDDEN);
    else {
      lv_obj_remove_flag(c.veil, LV_OBJ_FLAG_HIDDEN);
      c.pending = false;   // an edit that was not sent is gone
      c.hold_until = 0;
      if (c.have_last) c.adopt();
    }
  }
  live_status(g_sh, text ? text : "Connected", online);
  if (c.refresh) c.refresh();
}
// After the owner has stored the new view: end the hold when it shows the edit, and paint unless a hold is still waiting for it.
static void lc_applied(LiveCore& c, bool available) {
  c.have_last = true;
  const bool holding = (int32_t)(c.hold_until - millis()) > 0;
  const bool echo = available && c.matches(c.kind);
  if (holding && c.pending && echo) {
    LOGI("sheet", "echo after %u ms", (unsigned)(millis() - c.edit_at));
    c.hold_until = 0;
    c.pending = false;
  }
  if (!holding || echo) c.adopt();
  if (c.refresh) c.refresh();
}

// ---- lamp, live -------------------------------------------------------------------------------------------------
// The bookkeeping (veil while offline, hold after an edit, a verdict when HA does not show it) is LiveCore's.
static LiveCore l_c;
static LampHooks l_hk;
static hacore::Capabilities l_caps;
static hacore::LightView l_last;
static bool l_on = false;
// The edit kinds: 0 power, 1 brightness, 2 colour temperature, 3 hue/saturation, 4 effect
static lv_obj_t *l_bri, *l_kel, *l_hue, *l_sat, *l_swatch, *l_fx, *l_pw[2];
static lv_draw_buf_t* l_sat_strip;
static const int L_UNKNOWN = hacore::LightView::kUnknown;

static int l_val(lv_obj_t* s) { return s ? (int)lv_slider_get_value(s) : 0; }

static void l_refresh() {
  if (!g_sh) return;
  if (lc_note_on(l_c)) {
    lv_label_set_text(g_sh->sub, l_c.note);
    lv_obj_set_style_text_color(g_sh->sub, K_CORAL, 0);
    return;
  }
  lv_obj_set_style_text_color(g_sh->sub, K_DIM, 0);
  if (!l_c.have_last) { lv_label_set_text(g_sh->sub, "Waiting for data"); return; }
  if (!l_last.available) { lv_label_set_text(g_sh->sub, "Unavailable"); return; }
  char b[64];
  int n = snprintf(b, sizeof b, "%s", l_on ? "On" : "Off");
  if (l_on && l_bri) n += snprintf(b + n, sizeof b - n, " · %d%%", l_val(l_bri));
  if (l_on && l_kel && l_last.kelvin != L_UNKNOWN) snprintf(b + n, sizeof b - n, " · %d K", l_val(l_kel));
  lv_label_set_text(g_sh->sub, b);
}
static void l_edit(int kind) { lc_edit(l_c, kind, T_HOLD_MS); }
static void l_power_ui(bool on) {
  for (lv_obj_t* b : l_pw) {
    if (!b) continue;
    if (on) lv_obj_add_state(b, LV_STATE_CHECKED); else lv_obj_remove_state(b, LV_STATE_CHECKED);
    ui_button_set(b, on ? "Turn off" : "Turn on", nullptr, on, K_AMBER);
  }
}
static void l_paint_swatch() {
  if (l_swatch) lv_obj_set_style_bg_color(l_swatch, lv_color_hsv_to_rgb((uint16_t)l_val(l_hue), (uint8_t)l_val(l_sat), 100), 0);
}

static void l_power_cb(bool on) {
  l_on = on;
  l_edit(0);
  if (l_hk.power) l_hk.power(on);
  l_refresh();
}
static void l_press_cb(lv_event_t* e) { l_edit((int)(intptr_t)lv_event_get_user_data(e)); }   // hold HA's values while a finger is on a slider
static void l_release_cb(lv_event_t* e) {
  const int kind = (int)(intptr_t)lv_event_get_user_data(e);
  l_edit(kind);
  if (!l_on) { l_on = true; l_power_ui(true); }   // setting a value on a light that is off turns it on
  if (kind == 1 && l_hk.brightness) l_hk.brightness(l_val(l_bri));
  if (kind == 2 && l_hk.kelvin) l_hk.kelvin(l_val(l_kel));
  if (kind == 3 && l_hk.hs) l_hk.hs(l_val(l_hue), l_val(l_sat));
  l_refresh();
}
static void l_hue_cb(lv_event_t*) {
  ui_strip_fill(l_sat_strip, 2, l_val(l_hue));
  lv_obj_invalidate(l_sat);
  l_paint_swatch();
}
static void l_sat_cb(lv_event_t*) { l_paint_swatch(); }
static void l_fx_cb(int idx, bool, void*) {
  l_edit(4);
  if (!l_on) { l_on = true; l_power_ui(true); }
  if (l_hk.effect) l_hk.effect(idx);
  l_refresh();
}
static void l_wire_slider(lv_obj_t* s, int kind) {
  lv_obj_add_event_cb(s, l_press_cb, LV_EVENT_PRESSED, (void*)(intptr_t)kind);
  lv_obj_add_event_cb(s, l_release_cb, LV_EVENT_RELEASED, (void*)(intptr_t)kind);
  lv_obj_add_event_cb(s, l_release_cb, LV_EVENT_PRESS_LOST, (void*)(intptr_t)kind);
}

// Does the sheet show what HA reports for the field the user changed? Lossy round trips (mireds, xy) get a tolerance.
static bool l_matches(int kind) {
  const hacore::LightView& v = l_last;
  switch (kind) {
    case 0: return v.on == l_on;
    case 1: return v.on && (v.brightness == L_UNKNOWN || abs(v.brightness - l_val(l_bri)) <= 1);
    case 2: return v.on && v.kelvin != L_UNKNOWN && abs(v.kelvin - l_val(l_kel)) <= 120;
    case 3: {
      if (!v.on || v.hue == L_UNKNOWN) return false;
      int dh = abs(v.hue - l_val(l_hue));
      if (dh > 180) dh = 360 - dh;
      return dh <= 8 && abs(v.sat - l_val(l_sat)) <= 8;
    }
    default: return v.on && v.effect == ui_group_sel(l_fx);
  }
}
static void l_adopt() {
  const hacore::LightView& v = l_last;
  if (!v.available) return;
  l_on = v.on;
  l_power_ui(v.on);
  if (!v.on) return;
  if (v.brightness != L_UNKNOWN && l_bri) ui_slider_set(l_bri, v.brightness);
  if (v.kelvin != L_UNKNOWN && l_kel) ui_slider_set(l_kel, v.kelvin);
  if (v.hue != L_UNKNOWN && l_hue) { ui_slider_set(l_hue, v.hue); ui_slider_set(l_sat, v.sat); }
  if (v.effect != L_UNKNOWN && l_fx) ui_group_set(l_fx, v.effect, true);
}
static bool l_ok() { return l_last.available; }

static void live_destroy(void*) {
  if (g_live_kind == 1) {
    if (t_tick_timer) lv_timer_delete(t_tick_timer);
    if (t_commit_timer) lv_timer_delete(t_commit_timer);
    t_tick_timer = t_commit_timer = nullptr;
    t_motion_stop();
    t_live_on = false;
    t_veil = nullptr;
    t_pending = false;
    t_switch = -1;
    t_ring = t_wdot = nullptr;
  } else if (g_live_kind == 2) {
    lc_stop(l_c);
  } else if (g_live_kind == 3) {
    media_cleanup();
  } else if (g_live_kind == 4) {
    ctl_cleanup();
  }
  ui_on_blocked = nullptr;
  if (g_sh) sheet_destroy(g_sh);
  g_sh = nullptr;
  g_live_kind = 0;
  if (g_closed_cb) g_closed_cb();
}
// Called at the end of the close animation, inside it: delete the objects on the next tick instead.
static void live_closed(Sheet*) { lv_async_call(live_destroy, nullptr); }

void lamp_live_show(lv_obj_t* root, const char* name, const hacore::Capabilities& caps, const LampHooks& hooks, bool pinned) {
  live_pinned = pinned;
  l_hk = hooks;
  l_caps = caps;
  l_c = LiveCore{};
  l_c.verdict = "Light did not apply that change";
  l_c.matches = l_matches;
  l_c.adopt = l_adopt;
  l_c.refresh = l_refresh;
  l_c.last_ok = l_ok;
  l_on = false;
  l_bri = l_kel = l_hue = l_sat = l_swatch = l_fx = nullptr;
  l_pw[0] = l_pw[1] = nullptr;
  g_npwr = 0;

  const std::vector<hacore::Tab> tabs = hacore::tabs_for(caps, hacore::Extras{});
  static const char* names[4];
  const int nt = (int)std::min<size_t>(tabs.size(), 4);
  for (int i = 0; i < nt; i++) names[i] = hacore::tab_name(tabs[i]);
  g_sh = sheet_new(root, "light", K_AMBER, name, names, nt, nullptr);
  live_header(g_sh);

  for (int i = 0; i < nt; i++) {
    lv_obj_t* p = g_sh->panes[i];
    if (tabs[i] == hacore::Tab::White) {
      l_bri = lslider(p, 32, 16, 840, "Brightness", 1, 100, 50, K_AMBER, nullptr, "%d%%");
      l_wire_slider(l_bri, 1);
      if (caps.white) {
        const int lo = caps.kelvin_min > 0 ? caps.kelvin_min : 2000, hi = caps.kelvin_max > lo ? caps.kelvin_max : 6535;
        l_kel = lslider(p, 32, 120, 840, "Colour temperature", lo, hi, (lo + hi) / 2, K_AMBER, strip(840, 0, 0), "%d K");
        l_wire_slider(l_kel, 2);
      }
      l_pw[0] = power_btn(p, 912, 16, 336, 98, false, K_AMBER, l_power_cb);
    } else if (tabs[i] == hacore::Tab::Colour) {
      l_sat_strip = strip(840, 2, 30);
      l_hue = lslider(p, 32, 16, 840, "Hue", 0, 359, 30, K_AMBER, strip(840, 1, 0), "%d°");
      l_sat = lslider(p, 32, 120, 840, "Saturation", 0, 100, 60, K_AMBER, l_sat_strip, "%d%%");
      lv_obj_add_event_cb(l_hue, l_hue_cb, LV_EVENT_VALUE_CHANGED, nullptr);
      lv_obj_add_event_cb(l_sat, l_sat_cb, LV_EVENT_VALUE_CHANGED, nullptr);
      l_wire_slider(l_hue, 3);
      l_wire_slider(l_sat, 3);
      l_swatch = ui_box(p, 912, 16, 336, 150, K_AMBER, 22);
      l_pw[1] = power_btn(p, 912, 182, 336, 98, false, K_AMBER, l_power_cb);
      l_paint_swatch();
    } else if (tabs[i] == hacore::Tab::Effects) {
      // HA lists effects in lowercase ("candle"); show them capitalised and send the original.
      static Item fx[15];
      static std::vector<std::string> shown;
      const int n = (int)std::min<size_t>(l_caps.effect_list.size(), 15);
      shown.assign(l_caps.effect_list.begin(), l_caps.effect_list.begin() + n);
      for (int k = 0; k < n; k++) {
        if (!shown[k].empty()) shown[k][0] = (char)toupper((unsigned char)shown[k][0]);
        fx[k] = Item{shown[k].c_str(), nullptr, nullptr};
      }
      GroupSpec s;
      s.x = 32; s.y = 16; s.w = 1216; s.cols = 5; s.bh = 84; s.gx = 12; s.gy = 12; s.accent = K_AMBER;
      l_fx = ui_group(p, fx, n, -1, s, l_fx_cb, nullptr);
    }
  }
  lc_start(l_c);   // the veil: while not live it dims the panes and says why a tap did nothing
  l_refresh();
  g_live_kind = 2;
  if (!pinned) g_sh->on_closed = live_closed;
  lamp_live_status("Connecting…", false);
  sheet_open(g_sh);
}

void lamp_live_status(const char* text, bool online) { lc_status(l_c, text, online); }

void lamp_live_apply(const hacore::LightView& v) {
  if (!g_sh || !l_c.veil) return;
  l_last = v;
  lc_applied(l_c, v.available);
}
#ifdef LIVE_SELFTEST
bool lamp_live_simulate(int what) {
  if (g_live_kind != 2 || !l_bri || !l_c.have_last || !l_last.available) return false;
  const int now = l_val(l_bri), to = now < 50 ? now + 30 : now - 30;
  ui_slider_set(l_bri, to);
  l_edit(1);
  if (what == 1) {
    hacore::LightView v = l_last;
    v.on = true;
    v.brightness = to;
    lamp_live_apply(v);
  }
  l_refresh();
  return true;
}
#endif

// ---- media player, live ---------------------------------------------------------------------------------------------
// The bookkeeping is LiveCore's. Play/pause, previous, next and the volume steps are not verified: the first changes with the
// media and the rest have no value to compare.
static LiveCore mp_c;
static MediaHooks mp_hk;
static hacore::Capabilities mp_caps;
static hacore::MediaView mp_last;
static bool mp_on = false, mp_playing = false, mp_muted = false;
// The edit kinds: 0 power, 1 play/pause, 2 volume, 3 mute, 4 source
static lv_obj_t *mp_title, *mp_artist, *mp_art, *mp_vol, *mp_play, *mp_mute, *mp_src, *mp_pw;
static const uint32_t MP_POWER_HOLD_MS = 15000;

static void mp_refresh() {
  if (!g_sh) return;
  if (lc_note_on(mp_c)) {
    lv_label_set_text(g_sh->sub, mp_c.note);
    lv_obj_set_style_text_color(g_sh->sub, K_CORAL, 0);
    return;
  }
  lv_obj_set_style_text_color(g_sh->sub, K_DIM, 0);
  if (!mp_c.have_last) { lv_label_set_text(g_sh->sub, "Waiting for data"); return; }
  if (!mp_last.available) { lv_label_set_text(g_sh->sub, "Unavailable"); return; }
  char b[64];
  snprintf(b, sizeof b, "%s%s", mp_on ? (mp_playing && mp_last.state != "Buffering" ? "Playing" : mp_last.state.c_str()) : "Off", mp_on && mp_muted ? " · Muted" : "");
  lv_label_set_text(g_sh->sub, b);
}
static void mp_edit(int kind) { lc_edit(mp_c, kind, kind == 0 ? MP_POWER_HOLD_MS : T_HOLD_MS); }
static void mp_paint_power(bool on) {
  if (!mp_pw) return;
  if (on) lv_obj_add_state(mp_pw, LV_STATE_CHECKED); else lv_obj_remove_state(mp_pw, LV_STATE_CHECKED);
  ui_button_set(mp_pw, on ? "Turn off" : "Turn on", nullptr, on, K_SKY);
}
static void mp_paint_play() { if (mp_play) ui_button_set(mp_play, nullptr, mp_playing ? "pause" : "play", true, K_SKY); }
static void mp_paint_mute() { if (mp_mute) ui_button_set(mp_mute, nullptr, mp_muted ? "mute" : "vol", mp_muted, K_SKY); }

static void mp_power_cb(bool on) {
  mp_on = on;
  mp_edit(0);
  if (mp_hk.power) mp_hk.power(on);
  mp_refresh();
}
static void mp_play_cb(lv_event_t*) {
  const bool was = mp_playing;
  mp_playing = !mp_playing;
  mp_paint_play();
  mp_edit(1);
  if (mp_hk.play_pause) mp_hk.play_pause(was);
}
static void mp_prev_cb(lv_event_t*) { if (mp_hk.previous) mp_hk.previous(); }
static void mp_next_cb(lv_event_t*) { if (mp_hk.next) mp_hk.next(); }
static void mp_down_cb(lv_event_t*) { if (mp_hk.volume_step) mp_hk.volume_step(false); }
static void mp_up_cb(lv_event_t*) { if (mp_hk.volume_step) mp_hk.volume_step(true); }
static void mp_mute_cb(lv_event_t*) {
  mp_muted = !mp_muted;
  mp_paint_mute();
  mp_edit(3);
  if (mp_hk.mute) mp_hk.mute(mp_muted);
  mp_refresh();
}
static void mp_src_cb(int idx, bool, void*) {
  mp_edit(4);
  if (mp_hk.source) mp_hk.source(idx);
}
static void mp_vol_press(lv_event_t*) { mp_edit(2); }
static void mp_vol_release(lv_event_t*) {
  mp_edit(2);
  if (mp_hk.volume) mp_hk.volume((int)lv_slider_get_value(mp_vol));
}

static bool mp_matches(int kind) {
  const hacore::MediaView& v = mp_last;
  switch (kind) {
    case 0: return v.on == mp_on;
    case 1: return v.playing == mp_playing;
    case 2: return v.volume < 0 || abs(v.volume - (int)lv_slider_get_value(mp_vol)) <= 1;
    case 3: return v.muted < 0 || (v.muted == 1) == mp_muted;
    default: return v.source == ui_group_sel(mp_src);
  }
}
static void mp_adopt() {
  const hacore::MediaView& v = mp_last;
  if (!v.available) return;
  mp_on = v.on;
  mp_playing = v.playing;
  mp_paint_power(v.on);
  mp_paint_play();
  // What is playing: the title (and artist), or for a TV the source, or the sheet's own name.
  const char* name = lv_label_get_text(g_sh->name);
  const bool has_title = !v.title.empty();
  const std::string src = v.source >= 0 ? mp_caps.source_list[v.source] : "";
  lv_label_set_text(mp_title, !v.on ? name : has_title ? v.title.c_str() : !src.empty() ? src.c_str() : name);
  lv_label_set_text(mp_artist, !v.on ? "" : has_title ? (v.artist.empty() ? src.c_str() : v.artist.c_str()) : "");
  if (!v.on) return;
  if (v.volume >= 0 && mp_vol) ui_slider_set(mp_vol, v.volume);
  if (v.muted >= 0) { mp_muted = v.muted == 1; mp_paint_mute(); }
  if (v.source >= 0 && mp_src) ui_group_set(mp_src, v.source, true);
}
static bool mp_ok() { return mp_last.available; }
static void media_cleanup() { lc_stop(mp_c); }

void media_live_show(lv_obj_t* root, const char* name, const hacore::Capabilities& caps, const MediaHooks& hooks, bool pinned) {
  live_pinned = pinned;
  mp_hk = hooks;
  mp_caps = caps;
  mp_c = LiveCore{};
  mp_c.verdict = "Player did not apply that change";
  mp_c.matches = mp_matches;
  mp_c.adopt = mp_adopt;
  mp_c.refresh = mp_refresh;
  mp_c.last_ok = mp_ok;
  mp_on = mp_playing = mp_muted = false;
  mp_title = mp_artist = mp_art = mp_vol = mp_play = mp_mute = mp_src = mp_pw = nullptr;
  g_npwr = 0;
  const bool display = caps.sources;   // a TV or projector rather than a speaker
  g_sh = sheet_new(root, display ? "tv" : "speaker", K_SKY, name, nullptr, 0, nullptr);
  live_header(g_sh);
  lv_obj_t* p = g_sh->panes[0];

  mp_art = ui_box(p, 32, 16, 200, 200, K_RAISE, 24);
  ui_icon(mp_art, display ? "tv" : "media", 40, K_SKY, 80, 80);
  mp_title = ui_label(p, name, &tab5_inter_b_40, K_TEXT, 262, 16);
  lv_obj_set_size(mp_title, caps.power ? 690 : 986, 48);   // a fixed height: with automatic height a long title wraps instead of ending in "..."
  lv_label_set_long_mode(mp_title, LV_LABEL_LONG_DOT);
  mp_artist = ui_label(p, "", &tab5_inter_m_26, K_DIM, 262, 68);
  lv_obj_set_size(mp_artist, caps.power ? 690 : 986, 34);
  lv_label_set_long_mode(mp_artist, LV_LABEL_LONG_DOT);
  if (caps.power) mp_pw = power_btn(p, 972, 16, 276, 98, false, K_SKY, mp_power_cb);

  int y = 112;
  if (caps.playback || caps.track) {
    int x = 262;
    if (caps.track) { ui_button(p, x, y, 120, 72, "", "prev", false, K_SKY, mp_prev_cb, nullptr); x += 136; }
    if (caps.playback) { mp_play = ui_button(p, x, y, 160, 72, "", "play", true, K_SKY, mp_play_cb, nullptr); x += 176; }
    if (caps.track) ui_button(p, x, y, 120, 72, "", "next", false, K_SKY, mp_next_cb, nullptr);
    y += 92;
  }
  if (caps.volume_set) {
    mp_vol = lslider(p, 262, y, caps.mute ? 886 : 986, "Volume", 0, 100, 30, K_SKY, nullptr, "%d%%");
    lv_obj_add_event_cb(mp_vol, mp_vol_press, LV_EVENT_PRESSED, nullptr);
    lv_obj_add_event_cb(mp_vol, mp_vol_release, LV_EVENT_RELEASED, nullptr);
    lv_obj_add_event_cb(mp_vol, mp_vol_release, LV_EVENT_PRESS_LOST, nullptr);
    if (caps.mute) mp_mute = ui_button(p, 1168, y + 4, 80, 72, "", "vol", false, K_SKY, mp_mute_cb, nullptr);
    y += 100;
  } else if (caps.volume_step) {
    ui_label(p, "Volume", &tab5_inter_b_26, K_TEXT, 262, y + 22);
    ui_button(p, 400, y, 140, 72, "", "minus", false, K_SKY, mp_down_cb, nullptr);
    ui_button(p, 556, y, 140, 72, "", "plus", false, K_SKY, mp_up_cb, nullptr);
    if (caps.mute) mp_mute = ui_button(p, 712, y, 140, 72, "", "vol", false, K_SKY, mp_mute_cb, nullptr);
    y += 92;
  } else if (caps.mute) {
    mp_mute = ui_button(p, 262, y, 140, 72, "", "vol", false, K_SKY, mp_mute_cb, nullptr);
    y += 92;
  }
  if (caps.sources) {
    static Item src[16];
    static std::vector<std::string> names;
    const int n = (int)std::min<size_t>(caps.source_list.size(), 16);
    names.assign(caps.source_list.begin(), caps.source_list.begin() + n);
    for (int k = 0; k < n; k++) src[k] = Item{names[k].c_str(), nullptr, nullptr};
    GroupSpec s;
    s.x = 262; s.y = std::min(y, 304); s.w = 986; s.h = 72; s.bh = 72; s.bw = 200; s.gx = 10; s.scroll = true; s.accent = K_SKY; s.fade = K_SHEET;
    mp_src = ui_group(p, src, n, -1, s, mp_src_cb, nullptr);
  }
  lc_start(mp_c);
  mp_refresh();
  g_live_kind = 3;
  if (!pinned) g_sh->on_closed = live_closed;
  media_live_status("Connecting…", false);
  sheet_open(g_sh);
}

void media_live_status(const char* text, bool online) { lc_status(mp_c, text, online); }

void media_live_apply(const hacore::MediaView& v) {
  if (!g_sh || !mp_c.veil) return;
  mp_last = v;
  lc_applied(mp_c, v.available);
}
#ifdef LIVE_SELFTEST
bool media_live_simulate(int what) {
  if (g_live_kind != 3 || !mp_vol || !mp_c.have_last || !mp_last.available || !mp_last.on) return false;
  const int now = (int)lv_slider_get_value(mp_vol), to = now < 50 ? now + 30 : now - 30;
  ui_slider_set(mp_vol, to);
  mp_edit(2);
  if (what == 1) {
    hacore::MediaView v = mp_last;
    v.volume = to;
    media_live_apply(v);
  }
  mp_refresh();
  return true;
}
#endif

// ---- humidifier, purifier and vacuum, live: one layout over hacore's CtlSheet ---------------------------------------------------
static LiveCore cc;
static CtlHooks cc_hk;
static hacore::Capabilities cc_caps;
static hacore::CtlSheet cc_sheet;
static hacore::CtlView cc_last;
static lv_obj_t* cc_w[8];                          // the widget of each control
static int cc_on = 0;                              // the power button's state as shown
static std::vector<std::string> cc_labels[2];      // choice texts, kept alive for the group
static Item cc_items[2][16];

static bool cc_ok() { return cc.have_last && cc_last.available; }
static void cc_refresh() {
  if (!g_sh) return;
  if (lc_note_on(cc)) { lv_label_set_text(g_sh->sub, cc.note); lv_obj_set_style_text_color(g_sh->sub, K_CORAL, 0); return; }
  lv_obj_set_style_text_color(g_sh->sub, K_DIM, 0);
  lv_label_set_text(g_sh->sub, !cc.have_last ? "Waiting for data" : cc_last.sub.c_str());
}
static int cc_index(const char* key) {
  for (size_t i = 0; i < cc_sheet.controls.size(); i++) if (cc_sheet.controls[i].key == key) return (int)i;
  return -1;
}
static void cc_paint_power(bool on, lv_color_t accent) {
  const int i = cc_index("power");
  if (i < 0 || !cc_w[i]) return;
  cc_on = on;
  if (on) lv_obj_add_state(cc_w[i], LV_STATE_CHECKED); else lv_obj_remove_state(cc_w[i], LV_STATE_CHECKED);
  ui_button_set(cc_w[i], on ? "Turn off" : "Turn on", nullptr, on, accent);
}
static lv_color_t cc_accent() { return cc_caps.domain == hacore::Domain::Humidifier ? K_SKY : cc_caps.domain == hacore::Domain::Fan ? K_MINT : K_VIOLET; }
static bool cc_matches(int kind) {
  if (kind < 0 || (size_t)kind >= cc_last.values.size()) return true;
  const int v = cc_last.values[kind];
  if (v == hacore::CtlView::kUnknown) return true;   // not reported: nothing to compare
  const hacore::CtlSpec& c = cc_sheet.controls[kind];
  if (c.type == hacore::CtlType::Power) return v == cc_on;
  if (c.type == hacore::CtlType::Slider) return abs(v - (int)lv_slider_get_value(cc_w[kind])) <= 1;
  if (c.type == hacore::CtlType::Choice) return v == ui_group_sel(cc_w[kind]);
  return true;
}
static void cc_adopt() {
  if (!cc_last.available) return;
  cc_paint_power(cc_last.on, cc_accent());
  for (size_t i = 0; i < cc_sheet.controls.size() && i < cc_last.values.size(); i++) {
    const int v = cc_last.values[i];
    if (v == hacore::CtlView::kUnknown || !cc_w[i]) continue;
    if (cc_sheet.controls[i].type == hacore::CtlType::Slider) ui_slider_set(cc_w[i], v);
    else if (cc_sheet.controls[i].type == hacore::CtlType::Choice) ui_group_set(cc_w[i], v, true);
  }
}
static void cc_send(int i, int v) { if (cc_hk.cmd) cc_hk.cmd(i, v); }
static void cc_power_cb(bool on) {
  cc_on = on;
  lc_edit(cc, cc_index("power"), 6000);
  cc_send(cc_index("power"), on ? 1 : 0);
  cc_refresh();
}
static void cc_slider_press(lv_event_t* e) { lc_edit(cc, (int)(intptr_t)lv_event_get_user_data(e), 6000); }
static void cc_slider_release(lv_event_t* e) {
  const int i = (int)(intptr_t)lv_event_get_user_data(e);
  lc_edit(cc, i, 6000);
  cc_send(i, (int)lv_slider_get_value(cc_w[i]));
}
static void cc_choice_cb(int idx, bool, void* ud) {
  const int i = (int)(intptr_t)ud;
  lc_edit(cc, i, 6000);
  cc_send(i, idx);
}
static void cc_action_cb(lv_event_t* e) { cc_send((int)(intptr_t)lv_event_get_user_data(e), 0); }

void ctl_live_show(lv_obj_t* root, const char* name, const hacore::Capabilities& caps, const CtlHooks& hooks, bool pinned) {
  live_pinned = pinned;
  cc_hk = hooks;
  cc_caps = caps;
  cc = LiveCore{};
  cc.verdict = "Device did not apply that change";
  cc.matches = cc_matches;
  cc.adopt = cc_adopt;
  cc.refresh = cc_refresh;
  cc.last_ok = cc_ok;
  cc_last = hacore::CtlView{};
  for (lv_obj_t*& w : cc_w) w = nullptr;
  cc_on = 0;
  g_npwr = 0;
  hacore::ctl_sheet(caps, cc_sheet);
  const lv_color_t acc = cc_accent();
  g_sh = sheet_new(root, cc_sheet.icon.c_str(), acc, name, nullptr, 0, nullptr);
  live_header(g_sh);
  lv_obj_t* p = g_sh->panes[0];

  bool right = false;
  for (const hacore::CtlSpec& c : cc_sheet.controls) if (c.type == hacore::CtlType::Power || c.type == hacore::CtlType::Action) right = true;
  const int lw = right ? 840 : 1216;
  int ry = 16, ly = 16, nchoice = 0;
  for (size_t i = 0; i < cc_sheet.controls.size() && i < 8; i++) {
    const hacore::CtlSpec& c = cc_sheet.controls[i];
    switch (c.type) {
      case hacore::CtlType::Power:
        cc_w[i] = power_btn(p, 912, ry, 336, 98, false, acc, cc_power_cb);
        ry += 112;
        break;
      case hacore::CtlType::Action:
        cc_w[i] = ui_button(p, 912, ry, 336, 72, c.label.c_str(), c.icon.c_str(), false, acc, cc_action_cb, (void*)(intptr_t)i);
        ry += 84;
        break;
      case hacore::CtlType::Slider: {
        cc_w[i] = lslider(p, 32, ly, lw, c.label.c_str(), c.lo, c.hi, (c.lo + c.hi) / 2, acc, nullptr, "%d%%");
        lv_obj_add_event_cb(cc_w[i], cc_slider_press, LV_EVENT_PRESSED, (void*)(intptr_t)i);
        lv_obj_add_event_cb(cc_w[i], cc_slider_release, LV_EVENT_RELEASED, (void*)(intptr_t)i);
        lv_obj_add_event_cb(cc_w[i], cc_slider_release, LV_EVENT_PRESS_LOST, (void*)(intptr_t)i);
        ly += 112;
        break;
      }
      case hacore::CtlType::Choice: {
        if (nchoice >= 2) break;
        ui_label(p, c.label.c_str(), &tab5_inter_b_26, K_DIM, 32, ly);
        const int n = (int)std::min<size_t>(c.options.size(), 16);
        cc_labels[nchoice].clear();
        for (int k = 0; k < n; k++) cc_labels[nchoice].push_back(hacore::ctl_option_label(c.options[k]));
        for (int k = 0; k < n; k++) cc_items[nchoice][k] = Item{cc_labels[nchoice][k].c_str(), nullptr, nullptr};
        GroupSpec gs;
        gs.x = 32; gs.y = ly + 40; gs.w = lw; gs.cols = std::min(n, 4); gs.bh = 76; gs.gx = 12; gs.gy = 12; gs.accent = acc; gs.radius = 16;
        gs.font = &tab5_inter_b_26;
        cc_w[i] = ui_group(p, cc_items[nchoice], n, -1, gs, cc_choice_cb, (void*)(intptr_t)i);
        ly += 40 + ((n + 3) / 4) * 88 + 12;
        nchoice++;
        break;
      }
    }
  }
  lc_start(cc);
  cc_refresh();
  g_live_kind = 4;
  if (!pinned) g_sh->on_closed = live_closed;
  ctl_live_status("Connecting…", false);
  sheet_open(g_sh);
}

static void ctl_cleanup() { lc_stop(cc); }

void ctl_live_status(const char* text, bool online) { lc_status(cc, text, online); }

void ctl_live_apply(const hacore::CtlView& v) {
  if (!g_sh || !cc.veil) return;
  cc_last = v;
  lc_applied(cc, v.available);
}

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
static lv_obj_t *a_mode, *a_speed, *a_fan, *a_sw[2], *a_pm, *a_pwr;
static void purifier_power(bool on) {
  ui_anim_spin(a_fan, on ? 1800 : 0);
  if (!on) lv_obj_set_style_transform_rotation(a_fan, 0, 0);
}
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
  a_pwr = power_btn(p, 832, 280, 416, 84, true, K_MINT, purifier_power);
}
static void purifier_step(int n) {
  if (n % 3 == 0) ui_group_click(a_mode, (n / 3) % 3);
  if (n % 2 == 0) ui_group_click(a_speed, (n / 2) % 4);
  if (n % 4 == 0) set_sw(a_sw[(n / 4) % 2], (n / 4) % 3 != 0);
  lv_label_set_text_fmt(a_pm, "%d µg/m³", 5 + tri(n, 16, 0, 22));
  if (n == 18 || n == 24) lv_obj_send_event(a_pwr, LV_EVENT_CLICKED, nullptr);   // off, then on again: the fan stops and restarts
}
void scene_sh_purifier(lv_obj_t* root) { run_sheet(root, "purifier", purifier_setup, purifier_step); }

// ---- robot vacuum ---------------------------------------------------------------------------------------------
static lv_obj_t *v_prog, *v_suction, *v_rooms, *v_clean, *v_status, *v_vol, *v_dnd, *v_mop;
static void vac_setup(lv_obj_t* root) {
  static const char* tabs[3] = {"Control", "Rooms", "Settings"};
  g_sh = sheet_new(root, "vac", K_VIOLET, "Qrevo S Pro", tabs, 3, nullptr);
  sheet_sub(g_sh, "Cleaning · Living room");
  lv_obj_t* p = g_sh->panes[0];
  v_status = ui_label(p, "Cleaning", &tab5_inter_b_40, K_TEXT, 32, 0);
  ui_label(p, "Living room · 18 min", &tab5_inter_m_26, K_DIM, 240, 10);
  lv_obj_t* bat = ui_box(p, 1040, 0, 208, 52, K_SURF, 26);
  ui_icon(bat, "battery", 32, K_MINT, 16, 10);
  ui_label(bat, "82%", &tab5_inter_b_26, K_TEXT, 62, 12);
  v_prog = ui_bar_row(p, 32, 56, 1216, "Progress", "35%", 35, K_VIOLET);
  ui_button(p, 32, 150, 292, 76, "Pause", "pause", true, K_VIOLET, nullptr, nullptr);
  ui_button(p, 340, 150, 292, 76, "Dock", "dock", false, K_VIOLET, nullptr, nullptr);
  ui_button(p, 648, 150, 292, 76, "Locate", "pin", false, K_VIOLET, nullptr, nullptr);
  ui_button(p, 956, 150, 292, 76, "Spot", "wave", false, K_VIOLET, nullptr, nullptr);
  static const Item su[] = {{"Quiet", nullptr, nullptr}, {"Balanced", nullptr, nullptr}, {"Turbo", nullptr, nullptr}, {"Max", nullptr, nullptr},
                            {"Max+", nullptr, nullptr},  {"Smart", nullptr, nullptr},    {"Custom", nullptr, nullptr}, {"Off", nullptr, nullptr}};
  GroupSpec s;
  s.x = 32; s.y = 238; s.w = 1216; s.cols = 4; s.bh = 72; s.gx = 12; s.gy = 10; s.accent = K_VIOLET; s.radius = 16;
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
  c.x = 32; c.y = 44; c.w = 592; c.bh = 72; c.bw = 150; c.scroll = true; c.accent = K_VIOLET; c.radius = 16; c.gx = 10;
  v_mop = ui_group(s3, mm, 6, 0, c, nullptr, nullptr);
  ui_label(s3, "Mop intensity", &tab5_inter_b_26, K_TEXT, 32, 128);
  static const Item mi[] = {{"Off", nullptr, nullptr}, {"Mild", nullptr, nullptr}, {"Moderate", nullptr, nullptr}, {"Intense", nullptr, nullptr},
                            {"Max", nullptr, nullptr}, {"Smart", nullptr, nullptr}, {"Custom", nullptr, nullptr}};
  c.y = 164;
  ui_group(s3, mi, 7, 2, c, nullptr, nullptr);
  ui_box(s3, 32, 252, 592, 100, K_SURF, 20);
  v_vol = lslider(s3, 54, 260, 548, "Volume", 0, 100, 60, K_VIOLET, nullptr, "%d%%");
  v_dnd = ui_switch_row(s3, 656, 16, 592, "Do not disturb", "22:00 to 08:00", true, K_VIOLET, nullptr, nullptr);
  ui_bar_row(s3, 656, 106, 592, "Main brush", "86%", 86, K_MINT);
  ui_bar_row(s3, 656, 200, 592, "Filter", "64%", 64, K_MINT);
  ui_bar_row(s3, 656, 294, 592, "Side brush", "41%", 41, K_AMBER);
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
    ui_button_set(v_clean, k == 1 ? "Clean 1 room" : (k ? "Clean selected rooms" : "Clean 0 rooms"), nullptr, k > 0, K_VIOLET);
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
    ui_button(p, right - 80, y + 4, 80, 72, "", "mute", false, K_SKY, nullptr, nullptr);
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
    s.x = 972; s.y = 130; s.w = 276; s.cols = 2; s.bh = 72; s.gx = 8; s.gy = 8; s.accent = K_SKY;
    m_src = ui_group(p, src, 4, 0, s, nullptr, nullptr);
  }
}
static void media_step(int n) {
  if (m_caps.seek) ui_slider_set(m_seek, 30 + n % 60), lv_slider_set_value(m_seek, 30 + n % 60, LV_ANIM_OFF);
  if (m_caps.vol_slider) ui_slider_set(m_vol, tri(n, 12, 0, 100));
  if (m_caps.source && n % 3 == 0) ui_group_click(m_src, (n / 3) % 4);
  if (m_play && n % 6 == 0) ui_button_set(m_play, nullptr, (n / 6) % 2 ? "play" : "pause", true, K_SKY);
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
void scene_sh_vac_fade(lv_obj_t* root) { ui_open_mode = 0; run_sheet(root, "vac_fade", vac_setup, vac_step); }
void scene_sh_vac_cut(lv_obj_t* root) { ui_open_mode = 2; run_sheet(root, "vac_cut", vac_setup, vac_step); }
