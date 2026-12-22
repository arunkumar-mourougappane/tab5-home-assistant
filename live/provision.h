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
#include "secrets.h"
#include "selection.h"
#include "url.h"
#include "ws_client.h"

namespace live {

// Fetches the three registries and the states over one WebSocket and suggests a profile (every offered entity, none of
// the ones the rules would hide). False when Home Assistant cannot be reached or refuses the token; nothing is saved here.
inline bool provision(hacore::Profile& out) {
  using namespace hacore;
  HaUrl u;
  if (!parse_ha_url(HA_URL, u) || u.tls) return false;
  WiFiClient tcp;
  hows::WsClient ws;
  Registry reg;
  std::vector<Capabilities> states;
  enum { AUTH, AREAS, DEVICES, ENTITIES, STATES, DONE } step = AUTH;
  bool ok = false;
  auto request = [&](int id, const char* type) { ws.send_text(String("{\"id\":") + id + ",\"type\":\"" + type + "\"}"); };
  ws.on_message([&](const char* m, size_t) {
    switch (step) {
      case AUTH:
        if (strstr(m, "auth_required")) ws.send_text(String("{\"type\":\"auth\",\"access_token\":\"") + HA_TOKEN + "\"}");
        else if (strstr(m, "\"auth_ok\"")) { step = AREAS; request(1, "config/area_registry/list"); }
        else if (strstr(m, "auth_invalid")) step = DONE;
        break;
      case AREAS: if (!parse_areas_message(m, reg)) step = DONE; else { step = DEVICES; request(2, "config/device_registry/list"); } break;
      case DEVICES: if (!parse_devices_message(m, reg)) step = DONE; else { step = ENTITIES; request(3, "config/entity_registry/list_for_display"); } break;
      case ENTITIES: if (!parse_entities_message(m, reg)) step = DONE; else { step = STATES; request(4, "get_states"); } break;
      case STATES: ok = parse_states_message(m, states); step = DONE; break;
      default: break;
    }
  });
  if (!ws.connect(tcp, u.host.c_str(), u.port, "/api/websocket")) { Serial.printf("[live] provision: connect failed: %s\n", ws.last_error()); return false; }
  const uint32_t t0 = millis();
  while (step != DONE && ws.connected() && millis() - t0 < 20000) { ws.poll(); delay(2); }
  ws.close();
  tcp.stop();
  if (!ok) { Serial.printf("[live] provision: failed at step %d after %u ms\n", (int)step, (unsigned)(millis() - t0)); return false; }
  const std::vector<Candidate> cands = suggest(reg, states);
  std::vector<std::string> chosen;
  for (const Candidate& c : cands) if (c.hide == Hide::None) chosen.push_back(c.id);
  out = build_profile(reg, cands, chosen, "");
  for (const Capabilities& c : states)   // the clock screen's weather: the first weather entity that is reporting
    if (c.entity_id.rfind("weather.", 0) == 0 && c.state != "unavailable") { out.panel.weather = c.entity_id; break; }
  Serial.printf("[live] provision: %u candidates, %u offered, %u rooms, %u ms\n", (unsigned)cands.size(), (unsigned)chosen.size(), (unsigned)out.rooms.size(), (unsigned)(millis() - t0));
  return true;
}

}  // namespace live
