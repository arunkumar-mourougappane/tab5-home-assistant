#include "alert.h"

namespace hacore {

bool alert_for(Kind kind, const std::string& name, const TileState& before, const TileState& after, Alert& out) {
  if (kind != Kind::Door) return false;
  if (!before.available || !after.available) return false;   // first snapshot, a restart, a sensor that dropped out
  if (before.on || !after.on) return false;                  // only closed -> open
  out.text = (name.empty() ? std::string("Door") : name) + " opened";
  out.tone = AlertTone::Coral;
  out.icon = "door";
  return true;
}

}  // namespace hacore
