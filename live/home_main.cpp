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
#include <esp_sntp.h>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "alert.h"
#include "ambient.h"
#include "banner.h"
#include "boot_screen.h"
#include "ReadBarcode.h"   // used by scan_token.h; named here as well because the library finder does not follow includes through live/*.h
#include "scan_token.h"
#include "branding.h"
#include "build_info.h"
#include "clock.h"
#include "climate_view.h"
#include "config.h"   // TZ_POSIX
#include "common.h"
#include "ctl_view.h"
#include "fs_storage.h"
#include "ha_client.h"
#include "home.h"
#include "screen_dump.h"
#include "lan_mode.h"
#include "light_view.h"
#include "media_view.h"
#include "fast_flush.h"
#ifdef LVGL_PROFILE
#include "lv_prof.h"
#endif
#include "lv_port.h"
#include "profile_store.h"
#include "provision.h"
#include "setup_mode.h"
#include "commit.h"
#include "device_config.h"
#include "sheets.h"
#include "tile_view.h"
#include "token.h"
#include "visibility.h"
#include "weather_view.h"
#include "../gallery/ui.h"   // not "ui.h": -Iinclude holds the old dashboard's ui.h
#include "applog.h"
#include "heap_ledger.h"
#include "hosted_psram.h"
#include "longrun_plan.h"

using namespace hacore;

namespace {

hows::HaClient g_client;
bool g_setup = false;                  // running setup mode instead of the dashboard
bool g_halted = false;                 // stopped at start-up with a message on the screen: LVGL was never started
hows::FsStorage g_fs;
// STORE_PREFIX keeps a test build's files ("p.profile.a", ...) apart from the ones the panel's real build uses.
#ifdef STORE_PREFIX
hacore::PrefixStorage g_prefixed(g_fs, STORE_PREFIX);
hacore::Storage& g_store = g_prefixed;
#else
hacore::Storage& g_store = g_fs;
#endif
Profile g_profile;
uint32_t g_generation = 0;               // of the saved profile, for the start-up sequence
lv_obj_t* g_root = nullptr;
std::map<std::string, int> g_index;     // entity id -> index in the profile
std::vector<TileState> g_tiles;
int g_active = -1;                      // entity whose sheet is open, -1 for none
Capabilities g_active_caps;
bool g_have_caps = false;
ClimateView g_cview;
LightView g_lview;
MediaView g_mview;
CtlSheet g_csheet;
CtlView g_ctlview;
bool g_have_view = false;
std::string g_weather_id;               // the clock screen's weather entity, empty for none
constexpr int kMinIdleS = 30;   // a floor on panel.dim_after_s: the idle timer closes the room and sheet, and someone slow with the screen needs time
int g_bright = 204, g_dim = 12;         // backlight 0 to 255: the panel's brightness setting, and the screensaver's
bool g_dimmed = false;
bool g_time_logged = false;
uint32_t g_fseq = 0;                    // the forecast the clock screen shows

void update_weather();

// The board's RTC keeps UTC. At boot it gives the clock screen the time before Wi-Fi (the system time starts at 1970 otherwise);
// once SNTP has set the system time, the RTC is written back so the next boot starts close.
bool g_rtc_used = false, g_rtc_stored = false;
constexpr uint32_t kSetupRequest = 0x5E7A9A11u;
RTC_NOINIT_ATTR uint32_t g_setup_request;   // kSetupRequest: the next start opens the setup mode (not valid after a power cut, which is the point)
void rtc_restore() {
  if (!M5.Rtc.isEnabled()) { LOGW("live", "rtc: not present"); return; }
  const auto dt = M5.Rtc.getDateTime();
  if (dt.date.year < 2024) { LOGI("live", "rtc: not set yet"); return; }
  M5.Rtc.setSystemTimeFromRtc();
  g_rtc_used = true;
  LOGI("live", "rtc: system time from the RTC, year %d", (int)dt.date.year);
}
void rtc_store() {
  if (g_rtc_stored || sntp_get_sync_status() != SNTP_SYNC_STATUS_COMPLETED || !M5.Rtc.isEnabled()) return;
  g_rtc_stored = true;
  const time_t now = time(nullptr);
  tm u;
  gmtime_r(&now, &u);
  LOGI("live", "rtc: written after the sync (it was %s): %d", g_rtc_used ? "used at boot" : "not used", M5.Rtc.setDateTime(&u));
}

void heap(const char* tag) {
  LOGI("live", "heap %-16s internal %6u KB (min %u, largest block %u), PSRAM %u of %u KB free", tag, (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
       (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024), (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
       (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024), (unsigned)(heap_caps_get_total_size(MALLOC_CAP_SPIRAM) / 1024));
}

// ---- sheet controls -> service calls (bound to the open sheet's entity) ----------------------------------------
const std::string& active_id() { return g_profile.entities[g_active].id; }
void send_climate(const ServiceCall& c, const char* what) {
  if (g_active < 0 || c.service.empty()) return;
  const bool queued = g_client.call_service("climate", c.service, active_id(), c.data);
  LOGI("live", "cmd %s %s %s queued=%d", what, c.service.c_str(), c.data.c_str(), queued);
}
void send_light(const LightCall& c, const char* what) {
  if (g_active < 0 || c.service.empty()) return;
  const bool queued = g_client.call_service("light", c.service, active_id(), c.data);
  LOGI("live", "cmd %s %s %s queued=%d", what, c.service.c_str(), c.data.c_str(), queued);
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
  const bool queued = g_client.call_service("media_player", c.service, active_id(), c.data);
  LOGI("live", "cmd %s %s %s queued=%d", what, c.service.c_str(), c.data.c_str(), queued);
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

void c_cmd(int control, int value) {
  if (g_active < 0) return;
  const CtlCall c = ctl_cmd(g_active_caps, g_csheet, control, value);
  if (c.service.empty()) return;
  const bool queued = g_client.call_service(c.domain, c.service, active_id(), c.data);
  LOGI("live", "cmd %s %s %s queued=%d", c.domain.c_str(), c.service.c_str(), c.data.c_str(), queued);
}
const CtlHooks kCtl = {c_cmd};
bool is_ctl(Kind k) { return k == Kind::Humidifier || k == Kind::Fan || k == Kind::Vacuum; }

// ---- state -> screen --------------------------------------------------------------------------------------------
// What the thermostat's entity reports, for tuning the sheet to real equipment (HVAC protection delays show up here as setpoints that
// call for heat or cool while the action stays idle): the attribute names once, then one line each time the mode, setpoints, action or
// preset change. Values only, never the entity's id or name.
void log_climate(const EntityState& e, const Capabilities& c, const ClimateView& v) {
  static bool keys_said = false;
  if (!keys_said) {
    keys_said = true;
    std::string keys;
    for (JsonPairConst kv : e.attrs.as<JsonObjectConst>()) { if (!keys.empty()) keys += ","; keys += kv.key().c_str(); }
    LOGI("climate", "attributes: %s", keys.c_str());
  }
  static int m = -2, lo = -2, hi = -2, act = -2, mn = -2, mx = -2;
  static std::string raw, preset;
  const JsonObjectConst a = e.attrs.as<JsonObjectConst>();
  const std::string r = a["hvac_action"] | "(none)", p = a["preset_mode"] | "(none)";
  if (v.mode == m && v.lo == lo && v.hi == hi && v.action == act && v.min_t == mn && v.max_t == mx && r == raw && p == preset) return;
  m = v.mode; lo = v.lo; hi = v.hi; act = v.action; mn = v.min_t; mx = v.max_t; raw = r; preset = p;
  LOGI("climate", "state=%s mode=%d lo=%d hi=%d cur=%d action=%d hvac_action=%s preset=%s fan=%d limits=%d..%d step=%g", e.state.c_str(), v.mode, v.lo, v.hi, v.cur, v.action, r.c_str(), p.c_str(), v.fan, v.min_t, v.max_t, c.temp_step);
}

// Feed the open sheet from the store. `status` is the connection as the header shows it.
void apply_sheet(const hows::HaClient::Status& st) {
  if (g_active < 0) return;
  const ProfileEntity& pe = g_profile.entities[g_active];
  EntityState e;
  Capabilities c;
  if (g_client.read(pe.id, e, &c)) {
    if (pe.kind == Kind::Climate && climate_view(c, e.attrs.as<JsonObjectConst>(), g_cview)) { g_active_caps = c; g_have_view = true; log_climate(e, c, g_cview); }
    if (pe.kind == Kind::Light && light_view(c, e.attrs.as<JsonObjectConst>(), g_lview)) { g_active_caps = c; g_have_view = true; }
    if (is_ctl(pe.kind) && ctl_sheet(c, g_csheet) && ctl_view(c, g_csheet, e.attrs.as<JsonObjectConst>(), g_ctlview)) { g_active_caps = c; g_have_view = true; }
    if (pe.kind == Kind::Media && media_view(c, e.attrs.as<JsonObjectConst>(), g_mview)) {
      g_active_caps = c;
      g_have_view = true;
      LOGI("live", "media on=%d playing=%d volume=%d muted=%d source=%d title=%u chars, caps: vol_slider=%d vol_step=%d mute=%d power=%d sources=%u", g_mview.on, g_mview.playing,
           g_mview.volume, g_mview.muted, g_mview.source, (unsigned)g_mview.title.size(), c.volume_set, c.volume_step, c.mute, c.power, (unsigned)c.source_list.size());
    }
  }
  if (pe.kind == Kind::Climate) {
    static uint32_t failed_seen = 0;
    if (st.calls_failed != failed_seen) { failed_seen = st.calls_failed; thermo_live_rejected(st.last_reject); }
    thermo_live_status(live::status_text(st), st.live);
    if (g_have_view) thermo_live_apply(g_cview);
  } else if (is_ctl(pe.kind)) {
    const bool gone = st.live && g_have_view && !g_ctlview.available;
    ctl_live_status(gone ? "Device unavailable" : live::status_text(st), st.live && !gone);
    if (g_have_view) ctl_live_apply(g_ctlview);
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

void set_backlight(bool dim);
hacore::LinkWatch g_link_watch;   // the panel's link: one alert for an outage that lasts
void open_setup_from_alert();   // below, with the Settings code
void raise_alert(const hacore::Alert& a) {
  const BannerTone tone = a.tone == hacore::AlertTone::Coral ? kBannerCoral : a.tone == hacore::AlertTone::Amber ? kBannerAmber : kBannerMint;
  const bool setup = a.action == hacore::AlertAction::Setup;
  banner_show(a.text.c_str(), tone, a.icon, g_profile.panel.motion != "reduced", a.show_ms, setup ? "Tap to set up" : nullptr, setup ? open_setup_from_alert : nullptr);
  if (g_dimmed) set_backlight(false);   // a banner on a dimmed clock screen is no use
  LOGI("live", "alert shown");   // never the words: they carry a device's name
}

// The clock screen's lights line: lit lights out of the reachable ones.
bool g_lights_dirty = false;
void update_lights() {
  int on = 0, total = 0;
  for (size_t i = 0; i < g_profile.entities.size(); i++) {
    if (g_profile.entities[i].kind != Kind::Light || !g_tiles[i].available) continue;
    total++;
    if (g_tiles[i].on) on++;
  }
  const std::string t = hacore::lights_summary(on, total);
  clock_set_lights(t.c_str(), on > 0);
  LOGI("live", "lights: %d of %d on", on, total);
  g_lights_dirty = false;
}

void set_tile(int i, const EntityState& e) {
  const hacore::TileState before = g_tiles[i];
  g_tiles[i] = tile_state(g_profile.entities[i].kind, e.state, e.attrs.as<JsonObjectConst>());
  home_set_tile(i, g_tiles[i]);
  if (g_profile.entities[i].kind == Kind::Light) g_lights_dirty = true;
  hacore::Alert a;
  if (hacore::alert_for(g_profile.entities[i].kind, g_profile.entities[i].name, before, g_tiles[i], a)) raise_alert(a);
}

void apply(bool force) {
  static uint32_t last_version = 0;
  static bool last_live = false, last_stale = false, first = true;
  static SessionError last_err = SessionError::None;
  const hows::HaClient::Status st = g_client.status();
  const uint32_t v = g_client.version();
  static uint32_t last_failed = 0;
  const bool call_failed = st.calls_failed != last_failed;   // a refused service call has to reach the open sheet even when no entity changed
  last_failed = st.calls_failed;
  const bool status_changed = st.live != last_live || st.stale != last_stale || st.error != last_err || call_failed;
  if (!force && v == last_version && !status_changed) return;
  last_version = v;
  if (status_changed || first) {
    last_live = st.live; last_stale = st.stale; last_err = st.error;
    LOGI("live", "status live=%d stale=%d", st.live, st.stale);
  }
  std::vector<std::string> ids = g_client.take_changes();
  if (first && v != 0) {   // the first snapshot: take every entity, not only what the change set names
    ids.clear();
    for (const ProfileEntity& pe : g_profile.entities) ids.push_back(pe.id);
    first = false;
    update_weather();
  }
  bool sheet_hit = false;
  for (const std::string& id : ids) {
    if (id == g_weather_id) update_weather();
    auto it = g_index.find(id);
    if (it == g_index.end()) continue;
    EntityState e;
    if (!g_client.read(id, e)) continue;
    set_tile(it->second, e);
    if (it->second == g_active) sheet_hit = true;
  }
  if (g_lights_dirty) update_lights();
  if (sheet_hit || status_changed) apply_sheet(st);
  if (!ids.empty()) LOGI("live", "applied %u changes, live=%d", (unsigned)ids.size(), st.live);
}

// ---- ribbon: Home Assistant, Wi-Fi and battery ---------------------------------------------------------------------------
HomeLink read_link() {
  const hows::HaClient::Status st = g_client.status();
  HomeLink l;
  l.wifi_up = WiFi.status() == WL_CONNECTED;
  l.rssi = l.wifi_up ? WiFi.RSSI() : 0;
  l.ha = st.live ? HomeLink::Ok : st.error == SessionError::AuthInvalid ? HomeLink::Rejected : st.stale ? HomeLink::Reconnecting : HomeLink::Connecting;
  const int pct = M5.Power.getBatteryLevel();   // 0 to 100; negative when the board cannot say
  l.battery = pct >= 0 && pct <= 100 ? pct : -1;
  l.charging = M5.Power.isCharging();
  l.dim_after_s = std::max(kMinIdleS, g_profile.panel.dim_after_s);
  return l;
}
void push_link() {
  static uint32_t last = 0;
  static bool logged = false;
  if (millis() - last < 1000) return;
  last = millis();
  const HomeLink l = read_link();
  home_link(l);
  hacore::Alert a;
  if (g_link_watch.update(millis(), l.wifi_up, l.ha == HomeLink::Ok, l.ha == HomeLink::Rejected, a)) raise_alert(a);
  if (!logged) { logged = true; LOGI("live", "ribbon: ha=%d wifi=%d rssi=%d battery=%d charging=%d", (int)l.ha, l.wifi_up, l.rssi, l.battery, l.charging); }
}

// ---- clock screen: weather, idle and wake ------------------------------------------------------------------------------------
void update_weather() {
  if (g_weather_id.empty()) { clock_set_weather_missing(); return; }
  EntityState e;
  if (!g_client.read(g_weather_id, e)) return;
  const WeatherView w = weather_view(e.state, e.attrs.as<JsonObjectConst>());
  clock_set_weather(w);
  Forecast f;
  if (g_client.forecast(f)) { clock_set_forecast(true, f.high, f.has_low, f.low, w.unit); g_fseq = f.seq; }
  else clock_set_forecast(false, 0, false, 0, 0);
  LOGI("live", "forecast valid=%d high=%d low=%d", f.valid, f.high, f.has_low ? f.low : -999);
  LOGI("live", "weather available=%d icon=%s temp=%d unit=%c humidity=%d", w.available, w.icon.c_str(), w.temp, w.unit ? w.unit : '-', w.humidity);
}

void set_backlight(bool dim) {
  g_dimmed = dim;
  M5.Display.setBrightness(dim ? g_dim : g_bright);
}
void on_wake() {   // a touch hid the clock screen
  set_backlight(false);
  LOGI("live", "wake");
}
// Idle: put the home screen back to its top (a room modal or a sheet left open is closed), show the clock and dim.
void go_idle() {
  home_close_room();
  live_sheet_close();
  home_close_settings();   // saves the settings
  home_close_status();
  clock_show();
  set_backlight(true);
  LOGI("live", "idle: clock screen");
}
void idle_check() {
  if (banner_visible()) return;   // the banner has its seven seconds
  const uint32_t limit = (uint32_t)std::max(kMinIdleS, g_profile.panel.dim_after_s) * 1000u;
  const uint32_t idle = lv_display_get_inactive_time(nullptr);
  if (!clock_visible() && idle >= limit) go_idle();
  else if (clock_visible() && !g_dimmed && idle >= limit) { set_backlight(true); LOGI("live", "idle: dim"); }
}

// ---- tiles -> actions ---------------------------------------------------------------------------------------------
void on_sheet_closed() {
  LOGI("live", "sheet closed");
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
  LOGI("live", "open sheet kind=%s", kind_name(pe.kind));
  if (pe.kind == Kind::Climate) thermo_live_show(g_root, pe.name.c_str(), kThermo, false);
  else if (pe.kind == Kind::Media) media_live_show(g_root, pe.name.c_str(), c, kMedia, false);
  else if (is_ctl(pe.kind)) { ctl_sheet(c, g_csheet); ctl_live_show(g_root, pe.name.c_str(), c, kCtl, false); }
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
  const bool queued = g_client.call_service(t.domain, t.service, pe.id);
  LOGI("live", "tap kind=%s -> %s.%s queued=%d", kind_name(pe.kind), t.domain.c_str(), t.service.c_str(), queued);
}
void on_more(int i) { open_sheet(i); }
// The quick switch on a room card: one lamp or plug on or off. A debug build with -DPOWER_DEMO changes only what the panel shows and sends nothing.
bool on_power(int i, bool on) {
  const ProfileEntity& pe = g_profile.entities[i];
#ifdef POWER_DEMO
  g_tiles[i].on = on;
  home_set_tile(i, g_tiles[i]);
  LOGI("live", "power demo kind=%s -> %s (nothing sent)", kind_name(pe.kind), on ? "on" : "off");
  return true;
#else
  const TileTap t = tile_tap(pe.kind, pe.id, !on);   // the tap that turns it the other way round from now
  const bool queued = !t.service.empty() && g_client.call_service(t.domain, t.service, pe.id);
  LOGI("live", "power kind=%s -> %s.%s queued=%d", kind_name(pe.kind), t.domain.c_str(), t.service.c_str(), queued);
  return queued;
#endif
}

// ---- settings ---------------------------------------------------------------------------------------------------
void set_backlight(bool dim);
void settings_changed(const HomeSettings& s) {
#ifndef PANEL_START   // a build that forces the start screen must not save the forced value
  g_profile.panel.start = s.start_clock ? "clock" : "home";
#endif
  g_profile.panel.dim_after_s = s.dim_after_s;
  g_profile.panel.brightness = s.brightness;
  g_profile.panel.motion = s.reduced_motion ? "reduced" : "full";
  g_bright = s.brightness * 255 / 100;
  if (!g_dimmed) M5.Display.setBrightness(g_bright);   // the slider shows the change as it moves
}
void settings_closed() {
  StoreInfo saved;
  const bool ok = profile_save(g_store, g_profile, &saved);
  if (ok) g_generation = saved.generation;   // the saved copy is the newest: a later list (Devices) is made from this one
  LOGI("live", "settings saved: %d (start=%s dim=%d s brightness=%d%% motion=%s)", ok, g_profile.panel.start.c_str(), g_profile.panel.dim_after_s, g_profile.panel.brightness, g_profile.panel.motion.c_str());
}
// Set up again, from the Settings sheet: the setup mode draws with M5GFX and cannot run beside LVGL, so the panel restarts into it. The request
// lives in RAM that survives a restart and not a power cut: unplugging the panel is always a way back to normal.
// "Set up from a computer": the switch in Settings. The PIN lives in the server's rules and is shown only on the panel's own screen.
bool on_lan_set(bool on) {
  if (!on) { live::lan::stop(); return true; }
  return !live::lan::start(g_store).empty();
}
bool on_lan_get(LanInfo& i) {
  i.on = live::lan::on();
  snprintf(i.pin, sizeof i.pin, "%s", live::lan::pin().c_str());
  snprintf(i.address, sizeof i.address, "%s", WiFi.localIP().toString().c_str());
  snprintf(i.host, sizeof i.host, "%s", live::lan::host().c_str());
  i.seconds_left = (int)live::lan::seconds_left();
  i.editing = live::lan::editing();
  return true;
}
void on_setup_again() {
  settings_closed();   // what was changed in this sheet is saved first
  LOGI("live", "set up again requested from Settings: restarting into the setup mode");
  g_setup_request = kSetupRequest;
  delay(200);
  ESP.restart();
}
// "Erase everything" (Settings > Setup), after its confirmation: deletes the saved details and layout, then restarts, and the empty panel opens its
// setup mode by itself. Returns only when something could not be deleted. Home Assistant is not touched.
bool on_erase() {
#ifdef ERASE_SHOT
  LOGI("live", "erase requested (debug build: nothing is erased)");
  return false;
#else
  live::lan::stop();
  const bool all = hacore::erase_all(g_store);
  LOGI("live", "erase everything: %s", all ? "done, restarting" : "FAILED, something is still saved");
  if (!all) return false;
  g_setup_request = 0;
  delay(300);
  ESP.restart();
  return true;
#endif
}
// "Save and restart" on the Devices tab: hides or shows devices on the saved layout and restarts to rebuild the home screen. Returns only on a refusal:
// 1 the saved layout is not the one the list was made from, 2 nothing would be shown, 3 it could not be saved.
int on_devices(const std::vector<std::string>& hidden) {
#ifdef DEVICES_SHOT
  (void)hidden;
  LOGI("live", "devices save requested (debug build: nothing is saved)");
  return 3;
#else
  uint32_t gen = 0;
  const VisResult r = save_visibility(g_store, g_profile, g_generation, hidden, &gen);
  LOGI("live", "devices: %d hidden, result %d", (int)hidden.size(), (int)r);
  if (r == VisResult::Ok) {
    g_generation = gen;
    live::lan::stop();
    delay(300);
    ESP.restart();
    return 0;
  }
  return r == VisResult::Stale || r == VisResult::NoProfile || r == VisResult::TooNew ? 1 : r == VisResult::NothingShown ? 2 : 3;
#endif
}
// The About tab's lines. The panel's own address and network name are shown on its own screen only, as the status card does.
void on_about(AboutInfo& a) {
  auto put = [&](int i, int tone, const char* main, const char* side) {
    snprintf(a.row[i].main, sizeof a.row[i].main, "%s", main);
    snprintf(a.row[i].side, sizeof a.row[i].side, "%s", side);
    a.row[i].tone = tone;
  };
  char b[96];
  snprintf(b, sizeof b, "%s %s", brand::kProduct, brand::kVersion);
  put(0, 0, b, "");
  snprintf(b, sizeof b, "%s%s", BUILD_REV, BUILD_DIRTY ? "  ·  local changes" : "");
  put(1, 0, b, BUILD_DATE);
  put(2, 0, g_profile.panel.name.c_str(), "");
  const bool wifi = WiFi.status() == WL_CONNECTED;
  put(3, wifi ? 0 : 3, wifi ? WiFi.localIP().toString().c_str() : "Not connected", "");
  if (wifi) { snprintf(b, sizeof b, "%d dBm", (int)WiFi.RSSI()); put(4, 1, WiFi.SSID().c_str(), b); }
  else put(4, 3, "Not connected", "");
  const hows::HaClient::Status st = g_client.status();
  std::string host = live::creds().url;
  const size_t sch = host.find("://");
  if (sch != std::string::npos) host.erase(0, sch + 3);
  while (!host.empty() && host.back() == '/') host.pop_back();
  const bool refused = st.error == SessionError::AuthInvalid;
  put(5, st.live ? 1 : refused ? 3 : 2, st.live ? "Connected" : refused ? "Sign-in refused" : st.stale ? "Reconnecting" : "Connecting", host.c_str());
  const uint32_t heap_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  const uint32_t ps_used = heap_caps_get_total_size(MALLOC_CAP_SPIRAM) - heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  char m[48];
  snprintf(m, sizeof m, "%u KB free", (unsigned)(heap_free / 1024));
  snprintf(b, sizeof b, "PSRAM %.1f MB used", ps_used / 1048576.0);
  put(6, 0, m, b);
  snprintf(a.licence, sizeof a.licence, "%s, free software", brand::kLicence);
  snprintf(a.expansion, sizeof a.expansion, "%s", brand::kExpansion);
}
// The start-up sequence behind seven taps on the About tab's Version row. Every reading is live; the core load of the spec is left out, nothing
// measures it here.
void egg_row(EggInfo& e, const char* name, const char* value) {
  if (e.nrows >= 9) return;
  snprintf(e.rows[e.nrows].name, sizeof e.rows[0].name, "%s", name);
  snprintf(e.rows[e.nrows].value, sizeof e.rows[0].value, "%s", value);
  e.nrows++;
}
void egg_bar(EggInfo& e, const char* name, const char* value, int pct) {
  if (e.nbars >= 4) return;
  snprintf(e.bars[e.nbars].name, sizeof e.bars[0].name, "%s", name);
  snprintf(e.bars[e.nbars].value, sizeof e.bars[0].value, "%s", value);
  e.bars[e.nbars].pct = pct;
  e.nbars++;
}
#ifdef BOOT_ART   // the start-up screen's picture, when this machine has it (include/../live/boot_art.h, not in git)
void egg_art(EggArt& a) {
  a.w = live::boot_art::kW;
  a.h = live::boot_art::kH;
  a.rle = live::boot_art::kRle;
  a.rle_len = sizeof(live::boot_art::kRle);
  for (int i = 0; i < 3; i++) a.tint[i] = live::boot::kArtTint[i];
  a.peak_pct = live::boot::kArtPeak;
}
#endif
void on_egg(EggInfo& e) {
#ifdef BOOT_ART
  egg_art(e.art);
#endif
  snprintf(e.title, sizeof e.title, "%s   /   SYSTEM CHECK", brand::kOs);
  snprintf(e.version, sizeof e.version, "v%s", brand::kVersion);
  snprintf(e.initials, sizeof e.initials, "%s", brand::kInitials);
  for (int i = 0; i < 6; i++) snprintf(e.words[i], sizeof e.words[0], "%s", brand::kWords[i]);
  snprintf(e.expansion, sizeof e.expansion, "%s", brand::kExpansion);
  char b[24];
  const uint32_t ps_all = heap_caps_get_total_size(MALLOC_CAP_SPIRAM), ps_used = ps_all - heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  const uint32_t in_all = heap_caps_get_total_size(MALLOC_CAP_INTERNAL), in_used = in_all - heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  const bool wifi = WiFi.status() == WL_CONNECTED;
  const hows::HaClient::Status st = g_client.status();
  snprintf(b, sizeof b, "%u MHZ", (unsigned)ESP.getCpuFreqMHz());
  egg_row(e, "CPU", b);
  snprintf(b, sizeof b, "%u MB", (unsigned)((ps_all + 524288) / 1048576));
  egg_row(e, "PSRAM", b);
  egg_row(e, "DISPLAY", "1280x720");
#ifdef FAST_FLUSH
  egg_row(e, "PPA", ff_ppa_active() ? "ON" : "CPU COPY");
#else
  egg_row(e, "PPA", "OFF");
#endif
  egg_row(e, "RADIO 2.4 GHZ", wifi ? "READY" : "NO LINK");
  snprintf(b, sizeof b, "GEN %u", (unsigned)g_generation);
  egg_row(e, "PROFILE", b);
  egg_row(e, "HOME ASSISTANT", st.live ? "ONLINE" : "OFFLINE");
  snprintf(b, sizeof b, "%u", (unsigned)g_profile.entities.size());
  egg_row(e, "ENTITIES", b);
  snprintf(b, sizeof b, "%d", home_rooms());
  egg_row(e, "ROOMS", b);
  snprintf(b, sizeof b, "%u KB", (unsigned)(in_used / 1024));
  egg_bar(e, "HEAP", b, in_all ? (int)(100ull * in_used / in_all) : 0);
  snprintf(b, sizeof b, "%.1f MB", ps_used / 1048576.0);
  egg_bar(e, "PSRAM", b, ps_all ? (int)(100ull * ps_used / ps_all) : 0);
  const int rssi = wifi ? WiFi.RSSI() : -100;
  if (wifi) snprintf(b, sizeof b, "%d DBM", rssi); else snprintf(b, sizeof b, "NONE");
  egg_bar(e, "LINK", b, wifi ? std::clamp(2 * (rssi + 100), 4, 100) : 3);
  const FrameStats& f = lv_port_stats();
  const double ms = f.frames ? f.refresh_us / 1000.0 / f.frames : 0.0;   // a redraw's average, over the time since the last reset
  snprintf(b, sizeof b, "%.1f MS", ms);
  egg_bar(e, "RENDER", b, std::clamp((int)(100.0 * ms / 33.0), 0, 100));   // of a 30 fps frame
}
void on_ambient() { go_idle(); }   // by hand, as when the dim timer runs out
void on_settings() {
  HomeSettings now;
  now.start_clock = g_profile.panel.start == "clock";
  now.dim_after_s = g_profile.panel.dim_after_s;
  now.brightness = g_profile.panel.brightness;
  now.reduced_motion = g_profile.panel.motion == "reduced";
  home_open_settings(now, SettingsHooks{settings_changed, settings_closed, on_lan_set, on_lan_get, on_setup_again, on_about, on_egg, on_erase, on_devices});
}
// A tap on the "sign-in refused" banner: Settings, on the Setup tab, where Set up again is. The clock screen, a room and a sheet are put away first.
void open_setup_from_alert() {
  if (clock_visible()) { clock_hide(); set_backlight(false); }
  home_close_room();
  live_sheet_close();
  on_settings();
  home_settings_tab(1);
}
const HomeHooks kHome = {on_tap, on_more, on_settings, on_ambient, on_power};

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
        LOGI("live", "media %u: state=%s volume=%d raw_is_number=%d muted=%d vol_slider=%d vol_step=%d", (unsigned)i, c.state.c_str(), mv.volume, raw.is<double>(), mv.muted, c.volume_set, c.volume_step);
      }
    }
 heap("selftest start"); LOGI("live", "selftest: %d rooms, %u tiles known, %d objects", chips, (unsigned)g_tiles.size(), ui_count(lv_screen_active())); }
  if (step < 2 * chips) {   // open each room, then close it
    if (step % 2 == 0) {
      home_open_room(step / 2);
      LOGI("live", "selftest: room %d open, objects on screen %d", step / 2, ui_count(lv_screen_active()));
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
  const int round = s / 24, phase = s % 24;   // per round: a lamp, thermostat, media player, humidifier, purifier and vacuum, each opened and closed
  if (round >= 3) {
    // The worst case for memory: a sheet is open (about 28 KB) when the connection drops and has to be rebuilt.
    int& w = g_wifi_stage;
    static uint32_t w_at = 0;
    // Edits that send nothing, on the lamp and then a media player: one that HA never shows (the hold ends in a verdict) and
    // one that it shows (an echo). This is the bookkeeping the lamp, media and control sheets share.
    static int e = 0;
    if (e < 8) {
      const bool lamp = e < 4;
      int k = lamp ? first_of(Kind::Light, true) : -1;
      for (size_t i = 0; !lamp && i < g_profile.entities.size(); i++) {   // a media player that is on and has a volume slider
        EntityState es; Capabilities cs;
        if (g_profile.entities[i].kind == Kind::Media && g_client.read(g_profile.entities[i].id, es, &cs) && cs.volume_set && cs.state != "off" && cs.state != "unavailable") { k = (int)i; break; }
      }
      const int step_e = e % 4;
      e++;
      if (k < 0) { e = lamp ? 4 : 8; t_next = millis() + 200; return; }
      if (step_e == 0) { home_open_room(home_room_of(k)); open_sheet(k); t_next = millis() + 3000; return; }
      if (step_e == 1) {
        const bool ok = lamp ? lamp_live_simulate(0) : media_live_simulate(0);
        LOGI("live", "selftest: %s edit that HA will not show: %d", lamp ? "lamp" : "media", ok);
        t_next = millis() + (ok ? 8000 : 500);
        return;
      }
      if (step_e == 2) {
        const bool ok = lamp ? lamp_live_simulate(1) : media_live_simulate(1);
        LOGI("live", "selftest: %s edit that HA shows: %d", lamp ? "lamp" : "media", ok);
        t_next = millis() + 1500;
        return;
      }
      live_sheet_close(); home_close_room(); heap("edit sheet closed"); t_next = millis() + 1500;
      return;
    }
    const int idx = first_of(Kind::Light, true);
    if (w == 0 && idx >= 0) { home_open_room(home_room_of(idx)); open_sheet(idx); LOGI("live", "selftest: Wi-Fi off for 10 s with a sheet open"); w_at = millis() + 4000; w = 1; t_next = w_at; return; }
    if (w == 1) { heap("before wifi off"); WiFi.disconnect(false); w_at = millis(); w = 2; t_next = millis() + 10000; return; }
    if (w == 2) { heap("wifi off"); WiFi.begin(live::creds().ssid.c_str(), live::creds().pass.c_str()); w = 3; t_next = millis() + 100; return; }
    if (w == 3) {
      if (!g_client.status().live) { t_next = millis() + 200; return; }
      LOGI("live", "selftest: live again %u ms after Wi-Fi was restored", (unsigned)(millis() - w_at - 10000));
      heap("recovered"); live_sheet_close(); home_close_room(); w = 4; t_next = millis() + 2000; return;
    }
    if (w == 4) {   // the clock screen: up and down three times, as idle and a touch would do it
      static int c = 0;
      if (c < 6) {
        if (c % 2 == 0) {
          go_idle();
          LOGI("live", "selftest: clock up, time valid %d, objects on top layer %d", clock_time_valid(), ui_count(lv_layer_top()));
          heap("clock up");
        } else {
          clock_hide();
          on_wake();
          heap("clock hidden");
        }
        c++;
        t_next = millis() + 3000;
        return;
      }
      static int d = 0;   // then the status card, three times
      if (d < 6) {
        if (d % 2 == 0) { home_open_status(); on_settings(); heap("settings open"); } else { home_close_settings(); home_close_status(); heap("settings closed"); }
        d++;
        t_next = millis() + 2500;
        return;
      }
      LOGI("live", "selftest: done");
      heap("selftest done");
      w = 5;
    }
    t_next = millis() + 60000;
    return;
  }
  static const Kind kOrder[6] = {Kind::Light, Kind::Climate, Kind::Media, Kind::Humidifier, Kind::Fan, Kind::Vacuum};
  const Kind want = kOrder[phase / 4];
  const int idx = first_of(want, want == Kind::Light);
  if (idx < 0) { LOGI("live", "selftest: no %s to open", kind_name(want)); step += 4; return; }
  const bool over_room = round == 1;   // the second round opens the sheet over its room's modal
  if (phase % 4 == 0) { if (over_room) home_open_room(home_room_of(idx)); open_sheet(idx); }
  if (phase % 4 == 2) live_sheet_close();
  if (phase % 4 == 3 && over_room) home_close_room();
  step++;
  t_next = millis() + (phase % 4 == 0 ? 3500 : 1500);
}
#endif

}  // namespace

// ---- start-up: the splash (live/boot_screen.h) and the stages that need it ----
namespace {

bool wifi_joined() { return WiFi.status() == WL_CONNECTED; }

// Joins the saved network. Blocks until it is up, or returns false when the person chose "Set up again".
bool boot_join_wifi() {
  using namespace live::boot;
  const std::string ssid = live::creds().ssid;
  const uint32_t t0 = millis();
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  set(Row::Wifi, State::Working, "JOINING", "WI-FI " + cut(upper(ssid), 9));
  status("JOINING WI-FI", kCyan, "");
  WiFi.begin(ssid.c_str(), live::creds().pass.empty() ? nullptr : live::creds().pass.c_str());
  for (;;) {
    const uint32_t t = millis();
    while (!wifi_joined() && millis() - t < 15000) { M5.update(); pump(); delay(20); }
    if (wifi_joined()) break;
    LOGW("boot", "wifi: not joined");
    set(Row::Wifi, State::Failed, "NOT JOINED");
    status("WI-FI NOT JOINED", kBad, "TRYING AGAIN");
    if (wait_card(Card::WifiDown, ssid, wifi_joined) == Action::SetUp) return false;
    if (wifi_joined()) break;
    set(Row::Wifi, State::Working, "JOINING");
    status("JOINING WI-FI", kCyan, "");
    WiFi.disconnect();
    delay(100);
    WiFi.begin(ssid.c_str(), live::creds().pass.empty() ? nullptr : live::creds().pass.c_str());
  }
  LOGI("boot", "wifi up in %u ms", (unsigned)(millis() - t0));
  char rssi[16];
  snprintf(rssi, sizeof rssi, "%d DBM", WiFi.RSSI());
  set(Row::Wifi, State::Ok, rssi);
  set_link(true, WiFi.RSSI());
  return true;
}

// "Scan new token" on the refused-token card: reads the QR code Home Assistant shows for a new token, asks Home Assistant to accept it, saves
// only the token (Wi-Fi, address and layout stay) and restarts. It never returns: the camera takes over the internal I2C bus (no touch afterwards)
// and the camera driver cannot be shut down, so every way out is a restart, after the outcome has been on the screen long enough to read.
[[noreturn]] void scan_new_token(const hacore::HaUrl& u, bool parsed) {
  using namespace live;
  auto leave = [](uint32_t ms) { delay(ms); WiFi.setAutoReconnect(false); ESP.restart(); };
  boot::end();   // the start-up screen's animation stops; the scan screens draw on their own
  if (!scan::intro()) leave(0);   // "Back": touch still works up to here; the restart brings the start-up card back
  std::string token;
  using scan::Icon;
  switch (scan::run(token, 45000)) {
    case scan::Outcome::Cancelled:
      leave(0);
    case scan::Outcome::NoCamera:
      scan::show(boot::kBad, Icon::X, "The camera didn't start.", "Restart is automatic. Try again, or choose Set up again.", "FTTT", 6000);
      leave(0);
    case scan::Outcome::TimedOut:
      scan::show(boot::kWarn, Icon::Bang, "No code read in 45 seconds.", "Try again, or choose Set up again.", "FTTT", 6000);
      leave(0);
    case scan::Outcome::Token:
      break;
  }
  scan::show(boot::kCyan, Icon::Spin, "Checking with Home Assistant", "The token is tried before it is saved.", "DDAT", 0);
  hacore::Registry reg;
  hows::FetchResult r;
  if (parsed) r = hows::fetch_registries(u, token, reg, nullptr, false, [] { boot::pump(); scan::spin(); });
  else r.error = hacore::HaTestError::Unreachable;
  LOGI("scan", "home assistant: error=%d step=%d %u ms", (int)r.error, r.failed_step, (unsigned)r.ms);
  if (r.error == hacore::HaTestError::BadToken) {
    scan::show(boot::kBad, Icon::X, "Home Assistant refused this token.", "Create a new long-lived token and scan it.", "DDFT", 8000);
    leave(0);
  }
  if (r.error != hacore::HaTestError::None) {
    scan::show(boot::kWarn, Icon::Bang, "No answer from Home Assistant.", "The token wasn't saved. Check it's running, then try again.", "DDFT", 8000);
    leave(0);
  }
  const hacore::TokenSave saved = hacore::replace_token(g_store, token);
  LOGI("scan", "save: %d", (int)saved);
  if (saved == hacore::TokenSave::Ok) {
    scan::show(boot::kOk, Icon::Check, "Token saved. Restarting.", "Your layout, Wi-Fi and address are kept.", "DDDD", 3000);
    leave(0);
  }
  scan::show(boot::kBad, Icon::X, "Couldn't save the token.", saved == hacore::TokenSave::SaveFailed ? "The old one is still there. Try again." : "The saved settings can't take it. Choose Set up again.", "DDDF", 8000);
  leave(0);
}

// Signs in to Home Assistant (nothing more is read here). Blocks until it answers, or returns false when the person chose "Set up again".
bool boot_check_ha() {
  using namespace live::boot;
  using hacore::HaTestError;
  hacore::HaUrl u;
  const bool parsed = hacore::parse_ha_url(live::creds().url, u) && !u.tls;
  const std::string name = parsed ? u.host : live::creds().url;
  set(Row::HomeAssistant, State::Working, "CONNECTING");
  status("CONNECTING TO HOME ASSISTANT", kCyan, "");
  for (;;) {
    hacore::Registry reg;
    hows::FetchResult r;
    if (parsed) r = hows::fetch_registries(u, live::creds().token, reg, nullptr, false, pump);
    else r.error = HaTestError::Unreachable;
    LOGI("boot", "home assistant: error=%d step=%d %u ms", (int)r.error, r.failed_step, (unsigned)r.ms);
    if (r.error == HaTestError::None) {
      set(Row::HomeAssistant, State::Ok, r.version.empty() ? "SIGNED IN" : cut(r.version, 10));
      return true;
    }
    if (r.error == HaTestError::BadToken) {
      set(Row::HomeAssistant, State::Failed, "REFUSED");
      status("TOKEN REFUSED", kBad, "NEEDS A NEW TOKEN");
#ifdef SCAN_AUTOSTART   // debug: go straight to the scan screen, as if "Scan new token" had been touched
      scan_new_token(u, parsed);
#endif
      if (wait_card(Card::TokenRefused, name) == Action::Scan) scan_new_token(u, parsed);   // never returns
      return false;   // Set up again
    }
    set(Row::HomeAssistant, State::Failed, "NO ANSWER");
    status("HOME ASSISTANT: NO ANSWER", kWarn, "TRYING AGAIN");
    if (wait_card(Card::HaDown, name) == Action::SetUp) return false;
    set(Row::HomeAssistant, State::Working, "CONNECTING");
    status("CONNECTING TO HOME ASSISTANT", kCyan, "");
  }
}

}  // namespace

void setup() {
  heap_ledger_begin();   // first, so the boot is in the table (a no-op unless -DHEAP_LEDGER)
  applog::begin();
  delay(1500);
  LOGI("live", "boot (home)");
  auto cfg = M5.config();
  M5.begin(cfg);
  M5.Display.setRotation(1);
  M5.Display.setBrightness(180);
  heap("boot");
  rtc_restore();

  namespace boot = live::boot;
  boot::begin();
  boot::set(boot::Row::Display, boot::State::Ok, "OK");
  boot::set(boot::Row::Storage, boot::State::Working, "MOUNTING");
  const bool mounted = g_fs.begin();
#ifdef ERASE_SHOT   // debug build only: FsStorage::remove on a scratch file (the panel's own files are not touched)
  if (mounted) {
    std::string back;
    const bool w = g_fs.write("zz.scratch", "x"), r1 = g_fs.read("zz.scratch", back), d1 = g_fs.remove("zz.scratch"), r2 = g_fs.read("zz.scratch", back), d2 = g_fs.remove("zz.scratch");
    LOGI("live", "fs remove check: wrote=%d read=%d removed=%d still_there=%d removed_again=%d -> %s", w, r1, d1, r2, d2, (w && r1 && d1 && !r2 && d2) ? "PASS" : "FAIL");
  }
#endif
  boot::set(boot::Row::Storage, mounted ? boot::State::Ok : boot::State::Failed, mounted ? "OK" : "FAILED");
  boot::set(boot::Row::Settings, boot::State::Working, "READING");
#ifndef DEV_SECRETS
  {   // The Wi-Fi and Home Assistant details come from the flash. A panel that has none is a new one: setup mode, until a phone has saved them.
    DeviceConfig cfg;
    const LoadStatus cs = mounted ? config_load(g_store, cfg) : LoadStatus::Missing;
    LOGI("live", "device configuration: load=%d", (int)cs);
    if (cs == LoadStatus::TooNew) {
      LOGW("live", "the saved configuration is from newer firmware: leaving it alone");
      boot::end();
      M5.Display.fillScreen(0x0D1017u);
      M5.Display.setTextColor(0xEEF1F6u);
      M5.Display.setTextSize(3);
      M5.Display.drawString("The saved settings are from newer firmware", 40, 40);
      g_halted = true;
      return;
    }
    if (cs != LoadStatus::Ok || !config_complete(cfg)) {
      LOGW("live", "no Wi-Fi and Home Assistant details: setup mode");
      boot::set(boot::Row::Settings, boot::State::Failed, "NOT FOUND");
      for (auto r : {boot::Row::Radio, boot::Row::Wifi, boot::Row::HomeAssistant, boot::Row::Profile, boot::Row::Devices}) boot::set(r, boot::State::Waiting);
      boot::status("NEW PANEL", boot::kWarn, "OPENING SETUP");
      delay(1500);
      boot::end();
      g_setup = live::setup_mode::begin(g_store);
      g_halted = !g_setup;
      return;   // loop() runs the setup mode until a commit restarts the panel
    }
    live::creds() = {cfg.wifi_ssid, cfg.wifi_pass, cfg.ha_url, cfg.ha_token};
    boot::set(boot::Row::Settings, boot::State::Ok, "OK");
  }
#ifdef BOOT_FAKE   // debug: make one stage fail, without touching what is saved. 1 wrong network, 2 no Home Assistant at the address, 3 a token it refuses, 4 a wrong Wi-Fi password.
  if (BOOT_FAKE == 1) live::creds().ssid = "No-Such-Network";
  if (BOOT_FAKE == 2) live::creds().url = "192.0.2.1:8123";
  if (BOOT_FAKE == 3) live::creds().token = "not-a-real-token";
  if (BOOT_FAKE == 4) live::creds().pass += "x";   // the real network, a wrong password
#endif
#else
  boot::set(boot::Row::Settings, boot::State::Ok, "DEV");
#endif
  // A failure card's "Set up again" opens the setup mode; the saved settings stay until a new commit replaces them.
  auto set_up_again = [] {
    LOGI("boot", "set up again chosen");
    boot::end();
    WiFi.setAutoReconnect(false);   // the setup mode brings its own radio state; the saved network is not to be rejoined behind it
    WiFi.disconnect(false);
    g_setup = live::setup_mode::begin(g_store);
    g_halted = !g_setup;
  };
  if (const bool asked = g_setup_request == kSetupRequest; (g_setup_request = 0, asked)) {   // chosen in Settings: Set up again
    for (auto r : {boot::Row::Radio, boot::Row::Wifi, boot::Row::HomeAssistant, boot::Row::Profile, boot::Row::Devices}) boot::set(r, boot::State::Waiting);
    boot::status("OPENING SETUP", boot::kCyan, "AS YOU ASKED");
    delay(1200);
    set_up_again();
    return;
  }
  boot::set(boot::Row::Radio, boot::State::Working, "STARTING");
  WiFi.mode(WIFI_STA);
  boot::set(boot::Row::Radio, boot::State::Ok, "READY");
  if (!boot_join_wifi()) { set_up_again(); return; }
  configTzTime(TZ_POSIX, "pool.ntp.org", "time.nist.gov");   // the clock screen; the sync arrives a second or two after Wi-Fi
  if (!boot_check_ha()) { set_up_again(); return; }
  boot::set(boot::Row::Profile, boot::State::Working, "READING");
  StoreInfo info;
  LoadStatus ls = mounted ? profile_load(g_store, g_profile, &info) : LoadStatus::Missing;
  LOGI("live", "storage mounted=%d load=%d generation=%u", mounted, (int)ls, (unsigned)info.generation);
  g_generation = info.generation;
#ifdef REPROVISION   // one-off: build from Home Assistant even when a profile is saved (for example a leftover from env:storetest)
  if (ls == LoadStatus::Ok) { LOGW("live", "REPROVISION: ignoring the saved profile"); ls = LoadStatus::Missing; g_profile = Profile{}; }
#endif
  if (ls == LoadStatus::Missing || ls == LoadStatus::Corrupt) {
    boot::set(boot::Row::Profile, boot::State::Working, "BUILDING");
    uint32_t tries = 0;
    while (!live::provision(g_profile) && ++tries < 5) { boot::pump(); delay(2000); }
    if (g_profile.entities.empty()) {
      LOGE("live", "FAIL could not build a profile");
      boot::set(boot::Row::Profile, boot::State::Failed, "FAILED");
      boot::status("COULD NOT BUILD A PROFILE", boot::kBad, "RESTART TO TRY AGAIN");
      g_halted = true;   // LVGL is not up: the loop must not run
      return;
    }
    StoreInfo saved;
    const bool stored = mounted && profile_save(g_store, g_profile, &saved);
    LOGI("live", "profile save: %d (%u entities)", stored, (unsigned)g_profile.entities.size());
  } else if (ls == LoadStatus::TooNew) {
    LOGW("live", "profile is from newer firmware: using it, not overwriting");
  }
  boot::set(boot::Row::Profile, boot::State::Ok, ls == LoadStatus::Ok || ls == LoadStatus::TooNew ? "GEN " + std::to_string(info.generation) : "BUILT");
  // A profile saved before the clock screen existed has no weather entity: look for one now and save it.
  if (g_profile.panel.weather.empty() && ls != LoadStatus::TooNew) {
    std::string id;
    if (live::find_entity(id, [](const Capabilities& c) { return c.entity_id.rfind("weather.", 0) == 0 && c.state != "unavailable"; })) {
      g_profile.panel.weather = id;
      StoreInfo saved;
      const bool stored = mounted && profile_save(g_store, g_profile, &saved);
      LOGI("live", "weather entity found; profile save: %d", stored);
    } else {
      LOGI("live", "no weather entity");
    }
  }
#ifdef PANEL_START
  g_profile.panel.start = PANEL_START;   // testing: start on this screen whatever the profile says
#endif
  g_weather_id = g_profile.panel.weather;
  g_bright = std::clamp(g_profile.panel.brightness, 1, 100) * 255 / 100;
  M5.Display.setBrightness(g_bright);
  heap("profile ready");
  {
    std::string rooms = std::to_string(g_profile.rooms.size()), items = std::to_string(g_profile.entities.size());
    boot::set(boot::Row::Devices, boot::State::Ok, items + " / " + rooms, "DEVICES / ROOMS");
  }
  boot::status("SYSTEM READY", boot::kOk, "OPENING HOME SCREEN");
  boot::wait_animation(500);   // the letters have a timeline of their own; the screen is not left before they are all there
  boot::end();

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
  if (!g_weather_id.empty()) ids.push_back(g_weather_id);   // subscribed like the tiles' entities, but not one of them
  home_show(g_root, g_profile, kHome);
  clock_init();
  clock_on_touch(on_wake);
  update_weather();
  const uint32_t t0 = millis();
  g_client.set_forecast_entity(g_weather_id);
  const bool began = g_client.begin(live::creds().url, live::creds().token, ids);
  LOGI("live", "client begin: %s", began ? "ok" : "FAIL");
  LOGI("live", "home built, %u entities, %d objects, %u ms", (unsigned)ids.size(), ui_count(lv_screen_active()), (unsigned)(millis() - t0));
  heap("home shown");
  LOGI("live", "motion setting: %s", g_profile.panel.motion.c_str());
  if (g_profile.panel.start == "clock") { clock_show(); LOGI("live", "start screen: clock"); }
}

#ifdef LIVE_PERF
// Frame times for the same screens in every memory layout (env:live_perf). Each "full" line is ten forced full-screen redraws;
// each "animation" line is what LVGL drew while a screen opened or closed. Sends nothing; opens sheets only to draw them.
void perf() {
  static int stage = 0;
  static uint32_t t_next = 0;
  static int room = -1, lamp = -1, climate = -1;
  if (stage == 0 && !g_client.status().live) return;
  if (!t_next) t_next = millis() + 10000;
  if (millis() < t_next) return;
  auto report = [](const char* what) {
    const FrameStats& f = lv_port_stats();
    const double n = f.frames ? (double)f.frames : 1.0;
    LOGI("perf", "%-26s frames %3u  refresh avg %6.1f max %6.1f ms  flush avg %6.1f ms  render avg %6.1f ms  px/frame %7u", what,
         (unsigned)f.frames, f.refresh_us / n / 1000.0, f.max_refresh_us / 1000.0, f.flush_us / n / 1000.0, (f.refresh_us - f.flush_us) / n / 1000.0,
         (unsigned)(f.pixels / (f.frames ? f.frames : 1)));
#ifdef FAST_FLUSH
    LOGI("perf", "  of the flush: copy %6.1f ms, cache write-back %6.1f ms per frame", g_ff_copy_us / n / 1000.0, g_ff_sync_us / n / 1000.0);
#endif
  };
  auto full = [&](const char* what) {
    lv_port_stats_reset();
#ifdef LVGL_PROFILE
    prof_reset();
#endif
    for (int i = 0; i < 10; i++) { lv_obj_invalidate(lv_screen_active()); lv_refr_now(nullptr); }
    report(what);
#ifdef LVGL_PROFILE
    prof_dump(what, 10);
#endif
  };
  auto step = [&](uint32_t ms) { stage++; t_next = millis() + ms; };
  switch (stage) {
    case 0: {
      int best = -1, count = 0;
      for (int c = 0; c < home_rooms(); c++) {
        int n = 0;
        for (size_t i = 0; i < g_profile.entities.size(); i++) if (home_room_of((int)i) == c) n++;
        if (n > count) { count = n; best = c; }
      }
      room = best;
      for (size_t i = 0; i < g_profile.entities.size(); i++) {
        const Kind k = g_profile.entities[i].kind;
        if (k == Kind::Light && lamp < 0 && home_room_of((int)i) == room) lamp = (int)i;
        if (k == Kind::Climate && climate < 0) climate = (int)i;
      }
      LOGI("perf", "room %d has %d entities; lamp in it %d, climate %d", room, count, lamp >= 0, climate >= 0);
      heap("perf start");
      full("home: full");
      step(500);
      break;
    }
    case 1: lv_port_stats_reset(); home_open_room(room); step(2000); break;
    case 2: report("room: open animation"); heap("perf room open"); full("room: full"); if (lamp >= 0) { lv_port_stats_reset(); open_sheet(lamp); } step(2500); break;
    case 3:
      if (lamp >= 0) { report("lamp sheet: open animation"); heap("perf lamp open"); full("lamp sheet: full"); live_sheet_close(); }
      step(2000);
      break;
    case 4: if (climate >= 0) { home_close_room(); open_sheet(climate); } step(2500); break;
    case 5:
      if (climate >= 0) { heap("perf thermostat"); full("thermostat sheet: full"); live_sheet_close(); }
      step(2000);
      break;
    case 6: home_close_room(); step(1500); break;
    case 7: lv_port_stats_reset(); go_idle(); step(1500); break;
    case 8: report("clock: open"); full("clock: full"); clock_hide(); on_wake(); step(1500); break;
    default:
      heap("perf done");
      LOGI("perf", "done");
      t_next = millis() + 3600000;
  }
}
#endif

#ifdef HEAP_LEDGER_RUN
// A walk through the actions that could leave a small block behind in internal RAM, one phase at a time, with a ledger dump after each.
// Starts a minute after the link is live. Sends nothing to Home Assistant. The outage is the client pointed at a closed port (the host
// refuses at once), so the failed connects, the stale screen and the amber alert are the real ones. env:ledger.
namespace {
enum class L { Phase, Reconnect, Restart, Alert, OutageBegin, OutageEnd, SettingsOpen, SettingsTabs, SettingsClose, Idle, Wake, Dump, Final };
struct LStep { L act; const char* arg; uint32_t wait_ms; };
std::vector<LStep> g_lsteps;
std::string ledger_bad_url() {   // the saved address with its port replaced by 1: nothing listens there
  const std::string& u = live::creds().url;
  const size_t s = u.find("://");
  const size_t q = u.find_first_of(":/", s == std::string::npos ? 0 : s + 3);
  return (q == std::string::npos ? u : u.substr(0, q)) + ":1/";
}
std::vector<std::string> ledger_ids() {
  std::vector<std::string> ids;
  for (const auto& e : g_profile.entities) ids.push_back(e.id);
  if (!g_weather_id.empty()) ids.push_back(g_weather_id);
  return ids;
}
void ledger_build() {
  auto rep = [](int n, std::initializer_list<LStep> body) { for (int i = 0; i < n; i++) for (const LStep& s : body) g_lsteps.push_back(s); };
  auto one = [](L a, const char* arg, uint32_t w) { g_lsteps.push_back({a, arg, w}); };
  const auto ui = {LStep{L::SettingsOpen, nullptr, 1500}, LStep{L::SettingsTabs, nullptr, 3000}, LStep{L::SettingsClose, nullptr, 2500},
                   LStep{L::Idle, nullptr, 4000}, LStep{L::Wake, nullptr, 3000}};
  one(L::Phase, "warm", 0);   // one of each, so a first-time cost (a cache, a font, a lazily built list) is not counted against a phase
  one(L::Reconnect, nullptr, 15000); one(L::Alert, nullptr, 9000);
  rep(1, ui);
  one(L::Restart, nullptr, 20000); one(L::OutageBegin, nullptr, 40000); one(L::OutageEnd, nullptr, 25000);
  one(L::Dump, "after warm-up", 3000);
  one(L::Phase, "reconnect", 0); rep(5, {LStep{L::Reconnect, nullptr, 15000}}); one(L::Dump, "reconnect x5", 5000);
  one(L::Phase, "alert", 0);     rep(3, {LStep{L::Alert, nullptr, 9000}});     one(L::Dump, "alert x3", 5000);
  one(L::Phase, "settings", 0);  rep(3, {LStep{L::SettingsOpen, nullptr, 1500}, LStep{L::SettingsTabs, nullptr, 3000}, LStep{L::SettingsClose, nullptr, 2500}});
  one(L::Dump, "settings x3", 5000);
  one(L::Phase, "idle", 0);      rep(3, {LStep{L::Idle, nullptr, 4000}, LStep{L::Wake, nullptr, 3000}}); one(L::Dump, "idle x3", 5000);
  one(L::Phase, "restart", 0);   rep(3, {LStep{L::Restart, nullptr, 20000}}); one(L::Dump, "stop+begin x3 (the control for the outage)", 5000);
  one(L::Phase, "outage", 0);    rep(3, {LStep{L::OutageBegin, nullptr, 40000}, LStep{L::OutageEnd, nullptr, 25000}}); one(L::Dump, "outage x3", 8000);
  one(L::Phase, "quiet", 0);     one(L::Final, "final, 3 min quiet", 180000);
  one(L::Final, "final", 0);
}
bool g_lhold = true;   // true: a touch is faked each pass so the idle timer stays out of the way, except while the idle phase runs
void ledger_tick() {
  static size_t i = 0;
  static uint32_t next = 0, start = 0;
  static int cur = 0;
  if (g_lhold) lv_display_trigger_activity(nullptr);
  if (i == 0 && g_lsteps.empty()) {
    if (!g_client.status().live) return;
    if (!start) { start = millis(); LOGI("ledger", "link live; the walk starts in 60 s"); }
    if (millis() - start < 60000) return;
    ledger_build();
    heap_ledger_dump("start", -1, 25);
  }
  if (i >= g_lsteps.size() || millis() < next) return;
  const LStep s = g_lsteps[i++];
  next = millis() + s.wait_ms;
  switch (s.act) {
    case L::Phase: cur = heap_ledger_phase(s.arg); LOGI("ledger", "-- phase %s", s.arg); break;
    case L::Reconnect: g_client.reconnect(); LOGI("ledger", "reconnect"); break;
    case L::Restart: g_client.stop(); g_client.begin(live::creds().url, live::creds().token, ledger_ids()); LOGI("ledger", "stop + begin"); break;
    case L::Alert: { hacore::Alert a; a.text = "Front door opened"; a.show_ms = 3000; raise_alert(a); break; }
    case L::OutageBegin: g_client.stop(); g_client.begin(ledger_bad_url(), live::creds().token, ledger_ids()); LOGI("ledger", "outage begins"); break;
    case L::OutageEnd: g_client.stop(); g_client.begin(live::creds().url, live::creds().token, ledger_ids()); LOGI("ledger", "outage ends"); break;
    case L::SettingsOpen: on_settings(); LOGI("ledger", "settings open"); break;
    case L::SettingsTabs: for (int t : {1, 2, 3, 0}) home_settings_tab(t); break;
    case L::SettingsClose: home_close_settings(); break;
    case L::Idle: g_lhold = false; go_idle(); break;
    case L::Wake: clock_hide(); on_wake(); g_lhold = true; break;
    case L::Dump: heap("ledger"); heap_ledger_dump(s.arg, cur, 14); break;
    case L::Final: heap("ledger"); heap_ledger_dump(s.arg, -1, 40); if (!s.wait_ms) LOGI("ledger", "walk done"); break;
  }
  if (s.act != L::Dump && s.act != L::Final && s.act != L::Phase) heap("ledger step");
}
}  // namespace
#endif

#ifdef HEAP_LEDGER_LONG
// The long reconnect run (env:ledger_long): 15-minute cycles (hacore/longrun_plan.h). Each starts with a minute of what a person does at the panel
// (Settings, its tabs including Devices, the clock screen and back), then a dump, then an outage the PC driver makes on the Home Assistant
// container when it sees the RESTART marker, then a dump once the panel is live again. Sends nothing to Home Assistant. Markers start with LONGRUN.
#ifndef LONG_CYCLES
#define LONG_CYCLES 12
#endif
namespace {
bool g_lg_hold = true;   // a touch is faked each pass so the idle timer stays out of the way, except while the clock screen is wanted
void ledger_long_tick() {
  using namespace hacore;
  static uint32_t t0 = 0, cycle = 0;
  static int ui_i = 0;
  static int step_done = -1;   // the last LongStep run in this cycle
  static bool begun = false, finished = false;
  static int id_ui = 0, id_out = 0;
  if (finished) return;
  if (g_lg_hold) lv_display_trigger_activity(nullptr);
  if (!begun) {
    if (!g_client.status().live) return;
    if (!t0) { t0 = millis(); LOGI("ledger", "LONGRUN link live; the first cycle starts in 60 s"); }
    if (millis() - t0 < 60000) return;
    begun = true;
    t0 = millis();
    heap("long start");
    LOGI("ledger", "LONGRUN cycle=0 start");
    id_ui = heap_ledger_phase("ui");
  }
  uint32_t s = (millis() - t0) / 1000;
  if (s >= kCycleS) {
    t0 += kCycleS * 1000u;
    cycle++;
    ui_i = 0; step_done = -1;
    if (cycle >= LONG_CYCLES) { finished = true; LOGI("ledger", "LONGRUN complete cycles=%u", (unsigned)cycle); return; }
    LOGI("ledger", "LONGRUN cycle=%u start", (unsigned)cycle);
    id_ui = heap_ledger_phase("ui");
    return;
  }
  const LongStep st = long_step_at(s);
  const OutageKind kind = outage_kind(cycle);
  if (st == LongStep::Ui) {   // the steps of a visit to the panel, a few seconds apart
    static const struct { uint32_t at; int act; } ui[] = {{0, 0}, {3, 1}, {8, 2}, {11, 3}, {18, 4}};
    if (ui_i < 5 && s >= ui[ui_i].at) {
      switch (ui[ui_i].act) {
        case 0: on_settings(); break;
        case 1: for (int t : {1, 2, 3, 0}) home_settings_tab(t); break;
        case 2: home_close_settings(); break;
        case 3: g_lg_hold = false; go_idle(); break;
        case 4: clock_hide(); on_wake(); g_lg_hold = true; break;
      }
      ui_i++;
    }
    return;
  }
  if ((int)st == step_done) return;
  step_done = (int)st;
  switch (st) {
    case LongStep::Pre:
      heap_ledger_phase("pre");
      heap("long pre");
      heap_ledger_dump("pre-outage, survivors of the UI phase", id_ui, 8);
      break;
    case LongStep::Go:
      id_out = heap_ledger_phase("outage");
      if (outage_dimmed(kind)) { g_lg_hold = false; go_idle(); }
      heap("long go");
      LOGI("ledger", "LONGRUN cycle=%u kind=%s stop_s=%u action=RESTART", (unsigned)cycle, outage_name(kind), (unsigned)outage_stop_s(kind));
      break;
    case LongStep::After:
      if (outage_dimmed(kind)) { clock_hide(); on_wake(); }
      g_lg_hold = true;
      heap("long after");
      heap_ledger_dump("after the outage, survivors of the outage phase", id_out, 12);
      LOGI("ledger", "LONGRUN cycle=%u after live=%d", (unsigned)cycle, (int)g_client.status().live);
      heap_ledger_phase("quiet");
      break;
    default: break;
  }
}
}  // namespace
#endif

void loop() {
  if (g_setup) { live::setup_mode::poll(); delay(1); return; }
  if (g_halted) { delay(100); return; }
#ifdef SOAK_HEARTBEAT   // debug build only, for a long run: one line a minute with uptime, memory, signal and the Home Assistant link; the numbers only
  {
    static uint32_t beat = 0;
    if (millis() - beat >= 60000) {
      beat = millis();
      const hows::HaClient::Status st = g_client.status();
      heap("soak");
#ifdef HOSTED_PSRAM
      LOGI("live", "wifi rx buffers in PSRAM: %u, %u bytes, %u fell back", (unsigned)hosted_psram_count(), (unsigned)hosted_psram_bytes(), (unsigned)hosted_psram_fallbacks());
#endif
      LOGI("live", "soak up %u s, signal %d dBm, live=%d stale=%d attempts=%u calls_failed=%u", (unsigned)(millis() / 1000), (int)WiFi.RSSI(), (int)st.live,
           (int)st.stale, (unsigned)st.attempts, (unsigned)st.calls_failed);
    }
  }
#endif
#ifdef SLOW_LOG   // debug build only: M5.update() (the touch read) and lv_timer_handler() each timed, a line when either is over 10 ms
  {
    const uint32_t t0 = micros();
    M5.update();
    const uint32_t t1 = micros();
    lv_timer_handler();
    const uint32_t t2 = micros();
    if (t1 - t0 > 10000 || t2 - t1 > 40000)
      LOGI("slow", "loop: update() %u ms, lv_timer_handler() %u ms, touch %d at %u", (unsigned)((t1 - t0) / 1000), (unsigned)((t2 - t1) / 1000),
           (int)M5.Touch.getCount(), (unsigned)millis());
  }
#else
  M5.update();
  lv_timer_handler();
#endif
  if (!g_profile.entities.empty() && g_root) {
    clock_tick();
    rtc_store();
    idle_check();
    push_link();
#ifdef HEAP_LEDGER_RUN
    ledger_tick();
#endif
#ifdef HEAP_LEDGER_LONG
    ledger_long_tick();
#endif
    if (!g_time_logged && clock_time_valid()) {
      g_time_logged = true;
      tm t;
      if (getLocalTime(&t, 0)) LOGI("live", "time set: %02d:%02d, year %d", t.tm_hour, t.tm_min, 1900 + t.tm_year);
    }
#ifdef SETTINGS_SHOT   // debug build only: open Settings on the Setup tab with the service on, and send the screen over serial (twice: Display tab, Setup tab)
    { static int phase = 0; static uint32_t t = 0;
      if (phase == 0 && g_client.status().live) { phase = 1; t = millis() + 4000; }
      else if (phase == 1 && millis() > t) { on_settings(); phase = 2; t = millis() + 1500; }
      else if (phase == 2 && millis() > t) { live::dump_screen(); home_settings_tab(1); live::lan::start(g_store); phase = 3; t = millis() + 2500; }
      else if (phase == 3 && millis() > t) { live::dump_screen(); phase = 4; } }
#endif
#ifdef MOTION_LIVE   // debug build only: open the room of a device that really is moving (nothing is sent) and send the screen twice, 300 ms apart
    { static int phase = 0, which = -1; static uint32_t t = 0;
      if (phase == 0 && g_client.status().live && millis() > 12000) {
        for (size_t i = 0; i < g_tiles.size() && which < 0; i++) if (g_tiles[i].motion != hacore::TileMotion::None && home_room_of((int)i) >= 0) which = (int)i;
        LOGI("motion", "a real device is moving: %s (kind %d, period %d ms)", which >= 0 ? "yes" : "none", which >= 0 ? (int)g_profile.entities[which].kind : -1, which >= 0 ? g_tiles[which].period_ms : 0);
#ifdef MOTION_HOME   // with this too: stay on the home screen, to see the room cards' marks
#ifdef MOTION_REDUCED
        home_set_motion(true);
#endif
        if (which >= 0) { phase = 1; t = millis() + 2500; } else phase = 9;
#else
        if (which >= 0) { home_open_room(home_room_of(which)); phase = 1; t = millis() + 2500; } else phase = 9;
#endif
      } else if (phase == 1 && millis() > t) { lv_port_stats_reset(); phase = 2; t = millis() + 5000; }
      else if (phase == 2 && millis() > t) {
        const FrameStats& f = lv_port_stats();
        LOGI("motion", "real: %u refreshes in 5 s, busy %.0f ms, internal free %u KB", (unsigned)f.frames, f.refresh_us / 1000.0, (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
        live::dump_screen(); phase = 3; t = millis() + 300; }
      else if (phase == 3 && millis() > t) { live::dump_screen(); phase = 4; } }
#endif
#ifdef ALERT_DEMO   // debug build only: a made-up door banner on the home screen, then another over a dimmed clock screen; each is sent as a screen dump
    { static int phase = 0; static uint32_t t = 0;
      hacore::Alert demo; demo.text = "Demo door opened";
#ifdef ALERT_STILL
      g_profile.panel.motion = "reduced";
#endif
      if (phase == 0 && g_client.status().live && millis() > 12000) { raise_alert(demo); phase = 1; t = millis() + 900; }
      else if (phase == 1 && millis() > t) { live::dump_screen(); phase = 2; t = millis() + 8000; }
      else if (phase == 2 && millis() > t) { clock_show(); set_backlight(true); LOGI("alert", "dimmed=%d before", (int)g_dimmed); t = millis() + 1500; phase = 3; }
      else if (phase == 3 && millis() > t) { raise_alert(demo); LOGI("alert", "dimmed=%d after", (int)g_dimmed); phase = 4; t = millis() + 900; }
#ifdef ALERT_NO_DUMP
      else if (phase == 4 && millis() > t) { LOGI("alert", "alive, banner=%d clock=%d", (int)banner_visible(), (int)clock_visible()); t = millis() + 1000; if (!banner_visible()) phase = 5; }
#else
      else if (phase == 4 && millis() > t) { live::dump_screen(); phase = 5; t = millis() + 8500; }
#endif
      else if (phase == 5 && millis() > t) { LOGI("alert", "banner gone=%d dimmed=%d", (int)!banner_visible(), (int)g_dimmed); phase = 6; } }
#endif
#ifdef GLOW_DEMO   // debug build only: the first four lights of one room are forced on in four colours and brightnesses (not their real state); screens at 150 ms and 900 ms
    { static int phase = 0, room = -1; static uint32_t t = 0;
      static const int kColour[4] = {0xFF1414, 0x20E040, 0x3050FF, -1};
      static const int kLevel[4] = {100, 40, 80, 60};
      if (phase == 0 && g_client.status().live && millis() > 12000) {
        for (size_t i = 0; i < g_profile.entities.size() && room < 0; i++) if (g_profile.entities[i].kind == Kind::Light && home_room_of((int)i) >= 0) room = home_room_of((int)i);
        home_open_room(room);
        phase = 1; t = millis() + 1500; }
      else if (phase == 1 && millis() > t) {
        int n = 0;
        for (size_t i = 0; i < g_profile.entities.size() && n < 4; i++) {
          if (g_profile.entities[i].kind != Kind::Light || home_room_of((int)i) != room) continue;
          hacore::TileState ts; ts.available = true; ts.on = true; ts.level = kLevel[n]; ts.glow = kColour[n];
          ts.text = "On · " + std::to_string(ts.level) + "%";
          home_set_tile((int)i, ts); n++;
        }
        LOGI("glow", "forced %d lights", n);
        phase = 2; t = millis() + 150; }
      else if (phase == 2 && millis() > t) { live::dump_screen(); phase = 3; t = millis() + 900; }
      else if (phase == 3 && millis() > t) { live::dump_screen(); phase = 4; } }
#endif
#ifdef PRESS_DEMO   // debug build only: a room card, then a tile, put into the pressed state without a finger; screens during and after the 120 ms scale, and the drawing cost
    { static int phase = 0; static uint32_t t = 0;
      auto heap_kb = [] { return (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024); };
      if (phase == 0 && g_client.status().live && millis() > 12000) { LOGI("press", "heap before: %u KB", heap_kb()); lv_port_stats_reset(); home_debug_press_card(0, true); phase = 1; t = millis() + 70; }
      else if (phase == 1 && millis() > t) { live::dump_screen(); phase = 2; t = millis() + 500; }
      else if (phase == 2 && millis() > t) { const FrameStats& f = lv_port_stats(); LOGI("press", "card, pressed 0.6 s: %u refreshes, busy %.0f ms, heap %u KB", (unsigned)f.frames, f.refresh_us / 1000.0, heap_kb()); live::dump_screen(); home_debug_press_card(0, false); phase = 3; t = millis() + 600; }
      else if (phase == 3 && millis() > t) { live::dump_screen(); home_open_room(0); phase = 4; t = millis() + 1500; }
      else if (phase == 4 && millis() > t) { lv_port_stats_reset(); home_debug_press_tile(0, true); phase = 5; t = millis() + 600; }
      else if (phase == 5 && millis() > t) { const FrameStats& f = lv_port_stats(); LOGI("press", "tile, pressed 0.6 s: %u refreshes, busy %.0f ms, heap %u KB", (unsigned)f.frames, f.refresh_us / 1000.0, heap_kb()); live::dump_screen(); home_debug_press_tile(0, false); phase = 6; t = millis() + 600; }
      else if (phase == 6 && millis() > t) { LOGI("press", "done, heap %u KB", heap_kb()); phase = 7; } }
#endif
#ifdef FINGER_PERF   // debug build only, for a test by finger: every 2 s that the screen redrew, one line of what the redraws cost (the window is then reset)
    { static uint32_t t = 0, worst_us = 0, min_heap = 0xffffffffu; static uint32_t total = 0;
      if (millis() > t) {
        const FrameStats& f = lv_port_stats();
        const uint32_t heap = (uint32_t)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024);
        if (heap < min_heap) min_heap = heap;
        if (f.max_refresh_us > worst_us) worst_us = f.max_refresh_us;
        if (f.frames) {
          total += f.frames;
          LOGI("finger", "%u refreshes, avg %.1f ms, worst %.1f ms (run worst %.1f), flush %.1f ms/refresh, core busy %.0f%%, touches %u, heap %u KB (low %u), %u refreshes so far",
               (unsigned)f.frames, f.refresh_us / 1000.0 / f.frames, f.max_refresh_us / 1000.0, worst_us / 1000.0, f.flush_us / 1000.0 / f.frames,
               f.refresh_us / 20000.0, (unsigned)f.touches, heap, min_heap, (unsigned)total);
        }
        lv_port_stats_reset();
        t = millis() + 2000; } }
#endif
#ifdef ROOM_STRESS   // debug build only: a room sheet is opened, left to settle, closed and left to settle, rooms 0 to 3 in turn, for 15 minutes (like the owner's test by finger)
    { static uint32_t t = 0, n = 0, end = 0; static int step = 0;
      if (g_client.status().live && millis() > 12000 && !end) end = millis() + 900000;
      if (end && millis() < end && millis() > t) {
        if (step % 2 == 0) { LOGI("room", "open %d at %u", (step / 2) % 4, (unsigned)millis()); lv_async_call([](void* r) { home_open_room((int)(intptr_t)r); }, (void*)(intptr_t)((step / 2) % 4)); t = millis() + 1100; }
        else { LOGI("room", "close at %u", (unsigned)millis()); lv_async_call([](void*) { home_close_room(); }, nullptr); t = millis() + 900; if (++n % 20 == 0) LOGI("room", "stress: %u rooms opened", (unsigned)n); }
        step++; } }
#endif
#ifdef PRESS_STRESS   // debug build only: room cards are pressed and released from code at random intervals (30 to 330 ms, so some presses end mid-scale), five minutes
    { static uint32_t t = 0, n = 0, seed = 7; static bool on = false; static int card = 0;
      if (g_client.status().live && millis() > 12000 && millis() < 12000 + 300000 && millis() > t) {
        seed = seed * 1664525u + 1013904223u;
        if (on) { home_debug_press_card(card, false); on = false; }
        else { card = (int)((seed >> 8) % 4); home_debug_press_card(card, true); on = true; }
        t = millis() + 30 + (seed >> 16) % 300;
        if (++n % 200 == 0) LOGI("press", "stress: %u toggles", (unsigned)n); } }
#endif
#ifdef GLOW_CARDS   // debug build only: one light in each of the first three rooms is forced on in red, green and blue (not their real state); the home screen at 150 ms and 900 ms
    { static int phase = 0; static uint32_t t = 0;
      static const int kColour[3] = {0xFF1414, 0x20E040, 0x3050FF};
      if (phase == 0 && g_client.status().live && millis() > 12000) {
        bool done[3] = {false, false, false};
        for (size_t i = 0; i < g_profile.entities.size(); i++) {
          const int r = home_room_of((int)i);
          if (g_profile.entities[i].kind != Kind::Light || r < 0 || r > 2 || done[r]) continue;
          hacore::TileState ts; ts.available = true; ts.on = true; ts.level = 90; ts.glow = kColour[r]; ts.text = "On · 90%";
          home_set_tile((int)i, ts); done[r] = true;
        }
        phase = 1; t = millis() + 150; }
      else if (phase == 1 && millis() > t) { live::dump_screen(); phase = 2; t = millis() + 900; }
      else if (phase == 2 && millis() > t) { live::dump_screen(); phase = 3; } }
#endif
#ifdef AMBIENT_DEMO   // debug build only: open the status card, send the screen, press its Clock screen button's action, send the clock screen (real state, nothing sent to devices)
    { static int phase = 0; static uint32_t t = 0;
      if (phase == 0 && g_client.status().live && millis() > 12000) { home_open_status(); phase = 1; t = millis() + 900; }
      else if (phase == 1 && millis() > t) { live::dump_screen(); on_ambient(); phase = 2; t = millis() + 1500; }
      else if (phase == 2 && millis() > t) { LOGI("ambient", "clock=%d dimmed=%d", (int)clock_visible(), (int)g_dimmed); live::dump_screen(); phase = 3; } }
#endif
#ifdef ALERT_FINGER   // debug build only, for a test by finger: four made-up banners are queued 15 s after start-up (a door with a long name, a lost link, back online, a refused sign-in); tap each to close it
    { static bool done = false;
      if (!done && g_client.status().live && millis() > 15000) {
        done = true;
        hacore::Alert a;
        a.text = hacore::door_text("Back patio sliding door sensor"); raise_alert(a);   // long name: the verb stays
        a = hacore::Alert{"Home Assistant connection lost", hacore::AlertTone::Amber, "alert"}; raise_alert(a);
        a = hacore::Alert{"Back online", hacore::AlertTone::Mint, "check"}; raise_alert(a);
        a = hacore::Alert{"Home Assistant refused the sign-in", hacore::AlertTone::Amber, "alert", hacore::kAlertHoldMs, hacore::AlertAction::Setup}; raise_alert(a);
        LOGI("alert", "finger test: four banners queued"); } }
#endif
#ifdef ALERT_SHOTS   // debug build only (with ALERT_FINGER): a screen 0.7 s into each of the four banners
    { static uint32_t t0 = 0; static int shot = 0;
      if (!t0 && g_client.status().live && millis() > 15000) t0 = millis() + 200;   // ALERT_FINGER queues them just before this runs
      if (t0 && shot < 4 && millis() > t0 + 700 + (uint32_t)shot * 7050) { live::dump_screen(); shot++; } }
#endif
#ifdef ALERT_LINK_DEMO   // debug build only: the link watch is fed a made-up outage (up, then 11 s of Home Assistant down) and its alert is shown; the real link is untouched
    { static int phase = 0; static uint32_t t = 0;
      if (phase == 0 && g_client.status().live && millis() > 12000) {
        hacore::LinkWatch w; hacore::Alert a;
        w.update(0, true, true, false, a);
        w.update(1000, true, false, false, a);
        const bool due = w.update(11000, true, false, false, a);
        LOGI("alert", "link outage alert due=%d", (int)due);
        if (due) raise_alert(a);
        phase = 1; t = millis() + 900; }
      else if (phase == 1 && millis() > t) { live::dump_screen(); phase = 2; } }
#endif
#ifdef EGG_SHOT   // debug build only: Settings, About, seven taps on Version; screens at 1.2 s, 3.5 s and 8.5 s of the sequence (after SYSTEM READY, with or without the picture)
    { static int phase = 0; static uint32_t t = 0;
      if (phase == 0 && g_client.status().live && millis() > 12000) { on_settings(); home_settings_tab(2); phase = 1; t = millis() + 1000; }
      else if (phase == 1 && millis() > t) { home_debug_version_taps(7); phase = 2; t = millis() + 1200; }
      else if (phase == 2 && millis() > t) { live::dump_screen(); phase = 3; t = millis() + 2300; }
      else if (phase == 3 && millis() > t) { live::dump_screen(); phase = 4; t = millis() + 4900; }
      else if (phase == 4 && millis() > t) { live::dump_screen(); phase = 5; } }
#endif
#ifdef ABOUT_SHOT   // debug build only: Settings, then a screen of each tab (Display, Setup, About), a second apart
    { static int phase = 0; static uint32_t t = 0;
      if (phase == 0 && g_client.status().live && millis() > 12000) { on_settings(); phase = 1; t = millis() + 1500; }
      else if (phase >= 1 && phase <= 3 && millis() > t) { live::dump_screen(); phase++; if (phase <= 3) { home_settings_tab(phase - 1); t = millis() + 1200; } } }
#endif
#ifdef ERASE_SHOT   // debug build only: Settings > Setup, the bottom row at rest, asking, and after a failed erase (the debug hook erases nothing)
    { static int phase = 0; static uint32_t t = 0;
      if (phase == 0 && g_client.status().live && millis() > 12000) { on_settings(); home_settings_tab(1); phase = 1; t = millis() + 1500; }
      else if (phase == 1 && millis() > t) { live::dump_screen(); home_debug_setup_ask(2); phase = 2; t = millis() + 800; }
      else if (phase == 2 && millis() > t) { live::dump_screen(); home_debug_erase_go(); phase = 3; t = millis() + 800; }
      else if (phase == 3 && millis() > t) { live::dump_screen(); phase = 4; } }
#endif
#ifdef DEVICES_SHOT   // debug build only: the Devices tab at rest, after two switches, scrolled; then hide one device and show it again on the real flash (no restart)
    { static int phase = 0; static uint32_t t = 0;
      if (phase == 0 && g_client.status().live && millis() > 12000) { on_settings(); home_settings_tab(3); phase = 1; t = millis() + 2500; }
      else if (phase == 1 && millis() > t) { live::dump_screen(); home_debug_dev_toggle(1); home_debug_dev_toggle(2); phase = 2; t = millis() + 800; }
      else if (phase == 2 && millis() > t) { live::dump_screen(); home_debug_dev_scroll(900); phase = 3; t = millis() + 800; }
      else if (phase == 3 && millis() > t) { live::dump_screen(); phase = 4; t = millis() + 500; }
      else if (phase == 4 && millis() > t) {
        phase = 5;
        const std::string before = profile_serialize(g_profile);
        uint32_t gen = 0;
        const VisResult r1 = save_visibility(g_store, g_profile, g_generation, {g_profile.entities[0].id}, &gen);
        if (r1 == VisResult::Ok) g_generation = gen;
        Profile q1; StoreInfo i1; const LoadStatus l1 = profile_load(g_store, q1, &i1);
        const VisResult r2 = save_visibility(g_store, g_profile, g_generation, {}, &gen);
        if (r2 == VisResult::Ok) g_generation = gen;
        Profile q2; StoreInfo i2; const LoadStatus l2 = profile_load(g_store, q2, &i2);
        LOGI("live", "devices e2e: hide=%d load=%d shown %u hidden %u gen %u | show=%d load=%d shown %u hidden %u gen %u | same as before: %d", (int)r1, (int)l1,
             (unsigned)q1.entities.size(), (unsigned)q1.off.size(), (unsigned)i1.generation, (int)r2, (int)l2, (unsigned)q2.entities.size(), (unsigned)q2.off.size(),
             (unsigned)i2.generation, profile_serialize(q2) == before);
      } }
#endif
#ifdef POWER_SHOTS   // debug build only (with POWER_DEMO, which sends nothing): the home screen, then the first room's quick switch pressed twice, a screen 0.7 s after each
    { static int phase = 0; static uint32_t t = 0;
      if (phase == 0 && g_client.status().live && millis() > 12000) { live::dump_screen(); home_toggle_room(0); phase = 1; t = millis() + 700; }
      else if (phase == 1 && millis() > t) { live::dump_screen(); home_toggle_room(0); phase = 2; t = millis() + 700; }
      else if (phase == 2 && millis() > t) { live::dump_screen(); phase = 3; } }
#endif
#ifdef CARD_DEMO   // debug build only: the first three room cards are forced to show marks (ring and fan; ring, bars and fan; fan) (not those devices' real state); two screens 300 ms apart
    { static int phase = 0; static uint32_t t = 0;
      if (phase == 0 && g_client.status().live && millis() > 12000) {
        using hacore::TileMotion;
        static const TileMotion kForce[3][3] = {{TileMotion::Ring, TileMotion::Spin, TileMotion::None},
                                                {TileMotion::Ring, TileMotion::Equaliser, TileMotion::Spin},
                                                {TileMotion::Spin, TileMotion::None, TileMotion::None}};
        for (int r = 0; r < 3; r++) {
          int n = 0;
          for (size_t i = 0; i < g_profile.entities.size() && n < 3; i++) {
            if (home_room_of((int)i) != r) continue;
            if (kForce[r][n] != TileMotion::None) {
              hacore::TileState ts;
              ts.available = true; ts.on = true; ts.text = "Demo";
              ts.motion = kForce[r][n];
              ts.period_ms = 900;
              home_set_tile((int)i, ts);
            }
            n++;
          }
        }
#ifdef MOTION_REDUCED
        home_set_motion(true);
#endif
        lv_port_stats_reset(); phase = 1; t = millis() + 3000;
      } else if (phase == 1 && millis() > t) {
        const FrameStats& f = lv_port_stats();
        LOGI("card", "3 s: %u refreshes, busy %.0f ms", (unsigned)f.frames, f.refresh_us / 1000.0);
        live::dump_screen(); phase = 2; t = millis() + 300; }
      else if (phase == 2 && millis() > t) { live::dump_screen(); phase = 3; } }
#endif
#ifdef MOTION_DEMO   // debug build only: every tile of the busiest room is forced into some motion (it is not that device's real state), and the cost is logged
    { static int phase = 0, room = -1; static uint32_t t = 0, force_at = 0;
      auto force = [&] {
        int n = 0;
        for (size_t i = 0; i < g_profile.entities.size(); i++) {
          if (home_room_of((int)i) != room) continue;
          hacore::TileState ts;
          ts.available = true; ts.on = true; ts.text = "Demo";
          const int k = n++ % 3;
          ts.motion = k == 0 ? hacore::TileMotion::Equaliser : k == 1 ? hacore::TileMotion::Spin : hacore::TileMotion::Ring;
          ts.period_ms = k == 1 ? 700 + 450 * (n % 5) : 1600;
          home_set_tile((int)i, ts);
        }
      };
      auto report = [](const char* what) {
        const FrameStats& f = lv_port_stats();
        const double n = f.frames ? (double)f.frames : 1.0;
        LOGI("motion", "%-22s frames %4u  refresh avg %5.1f max %5.1f ms  render avg %5.1f ms  px/frame %6u  internal free %u KB", what, (unsigned)f.frames,
             f.refresh_us / n / 1000.0, f.max_refresh_us / 1000.0, (f.refresh_us - f.flush_us) / n / 1000.0, (unsigned)(f.pixels / (f.frames ? f.frames : 1)),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
      };
      if (phase == 0 && g_client.status().live) {
        int count = 0;
        for (int c = 0; c < home_rooms(); c++) { int n = 0; for (size_t i = 0; i < g_profile.entities.size(); i++) if (home_room_of((int)i) == c) n++; if (n > count) { count = n; room = c; } }
        LOGI("motion", "room %d has %d tiles", room, count);
        phase = 1; t = millis() + 4000;
      } else if (phase == 1 && millis() > t) { home_open_room(room); phase = 2; t = millis() + 1500; force_at = 0; }
      else if (phase == 2 && millis() > t) { force(); lv_port_stats_reset(); phase = 3; t = millis() + 6000; }
      else if (phase == 3) { if (millis() > force_at) { force(); force_at = millis() + 700; } if (millis() > t) { report("full motion"); live::dump_screen(); home_set_motion(true); lv_port_stats_reset(); phase = 4; t = millis() + 3000; } }
      else if (phase == 4 && millis() > t) { report("reduced (still)"); live::dump_screen(); home_set_motion(false); lv_port_stats_reset(); phase = 5; t = millis() + 4000; }
      else if (phase == 5 && millis() > t) { report("full again"); clock_show(); lv_port_stats_reset(); phase = 6; t = millis() + 4000; }
      else if (phase == 6 && millis() > t) { report("under the clock"); clock_hide(); phase = 7; } }
#endif
    if (live::lan::poll()) { LOGI("lan", "committed from a computer: restarting"); ESP.restart(); }
    apply(false);
    { Forecast f; if (g_client.forecast(f) && f.seq != g_fseq) update_weather(); }
#ifdef LIVE_SELFTEST
    selftest();
#endif
#ifdef LIVE_PERF
    perf();
#endif
  }
  delay(2);
}
