#include "scenes.h"
#include "sheets.h"
#include "ui.h"

#include <Arduino.h>
#include <math.h>

#include "tab5_fonts.h"
#include "tab5_icons.h"

// ---- design tokens (docs/design/03-ux-spec.md) -------------------------------------------------
#define C_BG      lv_color_hex(0x0D1017)
#define C_SURF1   lv_color_hex(0x161A23)
#define C_SURF2   lv_color_hex(0x1B202B)
#define C_SURF3   lv_color_hex(0x2A3140)
#define C_TEXT    lv_color_hex(0xEEF1F6)
#define C_DIM     lv_color_hex(0xA3ACBD)
#define C_AMBER   lv_color_hex(0xFFB02E)
#define C_SKY     lv_color_hex(0x5CC8F5)
#define C_VIOLET  lv_color_hex(0xB79CFF)
#define C_MINT    lv_color_hex(0x6FD39A)
#define C_CORAL   lv_color_hex(0xFF8A66)


// Timers made by a scene are tracked so the runner can drop them when the scene ends.
static lv_timer_t* g_scene_timers[32];
static int g_scene_timer_n = 0;
static lv_timer_t* add_timer(lv_timer_cb_t cb, uint32_t period, void* user) {
  lv_timer_t* t = lv_timer_create(cb, period, user);
  if (g_scene_timer_n < 32) g_scene_timers[g_scene_timer_n++] = t;
  return t;
}
lv_timer_t* scene_timer(lv_timer_cb_t cb, uint32_t period, void* user) { return add_timer(cb, period, user); }
void scenes_cleanup() {
  sheets_cleanup();
  for (int i = 0; i < g_scene_timer_n; i++) lv_timer_delete(g_scene_timers[i]);
  g_scene_timer_n = 0;
}

// ---- helpers -----------------------------------------------------------------------------------
static lv_obj_t* box(lv_obj_t* p, int x, int y, int w, int h, lv_color_t bg, int radius = 0) {
  lv_obj_t* o = lv_obj_create(p);
  lv_obj_remove_style_all(o);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_size(o, w, h);
  lv_obj_set_style_bg_color(o, bg, 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(o, radius, 0);
  lv_obj_remove_flag(o, (lv_obj_flag_t)(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
  return o;
}

static lv_obj_t* text(lv_obj_t* p, const char* s, const lv_font_t* f, lv_color_t c, int x, int y) {
  lv_obj_t* l = lv_label_create(p);
  lv_label_set_text(l, s);
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, c, 0);
  lv_obj_set_pos(l, x, y);
  return l;
}

static const lv_image_dsc_t* icon(const char* name, int size) {
  for (int i = 0; i < TAB5_ICON_COUNT; i++)
    if (tab5_icons[i].size == size && strcmp(tab5_icons[i].name, name) == 0) return tab5_icons[i].img;
  return nullptr;
}

static lv_obj_t* img(lv_obj_t* p, const char* name, int size, lv_color_t c, int x, int y) {
  lv_obj_t* o = lv_image_create(p);
  lv_image_set_src(o, icon(name, size));
  lv_obj_set_style_image_recolor(o, c, 0);
  lv_obj_set_style_image_recolor_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_style_transform_pivot_x(o, size / 2, 0);
  lv_obj_set_style_transform_pivot_y(o, size / 2, 0);
  return o;
}

typedef void (*anim_cb)(void*, int32_t);
static lv_anim_t* run(void* var, anim_cb cb, int32_t a, int32_t b, uint32_t ms, uint32_t repeat = LV_ANIM_REPEAT_INFINITE,
                      bool playback = false, lv_anim_path_cb_t path = lv_anim_path_ease_out, uint32_t delay = 0) {
  static lv_anim_t an;
  lv_anim_init(&an);
  lv_anim_set_var(&an, var);
  lv_anim_set_exec_cb(&an, cb);
  lv_anim_set_values(&an, a, b);
  lv_anim_set_duration(&an, ms);
  lv_anim_set_repeat_count(&an, repeat);
  if (playback) lv_anim_set_reverse_duration(&an, ms);
  lv_anim_set_path_cb(&an, path);
  lv_anim_set_delay(&an, delay);
  return lv_anim_start(&an);
}

static void a_rot(void* o, int32_t v) { lv_obj_set_style_transform_rotation((lv_obj_t*)o, v, 0); }
static void a_ty(void* o, int32_t v) { lv_obj_set_style_translate_y((lv_obj_t*)o, v, 0); }
static void a_opa(void* o, int32_t v) { lv_obj_set_style_opa((lv_obj_t*)o, v, 0); }
static void a_h(void* o, int32_t v) { lv_obj_set_height((lv_obj_t*)o, v); }
static void a_w(void* o, int32_t v) { lv_obj_set_width((lv_obj_t*)o, v); }
static void a_scale(void* o, int32_t v) { lv_obj_set_style_transform_scale((lv_obj_t*)o, v, 0); }
static void a_ring(void* o, int32_t v) {  // scale .6 -> 1.5 and fade .7 -> 0, as in the mockup
  lv_obj_set_style_transform_scale((lv_obj_t*)o, 154 + v * 230 / 100, 0);
  lv_obj_set_style_opa((lv_obj_t*)o, 180 - v * 180 / 100, 0);
}
static void a_arc(void* o, int32_t v) { lv_arc_set_rotation((lv_obj_t*)o, v); }

static void caption(lv_obj_t* root, const char* s) { text(root, s, &tab5_inter_m_22, C_DIM, 24, 8); }

// A device tile as in the dashboard mockup: 356x148, icon, 26 px bold name, 22 px state.
static lv_style_t g_tile_base, g_tile_on;
static lv_style_transition_dsc_t g_tile_tr;
#ifndef NO_TILE_SHADOW
static lv_style_prop_t g_tile_props[] = {LV_STYLE_BG_COLOR, LV_STYLE_BORDER_COLOR, LV_STYLE_SHADOW_OPA, LV_STYLE_SHADOW_WIDTH, LV_STYLE_PROP_INV};
#else
static lv_style_prop_t g_tile_props[] = {LV_STYLE_BG_COLOR, LV_STYLE_BORDER_COLOR, LV_STYLE_PROP_INV};
#endif

static void tile_styles_init() {
  static bool done = false;
  if (done) return;
  done = true;
  lv_style_transition_dsc_init(&g_tile_tr, g_tile_props, lv_anim_path_ease_in_out, 350, 0, nullptr);
  lv_style_init(&g_tile_base);
  lv_style_set_radius(&g_tile_base, 24);
  lv_style_set_bg_color(&g_tile_base, C_SURF2);
  lv_style_set_bg_opa(&g_tile_base, LV_OPA_COVER);
  lv_style_set_border_width(&g_tile_base, 2);
  lv_style_set_border_color(&g_tile_base, C_SURF2);
#ifndef NO_TILE_SHADOW
  lv_style_set_shadow_color(&g_tile_base, C_AMBER);
  lv_style_set_shadow_opa(&g_tile_base, LV_OPA_TRANSP);
  lv_style_set_shadow_width(&g_tile_base, 40);
#endif
  lv_style_set_pad_all(&g_tile_base, 0);
  lv_style_set_transition(&g_tile_base, &g_tile_tr);
  lv_style_init(&g_tile_on);
  lv_style_set_bg_color(&g_tile_on, lv_color_hex(0x2A2417));
  lv_style_set_border_color(&g_tile_on, lv_color_hex(0x8C6420));
#ifndef NO_TILE_SHADOW
  lv_style_set_shadow_opa(&g_tile_on, LV_OPA_30);
#endif
}

static lv_obj_t* tile(lv_obj_t* p, int x, int y, const char* ic, const char* name, const char* state, lv_color_t accent) {
  tile_styles_init();
  lv_obj_t* t = lv_obj_create(p);
  lv_obj_remove_style_all(t);
  lv_obj_add_style(t, &g_tile_base, 0);
  lv_obj_add_style(t, &g_tile_on, LV_STATE_CHECKED);
  lv_obj_set_pos(t, x, y);
  lv_obj_set_size(t, 356, 148);
  lv_obj_remove_flag(t, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_transform_pivot_x(t, 178, 0);
  lv_obj_set_style_transform_pivot_y(t, 74, 0);
  img(t, ic, 40, accent, 18, 14);
  text(t, name, &tab5_inter_b_26, C_TEXT, 18, 74);
  text(t, state, &tab5_inter_m_22, C_DIM, 18, 106);
  return t;
}

// ---- static scenes -----------------------------------------------------------------------------
static void scene_fonts(lv_obj_t* r) {
  caption(r, "fonts: Inter Medium (left) and Bold (right), tabular digits, 22 to 56 px");
  struct Row { const lv_font_t* m; const lv_font_t* b; const char* tag; int y; };
  const Row rows[] = {
    {&tab5_inter_m_22, &tab5_inter_b_22, "22", 44}, {&tab5_inter_m_26, &tab5_inter_b_26, "26", 94},
    {&tab5_inter_m_32, &tab5_inter_b_32, "32", 150}, {&tab5_inter_m_40, &tab5_inter_b_40, "40", 216},
    {&tab5_inter_m_56, &tab5_inter_b_56, "56", 300},
  };
  for (const Row& w : rows) {
    text(r, w.tag, &lv_font_montserrat_14, C_AMBER, 8, w.y + 14);
    text(r, w.tag[1] == '2' && w.tag[0] == '5' ? "72.5°F" : "Dinning table side 0123", w.m, C_TEXT, 40, w.y);
    text(r, w.tag[1] == '2' && w.tag[0] == '5' ? "48% · 1:07" : "Dinning table side 0123", w.b, C_TEXT, 660, w.y);
  }
  text(r, "Display optical size, 40/56 bold, for comparison with the Text cut above:", &tab5_inter_m_22, C_DIM, 40, 400);
  text(r, "Living Room  72.5°F", &tab5_disp_b_40, C_TEXT, 40, 440);
  text(r, "Living Room  72.5°F", &tab5_inter_b_40, C_TEXT, 660, 440);
  text(r, "56 Display 48%", &tab5_disp_b_56, C_AMBER, 40, 520);
  text(r, "56 Text 48%", &tab5_inter_b_56, C_AMBER, 660, 520);
}

static void scene_glyphs(lv_obj_t* r) {
  caption(r, "glyphs: every non-ASCII character the UI uses, then Latin-1 / Latin Extended-A");
  text(r, "° ³ µ · – — ’ “ ” • … → ← ↑ ↓ − ✓ × € é ü", &tab5_inter_b_40, C_TEXT, 24, 44);
  text(r, "36°F · Clear night   PM2.5 1 µg/m³   Lights – On · 80%", &tab5_inter_m_32, C_TEXT, 24, 110);
  text(r, "ÀÁÂÃÄÅ ÇÈÉÊË ÌÍÎÏ ÑÒÓÔÕÖ ÙÚÛÜ Ýß àáâãäå çèéêë ìíîï ñòóôõö ùúûü ÿ", &tab5_inter_m_32, C_TEXT, 24, 170);
  text(r, "ĀāĂăĄąĆćČčĎďĐđĒēĘęĚěĞğĪīİıŁłŃńŇňŐőŒœŘřŚśŞşŠšŤťŪūŮůŰűŹźŻżŽž", &tab5_inter_m_32, C_TEXT, 24, 230);
  text(r, "Tabular digits (each column must line up):", &tab5_inter_m_22, C_DIM, 24, 310);
  text(r, "1111111111\n0000000000\n8888888888\n1:11 0:00 8:88", &tab5_inter_b_40, C_AMBER, 24, 342);
  text(r, "Dinning table side · Kitchen Entrance · Hue Essential lamp 2 · Living Room display", &tab5_inter_b_26, C_TEXT, 24, 560);
  text(r, "Sink side left · Stove side · Bedside · Soundwave · Core 400S purifier · Sprout humidifier", &tab5_inter_m_22, C_DIM, 24, 604);
}

static void scene_icons(lv_obj_t* r) {
  caption(r, "icons: A8 masks tinted at runtime (40 px, then 32 px, then 72 px)");
  int n = 0, x = 24, y = 44;
  for (int i = 0; i < TAB5_ICON_COUNT; i++) {
    if (tab5_icons[i].size != 40) continue;
    img(r, tab5_icons[i].name, 40, (n % 3 == 0) ? C_AMBER : (n % 3 == 1) ? C_SKY : C_MINT, x, y);
    x += 60;
    if (++n % 20 == 0) { x = 24; y += 60; }
  }
  x = 24; y = 190; n = 0;
  for (int i = 0; i < TAB5_ICON_COUNT; i++) {
    if (tab5_icons[i].size != 32) continue;
    img(r, tab5_icons[i].name, 32, C_TEXT, x, y);
    x += 60;
    if (++n % 20 == 0) { x = 24; y += 52; }
  }
  img(r, "spinner", 72, C_AMBER, 24, 330);
  img(r, "check", 72, C_MINT, 120, 330);
  img(r, "fan", 72, C_SKY, 216, 330);
  text(r, "Colour tints: amber / sky / mint / violet / coral", &tab5_inter_m_26, C_DIM, 340, 346);
  const lv_color_t tints[] = {C_AMBER, C_SKY, C_MINT, C_VIOLET, C_CORAL};
  for (int i = 0; i < 5; i++) img(r, "light", 40, tints[i], 340 + i * 60, 390);
}

static void scene_clock(lv_obj_t* r) {
  caption(r, "ambient clock: Inter Text Medium 210 px (top) and Inter Display Medium 210 px (bottom)");
  text(r, "12:25 AM", &tab5_clock_m_210, lv_color_hex(0xCFD5E2), 60, 50);
  text(r, "12:25 AM", &tab5_clock_disp_210, lv_color_hex(0xCFD5E2), 60, 330);
}

static void scene_tiles(lv_obj_t* r) {
  caption(r, "tiles: dashboard tile style, 356 x 148, three per row");
  const char* names[] = {"Dinning table side", "Core 400S purifier", "Qrevo S Pro", "Hue Essential lamp 2", "Soundwave", "Front door"};
  const char* ic[] = {"light", "fan", "vac", "light", "tv", "door"};
  const char* st[] = {"On · 80%", "Auto · PM2.5 1", "Cleaning", "Off", "Playing · Evening Jazz", "Closed"};
  const lv_color_t col[] = {C_AMBER, C_SKY, C_MINT, C_DIM, C_VIOLET, C_CORAL};
  for (int i = 0; i < 6; i++) {
    lv_obj_t* t = tile(r, 24 + (i % 3) * 370, 60 + (i / 3) * 164, ic[i], names[i], st[i], col[i]);
    if (i != 3 && i != 5) lv_obj_add_state(t, LV_STATE_CHECKED);
  }
}

// ---- animation scenes --------------------------------------------------------------------------
static lv_obj_t* g_tiles[6];

static void toggle_timer(lv_timer_t* t) {
  lv_obj_t* o = (lv_obj_t*)lv_timer_get_user_data(t);
  if (lv_obj_has_state(o, LV_STATE_CHECKED)) lv_obj_remove_state(o, LV_STATE_CHECKED);
  else lv_obj_add_state(o, LV_STATE_CHECKED);
}

static void scene_tile_toggle(lv_obj_t* r) {
  caption(r, "anim: tile state change, 350 ms cross-fade of background, border and glow");
  const char* ic[] = {"light", "light", "light", "light", "light", "light"};
  for (int i = 0; i < 6; i++) {
    g_tiles[i] = tile(r, 24 + (i % 3) * 370, 60 + (i / 3) * 164, ic[i], "Bedside lamp", "On · 60%", C_AMBER);
    lv_timer_t* t = add_timer(toggle_timer, 700 + i * 90, g_tiles[i]);
    (void)t;
  }
}

static lv_obj_t* g_sheet; static lv_obj_t* g_scrim;
static void sheet_cycle(lv_timer_t*) {
  static bool open = false;
  open = !open;
  lv_anim_delete(g_sheet, nullptr);
  lv_anim_delete(g_scrim, nullptr);
  run(g_sheet, a_ty, lv_obj_get_style_translate_y(g_sheet, LV_PART_MAIN), open ? 0 : 480, 300, 1, false, lv_anim_path_ease_out);
  run(g_scrim, a_opa, lv_obj_get_style_opa(g_scrim, LV_PART_MAIN), open ? 160 : 0, 300, 1, false, lv_anim_path_ease_out);
}

static void scene_sheet(lv_obj_t* r) {
  caption(r, "anim: control sheet slides up 300 ms over a fading scrim, repeats");
  const char* names[] = {"Dinning table side", "Core 400S purifier", "Qrevo S Pro"};
  for (int i = 0; i < 3; i++) tile(r, 24 + i * 370, 60 + 0, "light", names[i], "On · 80%", C_AMBER);
  for (int i = 0; i < 3; i++) tile(r, 24 + i * 370, 224, "fan", names[i], "Off", C_SKY);
  g_scrim = box(r, 0, 0, 1280, 720, lv_color_hex(0x05070B));
  lv_obj_set_style_opa(g_scrim, 0, 0);
  g_sheet = box(r, 0, 240, 1280, 480, C_SURF1, 32);
  lv_obj_set_style_translate_y(g_sheet, 480, 0);
  text(g_sheet, "Dinning table side", &tab5_inter_b_32, C_TEXT, 40, 28);
  text(g_sheet, "Living Room · On", &tab5_inter_m_22, C_DIM, 40, 72);
  text(g_sheet, "Brightness", &tab5_inter_b_26, C_TEXT, 40, 140);
  box(g_sheet, 40, 190, 700, 22, C_AMBER, 11);
  text(g_sheet, "Color temperature", &tab5_inter_b_26, C_TEXT, 40, 260);
  box(g_sheet, 40, 310, 700, 22, C_SURF3, 11);
  add_timer(sheet_cycle, 1400, nullptr);
  sheet_cycle(nullptr);
}

static void scene_rise(lv_obj_t* r) {
  caption(r, "anim: view change, content rises 22 px while fading in (300 ms), repeats");
  lv_obj_t* c = box(r, 0, 40, 1280, 680, C_BG);
  const char* names[] = {"Dinning table side", "Core 400S purifier", "Qrevo S Pro", "Hue Essential lamp 2", "Soundwave", "Front door"};
  for (int i = 0; i < 6; i++) tile(c, 24 + (i % 3) * 370, 20 + (i / 3) * 164, "light", names[i], "On · 80%", C_AMBER);
  run(c, a_ty, 22, 0, 300, LV_ANIM_REPEAT_INFINITE);
  run(c, a_opa, 0, 255, 300, LV_ANIM_REPEAT_INFINITE);
}

static void scene_spinners(lv_obj_t* r) {
  caption(r, "anim: spinners, 1 s linear: arc widget and rotating icon masks");
  lv_obj_t* arc = lv_arc_create(r);
  lv_obj_set_size(arc, 160, 160);
  lv_obj_set_pos(arc, 60, 100);
  lv_arc_set_bg_angles(arc, 0, 270);
  lv_arc_set_range(arc, 0, 100);
  lv_arc_set_value(arc, 100);
  lv_obj_remove_style(arc, nullptr, LV_PART_KNOB);
  lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_color(arc, C_AMBER, LV_PART_INDICATOR);
  lv_obj_set_style_arc_width(arc, 14, LV_PART_INDICATOR);
  lv_obj_set_style_arc_width(arc, 14, LV_PART_MAIN);
  lv_obj_set_style_arc_color(arc, C_SURF3, LV_PART_MAIN);
  run(arc, a_arc, 0, 360, 1000, LV_ANIM_REPEAT_INFINITE, false, lv_anim_path_linear);
  lv_obj_t* s = img(r, "spinner", 72, C_AMBER, 300, 144);
  run(s, a_rot, 0, 3600, 1000, LV_ANIM_REPEAT_INFINITE, false, lv_anim_path_linear);
  lv_obj_t* s2 = img(r, "spinner", 40, C_SKY, 440, 160);
  run(s2, a_rot, 0, 3600, 1000, LV_ANIM_REPEAT_INFINITE, false, lv_anim_path_linear);
  text(r, "Joining HomeNet-5G…", &tab5_inter_b_32, C_TEXT, 60, 330);
}

static void scene_fans(lv_obj_t* r) {
  caption(r, "anim: fan icons spin at different speeds (3.2 s down to 1.6 s per turn)");
  for (int i = 0; i < 6; i++) {
    lv_obj_t* t = tile(r, 24 + (i % 3) * 370, 60 + (i / 3) * 164, "fan", "Core 400S purifier", "Auto · PM2.5 1", C_SKY);
    lv_obj_add_state(t, LV_STATE_CHECKED);
    lv_obj_t* ic = lv_obj_get_child(t, 0);
    run(ic, a_rot, 0, 3600, 3200 - i * 300, LV_ANIM_REPEAT_INFINITE, false, lv_anim_path_linear);
  }
}

static void scene_pulse_eq(lv_obj_t* r) {
  caption(r, "anim: cleaning pulse ring (1.6 s) and media equaliser bars (0.5 to 0.9 s)");
  for (int i = 0; i < 3; i++) {
    lv_obj_t* ring = lv_obj_create(r);
    lv_obj_remove_style_all(ring);
    lv_obj_set_size(ring, 60, 60);
    lv_obj_set_pos(ring, 80 + i * 120, 120);
    lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(ring, 3, 0);
    lv_obj_set_style_border_color(ring, C_MINT, 0);
    lv_obj_set_style_transform_pivot_x(ring, 30, 0);
    lv_obj_set_style_transform_pivot_y(ring, 30, 0);
    run(ring, a_ring, 0, 100, 1600, LV_ANIM_REPEAT_INFINITE, false, lv_anim_path_ease_out, i * 500);
  }
  for (int t = 0; t < 4; t++)
    for (int b = 0; b < 3; b++) {
      lv_obj_t* bar = box(r, 620 + t * 140 + b * 14, 120, 8, 40, C_VIOLET, 4);
      lv_obj_set_style_transform_pivot_y(bar, 40, 0);
      lv_obj_set_y(bar, 120);
      lv_obj_set_style_translate_y(bar, 0, 0);
      run(bar, a_h, 10, 60, 500 + b * 200 + t * 30, LV_ANIM_REPEAT_INFINITE, true, lv_anim_path_ease_in_out, b * 100);
    }
}

static void scene_bar(lv_obj_t* r) {
  caption(r, "anim: brightness bar tween (300 ms) on 6 tiles");
  for (int i = 0; i < 6; i++) {
    lv_obj_t* t = tile(r, 24 + (i % 3) * 370, 60 + (i / 3) * 164, "light", "Bedside lamp", "On · 60%", C_AMBER);
    lv_obj_add_state(t, LV_STATE_CHECKED);
    lv_obj_t* bar = box(t, 0, 140, 40, 6, C_AMBER);
    run(bar, a_w, 40, 352, 300, LV_ANIM_REPEAT_INFINITE, true, lv_anim_path_ease_in_out, i * 120);
  }
}

static void scene_wobble(lv_obj_t* r) {
  caption(r, "anim: edit mode, tiles rotate +-0.8 degrees every 280 ms (transform layers, worst case)");
  for (int i = 0; i < 6; i++) {
    lv_obj_t* t = tile(r, 24 + (i % 3) * 370, 60 + (i / 3) * 164, "light", "Bedside lamp", "On · 60%", C_AMBER);
    lv_obj_add_state(t, LV_STATE_CHECKED);
    run(t, a_rot, -8, 8, 280, LV_ANIM_REPEAT_INFINITE, true, lv_anim_path_ease_in_out, i * 40);
  }
}

static lv_obj_t* g_banner;
static void banner_cycle(lv_timer_t*) {
  static bool down = false;
  down = !down;
  run(g_banner, a_ty, lv_obj_get_style_translate_y(g_banner, LV_PART_MAIN), down ? 0 : -120, 350, 1, false, lv_anim_path_ease_out);
}
static void scene_banner(lv_obj_t* r) {
  caption(r, "anim: alert banner drops in 350 ms over live tiles");
  for (int i = 0; i < 6; i++) tile(r, 24 + (i % 3) * 370, 150 + (i / 3) * 164, "door", "Front door", "Closed", C_CORAL);
  g_banner = box(r, 24, 0, 1232, 96, C_CORAL, 24);
  lv_obj_set_style_translate_y(g_banner, -120, 0);
  img(g_banner, "alert", 40, lv_color_hex(0x1A0B05), 24, 28);
  text(g_banner, "Front door opened", &tab5_inter_b_26, lv_color_hex(0x1A0B05), 84, 14);
  text(g_banner, "Entrance · just now", &tab5_inter_m_22, lv_color_hex(0x1A0B05), 84, 52);
  add_timer(banner_cycle, 1300, nullptr);
  banner_cycle(nullptr);
}

static void scene_scroll(lv_obj_t* r) {
  caption(r, "anim: scrolling a long device list (30 tiles) up and down");
  lv_obj_t* list = box(r, 0, 40, 1280, 680, C_BG);
  lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(list, LV_DIR_VER);
  for (int i = 0; i < 30; i++) {
    lv_obj_t* t = tile(list, 24 + (i % 3) * 370, 12 + (i / 3) * 164, "light", "Hallway lamp", "On · 40%", C_AMBER);
    if (i % 2) lv_obj_add_state(t, LV_STATE_CHECKED);
  }
  lv_obj_set_scroll_snap_y(list, LV_SCROLL_SNAP_NONE);
  struct S { static void y(void* o, int32_t v) { lv_obj_scroll_to_y((lv_obj_t*)o, v, LV_ANIM_OFF); } };
  run(list, S::y, 0, 1100, 1800, LV_ANIM_REPEAT_INFINITE, true, lv_anim_path_ease_in_out);
}

static void scene_stress(lv_obj_t* r) {
  caption(r, "anim: everything at once, the worst case for the home screen");
  for (int i = 0; i < 6; i++) {
    lv_obj_t* t = tile(r, 24 + (i % 3) * 370, 60 + (i / 3) * 164, i % 2 ? "fan" : "light", "Core 400S purifier", "Auto · PM2.5 1", i % 2 ? C_SKY : C_AMBER);
    lv_obj_add_state(t, LV_STATE_CHECKED);
    run(t, a_rot, -8, 8, 280, LV_ANIM_REPEAT_INFINITE, true, lv_anim_path_ease_in_out, i * 40);
    run(lv_obj_get_child(t, 0), a_rot, 0, 3600, 2000, LV_ANIM_REPEAT_INFINITE, false, lv_anim_path_linear);
    add_timer(toggle_timer, 900 + i * 110, t);
  }
  lv_obj_t* s = img(r, "spinner", 72, C_AMBER, 1100, 420);
  run(s, a_rot, 0, 3600, 1000, LV_ANIM_REPEAT_INFINITE, false, lv_anim_path_linear);
  for (int b = 0; b < 3; b++) {
    lv_obj_t* bar = box(r, 1000 + b * 14, 420, 8, 40, C_VIOLET, 4);
    run(bar, a_h, 10, 60, 500 + b * 200, LV_ANIM_REPEAT_INFINITE, true, lv_anim_path_ease_in_out);
  }
}

// Interactive: tap anywhere. Logged by the runner as touch counts.
static void scene_touch(lv_obj_t* r) {
  caption(r, "touch: tap and drag anywhere, press the buttons and drag the slider (10 s)");
  lv_obj_t* sl = lv_slider_create(r);
  lv_obj_set_size(sl, 700, 22);
  lv_obj_set_pos(sl, 60, 160);
  lv_slider_set_value(sl, 60, LV_ANIM_OFF);
  lv_obj_set_style_bg_color(sl, C_SURF3, LV_PART_MAIN);
  lv_obj_set_style_bg_color(sl, C_AMBER, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(sl, lv_color_hex(0xFFFFFF), LV_PART_KNOB);
  lv_obj_set_style_pad_all(sl, 14, LV_PART_KNOB);
  for (int i = 0; i < 4; i++) {
    lv_obj_t* b = lv_button_create(r);
    lv_obj_set_pos(b, 60 + i * 190, 300);
    lv_obj_set_size(b, 170, 88);
    lv_obj_set_style_bg_color(b, C_SURF3, 0);
    lv_obj_set_style_bg_color(b, C_AMBER, LV_STATE_PRESSED);
    lv_obj_set_style_radius(b, 20, 0);
    lv_obj_t* l = lv_label_create(b);
    lv_label_set_text_fmt(l, "Button %d", i + 1);
    lv_obj_set_style_text_font(l, &tab5_inter_b_26, 0);
    lv_obj_center(l);
  }
  text(r, "Tap targets here are 88 px tall (7.6 mm)", &tab5_inter_m_26, C_DIM, 60, 420);
}


static void a_tx(void* o, int32_t v) { lv_obj_set_style_translate_x((lv_obj_t*)o, v, 0); }

static void scene_rise_move_only(lv_obj_t* r) {
  caption(r, "anim: view change variant, content rises 22 px, no fade (300 ms), repeats");
  lv_obj_t* c = box(r, 0, 40, 1280, 680, C_BG);
  const char* names[] = {"Dinning table side", "Core 400S purifier", "Qrevo S Pro", "Hue Essential lamp 2", "Soundwave", "Front door"};
  for (int i = 0; i < 6; i++) tile(c, 24 + (i % 3) * 370, 20 + (i / 3) * 164, "light", names[i], "On · 80%", C_AMBER);
  run(c, a_ty, 22, 0, 300, LV_ANIM_REPEAT_INFINITE);
}

static void scene_wobble_shift(lv_obj_t* r) {
  caption(r, "anim: edit mode variant, tiles shift +-3 px sideways every 140 ms (no rotation)");
  for (int i = 0; i < 6; i++) {
    lv_obj_t* t = tile(r, 24 + (i % 3) * 370, 60 + (i / 3) * 164, "light", "Bedside lamp", "On · 60%", C_AMBER);
    lv_obj_add_state(t, LV_STATE_CHECKED);
    run(t, a_tx, -3, 3, 140, LV_ANIM_REPEAT_INFINITE, true, lv_anim_path_ease_in_out, i * 25);
  }
}

static void scene_fans_flat(lv_obj_t* r) {
  caption(r, "anim: fan variant, same icons rotating on 6 flat tiles (no glow, no checked state)");
  for (int i = 0; i < 6; i++) {
    lv_obj_t* t = tile(r, 24 + (i % 3) * 370, 60 + (i / 3) * 164, "fan", "Core 400S purifier", "Auto · PM2.5 1", C_SKY);
    run(lv_obj_get_child(t, 0), a_rot, 0, 3600, 3200 - i * 300, LV_ANIM_REPEAT_INFINITE, false, lv_anim_path_linear);
  }
}

// ======================= variants from the motion-alternatives mockup =============================
static void a_imgopa(void* o, int32_t v) { lv_obj_set_style_image_opa((lv_obj_t*)o, v, 0); }

// Edit chrome: outline, x badge, grip. LVGL has no dashed borders, so the outline is solid here.
static lv_obj_t* edit_chrome(lv_obj_t* t) {
  lv_obj_t* o = lv_obj_create(t);
  lv_obj_remove_style_all(o);
  lv_obj_set_pos(o, 9, 9);
  lv_obj_set_size(o, 334, 126);
  lv_obj_set_style_radius(o, 16, 0);
  lv_obj_set_style_border_width(o, 2, 0);
  lv_obj_set_style_border_color(o, C_AMBER, 0);
  lv_obj_set_style_border_opa(o, LV_OPA_70, 0);
  lv_obj_remove_flag(o, (lv_obj_flag_t)(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
  lv_obj_t* b = box(t, 288, 8, 56, 56, C_CORAL, LV_RADIUS_CIRCLE);
  lv_obj_set_style_transform_pivot_x(b, 28, 0);
  lv_obj_set_style_transform_pivot_y(b, 28, 0);
  img(b, "close", 32, lv_color_hex(0x1A0B05), 12, 12);
  for (int i = 0; i < 3; i++) box(t, 298, 104 + i * 9, 34, 3, C_DIM, 1);
  return b;
}

static lv_obj_t* g_et[6];
static int g_lift = -1, g_lift_n = 0;
static void lift_timer(lv_timer_t*) {
  if (g_lift >= 0) {
    run(g_et[g_lift], a_scale, 266, 256, 160, 1);
    lv_obj_set_style_border_color(g_et[g_lift], C_SURF2, 0);
    for (int i = 0; i < 6; i++) if (i != g_lift) run(g_et[i], a_opa, 140, 255, 160, 1);
    g_lift = -1;
  } else {
    g_lift = g_lift_n++ % 6;
    lv_obj_move_foreground(g_et[g_lift]);
    lv_obj_set_style_border_color(g_et[g_lift], C_AMBER, 0);
    run(g_et[g_lift], a_scale, 256, 266, 160, 1);
    for (int i = 0; i < 6; i++) if (i != g_lift) run(g_et[i], a_opa, 255, 140, 160, 1);
  }
}

static void scene_edit_variant(lv_obj_t* r, bool pulse) {
  caption(r, pulse ? "edit mode D: static chrome, badges pulse (600 ms), one tile picked up every 1.4 s"
                   : "edit mode C: static chrome, one tile picked up (scale 1.04, others dimmed) every 1.4 s");
  g_lift = -1;
  for (int i = 0; i < 6; i++) {
    lv_obj_t* t = tile(r, 24 + (i % 3) * 370, 60 + (i / 3) * 164, "light", "Bedside lamp", "On · 60%", C_AMBER);
    lv_obj_add_state(t, LV_STATE_CHECKED);
    g_et[i] = t;
    lv_obj_t* badge = edit_chrome(t);
    if (pulse) run(badge, a_scale, 225, 277, 600, LV_ANIM_REPEAT_INFINITE, true, lv_anim_path_ease_in_out, i * 60);
  }
  add_timer(lift_timer, 700, nullptr);
}
static void scene_edit_chrome(lv_obj_t* r) { scene_edit_variant(r, false); }
static void scene_edit_pulse(lv_obj_t* r) { scene_edit_variant(r, true); }

// Halo: a 416 x 208 alpha image (tile plus 30 px falloff), tinted at runtime and drawn behind each tile.
static lv_draw_buf_t* g_halo = nullptr;
static const lv_image_dsc_t* halo_src() {
  if (g_halo) return (const lv_image_dsc_t*)g_halo;
  const int W = 416, H = 208, R = 24;
  g_halo = lv_draw_buf_create(W, H, LV_COLOR_FORMAT_A8, 0);
  const float hx = 178 - R, hy = 74 - R;  // half extents of the inner rectangle of the rounded tile
  for (int y = 0; y < H; y++) {
    uint8_t* row = (uint8_t*)lv_draw_buf_goto_xy(g_halo, 0, y);
    for (int x = 0; x < W; x++) {
      float dx = fabsf(x - W / 2 + 0.5f) - hx, dy = fabsf(y - H / 2 + 0.5f) - hy;
      float ox = dx > 0 ? dx : 0, oy = dy > 0 ? dy : 0;
      float d = sqrtf(ox * ox + oy * oy) - R;  // distance outside the tile edge
      float a = d <= 0 ? 1.0f : 1.0f - d / 30.0f;
      if (a < 0) a = 0;
      row[x] = (uint8_t)(a * a * 255.0f);
    }
  }
  return (const lv_image_dsc_t*)g_halo;
}

struct Var { lv_obj_t* tile; lv_obj_t* fx; int mode; };
static Var g_var[6];
static void var_set(Var* v, bool on) {
  if (on) lv_obj_add_state(v->tile, LV_STATE_CHECKED); else lv_obj_remove_state(v->tile, LV_STATE_CHECKED);
  if (v->mode == 0) run(v->fx, a_imgopa, lv_obj_get_style_image_opa(v->fx, LV_PART_MAIN), on ? 90 : 0, 350, 1, false, lv_anim_path_ease_in_out);
  else run(v->fx, a_opa, lv_obj_get_style_opa(v->fx, LV_PART_MAIN), on ? 255 : 0, 300, 1, false, lv_anim_path_ease_in_out);
}
static void var_timer(lv_timer_t* t) {
  Var* v = (Var*)lv_timer_get_user_data(t);
  var_set(v, !lv_obj_has_state(v->tile, LV_STATE_CHECKED));
}

// mode 0 = halo, 1 = stripe. fans = icons spin on every tile instead of toggling quickly.
static void scene_active_variant(lv_obj_t* r, int mode, bool fans) {
  caption(r, mode == 0 ? (fans ? "active D/halo: halo images behind tiles, fan icons spinning"
                               : "active C: pre-rendered halo, tiles toggle every 0.7 s")
                       : (fans ? "active D/stripe: accent stripe, fan icons spinning"
                               : "active D: accent stripe, tiles toggle every 0.7 s"));
  if (mode == 0) {  // halos first so every tile draws over them
    for (int i = 0; i < 6; i++) {
      lv_obj_t* h = lv_image_create(r);
      lv_image_set_src(h, halo_src());
      lv_obj_set_pos(h, 24 + (i % 3) * 370 - 30, 60 + (i / 3) * 164 - 30);
      lv_obj_set_style_image_recolor(h, C_AMBER, 0);
      lv_obj_set_style_image_recolor_opa(h, LV_OPA_COVER, 0);
      lv_obj_set_style_image_opa(h, fans ? 90 : 0, 0);
      g_var[i].fx = h;
    }
  }
  for (int i = 0; i < 6; i++) {
    lv_obj_t* t = tile(r, 24 + (i % 3) * 370, 60 + (i / 3) * 164, fans ? "fan" : "light", "Bedside lamp", "On · 60%", fans ? C_SKY : C_AMBER);
    g_var[i].tile = t;
    g_var[i].mode = mode;
    if (mode == 1) {
      lv_obj_t* st = box(t, 0, 22, 8, 100, fans ? C_SKY : C_AMBER, 4);
      lv_obj_set_style_opa(st, fans ? 255 : 0, 0);
      g_var[i].fx = st;
    }
    if (fans) {
      lv_obj_add_state(t, LV_STATE_CHECKED);
      run(lv_obj_get_child(t, 0), a_rot, 0, 3600, 3200 - i * 300, LV_ANIM_REPEAT_INFINITE, false, lv_anim_path_linear);
    } else {
      add_timer(var_timer, 700 + i * 90, &g_var[i]);
    }
  }
}
static void scene_toggle_halo(lv_obj_t* r) { scene_active_variant(r, 0, false); }
static void scene_toggle_stripe(lv_obj_t* r) { scene_active_variant(r, 1, false); }
static void scene_fans_halo(lv_obj_t* r) { scene_active_variant(r, 0, true); }
static void scene_fans_stripe(lv_obj_t* r) { scene_active_variant(r, 1, true); }

// View change: swap the content of the whole area every second.
struct TD { const char* ic; const char* nm; const char* st; lv_color_t col; bool on; };
static const TD kSet1[6] = {{"light", "Dinning table side", "On · 80%", C_AMBER, true}, {"fan", "Core 400S purifier", "Auto · PM2.5 1", C_SKY, true},
                            {"vac", "Qrevo S Pro", "Cleaning", C_MINT, true},           {"light", "Hue Essential lamp 2", "Off", C_AMBER, false},
                            {"tv", "Soundwave", "Playing · Evening Jazz", C_VIOLET, true}, {"door", "Front door", "Closed", C_CORAL, false}};
static const TD kSet2[6] = {{"light", "Kitchen ceiling", "On · 100%", C_AMBER, true}, {"light", "Sink side left", "On · 70%", C_AMBER, true},
                            {"light", "Stove side", "Off", C_AMBER, false},          {"fan", "Range hood", "Off", C_SKY, false},
                            {"light", "Pantry", "Off", C_AMBER, false},              {"door", "Back door", "Closed", C_CORAL, false}};
static lv_obj_t* g_view;
static bool g_flip;
static int g_view_mode;
static uint32_t g_tint[6][2];  // target bg, target border
static void a_tint(lv_anim_t* a, int32_t v) {
  const uint32_t* tg = (const uint32_t*)a->user_data;
  lv_obj_t* o = (lv_obj_t*)a->var;
  lv_obj_set_style_bg_color(o, lv_color_mix(lv_color_hex(tg[0]), lv_color_hex(0x0D1017), v), 0);
  lv_obj_set_style_border_color(o, lv_color_mix(lv_color_hex(tg[1]), lv_color_hex(0x0D1017), v), 0);
}
static void build_view(lv_timer_t*) {
  lv_obj_clean(g_view);
  g_flip = !g_flip;
  const TD* s = g_flip ? kSet2 : kSet1;
  for (int i = 0; i < 6; i++) {
    lv_obj_t* t = tile(g_view, 24 + (i % 3) * 370, 20 + (i / 3) * 164, s[i].ic, s[i].nm, s[i].st, s[i].col);
    if (s[i].on) lv_obj_add_state(t, LV_STATE_CHECKED);
    if (g_view_mode == 0) {
      g_tint[i][0] = s[i].on ? 0x2A2417 : 0x1B202B;
      g_tint[i][1] = s[i].on ? 0x8C6420 : 0x1B202B;
      lv_obj_set_style_bg_color(t, lv_color_hex(0x0D1017), 0);
      lv_obj_set_style_border_color(t, lv_color_hex(0x0D1017), 0);
      lv_anim_t an;
      lv_anim_init(&an);
      lv_anim_set_var(&an, t);
      lv_anim_set_custom_exec_cb(&an, a_tint);
      lv_anim_set_values(&an, 0, 255);
      lv_anim_set_duration(&an, 220);
      lv_anim_set_delay(&an, i * 45);
      lv_anim_set_path_cb(&an, lv_anim_path_ease_out);
      lv_anim_set_user_data(&an, g_tint[i]);
      lv_anim_start(&an);
    }
  }
}
static void scene_view(lv_obj_t* r, int mode) {
  caption(r, mode == 0 ? "view change C: instant swap, tile surfaces tint in 45 ms apart (220 ms each), every 1 s"
                       : "view change D: instant swap of the whole content area, every 1 s");
  g_view = box(r, 0, 40, 1280, 680, C_BG);
  g_view_mode = mode;
  g_flip = false;
  build_view(nullptr);
  add_timer(build_view, 1000, nullptr);
}
static void scene_view_stagger(lv_obj_t* r) { scene_view(r, 0); }
static void scene_view_cut(lv_obj_t* r) { scene_view(r, 1); }

const Scene kScenes[] = {
  {"fonts", 4000, scene_fonts},             {"glyphs", 4000, scene_glyphs},             {"icons", 4000, scene_icons},
  {"clock", 3000, scene_clock},             {"tiles", 3000, scene_tiles},
  // device control sheets (gallery/sheets.cpp)
  {"sh_lamp", 5000, scene_sh_lamp},         {"sh_group", 5000, scene_sh_group},         {"sh_thermostat", 5000, scene_sh_thermostat}, {"sh_thermo_auto", 5000, scene_sh_thermo_auto},
  {"sh_humidifier", 5000, scene_sh_humidifier}, {"sh_purifier", 5000, scene_sh_purifier}, {"sh_vacuum", 5000, scene_sh_vacuum},
  {"sh_media", 5000, scene_sh_media},       {"sh_tv", 5000, scene_sh_tv},               {"sh_door", 5000, scene_sh_door},
  {"sh_plug", 5000, scene_sh_plug},
  {"sh_vac_fade", 5000, scene_sh_vac_fade}, {"sh_vac_cut", 5000, scene_sh_vac_cut},
  // variants from the motion-alternatives mockup (measured first)
  {"edit_chrome", 5000, scene_edit_chrome}, {"edit_pulse", 5000, scene_edit_pulse},
  {"toggle_halo", 4000, scene_toggle_halo}, {"toggle_stripe", 4000, scene_toggle_stripe},
  {"fans_halo", 4000, scene_fans_halo},     {"fans_stripe", 4000, scene_fans_stripe},
  {"view_stagger", 5000, scene_view_stagger}, {"view_cut", 5000, scene_view_cut},
  // earlier baselines
  {"tile_toggle", 4000, scene_tile_toggle}, {"sheet", 4000, scene_sheet},          {"spinners", 3000, scene_spinners},
  {"fans", 4000, scene_fans},               {"pulse_eq", 4000, scene_pulse_eq},    {"brightness_bar", 3000, scene_bar},
  {"wobble_shift", 3000, scene_wobble_shift}, {"alert_banner", 3000, scene_banner}, {"scroll", 5000, scene_scroll},
  {"view_rise", 3000, scene_rise},          {"touch", 10000, scene_touch},
};
const int kSceneCount = sizeof(kScenes) / sizeof(kScenes[0]);

// ---- automated checks --------------------------------------------------------------------------
int run_asset_checks() {
  int fails = 0;
  struct F { const char* name; const lv_font_t* f; };
  const F fonts[] = {
    {"inter_m_22", &tab5_inter_m_22}, {"inter_b_22", &tab5_inter_b_22}, {"inter_m_26", &tab5_inter_m_26}, {"inter_b_26", &tab5_inter_b_26},
    {"inter_m_32", &tab5_inter_m_32}, {"inter_b_32", &tab5_inter_b_32}, {"inter_m_40", &tab5_inter_m_40}, {"inter_b_40", &tab5_inter_b_40},
    {"inter_m_56", &tab5_inter_m_56}, {"inter_b_56", &tab5_inter_b_56}, {"disp_b_40", &tab5_disp_b_40},   {"disp_b_56", &tab5_disp_b_56},
  };
  const uint32_t need[] = {0xB0, 0xB3, 0xB5, 0xB7, 0x2013, 0x2014, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x2190, 0x2191, 0x2192, 0x2193,
                           0x2212, 0x2713, 0xD7, 0xE9, 0xFC, 0xF1, 0x141, 0x161, 0x20AC};
  for (const F& f : fonts) {
    int missing = 0;
    for (uint32_t cp : need) {
      lv_font_glyph_dsc_t g;
      if (!lv_font_get_glyph_dsc(f.f, &g, cp, 0)) { missing++; Serial.printf("[check] FAIL %s missing U+%04X\n", f.name, (unsigned)cp); }
    }
    lv_point_t a, b, c;
    lv_text_get_size(&a, "1111111111", f.f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_text_get_size(&b, "0000000000", f.f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_text_get_size(&c, "8888888888", f.f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    const bool tab = a.x == b.x && b.x == c.x;
    Serial.printf("[check] %s %-11s line_h=%2d  glyphs=%s  digits 1/0/8 width %d/%d/%d (%s)\n", (missing || !tab) ? "FAIL" : "PASS",
                  f.name, (int)lv_font_get_line_height(f.f), missing ? "MISSING" : "ok", (int)a.x, (int)b.x, (int)c.x, tab ? "tabular" : "NOT tabular");
    fails += (missing || !tab);
  }
  const lv_font_t* clocks[] = {&tab5_clock_m_210, &tab5_clock_disp_210};
  for (const lv_font_t* f : clocks) {
    lv_point_t a, b;
    lv_text_get_size(&a, "11:11 AM", f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_text_get_size(&b, "00:00 AM", f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    const bool ok = a.x == b.x;
    Serial.printf("[check] %s clock font line_h=%d, \"11:11 AM\" width %d vs \"00:00 PM\" %d\n", ok ? "PASS" : "FAIL", (int)lv_font_get_line_height(f), (int)a.x, (int)b.x);
    fails += !ok;
  }
  int bad = 0;
  for (int i = 0; i < TAB5_ICON_COUNT; i++) {
    const lv_image_dsc_t* d = tab5_icons[i].img;
    if (d->header.w != tab5_icons[i].size || d->header.h != tab5_icons[i].size || d->data_size != (uint32_t)d->header.w * d->header.h) bad++;
  }
  Serial.printf("[check] %s %d icon images, header size and data length consistent\n", bad ? "FAIL" : "PASS", TAB5_ICON_COUNT);
  fails += bad ? 1 : 0;

  // Contrast of the design tokens (WCAG 1.4.3 text 4.5, 1.4.11 controls 3.0). A change to a token that breaks one fails here.
  struct Pair { const char* what; lv_color_t fg, bg; float need; };
  const Pair pairs[] = {
    {"text on sheet", K_TEXT, K_SHEET, 4.5f},      {"text on surf", K_TEXT, K_SURF, 4.5f},       {"text on raise", K_TEXT, K_RAISE, 4.5f},
    {"dim on sheet", K_DIM, K_SHEET, 4.5f},        {"dim on surf", K_DIM, K_SURF, 4.5f},         {"dim on raise", K_DIM, K_RAISE, 4.5f},
    {"dim on well (tabs)", K_DIM, K_WELL, 4.5f},   {"dark on text (tab pill)", K_DARK, K_TEXT, 4.5f},
    {"dark on amber", K_DARK, K_AMBER, 4.5f},      {"dark on mint", K_DARK, K_MINT, 4.5f},       {"dark on coral", K_DARK, K_CORAL, 4.5f},
    {"dark on sky", K_DARK, K_SKY, 4.5f},          {"dark on violet", K_DARK, K_VIOLET, 4.5f},
    {"mint status on surf", K_MINT, K_SURF, 4.5f}, {"coral status on sheet", K_CORAL, K_SHEET, 4.5f},
    {"outline on sheet", K_EDGE, K_SHEET, 3.0f},   {"outline on surf", K_EDGE, K_SURF, 3.0f},    {"outline on well", K_EDGE, K_WELL, 3.0f},
    {"slider fill amber on raise", K_AMBER, K_RAISE, 3.0f}, {"slider knob on raise", lv_color_white(), K_RAISE, 3.0f},
    {"selected pill on well", K_TEXT, K_WELL, 3.0f},
  };
  int cfail = 0;
  for (const Pair& p : pairs) {
    const float r = ui_contrast(p.fg, p.bg);
    if (r < p.need) { cfail++; Serial.printf("[check] FAIL contrast %-28s %.2f:1 (need %.1f)\n", p.what, r, p.need); }
  }
  Serial.printf("[check] %s %d token contrast pairs (min needed 4.5 text / 3.0 controls)\n", cfail ? "FAIL" : "PASS", (int)(sizeof(pairs) / sizeof(pairs[0])));
  fails += cfail ? 1 : 0;

  fails += sheets_selftest() ? 1 : 0;

  // Pressed feedback: a button and a chip must look different while pressed.
  {
    lv_obj_t* scr = lv_screen_active();
    lv_obj_t* b = ui_button(scr, 0, 0, 200, 80, "x", nullptr, false, K_AMBER, nullptr, nullptr);
    const uint32_t rest = lv_color_to_u32(lv_obj_get_style_bg_color(b, LV_PART_MAIN));
    lv_obj_add_state(b, LV_STATE_PRESSED);
    const uint32_t down = lv_color_to_u32(lv_obj_get_style_bg_color(b, LV_PART_MAIN));
    lv_obj_delete(b);
    const bool ok = rest != down;
    Serial.printf("[check] %s pressed state changes button fill (%06X -> %06X)\n", ok ? "PASS" : "FAIL", (unsigned)(rest & 0xFFFFFF), (unsigned)(down & 0xFFFFFF));
    fails += ok ? 0 : 1;
  }
  return fails;
}
