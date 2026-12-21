// M1 spike. Not shipping code: it answers "does this work on the Tab5, and what does it cost" and prints numbers.
// Serial lines start with [probe]. Nothing secret is printed (no host, token or entity names).
//
// Phase 1 fetches the registries and states once over a bare WsClient and builds the profile, as provisioning will.
// Phase 2 hands the chosen entities to hows::HaClient, the core-0 task that owns the connection from then on, and this
// loop (core 1, standing in for the UI) reads from it as the UI will, as fast as it can for the whole run, recording the
// longest a read waited. Faults are injected while it runs:
//   t+15 s  a service call on an entity that does not exist (checks the result path; it changes nothing)
//   t+30 s  reconnect(): the session restarts at once
//   t+60 s  Wi-Fi off for 8 s, then back on
// and it reports how long each took to be live again.
#include <Arduino.h>
#include <M5Unified.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <esp_heap_caps.h>

#include <memory>
#include <string>
#include <vector>

#include "ha_client.h"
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
bool g_ok = false;
Registry g_reg;
std::vector<Capabilities> g_states;
std::vector<Candidate> g_cands;
std::vector<std::string> g_chosen;

hows::HaClient g_client;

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

void on_message(const char* msg, size_t len) {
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
      g_ok = g_client.begin(HA_URL, HA_TOKEN, g_chosen);
      Serial.printf("[probe] client begin: %s\n", g_ok ? "ok" : "FAIL");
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
    // HA is not answering. Run the client anyway with a placeholder entity: this is the "HA down at boot" case, and shows
    // the session backing off and retrying while reads from this loop stay fast.
    Serial.printf("[probe] ws connect failed (%s); running the client against the unreachable server\n", ws.last_error());
    g_chosen = {"light.placeholder"};
    g_ok = g_client.begin(HA_URL, HA_TOKEN, g_chosen);
    g_step = STREAM;
    return;
  }
  g_t_step = millis();
}

void loop() {
  static uint32_t t_live = 0, fault_at = 0, down_at = 0, last_report = 0, reads = 0, read_max_us = 0, changed_total = 0, last_version = 0, versions = 0, stage_t = 0;
  static uint32_t reads_in_window = 0;
  static int stage = 0;   // 0 wait live, 1 wait call, 2 wait result, 3 wait reconnect, 4 recovering, 5 wait wifi cut, 6 wifi off, 7 recovering, 8 done
  ws.poll();   // phase 1 only; the client polls its own socket in phase 2
  delay(1);    // reads at about 1 kHz: far more often than a UI frame, and the idle task still runs
  if (g_step != STREAM || !g_ok) return;

  const uint32_t now = millis();
  const hows::HaClient::Status st = g_client.status();
  const bool live = st.live;

  // Log every change of connection state or error, with the time, so an HA restart can be read back afterwards.
  static hacore::SessionState seen_state = hacore::SessionState::Idle;
  static hacore::SessionError seen_error = hacore::SessionError::None;
  static uint32_t seen_attempts = 0;
  if (st.state != seen_state || st.error != seen_error || st.attempts != seen_attempts) {
    Serial.printf("[probe] t+%us %-11s error %-16s attempts %u stale %d entities %u\n", (unsigned)((now - g_t0) / 1000), state_name(st.state), error_name(st.error),
                  (unsigned)st.attempts, st.stale, (unsigned)g_client.entity_count());
    seen_state = st.state;
    seen_error = st.error;
    seen_attempts = st.attempts;
  }

  // What the UI does each frame: see whether anything changed, then read an entity.
  const uint32_t v = g_client.version();
  if (v != last_version) { last_version = v; versions++; changed_total += g_client.take_changes().size(); }
  {
    EntityState e;
    Capabilities c;
    const uint32_t t = micros();
    const bool got = g_client.read(g_chosen[reads % g_chosen.size()], e, &c);
    const uint32_t us = micros() - t;
    (void)got;
    reads++;
    reads_in_window++;
    if (us > read_max_us) read_max_us = us;
  }

  if (stage == 0 && live) { t_live = now; fault_at = now + 15000; stage = 1; Serial.println("[probe] live; service call in 15 s"); heap("live"); }
  if (stage == 1 && now >= fault_at) {
    Serial.printf("[probe] call_service on a nonexistent entity: queued %d\n", g_client.call_service("light", "turn_on", "light.probe_does_not_exist"));
    stage_t = now;
    stage = 2;
  }
  if (stage == 2 && now - stage_t > 2000) {
    Serial.printf("[probe] after 2 s: calls_failed %u, still live %d (a rejected call must not drop the link)\n", (unsigned)st.calls_failed, live);
    fault_at = now + 13000;
    stage = 3;
  }
  if (stage == 3 && now >= fault_at) {
    Serial.println("[probe] reconnect()");
    g_client.reconnect();
    down_at = now;
    stage = 4;
  }
  if (stage == 4 && live && now - down_at > 200) {
    Serial.printf("[probe] RECOVERED from reconnect() in %u ms, entities %u\n", (unsigned)(now - down_at), (unsigned)g_client.entity_count());
    fault_at = now + 25000;
    stage = 5;
  }
  if (stage == 5 && now >= fault_at) {
    Serial.println("[probe] FAULT: Wi-Fi off for 8 s");
    WiFi.disconnect(false);
    down_at = now;
    fault_at = now + 8000;
    stage = 6;
  }
  if (stage == 6 && now >= fault_at) {
    Serial.printf("[probe] Wi-Fi back on (status while down: state %s, stale %d, entities readable %u)\n", state_name(st.state), st.stale, (unsigned)g_client.entity_count());
    WiFi.begin(WIFI_SSID_VALUE, WIFI_PASS_VALUE);
    stage = 7;
  }
  if (stage == 7 && live && now - down_at > 8200) {
    Serial.printf("[probe] RECOVERED from Wi-Fi loss in %u ms\n", (unsigned)(now - down_at));
    heap("recovered");
    Serial.println("[probe] done");
    stage = 8;
  }
  if (now - last_report >= 10000) {
    Serial.printf("[probe] t+%us state %s entities %u stale %d reads %u (%u/s) slowest read %u us versions %u changes %u\n", (unsigned)((now - g_t0) / 1000), state_name(st.state),
                  (unsigned)g_client.entity_count(), st.stale, (unsigned)reads, (unsigned)(reads_in_window * 1000 / (now - last_report ? now - last_report : 1)), (unsigned)read_max_us,
                  (unsigned)versions, (unsigned)changed_total);
    read_max_us = 0;
    reads_in_window = 0;
    last_report = now;
  }
}
