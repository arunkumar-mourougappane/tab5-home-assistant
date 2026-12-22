#include "ha_fetch.h"

#include <WiFi.h>
#include <WiFiClient.h>

#include "ws_client.h"

namespace hows {

using namespace hacore;

FetchResult fetch_registries(const HaUrl& u, const std::string& token, Registry& reg, std::vector<Capabilities>* states, bool want_registries,
                             const std::function<void()>& idle) {
  FetchResult r;
  WiFiClient tcp;
  WsClient ws;
  enum { FIRST, AUTH, AREAS, DEVICES, ENTITIES, STATES, DONE } step = FIRST;
  bool ok = false;
  auto request = [&](int id, const char* type) { ws.send_text(String("{\"id\":") + id + ",\"type\":\"" + type + "\"}"); };
  ws.on_message([&](const char* m, size_t) {
    switch (step) {
      case FIRST:   // the server speaks first: anything but auth_required is not Home Assistant
        if (is_auth_required(m)) { ws.send_text(String("{\"type\":\"auth\",\"access_token\":\"") + token.c_str() + "\"}"); step = AUTH; r.failed_step = 1; }
        else { r.error = HaTestError::NotHa; step = DONE; }
        break;
      case AUTH:
        if (parse_auth_ok(m, r.version)) {
          if (!want_registries) { ok = true; step = DONE; }
          else { step = AREAS; r.failed_step = 2; request(1, "config/area_registry/list"); }
        } else {
          r.error = HaTestError::BadToken;   // auth_invalid
          step = DONE;
        }
        break;
      case AREAS: if (!parse_areas_message(m, reg)) step = DONE; else { step = DEVICES; r.failed_step = 3; request(2, "config/device_registry/list"); } break;
      case DEVICES: if (!parse_devices_message(m, reg)) step = DONE; else { step = ENTITIES; r.failed_step = 4; request(3, "config/entity_registry/list_for_display"); } break;
      case ENTITIES: if (!parse_entities_message(m, reg)) step = DONE; else { step = STATES; r.failed_step = 5; request(4, "get_states"); } break;
      case STATES: {
        std::vector<Capabilities> tmp;
        ok = parse_states_message(m, states ? *states : tmp);
        step = DONE;
        break;
      }
      default: break;
    }
  });
  const uint32_t t0 = millis();
  if (!ws.connect(tcp, u.host.c_str(), u.port, "/api/websocket")) {
    // Something answered but would not speak WebSocket: a web server that is not Home Assistant. No answer at all is unreachable.
    const char* why = ws.last_error();
    r.error = (!strcmp(why, "server did not upgrade") || !strcmp(why, "bad accept key") || !strcmp(why, "closed during handshake")) ? HaTestError::NotHa
                                                                                                                                     : HaTestError::Unreachable;
    r.ms = millis() - t0;
    Serial.printf("[fetch] connect failed: %s (%u ms)\n", ws.last_error(), (unsigned)r.ms);
    return r;
  }
  while (step != DONE && ws.connected() && millis() - t0 < 20000) {
    ws.poll();
    if (idle) idle();
    delay(2);
  }
  ws.close();
  tcp.stop();
  r.ms = millis() - t0;
  if (!ok && r.error == HaTestError::None) r.error = HaTestError::Unreachable;   // dropped or too slow before the end
  Serial.printf("[fetch] %s after %u ms (step %d, %u areas, %u devices, %u entities)\n", ok ? "done" : "failed", (unsigned)r.ms, r.failed_step,
                (unsigned)reg.areas.size(), (unsigned)reg.devices.size(), (unsigned)reg.entities.size());
  return r;
}

}  // namespace hows
