#pragma once
// The home screen: a top bar with the connection, a row of room chips, and a scrolling grid of tiles for the selected
// room. Tiles are built for one room at a time (a tile is about 7 objects; all 67 entities at once would take about
// 165 KB of internal heap). Everything here runs on the LVGL thread.
#include <lvgl.h>

#include "profile.h"
#include "tile_view.h"

struct HomeHooks {
  void (*tap)(int entity);    // the tile itself; `entity` indexes Profile::entities
  void (*more)(int entity);   // the "⋯" button, shown for kinds that have a sheet
};

void home_show(lv_obj_t* root, const hacore::Profile& profile, const HomeHooks& hooks);
// Update what an entity's tile shows. Safe for entities in rooms that are not on screen: it is kept for when they are.
void home_set_tile(int entity, const hacore::TileState& state);
// `text` nullptr means "Connected". While not online the grid is dimmed and a tap says it was not sent.
void home_status(const char* text, bool online);
// A line in coral in the top bar for a few seconds.
void home_note(const char* text);
// Show the chip's room, as a tap on the chip does. Returns the number of chips.
int home_select(int chip);
