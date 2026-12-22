#pragma once
// Shared by the live apps (main.cpp thermostat, lamp_main.cpp lamp): finding an entity at boot and the header status text.
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <esp_heap_caps.h>

#include <string>
#include <vector>

#include "capabilities.h"
#include "ha_client.h"
#ifdef DEV_SECRETS
#include "secrets.h"
#endif
#include "url.h"
#include "ws_client.h"

namespace live {

// The Wi-Fi and Home Assistant details this run uses. A panel build (no DEV_SECRETS) fills it from the saved device configuration at
// start-up (home_main.cpp); the development builds start with the ones in .env, through include/secrets.h, and have no use for the saved ones.
struct Creds {
  std::string ssid, pass, url, token;
};
inline Creds& creds() {
  static Creds c = [] {
    Creds d;
#ifdef DEV_SECRETS
    d = {WIFI_SSID_VALUE, WIFI_PASS_VALUE, HA_URL, HA_TOKEN};
#endif
    return d;
  }();
  return c;
}

// One get_states over a bare WsClient; `pick` chooses among the parsed entities. (Provisioning will store the id instead.)
// The id is not logged.
inline bool find_entity(std::string& id, bool (*pick)(const hacore::Capabilities&), hacore::Capabilities* caps = nullptr) {
  using namespace hacore;
  HaUrl u;
  if (!parse_ha_url(creds().url, u) || u.tls) return false;
  WiFiClient tcp;
  hows::WsClient ws;
  enum { AUTH, STATES, DONE } step = AUTH;
  bool found = false;
  ws.on_message([&](const char* m, size_t) {
    if (step == AUTH) {
      if (strstr(m, "auth_required")) ws.send_text(String("{\"type\":\"auth\",\"access_token\":\"") + creds().token.c_str() + "\"}");
      else if (strstr(m, "\"auth_ok\"")) { ws.send_text("{\"id\":1,\"type\":\"get_states\"}"); step = STATES; }
      else if (strstr(m, "auth_invalid")) step = DONE;
    } else if (step == STATES) {
      std::vector<Capabilities> all;
      if (parse_states_message(m, all))
        for (const Capabilities& c : all)
          if (pick(c)) { id = c.entity_id; if (caps) *caps = c; found = true; break; }
      step = DONE;
    }
  });
  Serial.printf("[live] connecting: wifi %d heap internal %u KB largest %u KB\n", (int)WiFi.status(), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
  if (!ws.connect(tcp, u.host.c_str(), u.port, "/api/websocket")) { Serial.printf("[live] connect failed: %s\n", ws.last_error()); return false; }
  const uint32_t t0 = millis();
  while (step != DONE && ws.connected() && millis() - t0 < 15000) { ws.poll(); delay(2); }
  Serial.printf("[live] get_states step %d after %u ms, connected %d, err '%s', found %d\n", (int)step, (unsigned)(millis() - t0), ws.connected(), ws.last_error(), found);
  ws.close();
  tcp.stop();
  return found;
}

inline bool wifi_up(uint32_t timeout_ms = 30000) {
  const uint32_t t0 = millis();
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(creds().ssid.c_str(), creds().pass.empty() ? nullptr : creds().pass.c_str());
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < timeout_ms) delay(100);
  if (WiFi.status() != WL_CONNECTED) { Serial.println("[live] wifi did not connect in 30 s; the client will keep trying"); return false; }
  Serial.printf("[live] wifi up in %u ms\n", (unsigned)(millis() - t0));
  return true;
}

// Header status. "Sign-in rejected" stands for a token Home Assistant refused: there is nothing to retry, someone has to
// enter a new one. nullptr means connected.
inline const char* status_text(const hows::HaClient::Status& st) {
  using namespace hacore;
  if (st.live) return nullptr;
  switch (st.error) {
    case SessionError::AuthInvalid: return "Sign-in rejected";
    case SessionError::WifiDown: return "No Wi-Fi";
    default: return st.stale ? "Reconnecting…" : "Connecting…";
  }
}

}  // namespace live
