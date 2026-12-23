#pragma once
// When a change of state is worth a banner (03-ux-spec.md, Alerts). Pure, tested on the host. Today: a door or window that was
// closed and is now open. A device coming back from "unavailable" never raises one (a Home Assistant restart would flag every open door).
#include <string>

#include "profile.h"
#include "tile_view.h"

namespace hacore {

enum class AlertTone { Coral, Amber };   // coral: something happened in the house; amber: something is wrong with the panel's link

struct Alert {
  std::string text;                 // words, never colour alone: "Front door opened"
  AlertTone tone = AlertTone::Coral;
  const char* icon = "door";        // an icon name the panel has at 40 px
};

// `before` is the tile state last seen for this entity, `after` the new one. True and `out` filled when a banner is due.
bool alert_for(Kind kind, const std::string& name, const TileState& before, const TileState& after, Alert& out);

}  // namespace hacore
