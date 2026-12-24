#pragma once
// Small widget toolkit for the device control sheets. Every sheet is composed from these parts, so the
// overlaps in the mockup (header and tabs, segmented selectors, chip grids, switch rows, labelled sliders,
// big power buttons) are built once. Sizes follow docs/design/03-ux-spec.md: 22 px minimum text, 64 to 98 px targets.
#include <lvgl.h>

#include "tab5_fonts.h"
#include "tab5_icons.h"

#define K_BG     lv_color_hex(0x0D1017)
#define K_SHEET  lv_color_hex(0x161A23)
#define K_SURF   lv_color_hex(0x1B202B)
#define K_RAISE  lv_color_hex(0x2A3140)
#define K_WELL   lv_color_hex(0x0F131B)
#define K_TEXT   lv_color_hex(0xEEF1F6)
#define K_DIM    lv_color_hex(0xA3ACBD)
#define K_AMBER  lv_color_hex(0xFFB02E)
#define K_MINT   lv_color_hex(0x6FD39A)
#define K_CORAL  lv_color_hex(0xFF8A66)
#define K_SKY    lv_color_hex(0x5CC8F5)
#define K_VIOLET lv_color_hex(0xB79CFF)
#define K_DARK   lv_color_hex(0x1A1204)
#define K_EDGE   lv_color_hex(0x6A7388)   // outline of resting controls: 3.4:1 on sheet/surf (WCAG 1.4.11)

// ---- plain helpers --------------------------------------------------------------------------------
lv_obj_t* ui_box(lv_obj_t* p, int x, int y, int w, int h, lv_color_t bg, int radius);
lv_obj_t* ui_label(lv_obj_t* p, const char* s, const lv_font_t* f, lv_color_t c, int x, int y);
lv_obj_t* ui_icon(lv_obj_t* p, const char* name, int size, lv_color_t c, int x, int y);
void ui_icon_set(lv_obj_t* img, const char* name, int size);   // swap the icon of an ui_icon
void ui_anim_spin(lv_obj_t* icon, uint32_t ms);                  // endless rotation
lv_obj_t* ui_backdrop(lv_obj_t* root);                           // dimmed dashboard behind a sheet
int ui_count(lv_obj_t* o);                                       // objects in a tree
float ui_contrast(lv_color_t a, lv_color_t b);                   // WCAG contrast ratio
// Walks a tree and calls report() for every touch target smaller than min_px in either direction
// (slider hit areas include their extended click area). Returns the number reported.
int ui_audit(lv_obj_t* root, int min_px, void (*report)(lv_obj_t*, int w, int h));
#define UI_MIN_TOUCH 72   // 6.2 mm on the 5 inch 1280x720 panel

// ---- buttons ---------------------------------------------------------------------------------------
// A button with optional icon (left) and text. Colours follow the primary / normal convention.
lv_obj_t* ui_button(lv_obj_t* p, int x, int y, int w, int h, const char* text, const char* icon, bool primary,
                    lv_color_t accent, lv_event_cb_t cb, void* ud);
// Press feedback (03-ux-spec.md section 5): while pressed, a control shrinks to 97% over 120 ms and eases back. `ui_press_scale_enable(false)` is the
// Reduced motion setting: controls made afterwards, and the ones passed to ui_press_scale, stay at full size (the pressed colour still shows).
void ui_press_scale_enable(bool on);
bool ui_motion_on();                // the same setting: false when Reduced motion is on, so glides, pulses and pops land at once
void ui_press_scale(lv_obj_t* o);   // call after the object's size is set
void ui_button_set(lv_obj_t* b, const char* text, const char* icon, bool primary, lv_color_t accent);

// ---- selector group: segments, chips and cards ------------------------------------------------------------
struct Item { const char* text; const char* sub; const char* icon; };
struct GroupSpec {
  int x, y, w, h;
  int cols = 0;            // 0 = one row
  int gx = 8, gy = 8;
  int bh = 64;             // button height
  int bw = 0;              // fixed button width for scrolling rows; 0 = fill
  const lv_font_t* font = &tab5_inter_b_22;
  bool well = false;       // segmented control look: dark container, rounded buttons
  bool multi = false;      // several can be on
  bool vertical = false;   // icon above text
  bool scroll = false;     // scroll sideways
  lv_color_t accent = K_AMBER;
  lv_color_t base = K_RAISE;     // unselected fill
  lv_color_t on_fg = K_DARK;
  lv_color_t off_fg = K_TEXT;    // text colour when not selected
  bool sub_first = false;  // sub line before the main text (label left, value right)
  bool spread = false;     // push the two texts to opposite ends of the button
  int rows = 0;            // scrolling grids: fill column by column in this many rows
  int radius = 18;
  lv_color_t fade = K_SHEET;   // scrolling rows: the colour behind the page arrow, i.e. what the row sits on
};
typedef void (*GroupCb)(int idx, bool on, void* ud);
lv_obj_t* ui_group(lv_obj_t* p, const Item* items, int n, int sel, const GroupSpec& s, GroupCb cb, void* ud);
void ui_group_set(lv_obj_t* g, int idx, bool on);   // does not call the callback
void ui_group_accent(lv_obj_t* g, lv_color_t accent);   // colour of the selected item(s)
void ui_group_click(lv_obj_t* g, int idx);          // as if tapped: calls the callback
// A button that is not enabled is drawn at 45% and ignores taps. Set ui_on_blocked to hear about those taps (to say why).
void ui_group_enable(lv_obj_t* g, int idx, bool en);
extern void (*ui_on_blocked)(lv_obj_t* group, int idx);
int ui_group_sel(lv_obj_t* g);
int ui_group_selected(lv_obj_t* g, int* out, int max);

// ---- sliders ----------------------------------------------------------------------------------------
// Gradient track images (ARGB, rounded ends). kind: 0 kelvin, 1 hue, 2 saturation toward `hue`.
lv_draw_buf_t* ui_strip(int w, int kind, int hue);
void ui_strip_fill(lv_draw_buf_t* b, int kind, int hue);
lv_obj_t* ui_slider(lv_obj_t* p, int x, int y, int w, int min, int max, int val, lv_color_t accent, lv_draw_buf_t* strip,
                    lv_event_cb_t cb, void* ud);
// Slider with a label on the left and a value read-out on the right; returns the slider, read-out via ui_slider_val.
lv_obj_t* ui_lslider(lv_obj_t* p, int x, int y, int w, const char* label, int min, int max, int val, lv_color_t accent,
                     lv_draw_buf_t* strip, lv_event_cb_t cb, void* ud);
lv_obj_t* ui_slider_val(lv_obj_t* slider);
void ui_slider_set(lv_obj_t* s, int v);              // sets and sends VALUE_CHANGED, as a drag would
void ui_slider_marker(lv_obj_t* s, int w, int min, int max, int v);   // thin tick, e.g. the current humidity

// ---- rows -------------------------------------------------------------------------------------------
lv_obj_t* ui_switch_row(lv_obj_t* p, int x, int y, int w, const char* label, const char* sub, bool on, lv_color_t accent,
                        lv_event_cb_t cb, void* ud);
lv_obj_t* ui_stepper_row(lv_obj_t* p, int x, int y, int w, const char* label, lv_event_cb_t cb, void* ud, lv_obj_t** value);
lv_obj_t* ui_bar_row(lv_obj_t* p, int x, int y, int w, const char* label, const char* value, int pct, lv_color_t c);

// ---- sheet frame ------------------------------------------------------------------------------------
struct Sheet;
struct Sheet {
  lv_obj_t* scrim; lv_obj_t* sheet; lv_obj_t* icon; lv_obj_t* name; lv_obj_t* sub; lv_obj_t* status; lv_obj_t* close;
  lv_obj_t* tabs; lv_obj_t* panes[4]; int ntabs; int cur; lv_obj_t* dot;
  void (*on_tab)(int);
  bool closed;
  int travel;                  // its closed position: its height below its place, off the screen
  int slide;                   // how far it moves on open and close (see kSheetSlide)
  void (*on_closed)(Sheet*);   // called when the close animation ends (not for sheet_pin'd sheets)
};
// tidy_header: the close button and the tab strip are both 76 px tall, 6 px from the sheet's top edge, the close button is 32 px from the
// right edge like the content, and the strip is centred on the screen. (The other sheets keep their older header: their status text sits where the strip would go.)
Sheet* sheet_new(lv_obj_t* root, const char* icon, lv_color_t icolor, const char* name, const char* const* tabs, int ntabs,
                 void (*on_tab)(int), bool tidy_header = false);
extern int ui_open_mode;                      // 0 fade scrim + slide 300 ms, 1 static scrim + slide 220 ms (default), 2 instant
void sheet_open(Sheet* s);
void sheet_destroy(Sheet* s);                 // delete the sheet's objects and the Sheet itself; not from inside its own event or animation callback
void sheet_tall(Sheet* s);                    // a taller sheet (624 px, top at y 96) for lists, with the top 88 px left undimmed; call before sheet_open
void sheet_pin(Sheet* s);                     // a sheet that is the whole app: no close button, the scrim does not close it
void sheet_close(Sheet* s);                   // slide down 200 ms, scrim out; also bound to the close button and the scrim
void sheet_tab(Sheet* s, int i);              // show pane i (does not call on_tab)
void sheet_sub(Sheet* s, const char* fmt, ...);
void sheet_status(Sheet* s, const char* text, bool bad);
void sheet_icon_color(Sheet* s, lv_color_t c);
