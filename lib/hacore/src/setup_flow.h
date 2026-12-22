#pragma once
// The pure parts of setup mode (docs/design/07-provisioning.md sections 2 and 4): the access point's name and password, which
// request goes where, the Wi-Fi join test as a state machine, and the JSON bodies the page reads. No Arduino here; the web
// server in lib/hows/src/setup_server.* feeds it events and sends what it returns.
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "lan_auth.h"

namespace hacore {

// ---- the access point ------------------------------------------------------------------------------------------------
// Four hex digits from the end of the MAC address: "A1B2". Names the network and the host (Gundam-Setup-A1B2).
std::string mac_suffix(const uint8_t mac[6]);

// Three words from a list of 128 and a two-digit number: "river-lamp-47" (about 28 bits). It guards a network that exists for a few
// minutes in the owner's own room; it is not meant to survive a long offline attack. `rnd` returns 32 random bits.
std::string generate_ap_password(const std::function<uint32_t()>& rnd);
size_t ap_word_count();

// ---- which request goes where ----------------------------------------------------------------------------------------
enum class Route {
  Page,            // GET /
  QrScript,        // GET /qr.js: the QR decoder, loaded by the page only when it is needed
  ApiState,        // GET /api/state
  ApiNetworks,     // GET /api/networks
  ApiWifi,         // POST /api/wifi
  ApiWifiStatus,   // GET /api/wifi/status
  ApiHaTest,       // POST /api/ha/test
  ApiDevices,      // GET /api/devices: what the "choose devices" step lists
  ApiCommit,       // POST /api/commit: save the choices and the tested details
  ApiLogin,        // POST /api/login: LAN mode, a PIN for a session cookie
  ApiPortalRelease,   // POST /api/portal/release: from now on the connectivity checks are answered "online"
  ProbeApple,      // GET /hotspot-detect.html, /library/test/success.html
  ProbeAndroid,    // GET /generate_204, /gen_204
  ProbeWindows,    // GET /connecttest.txt
  ProbeWindowsNcsi,   // GET /ncsi.txt
  NoContent,       // /favicon.ico: nobody needs it, and a redirect would send the browser round in a loop
  Redirect,        // a connectivity check or any other page: send the visitor to the setup page
  NotFound,        // an /api path that does not exist, or the wrong method on one that does
};
Route route(const std::string& method, const std::string& path);
// LAN mode: the calls that need a signed-in session. The page, the QR script, /api/state (it says whether to ask for the PIN) and /api/login do not.
bool needs_session(Route r);

// What a phone expects from its connectivity check when the network is "online". Until the page asks to release the phone, these paths
// redirect to the setup page instead (that is what opens the captive portal). After the release the phone sees "online", closes
// the pop-up by itself and stays on the Wi-Fi: leaving the pop-up any other way (Cancel) makes an iPhone drop a network with no internet.
struct ProbeReply {
  int status;
  const char* content_type;
  const char* body;
};
ProbeReply probe_reply(Route probe);   // only for the Probe* routes

// ---- the Wi-Fi join test ---------------------------------------------------------------------------------------------
enum class JoinState { Idle, Joining, Ok, BadPassword, NotFound, Timeout };
const char* join_state_code(JoinState s);   // "idle", "joining", "ok", "bad_password", "not_found", "timeout"

// ESP-IDF's disconnect reasons that decide the answer. Everything else is treated as a hiccup the radio retries through.
JoinState join_state_for_reason(int reason);   // Joining when the reason settles nothing

class WifiJoin {
 public:
  static constexpr uint32_t kTimeoutMs = 20000;
  void begin(uint32_t now_ms);                       // a new test; forgets the last one
  void on_disconnect(int reason);                    // the first reason that settles it ends the test
  void on_connected(int rssi_dbm, uint32_t ip_be);   // got an address (ip_be: the four bytes as in lwIP, first octet lowest)
  void tick(uint32_t now_ms);                        // Timeout after kTimeoutMs
  JoinState state() const { return state_; }
  bool finished() const { return state_ != JoinState::Joining && state_ != JoinState::Idle; }
  // {"state":"joining"} | {"state":"ok","ip":"192.168.1.75","bars":3} | {"state":"bad_password"} ...
  std::string status_body() const;

 private:
  JoinState state_ = JoinState::Idle;
  uint32_t started_ = 0;
  int rssi_ = 0;
  uint32_t ip_ = 0;
};

// ---- bodies ----------------------------------------------------------------------------------------------------------
struct ScanEntry {
  std::string ssid;
  int rssi = -100;
  bool secure = true;
};
// 1 to 4 from the signal strength.
int signal_bars(int rssi_dbm);
// {"networks":[{"ssid":"..","bars":3,"locked":true}]}: hidden networks (empty name) left out, one entry per name (the strongest),
// strongest first, at most 24.
std::string networks_body(std::vector<ScanEntry> found);

// GET /api/state. `token_tail` is the last four characters of a saved token, "" for none; the token itself never leaves the panel.
struct StateInfo {
  std::string mode;         // "setup" or "lan"
  std::string product;      // "Gundam Tab"
  std::string panel_name;
  bool wifi_ok = false, ha_ok = false;
  std::string wifi_name;    // the home network the panel has joined, when wifi_ok (not a secret; the password is never sent)
  std::string token_tail;
  uint32_t generation = 0;  // of the saved profile
  bool signed_in = false;   // LAN mode: this browser has a valid session
  int seconds_left = 0;     // LAN mode: until the service turns itself off
};
std::string state_body(const StateInfo& s);

// POST /api/login: the status and the body for each outcome. 200 ok, 401 {"error":"wrong_pin","tries_left":n}, 423 "too_many_tries" (the
// service is now off), 409 "lan_off".
int login_status(LoginResult r);
std::string login_body(LoginResult r, int tries_left);

// The connection test to Home Assistant.
enum class HaTestError { None, NotHa, BadToken, Unreachable };
const char* ha_test_code(HaTestError e);   // "not_ha", "bad_token", "unreachable"
std::string ha_test_ok_body(const std::string& version, int areas, int devices, int entities);
std::string ha_test_error_body(HaTestError e);
// The `ha_version` of an auth_ok message; false when the message is not one.
bool parse_auth_ok(const char* msg, std::string& version);
// True when the message is Home Assistant's first one on the socket ({"type":"auth_required",...}).
bool is_auth_required(const char* msg);

}  // namespace hacore
