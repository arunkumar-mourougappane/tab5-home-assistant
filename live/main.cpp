// Live thermostat: the gallery's thermostat sheet fed by Home Assistant over hows::HaClient.
//
// Boot: Wi-Fi, then one get_states over a bare WsClient to find the first climate entity (provisioning will replace this
// with the saved profile), then HaClient takes over on core 0 and this loop (core 1) runs LVGL and applies what changed.
// Serial lines start with [live]; they never print the host, token or entity id.
//
// -DLIVE_SELFTEST sends three calls that change nothing (the mode, the setpoints and the fan mode, each set to the value
// the thermostat already has) 12 s after going live, and logs what HA reported back.
#include <Arduino.h>
#include <M5Unified.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <esp_heap_caps.h>

#include <string>
#include <vector>

#include "climate_view.h"
#include "ha_client.h"
#include "lv_port.h"
#include "secrets.h"
#include "sheets.h"
#include "url.h"
#include "ws_client.h"

using namespace hacore;

namespace {

hows::HaClient g_client;
std::string g_entity;
Capabilities g_caps;
lv_obj_t* g_root = nullptr;

// ---- finding the thermostat ---------------------------------------------------------------------------------
bool find_climate(std::string& id) {
  HaUrl u;
  if (!parse_ha_url(HA_URL, u) || u.tls) return false;
  WiFiClient tcp;
  hows::WsClient ws;
  enum { AUTH, STATES, DONE } step = AUTH;
  bool found = false;
  ws.on_message([&](const char* m, size_t) {
    if (step == AUTH) {
      if (strstr(m, "auth_required")) ws.send_text(String("{\"type\":\"auth\",\"access_token\":\"") + HA_TOKEN + "\"}");
      else if (strstr(m, "\"auth_ok\"")) { ws.send_text("{\"id\":1,\"type\":\"get_states\"}"); step = STATES; }
      else if (strstr(m, "auth_invalid")) step = DONE;
    } else if (step == STATES) {
      std::vector<Capabilities> all;
      if (parse_states_message(m, all))
        for (const Capabilities& c : all)
          if (c.domain == Domain::Climate) { id = c.entity_id; found = true; break; }
      step = DONE;
    }
  });
  Serial.printf("[live] connecting: wifi %d heap internal %u KB largest %u KB\n", (int)WiFi.status(), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
  if (!ws.connect(tcp, u.host.c_str(), u.port, "/api/websocket")) { Serial.printf("[live] connect failed: %s\n", ws.last_error()); return false; }
  const uint32_t t0 = millis();
  while (step != DONE && ws.connected() && millis() - t0 < 15000) { ws.poll(); delay(2); }
  Serial.printf("[live] wifi %d rssi %d heap internal %u KB largest %u KB\n", (int)WiFi.status(), WiFi.RSSI(),
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024), (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
  Serial.printf("[live] get_states step %d after %u ms, connected %d, err '%s', found %d\n", (int)step, (unsigned)(millis() - t0), ws.connected(), ws.last_error(), found);
  ws.close();
  tcp.stop();
  return found;
}

// ---- the sheet's controls -> service calls -----------------------------------------------------------------
void send(const ServiceCall& c, const char* what) {
  if (c.service.empty()) return;
  const bool ok = g_client.call_service("climate", c.service, g_entity, c.data);
  Serial.printf("[live] cmd %s %s queued=%d\n", what, c.service.c_str(), ok);
}
void hook_mode(int m) { send(climate_cmd_mode(g_caps, m), "mode"); }
void hook_setpoint(int m, int lo, int hi) {
  Serial.printf("[live] setpoint mode %d lo %d hi %d\n", m, lo, hi);
  send(climate_cmd_target(m, lo, hi), "target");
}
void hook_fan(int f) { send(climate_cmd_fan(g_caps, f), "fan"); }
const ThermoHooks kHooks = {hook_mode, hook_setpoint, hook_fan};

// ---- state -> sheet -------------------------------------------------------------------------------------------
const char* status_text(const hows::HaClient::Status& st, bool& bad) {
  bad = true;
  if (st.live) { bad = false; return nullptr; }
  switch (st.error) {
    case SessionError::AuthInvalid: return "Token rejected";
    case SessionError::WifiDown: return "No Wi-Fi";
    default: return st.stale ? "Reconnecting" : "Connecting";
  }
}

ClimateView g_view;
bool g_have_view = false;

void apply(bool force) {
  static uint32_t last_version = 0;
  static bool last_live = false, last_stale = false;
  static SessionError last_err = SessionError::None;
  const hows::HaClient::Status st = g_client.status();
  const uint32_t v = g_client.version();
  if (!force && v == last_version && st.live == last_live && st.stale == last_stale && st.error == last_err) return;
  last_version = v; last_live = st.live; last_stale = st.stale; last_err = st.error;
  g_client.take_changes();

  EntityState e;
  Capabilities c;
  if (g_client.read(g_entity, e, &c) && climate_view(c, e.attrs.as<JsonObjectConst>(), g_view)) {
    g_caps = c;
    g_have_view = true;
  }
  bool bad = false;
  const char* txt = status_text(st, bad);
  if (g_have_view) thermo_live_apply(g_view, txt, bad);
  Serial.printf("[live] apply live=%d stale=%d mode=%d lo=%d hi=%d cur=%d hum=%d action=%d fan=%d\n", st.live, st.stale, g_view.mode, g_view.lo, g_view.hi, g_view.cur,
                g_view.humidity, g_view.action, g_view.fan);
}

#ifdef LIVE_SELFTEST
// Calls that change nothing: each sets what the thermostat already reports.
void selftest() {
  static uint32_t live_since = 0;
  static int stage = 0;
  const bool live = g_client.status().live;
  if (!live) { live_since = 0; return; }
  if (!live_since) live_since = millis();
  if (stage == 0 && millis() - live_since > 12000 && g_have_view) {
    Serial.println("[live] selftest: no-op calls with the current values");
    if (g_view.mode >= 0) hook_mode(g_view.mode);
    if (g_view.mode >= 0 && g_view.lo != ClimateView::kUnknown) hook_setpoint(g_view.mode, g_view.lo, g_view.hi);
    if (g_view.fan >= 0) hook_fan(g_view.fan);
    stage = 1;
  }
  if (stage == 1 && millis() - live_since > 17000) {
    Serial.printf("[live] selftest: after 5 s calls_failed=%u live=%d\n", (unsigned)g_client.status().calls_failed, g_client.status().live);
    stage = 2;
  }
}
#endif

}  // namespace

void setup() {
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);
  delay(1500);
  Serial.println("\n[live] boot");
  auto cfg = M5.config();
  M5.begin(cfg);
  M5.Display.setRotation(1);
  M5.Display.setBrightness(180);
  lv_port_init();
  lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x0D1017), 0);
  g_root = lv_obj_create(lv_screen_active());
  lv_obj_remove_style_all(g_root);
  lv_obj_set_size(g_root, 1280, 720);
  lv_obj_set_style_bg_color(g_root, lv_color_hex(0x0D1017), 0);
  lv_obj_set_style_bg_opa(g_root, LV_OPA_COVER, 0);
  lv_obj_remove_flag(g_root, LV_OBJ_FLAG_SCROLLABLE);

  const uint32_t t0 = millis();
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID_VALUE, WIFI_PASS_VALUE);
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 30000) delay(100);
  if (WiFi.status() != WL_CONNECTED) Serial.println("[live] wifi did not connect in 30 s; the client will keep trying");
  else Serial.printf("[live] wifi up in %u ms\n", (unsigned)(millis() - t0));

  // Without a connection there is no entity to show yet; retry until HA answers. (Provisioning will store the id.)
  uint32_t tries = 0;
  while (!find_climate(g_entity)) {
    Serial.printf("[live] no climate entity yet (try %u)\n", (unsigned)++tries);
    delay(2000);
    if (tries >= 5) break;
  }
  if (g_entity.empty()) { Serial.println("[live] FAIL no climate entity found"); return; }
  Serial.println("[live] found a climate entity");

  const bool ok = g_client.begin(HA_URL, HA_TOKEN, {g_entity});
  Serial.printf("[live] client begin: %s\n", ok ? "ok" : "FAIL");
  thermo_live_show(g_root, "Thermostat", kHooks);
  Serial.printf("[live] internal heap %u KB free\n", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
}

void loop() {
  M5.update();
  lv_timer_handler();
  if (!g_entity.empty()) {
    apply(false);
    static uint32_t closed_at = 0;
    if (thermo_live_closed()) {   // the sheet's close button: a wall panel has nothing behind it, so bring it back
      if (!closed_at) closed_at = millis();
      else if (millis() - closed_at > 400) { thermo_live_reopen(); closed_at = 0; }
    } else closed_at = 0;
#ifdef LIVE_SELFTEST
    selftest();
#endif
  }
  delay(2);
}
