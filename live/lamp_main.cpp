// Live lamp: the gallery's lamp sheet fed by Home Assistant over hows::HaClient, for the first dimmable light that is not a
// group. Same structure as main.cpp (the thermostat). Serial lines start with [live] and never print the host, token or id.
//
// -DLIVE_SELFTEST sends one call that changes nothing 12 s after going live: turn_off for a light that is off, or turn_on at
// the brightness it already has for one that is on.
#include <Arduino.h>
#include <M5Unified.h>
#include <WiFi.h>
#include <esp_heap_caps.h>

#include <string>

#include "common.h"
#include "ha_client.h"   // named here as well as in common.h so the library finder sees the hows library
#include "light_view.h"
#include "secrets.h"
#include "ws_client.h"
#include "lv_port.h"
#include "sheets.h"

using namespace hacore;

namespace {

hows::HaClient g_client;
std::string g_entity;
Capabilities g_caps;
lv_obj_t* g_root = nullptr;
LightView g_view;
bool g_have_view = false;

void send(const LightCall& c, const char* what) {
  if (c.service.empty()) return;
  const bool ok = g_client.call_service("light", c.service, g_entity, c.data);
  Serial.printf("[live] cmd %s %s %s queued=%d\n", what, c.service.c_str(), c.data.c_str(), ok);
}
void hook_power(bool on) { send(light_cmd_power(on), "power"); }
void hook_brightness(int p) { send(light_cmd_brightness(p), "brightness"); }
void hook_kelvin(int k) { send(light_cmd_kelvin(g_caps, k), "kelvin"); }
void hook_hs(int h, int s) { send(light_cmd_hs(h, s), "hs"); }
void hook_effect(int i) { send(light_cmd_effect(g_caps, i), "effect"); }
const LampHooks kHooks = {hook_power, hook_brightness, hook_kelvin, hook_hs, hook_effect};

void apply(bool force) {
  static uint32_t last_version = 0;
  static bool last_live = false, last_stale = false, last_avail = true;
  static SessionError last_err = SessionError::None;
  const hows::HaClient::Status st = g_client.status();
  const uint32_t v = g_client.version();
  if (!force && v == last_version && st.live == last_live && st.stale == last_stale && st.error == last_err && g_view.available == last_avail) return;
  last_version = v; last_live = st.live; last_stale = st.stale; last_err = st.error;
  g_client.take_changes();

  EntityState e;
  Capabilities c;
  if (g_client.read(g_entity, e, &c) && light_view(c, e.attrs.as<JsonObjectConst>(), g_view)) g_have_view = true;
  last_avail = g_view.available;
  // An unavailable light is not a connection problem, but to the user it looks the same: nothing can be sent to it.
  const bool usable = st.live && (!g_have_view || g_view.available);
  lamp_live_status(st.live && g_have_view && !g_view.available ? "Light unavailable" : live::status_text(st), usable);
  if (g_have_view) lamp_live_apply(g_view);
  Serial.printf("[live] apply live=%d stale=%d avail=%d on=%d bri=%d kelvin=%d hue=%d sat=%d fx=%d\n", st.live, st.stale, g_view.available, g_view.on, g_view.brightness,
                g_view.kelvin, g_view.hue, g_view.sat, g_view.effect);
}

#ifdef LIVE_SELFTEST
void selftest() {
  static uint32_t live_since = 0;
  static bool done = false;
  if (done) return;
  if (!g_client.status().live) { live_since = 0; return; }
  if (!live_since) live_since = millis();
  if (millis() - live_since > 12000 && g_have_view && g_view.available) {
    Serial.println("[live] selftest: one call that changes nothing");
    if (!g_view.on) hook_power(false);
    else if (g_view.brightness != LightView::kUnknown) hook_brightness(g_view.brightness);
    done = true;
  }
}
#endif

}  // namespace

void setup() {
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);
  delay(1500);
  Serial.println("\n[live] boot (lamp)");
  auto cfg = M5.config();
  M5.begin(cfg);
  M5.Display.setRotation(1);
  M5.Display.setBrightness(180);
  lv_port_init();
  lv_sysmon_hide_performance(nullptr);
  lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x0D1017), 0);
  g_root = lv_obj_create(lv_screen_active());
  lv_obj_remove_style_all(g_root);
  lv_obj_set_size(g_root, 1280, 720);
  lv_obj_set_style_bg_color(g_root, lv_color_hex(0x0D1017), 0);
  lv_obj_set_style_bg_opa(g_root, LV_OPA_COVER, 0);
  lv_obj_remove_flag(g_root, LV_OBJ_FLAG_SCROLLABLE);

  live::wifi_up();
  uint32_t tries = 0;
  while (!live::find_entity(g_entity, [](const Capabilities& c) { return c.domain == Domain::Light && !c.group && !c.onoff_only && c.state != "unavailable"; }, &g_caps)) {
    Serial.printf("[live] no usable light yet (try %u)\n", (unsigned)++tries);
    delay(2000);
    if (tries >= 5) break;
  }
  if (g_entity.empty()) { Serial.println("[live] FAIL no light found"); return; }
  Serial.printf("[live] found a light: white %d colour %d effects %d (%u)\n", g_caps.white, g_caps.colour, g_caps.effects, (unsigned)g_caps.effect_list.size());

  const bool ok = g_client.begin(HA_URL, HA_TOKEN, {g_entity});
  Serial.printf("[live] client begin: %s\n", ok ? "ok" : "FAIL");
  lamp_live_show(g_root, g_caps.friendly_name.empty() ? "Light" : g_caps.friendly_name.c_str(), g_caps, kHooks);
  apply(true);
  Serial.printf("[live] internal heap %u KB free\n", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
}

void loop() {
  M5.update();
  lv_timer_handler();
  if (!g_entity.empty()) {
    apply(false);
#ifdef LIVE_SELFTEST
    selftest();
#endif
  }
  delay(2);
}
