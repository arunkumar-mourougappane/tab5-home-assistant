// M1 spike. Not shipping code: it answers "does this work on the Tab5, and what does it cost" and prints numbers.
// Serial lines start with [probe]. Nothing secret is printed (no host, token or entity names).
#include <Arduino.h>
#include <M5Unified.h>
#include <WiFiClient.h>
#include <WiFi.h>
#include <esp_heap_caps.h>

#include <string>
#include <vector>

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

enum Step { WAIT_AUTH, AREAS, DEVICES, ENTITIES, STATES, SUBSCRIBE, STREAM, DONE } g_step = WAIT_AUTH;
uint32_t g_t0, g_t_step;
Registry g_reg;
std::vector<Capabilities> g_states;
std::vector<Candidate> g_cands;
std::vector<std::string> g_chosen;
uint32_t g_events = 0, g_event_bytes = 0, g_first_event_bytes = 0, g_max_msg = 0;
uint32_t g_ping_sent = 0;
StateStore g_store;
uint32_t g_changed_total = 0, g_apply_us_max = 0;

void heap(const char* tag) {
  Serial.printf("[probe] heap %-18s internal %6u free (min %6u)  psram %8u free\n", tag, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

void send(const String& s) { ws.send_text(s); }

void next(Step s, const char* what) {
  const uint32_t now = millis();
  Serial.printf("[probe] %-10s done in %5u ms (total %5u ms)\n", what, (unsigned)(now - g_t_step), (unsigned)(now - g_t0));
  g_t_step = now;
  g_step = s;
}

void request(int id, const char* type) { send(String("{\"id\":") + id + ",\"type\":\"" + type + "\"}"); }

void on_message(const char* msg, size_t len) {
  if (len > g_max_msg) g_max_msg = len;
  switch (g_step) {
    case WAIT_AUTH:
      if (strstr(msg, "auth_required")) {
        send(String("{\"type\":\"auth\",\"access_token\":\"") + HA_TOKEN + "\"}");
      } else if (strstr(msg, "\"auth_ok\"")) {
        const char* v = strstr(msg, "ha_version");
        Serial.printf("[probe] auth ok, ha_version %s\n", v ? "present" : "absent");
        next(AREAS, "auth");
        heap("after auth");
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
      const uint32_t t = millis();
      const bool ok = parse_states_message(msg, g_states);
      Serial.printf("[probe] states: %u bytes, parse %s in %u ms, %u states\n", (unsigned)len, ok ? "ok" : "FAIL", (unsigned)(millis() - t), (unsigned)g_states.size());
      next(SUBSCRIBE, "states");
      heap("registries held");
      g_cands = suggest(g_reg, g_states);
      int shown = 0;
      for (const Candidate& c : g_cands) if (c.hide == Hide::None) { shown++; g_chosen.push_back(c.id); }
      Profile p = build_profile(g_reg, g_cands, g_chosen, "");
      const std::string js = profile_serialize(p);
      Serial.printf("[probe] suggest: %u candidates, %d offered, profile %u bytes, %u rooms\n", (unsigned)g_cands.size(), shown, (unsigned)js.size(), (unsigned)p.rooms.size());
      heap("after suggest");
      // Registries are only needed to build the profile. Free them like the real firmware will.
      g_reg = Registry{};
      g_states.clear();
      g_states.shrink_to_fit();
      heap("registries freed");
      String sub = "{\"id\":5,\"type\":\"subscribe_entities\",\"entity_ids\":[";
      for (size_t i = 0; i < g_chosen.size(); i++) sub += String(i ? "," : "") + "\"" + g_chosen[i].c_str() + "\"";
      sub += "]}";
      Serial.printf("[probe] subscribe request %u bytes\n", (unsigned)sub.length());
      send(sub);
      g_step = STREAM;
      break;
    }
    case SUBSCRIBE:
    case STREAM:
      if (strstr(msg, "\"type\":\"pong\"")) {
        Serial.printf("[probe] ping round trip %u ms\n", (unsigned)(millis() - g_ping_sent));
      } else if (strstr(msg, "\"type\":\"event\"")) {
        if (!g_events) g_first_event_bytes = len;
        g_events++;
        g_event_bytes += len;
        std::vector<std::string> ch;
        const uint32_t t = micros();
        const bool ok = g_store.apply_event(msg, &ch);
        const uint32_t us = micros() - t;
        if (us > g_apply_us_max) g_apply_us_max = us;
        g_changed_total += ch.size();
        if (g_events <= 3) Serial.printf("[probe] event %u: %u bytes, apply %s in %u us, %u changed, store holds %u\n", (unsigned)g_events, (unsigned)len, ok ? "ok" : "FAIL", (unsigned)us, (unsigned)ch.size(), (unsigned)g_store.size());
      } else {
        Serial.printf("[probe] other message %u bytes: %.60s\n", (unsigned)len, msg);   // a result or error for the subscribe
      }
      break;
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
  WiFi.begin(WIFI_SSID_VALUE, WIFI_PASS_VALUE);
  while (WiFi.status() != WL_CONNECTED && millis() - g_t0 < 30000) delay(100);
  if (WiFi.status() != WL_CONNECTED) { Serial.println("[probe] FAIL wifi did not connect in 30 s"); g_step = DONE; return; }
  Serial.printf("[probe] wifi up in %u ms, rssi %d dBm\n", (unsigned)(millis() - g_t0), WiFi.RSSI());
  heap("wifi up");

  // HA_URL is "http://host:port/"; split it without printing it.
  String url = HA_URL;
  url.replace("http://", "");
  url.replace("/", "");
  const int colon = url.indexOf(':');
  const String host = colon < 0 ? url : url.substring(0, colon);
  const uint16_t port = colon < 0 ? 8123 : url.substring(colon + 1).toInt();
  g_host = host;
  g_port = port;
  g_t0 = g_t_step = millis();
  ws.on_message([](const char* m, size_t n) { on_message(m, n); });
  if (!ws.connect(g_tcp, g_host.c_str(), g_port, "/api/websocket")) {
    Serial.printf("[probe] FAIL ws connect: %s\n", ws.last_error());
    g_step = DONE;
    return;
  }
  Serial.printf("[probe] ws connected after %u ms\n", (unsigned)(millis() - g_t0));
  g_t_step = millis();
}

void loop() {
  static uint32_t stream_start = 0, last_ping = 0, last_report = 0;
  ws.poll();
  if (g_step != DONE && !ws.connected()) { Serial.printf("[probe] FAIL ws down: %s\n", ws.last_error()); g_step = DONE; }
  if (g_step == STREAM) {
    const uint32_t now = millis();
    if (!stream_start) { stream_start = last_report = now; heap("streaming"); }
    if (now - last_ping > 10000) { last_ping = now; g_ping_sent = now; request(100 + (now / 10000) % 100, "ping"); }
    if (now - last_report >= 10000) {
      last_report = now;
      Capabilities cap;
      Serial.printf("[probe] store %u entities, %u changes applied, slowest apply %u us, thermostat caps %s\n", (unsigned)g_store.size(), (unsigned)g_changed_total,
                    (unsigned)g_apply_us_max, [&] { for (const Candidate& c : g_cands) if (c.kind == Kind::Climate && g_store.capabilities(c.id, cap)) return cap.range_target ? "range" : "single"; return "none"; }());
      Serial.printf("[probe] t+%us events %u (%u bytes, first %u) largest message %u\n", (unsigned)((now - stream_start) / 1000), (unsigned)g_events,
                    (unsigned)g_event_bytes, (unsigned)g_first_event_bytes, (unsigned)g_max_msg);
      heap("streaming");
    }
    if (now - stream_start > 65000) { Serial.println("[probe] done"); g_step = DONE; }
  }
}
