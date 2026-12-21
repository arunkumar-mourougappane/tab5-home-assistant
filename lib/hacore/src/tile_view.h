#pragma once
// What a home-screen tile shows for an entity, and what tapping it does. Pure functions over the stored state, tested on
// the host. The text is always words ("On · 64%"), never colour alone.
#include <string>

#include "capabilities.h"
#include "profile.h"

namespace hacore {

struct TileState {
  bool available = false;   // false for "unavailable" and "unknown": the tile dims and says so
  bool on = false;          // lit: a light that is on, media playing, a door open, a thermostat that is not off
  std::string text;         // second line of the tile
  int level = -1;           // 0 to 100 brightness for the tile's bar, -1 for none
};

TileState tile_state(Kind kind, const std::string& state, JsonObjectConst attrs);

// What tapping the tile itself does. An empty service means the tile does nothing on a tap (it opens its sheet instead,
// or has none yet).
struct TileTap {
  std::string domain, service;
};
// `on` is the tile's current state: a tap on a lit light turns it off.
TileTap tile_tap(Kind kind, const std::string& entity_id, bool on);

// True for kinds that have a control sheet in the firmware.
bool kind_has_sheet(Kind kind);

}  // namespace hacore
