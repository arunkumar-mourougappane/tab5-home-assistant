#pragma once
// "Manage devices" on the panel: hide a device from the home screen and show it again, without asking Home Assistant. A hidden device
// moves from Profile::entities to Profile::off with everything it needs to come back (room, kind, name, its place). Pure C++, host-tested.
#include <cstdint>
#include <string>
#include <vector>

#include "profile.h"
#include "slot_store.h"

namespace hacore {

struct DeviceRow {
  std::string id, name, room_id, room_name;
  Kind kind = Kind::None;
  bool shown = true;
};

// Every device, shown or hidden, grouped by room in the profile's room order (rooms with none are left out) and in their original order
// inside a room. The order does not change when a device is hidden or shown, so a list can keep its rows in place while it is edited.
std::vector<DeviceRow> device_rows(const Profile& p);

// Sets which devices are hidden to exactly `hidden_ids` (ids that are in neither list are ignored). False, and `p` untouched, when that would
// leave nothing shown: a panel with no device would rebuild its layout from Home Assistant at the next start.
bool apply_visibility(Profile& p, const std::vector<std::string>& hidden_ids);

enum class VisResult { Ok, NoProfile, TooNew, Stale, NothingShown, SaveFailed };

// Applies the change to `working` (the profile the panel is running, with its settings) and saves it, refusing (Stale) when the copy on flash is no
// longer the one the list was made from (`base_generation`), e.g. it was edited from a computer meanwhile. `working` and the flash are untouched on any
// refusal; nothing is written when the change leaves the same devices hidden. `generation` (optional) receives the saved copy's generation.
VisResult save_visibility(Storage& st, Profile& working, uint32_t base_generation, const std::vector<std::string>& hidden_ids, uint32_t* generation = nullptr);

}  // namespace hacore
