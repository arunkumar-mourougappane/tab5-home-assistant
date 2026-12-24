#pragma once
// "Set up from a computer" on a running panel (docs/design/07-provisioning.md section 2): the setup server on the home network behind a PIN.
// This is the panel's side: start() on the switch, poll() from loop(), and the numbers the Settings sheet shows. The rules (PIN, five tries,
// ten minutes) are hacore::LanAuth; the server is hows::SetupServer::begin_lan. Nothing here prints the PIN.
#include <Arduino.h>
#include <esp_random.h>

#include <string>

#include "commit.h"
#include "common.h"
#include "setup_server.h"
#include "applog.h"

namespace live {
namespace lan {

inline hacore::LanAuth g_auth([] { return esp_random(); });
inline hows::SetupServer g_srv;
inline bool g_on = false;

// Turns the service on and returns the PIN; "" when the server could not start (no Wi-Fi). Calling it again gives a new PIN.
inline std::string start(hacore::Storage& store) {
  if (g_on) g_srv.end();
  g_on = false;
  hacore::DeviceConfig cfg;
  cfg.wifi_ssid = creds().ssid;
  cfg.wifi_pass = creds().pass;
  cfg.ha_url = creds().url;
  cfg.ha_token = creds().token;
  const std::string pin = g_auth.enable(millis());
  if (!g_srv.begin_lan(store, cfg, g_auth)) { g_auth.disable(); return ""; }
  g_on = true;
  LOGI("lan", "on");
  return pin;
}

inline void stop() {
  if (g_on) g_srv.end();
  g_on = false;
  g_auth.disable();
  LOGI("lan", "off");
}

inline bool on() { return g_on; }
inline std::string pin() { return g_on ? g_auth.pin() : ""; }
inline uint32_t seconds_left() { return g_on ? g_auth.seconds_left(millis()) : 0; }
inline bool editing() { return g_on && g_auth.editing(millis()); }
inline std::string host() { return g_on ? g_srv.lan_host() : ""; }

// From loop(). True once a commit was saved and the reply has gone: the caller restarts the panel. Turns itself off when the PIN service does.
inline bool poll() {
  if (!g_on) return false;
  g_srv.poll();
  if (g_srv.committed()) return true;
  if (!g_srv.lan_active()) stop();
  return false;
}

}  // namespace lan
}  // namespace live
