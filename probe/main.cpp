// M1 spike. Not shipping code: it answers "does this work on the Tab5, and what does it cost" and prints numbers.
// Serial lines start with [probe]. Nothing secret is printed (no host, token or entity names).
//
// Phase 1 fetches the registries and states once over a bare WsClient and builds the profile, as provisioning will.
// Phase 2 hands the chosen entities to hacore::HaSession, which owns the connection from then on. After it is live the
// probe injects faults, so reconnect is exercised for real:
//   t+15 s  closes the TCP socket under the session (what an HA restart or a dropped link looks like)
//   t+45 s  turns Wi-Fi off for 8 s, then back on
// and reports how long each took to be live again.
#include <Arduino.h>
#include <M5Unified.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <esp_heap_caps.h>

#include <memory>
#include <string>
#include <vector>

#include "ha_link.h"
#include "ha_session.h"
#include "secrets.h"
#include "selection.h"
#include "state_store.h"
#include "ws_client.h"

using namespace hacore;

namespace {

WiFiClient g_tcp;
hows::WsClient ws;
String g_host;
uint16_t g_port = 8123;

enum Step { WAIT_AUTH, AREAS, DEVICES, ENTITIES, STATES, STREAM, DONE } g_step = WAIT_AUTH;
uint32_t g_t0, g_t_step;
Registry g_reg;
std::vector<Capabilities> g_states;
std::vector<Candidate> g_cands;
std::vector<std::string> g_chosen;

StateStore g_store;
std::unique_ptr<hows::HaWsLink> g_link;
std::unique_ptr<HaSession> g_session;
uint32_t g_changes = 0;

const char* state_name(SessionState s) {
  switch (s) {
    case SessionState::Idle: return "idle";
    case SessionState::WaitWifi: return "wait-wifi";
    case SessionState::Backoff: return "backoff";
    case SessionState::Auth: return "auth";
    case SessionState::Subscribing: return "subscribing";
    case SessionState::Live: return "live";
    case SessionState::AuthFailed: return "auth-failed";
  }
  return "?";
}

const char* error_name(SessionError e) {
  switch (e) {
    case SessionError::None: return "none";
    case SessionError::WifiDown: return "wifi-down";
    case SessionError::ConnectFailed: return "connect-failed";
    case SessionError::AuthTimeout: return "auth-timeout";
    case SessionError::AuthInvalid: return "auth-invalid";
    case SessionError::SubscribeFailed: return "subscribe-failed";
    case SessionError::SubscribeTimeout: return "subscribe-timeout";
    case SessionError::ConnectionLost: return "connection-lost";
    case SessionError::PongTimeout: return "pong-timeout";
  }
  return "?";
}

void heap(const char* tag) {
  Serial.printf("[probe] heap %-18s internal %6u free (min %6u)  psram %8u free\n", tag, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

void next(Step s, const char* what) {
  const uint32_t now = millis();
  Serial.printf("[probe] %-10s done in %5u ms (total %5u ms)\n", what, (unsigned)(now - g_t_step), (unsigned)(now - g_t0));
  g_t_step = now;
  g_step = s;
}

void request(int id, const char* type) { ws.send_text(String("{\"id\":") + id + ",\"type\":\"" + type + "\"}"); }

void start_session() {
  g_link.reset(new hows::HaWsLink(ws, g_tcp, g_host.c_str(), g_port));
  g_session.reset(new HaSession(*g_link, g_store));
  g_session->on_changed([](const std::vector<std::string>& ids) { g_changes += ids.size(); });
  g_session->on_state([](SessionState s) {
    Serial.printf("[probe] session -> %-11s (error: %s, attempts %u, store %u, internal %u free, psram %u free)\n", state_name(s), error_name(g_session->error()),
                  (unsigned)g_session->attempts(), (unsigned)g_store.size(), (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
  });
  g_session->begin(HA_TOKEN, g_chosen);
}

void on_message(const char* msg, size_t len) {
  if (g_step == STREAM) {
    if (g_session) g_session->on_message(msg, len);
    return;
  }
  switch (g_step) {
    case WAIT_AUTH:
      if (strstr(msg, "auth_required")) {
        ws.send_text(String("{\"type\":\"auth\",\"access_token\":\"") + HA_TOKEN + "\"}");
      } else if (strstr(msg, "\"auth_ok\"")) {
        next(AREAS, "auth");
        request(1, "config/area_registry/list");
      } else if (strstr(msg, "auth_invalid")) {
        Serial.println("[probe] FAIL auth_invalid");
        g_step = DONE;
      }
      break;
    case AREAS: {
      const bool ok = parse_areas_message(msg, g_reg);
      Serial.printf("[probe] areas: %u bytes, parse %s, %u areas\n", (unsigned)len, ok ? "ok" : "FAIL", (unsigned)g_reg.areas.size());
      next(DEVICES, "areas");
      request(2, "config/device_registry/list");
      break;
    }
    case DEVICES: {
      const bool ok = parse_devices_message(msg, g_reg);
      Serial.printf("[probe] devices: %u bytes, parse %s, %u devices\n", (unsigned)len, ok ? "ok" : "FAIL", (unsigned)g_reg.devices.size());
      next(ENTITIES, "devices");
      request(3, "config/entity_registry/list_for_display");
      break;
    }
    case ENTITIES: {
      const bool ok = parse_entities_message(msg, g_reg);
      Serial.printf("[probe] entities: %u bytes, parse %s, %u entities\n", (unsigned)len, ok ? "ok" : "FAIL", (unsigned)g_reg.entities.size());
      next(STATES, "entities");
      request(4, "get_states");
      break;
    }
    case STATES: {
      const bool ok = parse_states_message(msg, g_states);
      Serial.printf("[probe] states: %u bytes, parse %s, %u states\n", (unsigned)len, ok ? "ok" : "FAIL", (unsigned)g_states.size());
      next(STREAM, "states");
      g_cands = suggest(g_reg, g_states);
      for (const Candidate& c : g_cands) if (c.hide == Hide::None) g_chosen.push_back(c.id);
      Profile p = build_profile(g_reg, g_cands, g_chosen, "");
      Serial.printf("[probe] suggest: %u candidates, %u offered, profile %u bytes, %u rooms\n", (unsigned)g_cands.size(), (unsigned)g_chosen.size(),
                    (unsigned)profile_serialize(p).size(), (unsigned)p.rooms.size());
      g_reg = Registry{};   // provisioning is over: free the registries
      g_states.clear();
      g_states.shrink_to_fit();
      heap("registries freed");
      ws.close();
      g_tcp.stop();
      start_session();
      break;
    }
    default: break;
  }
}

}  // namespace

void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  Serial.begin(115200);
  delay(1500);
  Serial.println("[probe] start");
  heap("boot");
  g_t0 = millis();
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID_VALUE, WIFI_PASS_VALUE);
  while (WiFi.status() != WL_CONNECTED && millis() - g_t0 < 30000) delay(100);
  if (WiFi.status() != WL_CONNECTED) { Serial.println("[probe] FAIL wifi did not connect in 30 s"); g_step = DONE; return; }
  Serial.printf("[probe] wifi up in %u ms, rssi %d dBm\n", (unsigned)(millis() - g_t0), WiFi.RSSI());

  // HA_URL is "http://host:port/"; split it without printing it.
  String url = HA_URL;
  url.replace("http://", "");
  url.replace("/", "");
  const int colon = url.indexOf(':');
  g_host = colon < 0 ? url : url.substring(0, colon);
  g_port = colon < 0 ? 8123 : url.substring(colon + 1).toInt();
  g_t0 = g_t_step = millis();
  ws.on_message([](const char* m, size_t n) { on_message(m, n); });
  if (!ws.connect(g_tcp, g_host.c_str(), g_port, "/api/websocket")) {
    Serial.printf("[probe] FAIL ws connect: %s\n", ws.last_error());
    g_step = DONE;
    return;
  }
  g_t_step = millis();
}

void loop() {
  static uint32_t live_at = 0, fault1_at = 0, fault2_at = 0, wifi_back_at = 0, last_report = 0, down_at = 0;
  static int stage = 0;   // 0 waiting for first live, 1 waiting to cut the socket, 2 recovering, 3 waiting to cut Wi-Fi, 4 Wi-Fi off, 5 recovering, 6 done
  ws.poll();
  if (g_step != STREAM || !g_session) return;
  g_session->tick();

  const uint32_t now = millis();
  const bool live = g_session->live();
  if (stage == 0 && live) { live_at = now; fault1_at = now + 15000; stage = 1; Serial.println("[probe] live; will cut the socket in 15 s"); heap("live"); }
  if (stage == 1 && now >= fault1_at) {
    Serial.println("[probe] FAULT 1: closing the TCP socket under the session");
    g_tcp.stop();
    down_at = now;
    stage = 2;
  }
  if (stage == 2 && live && now - down_at > 200) {
    Serial.printf("[probe] RECOVERED from socket loss in %u ms, store %u\n", (unsigned)(now - down_at), (unsigned)g_store.size());
    fault2_at = now + 20000;
    stage = 3;
  }
  if (stage == 3 && now >= fault2_at) {
    Serial.println("[probe] FAULT 2: Wi-Fi off for 8 s");
    WiFi.disconnect(false);
    down_at = now;
    wifi_back_at = now + 8000;
    stage = 4;
  }
  if (stage == 4 && now >= wifi_back_at) {
    Serial.println("[probe] Wi-Fi back on");
    WiFi.begin(WIFI_SSID_VALUE, WIFI_PASS_VALUE);
    stage = 5;
  }
  if (stage == 5 && live && now - down_at > 8200) {
    Serial.printf("[probe] RECOVERED from Wi-Fi loss in %u ms (stale shown while down: store %u), changes applied %u\n", (unsigned)(now - down_at), (unsigned)g_store.size(), (unsigned)g_changes);
    heap("recovered");
    Serial.println("[probe] done");
    stage = 6;
  }
  if (now - last_report >= 10000) {
    last_report = now;
    Serial.printf("[probe] t+%us state %s store %u stale %d attempts %u\n", (unsigned)((now - g_t0) / 1000), state_name(g_session->state()), (unsigned)g_store.size(), g_session->stale(),
                  (unsigned)g_session->attempts());
  }
}
