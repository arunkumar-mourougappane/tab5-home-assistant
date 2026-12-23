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

bool LinkWatch::update(uint32_t now_ms, bool wifi_up, bool ha_ok, bool ha_rejected, Alert& out) {
  if (ha_ok && wifi_up) {
    was_up_ = true;
    down_ = alerted_ = rejected_alerted_ = false;
    return false;
  }
  if (!was_up_) return false;
  if (ha_rejected) {
    if (rejected_alerted_) return false;
    rejected_alerted_ = true;
    out = Alert{"Home Assistant refused the sign-in", AlertTone::Amber, "alert"};
    return true;
  }
  if (!down_) {
    down_ = true;
    down_since_ = now_ms;
  }
  if (alerted_ || (uint32_t)(now_ms - down_since_) < kLinkGraceMs) return false;
  alerted_ = true;
  out = wifi_up ? Alert{"Lost connection to Home Assistant", AlertTone::Amber, "alert"} : Alert{"Wi-Fi connection lost", AlertTone::Amber, "wifi"};
  return true;
}

}  // namespace hacore
