#include "home.h"

#include <Arduino.h>

#include <algorithm>
#include <string>
#include <vector>

#include "clock.h"
#include "egg.h"
#include "ui.h"
#include "visibility.h"
#include "applog.h"

namespace {

constexpr int kMaxTiles = 24;   // per room: a tile is about 7 objects and 2.5 KB of internal heap
constexpr int kMaxRooms = 18;
constexpr int kTileW = 396, kTileH = 148, kGap = 14, kGridY = 100;
constexpr int kPowerW = 100;   // a room card's quick-switch strip, on the left (72 px button, 14 either side)
constexpr int kPaneH = 720 - 96 - 88;   // the tall sheet's body (sheet_tall)

struct Tile {
  lv_obj_t *box, *icon, *name, *state, *bar, *more;
  int entity;
  lv_obj_t *eq[3], *ring;   // the equaliser's bars and the vacuum's ring, made the first time they are needed
  hacore::TileMotion mo;     // what is showing now
  int period;
  bool still;                // the still version (reduced motion, or the clock screen is over it)
  float angle;               // a fan icon's turn, in tenths of a degree
  lv_color_t cur[3], from[3], to[3];   // fill, border and icon colour: as drawn, where a change started, where it is going (350 ms between)
  uint32_t fade_t0;
  bool fading, painted;
};
struct Card {
  int room;               // index into Profile::rooms
  lv_obj_t *icon, *summary;
  lv_obj_t* pw_ring = nullptr;   // the round button on the left (a room with a lamp or a plug has one): its outline follows the card's
  bool power = false;     // the left of the card is the quick switch
  int count = 0;          // entities in the room
  lv_obj_t* eq[3] = {};   // the mark: three bars while something in the room is playing (made when first needed)
  lv_obj_t* ring = nullptr;   // the mark's other forms: a ring while a vacuum in the room is cleaning,
  lv_obj_t* fan = nullptr;    // and a turning fan while a fan there is on
  bool playing = false, cleaning = false, spinning = false, still = false;
  int ring_cx = 0, fan_period = 0;   // where the ring sits; ms a turn of the fastest fan on (0: speed unknown)
  float fan_angle = 0;
  lv_color_t cur[3] = {}, from[3] = {}, to[3] = {};   // fill, border and icon colour, as for a tile: drawn now, where a change started, where it goes
  uint32_t fade_t0 = 0;
  bool fading = false, painted = false;
};

hacore::Profile g_profile;
HomeHooks g_hk;
std::vector<hacore::TileState> g_states;   // one per entity, kept while its tile is not on screen
std::vector<int> g_card_of;                // entity -> card, -1 for none
std::vector<Card> g_cards;
std::vector<Tile> g_tiles;                 // the open room's
lv_obj_t *g_root, *g_note, *g_veil, *g_room_veil;
lv_timer_t* g_note_timer;
Sheet* g_modal;
int g_open_card = -1;
bool g_online = false;

lv_color_t accent(hacore::Kind k) {
  using hacore::Kind;
  switch (k) {
    case Kind::Light: case Kind::Plug: return K_AMBER;
    case Kind::Climate: return K_CORAL;
    case Kind::Fan: case Kind::Humidifier: return K_SKY;
    case Kind::Vacuum: case Kind::Door: return K_MINT;
    default: return K_VIOLET;
  }
}

const char* icon_of(hacore::Kind k) {
  using hacore::Kind;
  switch (k) {
    case Kind::Light: return "light";
    case Kind::Plug: return "plug";
    case Kind::Media: return "media";
    case Kind::Fan: return "fan";
    case Kind::Humidifier: return "drop";
    case Kind::Vacuum: return "vac";
    case Kind::Climate: return "gauge";
    case Kind::Door: return "door";
    case Kind::Scene: return "scene";
    default: return "grid";
  }
}

bool has(const std::string& s, const char* w) { return s.find(w) != std::string::npos; }

// Home Assistant's area icons are not in the icon table; pick one from the room's name.
const char* room_icon(const hacore::ProfileRoom& r) {
  std::string n;
  for (char c : r.name) n += (char)tolower((unsigned char)c);
  if (r.id == hacore::kNoRoom) return "grid";
  if (has(n, "living") || has(n, "lounge") || has(n, "family")) return "living";
  if (has(n, "kitchen") || has(n, "dining")) return "kitchen";
  if (has(n, "bed")) return "bedroom";
  if (has(n, "office") || has(n, "study")) return "office";
  if (has(n, "hall") || has(n, "entr") || has(n, "foyer") || has(n, "stair")) return "hallway";
  return "home";
}

std::string room_name(const hacore::ProfileRoom& r) { return r.id == hacore::kNoRoom ? "Other" : r.name; }

// ---- room cards -----------------------------------------------------------------------------------------------------
int lit_in(int card) {
  int n = 0;
  for (size_t i = 0; i < g_card_of.size(); i++) if (g_card_of[i] == card && g_states[i].available && g_states[i].on) n++;
  return n;
}

void card_mark(int card);
void card_colours(Card& c, const lv_color_t to[3]);
void update_card(int card) {
  Card& c = g_cards[card];
  const int on = lit_in(card);
  char buf[48];
  if (on > 0) snprintf(buf, sizeof buf, "%d of %d on", on, c.count);   // short: the quick switch narrows the text
  else snprintf(buf, sizeof buf, "%d device%s", c.count, c.count == 1 ? "" : "s");
  lv_label_set_text(c.summary, buf);
  // Lit: amber, or the colour of the brightest lit light that has a colour of its own (the same tint a light's tile takes).
  lv_color_t glow = K_AMBER, edge = K_AMBER;
  int best = -1;
  for (size_t i = 0; i < g_card_of.size(); i++) {
    const hacore::TileState& s = g_states[i];
    if (g_card_of[i] != card || g_profile.entities[i].kind != hacore::Kind::Light || !s.available || !s.on || s.glow < 0) continue;
    if (s.level > best) { best = s.level; glow = lv_color_hex((uint32_t)s.glow); edge = lv_color_mix(lv_color_white(), glow, 70); }
  }
  const lv_color_t to[3] = {on > 0 ? lv_color_mix(glow, K_SURF, 48) : K_SURF, on > 0 ? edge : K_EDGE, on > 0 ? edge : K_TEXT};
  card_colours(c, to);
  lv_obj_set_style_text_color(c.summary, on > 0 ? K_TEXT : K_DIM, 0);
  card_mark(card);
}

// ---- tile motion (03-ux-spec.md section 5) --------------------------------------------------------------------------------------
// Media playing: three bars. A fan that is on: the icon turns, faster at a higher speed. A vacuum cleaning: a ring grows from the icon.
// One 30 fps timer moves all of it (LVGL's own animation timer runs at the display's 100 fps: with 16 tiles moving that kept the
// drawing core about 75% busy; this is about a third of that). Reduced motion (Settings) and the clock screen over the tiles show the
// same things standing still, so the state is never lost.
bool g_reduced = false, g_paused = false;
lv_timer_t* g_motion_timer;
uint32_t g_motion_last;
constexpr uint32_t kMotionMs = 33;
constexpr int kEqX = 76, kEqBottom = 50, kEqW = 8, kEqGap = 6, kEqMin = 8, kEqMax = 36;
constexpr int kRingCx = 40, kRingCy = 30, kRingMin = 44, kRingMax = 60;
constexpr uint32_t kEqMs[3] = {700, 500, 900};   // 0.5 to 0.9 s a beat

constexpr int kMarkX = kTileW - 56 - 12 - (3 * kEqW + 2 * kEqGap), kMarkBottom = 48;   // a room card's mark: left of its arrow
constexpr int kEqStill[3] = {16, 32, 22};
constexpr int kFanMark = 32, kMarkRight = kMarkX + 3 * kEqW + 2 * kEqGap, kMarkSlot = 44;
constexpr int kCardRingMin = 24, kCardRingMax = 40, kCardRingStill = 34, kMarkMidY = 30;
void motion_wake();

void eq_set(lv_obj_t* b, int h, int bottom = kEqBottom) {
  if (lv_obj_get_height(b) == h) return;
  lv_obj_set_height(b, h);
  lv_obj_set_y(b, bottom - h);
}
// The three bars at one moment: up for one beat, down for one; the middle bar is half a cycle behind.
void eq_move(lv_obj_t* const* bars, uint32_t now, int bottom) {
  for (int i = 0; i < 3; i++) {
    const uint32_t d = kEqMs[i];
    float p = (float)((now + (i == 1 ? d : 0)) % (2 * d)) / d;
    if (p > 1) p = 2 - p;
    eq_set(bars[i], kEqMin + (int)((kEqMax - kEqMin) * (p * p * (3 - 2 * p))), bottom);
  }
}
void ring_set(lv_obj_t* r, int d) {
  if (lv_obj_get_width(r) != d) {
    lv_obj_set_size(r, d, d);
    lv_obj_set_pos(r, kRingCx - d / 2, kRingCy - d / 2);
  }
  lv_obj_set_style_border_opa(r, (lv_opa_t)(230 * (kRingMax - d) / (kRingMax - kRingMin)), 0);   // fades as it grows
}

void motion_hide(Tile& t) {
  for (lv_obj_t* b : t.eq) if (b) lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
  if (t.ring) lv_obj_add_flag(t.ring, LV_OBJ_FLAG_HIDDEN);
  lv_obj_set_style_transform_rotation(t.icon, 0, 0);
  t.angle = 0;
}

// What a tile should be doing has changed (or the setting or the clock screen did): show the right objects and, for the still version, their poses.
void motion_apply(Tile& t) {
  const hacore::TileState& s = g_states[t.entity];
  const hacore::TileMotion want = s.available ? s.motion : hacore::TileMotion::None;
  const bool still = g_reduced || g_paused;
  if (want == t.mo && s.period_ms == t.period && still == t.still) return;
  if (want != t.mo || still != t.still) motion_hide(t);
  t.mo = want;
  t.period = s.period_ms;
  t.still = still;
  const lv_color_t c = accent(g_profile.entities[t.entity].kind);
  switch (want) {
    case hacore::TileMotion::Equaliser: {
      for (int i = 0; i < 3; i++) {
        if (!t.eq[i]) {
          t.eq[i] = ui_box(t.box, kEqX + i * (kEqW + kEqGap), kEqBottom - kEqMin, kEqW, kEqMin, c, 3);
          lv_obj_remove_flag(t.eq[i], LV_OBJ_FLAG_CLICKABLE);
        }
        lv_obj_remove_flag(t.eq[i], LV_OBJ_FLAG_HIDDEN);
        eq_set(t.eq[i], kEqStill[i]);
      }
      break;
    }
    case hacore::TileMotion::Ring:
      if (!t.ring) {
        t.ring = ui_box(t.box, 0, 0, kRingMin, kRingMin, K_SURF, LV_RADIUS_CIRCLE);
        lv_obj_set_style_bg_opa(t.ring, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(t.ring, 3, 0);
        lv_obj_set_style_border_color(t.ring, c, 0);
        lv_obj_remove_flag(t.ring, LV_OBJ_FLAG_CLICKABLE);
      }
      lv_obj_remove_flag(t.ring, LV_OBJ_FLAG_HIDDEN);
      ring_set(t.ring, 54);
      if (still) lv_obj_set_style_border_opa(t.ring, 150, 0);
      break;
    case hacore::TileMotion::Spin:   // the turning is the timer's; still, the icon stays upright
    case hacore::TileMotion::None: break;
  }
  if (want != hacore::TileMotion::None) motion_wake();
}

// A room card's mark, from the arrow leftwards: three bars while any device in the room is playing media, a turning fan icon while a fan is on,
// a ring while a vacuum is cleaning. Only the ones that apply show, packed to the right. The same shapes as on the tiles; still when Reduced or
// under the clock screen.
void card_ring_set(Card& c, int d) {
  lv_obj_set_size(c.ring, d, d);
  lv_obj_set_pos(c.ring, c.ring_cx - d / 2, kMarkMidY - d / 2);
  lv_obj_set_style_border_opa(c.ring, (lv_opa_t)(230 * (kCardRingMax - d) / (kCardRingMax - kCardRingMin)), 0);   // fades as it grows
}

void card_mark(int card) {
  Card& c = g_cards[card];
  bool playing = false, cleaning = false, spinning = false;
  int period = 0;
  for (size_t i = 0; i < g_card_of.size(); i++) {
    if (g_card_of[i] != card || !g_states[i].available) continue;
    const hacore::TileState& s = g_states[i];
    playing = playing || s.motion == hacore::TileMotion::Equaliser;
    cleaning = cleaning || s.motion == hacore::TileMotion::Ring;
    if (s.motion == hacore::TileMotion::Spin) {
      const int p = s.period_ms > 0 ? s.period_ms : hacore::kSpinUnknownMs;
      period = spinning ? (p < period ? p : period) : p;   // the fastest fan sets the turn
      spinning = true;
    }
  }
  const bool still = g_reduced || g_paused;
  c.fan_period = period;
  if (playing == c.playing && cleaning == c.cleaning && spinning == c.spinning && still == c.still) return;
  c.playing = playing;
  c.cleaning = cleaning;
  c.spinning = spinning;
  c.still = still;
  lv_obj_t* box = lv_obj_get_parent(c.summary);
  int right = kMarkRight;   // the right edge of the next mark
  for (int i = 0; i < 3; i++) {
    if (playing && !c.eq[i]) {
      c.eq[i] = ui_box(box, kMarkX + i * (kEqW + kEqGap), kMarkBottom - kEqMin, kEqW, kEqMin, K_TEXT, 3);
      lv_obj_remove_flag(c.eq[i], LV_OBJ_FLAG_CLICKABLE);
    }
    if (!c.eq[i]) continue;
    if (playing) lv_obj_remove_flag(c.eq[i], LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(c.eq[i], LV_OBJ_FLAG_HIDDEN);
    if (playing && still) eq_set(c.eq[i], kEqStill[i], kMarkBottom);
  }
  if (playing) right = kMarkX - 12;
  if (spinning && !c.fan) {
    c.fan = ui_icon(box, "fan", kFanMark, K_TEXT, 0, 0);
    lv_obj_remove_flag(c.fan, LV_OBJ_FLAG_CLICKABLE);
  }
  if (c.fan) {
    if (spinning) {
      lv_obj_remove_flag(c.fan, LV_OBJ_FLAG_HIDDEN);
      lv_obj_set_pos(c.fan, right - kMarkSlot / 2 - kFanMark / 2, kMarkMidY - kFanMark / 2);
      right -= kMarkSlot;
      if (still) { c.fan_angle = 0; lv_obj_set_style_transform_rotation(c.fan, 0, 0); }
    } else {
      lv_obj_add_flag(c.fan, LV_OBJ_FLAG_HIDDEN);
      c.fan_angle = 0;
      lv_obj_set_style_transform_rotation(c.fan, 0, 0);
    }
  }
  if (cleaning && !c.ring) {
    c.ring = ui_box(box, 0, 0, kCardRingMin, kCardRingMin, K_SURF, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(c.ring, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(c.ring, 3, 0);
    lv_obj_set_style_border_color(c.ring, K_TEXT, 0);
    lv_obj_remove_flag(c.ring, LV_OBJ_FLAG_CLICKABLE);
  }
  if (c.ring) {
    if (cleaning) {
      c.ring_cx = right - kMarkSlot / 2;
      lv_obj_remove_flag(c.ring, LV_OBJ_FLAG_HIDDEN);
      card_ring_set(c, kCardRingStill);
      if (still) lv_obj_set_style_border_opa(c.ring, 150, 0);
    } else lv_obj_add_flag(c.ring, LV_OBJ_FLAG_HIDDEN);
  }
  if (playing || cleaning || spinning) motion_wake();
}

bool anything_moves() {
  for (const Tile& t : g_tiles) if (t.mo != hacore::TileMotion::None || t.fading) return true;
  for (const Card& c : g_cards) if (c.playing || c.cleaning || c.spinning || c.fading) return true;
  return false;
}

// ---- tile colour change: the fill, border and icon cross-fade in 350 ms (03-ux-spec.md section 5) ----------------------------------------
// A flat tint, not a blurred shadow: shadows halve the frame rate on this panel (06-performance.md). A coloured light tints its tile with its own
// colour, and a brighter light tints it more.
constexpr uint32_t kFadeMs = 350;

void tile_paint(Tile& t, const lv_color_t c[3]) {
  for (int i = 0; i < 3; i++) t.cur[i] = c[i];
  lv_obj_set_style_bg_color(t.box, c[0], 0);
  lv_obj_set_style_border_color(t.box, c[1], 0);
  lv_obj_set_style_image_recolor(t.icon, c[2], 0);
  t.painted = true;
}
void fade_step(Tile& t, uint32_t now) {
  if (!t.fading) return;
  const uint32_t el = now - t.fade_t0;
  if (el >= kFadeMs || g_reduced || g_paused) { t.fading = false; tile_paint(t, t.to); return; }
  const float p = (float)el / kFadeMs;
  const lv_opa_t m = (lv_opa_t)(255 * (p * p * (3 - 2 * p)));   // how far towards the new colour
  lv_color_t c[3];
  for (int i = 0; i < 3; i++) c[i] = lv_color_mix(t.to[i], t.from[i], m);
  tile_paint(t, c);
}
// Called from style(): paint at once the first time and when motion is off, otherwise fade from what is drawn to the new colours.
void tile_colours(Tile& t, const lv_color_t to[3]) {
  if (t.painted && !t.fading && lv_color_eq(to[0], t.cur[0]) && lv_color_eq(to[1], t.cur[1]) && lv_color_eq(to[2], t.cur[2])) return;
  if (t.painted && t.fading && lv_color_eq(to[0], t.to[0]) && lv_color_eq(to[1], t.to[1]) && lv_color_eq(to[2], t.to[2])) return;
  if (!t.painted || g_reduced || g_paused) { t.fading = false; tile_paint(t, to); return; }
  for (int i = 0; i < 3; i++) { t.from[i] = t.cur[i]; t.to[i] = to[i]; }
  t.fade_t0 = lv_tick_get();
  t.fading = true;
  motion_wake();
}

// The same fade for a room card.
void card_paint(Card& c, const lv_color_t col[3]) {
  for (int i = 0; i < 3; i++) c.cur[i] = col[i];
  lv_obj_t* box = lv_obj_get_parent(c.summary);
  lv_obj_set_style_bg_color(box, col[0], 0);
  lv_obj_set_style_border_color(box, col[1], 0);
  lv_obj_set_style_image_recolor(c.icon, col[2], 0);
  if (c.pw_ring) lv_obj_set_style_border_color(c.pw_ring, col[1], 0);
  c.painted = true;
}
void card_fade_step(Card& c, uint32_t now) {
  if (!c.fading) return;
  const uint32_t el = now - c.fade_t0;
  if (el >= kFadeMs || g_reduced || g_paused) { c.fading = false; card_paint(c, c.to); return; }
  const float p = (float)el / kFadeMs;
  const lv_opa_t m = (lv_opa_t)(255 * (p * p * (3 - 2 * p)));
  lv_color_t col[3];
  for (int i = 0; i < 3; i++) col[i] = lv_color_mix(c.to[i], c.from[i], m);
  card_paint(c, col);
}
void card_colours(Card& c, const lv_color_t to[3]) {
  const lv_color_t* ref = c.fading ? c.to : c.cur;
  if (c.painted && lv_color_eq(to[0], ref[0]) && lv_color_eq(to[1], ref[1]) && lv_color_eq(to[2], ref[2])) return;
  if (!c.painted || g_reduced || g_paused) { c.fading = false; card_paint(c, to); return; }
  for (int i = 0; i < 3; i++) { c.from[i] = c.cur[i]; c.to[i] = to[i]; }
  c.fade_t0 = lv_tick_get();
  c.fading = true;
  motion_wake();
}

// Every 33 ms: move what is moving. The clock screen over the tiles pauses everything (nothing under it needs drawing). With nothing
// to move the timer deletes itself; the next state that moves starts it again.
void motion_tick(lv_timer_t* self) {
  const bool covered = clock_visible();
  const uint32_t now = lv_tick_get(), dt = now - g_motion_last;
  g_motion_last = now;
  if (covered != g_paused) {
    g_paused = covered;
    for (Tile& t : g_tiles) motion_apply(t);
    for (int i = 0; i < (int)g_cards.size(); i++) card_mark(i);
  }
  for (Tile& t : g_tiles) fade_step(t, now);
  for (Card& c : g_cards) card_fade_step(c, now);
  if (!anything_moves()) { lv_timer_delete(self); g_motion_timer = nullptr; return; }
  if (g_paused || g_reduced) return;
  for (Card& c : g_cards) {
    if (c.playing) eq_move(c.eq, now, kMarkBottom);
    if (c.spinning) {
      c.fan_angle += 3600.0f * dt / c.fan_period;
      if (c.fan_angle >= 3600) c.fan_angle -= 3600 * (int)(c.fan_angle / 3600);
      lv_obj_set_style_transform_rotation(c.fan, (int)c.fan_angle, 0);
    }
    if (c.cleaning) {
      const float p = (float)(now % (uint32_t)hacore::kRingMs) / hacore::kRingMs;
      card_ring_set(c, kCardRingMin + (int)((kCardRingMax - kCardRingMin) * (1 - (1 - p) * (1 - p))));
    }
  }
  for (Tile& t : g_tiles) {
    switch (t.mo) {
      case hacore::TileMotion::Equaliser:
        eq_move(t.eq, now, kEqBottom);
        break;
      case hacore::TileMotion::Spin:
        t.angle += 3600.0f * dt / (t.period > 0 ? t.period : hacore::kSpinUnknownMs);
        if (t.angle >= 3600) t.angle -= 3600 * (int)(t.angle / 3600);
        lv_obj_set_style_transform_rotation(t.icon, (int)t.angle, 0);
        break;
      case hacore::TileMotion::Ring: {
        const uint32_t per = t.period > 0 ? (uint32_t)t.period : (uint32_t)hacore::kRingMs;
        const float p = (float)(now % per) / per;
        ring_set(t.ring, kRingMin + (int)((kRingMax - kRingMin) * (1 - (1 - p) * (1 - p))));   // eases out: fast at first, then slows as it fades
        break;
      }
      case hacore::TileMotion::None: break;
    }
  }
}

void motion_wake() {
  if (g_motion_timer) return;
  g_motion_last = lv_tick_get();
  g_motion_timer = lv_timer_create(motion_tick, kMotionMs, nullptr);
}

// ---- tiles ------------------------------------------------------------------------------------------------------------
void style(Tile& t) {
  const hacore::ProfileEntity& e = g_profile.entities[t.entity];
  const hacore::TileState& s = g_states[t.entity];
  const lv_color_t a = accent(e.kind);
  const bool lit = s.available && s.on;
  // A lit light tints its tile with its own colour (an uncoloured one keeps amber), more strongly the brighter it is; the border and icon
  // are that colour lightened a little so they read on the tint. Everything else lit: the kind's accent at one strength.
  lv_color_t glow = a, edge = a;
  int strength = 64;
  if (lit && e.kind == hacore::Kind::Light) {
    if (s.glow >= 0) { glow = lv_color_hex((uint32_t)s.glow); edge = lv_color_mix(lv_color_white(), glow, 70); }
    if (s.level > 0) strength = 40 + 60 * s.level / 100;
  }
  const lv_color_t fill = lit ? lv_color_mix(glow, K_SURF, (lv_opa_t)strength) : K_SURF;
  const lv_color_t to[3] = {fill, lit ? edge : K_EDGE, lit ? edge : (s.available ? K_TEXT : K_DIM)};
  tile_colours(t, to);
  lv_obj_set_style_bg_color(t.box, lv_color_lighten(fill, 30), LV_STATE_PRESSED);
  lv_obj_set_style_text_color(t.name, s.available ? K_TEXT : K_DIM, 0);
  lv_obj_set_style_text_color(t.state, lit ? K_TEXT : K_DIM, 0);
  lv_label_set_text(t.state, s.text.c_str());
  if (t.bar) {
    if (s.level > 0) { lv_obj_remove_flag(t.bar, LV_OBJ_FLAG_HIDDEN); lv_obj_set_width(t.bar, (kTileW - 40) * s.level / 100); }
    else lv_obj_add_flag(t.bar, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(t.bar, edge, 0);
  }
  motion_apply(t);
}

// A tap that would send a command says so when offline; a tap that opens a sheet is allowed (the sheet shows the last known state).
void tile_cb(lv_event_t* e) {
  const int i = (int)(intptr_t)lv_event_get_user_data(e);
  const hacore::ProfileEntity& pe = g_profile.entities[i];
  if (!g_online && !hacore::tile_tap(pe.kind, pe.id, g_states[i].on).service.empty()) { home_note("Not sent: no connection"); return; }
  if (g_hk.tap) g_hk.tap(i);
}
void more_cb(lv_event_t* e) { if (g_hk.more) g_hk.more((int)(intptr_t)lv_event_get_user_data(e)); }

int section_of(const hacore::ProfileEntity& e) { return e.kind == hacore::Kind::Scene ? 2 : e.group ? 0 : 1; }

// The room's tiles are made a few at a time (see build_tick), not all inside the tap that opens the room: nine to sixteen tiles of seven
// objects each took 100 to 139 ms in one go, which froze the screen as the sheet began to slide.
struct Step { int entity; bool first; };   // entity -1: a section header; first: it is the room's first (no gap above)
struct Build {
  std::vector<Step> steps;
  size_t next = 0;
  lv_obj_t *grid = nullptr, *pager = nullptr;
  lv_timer_t* timer = nullptr;
  int card = -1;
};
Build g_bld;
constexpr int kPerTick = 3;           // a row of tiles every tick
constexpr uint32_t kBuildMs = 33;
// Nothing is made before the sheet moves and the first tile comes when it has landed (the slide is 220 ms): an empty sheet is cheaper to
// draw, and the slide is where the frames matter. Measured with rooms opened from the LVGL handler: slow frames (over 40 ms) per open
// 3.6 with the first row made before the slide, 1.8 with the tiles after it.
constexpr uint32_t kBuildDelayMs = 240;

std::vector<Step> plan_tiles(int card) {
  std::vector<Step> out;
  int tiles = 0;
  const std::string& rid = g_profile.rooms[g_cards[card].room].id;
  // Three sections, in this order: the room's own group (all its lights at once), its devices, its scenes.
  for (int sec = 0; sec < 3 && tiles < kMaxTiles; sec++) {
    bool header = false;
    for (int i = 0; i < (int)g_profile.entities.size(); i++) {
      const hacore::ProfileEntity& e = g_profile.entities[i];
      if (e.room != rid || section_of(e) != sec) continue;
      if (tiles >= kMaxTiles) { LOGI("home", "room has more than %d tiles; the rest are not shown", kMaxTiles); break; }
      if (!header) { header = true; out.push_back({-1 - sec, tiles == 0}); }   // -1, -2, -3: the section's header
      out.push_back({i, false});
      tiles++;
    }
  }
  return out;
}

void add_step(lv_obj_t* parent, const Step& st) {
  static const char* const kSection[] = {"Room", "Devices", "Scenes"};
  if (st.entity < 0) {   // a full-width label makes the flex grid start a new row
    lv_obj_t* h = ui_label(parent, kSection[-1 - st.entity], &tab5_inter_b_32, K_DIM, 0, 0);
    lv_obj_set_width(h, 1216);
    lv_obj_set_style_pad_top(h, st.first ? 0 : 10, 0);
    return;
  }
  const int i = st.entity;
  const hacore::ProfileEntity& e = g_profile.entities[i];
  Tile t{};
  t.entity = i;
  t.box = lv_obj_create(parent);
  lv_obj_remove_style_all(t.box);
  lv_obj_set_size(t.box, kTileW, kTileH);
  lv_obj_set_style_radius(t.box, 24, 0);
  lv_obj_set_style_bg_opa(t.box, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(t.box, 2, 0);
  lv_obj_remove_flag(t.box, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(t.box, LV_OBJ_FLAG_CLICKABLE);
  ui_press_scale(t.box);
  lv_obj_add_flag(t.box, LV_OBJ_FLAG_EVENT_BUBBLE);   // so a drag on a tile scrolls the grid
  lv_obj_add_event_cb(t.box, tile_cb, LV_EVENT_CLICKED, (void*)(intptr_t)i);
  const bool sheet = hacore::kind_has_sheet(e.kind);
  t.icon = ui_icon(t.box, icon_of(e.kind), 40, K_TEXT, 20, 10);
  t.name = ui_label(t.box, e.name.c_str(), &tab5_inter_b_26, K_TEXT, 20, 56);
  lv_obj_set_size(t.name, sheet ? kTileW - 108 : kTileW - 40, 34);   // fixed height: a long name ends in "..." instead of wrapping; ends before the button
  lv_label_set_long_mode(t.name, LV_LABEL_LONG_DOT);
  t.state = ui_label(t.box, "", &tab5_inter_m_32, K_DIM, 20, 92);   // 32 px: the state is what you read from across the room
  lv_obj_set_size(t.state, kTileW - 40, 40);
  lv_label_set_long_mode(t.state, LV_LABEL_LONG_DOT);
  if (e.kind == hacore::Kind::Light) {
    t.bar = ui_box(t.box, 20, kTileH - 10, 10, 6, K_AMBER, 3);
    lv_obj_add_flag(t.bar, LV_OBJ_FLAG_HIDDEN);
  }
  if (sheet) {
    t.more = ui_box(t.box, kTileW - 80, 6, 72, 72, K_RAISE, 36);
    lv_obj_add_flag(t.more, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(t.more, 14);   // 100 px to hit, so a near miss does not toggle the device under it
    lv_obj_set_style_border_width(t.more, 2, 0);
    lv_obj_set_style_border_color(t.more, K_EDGE, 0);
    lv_obj_add_event_cb(t.more, more_cb, LV_EVENT_CLICKED, (void*)(intptr_t)i);
    ui_icon(t.more, "more", 32, K_TEXT, 18, 18);
  }
  g_tiles.push_back(t);
  style(g_tiles.back());
}

void build_steps(int count) {
  for (int n = 0; n < count && g_bld.next < g_bld.steps.size(); n++) add_step(g_bld.grid, g_bld.steps[g_bld.next++]);
}

// ---- page arrow for a scrolling grid: a 72 px button that pages down, and back to the top at the end ------------------------
// Dragging is the only other way to scroll, and a drag is not available to everyone, so the arrow is the tap alternative.
void pager_sync(lv_obj_t* btn, lv_obj_t* grid) {
  const bool more = lv_obj_get_scroll_bottom(grid) > 8, any = more || lv_obj_get_scroll_top(grid) > 8;
  if (any) lv_obj_remove_flag(btn, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(btn, LV_OBJ_FLAG_HIDDEN);
  lv_image_set_rotation(lv_obj_get_child(btn, 0), more ? 900 : 2700);   // down while there is more below, up at the end
}
void pager_scrolled(lv_event_t* e) {
  lv_obj_t* grid = lv_event_get_target_obj(e);
  pager_sync((lv_obj_t*)lv_event_get_user_data(e), grid);
}
void pager_tap(lv_event_t* e) {
  lv_obj_t* grid = (lv_obj_t*)lv_event_get_user_data(e);
  if (lv_obj_get_scroll_bottom(grid) > 8) lv_obj_scroll_by(grid, 0, -(lv_obj_get_height(grid) - 100), LV_ANIM_ON);
  else lv_obj_scroll_to_y(grid, 0, LV_ANIM_ON);
}
lv_obj_t* pager_make(lv_obj_t* parent, int x, int y, lv_obj_t* grid) {
  lv_obj_t* b = ui_box(parent, x, y, 72, 72, K_RAISE, LV_RADIUS_CIRCLE);
  lv_obj_set_style_border_width(b, 2, 0);
  lv_obj_set_style_border_color(b, K_EDGE, 0);
  lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_t* img = ui_icon(b, "chevron", 32, K_TEXT, 18, 18);
  lv_image_set_pivot(img, 16, 16);
  lv_obj_add_event_cb(b, pager_tap, LV_EVENT_CLICKED, grid);
  lv_obj_add_event_cb(grid, pager_scrolled, LV_EVENT_SCROLL, b);
  lv_obj_update_layout(grid);
  pager_sync(b, grid);
  return b;
}

void build_cancel() {
  if (g_bld.timer) lv_timer_delete(g_bld.timer);
  g_bld = Build{};
}
void build_finish() {
  if (g_bld.timer) { lv_timer_delete(g_bld.timer); g_bld.timer = nullptr; }
  lv_obj_t* grid = g_bld.grid;
  lv_obj_t* pager = g_bld.pager;
  const int card = g_bld.card;
  g_bld = Build{};
  if (!grid || !g_modal) return;
  lv_obj_update_layout(grid);
  if (pager) pager_sync(pager, grid);   // the arrow was first set up with only the first row in the grid
  if (!g_tiles.empty()) {
    lv_area_t a, g;
    lv_obj_get_coords(g_tiles[0].box, &a);
    lv_obj_get_coords(grid, &g);
    LOGI("home", "room %d: %u tiles; grid y %d..%d, first tile x %d y %d..%d", card, (unsigned)g_tiles.size(), (int)g.y1, (int)g.y2, (int)a.x1, (int)a.y1, (int)a.y2);
  }
}
void build_tick(lv_timer_t*) {
  if (!g_modal || g_modal->closed) { build_cancel(); return; }   // closing: the rest is not wanted
  lv_timer_set_period(g_bld.timer, kBuildMs);   // the first tick waited for the slide; the rest are a frame apart
  build_steps(kPerTick);
  if (g_bld.next >= g_bld.steps.size()) build_finish();
}

// ---- the room modal -----------------------------------------------------------------------------------------------------
// 60/255 (24%) keeps the dimmed text readable: under it the dim state text is 4.7:1 and a name 9:1 (WCAG 1.4.3). At 140 (55%) they were
// 2.4:1 and 3.9:1. The ribbon says why the screen is dimmed, so the veil does not need to hide anything.
constexpr lv_opa_t kVeilOpa = 60;

lv_obj_t* make_veil(lv_obj_t* parent, int x, int y, int w, int h, lv_color_t c) {
  lv_obj_t* v = ui_box(parent, x, y, w, h, c, 0);
  lv_obj_set_style_bg_opa(v, kVeilOpa, 0);
  lv_obj_remove_flag(v, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));   // dims only: rooms still open and lists still scroll offline
  return v;
}

void modal_destroy(void*) {
  if (!g_modal) return;
  build_cancel();
  g_tiles.clear();
  g_room_veil = nullptr;
  sheet_destroy(g_modal);
  g_modal = nullptr;
  g_open_card = -1;
}
void modal_closed(Sheet*) { lv_async_call(modal_destroy, nullptr); }   // not from inside the close animation's own callback

// The modal's sub line: the device count, and "last known" while the values on the tiles may be stale.
void modal_sub() {
  if (!g_modal || g_open_card < 0) return;
  lv_obj_set_style_text_color(g_modal->sub, K_DIM, 0);
  sheet_sub(g_modal, g_online ? "%d devices" : "%d devices · last known", g_cards[g_open_card].count);
}

void note_done(lv_timer_t*) {
  g_note_timer = nullptr;
  lv_obj_add_flag(g_note, LV_OBJ_FLAG_HIDDEN);
  modal_sub();
}

void card_cb(lv_event_t* e) { home_open_room((int)(intptr_t)lv_event_get_user_data(e)); }
void power_cb(lv_event_t* e) { home_toggle_room((int)(intptr_t)lv_event_get_user_data(e)); }


// ---- status ribbon: Home Assistant, Wi-Fi and battery as symbols ------------------------------------------------------------
// Healthy shows symbols only. A fault changes its symbol's shape and colour and adds a short word, so colour is never the only
// signal. The whole cluster is one 72 px target that opens a card with the same facts in words.
lv_obj_t *r_ha, *r_w[4], *r_cut, *r_bat, *r_fill, *r_nub, *r_pct, *r_bolt, *r_fault;
HomeLink g_link;
Sheet* g_card;
lv_obj_t* c_vals[4];
const lv_color_t kArcOff = K_EDGE;   // 4.0:1 on the background (1.4.11); lit arcs are 14:1, so the level still reads

int arcs_of(const HomeLink& l) { return !l.wifi_up ? 0 : l.rssi >= -60 ? 3 : l.rssi >= -72 ? 2 : 1; }
bool battery_low(const HomeLink& l) { return l.battery >= 0 && l.battery <= 15 && !l.charging; }
bool link_ok(const HomeLink& l) { return l.ha == HomeLink::Ok && l.wifi_up; }

const char* fault_word(const HomeLink& l) {
  if (l.ha == HomeLink::Rejected) return "Sign-in rejected";
  if (!l.wifi_up) return "No Wi-Fi";
  if (l.ha == HomeLink::Reconnecting) return "Reconnecting…";
  if (l.ha == HomeLink::Connecting) return "Connecting…";
  if (battery_low(l)) return "Low battery";
  return "";
}

void card_values() {
  if (!g_card) return;
  const HomeLink& l = g_link;
  const char* ha = l.ha == HomeLink::Ok ? "Connected" : l.ha == HomeLink::Connecting ? "Connecting…" : l.ha == HomeLink::Reconnecting ? "Reconnecting…" : "Sign-in rejected: needs a new token";
  char wifi[48], bat[48], dim[32];
  const int n = arcs_of(l);
  if (!l.wifi_up) snprintf(wifi, sizeof wifi, "Not connected");
  else snprintf(wifi, sizeof wifi, "%s (%d dBm)", n == 3 ? "Strong" : n == 2 ? "Fair" : "Weak", l.rssi);
  if (l.battery < 0) snprintf(bat, sizeof bat, "Not reported");
  else snprintf(bat, sizeof bat, "%d%%, %s", l.battery, l.charging ? "charging" : "on battery");
  snprintf(dim, sizeof dim, "Dims after %d s", l.dim_after_s);
  const char* v[4] = {ha, wifi, bat, dim};
  const bool bad[4] = {l.ha != HomeLink::Ok, !l.wifi_up, battery_low(l), false};
  for (int i = 0; i < 4; i++) {
    lv_label_set_text(c_vals[i], v[i]);
    lv_obj_set_style_text_color(c_vals[i], bad[i] ? K_CORAL : K_TEXT, 0);
  }
}

void card_destroy(void*) {
  if (!g_card) return;
  sheet_destroy(g_card);
  g_card = nullptr;
}
void card_closed(Sheet*) { lv_async_call(card_destroy, nullptr); }

void settings_btn(lv_event_t*) { if (g_hk.settings) g_hk.settings(); }
void ambient_btn(lv_event_t*) { if (g_hk.ambient) g_hk.ambient(); }

void open_card(lv_event_t*) {
  if (g_card) return;
  g_card = sheet_new(g_root, "home", K_SKY, "Status", nullptr, 0, nullptr);
  g_card->on_closed = card_closed;
  ui_button(g_card->sheet, 920, 8, 240, 72, "Settings", "sliders", false, K_SKY, settings_btn, nullptr);   // left of the close button
  if (g_hk.ambient) ui_button(g_card->sheet, 640, 8, 260, 72, "Clock screen", "moon", false, K_SKY, ambient_btn, nullptr);
  lv_obj_add_flag(g_card->status, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(g_card->dot, LV_OBJ_FLAG_HIDDEN);
  static const char* const names[4] = {"Home Assistant", "Wi-Fi", "Battery", "Screen"};
  for (int i = 0; i < 4; i++) {
    ui_label(g_card->panes[0], names[i], &tab5_inter_b_32, K_DIM, 32, 24 + i * 84);
    c_vals[i] = ui_label(g_card->panes[0], "", &tab5_inter_m_32, K_TEXT, 420, 24 + i * 84);
    lv_obj_set_width(c_vals[i], 820);
  }
  card_values();
  sheet_open(g_card);
}

// ---- settings ---------------------------------------------------------------------------------------------------------------
Sheet* g_set;
HomeSettings g_sv;
SettingsHooks g_shk;
lv_obj_t* g_bright_slider;
lv_obj_t *g_setup_label, *g_setup_btn, *g_setup_cancel, *g_setup_go;   // the "Set up again" row and its confirmation, in place
lv_obj_t *g_erase_btn, *g_erase_sub, *g_erase_cancel, *g_erase_go;     // "Erase everything" and its confirmation, in the same row
std::vector<hacore::DeviceRow> g_dev_rows;   // the Devices tab: every device, in the list's order
std::vector<char> g_dev_hidden, g_dev_hidden0;   // per row: 1 when hidden now / when the tab was built
lv_obj_t *g_dev_note, *g_dev_save;
std::vector<lv_obj_t*> g_dev_sw;   // the switch of each row
bool g_dev_built;
lv_obj_t *g_lan_sw, *g_lan_card, *g_lan_pin, *g_lan_addr, *g_lan_host, *g_lan_left, *g_lan_edit, *g_lan_note;   // "Set up from a computer"
lv_timer_t* g_lan_timer;
lv_obj_t *g_about_main[7], *g_about_side[7];   // the About tab's rows, in the order of kAboutRows
lv_obj_t *g_about_licence, *g_about_note;
lv_timer_t* g_about_timer;
constexpr int kDimChoices[5] = {30, 60, 120, 300, 600};

void settings_destroy(void*) {
  if (!g_set) return;
  if (g_lan_timer) { lv_timer_delete(g_lan_timer); g_lan_timer = nullptr; }
  if (g_about_timer) { lv_timer_delete(g_about_timer); g_about_timer = nullptr; }
  sheet_destroy(g_set);
  for (lv_obj_t*& v : g_about_main) v = nullptr;
  for (lv_obj_t*& v : g_about_side) v = nullptr;
  g_about_licence = g_about_note = nullptr;
  g_set = nullptr;
  g_bright_slider = g_setup_label = g_setup_btn = g_setup_cancel = g_setup_go = nullptr;
  g_erase_btn = g_erase_sub = g_erase_cancel = g_erase_go = nullptr;
  g_dev_note = g_dev_save = nullptr;
  g_dev_sw.clear();
  g_dev_built = false;
  g_dev_rows.clear();
  g_dev_hidden.clear();
  g_dev_hidden0.clear();
  g_lan_sw = g_lan_card = g_lan_pin = g_lan_addr = g_lan_host = g_lan_left = g_lan_edit = g_lan_note = nullptr;
  if (g_shk.closed) g_shk.closed();
}
void settings_closed(Sheet*) { lv_async_call(settings_destroy, nullptr); }
// The subtitle says what the tab does: the first two keep what is changed, About only shows.
// The tabs are symbols only, so the subtitle is what names the tab (and the first thing a Display tab user needs to know: changes apply at once).
void devices_build();
void settings_tab_changed(int i) {
  static const char* const names[4] = {"Display · saved at once", "Setup · set up again, erase", "About · this panel", "Devices · show or hide"};
  if (g_set && i >= 0 && i < 4) sheet_sub(g_set, names[i]);
  if (g_set && i == 3) devices_build();   // the list has some 70 rows: built when first looked at, not when Settings opens
}
void settings_changed() { if (g_shk.changed) g_shk.changed(g_sv); }
void start_cb(int idx, bool, void*) { g_sv.start_clock = idx == 1; settings_changed(); }
void motion_cb(int idx, bool, void*) { g_sv.reduced_motion = idx == 1; home_set_motion(g_sv.reduced_motion); settings_changed(); }
void dim_cb(int idx, bool, void*) { if (idx >= 0 && idx < 5) { g_sv.dim_after_s = kDimChoices[idx]; settings_changed(); } }
void bright_cb(lv_event_t* e) {
  lv_obj_t* s = lv_event_get_target_obj(e);
  g_sv.brightness = (int)lv_slider_get_value(s);
  char b[12];
  snprintf(b, sizeof b, "%d%%", g_sv.brightness);
  lv_label_set_text(ui_slider_val(s), b);
  settings_changed();
}

// The bottom row of the Setup tab has three states. 0: "Erase everything" at the far left and, opposite it, the question and "Set up again".
// 1: "Set up again" asked once, in the same row (Cancel and Restart). 2: "Erase everything" asked once (Keep everything and Erase), with what goes and
// that it cannot be undone. Erasing sits as far from the everyday button as the row allows.
void set_shown(lv_obj_t* o, bool on) { if (!o) return; if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN); }
void setup_ask(int mode) {
  if (!g_setup_label) return;
  lv_label_set_text(g_setup_label, mode == 1 ? "Restart into setup? Your layout is kept."
                                   : mode == 2 ? "Erase everything? This can't be undone." : "Wi-Fi or Home Assistant changed?");
  lv_obj_set_style_text_color(g_setup_label, mode == 2 ? K_TEXT : K_DIM, 0);
  lv_obj_set_pos(g_setup_label, mode == 0 ? 492 : 32, mode == 2 ? 420 : 447);
  set_shown(g_setup_btn, mode == 0);
  set_shown(g_erase_btn, mode == 0);
  set_shown(g_setup_cancel, mode == 1);
  set_shown(g_setup_go, mode == 1);
  set_shown(g_erase_sub, mode == 2);
  set_shown(g_erase_cancel, mode == 2);
  set_shown(g_erase_go, mode == 2);
  if (g_erase_sub) {
    lv_label_set_text(g_erase_sub, "Deletes Wi-Fi, token, devices and layout.\nHome Assistant is not changed.");
    lv_obj_set_style_text_color(g_erase_sub, K_DIM, 0);
  }
}
// "Set up from a computer": the switch starts and stops the service, and once a second the card shows its PIN, address and time left.
// The service can turn itself off (ten minutes, five wrong PINs): the switch follows it.
void lan_refresh() {
  if (!g_lan_sw || !g_shk.lan_get) return;
  LanInfo i;
  g_shk.lan_get(i);
  if (i.on) lv_obj_add_state(g_lan_sw, LV_STATE_CHECKED); else lv_obj_remove_state(g_lan_sw, LV_STATE_CHECKED);
  if (!i.on) { lv_obj_add_flag(g_lan_card, LV_OBJ_FLAG_HIDDEN); return; }
  lv_obj_add_flag(g_lan_note, LV_OBJ_FLAG_HIDDEN);
  lv_obj_remove_flag(g_lan_card, LV_OBJ_FLAG_HIDDEN);
  char b[96];
  snprintf(b, sizeof b, "%.3s %s", i.pin, i.pin + (strlen(i.pin) > 3 ? 3 : 0));
  lv_label_set_text(g_lan_pin, b);
  snprintf(b, sizeof b, "http://%s", i.address);
  lv_label_set_text(g_lan_addr, b);
  snprintf(b, sizeof b, "or %s (a Mac can take 5 s to find that name)", i.host);
  lv_label_set_text(g_lan_host, b);
  snprintf(b, sizeof b, "Turns off in %d:%02d. Five wrong PINs turn it off sooner.", i.seconds_left / 60, i.seconds_left % 60);
  lv_label_set_text(g_lan_left, b);
  if (i.editing) lv_obj_remove_flag(g_lan_edit, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(g_lan_edit, LV_OBJ_FLAG_HIDDEN);
}
void lan_tick(lv_timer_t*) { lan_refresh(); }

// The About tab: what and which one this is, and how it is doing.
constexpr const char* kAboutRows[7] = {"Version", "Build", "Panel", "Address", "Wi-Fi", "Home Assistant", "Memory"};
void about_set(lv_obj_t* l, const char* t) { if (strcmp(lv_label_get_text(l), t)) lv_label_set_text(l, t); }
void about_refresh() {
  if (!g_about_main[0] || !g_shk.about) return;
  AboutInfo a;
  g_shk.about(a);
  for (int i = 0; i < 7; i++) {
    about_set(g_about_main[i], a.row[i].main);
    about_set(g_about_side[i], a.row[i].side);
    const int t = a.row[i].tone;
    lv_obj_set_style_text_color(g_about_main[i], t == 1 ? K_MINT : t == 2 ? K_AMBER : t == 3 ? K_CORAL : K_TEXT, 0);
  }
  about_set(g_about_licence, a.licence);
  about_set(g_about_note, a.expansion);
}
void about_tick(lv_timer_t*) { about_refresh(); }
// Seven taps on the Version row, each within 2 s of the one before, play the start-up sequence. Nothing shows before the seventh.
void about_version_tap(lv_event_t*) {
  static int taps = 0;
  static uint32_t last = 0;
  const uint32_t now = lv_tick_get();
  if (now - last > 2000) taps = 0;
  last = now;
  if (++taps < 7) return;
  taps = 0;
  if (!g_shk.egg) return;
  EggInfo info;
  info.reduced = g_sv.reduced_motion;
  g_shk.egg(info);
  egg_show(g_root, info);
}
void lan_sw_cb(lv_event_t* e) {
  lv_obj_t* sw = lv_event_get_target_obj(e);
  const bool on = lv_obj_has_state(sw, LV_STATE_CHECKED);
  if (g_shk.lan_set && !g_shk.lan_set(on)) {   // it could not start: say why and put the switch back
    lv_obj_remove_state(sw, LV_STATE_CHECKED);
    lv_label_set_text(g_lan_note, "Couldn't start. Check that the panel is on the Wi-Fi.");
    lv_obj_remove_flag(g_lan_note, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  lan_refresh();
}

void setup_btn_cb(lv_event_t*) { setup_ask(1); }
void setup_cancel_cb(lv_event_t*) { setup_ask(0); }
void setup_go_cb(lv_event_t*) { if (g_shk.setup_again) g_shk.setup_again(); }
void erase_btn_cb(lv_event_t*) { setup_ask(2); }

// ---- Devices tab: show or hide a device on the home screen ------------------------------------------------------
// Every device the profile knows, shown or hidden, grouped by room; a switch per device. The list keeps its rows in place while it is edited.
// Nothing is saved until "Save and restart": the home screen is built once at start-up, so the panel restarts to show the change.
const char* kind_label(hacore::Kind k) {
  using hacore::Kind;
  switch (k) {
    case Kind::Light: return "Light";
    case Kind::Plug: return "Plug";
    case Kind::Media: return "Media player";
    case Kind::Fan: return "Fan or purifier";
    case Kind::Humidifier: return "Humidifier";
    case Kind::Vacuum: return "Vacuum";
    case Kind::Climate: return "Thermostat";
    case Kind::Door: return "Door sensor";
    case Kind::Scene: return "Scene";
    default: return "";
  }
}
void devices_note(const char* warn) {
  if (!g_dev_note) return;
  int hidden = 0, changed = 0;
  for (size_t i = 0; i < g_dev_hidden.size(); i++) { hidden += g_dev_hidden[i]; changed += g_dev_hidden[i] != g_dev_hidden0[i]; }
  char b[96];
  if (warn) snprintf(b, sizeof b, "%s", warn);
  else snprintf(b, sizeof b, changed ? "%d shown, %d hidden. Save to apply." : "%d shown, %d hidden", (int)g_dev_rows.size() - hidden, hidden);
  lv_label_set_text(g_dev_note, b);
  lv_obj_set_style_text_color(g_dev_note, warn ? K_CORAL : K_DIM, 0);
  set_shown(g_dev_save, changed > 0);
}
void dev_switch_cb(lv_event_t* e) {
  lv_obj_t* sw = lv_event_get_target_obj(e);
  const int i = (int)(intptr_t)lv_event_get_user_data(e);
  if (i < 0 || i >= (int)g_dev_hidden.size()) return;
  const bool shown = lv_obj_has_state(sw, LV_STATE_CHECKED);
  g_dev_hidden[i] = !shown;
  int left = 0;
  for (char h : g_dev_hidden) left += !h;
  if (!left) {   // the last shown device stays: with none, the panel would rebuild its layout from Home Assistant at the next start
    g_dev_hidden[i] = 0;
    lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_label_set_text((lv_obj_t*)lv_obj_get_user_data(sw), "Shown");
    lv_obj_set_style_text_color((lv_obj_t*)lv_obj_get_user_data(sw), K_TEXT, 0);
    devices_note("Keep at least one device shown.");
    return;
  }
  lv_obj_t* word = (lv_obj_t*)lv_obj_get_user_data(sw);
  lv_label_set_text(word, shown ? "Shown" : "Hidden");
  lv_obj_set_style_text_color(word, shown ? K_TEXT : K_DIM, 0);
  devices_note(nullptr);
}
void dev_save_cb(lv_event_t*) {
  if (!g_shk.devices) return;
  std::vector<std::string> ids;
  for (size_t i = 0; i < g_dev_rows.size(); i++) if (g_dev_hidden[i]) ids.push_back(g_dev_rows[i].id);
  const int r = g_shk.devices(ids);   // on success the panel restarts and never gets here
  devices_note(r == 1 ? "The layout changed from a computer. Close Settings and open it again."
               : r == 2 ? "Keep at least one device shown." : "Could not save. Try again.");
}
void devices_build() {
  if (g_dev_built || !g_set || !g_shk.devices) return;
  g_dev_built = true;
  const uint32_t t0 = millis();
  lv_obj_t* p = g_set->panes[3];
  g_dev_rows = hacore::device_rows(g_profile);
  g_dev_hidden.assign(g_dev_rows.size(), 0);
  for (size_t i = 0; i < g_dev_rows.size(); i++) g_dev_hidden[i] = !g_dev_rows[i].shown;
  g_dev_hidden0 = g_dev_hidden;
  g_dev_sw.assign(g_dev_rows.size(), nullptr);

  lv_obj_t* list = lv_obj_create(p);
  lv_obj_remove_style_all(list);
  lv_obj_set_pos(list, 32, 12);
  lv_obj_set_size(list, 1216, 396);
  lv_obj_set_flex_flow(list, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_style_pad_row(list, 12, 0);
  lv_obj_set_style_pad_column(list, 12, 0);
  lv_obj_set_scroll_dir(list, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
  std::string room;
  for (size_t i = 0; i < g_dev_rows.size(); i++) {
    const hacore::DeviceRow& d = g_dev_rows[i];
    if (d.room_id != room) {
      room = d.room_id;
      lv_obj_t* h = ui_label(list, d.room_name.c_str(), &tab5_inter_b_32, K_DIM, 0, 0);
      lv_obj_set_width(h, 1216);
      if (i) lv_obj_set_style_pad_top(h, 20, 0);
    }
    lv_obj_t* sw = ui_switch_row(list, 0, 0, 602, d.name.c_str(), kind_label(d.kind), d.shown, K_SKY, dev_switch_cb, (void*)(intptr_t)i);
    g_dev_sw[i] = sw;
    lv_obj_t* row = lv_obj_get_parent(sw);
    for (uint32_t k = 0; k < 2; k++) {   // the name and the kind: one line each, cut with dots; text starts 28 px in
      lv_obj_t* l = lv_obj_get_child(row, k);
      lv_obj_set_x(l, 28);
      lv_obj_set_width(l, 338);
      lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    }
    lv_obj_t* word = (lv_obj_t*)lv_obj_get_user_data(sw);   // "Shown" and "Hidden" instead of On and Off
    lv_obj_set_width(word, 100);
    lv_obj_set_x(word, 602 - 96 - 20 - 12 - 100);
    lv_label_set_text(word, d.shown ? "Shown" : "Hidden");
    lv_obj_set_style_text_color(word, d.shown ? K_TEXT : K_DIM, 0);
  }
  g_dev_note = ui_label(p, "", &tab5_inter_b_26, K_DIM, 32, 447);
  lv_obj_set_width(g_dev_note, 880);
  lv_label_set_long_mode(g_dev_note, LV_LABEL_LONG_DOT);
  g_dev_save = ui_button(p, 948, 424, 300, 80, "Save and restart", "check", true, K_SKY, dev_save_cb, nullptr);
  lv_obj_set_style_radius(g_dev_save, 16, 0);
  devices_note(nullptr);
  LOGI("home", "devices tab built: %u rows, %d objects, %u ms", (unsigned)g_dev_rows.size(), ui_count(p), (unsigned)(millis() - t0));
}
void erase_go_cb(lv_event_t*) {
  if (!g_shk.erase || g_shk.erase()) return;   // on success the panel restarts and never gets here
  lv_label_set_text(g_setup_label, "Could not erase everything. Try again.");
  lv_obj_set_style_text_color(g_setup_label, K_CORAL, 0);
  lv_label_set_text(g_erase_sub, "Some saved details are still on the panel.");
}

void ribbon_build(lv_obj_t* root) {
  lv_obj_t* hit = ui_box(root, 880, 8, 368, 72, K_BG, 20);
  lv_obj_set_style_bg_opa(hit, LV_OPA_TRANSP, 0);
  lv_obj_set_style_bg_opa(hit, LV_OPA_COVER, LV_STATE_PRESSED);
  lv_obj_set_style_bg_color(hit, K_SURF, LV_STATE_PRESSED);
  lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(hit, open_card, LV_EVENT_CLICKED, nullptr);

  r_fault = ui_label(root, "", &tab5_inter_m_32, K_CORAL, 0, 0);   // as wide as its text, its right edge fixed at x 860
  lv_obj_align(r_fault, LV_ALIGN_TOP_RIGHT, -(1280 - 860), 22);
  r_ha = ui_icon(root, "home_ok", 40, K_MINT, 904, 24);
  static const char* const arcs[4] = {"wifi_dot", "wifi_a1", "wifi_a2", "wifi_a3"};
  for (int i = 0; i < 4; i++) r_w[i] = ui_icon(root, arcs[i], 40, K_TEXT, 972, 24);
  r_cut = ui_icon(root, "slash", 40, K_CORAL, 972, 24);
  // Battery drawn from boxes so the fill shows the level: a 52x26 body, a nub, the percentage, and a bolt while charging.
  r_bat = ui_box(root, 1042, 31, 52, 26, K_BG, 7);
  lv_obj_set_style_bg_opa(r_bat, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(r_bat, 3, 0);
  r_fill = ui_box(root, 1047, 36, 42, 16, K_TEXT, 3);
  r_nub = ui_box(root, 1094, 38, 4, 12, K_TEXT, 2);
  r_pct = ui_label(root, "", &tab5_inter_b_26, K_TEXT, 1108, 28);
  lv_obj_set_size(r_pct, 100, 34);   // "100%" is about 80 px wide; a narrower label wraps the percent sign
  lv_label_set_long_mode(r_pct, LV_LABEL_LONG_CLIP);
  r_bolt = ui_icon(root, "bolt", 32, K_AMBER, 1214, 28);
}

// An endless spinner is motion nobody can stop (2.2.2): after 30 s of connecting it becomes the static refresh symbol.
lv_timer_t* g_spin_timer;
void spin_stop(lv_timer_t*) {
  g_spin_timer = nullptr;
  ui_anim_spin(r_ha, 0);
  lv_obj_set_style_transform_rotation(r_ha, 0, 0);
  ui_icon_set(r_ha, "refresh", 40);
  lv_obj_set_style_image_recolor(r_ha, K_AMBER, 0);
}

// The notice sits just left of the fault word, so the two never overlap.
void place_note() {
  lv_obj_update_layout(r_fault);
  const int fw = lv_obj_get_width(r_fault);
  const int right = fw > 0 ? 860 - fw - 28 : 860;
  lv_obj_align(g_note, LV_ALIGN_TOP_RIGHT, -(1280 - right), 24);
}

void ribbon_update() {
  if (!r_ha) return;
  const HomeLink& l = g_link;
  // Home Assistant symbol: its shape says what is wrong.
  const char* icon = "home_ok";
  lv_color_t c = K_MINT;
  ui_anim_spin(r_ha, 0);
  lv_obj_set_style_transform_rotation(r_ha, 0, 0);
  if (l.ha == HomeLink::Rejected) { icon = "lock"; c = K_CORAL; }
  else if (!l.wifi_up) { icon = "home"; c = K_EDGE; }
  else if (l.ha == HomeLink::Reconnecting) { icon = "refresh"; c = K_AMBER; }
  else if (l.ha == HomeLink::Connecting) { icon = "spinner"; c = K_AMBER; }
  ui_icon_set(r_ha, icon, 40);
  lv_obj_set_style_image_recolor(r_ha, c, 0);
  if (l.ha == HomeLink::Connecting && l.wifi_up) {
    ui_anim_spin(r_ha, 1100);
    if (!g_spin_timer) { g_spin_timer = lv_timer_create(spin_stop, 30000, nullptr); lv_timer_set_repeat_count(g_spin_timer, 1); }
  } else if (g_spin_timer) {
    lv_timer_delete(g_spin_timer);
    g_spin_timer = nullptr;
  }

  // Wi-Fi fan: the dot while linked, plus up to three arcs from the inside out.
  const int n = arcs_of(l);
  lv_obj_set_style_image_recolor(r_w[0], l.wifi_up ? K_TEXT : K_EDGE, 0);
  for (int i = 1; i < 4; i++) lv_obj_set_style_image_recolor(r_w[i], n >= i ? K_TEXT : kArcOff, 0);
  if (l.wifi_up) lv_obj_add_flag(r_cut, LV_OBJ_FLAG_HIDDEN); else lv_obj_remove_flag(r_cut, LV_OBJ_FLAG_HIDDEN);

  // Battery
  const bool have = l.battery >= 0;
  for (lv_obj_t* o : {r_bat, r_fill, r_nub, r_pct}) {
    if (have) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
  }
  if (l.charging && have) lv_obj_remove_flag(r_bolt, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(r_bolt, LV_OBJ_FLAG_HIDDEN);
  if (have) {
    const lv_color_t bc = battery_low(l) ? K_CORAL : K_TEXT;
    lv_obj_set_style_border_color(r_bat, bc, 0);
    lv_obj_set_style_bg_color(r_fill, bc, 0);
    lv_obj_set_style_bg_color(r_nub, bc, 0);
    lv_obj_set_style_text_color(r_pct, bc, 0);
    lv_obj_set_width(r_fill, std::max(3, 42 * std::min(l.battery, 100) / 100));
    char b[8];
    snprintf(b, sizeof b, "%d%%", std::min(l.battery, 100));
    lv_label_set_text(r_pct, b);
  }

  // The word for the worst fault, nothing when healthy.
  const char* w = fault_word(l);
  lv_label_set_text(r_fault, w);
  lv_obj_set_style_text_color(r_fault, l.ha == HomeLink::Reconnecting || (l.ha == HomeLink::Connecting && l.wifi_up) ? K_AMBER : K_CORAL, 0);

  // Everything below the ribbon dims while commands cannot go out.
  g_online = link_ok(l);
  if (g_veil) { if (g_online) lv_obj_add_flag(g_veil, LV_OBJ_FLAG_HIDDEN); else lv_obj_remove_flag(g_veil, LV_OBJ_FLAG_HIDDEN); }
  if (g_room_veil) { if (g_online) lv_obj_add_flag(g_room_veil, LV_OBJ_FLAG_HIDDEN); else lv_obj_remove_flag(g_room_veil, LV_OBJ_FLAG_HIDDEN); }
  card_values();
  if (g_modal && !g_note_timer) modal_sub();
  if (!lv_obj_has_flag(g_note, LV_OBJ_FLAG_HIDDEN)) place_note();
}

}  // namespace

void home_note(const char* text) {
  if (!g_note) return;
  LOGI("home", "note: %s", text);
  if (g_modal) {
    lv_obj_set_style_text_color(g_modal->sub, K_CORAL, 0);
    sheet_sub(g_modal, "%s", text);
  } else {
    lv_label_set_text(g_note, text);
    lv_obj_remove_flag(g_note, LV_OBJ_FLAG_HIDDEN);
    place_note();
  }
  if (g_note_timer) lv_timer_delete(g_note_timer);
  g_note_timer = lv_timer_create(note_done, 5000, nullptr);
  lv_timer_set_repeat_count(g_note_timer, 1);
}

void home_show(lv_obj_t* root, const hacore::Profile& profile, const HomeHooks& hooks) {
  g_root = root;
  g_profile = profile;
  g_hk = hooks;
  g_reduced = g_profile.panel.motion == "reduced";
  ui_press_scale_enable(!g_reduced);
  g_states.assign(g_profile.entities.size(), hacore::TileState{});
  for (hacore::TileState& s : g_states) s.text = "Waiting for data";
  g_card_of.assign(g_profile.entities.size(), -1);
  g_cards.clear();

  ui_label(root, g_profile.panel.name.c_str(), &tab5_inter_b_40, K_TEXT, 32, 18);
  g_note = ui_label(root, "", &tab5_inter_m_26, K_CORAL, 0, 0);
  lv_obj_set_style_max_width(g_note, 400, 0);   // as wide as its text; place_note() puts it left of the fault word
  lv_obj_add_flag(g_note, LV_OBJ_FLAG_HIDDEN);

  lv_obj_t* grid = lv_obj_create(root);
  lv_obj_remove_style_all(grid);
  lv_obj_set_pos(grid, 32, kGridY);
  lv_obj_set_size(grid, 1216, 720 - kGridY);
  lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_style_pad_row(grid, kGap, 0);
  lv_obj_set_style_pad_column(grid, kGap, 0);
  lv_obj_set_scroll_dir(grid, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(grid, LV_SCROLLBAR_MODE_OFF);

  // One card per room that has something in it.
  for (int r = 0; r < (int)g_profile.rooms.size() && (int)g_cards.size() < kMaxRooms; r++) {
    Card c;
    c.room = r;
    for (size_t i = 0; i < g_profile.entities.size(); i++)
      if (g_profile.entities[i].room == g_profile.rooms[r].id) {
        g_card_of[i] = (int)g_cards.size();
        c.count++;
        c.power = c.power || hacore::power_kind(g_profile.entities[i].kind);
      }
    if (!c.count) continue;
    c.power = c.power && g_hk.power;
    const int idx = (int)g_cards.size();
    lv_obj_t* box = lv_obj_create(grid);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, kTileW, kTileH);
    lv_obj_set_style_radius(box, 24, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(box, K_SURF, 0);
    lv_obj_set_style_bg_color(box, lv_color_lighten(K_SURF, 30), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(box, 2, 0);
    lv_obj_set_style_border_color(box, K_EDGE, 0);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
    ui_press_scale(box);
    lv_obj_add_flag(box, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_event_cb(box, card_cb, LV_EVENT_CLICKED, (void*)(intptr_t)idx);
    int tx = 20;   // where the name and the summary start
    if (c.power) {
      // The left of the card is the quick switch (all the room's lamps and plugs): a round button with the room's icon, in a strip of its own
      // that lights when pressed, and a thin line between it and the rest of the card, which opens the room.
      tx = kPowerW + 16;
      lv_obj_t* z = lv_obj_create(box);
      lv_obj_remove_style_all(z);
      lv_obj_set_pos(z, 0, 0);
      lv_obj_set_size(z, kPowerW, kTileH);
      lv_obj_set_style_radius(z, 24, 0);
      lv_obj_set_style_bg_color(z, lv_color_white(), LV_STATE_PRESSED);
      lv_obj_set_style_bg_opa(z, 40, LV_STATE_PRESSED);
      lv_obj_remove_flag(z, LV_OBJ_FLAG_SCROLLABLE);
      lv_obj_add_flag(z, LV_OBJ_FLAG_CLICKABLE);
      lv_obj_add_event_cb(z, power_cb, LV_EVENT_CLICKED, (void*)(intptr_t)idx);
      c.pw_ring = ui_box(z, (kPowerW - 72) / 2, (kTileH - 72) / 2, 72, 72, K_RAISE, 36);
      lv_obj_set_style_border_width(c.pw_ring, 2, 0);
      lv_obj_set_style_border_color(c.pw_ring, K_EDGE, 0);
      c.icon = ui_icon(c.pw_ring, room_icon(g_profile.rooms[r]), 40, K_TEXT, 14, 14);   // 72 less 2 + 2 of outline, 40 wide: 14 each side
      ui_box(box, kPowerW, 22, 2, kTileH - 44, K_EDGE, 0);
    } else {
      c.icon = ui_icon(box, room_icon(g_profile.rooms[r]), 40, K_TEXT, 20, 10);
    }
    const std::string name = room_name(g_profile.rooms[r]);
    lv_obj_t* nm = ui_label(box, name.c_str(), &tab5_inter_b_32, K_TEXT, tx, 54);
    lv_obj_set_size(nm, kTileW - tx - 60, 40);
    lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
    ui_icon(box, "chevron", 32, K_DIM, kTileW - 56, 14);
    c.summary = ui_label(box, "", &tab5_inter_m_32, K_DIM, tx, 96);
    lv_obj_set_size(c.summary, kTileW - tx - 16, 40);
    lv_label_set_long_mode(c.summary, LV_LABEL_LONG_DOT);
    g_cards.push_back(c);
    update_card(idx);
  }
  if (g_cards.size() > 9) {   // more than three rows: shrink the grid and give the arrow a strip of its own
    lv_obj_set_height(grid, 720 - kGridY - 80);
    pager_make(root, 1176, 720 - 76, grid);
  }
  {
    std::string counts;
    for (const Card& c : g_cards) counts += " " + std::to_string(c.count);
    LOGI("home", "%u rooms:%s", (unsigned)g_cards.size(), counts.c_str());
  }

  // Shown while not online: dims the cards. Navigation still works. (The room modal carries its own.)
  g_veil = make_veil(root, 0, kGridY, 1280, 720 - kGridY, K_BG);
  ribbon_build(root);
  ribbon_update();
}

void home_toggle_room(int card) {
  if (g_modal || card < 0 || card >= (int)g_cards.size() || !g_hk.power) return;
  std::vector<int> ids;
  std::vector<hacore::Kind> kinds;
  std::vector<hacore::TileState> sts;
  for (size_t i = 0; i < g_card_of.size(); i++) {
    if (g_card_of[i] != card || !hacore::power_kind(g_profile.entities[i].kind)) continue;
    ids.push_back((int)i);
    kinds.push_back(g_profile.entities[i].kind);
    sts.push_back(g_states[i]);
  }
  const hacore::RoomPower p = hacore::room_power(kinds.data(), sts.data(), ids.size());
  if (p == hacore::RoomPower::None) { home_note("Nothing to switch: they are offline"); return; }
  if (!g_online) { home_note("Not sent: no connection"); return; }
  const bool target = p == hacore::RoomPower::TurnOn;
  int sent = 0, failed = 0;
  for (size_t k = 0; k < ids.size(); k++) {
    if (!sts[k].available || sts[k].on == target) continue;   // offline ones are left alone, the ones already right are not touched
    if (g_hk.power(ids[k], target)) sent++; else failed++;
  }
  LOGI("home", "room switch: %d sent, %d failed, %s", sent, failed, target ? "on" : "off");
  if (failed) home_note(sent ? "Some devices did not switch" : "Not sent: try again");
}

void home_open_room(int card) {
  if (g_modal || card < 0 || card >= (int)g_cards.size()) return;
  const hacore::ProfileRoom& r = g_profile.rooms[g_cards[card].room];
  g_open_card = card;
  g_modal = sheet_new(g_root, room_icon(r), K_AMBER, room_name(r).c_str(), nullptr, 0, nullptr);
  sheet_tall(g_modal);
  g_modal->on_closed = modal_closed;
  modal_sub();
  lv_obj_add_flag(g_modal->status, LV_OBJ_FLAG_HIDDEN);   // the top ribbon says it; not repeated here
  lv_obj_add_flag(g_modal->dot, LV_OBJ_FLAG_HIDDEN);
  lv_obj_t* pane = g_modal->panes[0];
  lv_obj_t* grid = lv_obj_create(pane);
  lv_obj_remove_style_all(grid);
  lv_obj_set_pos(grid, 32, 8);
  lv_obj_set_size(grid, 1216, kPaneH - 8);   // not lv_obj_get_height(pane): that is stale until the next layout pass
  lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_style_pad_row(grid, kGap, 0);
  lv_obj_set_style_pad_column(grid, kGap, 0);
  lv_obj_set_scroll_dir(grid, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(grid, LV_SCROLLBAR_MODE_OFF);
  g_tiles.clear();
  g_paused = clock_visible();
  build_cancel();
  g_bld.steps = plan_tiles(card);
  g_bld.grid = grid;
  g_bld.card = card;
  g_room_veil = make_veil(pane, 0, 0, 1280, kPaneH, K_SHEET);
  if (g_online) lv_obj_add_flag(g_room_veil, LV_OBJ_FLAG_HIDDEN);
  lv_obj_update_layout(pane);
  g_bld.pager = pager_make(g_modal->sheet, 1096, 8, grid);   // in the header, where the status text would be: left of the close button
  sheet_open(g_modal);
  if (g_bld.steps.empty()) build_finish();   // a room with nothing in it
  else g_bld.timer = lv_timer_create(build_tick, kBuildDelayMs, nullptr);
}

void home_close_room() { if (g_modal && !g_modal->closed) sheet_close(g_modal); }
bool home_room_open() { return g_modal != nullptr; }
int home_rooms() { return (int)g_cards.size(); }
int home_room_of(int entity) { return entity >= 0 && entity < (int)g_card_of.size() ? g_card_of[entity] : -1; }

void home_set_motion(bool reduced) {
  g_reduced = reduced;
  ui_press_scale_enable(!reduced);
  for (Tile& t : g_tiles) { motion_apply(t); ui_press_scale(t.box); }
  for (Card& c : g_cards) ui_press_scale(lv_obj_get_parent(c.summary));
  for (int i = 0; i < (int)g_cards.size(); i++) card_mark(i);
}

void home_set_tile(int entity, const hacore::TileState& state) {
  if (entity < 0 || entity >= (int)g_states.size()) return;
  g_states[entity] = state;
  for (Tile& t : g_tiles) if (t.entity == entity) { style(t); break; }
  if (g_card_of[entity] >= 0) update_card(g_card_of[entity]);
}

void home_link(const HomeLink& link) {
  if (!r_ha) return;
  const HomeLink& o = g_link;
  const bool same = link.ha == o.ha && link.wifi_up == o.wifi_up && arcs_of(link) == arcs_of(o) && link.battery == o.battery && link.charging == o.charging &&
                    link.dim_after_s == o.dim_after_s && (!g_card || link.rssi == o.rssi);
  if (same) { g_link.rssi = link.rssi; return; }
  g_link = link;
  ribbon_update();
}

void home_open_settings(const HomeSettings& now, const SettingsHooks& hooks) {
  if (g_set) return;
  g_sv = now;
  g_shk = hooks;
  static const char* const tabs[4] = {"@display", "@wifi", "@info", "@grid"};   // symbols: the screen, the network (Set up again), information, the devices
  g_set = sheet_new(g_root, "sliders", K_SKY, "Settings", tabs, hooks.about ? (hooks.devices ? 4 : 3) : 2, settings_tab_changed, true);
  sheet_tall(g_set);
  g_set->on_closed = settings_closed;
  lv_obj_add_flag(g_set->status, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(g_set->dot, LV_OBJ_FLAG_HIDDEN);
  settings_tab_changed(0);
  lv_obj_t* p = g_set->panes[0];

  ui_label(p, "Show at start", &tab5_inter_b_32, K_DIM, 32, 12);
  static const Item start[2] = {{"Home", nullptr, "home"}, {"Clock", nullptr, nullptr}};
  GroupSpec a;
  a.x = 32; a.y = 60; a.w = 602; a.cols = 2; a.bh = 80; a.gx = 12; a.accent = K_SKY; a.radius = 16; a.font = &tab5_inter_b_26;
  ui_group(p, start, 2, now.start_clock ? 1 : 0, a, start_cb, nullptr);

  ui_label(p, "Show the clock after", &tab5_inter_b_32, K_DIM, 32, 164);
  static const Item dim[5] = {{"30 s", nullptr, nullptr}, {"1 min", nullptr, nullptr}, {"2 min", nullptr, nullptr}, {"5 min", nullptr, nullptr}, {"10 min", nullptr, nullptr}};
  int sel = -1;
  for (int i = 0; i < 5; i++) if (kDimChoices[i] == now.dim_after_s) sel = i;
  GroupSpec b;
  b.x = 32; b.y = 212; b.w = 1216; b.cols = 5; b.bh = 80; b.gx = 12; b.accent = K_SKY; b.radius = 16; b.font = &tab5_inter_b_26;
  ui_group(p, dim, 5, sel, b, dim_cb, nullptr);

  ui_label(p, "Motion", &tab5_inter_b_32, K_DIM, 646, 12);
  static const Item mot[2] = {{"Full", nullptr, nullptr}, {"Reduced", nullptr, nullptr}};
  GroupSpec m;
  m.x = 646; m.y = 60; m.w = 602; m.cols = 2; m.bh = 80; m.gx = 12; m.accent = K_SKY; m.radius = 16; m.font = &tab5_inter_b_26;
  ui_group(p, mot, 2, now.reduced_motion ? 1 : 0, m, motion_cb, nullptr);
  ui_label(p, "Reduced: playing media, fans and vacuums stay still", &tab5_inter_m_22, K_DIM, 646, 142);

  // Same look as the other section labels: 24 px under the buttons above, the slider's knob 16 px under the text.
  ui_label(p, "Brightness", &tab5_inter_b_32, K_DIM, 32, 316);
  lv_obj_t* bright_val = ui_label(p, "", &tab5_inter_b_32, K_TEXT, 1248 - 300, 316);
  lv_obj_set_width(bright_val, 300);
  lv_obj_set_style_text_align(bright_val, LV_TEXT_ALIGN_RIGHT, 0);
  g_bright_slider = ui_slider(p, 32, 362, 1216, 10, 100, std::clamp(now.brightness, 10, 100), K_SKY, nullptr, bright_cb, nullptr);
  lv_obj_set_user_data(g_bright_slider, bright_val);
  lv_obj_send_event(g_bright_slider, LV_EVENT_VALUE_CHANGED, nullptr);
  g_sv.brightness = std::clamp(now.brightness, 10, 100);

  lv_obj_t* q = g_set->panes[1];   // the Setup tab
  if (g_shk.lan_set) {
    g_lan_sw = ui_switch_row(q, 32, 12, 1216, "Set up from a computer", "Edit your devices from a browser on this network. A PIN protects it.", false, K_SKY, lan_sw_cb, nullptr);
    {   // the row's text starts 28 px in, like the rows of the About cards
      lv_obj_t* row = lv_obj_get_parent(g_lan_sw);
      for (uint32_t k = 0; k < 2; k++) lv_obj_set_x(lv_obj_get_child(row, k), 28);
    }
    g_lan_note = ui_label(q, "", &tab5_inter_m_22, K_CORAL, 32, 100);
    lv_obj_add_flag(g_lan_note, LV_OBJ_FLAG_HIDDEN);
    g_lan_card = ui_box(q, 32, 104, 1216, 252, K_SURF, 20);
    ui_label(g_lan_card, "PIN", &tab5_inter_b_26, K_DIM, 28, 18);
    g_lan_pin = ui_label(g_lan_card, "", &tab5_inter_b_56, K_TEXT, 28, 50);
    ui_label(g_lan_card, "Open this in a browser on the same network", &tab5_inter_m_22, K_DIM, 380, 22);
    g_lan_addr = ui_label(g_lan_card, "", &tab5_inter_b_40, K_TEXT, 380, 52);
    g_lan_host = ui_label(g_lan_card, "", &tab5_inter_m_22, K_DIM, 380, 112);
    g_lan_left = ui_label(g_lan_card, "", &tab5_inter_m_22, K_DIM, 28, 164);
    g_lan_edit = ui_label(g_lan_card, "Being edited from a computer", &tab5_inter_b_26, K_MINT, 28, 204);
    lv_obj_add_flag(g_lan_edit, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_lan_card, LV_OBJ_FLAG_HIDDEN);
    g_lan_timer = lv_timer_create(lan_tick, 1000, nullptr);
    lan_refresh();
  }
  if (g_shk.setup_again) {
    // 32 px above the screen's bottom edge, like the 32 px side margins; the pane is 536 px tall.
    g_setup_label = ui_label(q, "Wi-Fi or Home Assistant changed?", &tab5_inter_b_26, K_DIM, 32, 447);
    g_setup_btn = ui_button(q, 948, 424, 300, 80, "Set up again", "wifi", false, K_SKY, setup_btn_cb, nullptr);
    g_setup_cancel = ui_button(q, 640, 424, 280, 80, "Cancel", nullptr, false, K_SKY, setup_cancel_cb, nullptr);
    g_setup_go = ui_button(q, 948, 424, 300, 80, "Restart", nullptr, true, K_AMBER, setup_go_cb, nullptr);
    for (lv_obj_t* b : {g_setup_btn, g_setup_cancel, g_setup_go}) lv_obj_set_style_radius(b, 16, 0);   // as the other buttons here
    if (g_shk.erase) {
      g_erase_btn = ui_button(q, 32, 424, 300, 80, "Erase everything", nullptr, false, K_CORAL, erase_btn_cb, nullptr);
      lv_obj_set_style_text_color(lv_obj_get_child(g_erase_btn, 1), K_CORAL, 0);
      g_erase_sub = ui_label(q, "", &tab5_inter_m_22, K_DIM, 32, 452);
      lv_obj_set_width(g_erase_sub, 588);
      g_erase_cancel = ui_button(q, 640, 424, 280, 80, "Keep everything", nullptr, false, K_SKY, setup_cancel_cb, nullptr);
      g_erase_go = ui_button(q, 948, 424, 300, 80, "Erase", nullptr, true, K_CORAL, erase_go_cb, nullptr);
      for (lv_obj_t* b : {g_erase_btn, g_erase_cancel, g_erase_go}) lv_obj_set_style_radius(b, 16, 0);
    }
    setup_ask(0);
  }
  if (g_shk.about) {
    // Two cards (this panel; its connections), each row a name, its main value and a detail on the right; then the licence and the name spelled out.
    constexpr int kRowH = 48, kPad = 10, kGap = 32, kSideW = 380;
    lv_obj_t* ab = g_set->panes[2];
    lv_obj_t* card[2] = {ui_box(ab, 32, 12, 1216, 3 * kRowH + 2 * kPad, K_SURF, 20), nullptr};
    card[1] = ui_box(ab, 32, 12 + 3 * kRowH + 2 * kPad + kGap, 1216, 4 * kRowH + 2 * kPad, K_SURF, 20);
    for (int i = 0; i < 7; i++) {
      lv_obj_t* c = card[i < 3 ? 0 : 1];
      const int r = i < 3 ? i : i - 3;
      lv_obj_t* row = c;
      int ry = kPad + r * kRowH;
      if (r > 0) { lv_obj_t* d = ui_box(c, 28, ry, 1160, 2, K_EDGE, 0); lv_obj_set_style_bg_opa(d, 70, 0); }
      if (i == 0 && g_shk.egg) {   // the first row is a button without a look: seven quick taps on it play the start-up sequence
        row = ui_box(c, 0, ry, 1216, kRowH, K_SURF, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, about_version_tap, LV_EVENT_CLICKED, nullptr);
        ry = 0;
      }
      // The three texts share one baseline (the 32 px value would otherwise sit 3 px lower than the 26 px name and detail).
      ui_label(row, kAboutRows[i], &tab5_inter_b_26, K_DIM, 28, ry + 8);
      g_about_main[i] = ui_label(row, "", &tab5_inter_m_32, K_TEXT, 300, ry + 2);
      lv_obj_set_size(g_about_main[i], 1216 - 300 - kSideW - 40, 40);
      lv_label_set_long_mode(g_about_main[i], LV_LABEL_LONG_DOT);
      g_about_side[i] = ui_label(row, "", &tab5_inter_m_26, K_DIM, 1216 - 28 - kSideW, ry + 8);
      lv_obj_set_size(g_about_side[i], kSideW, 34);
      lv_label_set_long_mode(g_about_side[i], LV_LABEL_LONG_DOT);
      lv_obj_set_style_text_align(g_about_side[i], LV_TEXT_ALIGN_RIGHT, 0);
    }
    const int below = 12 + 3 * kRowH + 2 * kPad + kGap + 4 * kRowH + 2 * kPad;
    g_about_licence = ui_label(ab, "", &tab5_inter_m_26, K_TEXT, 32, below + 14);   // on the cards' left edge
    g_about_note = ui_label(ab, "", &tab5_inter_m_22, K_DIM, 32, below + 50);
    lv_obj_set_width(g_about_note, 1184);
    about_refresh();
    g_about_timer = lv_timer_create(about_tick, 2000, nullptr);
  }
  sheet_open(g_set);
}
void home_settings_tab(int i) { if (g_set) { sheet_tab(g_set, i); settings_tab_changed(i); } }
#ifdef EGG_SHOT
void home_debug_version_taps(int n) { for (int i = 0; i < n; i++) about_version_tap(nullptr); }
#endif
#ifdef DEVICES_SHOT
void home_debug_dev_toggle(int i) { if (i >= 0 && i < (int)g_dev_sw.size() && g_dev_sw[i]) lv_obj_send_event(lv_obj_get_parent(g_dev_sw[i]), LV_EVENT_CLICKED, nullptr); }
void home_debug_dev_scroll(int y) { if (g_dev_sw.size() && g_dev_sw[0]) lv_obj_scroll_to_y(lv_obj_get_parent(lv_obj_get_parent(g_dev_sw[0])), y, LV_ANIM_OFF); }
int home_debug_dev_rows() { return (int)g_dev_rows.size(); }
#endif
#ifdef ERASE_SHOT
void home_debug_setup_ask(int mode) { setup_ask(mode); }
void home_debug_erase_go() { erase_go_cb(nullptr); }
#endif
void home_close_settings() { if (g_set && !g_set->closed) sheet_close(g_set); }
bool home_settings_open() { return g_set != nullptr; }

void home_open_status() { open_card(nullptr); }
void home_close_status() { if (g_card && !g_card->closed) sheet_close(g_card); }

#if defined(PRESS_DEMO) || defined(PRESS_STRESS)
void home_debug_press_card(int card, bool on) {
  if (card < 0 || card >= (int)g_cards.size()) return;
  lv_obj_t* b = lv_obj_get_parent(g_cards[card].summary);
  if (on) lv_obj_add_state(b, LV_STATE_PRESSED); else lv_obj_remove_state(b, LV_STATE_PRESSED);
}
void home_debug_press_tile(int tile, bool on) {
  if (tile < 0 || tile >= (int)g_tiles.size()) return;
  if (on) lv_obj_add_state(g_tiles[tile].box, LV_STATE_PRESSED); else lv_obj_remove_state(g_tiles[tile].box, LV_STATE_PRESSED);
}
#endif
