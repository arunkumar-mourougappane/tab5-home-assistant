#include "setup_flow.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "json_alloc.h"

namespace hacore {

namespace {

// 128 short, easy to read aloud and to tell apart; no word is a part of another and none ends in a digit or a hyphen.
const char* const kWords[] = {
    "acorn",  "amber",  "anchor", "apple",  "arrow",  "aspen",  "badge",  "baker",  "beach",  "berry",  "birch",  "blaze",
    "bloom",  "bolt",   "brook",  "cabin",  "candle", "canyon", "cedar",  "chess",  "cider",  "cliff",  "cloud",  "clover",
    "cobalt", "comet",  "coral",  "crane",  "daisy",  "delta",  "denim",  "dune",   "eagle",  "ember",  "fable",  "falcon",
    "fern",   "field",  "finch",  "flame",  "forest", "frost",  "garden", "garnet", "glade",  "globe",  "grain",  "grove",
    "harbor", "hazel",  "heron",  "honey",  "island", "ivory",  "jade",   "jasper", "kettle", "lagoon", "lamp",   "lantern",
    "larch",  "lemon",  "lilac",  "linen",  "lotus",  "maple",  "marble", "meadow", "mint",   "moss",   "nectar", "oasis",
    "olive",  "onyx",   "orchid", "otter",  "paper",  "pearl",  "pebble", "pepper", "pine",   "plum",   "pond",   "poppy",
    "quartz", "quill",  "rabbit", "raven",  "reef",   "ridge",  "river",  "robin",  "saffron","sage",   "sand",   "shore",
    "silver", "slate",  "snow",   "spruce", "stone",  "storm",  "sunny",  "swift",  "tulip",  "tundra", "valley", "velvet",
    "violet", "walnut", "willow", "winter", "wren",   "zephyr", "zinc",   "ripple", "meteor", "morning","harvest",
    "pocket", "copper", "breeze", "mosaic", "cinder", "lunar",  "pillar", "tiger",  "orbit",
};
static_assert(sizeof(kWords) / sizeof(kWords[0]) == 128, "the word list has to be 128 long");

}  // namespace

size_t ap_word_count() { return sizeof(kWords) / sizeof(kWords[0]); }

std::string mac_suffix(const uint8_t mac[6]) {
  char b[8];
  snprintf(b, sizeof b, "%02X%02X", mac[4], mac[5]);
  return b;
}

std::string generate_ap_password(const std::function<uint32_t()>& rnd) {
  const uint32_t r = rnd();   // 7 + 7 + 7 bits for the words, the rest for the number
  const uint32_t extra = rnd();
  char b[48];
  snprintf(b, sizeof b, "%s-%s-%s-%02u", kWords[r & 127], kWords[(r >> 7) & 127], kWords[(r >> 14) & 127], (unsigned)(extra % 100));
  return b;
}

Route route(const std::string& method, const std::string& path) {
  const bool get = method == "GET" || method == "HEAD";
  const bool post = method == "POST";
  if (path == "/") return get ? Route::Page : Route::NotFound;
  if (path == "/qr.js") return get ? Route::QrScript : Route::NotFound;
  if (path == "/api/state") return get ? Route::ApiState : Route::NotFound;
  if (path == "/api/networks") return get ? Route::ApiNetworks : Route::NotFound;
  if (path == "/api/wifi") return post ? Route::ApiWifi : Route::NotFound;
  if (path == "/api/wifi/status") return get ? Route::ApiWifiStatus : Route::NotFound;
  if (path == "/api/ha/test") return post ? Route::ApiHaTest : Route::NotFound;
  if (path == "/api/devices") return get ? Route::ApiDevices : Route::NotFound;
  if (path == "/api/commit") return post ? Route::ApiCommit : Route::NotFound;
  if (path == "/api/login") return post ? Route::ApiLogin : Route::NotFound;
  if (path == "/api/portal/release") return post ? Route::ApiPortalRelease : Route::NotFound;
  if (get && (path == "/hotspot-detect.html" || path == "/library/test/success.html")) return Route::ProbeApple;
  if (get && (path == "/generate_204" || path == "/gen_204")) return Route::ProbeAndroid;
  if (get && path == "/connecttest.txt") return Route::ProbeWindows;
  if (get && path == "/ncsi.txt") return Route::ProbeWindowsNcsi;
  if (path == "/favicon.ico") return Route::NoContent;
  if (path.rfind("/api/", 0) == 0 || path == "/api") return Route::NotFound;
  return get ? Route::Redirect : Route::NotFound;   // /generate_204, /hotspot-detect.html, /connecttest.txt, /ncsi.txt, anything else
}

bool needs_session(Route r) {
  switch (r) {
    case Route::ApiNetworks:
    case Route::ApiWifi:
    case Route::ApiWifiStatus:
    case Route::ApiHaTest:
    case Route::ApiDevices:
    case Route::ApiCommit:
    case Route::ApiPortalRelease:
      return true;
    default: return false;
  }
}

ProbeReply probe_reply(Route probe) {
  switch (probe) {
    case Route::ProbeApple: return {200, "text/html", "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>"};
    case Route::ProbeWindows: return {200, "text/plain", "Microsoft Connect Test"};
    case Route::ProbeWindowsNcsi: return {200, "text/plain", "Microsoft NCSI"};
    default: return {204, "text/plain", ""};   // Android: no content
  }
}

const char* join_state_code(JoinState s) {
  switch (s) {
    case JoinState::Idle: return "idle";
    case JoinState::Joining: return "joining";
    case JoinState::Ok: return "ok";
    case JoinState::BadPassword: return "bad_password";
    case JoinState::NotFound: return "not_found";
    case JoinState::Timeout: return "timeout";
  }
  return "idle";
}

JoinState join_state_for_reason(int reason) {
  switch (reason) {
    case 14:    // MIC_FAILURE
    case 15:    // 4WAY_HANDSHAKE_TIMEOUT
    case 202:   // AUTH_FAIL
    case 204:   // HANDSHAKE_TIMEOUT
      return JoinState::BadPassword;
    case 201:   // NO_AP_FOUND
    case 211:   // NO_AP_FOUND_IN_RSSI_THRESHOLD
    case 212:   // NO_AP_FOUND_IN_AUTHMODE_THRESHOLD
    case 213:   // NO_AP_FOUND_W_COMPATIBLE_SECURITY
      return JoinState::NotFound;
    default:
      return JoinState::Joining;
  }
}

void WifiJoin::begin(uint32_t now_ms) {
  state_ = JoinState::Joining;
  started_ = now_ms;
  rssi_ = 0;
  ip_ = 0;
}

void WifiJoin::on_disconnect(int reason) {
  if (state_ != JoinState::Joining) return;
  const JoinState s = join_state_for_reason(reason);
  if (s != JoinState::Joining) state_ = s;
}

void WifiJoin::on_connected(int rssi_dbm, uint32_t ip_be) {
  if (state_ != JoinState::Joining) return;
  state_ = JoinState::Ok;
  rssi_ = rssi_dbm;
  ip_ = ip_be;
}

void WifiJoin::tick(uint32_t now_ms) {
  if (state_ == JoinState::Joining && now_ms - started_ >= kTimeoutMs) state_ = JoinState::Timeout;
}

std::string WifiJoin::status_body() const {
  PsDoc d;
  d["state"] = join_state_code(state_);
  if (state_ == JoinState::Ok) {
    char ip[20];
    snprintf(ip, sizeof ip, "%u.%u.%u.%u", (unsigned)(ip_ & 255), (unsigned)((ip_ >> 8) & 255), (unsigned)((ip_ >> 16) & 255), (unsigned)(ip_ >> 24));
    d["ip"] = ip;
    d["bars"] = signal_bars(rssi_);
  }
  std::string s;
  serializeJson(d, s);
  return s;
}

int signal_bars(int rssi) {
  if (rssi >= -55) return 4;
  if (rssi >= -65) return 3;
  if (rssi >= -75) return 2;
  return 1;
}

std::string networks_body(std::vector<ScanEntry> found) {
  std::vector<ScanEntry> out;
  for (ScanEntry& e : found) {
    if (e.ssid.empty()) continue;
    auto it = std::find_if(out.begin(), out.end(), [&](const ScanEntry& o) { return o.ssid == e.ssid; });
    if (it == out.end()) out.push_back(std::move(e));
    else if (e.rssi > it->rssi) *it = std::move(e);
  }
  std::stable_sort(out.begin(), out.end(), [](const ScanEntry& a, const ScanEntry& b) { return a.rssi > b.rssi; });
  if (out.size() > 24) out.resize(24);
  PsDoc d;
  JsonArray arr = d["networks"].to<JsonArray>();
  for (const ScanEntry& e : out) {
    JsonObject o = arr.add<JsonObject>();
    o["ssid"] = e.ssid;
    o["bars"] = signal_bars(e.rssi);
    o["locked"] = e.secure;
  }
  std::string s;
  serializeJson(d, s);
  return s;
}

std::string state_body(const StateInfo& s) {
  PsDoc d;
  d["mode"] = s.mode;
  d["product"] = s.product;
  d["name"] = s.panel_name;
  JsonObject steps = d["steps"].to<JsonObject>();
  steps["wifi"] = s.wifi_ok;
  steps["ha"] = s.ha_ok;
  if (s.wifi_ok && !s.wifi_name.empty()) d["wifi_name"] = s.wifi_name;
  d["token_saved"] = !s.token_tail.empty();
  if (!s.token_tail.empty()) d["token_tail"] = s.token_tail;
  d["generation"] = s.generation;
  if (s.mode == "lan") {
    d["signed_in"] = s.signed_in;
    d["seconds_left"] = s.seconds_left;
  }
  std::string out;
  serializeJson(d, out);
  return out;
}

int login_status(LoginResult r) {
  switch (r) {
    case LoginResult::Ok: return 200;
    case LoginResult::Wrong: return 401;
    case LoginResult::TooMany: return 423;
    case LoginResult::Off: return 409;
  }
  return 401;
}

std::string login_body(LoginResult r, int tries_left) {
  switch (r) {
    case LoginResult::Ok: return "{\"ok\":true}";
    case LoginResult::Wrong: return "{\"ok\":false,\"error\":\"wrong_pin\",\"tries_left\":" + std::to_string(tries_left) + "}";
    case LoginResult::TooMany: return "{\"ok\":false,\"error\":\"too_many_tries\"}";
    case LoginResult::Off: return "{\"ok\":false,\"error\":\"lan_off\"}";
  }
  return "{\"ok\":false}";
}

const char* ha_test_code(HaTestError e) {
  switch (e) {
    case HaTestError::NotHa: return "not_ha";
    case HaTestError::BadToken: return "bad_token";
    case HaTestError::Unreachable: return "unreachable";
    case HaTestError::None: break;
  }
  return "none";
}

std::string ha_test_ok_body(const std::string& version, int areas, int devices, int entities) {
  PsDoc d;
  d["ok"] = true;
  d["version"] = version;
  d["areas"] = areas;
  d["devices"] = devices;
  d["entities"] = entities;
  std::string s;
  serializeJson(d, s);
  return s;
}

std::string ha_test_error_body(HaTestError e) {
  PsDoc d;
  d["ok"] = false;
  d["error"] = ha_test_code(e);
  std::string s;
  serializeJson(d, s);
  return s;
}

bool parse_auth_ok(const char* msg, std::string& version) {
  if (!msg) return false;
  JsonDocument filter;
  filter["type"] = true;
  filter["ha_version"] = true;
  PsDoc d;
  if (deserializeJson(d, msg, DeserializationOption::Filter(filter))) return false;
  const char* t = d["type"] | "";
  if (strcmp(t, "auth_ok") != 0) return false;
  version = d["ha_version"] | "";
  if (version.size() > 32) version.resize(32);
  return true;
}

bool is_auth_required(const char* msg) {
  if (!msg) return false;
  JsonDocument filter;
  filter["type"] = true;
  PsDoc d;
  if (deserializeJson(d, msg, DeserializationOption::Filter(filter))) return false;
  return strcmp(d["type"] | "", "auth_required") == 0;
}

}  // namespace hacore
