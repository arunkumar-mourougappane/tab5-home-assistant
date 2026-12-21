// Live home screen: the saved profile as a grid of tiles over Home Assistant, with the thermostat and lamp sheets opening
// over it.
//
// Boot: Wi-Fi, then the profile from flash (hows::FsStorage). With none, it is built from Home Assistant's registries and
// saved first, before LVGL starts (live/provision.h). Then HaClient takes over on core 0 for the profile's entities, and
// this loop (core 1) runs LVGL and applies what changed. Serial lines start with [live]; they never print the host, the
// token, or an entity id or name.
//
// -DLIVE_SELFTEST opens and closes the sheets and switches rooms by itself, logging heap each time. It sends nothing.
#include <Arduino.h>
#include <M5Unified.h>
#include <WiFi.h>
#include <esp_heap_caps.h>

#include <map>
#include <string>
#include <vector>

#include "climate_view.h"
#include "common.h"
#include "fs_storage.h"
#include "ha_client.h"
#include "home.h"
#include "light_view.h"
#include "media_view.h"
#include "lv_port.h"
#include "profile_store.h"
#include "provision.h"
#include "secrets.h"
#include "sheets.h"
#include "tile_view.h"
#include "../gallery/ui.h"   // not "ui.h": -Iinclude holds the old dashboard's ui.h

using namespace hacore;

namespace {

hows::HaClient g_client;
hows::FsStorage g_fs;
Profile g_profile;
lv_obj_t* g_root = nullptr;
std::map<std::string, int> g_index;     // entity id -> index in the profile
std::vector<TileState> g_tiles;
int g_active = -1;                      // entity whose sheet is open, -1 for none
Capabilities g_active_caps;
bool g_have_caps = false;
ClimateView g_cview;
LightView g_lview;
MediaView g_mview;
bool g_have_view = false;

void heap(const char* tag) {
  Serial.printf("[live] heap %-16s internal %6u KB (min %u, largest block %u)\n", tag, (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024), (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
}

// ---- sheet controls -> service calls (bound to the open sheet's entity) ----------------------------------------
const std::string& active_id() { return g_profile.entities[g_active].id; }
void send_climate(const ServiceCall& c, const char* what) {
  if (g_active < 0 || c.service.empty()) return;
  Serial.printf("[live] cmd %s %s queued=%d\n", what, c.service.c_str(), g_client.call_service("climate", c.service, active_id(), c.data));
}
void send_light(const LightCall& c, const char* what) {
  if (g_active < 0 || c.service.empty()) return;
  Serial.printf("[live] cmd %s %s %s queued=%d\n", what, c.service.c_str(), c.data.c_str(), g_client.call_service("light", c.service, active_id(), c.data));
}
void t_mode(int m) { send_climate(climate_cmd_mode(g_active_caps, m), "mode"); }
void t_setpoint(int m, int lo, int hi) { send_climate(climate_cmd_target(m, lo, hi), "target"); }
void t_fan(int f) { send_climate(climate_cmd_fan(g_active_caps, f), "fan"); }
const ThermoHooks kThermo = {t_mode, t_setpoint, t_fan};
void l_power(bool on) { send_light(light_cmd_power(on), "power"); }
void l_brightness(int p) { send_light(light_cmd_brightness(p), "brightness"); }
void l_kelvin(int k) { send_light(light_cmd_kelvin(g_active_caps, k), "kelvin"); }
void l_hs(int h, int s) { send_light(light_cmd_hs(h, s), "hs"); }
void l_effect(int i) { send_light(light_cmd_effect(g_active_caps, i), "effect"); }
const LampHooks kLamp = {l_power, l_brightness, l_kelvin, l_hs, l_effect};
void send_media(const MediaCall& c, const char* what) {
  if (g_active < 0 || c.service.empty()) return;
  Serial.printf("[live] cmd %s %s %s queued=%d\n", what, c.service.c_str(), c.data.c_str(), g_client.call_service("media_player", c.service, active_id(), c.data));
}
void m_power(bool on) { send_media(media_cmd_power(on), "power"); }
void m_play_pause(bool playing) { send_media(media_cmd_play_pause(playing), "play_pause"); }
void m_previous() { send_media(media_cmd_previous(), "previous"); }
void m_next() { send_media(media_cmd_next(), "next"); }
void m_volume(int p) { send_media(media_cmd_volume(p), "volume"); }
void m_volume_step(bool up) { send_media(media_cmd_volume_step(up), "volume_step"); }
void m_mute(bool mute) { send_media(media_cmd_mute(mute), "mute"); }
void m_source(int i) { send_media(media_cmd_source(g_active_caps, i), "source"); }
const MediaHooks kMedia = {m_power, m_play_pause, m_previous, m_next, m_volume, m_volume_step, m_mute, m_source};

// ---- state -> screen --------------------------------------------------------------------------------------------
// Feed the open sheet from the store. `status` is the connection as the header shows it.
void apply_sheet(const hows::HaClient::Status& st) {
  if (g_active < 0) return;
  const ProfileEntity& pe = g_profile.entities[g_active];
  EntityState e;
  Capabilities c;
  if (g_client.read(pe.id, e, &c)) {
    if (pe.kind == Kind::Climate && climate_view(c, e.attrs.as<JsonObjectConst>(), g_cview)) { g_active_caps = c; g_have_view = true; }
    if (pe.kind == Kind::Light && light_view(c, e.attrs.as<JsonObjectConst>(), g_lview)) { g_active_caps = c; g_have_view = true; }
    if (pe.kind == Kind::Media && media_view(c, e.attrs.as<JsonObjectConst>(), g_mview)) {
      g_active_caps = c;
      g_have_view = true;
      Serial.printf("[live] media on=%d playing=%d volume=%d muted=%d source=%d title=%u chars, caps: vol_slider=%d vol_step=%d mute=%d power=%d sources=%u\n", g_mview.on, g_mview.playing,
                    g_mview.volume, g_mview.muted, g_mview.source, (unsigned)g_mview.title.size(), c.volume_set, c.volume_step, c.mute, c.power, (unsigned)c.source_list.size());
    }
  }
  if (pe.kind == Kind::Climate) {
    thermo_live_status(live::status_text(st), st.live);
    if (g_have_view) thermo_live_apply(g_cview);
  } else if (pe.kind == Kind::Media) {
    const bool gone = st.live && g_have_view && !g_mview.available;
    media_live_status(gone ? "Player unavailable" : live::status_text(st), st.live && !gone);
    if (g_have_view) media_live_apply(g_mview);
  } else {
    const bool gone = st.live && g_have_view && !g_lview.available;
    lamp_live_status(gone ? "Light unavailable" : live::status_text(st), st.live && !gone);
    if (g_have_view) lamp_live_apply(g_lview);
  }
}

void set_tile(int i, const EntityState& e) {
  g_tiles[i] = tile_state(g_profile.entities[i].kind, e.state, e.attrs.as<JsonObjectConst>());
  home_set_tile(i, g_tiles[i]);
}

void apply(bool force) {
  static uint32_t last_version = 0;
  static bool last_live = false, last_stale = false, first = true;
  static SessionError last_err = SessionError::None;
  const hows::HaClient::Status st = g_client.status();
  const uint32_t v = g_client.version();
  const bool status_changed = st.live != last_live || st.stale != last_stale || st.error != last_err;
  if (!force && v == last_version && !status_changed) return;
  last_version = v;
  if (status_changed || first) {
    last_live = st.live; last_stale = st.stale; last_err = st.error;
    home_status(live::status_text(st), st.live);
    Serial.printf("[live] status live=%d stale=%d\n", st.live, st.stale);
  }
  std::vector<std::string> ids = g_client.take_changes();
  if (first && v != 0) {   // the first snapshot: take every entity, not only what the change set names
    ids.clear();
    for (const ProfileEntity& pe : g_profile.entities) ids.push_back(pe.id);
    first = false;
  }
  bool sheet_hit = false;
  for (const std::string& id : ids) {
    auto it = g_index.find(id);
    if (it == g_index.end()) continue;
    EntityState e;
    if (!g_client.read(id, e)) continue;
    set_tile(it->second, e);
    if (it->second == g_active) sheet_hit = true;
  }
  if (sheet_hit || status_changed) apply_sheet(st);
  if (!ids.empty()) Serial.printf("[live] applied %u changes, live=%d\n", (unsigned)ids.size(), st.live);
}

// ---- tiles -> actions ---------------------------------------------------------------------------------------------
void on_sheet_closed() {
  Serial.printf("[live] sheet closed\n");
  g_active = -1;
  g_have_view = false;
  heap("sheet closed");
}

void open_sheet(int i) {
  if (g_active >= 0 || live_sheet_open()) return;
  const ProfileEntity& pe = g_profile.entities[i];
  EntityState e;
  Capabilities c;
  if (!g_client.read(pe.id, e, &c)) { home_note("Waiting for data"); return; }
  if (pe.kind == Kind::Light && c.onoff_only) { home_note("This light only turns on and off"); return; }
  g_active = i;
  g_active_caps = c;
  g_have_view = false;
  live_sheet_on_closed(on_sheet_closed);
  Serial.printf("[live] open sheet kind=%s\n", kind_name(pe.kind));
  if (pe.kind == Kind::Climate) thermo_live_show(g_root, pe.name.c_str(), kThermo, false);
  else if (pe.kind == Kind::Media) media_live_show(g_root, pe.name.c_str(), c, kMedia, false);
  else lamp_live_show(g_root, pe.name.c_str(), c, kLamp, false);
  apply_sheet(g_client.status());
  heap("sheet open");
}

void on_tap(int i) {
  const ProfileEntity& pe = g_profile.entities[i];
  const TileTap t = tile_tap(pe.kind, pe.id, g_tiles[i].on);
  if (t.service.empty()) {
    if (kind_has_sheet(pe.kind)) open_sheet(i);
    return;
  }
  Serial.printf("[live] tap kind=%s -> %s.%s queued=%d\n", kind_name(pe.kind), t.domain.c_str(), t.service.c_str(), g_client.call_service(t.domain, t.service, pe.id));
}
void on_more(int i) { open_sheet(i); }
const HomeHooks kHome = {on_tap, on_more};

#ifdef LIVE_SELFTEST
// Opens each kind of sheet three times and walks every room, logging heap, to catch a leak in the teardown. Sends nothing.
int g_wifi_stage = 0;   // the Wi-Fi drop at the end; the test must keep running while the connection is down
void selftest() {
  static uint32_t t_next = 0;
  static int step = 0;
  const hows::HaClient::Status st = g_client.status();
  if (!st.live && g_wifi_stage == 0) { t_next = 0; return; }
  if (!t_next) t_next = millis() + 10000;
  if (millis() < t_next) return;
  auto first_of = [](Kind k, bool dimmable) {
    for (size_t i = 0; i < g_profile.entities.size(); i++) {
      if (g_profile.entities[i].kind != k) continue;
      if (dimmable) { EntityState e; Capabilities c; if (!g_client.read(g_profile.entities[i].id, e, &c) || c.onoff_only || c.group || c.state == "unavailable") continue; }
      return (int)i;
    }
    return -1;
  };
  const int chips = home_rooms();
  if (step == 0) {
    for (size_t i = 0; i < g_profile.entities.size(); i++) {
      if (g_profile.entities[i].kind != Kind::Media) continue;
      EntityState e; Capabilities c; MediaView mv;
      if (g_client.read(g_profile.entities[i].id, e, &c) && media_view(c, e.attrs.as<JsonObjectConst>(), mv)) {
        const JsonVariantConst raw = e.attrs.as<JsonObjectConst>()["volume_level"];
        Serial.printf("[live] media %u: state=%s volume=%d raw_is_number=%d muted=%d vol_slider=%d vol_step=%d\n", (unsigned)i, c.state.c_str(), mv.volume, raw.is<double>(), mv.muted, c.volume_set, c.volume_step);
      }
    }
 heap("selftest start"); Serial.printf("[live] selftest: %d rooms, %u tiles known, %d objects\n", chips, (unsigned)g_tiles.size(), ui_count(lv_screen_active())); }
  if (step < 2 * chips) {   // open each room, then close it
    if (step % 2 == 0) {
      home_open_room(step / 2);
      Serial.printf("[live] selftest: room %d open, objects on screen %d\n", step / 2, ui_count(lv_screen_active()));
      heap("room open");
      t_next = millis() + 1500;
    } else {
      home_close_room();
      t_next = millis() + 800;
    }
    step++;
    return;
  }
  const int s = step - 2 * chips;   // sheets: open, wait, close, wait; three rounds of lamp then thermostat
  const int round = s / 12, phase = s % 12;   // per round: a lamp, a thermostat, a media player, each opened and closed
  if (round >= 3) {
    // The worst case for memory: a sheet is open (about 28 KB) when the connection drops and has to be rebuilt.
    int& w = g_wifi_stage;
    static uint32_t w_at = 0;
    const int idx = first_of(Kind::Light, true);
    if (w == 0 && idx >= 0) { home_open_room(home_room_of(idx)); open_sheet(idx); Serial.println("[live] selftest: Wi-Fi off for 10 s with a sheet open"); w_at = millis() + 4000; w = 1; t_next = w_at; return; }
    if (w == 1) { heap("before wifi off"); WiFi.disconnect(false); w_at = millis(); w = 2; t_next = millis() + 10000; return; }
    if (w == 2) { heap("wifi off"); WiFi.begin(WIFI_SSID_VALUE, WIFI_PASS_VALUE); w = 3; t_next = millis() + 100; return; }
    if (w == 3) {
      if (!g_client.status().live) { t_next = millis() + 200; return; }
      Serial.printf("[live] selftest: live again %u ms after Wi-Fi was restored\n", (unsigned)(millis() - w_at - 10000));
      heap("recovered"); live_sheet_close(); home_close_room(); w = 4; t_next = millis() + 2000; return;
    }
    if (w == 4) { Serial.println("[live] selftest: done"); heap("selftest done"); w = 5; }
    t_next = millis() + 60000;
    return;
  }
  const Kind want = phase < 4 ? Kind::Light : phase < 8 ? Kind::Climate : Kind::Media;
  const int idx = first_of(want, want == Kind::Light);
  if (idx < 0) { Serial.printf("[live] selftest: no %s to open\n", kind_name(want)); step += 4; return; }
  const bool over_room = round == 1;   // the second round opens the sheet over its room's modal
  if (phase % 4 == 0) { if (over_room) home_open_room(home_room_of(idx)); open_sheet(idx); }
  if (phase % 4 == 2) live_sheet_close();
  if (phase % 4 == 3 && over_room) home_close_room();
  step++;
  t_next = millis() + (phase % 4 == 0 ? 3500 : 1500);
}
#endif

}  // namespace

void setup() {
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);
  delay(1500);
  Serial.println("\n[live] boot (home)");
  auto cfg = M5.config();
  M5.begin(cfg);
  M5.Display.setRotation(1);
  M5.Display.setBrightness(180);
  heap("boot");

  live::wifi_up();
  const bool mounted = g_fs.begin();
  StoreInfo info;
  LoadStatus ls = mounted ? profile_load(g_fs, g_profile, &info) : LoadStatus::Missing;
  Serial.printf("[live] storage mounted=%d load=%d generation=%u\n", mounted, (int)ls, (unsigned)info.generation);
#ifdef REPROVISION   // one-off: build from Home Assistant even when a profile is saved (for example a leftover from env:storetest)
  if (ls == LoadStatus::Ok) { Serial.println("[live] REPROVISION: ignoring the saved profile"); ls = LoadStatus::Missing; g_profile = Profile{}; }
#endif
  if (ls == LoadStatus::Missing || ls == LoadStatus::Corrupt) {
    M5.Display.fillScreen(0x0D1017u);
    M5.Display.setTextColor(0xEEF1F6u);
    M5.Display.setTextSize(3);
    M5.Display.drawString("Setting up from Home Assistant...", 40, 40);
    uint32_t tries = 0;
    while (!live::provision(g_profile) && ++tries < 5) delay(2000);
    if (g_profile.entities.empty()) { Serial.println("[live] FAIL could not build a profile"); M5.Display.drawString("Could not reach Home Assistant", 40, 100); return; }
    StoreInfo saved;
    Serial.printf("[live] profile save: %d (%u entities)\n", mounted && profile_save(g_fs, g_profile, &saved), (unsigned)g_profile.entities.size());
  } else if (ls == LoadStatus::TooNew) {
    Serial.println("[live] profile is from newer firmware: using it, not overwriting");
  }
  heap("profile ready");

  lv_port_init();
  lv_sysmon_hide_performance(nullptr);
  lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x0D1017), 0);
  g_root = lv_obj_create(lv_screen_active());
  lv_obj_remove_style_all(g_root);
  lv_obj_set_size(g_root, 1280, 720);
  lv_obj_set_style_bg_color(g_root, lv_color_hex(0x0D1017), 0);
  lv_obj_set_style_bg_opa(g_root, LV_OPA_COVER, 0);
  lv_obj_remove_flag(g_root, LV_OBJ_FLAG_SCROLLABLE);

  g_tiles.assign(g_profile.entities.size(), TileState{});
  std::vector<std::string> ids;
  for (size_t i = 0; i < g_profile.entities.size(); i++) { g_index[g_profile.entities[i].id] = (int)i; ids.push_back(g_profile.entities[i].id); }
  home_show(g_root, g_profile, kHome);
  const uint32_t t0 = millis();
  Serial.printf("[live] client begin: %s\n", g_client.begin(HA_URL, HA_TOKEN, ids) ? "ok" : "FAIL");
  Serial.printf("[live] home built, %u entities, %d objects, %u ms\n", (unsigned)ids.size(), ui_count(lv_screen_active()), (unsigned)(millis() - t0));
  heap("home shown");
}

void loop() {
  M5.update();
  lv_timer_handler();
  if (!g_profile.entities.empty() && g_root) {
    apply(false);
#ifdef LIVE_SELFTEST
    selftest();
#endif
  }
  delay(2);
}
