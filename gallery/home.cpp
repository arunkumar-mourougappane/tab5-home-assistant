#include "home.h"

#include <Arduino.h>

#include <algorithm>
#include <string>
#include <vector>

#include "ui.h"

namespace {

constexpr int kMaxTiles = 24;   // per room: a tile is about 7 objects and 2.5 KB of internal heap
constexpr int kTileW = 396, kTileH = 148, kGap = 14, kBarH = 88, kChipsY = 88, kChipsH = 72, kGridY = 172;

struct Tile {
  lv_obj_t *box, *icon, *name, *state, *bar, *more;
  int entity;
};

hacore::Profile g_profile;
HomeHooks g_hk;
std::vector<hacore::TileState> g_states;   // one per entity, kept while its tile is not on screen
std::vector<Tile> g_tiles;
std::vector<int> g_chip_room;              // chip index -> index into g_profile.rooms
std::vector<std::string> g_chip_names;
lv_obj_t *g_chips, *g_grid, *g_dot, *g_status, *g_note, *g_veil;
lv_timer_t* g_note_timer;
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

void style(Tile& t) {
  const hacore::ProfileEntity& e = g_profile.entities[t.entity];
  const hacore::TileState& s = g_states[t.entity];
  const lv_color_t a = accent(e.kind);
  const bool lit = s.available && s.on;
  lv_obj_set_style_bg_color(t.box, lit ? lv_color_mix(a, K_SURF, 64) : K_SURF, 0);
  lv_obj_set_style_bg_color(t.box, lv_color_lighten(lit ? lv_color_mix(a, K_SURF, 64) : K_SURF, 30), LV_STATE_PRESSED);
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

void tile_cb(lv_event_t* e) {
  if (g_hk.tap) g_hk.tap((int)(intptr_t)lv_event_get_user_data(e));
}
void more_cb(lv_event_t* e) {
  if (g_hk.more) g_hk.more((int)(intptr_t)lv_event_get_user_data(e));
}

void build_tiles(int room_index) {
  lv_obj_clean(g_grid);
  g_tiles.clear();
  const std::string& rid = g_profile.rooms[room_index].id;
  for (int i = 0; i < (int)g_profile.entities.size(); i++) {
    const hacore::ProfileEntity& e = g_profile.entities[i];
    if (e.room != rid) continue;
    if ((int)g_tiles.size() >= kMaxTiles) { Serial.printf("[home] room has more than %d tiles; the rest are not shown\n", kMaxTiles); break; }
    Tile t{};
    t.entity = i;
    t.box = lv_obj_create(g_grid);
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
    lv_obj_set_width(t.name, kTileW - 40);
    lv_label_set_long_mode(t.name, LV_LABEL_LONG_DOT);
    t.state = ui_label(t.box, "", &tab5_inter_m_26, K_DIM, 20, 100);
    lv_obj_set_width(t.state, kTileW - 40);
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
  lv_obj_scroll_to_y(g_grid, 0, LV_ANIM_OFF);
}

void chip_cb(int idx, bool, void*) { build_tiles(g_chip_room[idx]); }

void note_done(lv_timer_t*) { g_note_timer = nullptr; lv_obj_add_flag(g_note, LV_OBJ_FLAG_HIDDEN); }

}  // namespace

void home_note(const char* text) {
  if (!g_note) return;
  lv_label_set_text(g_note, text);
  lv_obj_remove_flag(g_note, LV_OBJ_FLAG_HIDDEN);
  Serial.printf("[home] note: %s\n", text);
  if (g_note_timer) lv_timer_delete(g_note_timer);
  g_note_timer = lv_timer_create(note_done, 5000, nullptr);
  lv_timer_set_repeat_count(g_note_timer, 1);
}

void home_show(lv_obj_t* root, const hacore::Profile& profile, const HomeHooks& hooks) {
  g_profile = profile;
  g_hk = hooks;
  g_states.assign(g_profile.entities.size(), hacore::TileState{});
  for (hacore::TileState& s : g_states) s.text = "Waiting for data";

  ui_label(root, g_profile.panel.name.c_str(), &tab5_inter_b_40, K_TEXT, 32, 18);
  g_dot = ui_box(root, 976, 36, 14, 14, K_CORAL, LV_RADIUS_CIRCLE);
  g_status = ui_label(root, "Connecting…", &tab5_inter_m_26, K_DIM, 1000, 28);
  lv_obj_set_width(g_status, 250);
  g_note = ui_label(root, "", &tab5_inter_m_26, K_CORAL, 360, 28);
  lv_obj_set_width(g_note, 590);
  lv_label_set_long_mode(g_note, LV_LABEL_LONG_DOT);
  lv_obj_add_flag(g_note, LV_OBJ_FLAG_HIDDEN);

  // Chips: the rooms that have something in them.
  static Item items[16];
  g_chip_room.clear();
  g_chip_names.clear();
  for (int r = 0; r < (int)g_profile.rooms.size() && g_chip_room.size() < 16; r++) {
    const bool used = std::any_of(g_profile.entities.begin(), g_profile.entities.end(), [&](const hacore::ProfileEntity& e) { return e.room == g_profile.rooms[r].id; });
    if (!used) continue;
    g_chip_room.push_back(r);
    g_chip_names.push_back(g_profile.rooms[r].id == hacore::kNoRoom ? "Whole home" : g_profile.rooms[r].name);
  }
  g_tiles.clear();
  g_grid = lv_obj_create(root);
  lv_obj_remove_style_all(g_grid);
  lv_obj_set_pos(g_grid, 32, kGridY);
  lv_obj_set_size(g_grid, 1216, 720 - kGridY);
  lv_obj_set_flex_flow(g_grid, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_style_pad_row(g_grid, kGap, 0);
  lv_obj_set_style_pad_column(g_grid, kGap, 0);
  lv_obj_set_scroll_dir(g_grid, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(g_grid, LV_SCROLLBAR_MODE_OFF);
  if (!g_chip_room.empty()) {
    for (size_t i = 0; i < g_chip_room.size(); i++) items[i] = Item{g_chip_names[i].c_str(), nullptr, nullptr};
    GroupSpec s;
    s.x = 32; s.y = kChipsY; s.w = 1216; s.h = kChipsH; s.scroll = true; s.bh = kChipsH - 8; s.bw = 200; s.gx = 10; s.radius = 20; s.accent = K_TEXT; s.on_fg = K_DARK; s.font = &tab5_inter_b_26;
    g_chips = ui_group(root, items, (int)g_chip_room.size(), 0, s, chip_cb, nullptr);
    build_tiles(g_chip_room[0]);
  }

  // Shown while not online: dims the grid and says why a tap did nothing.
  g_veil = ui_box(root, 0, kChipsY, 1280, 720 - kChipsY, K_BG, 0);
  lv_obj_set_style_bg_opa(g_veil, 140, 0);
  lv_obj_add_flag(g_veil, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(g_veil, [](lv_event_t*) { home_note("Not sent: no connection"); }, LV_EVENT_CLICKED, nullptr);
}

void home_set_tile(int entity, const hacore::TileState& state) {
  if (entity < 0 || entity >= (int)g_states.size()) return;
  g_states[entity] = state;
  for (Tile& t : g_tiles) if (t.entity == entity) { style(t); return; }
}

void home_status(const char* text, bool online) {
  if (!g_status) return;
  g_online = online;
  lv_label_set_text(g_status, text ? text : "Connected");
  lv_obj_set_style_text_color(g_status, online ? K_DIM : K_CORAL, 0);
  lv_obj_set_style_bg_color(g_dot, online ? K_MINT : K_CORAL, 0);
  if (online) lv_obj_add_flag(g_veil, LV_OBJ_FLAG_HIDDEN); else lv_obj_remove_flag(g_veil, LV_OBJ_FLAG_HIDDEN);
}

int home_select(int chip) {
  if (g_chips && chip >= 0 && chip < (int)g_chip_room.size()) ui_group_click(g_chips, chip);
  return (int)g_chip_room.size();
}
