#include "alert.h"

#include <string>

namespace hacore {

std::string door_text(const std::string& name) {
  constexpr size_t kMaxChars = 24, kKeep = kMaxChars - 3;
  if (name.empty()) return "Door opened";
  size_t chars = 0, cut = std::string::npos;   // characters, not bytes: a byte that continues a UTF-8 character does not count
  for (size_t i = 0; i < name.size(); i++) {
    if ((static_cast<unsigned char>(name[i]) & 0xC0) == 0x80) continue;
    if (chars == kKeep) cut = i;
    chars++;
  }
  if (chars <= kMaxChars) return name + " opened";
  return name.substr(0, cut) + "... opened";
}

bool alert_for(Kind kind, const std::string& name, const TileState& before, const TileState& after, Alert& out) {
  if (kind != Kind::Door) return false;
  if (!before.available || !after.available) return false;   // first snapshot, a restart, a sensor that dropped out
  if (before.on || !after.on) return false;                  // only closed -> open
  out.text = door_text(name);
  out.tone = AlertTone::Coral;
  out.icon = "door";
  return true;
}

bool LinkWatch::update(uint32_t now_ms, bool wifi_up, bool ha_ok, bool ha_rejected, Alert& out) {
  if (ha_ok && wifi_up) {
    const bool notice = alerted_ || rejected_alerted_;   // only after an alert: a blip that raised none has nothing to take back
    was_up_ = true;
    down_ = alerted_ = rejected_alerted_ = false;
    if (!notice) return false;
    out = Alert{"Back online", AlertTone::Mint, "check"};
    return true;
  }
  if (!was_up_) return false;
  if (ha_rejected) {
    if (rejected_alerted_) return false;
    rejected_alerted_ = true;
    // It needs the owner, so it stays 60 s (not for ever: a banner holds the dimmer off) and a tap goes to where the fix is.
    out = Alert{"Home Assistant refused the sign-in", AlertTone::Amber, "alert", kAlertHoldMs, AlertAction::Setup};
    return true;
  }
  if (!down_) {
    down_ = true;
    down_since_ = now_ms;
  }
  if (alerted_ || (uint32_t)(now_ms - down_since_) < kLinkGraceMs) return false;
  alerted_ = true;
  out = wifi_up ? Alert{"Home Assistant connection lost", AlertTone::Amber, "alert"} : Alert{"Wi-Fi connection lost", AlertTone::Amber, "wifi"};
  return true;
}

}  // namespace hacore
