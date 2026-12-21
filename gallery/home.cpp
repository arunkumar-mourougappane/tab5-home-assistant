#include "home.h"

#include <Arduino.h>

#include <string>
#include <vector>

#include "ui.h"

namespace {

constexpr int kMaxTiles = 24;   // per room: a tile is about 7 objects and 2.5 KB of internal heap
constexpr int kMaxRooms = 18;
constexpr int kTileW = 396, kTileH = 148, kGap = 14, kGridY = 100;
constexpr int kPaneH = 720 - 96 - 88;   // the tall sheet's body (sheet_tall)

struct Tile {
  lv_obj_t *box, *icon, *name, *state, *bar, *more;
  int entity;
};
struct Card {
  int room;               // index into Profile::rooms
  lv_obj_t *icon, *summary;
  int count = 0;          // entities in the room
};

hacore::Profile g_profile;
HomeHooks g_hk;
std::vector<hacore::TileState> g_states;   // one per entity, kept while its tile is not on screen
std::vector<int> g_card_of;                // entity -> card, -1 for none
std::vector<Card> g_cards;
std::vector<Tile> g_tiles;                 // the open room's
lv_obj_t *g_root, *g_dot, *g_status, *g_note, *g_veil, *g_room_veil;
lv_timer_t* g_note_timer;
Sheet* g_modal;
int g_open_card = -1;
bool g_online = false;
std::string g_status_text = "Connecting…";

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

void update_card(int card) {
  Card& c = g_cards[card];
  const int on = lit_in(card);
  char buf[48];
  if (on > 0) snprintf(buf, sizeof buf, "%d on · %d devices", on, c.count);
  else snprintf(buf, sizeof buf, "%d device%s", c.count, c.count == 1 ? "" : "s");
  lv_label_set_text(c.summary, buf);
  lv_obj_t* box = lv_obj_get_parent(c.summary);
  lv_obj_set_style_bg_color(box, on > 0 ? lv_color_mix(K_AMBER, K_SURF, 48) : K_SURF, 0);
  lv_obj_set_style_border_color(box, on > 0 ? K_AMBER : K_EDGE, 0);
  lv_obj_set_style_image_recolor(c.icon, on > 0 ? K_AMBER : K_TEXT, 0);
  lv_obj_set_style_text_color(c.summary, on > 0 ? K_TEXT : K_DIM, 0);
}

// ---- tiles ------------------------------------------------------------------------------------------------------------
void style(Tile& t) {
  const hacore::ProfileEntity& e = g_profile.entities[t.entity];
  const hacore::TileState& s = g_states[t.entity];
  const lv_color_t a = accent(e.kind);
  const bool lit = s.available && s.on;
  const lv_color_t fill = lit ? lv_color_mix(a, K_SURF, 64) : K_SURF;
  lv_obj_set_style_bg_color(t.box, fill, 0);
  lv_obj_set_style_bg_color(t.box, lv_color_lighten(fill, 30), LV_STATE_PRESSED);
  lv_obj_set_style_border_color(t.box, lit ? a : K_EDGE, 0);
  lv_obj_set_style_image_recolor(t.icon, lit ? a : (s.available ? K_TEXT : K_DIM), 0);
  lv_obj_set_style_text_color(t.name, s.available ? K_TEXT : K_DIM, 0);
  lv_obj_set_style_text_color(t.state, lit ? K_TEXT : K_DIM, 0);
  lv_label_set_text(t.state, s.text.c_str());
  if (t.bar) {
    if (s.level > 0) { lv_obj_remove_flag(t.bar, LV_OBJ_FLAG_HIDDEN); lv_obj_set_width(t.bar, (kTileW - 40) * s.level / 100); }
    else lv_obj_add_flag(t.bar, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(t.bar, a, 0);
  }
}

void tile_cb(lv_event_t* e) { if (g_hk.tap) g_hk.tap((int)(intptr_t)lv_event_get_user_data(e)); }
void more_cb(lv_event_t* e) { if (g_hk.more) g_hk.more((int)(intptr_t)lv_event_get_user_data(e)); }

int section_of(const hacore::ProfileEntity& e) { return e.kind == hacore::Kind::Scene ? 2 : e.group ? 0 : 1; }

void build_tiles(lv_obj_t* parent, int card) {
  g_tiles.clear();
  const std::string& rid = g_profile.rooms[g_cards[card].room].id;
  // Three sections, in this order: the room's own group (all its lights at once), its devices, its scenes.
  static const char* const kSection[] = {"Room", "Devices", "Scenes"};
  for (int sec = 0, i = 0; sec < 3 && (int)g_tiles.size() < kMaxTiles; sec++) {
   bool header = false;
   for (i = 0; i < (int)g_profile.entities.size(); i++) {
    const hacore::ProfileEntity& e = g_profile.entities[i];
    if (e.room != rid || section_of(e) != sec) continue;
    if ((int)g_tiles.size() >= kMaxTiles) { Serial.printf("[home] room has more than %d tiles; the rest are not shown\n", kMaxTiles); break; }
    if (!header) {   // a full-width label makes the flex grid start a new row
      header = true;
      lv_obj_t* h = ui_label(parent, kSection[sec], &tab5_inter_b_26, K_DIM, 0, 0);
      lv_obj_set_width(h, 1216);
      lv_obj_set_style_pad_top(h, g_tiles.empty() ? 0 : 10, 0);
    }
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
    lv_obj_add_flag(t.box, LV_OBJ_FLAG_EVENT_BUBBLE);   // so a drag on a tile scrolls the grid
    lv_obj_add_event_cb(t.box, tile_cb, LV_EVENT_CLICKED, (void*)(intptr_t)i);
    t.icon = ui_icon(t.box, icon_of(e.kind), 40, K_TEXT, 20, 14);
    t.name = ui_label(t.box, e.name.c_str(), &tab5_inter_b_26, K_TEXT, 20, 66);
    lv_obj_set_size(t.name, kTileW - 40, 34);   // fixed height: a long name ends in "..." instead of wrapping over the state
    lv_label_set_long_mode(t.name, LV_LABEL_LONG_DOT);
    t.state = ui_label(t.box, "", &tab5_inter_m_26, K_DIM, 20, 100);
    lv_obj_set_size(t.state, kTileW - 40, 34);
    lv_label_set_long_mode(t.state, LV_LABEL_LONG_DOT);
    if (e.kind == hacore::Kind::Light) {
      t.bar = ui_box(t.box, 20, kTileH - 14, 10, 6, K_AMBER, 3);
      lv_obj_add_flag(t.bar, LV_OBJ_FLAG_HIDDEN);
    }
    if (hacore::kind_has_sheet(e.kind)) {
      t.more = ui_box(t.box, kTileW - 80, 6, 72, 72, K_RAISE, 36);
      lv_obj_add_flag(t.more, LV_OBJ_FLAG_CLICKABLE);
      lv_obj_set_style_border_width(t.more, 2, 0);
      lv_obj_set_style_border_color(t.more, K_EDGE, 0);
      lv_obj_add_event_cb(t.more, more_cb, LV_EVENT_CLICKED, (void*)(intptr_t)i);
      ui_icon(t.more, "more", 32, K_TEXT, 18, 18);
    }
    g_tiles.push_back(t);
    style(g_tiles.back());
   }
  }
}

// ---- the room modal -----------------------------------------------------------------------------------------------------
void veil_note(lv_event_t*) { home_note("Not sent: no connection"); }

lv_obj_t* make_veil(lv_obj_t* parent, int x, int y, int w, int h, lv_color_t c) {
  lv_obj_t* v = ui_box(parent, x, y, w, h, c, 0);
  lv_obj_set_style_bg_opa(v, 140, 0);
  lv_obj_add_flag(v, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(v, veil_note, LV_EVENT_CLICKED, nullptr);
  return v;
}

void modal_destroy(void*) {
  if (!g_modal) return;
  g_tiles.clear();
  g_room_veil = nullptr;
  sheet_destroy(g_modal);
  g_modal = nullptr;
  g_open_card = -1;
}
void modal_closed(Sheet*) { lv_async_call(modal_destroy, nullptr); }   // not from inside the close animation's own callback

void note_done(lv_timer_t*) {
  g_note_timer = nullptr;
  lv_obj_add_flag(g_note, LV_OBJ_FLAG_HIDDEN);
  if (g_modal) { lv_obj_set_style_text_color(g_modal->sub, K_DIM, 0); sheet_sub(g_modal, "%d devices", g_cards[g_open_card].count); }
}

void card_cb(lv_event_t* e) { home_open_room((int)(intptr_t)lv_event_get_user_data(e)); }

}  // namespace

void home_note(const char* text) {
  if (!g_note) return;
  Serial.printf("[home] note: %s\n", text);
  if (g_modal) {
    lv_obj_set_style_text_color(g_modal->sub, K_CORAL, 0);
    sheet_sub(g_modal, "%s", text);
  } else {
    lv_label_set_text(g_note, text);
    lv_obj_remove_flag(g_note, LV_OBJ_FLAG_HIDDEN);
  }
  if (g_note_timer) lv_timer_delete(g_note_timer);
  g_note_timer = lv_timer_create(note_done, 5000, nullptr);
  lv_timer_set_repeat_count(g_note_timer, 1);
}

void home_show(lv_obj_t* root, const hacore::Profile& profile, const HomeHooks& hooks) {
  g_root = root;
  g_profile = profile;
  g_hk = hooks;
  g_states.assign(g_profile.entities.size(), hacore::TileState{});
  for (hacore::TileState& s : g_states) s.text = "Waiting for data";
  g_card_of.assign(g_profile.entities.size(), -1);
  g_cards.clear();

  ui_label(root, g_profile.panel.name.c_str(), &tab5_inter_b_40, K_TEXT, 32, 18);
  g_dot = ui_box(root, 976, 36, 14, 14, K_CORAL, LV_RADIUS_CIRCLE);
  g_status = ui_label(root, "Connecting…", &tab5_inter_m_26, K_DIM, 1000, 28);
  lv_obj_set_width(g_status, 250);
  g_note = ui_label(root, "", &tab5_inter_m_26, K_CORAL, 360, 28);
  lv_obj_set_width(g_note, 590);
  lv_label_set_long_mode(g_note, LV_LABEL_LONG_DOT);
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
      if (g_profile.entities[i].room == g_profile.rooms[r].id) { g_card_of[i] = (int)g_cards.size(); c.count++; }
    if (!c.count) continue;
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
    lv_obj_add_flag(box, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_event_cb(box, card_cb, LV_EVENT_CLICKED, (void*)(intptr_t)idx);
    c.icon = ui_icon(box, room_icon(g_profile.rooms[r]), 40, K_TEXT, 20, 14);
    const std::string name = room_name(g_profile.rooms[r]);
    lv_obj_t* nm = ui_label(box, name.c_str(), &tab5_inter_b_32, K_TEXT, 20, 62);
    lv_obj_set_size(nm, kTileW - 80, 40);
    lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
    ui_icon(box, "chevron", 32, K_DIM, kTileW - 56, 14);
    c.summary = ui_label(box, "", &tab5_inter_m_26, K_DIM, 20, 104);
    lv_obj_set_width(c.summary, kTileW - 40);
    g_cards.push_back(c);
    update_card(idx);
  }
  Serial.printf("[home] %u rooms:", (unsigned)g_cards.size());
  for (const Card& c : g_cards) Serial.printf(" %d", c.count);
  Serial.println();

  // Shown while not online: dims the cards and says why a tap did nothing. (The room modal carries its own.)
  g_veil = make_veil(root, 0, kGridY, 1280, 720 - kGridY, K_BG);
}

void home_open_room(int card) {
  if (g_modal || card < 0 || card >= (int)g_cards.size()) return;
  const hacore::ProfileRoom& r = g_profile.rooms[g_cards[card].room];
  g_open_card = card;
  g_modal = sheet_new(g_root, room_icon(r), K_AMBER, room_name(r).c_str(), nullptr, 0, nullptr);
  sheet_tall(g_modal);
  g_modal->on_closed = modal_closed;
  sheet_sub(g_modal, "%d devices", g_cards[card].count);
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
  build_tiles(grid, card);
  g_room_veil = make_veil(pane, 0, 0, 1280, kPaneH, K_SHEET);
  if (g_online) lv_obj_add_flag(g_room_veil, LV_OBJ_FLAG_HIDDEN);
  lv_obj_update_layout(pane);
  if (!g_tiles.empty()) {
    lv_area_t a, g;
    lv_obj_get_coords(g_tiles[0].box, &a);
    lv_obj_get_coords(grid, &g);
    Serial.printf("[home] room %d: %u tiles; grid y %d..%d, first tile x %d y %d..%d\n", card, (unsigned)g_tiles.size(), (int)g.y1, (int)g.y2, (int)a.x1, (int)a.y1, (int)a.y2);
  }
  sheet_open(g_modal);
}

void home_close_room() { if (g_modal && !g_modal->closed) sheet_close(g_modal); }
bool home_room_open() { return g_modal != nullptr; }
int home_rooms() { return (int)g_cards.size(); }
int home_room_of(int entity) { return entity >= 0 && entity < (int)g_card_of.size() ? g_card_of[entity] : -1; }

void home_set_tile(int entity, const hacore::TileState& state) {
  if (entity < 0 || entity >= (int)g_states.size()) return;
  g_states[entity] = state;
  for (Tile& t : g_tiles) if (t.entity == entity) { style(t); break; }
  if (g_card_of[entity] >= 0) update_card(g_card_of[entity]);
}

void home_status(const char* text, bool online) {
  if (!g_status) return;
  g_online = online;
  g_status_text = text ? text : "Connected";
  lv_label_set_text(g_status, g_status_text.c_str());
  lv_obj_set_style_text_color(g_status, online ? K_DIM : K_CORAL, 0);
  lv_obj_set_style_bg_color(g_dot, online ? K_MINT : K_CORAL, 0);
  if (online) lv_obj_add_flag(g_veil, LV_OBJ_FLAG_HIDDEN); else lv_obj_remove_flag(g_veil, LV_OBJ_FLAG_HIDDEN);
  if (g_modal) {
    if (g_room_veil) { if (online) lv_obj_add_flag(g_room_veil, LV_OBJ_FLAG_HIDDEN); else lv_obj_remove_flag(g_room_veil, LV_OBJ_FLAG_HIDDEN); }
  }
}
