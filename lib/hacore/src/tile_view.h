#pragma once
// What a home-screen tile shows for an entity, and what tapping it does. Pure functions over the stored state, tested on
// the host. The text is always words ("On · 64%"), never colour alone.
#include <string>

#include "capabilities.h"
#include "profile.h"

namespace hacore {

// What moves on a tile while its device is active (03-ux-spec.md section 5). The panel draws it; "reduced motion" draws a still version.
enum class TileMotion {
  None,
  Equaliser,   // media playing: three bars
  Spin,        // fan on: the icon turns, one turn per `period_ms`
  Ring,        // vacuum cleaning: a ring grows from the icon, one pulse per `period_ms`
};
constexpr int kSpinFastMs = 700, kSpinSlowMs = 2600, kSpinUnknownMs = 1800, kRingMs = 1600;

struct TileState {
  bool available = false;   // false for "unavailable" and "unknown": the tile dims and says so
  bool on = false;          // lit: a light that is on, media playing, a door open, a thermostat that is not off
  std::string text;         // second line of the tile
  int level = -1;           // 0 to 100 brightness for the tile's bar, -1 for none
  TileMotion motion = TileMotion::None;
  int period_ms = 0;        // for Spin and Ring
  int glow = -1;            // 0xRRGGBB of a lit light's own colour; -1 for a white or uncoloured light, or any other kind
};

// The colour worth showing for a light's rgb_color: it must be clearly coloured (saturation of at least 30%); a white or warm-white light keeps the default amber.
int glow_colour(int r, int g, int b);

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

// The quick switch on a room card (the left side of it): it moves the lamps and plugs of the room, and nothing else. A device that is offline
// is left alone. Like the lamp-and-plug button in Google Home: if any of them is on, it turns them all off, else it turns them all on.
bool power_kind(Kind kind);   // Light and Plug
enum class RoomPower { None, TurnOn, TurnOff };   // None: no lamp or plug in the room is reachable
// The room's members as (kind, state); other kinds are skipped.
RoomPower room_power(const Kind* kinds, const TileState* states, size_t n);
// Does the room have anything for the switch to move at all (reachable or not)? A card with none has no switch.
bool room_has_power(const Kind* kinds, size_t n);

}  // namespace hacore
