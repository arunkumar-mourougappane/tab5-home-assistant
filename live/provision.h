#pragma once
// First boot: build the dashboard profile from Home Assistant's registries and save it. Runs before LVGL starts, so the
// registries (about 150 KB at the peak) do not compete with the draw buffers; they are freed before this returns.
// Serial lines start with [live]; nothing secret or user-specific is printed.
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <esp_heap_caps.h>

#include <string>
#include <vector>

#include "capabilities.h"
#include "profile.h"
#include "registry.h"
#include "common.h"
#include "selection.h"
#include "url.h"
#include "ha_fetch.h"
#include "applog.h"

namespace live {

// Fetches the three registries and the states over one WebSocket and suggests a profile (every offered entity, none of
// the ones the rules would hide). False when Home Assistant cannot be reached or refuses the token; nothing is saved here.
inline bool provision(hacore::Profile& out) {
  using namespace hacore;
  HaUrl u;
  if (!parse_ha_url(creds().url, u) || u.tls) return false;
  Registry reg;
  std::vector<Capabilities> states;
  const uint32_t t0 = millis();
  if (hows::fetch_registries(u, creds().token, reg, &states).error != HaTestError::None) return false;
  const std::vector<Candidate> cands = suggest(reg, states);
  std::vector<std::string> chosen;
  for (const Candidate& c : cands) if (c.hide == Hide::None) chosen.push_back(c.id);
  out = build_profile(reg, cands, chosen, "");
  for (const Capabilities& c : states)   // the clock screen's weather: the first weather entity that is reporting
    if (c.entity_id.rfind("weather.", 0) == 0 && c.state != "unavailable") { out.panel.weather = c.entity_id; break; }
  LOGI("live", "provision: %u candidates, %u offered, %u rooms, %u ms", (unsigned)cands.size(), (unsigned)chosen.size(), (unsigned)out.rooms.size(), (unsigned)(millis() - t0));
  return true;
}

}  // namespace live
