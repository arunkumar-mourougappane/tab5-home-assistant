#include "ui.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define UI_SLIDER_HIT 29   // extended click area: 22 px track + 2 x 29 = 80 px (6.9 mm)

// ---- helpers ----------------------------------------------------------------------------------------
lv_obj_t* ui_box(lv_obj_t* p, int x, int y, int w, int h, lv_color_t bg, int radius) {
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

lv_obj_t* ui_label(lv_obj_t* p, const char* s, const lv_font_t* f, lv_color_t c, int x, int y) {
  lv_obj_t* l = lv_label_create(p);
  lv_label_set_text(l, s);
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, c, 0);
  lv_obj_set_pos(l, x, y);
  return l;
}

static const lv_image_dsc_t* find_icon(const char* name, int size) {
  for (int i = 0; i < TAB5_ICON_COUNT; i++)
    if (tab5_icons[i].size == size && strcmp(tab5_icons[i].name, name) == 0) return tab5_icons[i].img;
  return nullptr;
}

lv_obj_t* ui_icon(lv_obj_t* p, const char* name, int size, lv_color_t c, int x, int y) {
  lv_obj_t* o = lv_image_create(p);
  lv_image_set_src(o, find_icon(name, size));
  lv_obj_set_style_image_recolor(o, c, 0);
  lv_obj_set_style_image_recolor_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_style_transform_pivot_x(o, size / 2, 0);
  lv_obj_set_style_transform_pivot_y(o, size / 2, 0);
  return o;
}

void ui_icon_set(lv_obj_t* img, const char* name, int size) {
  const lv_image_dsc_t* d = find_icon(name, size);
  if (d) lv_image_set_src(img, d);
}

static void spin_exec(void* o, int32_t v) { lv_obj_set_style_transform_rotation((lv_obj_t*)o, v, 0); }
void ui_anim_spin(lv_obj_t* icon, uint32_t ms) {
  lv_anim_delete(icon, spin_exec);
  if (!ms) return;
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, icon);
  lv_anim_set_exec_cb(&a, spin_exec);
  lv_anim_set_values(&a, 0, 3600);
  lv_anim_set_duration(&a, ms);
  lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
  lv_anim_set_path_cb(&a, lv_anim_path_linear);
  lv_anim_start(&a);
}

int ui_count(lv_obj_t* o) {
  int n = 1;
  const uint32_t c = lv_obj_get_child_count(o);
  for (uint32_t i = 0; i < c; i++) n += ui_count(lv_obj_get_child(o, i));
  return n;
}

static float rel_lum(lv_color_t c) {
  auto f = [](uint8_t v) { const float x = v / 255.0f; return x <= 0.03928f ? x / 12.92f : powf((x + 0.055f) / 1.055f, 2.4f); };
  return 0.2126f * f(c.red) + 0.7152f * f(c.green) + 0.0722f * f(c.blue);
}
float ui_contrast(lv_color_t a, lv_color_t b) {
  const float la = rel_lum(a), lb = rel_lum(b);
  return (fmaxf(la, lb) + 0.05f) / (fminf(la, lb) + 0.05f);
}

int ui_audit(lv_obj_t* o, int min_px, void (*report)(lv_obj_t*, int, int)) {
  int n = 0;
  if (lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE)) {
    int w = lv_obj_get_style_width(o, LV_PART_MAIN), h = lv_obj_get_style_height(o, LV_PART_MAIN);
    if (!LV_COORD_IS_SPEC(w) && !LV_COORD_IS_SPEC(h)) {
      if (lv_obj_check_type(o, &lv_slider_class)) { w += 2 * UI_SLIDER_HIT; h += 2 * UI_SLIDER_HIT; }
      if (w < min_px || h < min_px) { n++; if (report) report(o, w, h); }
    }
  }
  const uint32_t c = lv_obj_get_child_count(o);
  for (uint32_t i = 0; i < c; i++) n += ui_audit(lv_obj_get_child(o, i), min_px, report);
  return n;
}

lv_obj_t* ui_backdrop(lv_obj_t* root) {
  lv_obj_t* b = ui_box(root, 0, 0, 1280, 720, K_BG, 0);
  const char* names[] = {"Dinning table side", "Core 400S purifier", "Qrevo S Pro", "Hue Essential lamp 2", "Soundwave", "Front door"};
  const char* ic[] = {"light", "fan", "vac", "light", "tv", "door"};
  for (int i = 0; i < 6; i++) {
    lv_obj_t* t = ui_box(b, 24 + (i % 3) * 370, 24 + (i / 3) * 164, 356, 148, K_SURF, 24);
    ui_icon(t, ic[i], 40, K_AMBER, 16, 12);
    ui_label(t, names[i], &tab5_inter_b_26, K_TEXT, 16, 68);
    ui_label(t, "On · 80%", &tab5_inter_m_22, K_DIM, 16, 102);
  }
  return b;
}

// ---- press scale ------------------------------------------------------------------------------------
static bool g_press_scale_on = true;
static lv_style_transition_dsc_t g_press_tr;
static bool g_press_tr_ready = false;
void ui_press_scale_enable(bool on) { g_press_scale_on = on; }
bool ui_motion_on() { return g_press_scale_on; }
void ui_press_scale(lv_obj_t* o) {
  if (!g_press_tr_ready) {
    static const lv_style_prop_t props[] = {LV_STYLE_TRANSFORM_SCALE_X, LV_STYLE_TRANSFORM_SCALE_Y, LV_STYLE_PROP_INV};
    lv_style_transition_dsc_init(&g_press_tr, props, lv_anim_path_ease_out, 120, 0, nullptr);
    g_press_tr_ready = true;
  }
  const int on = g_press_scale_on;
  lv_obj_set_style_transform_pivot_x(o, lv_obj_get_width(o) / 2, 0);
  lv_obj_set_style_transform_pivot_y(o, lv_obj_get_height(o) / 2, 0);
  lv_obj_set_style_transform_scale_x(o, on ? 248 : 256, LV_STATE_PRESSED);   // 248 / 256 = 0.97
  lv_obj_set_style_transform_scale_y(o, on ? 248 : 256, LV_STATE_PRESSED);
  lv_obj_set_style_transition(o, on ? &g_press_tr : nullptr, 0);
}

// ---- buttons ----------------------------------------------------------------------------------------
// Fill, outline and pressed fill in one place. Resting controls get the K_EDGE outline (1.4.11);
// filled ones (selected / primary) blend it into the fill. Pressing lightens the fill.
static void paint(lv_obj_t* b, lv_color_t bg, lv_color_t edge, bool outline = true) {
  lv_obj_set_style_bg_color(b, bg, 0);
  lv_obj_set_style_border_width(b, outline ? 2 : 0, 0);
  lv_obj_set_style_border_color(b, edge, 0);
  lv_obj_set_style_bg_color(b, lv_color_lighten(bg, 44), LV_STATE_PRESSED);
  lv_obj_set_style_border_color(b, lv_color_lighten(edge, 44), LV_STATE_PRESSED);
}

static void btn_base(lv_obj_t* b, int w, int h, lv_color_t bg, int radius) {
  lv_obj_remove_style_all(b);
  lv_obj_set_size(b, w, h);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(b, radius, 0);
  paint(b, bg, K_EDGE);
  lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(b, 12, 0);
}

lv_obj_t* ui_button(lv_obj_t* p, int x, int y, int w, int h, const char* text, const char* icon, bool primary, lv_color_t accent,
                    lv_event_cb_t cb, void* ud) {
  lv_obj_t* b = lv_obj_create(p);
  btn_base(b, w, h, primary ? accent : K_RAISE, 22);
  if (primary) paint(b, accent, accent, false);
  lv_obj_set_pos(b, x, y);
  lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
  ui_press_scale(b);
  lv_obj_t* im = ui_icon(b, icon ? icon : "check", 32, primary ? K_DARK : K_TEXT, 0, 0);
  if (!icon) lv_obj_add_flag(im, LV_OBJ_FLAG_HIDDEN);
  lv_obj_t* l = lv_label_create(b);
  lv_label_set_text(l, text);
  lv_obj_set_style_text_font(l, &tab5_inter_b_26, 0);
  lv_obj_set_style_text_color(l, primary ? K_DARK : K_TEXT, 0);
  if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
  return b;
}

void ui_button_set(lv_obj_t* b, const char* text, const char* icon, bool primary, lv_color_t accent) {
  lv_obj_t* im = lv_obj_get_child(b, 0);
  lv_obj_t* l = lv_obj_get_child(b, 1);
  if (text) lv_label_set_text(l, text);
  if (icon) { ui_icon_set(im, icon, 32); lv_obj_remove_flag(im, LV_OBJ_FLAG_HIDDEN); }
  lv_obj_set_style_text_color(l, primary ? K_DARK : K_TEXT, 0);
  lv_obj_set_style_image_recolor(im, primary ? K_DARK : K_TEXT, 0);
  if (primary) paint(b, accent, accent, false); else paint(b, K_RAISE, K_EDGE);
}

// ---- selector group -----------------------------------------------------------------------------------
struct GroupCtx { int n; bool multi, well; GroupCb cb; void* ud; lv_color_t accent, base, on_fg, off_fg; lv_obj_t* more; bool sub_first; };

// Selected: accent fill, dark text. Resting: raised fill with outline. Disabled: flat, outline only, and all text stays
// readable (dim at 7:1) because the sub-line ("Not linked") explains why it is disabled.
// Blocked (not available) buttons carry a user flag instead of LV_STATE_DISABLED: LVGL sends no events to a disabled
// object, and a tap that does nothing should be able to say why.
static bool grp_blocked(lv_obj_t* b) { return lv_obj_has_flag(b, LV_OBJ_FLAG_USER_1); }
void (*ui_on_blocked)(lv_obj_t* group, int idx) = nullptr;

static void grp_style(GroupCtx* c, lv_obj_t* btn, bool checked, bool enabled) {
  lv_color_t bg = checked ? c->accent : (enabled ? c->base : K_SHEET);
  lv_obj_set_style_bg_color(btn, bg, 0);
  lv_obj_set_style_bg_color(btn, lv_color_lighten(bg, enabled ? 44 : 0), LV_STATE_PRESSED);
  lv_obj_set_style_border_width(btn, c->well ? 0 : 2, 0);
  lv_obj_set_style_border_color(btn, checked ? c->accent : K_EDGE, 0);
  lv_obj_set_style_border_color(btn, checked ? lv_color_lighten(c->accent, 44) : K_EDGE, LV_STATE_PRESSED);
  const uint32_t n = lv_obj_get_child_count(btn);
  for (uint32_t i = 0; i < n; i++) {
    lv_obj_t* ch = lv_obj_get_child(btn, i);
    const lv_color_t fg = !enabled ? K_DIM : (checked ? c->on_fg : c->off_fg);
    if (lv_obj_check_type(ch, &lv_image_class)) lv_obj_set_style_image_recolor(ch, fg, 0);
    else if (lv_obj_check_type(ch, &lv_label_class)) {
      const bool sub = c->sub_first ? (i + 1 < n && lv_obj_check_type(lv_obj_get_child(btn, i + 1), &lv_label_class))
                                    : (i > 0 && lv_obj_check_type(lv_obj_get_child(btn, i - 1), &lv_label_class));
      lv_obj_set_style_text_color(ch, !enabled ? K_DIM : (checked ? c->on_fg : (sub ? K_DIM : c->off_fg)), 0);
    }
  }
}

static void grp_evt(lv_event_t* e) {
  lv_obj_t* btn = lv_event_get_target_obj(e);
  lv_obj_t* g = lv_obj_get_parent(btn);
  GroupCtx* c = (GroupCtx*)lv_obj_get_user_data(g);
  const int idx = (int)lv_obj_get_index(btn);
  if (grp_blocked(btn)) { if (ui_on_blocked) ui_on_blocked(g, idx); return; }
  bool on = true;
  if (c->multi) {
    on = !lv_obj_has_state(btn, LV_STATE_CHECKED);
    if (on) lv_obj_add_state(btn, LV_STATE_CHECKED); else lv_obj_remove_state(btn, LV_STATE_CHECKED);
    grp_style(c, btn, on, true);
  } else {
    for (int i = 0; i < c->n; i++) {
      lv_obj_t* b = lv_obj_get_child(g, i);
      const bool is = b == btn;
      if (is) lv_obj_add_state(b, LV_STATE_CHECKED); else lv_obj_remove_state(b, LV_STATE_CHECKED);
      grp_style(c, b, is, !grp_blocked(b));
    }
  }
  if (c->cb) c->cb(idx, on, c->ud);
}

// The page arrow at the right end of a scrolling row: it points right while there is more to the right and left once the
// end is reached; a tap moves one page that way.
static void grp_arrow(lv_obj_t* more, lv_obj_t* g) {
  lv_obj_t* img = lv_obj_get_child(more, 0);
  if (img) lv_image_set_rotation(img, lv_obj_get_scroll_right(g) > 8 ? 0 : 1800);
}
static void grp_scroll(lv_event_t* e) {
  lv_obj_t* g = lv_event_get_target_obj(e);
  GroupCtx* c = (GroupCtx*)lv_obj_get_user_data(g);
  if (c && c->more) grp_arrow(c->more, g);
}
static void grp_page(lv_event_t* e) {
  lv_obj_t* g = (lv_obj_t*)lv_event_get_user_data(e);
  const int page = lv_obj_get_width(g) - 100;
  if (lv_obj_get_scroll_right(g) > 8) lv_obj_scroll_by(g, -page, 0, LV_ANIM_ON);
  else lv_obj_scroll_by(g, page, 0, LV_ANIM_ON);
}

static void grp_del(lv_event_t* e) {
  GroupCtx* c = (GroupCtx*)lv_obj_get_user_data(lv_event_get_target_obj(e));
  if (c) lv_free(c);
}

lv_obj_t* ui_group(lv_obj_t* p, const Item* items, int n, int sel, const GroupSpec& s, GroupCb cb, void* ud) {
  const int cols = s.cols > 0 ? s.cols : n;
  const int rows = s.scroll && s.rows > 0 ? s.rows : (n + cols - 1) / cols;
  const int pad = s.well ? 6 : 0;   // from the well's outer edge: its 2 px border plus 4 px; children are placed from inside the border, hence `off`
  const int off = s.well ? pad - 2 : pad;
  int bw = s.bw;
  if (!bw) bw = (s.w - 2 * pad - (cols - 1) * s.gx) / cols;
  // Without a fixed button width the row fills the group to the pixel: the leftover pixels are spread over the buttons (never 3 px short of the edge).
  const bool fill = !s.bw && !s.scroll;
  const int inner = s.w - 2 * pad;
  auto cell_x = [&](int c) { return off + (c * (inner + s.gx) + cols / 2) / cols; };
  const int ch = rows * s.bh + (rows - 1) * s.gy + 2 * pad;
  lv_obj_t* g = s.well ? ui_box(p, s.x, s.y, s.w, ch, K_WELL, 24) : lv_obj_create(p);
  if (!s.well) {
    lv_obj_remove_style_all(g);
    lv_obj_set_pos(g, s.x, s.y);
    lv_obj_set_size(g, s.w, ch);
  }
  if (s.scroll) {
    lv_obj_add_flag(g, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(g, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(g, LV_SCROLLBAR_MODE_OFF);
  } else {
    lv_obj_remove_flag(g, LV_OBJ_FLAG_SCROLLABLE);
  }
  GroupCtx* c = (GroupCtx*)lv_malloc(sizeof(GroupCtx));
  *c = GroupCtx{n, s.multi, s.well, cb, ud, s.accent, s.well ? K_WELL : s.base, s.on_fg, s.off_fg, nullptr, s.sub_first};
  lv_obj_set_user_data(g, c);
  lv_obj_add_event_cb(g, grp_del, LV_EVENT_DELETE, nullptr);
  if (s.well) { lv_obj_set_style_border_width(g, 2, 0); lv_obj_set_style_border_color(g, K_EDGE, 0); }
  else if (!s.scroll) lv_obj_remove_flag(g, LV_OBJ_FLAG_CLICKABLE);
  for (int i = 0; i < n; i++) {
    const int col = s.scroll && s.rows > 0 ? i / rows : i % cols;
    const int row = s.scroll && s.rows > 0 ? i % rows : i / cols;
    lv_obj_t* b = lv_obj_create(g);
    const int bx = fill ? cell_x(col) : off + col * (bw + s.gx);
    const int bwi = fill ? cell_x(col + 1) - s.gx - bx : bw;
    btn_base(b, bwi, s.bh, c->base, s.well ? s.radius - 2 : s.radius);
    lv_obj_set_pos(b, bx, off + row * (s.bh + s.gy));
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLL_CHAIN_HOR);
    if (s.vertical) lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(b, 0, 0);
    if (items[i].icon) ui_icon(b, items[i].icon, items[i].text[0] ? 32 : 40, s.off_fg, 0, 0);   // a symbol alone is drawn larger
    auto make_sub = [&]() {
      lv_obj_t* sl = lv_label_create(b);
      lv_label_set_text(sl, items[i].sub);
      lv_obj_set_style_text_font(sl, &tab5_inter_m_22, 0);
    };
    if (s.sub_first && items[i].sub) make_sub();
    if (items[i].text[0] || !items[i].icon) {   // a symbol alone has no label: an empty one would still take the column gap and push the symbol off centre
      lv_obj_t* l = lv_label_create(b);
      lv_label_set_text(l, items[i].text);
      lv_obj_set_style_text_font(l, s.font, 0);
    }
    if (!s.sub_first && items[i].sub) make_sub();
    if (s.spread) {
      lv_obj_set_flex_align(b, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
      lv_obj_set_style_pad_hor(b, 20, 0);
    }
    lv_obj_add_event_cb(b, grp_evt, LV_EVENT_CLICKED, nullptr);
    const bool on = i == sel;
    if (on) lv_obj_add_state(b, LV_STATE_CHECKED);
    grp_style(c, b, on, true);
  }
  // Scrolling rows: an arrow over the cut-off edge says there is more; it hides at the end.
  const int content = (s.scroll && s.rows > 0 ? (n + rows - 1) / rows : n) * (bw + s.gx);
  if (s.scroll && content > s.w) {
    lv_obj_t* more = ui_box(p, s.x + s.w - 72, s.y, 72, ch, s.fade, 0);
    lv_obj_t* img = ui_icon(more, "chevron", 32, K_TEXT, 20, ch / 2 - 16);
    lv_image_set_pivot(img, 16, 16);
    lv_obj_add_flag(more, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(more, grp_page, LV_EVENT_CLICKED, g);
    c->more = more;
    lv_obj_add_event_cb(g, grp_scroll, LV_EVENT_SCROLL, nullptr);
  }
  return g;
}

void ui_group_set(lv_obj_t* g, int idx, bool on) {
  GroupCtx* c = (GroupCtx*)lv_obj_get_user_data(g);
  for (int i = 0; i < c->n; i++) {
    lv_obj_t* b = lv_obj_get_child(g, i);
    bool st = lv_obj_has_state(b, LV_STATE_CHECKED);
    if (i == idx) st = on; else if (!c->multi) st = false;
    if (st) lv_obj_add_state(b, LV_STATE_CHECKED); else lv_obj_remove_state(b, LV_STATE_CHECKED);
    grp_style(c, b, st, !grp_blocked(b));
  }
}

void ui_group_accent(lv_obj_t* g, lv_color_t accent) {   // the selected item's colour, repainted at once
  GroupCtx* c = (GroupCtx*)lv_obj_get_user_data(g);
  c->accent = accent;
  for (int i = 0; i < c->n; i++) {
    lv_obj_t* b = lv_obj_get_child(g, i);
    grp_style(c, b, lv_obj_has_state(b, LV_STATE_CHECKED), !grp_blocked(b));
  }
}

void ui_group_click(lv_obj_t* g, int idx) { lv_obj_send_event(lv_obj_get_child(g, idx), LV_EVENT_CLICKED, nullptr); }

void ui_group_enable(lv_obj_t* g, int idx, bool en) {
  GroupCtx* c = (GroupCtx*)lv_obj_get_user_data(g);
  lv_obj_t* b = lv_obj_get_child(g, idx);
  if (en) lv_obj_remove_flag(b, LV_OBJ_FLAG_USER_1); else lv_obj_add_flag(b, LV_OBJ_FLAG_USER_1);
  lv_obj_set_style_opa(b, en ? LV_OPA_COVER : LV_OPA_40, 0);
  grp_style(c, b, lv_obj_has_state(b, LV_STATE_CHECKED), en);
}

int ui_group_sel(lv_obj_t* g) {
  GroupCtx* c = (GroupCtx*)lv_obj_get_user_data(g);
  for (int i = 0; i < c->n; i++) if (lv_obj_has_state(lv_obj_get_child(g, i), LV_STATE_CHECKED)) return i;
  return -1;
}

int ui_group_selected(lv_obj_t* g, int* out, int max) {
  GroupCtx* c = (GroupCtx*)lv_obj_get_user_data(g);
  int k = 0;
  for (int i = 0; i < c->n && k < max; i++) if (lv_obj_has_state(lv_obj_get_child(g, i), LV_STATE_CHECKED)) out[k++] = i;
  return k;
}

// ---- sliders --------------------------------------------------------------------------------------------
static lv_color32_t hsv32(int h, float s) {
  h = ((h % 360) + 360) % 360;
  const float c = s, x = c * (1 - fabsf(fmodf(h / 60.0f, 2) - 1)), m = 1 - c;
  float r, g, b;
  if (h < 60) { r = c; g = x; b = 0; } else if (h < 120) { r = x; g = c; b = 0; } else if (h < 180) { r = 0; g = c; b = x; }
  else if (h < 240) { r = 0; g = x; b = c; } else if (h < 300) { r = x; g = 0; b = c; } else { r = c; g = 0; b = x; }
  lv_color32_t o;
  o.red = (uint8_t)((r + m) * 255); o.green = (uint8_t)((g + m) * 255); o.blue = (uint8_t)((b + m) * 255); o.alpha = 255;
  return o;
}

void ui_strip_fill(lv_draw_buf_t* b, int kind, int hue) {
  const int w = b->header.w, h = b->header.h;
  static const struct { float at; uint8_t r, g, b; } K[] = {{0, 255, 157, 60}, {.35f, 255, 215, 166}, {.62f, 255, 255, 255}, {.82f, 207, 224, 255}, {1, 156, 192, 255}};
  const lv_color32_t end = hsv32(hue, 1.0f);
  for (int y = 0; y < h; y++) {
    lv_color32_t* row = (lv_color32_t*)lv_draw_buf_goto_xy(b, 0, y);
    const float dy = fabsf(y + 0.5f - h / 2.0f);
    for (int x = 0; x < w; x++) {
      lv_color32_t c;
      const float f = (float)x / (w - 1);
      if (kind == 0) {
        int k = 0;
        while (k < 3 && f > K[k + 1].at) k++;
        const float t = (f - K[k].at) / (K[k + 1].at - K[k].at);
        c.red = (uint8_t)(K[k].r + (K[k + 1].r - K[k].r) * t);
        c.green = (uint8_t)(K[k].g + (K[k + 1].g - K[k].g) * t);
        c.blue = (uint8_t)(K[k].b + (K[k + 1].b - K[k].b) * t);
      } else if (kind == 1) {
        c = hsv32((int)(f * 359), 1.0f);
      } else {
        c.red = (uint8_t)(255 + (end.red - 255) * f); c.green = (uint8_t)(255 + (end.green - 255) * f); c.blue = (uint8_t)(255 + (end.blue - 255) * f);
      }
      // rounded ends
      const float r = h / 2.0f;
      float ex = x < r ? r - (x + 0.5f) : (x > w - r ? (x + 0.5f) - (w - r) : -1);
      c.alpha = (ex >= 0 && ex * ex + dy * dy > r * r) ? 0 : 255;
      row[x] = c;
    }
  }
}

lv_draw_buf_t* ui_strip(int w, int kind, int hue) {
  lv_draw_buf_t* b = lv_draw_buf_create(w, 22, LV_COLOR_FORMAT_ARGB8888, 0);
  ui_strip_fill(b, kind, hue);
  return b;
}

lv_obj_t* ui_slider(lv_obj_t* p, int x, int y, int w, int min, int max, int val, lv_color_t accent, lv_draw_buf_t* strip,
                    lv_event_cb_t cb, void* ud) {
  lv_obj_t* s = lv_slider_create(p);
  lv_obj_set_pos(s, x, y + 17);
  lv_obj_set_size(s, w, 22);
  lv_slider_set_range(s, min, max);
  lv_slider_set_value(s, val, LV_ANIM_OFF);
  lv_obj_set_ext_click_area(s, UI_SLIDER_HIT);
  lv_obj_set_style_radius(s, 11, LV_PART_MAIN);
  lv_obj_set_style_radius(s, 11, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(s, K_RAISE, LV_PART_MAIN);
  lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(s, accent, LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(s, lv_color_white(), LV_PART_KNOB);
  lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_KNOB);
  lv_obj_set_style_pad_all(s, 15, LV_PART_KNOB);
  lv_obj_set_style_pad_all(s, 19, (lv_style_selector_t)(LV_PART_KNOB | LV_STATE_PRESSED));  // grows under the finger
  lv_obj_set_style_radius(s, LV_RADIUS_CIRCLE, LV_PART_KNOB);
  if (strip) {
    lv_obj_set_style_bg_opa(s, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_bg_image_src(s, strip, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s, LV_OPA_TRANSP, LV_PART_INDICATOR);
  } else {
    lv_obj_set_style_border_width(s, 2, LV_PART_MAIN);   // track outline: 3:1 against the surface
    lv_obj_set_style_border_color(s, K_EDGE, LV_PART_MAIN);
  }
  if (cb) lv_obj_add_event_cb(s, cb, LV_EVENT_VALUE_CHANGED, ud);
  return s;
}

lv_obj_t* ui_lslider(lv_obj_t* p, int x, int y, int w, const char* label, int min, int max, int val, lv_color_t accent,
                     lv_draw_buf_t* strip, lv_event_cb_t cb, void* ud) {
  ui_label(p, label, &tab5_inter_b_26, K_TEXT, x, y);
  lv_obj_t* v = ui_label(p, "", &tab5_inter_b_32, K_TEXT, x + w - 300, y - 3);
  lv_obj_set_width(v, 300);
  lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_t* s = ui_slider(p, x, y + 36, w, min, max, val, accent, strip, cb, ud);
  lv_obj_set_user_data(s, v);
  return s;
}

lv_obj_t* ui_slider_val(lv_obj_t* s) { return (lv_obj_t*)lv_obj_get_user_data(s); }

void ui_slider_set(lv_obj_t* s, int v) {
  lv_slider_set_value(s, v, LV_ANIM_OFF);
  lv_obj_send_event(s, LV_EVENT_VALUE_CHANGED, nullptr);
}

void ui_slider_marker(lv_obj_t* s, int w, int min, int max, int v) {
  const float f = (float)(v - min) / (max - min);
  const int x = lv_obj_get_x(s) + 26 + (int)((w - 52) * f) - 2;
  ui_box(lv_obj_get_parent(s), x, lv_obj_get_y(s) - 9, 4, 40, K_TEXT, 2);
}

// ---- rows ---------------------------------------------------------------------------------------------
static void row_toggle(lv_event_t* e) {
  lv_obj_t* sw = (lv_obj_t*)lv_obj_get_user_data(lv_event_get_target_obj(e));
  if (lv_obj_has_state(sw, LV_STATE_CHECKED)) lv_obj_remove_state(sw, LV_STATE_CHECKED); else lv_obj_add_state(sw, LV_STATE_CHECKED);
  lv_obj_send_event(sw, LV_EVENT_VALUE_CHANGED, nullptr);
}

// The whole 80 px row is the touch target; the switch is only the indicator.
// The word beside the knob: the knob and the track colour alone are not enough (white on the lighter accents is under 3:1), so the state is also written.
static void switch_word(lv_obj_t* sw) {
  lv_obj_t* word = (lv_obj_t*)lv_obj_get_user_data(sw);
  if (!word) return;
  const bool on = lv_obj_has_state(sw, LV_STATE_CHECKED);
  lv_label_set_text(word, on ? "On" : "Off");
  lv_obj_set_style_text_color(word, on ? K_TEXT : K_DIM, 0);
}
static void switch_state_cb(lv_event_t* e) { switch_word(lv_event_get_target_obj(e)); }

lv_obj_t* ui_switch_row(lv_obj_t* p, int x, int y, int w, const char* label, const char* sub, bool on, lv_color_t accent,
                        lv_event_cb_t cb, void* ud) {
  lv_obj_t* r = ui_box(p, x, y, w, 80, K_SURF, 20);
  lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_bg_color(r, lv_color_lighten(K_SURF, 30), LV_STATE_PRESSED);
  ui_label(r, label, &tab5_inter_b_26, K_TEXT, 22, sub ? 8 : 24);
  if (sub) ui_label(r, sub, &tab5_inter_m_22, K_DIM, 22, 42);
  lv_obj_t* sw = lv_switch_create(r);
  lv_obj_set_size(sw, 96, 56);
  lv_obj_set_pos(sw, w - 96 - 20, 12);
  lv_obj_remove_flag(sw, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_bg_color(sw, K_RAISE, LV_PART_MAIN);
  lv_obj_set_style_border_width(sw, 2, LV_PART_MAIN);
  lv_obj_set_style_border_color(sw, K_EDGE, LV_PART_MAIN);
  lv_obj_set_style_bg_color(sw, accent, (lv_style_selector_t)(LV_PART_INDICATOR | LV_STATE_CHECKED));
  lv_obj_set_style_bg_color(sw, lv_color_white(), LV_PART_KNOB);
  lv_obj_set_style_pad_all(sw, -6, LV_PART_KNOB);
  if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
  lv_obj_t* word = ui_label(r, on ? "On" : "Off", &tab5_inter_b_26, on ? K_TEXT : K_DIM, w - 96 - 20 - 12 - 64, 24);
  lv_obj_set_width(word, 64);
  lv_obj_set_style_text_align(word, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_user_data(sw, word);
  lv_obj_add_event_cb(sw, switch_state_cb, LV_EVENT_STATE_CHANGED, nullptr);
  lv_obj_set_user_data(r, sw);
  lv_obj_add_event_cb(r, row_toggle, LV_EVENT_CLICKED, nullptr);
  if (cb) lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, ud);
  return sw;
}

lv_obj_t* ui_stepper_row(lv_obj_t* p, int x, int y, int w, const char* label, lv_event_cb_t cb, void* ud, lv_obj_t** value) {
  lv_obj_t* r = ui_box(p, x, y, w, 88, K_SURF, 20);
  ui_label(r, label, &tab5_inter_b_26, K_TEXT, 22, 28);
  lv_obj_t* dn = ui_button(r, w - 328, 8, 96, 72, "", "minus", false, K_AMBER, cb, ud);
  lv_obj_t* v = ui_label(r, "0", &tab5_inter_b_26, K_TEXT, w - 224, 28);
  lv_obj_set_width(v, 100);
  lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_t* up = ui_button(r, w - 116, 8, 96, 72, "", "plus", false, K_AMBER, cb, ud);
  lv_obj_set_user_data(dn, (void*)(intptr_t)-1);
  lv_obj_set_user_data(up, (void*)(intptr_t)1);
  lv_obj_set_style_radius(dn, 16, 0);
  lv_obj_set_style_radius(up, 16, 0);
  if (value) *value = v;
  return r;
}

lv_obj_t* ui_bar_row(lv_obj_t* p, int x, int y, int w, const char* label, const char* value, int pct, lv_color_t c) {
  lv_obj_t* r = ui_box(p, x, y, w, 84, K_SURF, 20);
  ui_label(r, label, &tab5_inter_b_26, K_TEXT, 22, 8);
  lv_obj_t* v = ui_label(r, value, &tab5_inter_b_26, K_TEXT, w - 222, 8);
  lv_obj_set_width(v, 200);
  lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_t* b = lv_bar_create(r);
  lv_obj_set_pos(b, 22, 54);
  lv_obj_set_size(b, w - 44, 14);
  lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE);   // display only
  lv_bar_set_value(b, pct, LV_ANIM_OFF);
  lv_obj_set_style_bg_color(b, K_RAISE, LV_PART_MAIN);
  lv_obj_set_style_bg_color(b, c, LV_PART_INDICATOR);
  lv_obj_set_style_radius(b, 7, LV_PART_MAIN);
  lv_obj_set_style_radius(b, 7, LV_PART_INDICATOR);
  return b;
}

// ---- sheet frame --------------------------------------------------------------------------------------------
static void close_evt(lv_event_t* e) { sheet_close((Sheet*)lv_event_get_user_data(e)); }

static void tab_cb(int idx, bool, void* ud) {
  Sheet* s = (Sheet*)ud;
  sheet_tab(s, idx);
  if (s->on_tab) s->on_tab(idx);
}

// A sheet opens by appearing this far below its place and settling up, and closes by settling down this far (its scrim is on or off at
// once). It does not travel its whole height: a frame takes 40 to 85 ms, so the slide is only 3 to 4 frames, and over 520 to 640 px the first
// jump was about 280 px. Over 200 px it is about 110 px, then smaller.
static constexpr int kSheetSlide = 200;
Sheet* sheet_new(lv_obj_t* root, const char* icon, lv_color_t icolor, const char* name, const char* const* tabs, int ntabs,
                 void (*on_tab)(int), bool tidy_header) {
  Sheet* s = (Sheet*)lv_malloc(sizeof(Sheet));
  memset(s, 0, sizeof(Sheet));
  s->ntabs = ntabs;
  s->travel = 520;
  s->slide = kSheetSlide;
  s->on_tab = on_tab;
  s->scrim = ui_box(root, 0, 0, 1280, 720, lv_color_hex(0x05070B), 0);
  lv_obj_set_style_opa(s->scrim, 0, 0);
  lv_obj_add_flag(s->scrim, LV_OBJ_FLAG_CLICKABLE);                 // tap outside the sheet closes it
  lv_obj_add_event_cb(s->scrim, close_evt, LV_EVENT_CLICKED, s);
  s->sheet = ui_box(root, 0, 240, 1280, 520, K_SHEET, 32);
  lv_obj_add_flag(s->sheet, LV_OBJ_FLAG_CLICKABLE);                 // swallow taps on empty sheet area
  lv_obj_set_style_translate_y(s->sheet, 520, 0);
  s->icon = ui_icon(s->sheet, icon, 40, icolor, 32, 24);
  s->name = ui_label(s->sheet, name, &tab5_inter_b_32, K_TEXT, 96, 8);
  s->sub = ui_label(s->sheet, "", &tab5_inter_m_22, K_DIM, 96, 52);
  s->status = ui_label(s->sheet, "Connected", &tab5_inter_m_22, K_DIM, 990, 30);
  lv_obj_set_width(s->status, 170);
  lv_obj_set_style_text_align(s->status, LV_TEXT_ALIGN_RIGHT, 0);
  s->dot = ui_box(s->sheet, 966, 37, 14, 14, K_MINT, LV_RADIUS_CIRCLE);
  const int cz = tidy_header ? 76 : 72;                       // close button size
  s->close = ui_box(s->sheet, tidy_header ? 1280 - 32 - cz : 1184, tidy_header ? 6 : 8, cz, cz, K_RAISE, LV_RADIUS_CIRCLE);
  paint(s->close, K_RAISE, K_EDGE);
  lv_obj_add_flag(s->close, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s->close, close_evt, LV_EVENT_CLICKED, s);
  ui_icon(s->close, "close", 32, K_TEXT, (cz - 32) / 2, (cz - 32) / 2);
  if (ntabs > 1) {
    // A tab named "@icon" is the symbol alone (the icon's name after the @); the strip is narrower then.
    Item it[4];
    bool symbols = true;
    for (int i = 0; i < ntabs && i < 4; i++) {
      const bool sym = tabs[i][0] == '@';
      symbols = symbols && sym;
      it[i] = sym ? Item{"", nullptr, tabs[i] + 1} : Item{tabs[i], nullptr, nullptr};
    }
    GroupSpec g;
    g.bw = symbols ? 108 : 150;
    g.w = ntabs * (g.bw + 6) + 6;
    g.x = tidy_header ? (1280 - g.w) / 2 : 950 - g.w;
    g.bh = tidy_header ? 64 : 72;
    g.y = tidy_header ? 6 : 2;
    g.gx = 6;
    g.well = true;
    g.radius = tidy_header ? 18 : 17;   // 18: the buttons inside get 16 like every other button, and the well's 24 stays concentric
    g.accent = K_TEXT;      // the selected tab is a light pill, not a 1.4:1 grey
    g.on_fg = K_DARK;
    g.off_fg = K_DIM;
    s->tabs = ui_group(s->sheet, it, ntabs, 0, g, tab_cb, s);
  }
  for (int i = 0; i < (ntabs > 0 ? ntabs : 1) && i < 4; i++) {
    lv_obj_t* p = lv_obj_create(s->sheet);
    lv_obj_remove_style_all(p);
    lv_obj_set_pos(p, 0, 88);
    lv_obj_set_size(p, 1280, 392);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    if (i > 0) lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);
    s->panes[i] = p;
  }
  return s;
}

static void a_ty(void* o, int32_t v) { lv_obj_set_style_translate_y((lv_obj_t*)o, v, 0); }
static void a_op(void* o, int32_t v) { lv_obj_set_style_opa((lv_obj_t*)o, v, 0); }
int ui_open_mode = 1;
void sheet_open(Sheet* s) {
  if (ui_open_mode == 2) {
    lv_obj_set_style_opa(s->scrim, 160, 0);
    lv_obj_set_style_translate_y(s->sheet, 0, 0);
    return;
  }
  const uint32_t ms = ui_open_mode == 1 ? 220 : 300;
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, s->sheet);
  lv_anim_set_exec_cb(&a, a_ty);
  lv_anim_set_values(&a, s->slide, 0);
  lv_anim_set_duration(&a, ms);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_start(&a);
  if (ui_open_mode == 1) {
    lv_obj_set_style_opa(s->scrim, 160, 0);
    return;
  }
  lv_anim_init(&a);
  lv_anim_set_var(&a, s->scrim);
  lv_anim_set_exec_cb(&a, a_op);
  lv_anim_set_values(&a, 0, 160);
  lv_anim_set_duration(&a, ms);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_start(&a);
}

void sheet_close(Sheet* s) {
  if (s->closed) return;
  s->closed = true;
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, s->sheet);
  lv_anim_set_exec_cb(&a, a_ty);
  lv_anim_set_values(&a, 0, s->slide);
  lv_anim_set_duration(&a, 200);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
  lv_anim_set_user_data(&a, s);
  lv_anim_set_completed_cb(&a, [](lv_anim_t* an) {
    Sheet* sh = (Sheet*)lv_anim_get_user_data(an);
    if (sh->on_closed) sh->on_closed(sh);
  });
  lv_anim_start(&a);
  lv_obj_set_style_opa(s->scrim, 0, 0);   // scrim goes at once: a fade would repaint the whole screen every frame
  lv_obj_remove_flag(s->scrim, LV_OBJ_FLAG_CLICKABLE);
}

void sheet_destroy(Sheet* s) {
  lv_anim_delete(s->sheet, nullptr);
  lv_obj_delete(s->sheet);
  lv_obj_delete(s->scrim);
  lv_free(s);
}

void sheet_tall(Sheet* s) {
  s->travel = 640;
  lv_obj_set_pos(s->sheet, 0, 96);
  lv_obj_set_height(s->sheet, 640);   // 16 px past the screen's bottom edge, so only the top corners show
  lv_obj_set_style_translate_y(s->sheet, s->travel, 0);
  for (int i = 0; i < 4; i++) if (s->panes[i]) lv_obj_set_height(s->panes[i], 720 - 96 - 88);
  lv_obj_set_pos(s->scrim, 0, 88);          // leave the top ribbon bright: it carries the connection status
  lv_obj_set_height(s->scrim, 720 - 88);
}

void sheet_pin(Sheet* s) {
  lv_obj_add_flag(s->close, LV_OBJ_FLAG_HIDDEN);
  lv_obj_remove_flag(s->scrim, LV_OBJ_FLAG_CLICKABLE);
}

void sheet_tab(Sheet* s, int i) {
  for (int k = 0; k < (s->ntabs > 0 ? s->ntabs : 1) && k < 4; k++) {
    if (k == i) lv_obj_remove_flag(s->panes[k], LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(s->panes[k], LV_OBJ_FLAG_HIDDEN);
  }
  s->cur = i;
}

void sheet_sub(Sheet* s, const char* fmt, ...) {
  char buf[96];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  lv_label_set_text(s->sub, buf);
}

void sheet_status(Sheet* s, const char* text, bool bad) {
  lv_label_set_text(s->status, text);
  lv_obj_set_style_text_color(s->status, bad ? K_CORAL : K_DIM, 0);
  lv_obj_set_style_bg_color(s->dot, bad ? K_CORAL : K_MINT, 0);
}

void sheet_icon_color(Sheet* s, lv_color_t c) { lv_obj_set_style_image_recolor(s->icon, c, 0); }
