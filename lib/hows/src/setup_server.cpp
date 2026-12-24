#include "setup_server.h"

#include <DNSServer.h>
#include <ESPmDNS.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_heap_caps.h>

#include <atomic>

#include "branding.h"
#include "commit.h"
#include "device_list.h"
#include "ha_fetch.h"
#include "profile_store.h"
#include "setup_api.h"
#include "setup_flow.h"
#include "qr_decoder.h"
#include "setup_page.h"

namespace hows {

using namespace hacore;

// All of it lives behind this pointer so the headers above stay out of every file that includes setup_server.h.
struct SetupServer::Impl {
  DNSServer dns;
  WebServer web{80};
  bool lan = false;                  // LAN mode: on the home network, behind a PIN
  hacore::LanAuth* auth = nullptr;
  std::string mdns_host;
  WifiJoin join;
  std::vector<ScanEntry> scan;
  Storage* store = nullptr;
  bool ha_ok = false;
  uint32_t pages = 0;
  bool released = false;             // the page asked to let the phone go: connectivity checks now answer "online"
  bool start_join = false;           // set by the POST, acted on in poll() once the reply has gone out
  std::string join_ssid, join_pass;   // the test being run, until the radio has been told
  std::string pending_ssid, pending_pass;   // the same, until the test ends
  // What the person has tried and seen work. The commit saves these and nothing the page sends, so a commit cannot store a network or
  // a token that was never tested. They are wiped once saved.
  DeviceConfig verified;
  bool wifi_verified = false;
  Registry reg;                       // of the tested Home Assistant, for the device list
  std::vector<Candidate> cands;
  std::string weather;
  uint32_t committed_at = 0;          // millis() of the reply that confirmed the save; 0 before
  std::atomic<int> reason{-1};      // the radio's disconnect reason, handed from the event task to poll()
  std::atomic<bool> got_ip{false};
  WiFiEventId_t ev = 0;

  void json(int code, const std::string& body) {
    web.sendHeader("Cache-Control", "no-store");
    web.send(code, "application/json", body.c_str());
  }
  void reject(Reject r) { json(400, error_body(r)); }

  // The address the visitor used (the access point's, or the home network's in a development build), so a redirect stays on it.
  bool signed_in() { return lan && auth && auth->valid(session_cookie_from(web.header("Cookie").c_str()), millis()); }

  void on_login() {
    if (!lan || !auth) return json(404, "{\"error\":\"not_found\"}");
    std::string b, pin;
    if (!body(b)) return reject(Reject::BadJson);
    const Reject rj = parse_login(b.c_str(), pin);
    if (rj != Reject::None) return reject(rj);   // a typing mistake: not counted
    std::string cookie;
    int left = 0;
    const LoginResult r = auth->login(pin, millis(), cookie, &left);
    if (r == LoginResult::Ok) web.sendHeader("Set-Cookie", session_cookie_header(cookie, auth->seconds_left(millis())).c_str());
    Serial.printf("[lan] %8u ms  sign-in: %s\n", (unsigned)millis(), r == LoginResult::Ok ? "ok" : r == LoginResult::Wrong ? "wrong PIN" : r == LoginResult::TooMany ? "too many wrong PINs, service off" : "service off");
    json(login_status(r), login_body(r, left));
  }

  // The address the visitor used (the access point's, or the home network's in a development build), so a redirect stays on it.
  std::string home() { return std::string("http://") + web.client().localIP().toString().c_str() + "/"; }

  void do_scan() {
    scan.clear();
    const int n = WiFi.scanNetworks();
    for (int i = 0; i < n; i++) scan.push_back({WiFi.SSID(i).c_str(), (int)WiFi.RSSI(i), WiFi.encryptionType(i) != WIFI_AUTH_OPEN});
    WiFi.scanDelete();
    Serial.printf("[setup] scan: %d networks\n", n);
  }

  bool body(std::string& out) {
    if (!web.hasArg("plain")) return false;
    const String& s = web.arg("plain");
    if (s.length() > 4096) return false;
    out.assign(s.c_str(), s.length());
    return true;
  }

  void on_wifi_post() {
    std::string b, ssid, pass;
    if (!body(b)) return reject(Reject::BadJson);
    const Reject r = parse_wifi_request(b.c_str(), ssid, pass);
    if (r != Reject::None) return reject(r);
    // Reply first: joining can move the radio to the home network's channel, and the phone's link to the panel goes with it.
    join.begin(millis());
    join_ssid = pending_ssid = ssid;
    join_pass = pending_pass = pass;
    start_join = true;
    forget_verified();
    json(200, join.status_body());
  }

  void forget_verified() {
    ha_ok = false;
    wifi_verified = false;
    verified = DeviceConfig();
    reg = Registry();
    cands.clear();
    cands.shrink_to_fit();
    weather.clear();
  }

  uint32_t saved_generation() {
    Profile p;
    StoreInfo info;
    return store && profile_load(*store, p, &info) == LoadStatus::Ok ? info.generation : 0;
  }

  void run_join() {
    start_join = false;
    reason = -1;
    got_ip = false;
    WiFi.setAutoReconnect(false);
    WiFi.disconnect(false);
    WiFi.begin(join_ssid.c_str(), join_pass.empty() ? nullptr : join_pass.c_str());
    join_ssid.clear();
    join_pass.clear();
    Serial.printf("[setup] %8u ms  wifi: joining\n", (unsigned)millis());
  }

  void on_ha_post() {
    std::string b, url, token;
    if (!body(b)) return reject(Reject::BadJson);
    const Reject r = parse_ha_request(b.c_str(), url, token);
    if (r != Reject::None) return reject(r);
    if (WiFi.status() != WL_CONNECTED) return json(409, "{\"ok\":false,\"error\":\"no_wifi\"}");
    HaUrl u;
    if (!parse_ha_url(url, u) || u.tls) return reject(Reject::UrlInvalid);
    if (!wifi_verified) return json(409, "{\"ok\":false,\"error\":\"no_wifi\"}");
    std::string version;
    const HaTestError e = run_ha(u, url, token, version);
    if (e != HaTestError::None) return json(200, ha_test_error_body(e));
    json(200, ha_test_ok_body(version, (int)reg.areas.size(), (int)reg.devices.size(), (int)reg.entities.size()));
  }

  // The test itself: sign in, read the registries and the states, keep what the device list needs. On success the details count as tested.
  HaTestError run_ha(const HaUrl& u, const std::string& url, const std::string& token, std::string& version) {
    ha_ok = false;
    reg = Registry();
    std::vector<Capabilities> states;
    const FetchResult f = fetch_registries(u, token, reg, &states, true, [this] { if (!lan) dns.processNextRequest(); });
    if (f.error != HaTestError::None) {
      reg = Registry();
      return f.error;
    }
    version = f.version;
    cands = suggest(reg, states);
    weather.clear();
    for (const Capabilities& c : states)   // the clock screen's weather: the first weather entity that is reporting
      if (c.entity_id.rfind("weather.", 0) == 0 && c.state != "unavailable") { weather = c.entity_id; break; }
    verified.ha_url = url;
    verified.ha_token = token;
    ha_ok = true;
    return HaTestError::None;
  }

  void on_devices() {
    if (!ha_ok && lan) {   // from a computer the person never types the token: the saved details are used
      HaUrl u;
      std::string version;
      if (!parse_ha_url(verified.ha_url, u) || u.tls) return json(409, "{\"error\":\"bad_url\"}");
      const std::string url = verified.ha_url, token = verified.ha_token;
      const HaTestError e = run_ha(u, url, token, version);
      if (e != HaTestError::None) return json(409, std::string("{\"error\":\"") + ha_test_code(e) + "\"}");
    }
    if (!ha_ok) return json(409, "{\"error\":\"no_ha\"}");
    const DeviceList l = device_list(reg, cands, saved_generation());
    json(200, l.json);
  }

  void on_commit() {
    if (committed_at) return json(200, "{\"ok\":true}");   // a second tap: already saved
    if (!wifi_verified) return json(409, "{\"ok\":false,\"error\":\"no_wifi\"}");
    if (!ha_ok || !config_complete(verified)) return json(409, "{\"ok\":false,\"error\":\"no_ha\"}");
    std::string b;
    if (!body(b)) return reject(Reject::BadJson);
    const DeviceList l = device_list(reg, cands, 0);
    CommitRequest q;
    const Reject r = parse_commit(b.c_str(), l.offered, q);
    if (r != Reject::None) return reject(r);
    Profile p;
    if (!q.keep) p = make_profile(reg, cands, q, "", weather);
    const CommitResult c = !store ? CommitResult::ConfigFailed : q.keep ? apply_keep(*store, verified) : apply_commit(*store, verified, p, q.base_generation);
    Serial.printf("[setup] %8u ms  commit: %s%s, %u devices\n", (unsigned)millis(), c == CommitResult::Ok ? "saved" : commit_code(c), q.keep ? " (layout kept)" : "", (unsigned)p.entities.size());
    if (c != CommitResult::Ok) return json(c == CommitResult::Stale || c == CommitResult::ProfileTooNew || c == CommitResult::NoProfile ? 409 : 500, std::string("{\"ok\":false,\"error\":\"") + commit_code(c) + "\"}");
    forget_verified();
    committed_at = millis() | 1;
    json(200, "{\"ok\":true}");
  }

  void dispatch() {
    const std::string path = web.uri().c_str();
    Serial.printf("[setup] %8u ms  %s %s\n", (unsigned)millis(), web.method() == HTTP_GET ? "GET" : web.method() == HTTP_POST ? "POST" : "OTHER", path.c_str());
    if (path == "/" && web.hasHeader("User-Agent")) Serial.printf("[setup]              browser: %.100s\n", web.header("User-Agent").c_str());
    const std::string method = web.method() == HTTP_GET ? "GET" : web.method() == HTTP_POST ? "POST" : web.method() == HTTP_HEAD ? "HEAD" : "OTHER";
    const Route rt = route(method, path);
    if (lan && needs_session(rt) && !signed_in()) return json(401, "{\"error\":\"login\"}");
    switch (rt) {
      case Route::Page:
        pages++;
        web.sendHeader("Content-Encoding", "gzip");
        web.sendHeader("Cache-Control", "no-store");
        web.send_P(200, "text/html; charset=utf-8", (PGM_P)kSetupPageGz, kSetupPageGzLen);
        break;
      case Route::QrScript:
        web.sendHeader("Content-Encoding", "gzip");
        web.sendHeader("Cache-Control", "public, max-age=86400");   // it never changes between two builds
        web.send_P(200, "application/javascript", (PGM_P)kQrDecoderGz, kQrDecoderGzLen);
        break;
      case Route::ApiState: {
        StateInfo s;
        s.mode = lan ? "lan" : "setup";
        if (lan && auth) { s.signed_in = signed_in(); s.seconds_left = (int)auth->seconds_left(millis()); }
        s.product = brand::kProduct;
        s.wifi_ok = wifi_verified && WiFi.status() == WL_CONNECTED;
        if (s.wifi_ok) s.wifi_name = WiFi.SSID().c_str();
        s.ha_ok = ha_ok;
        s.generation = saved_generation();
        json(200, state_body(s));
        break;
      }
      case Route::ApiNetworks:
        if (lan) return json(409, "{\"error\":\"lan_wifi\"}");   // a scan would move the radio the panel is running on
        if (web.hasArg("rescan")) do_scan();
        json(200, networks_body(scan));
        break;
      case Route::ApiWifi:
        if (lan) return json(409, "{\"error\":\"lan_wifi\"}");   // joining another network would drop the panel; use the panel's own setup for that
        on_wifi_post();
        break;
      case Route::ApiWifiStatus:
        join.tick(millis());
        json(200, join.status_body());
        break;
      case Route::ApiHaTest: on_ha_post(); break;
      case Route::ApiDevices: on_devices(); break;
      case Route::ApiCommit: on_commit(); break;
      case Route::ApiLogin: on_login(); break;
      case Route::ApiPortalRelease:
        released = true;
        Serial.printf("[setup] %8u ms  portal released: connectivity checks now answer online\n", (unsigned)millis());
        json(200, "{\"released\":true}");
        break;
      case Route::ProbeApple:
      case Route::ProbeAndroid:
      case Route::ProbeWindows:
      case Route::ProbeWindowsNcsi:
        if (!released) {   // until then a check is how the phone finds the portal: send it to the page
          web.sendHeader("Location", home().c_str());
          web.sendHeader("Cache-Control", "no-store");
          web.send(302, "text/plain", "");
        } else {
          const ProbeReply pr = probe_reply(route(method, path));
          web.sendHeader("Cache-Control", "no-store");
          web.send(pr.status, pr.content_type, pr.body);
        }
        break;
      case Route::NoContent: web.send(204); break;
      case Route::Redirect:
        web.sendHeader("Location", home().c_str());
        web.sendHeader("Cache-Control", "no-store");
        web.send(302, "text/plain", "");
        break;
      case Route::NotFound: json(404, "{\"error\":\"not_found\"}"); break;
    }
  }
};

bool SetupServer::begin(const std::string& ssid, const std::string& password, hacore::Storage& store, bool captive_popup) {
  if (p_) end();
  p_ = new Impl;
  p_->store = &store;
  p_->released = !captive_popup;
  ssid_ = ssid;
  pass_ = password;
  WiFi.mode(WIFI_AP_STA);
  if (!WiFi.softAP(ssid.c_str(), password.c_str())) {
    Serial.println("[setup] the access point did not start");
    end();
    return false;
  }
  Impl* p = p_;
  p->ev = WiFi.onEvent([p](arduino_event_id_t id, arduino_event_info_t info) {
    if (id == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) p->reason = info.wifi_sta_disconnected.reason;
    else if (id == ARDUINO_EVENT_WIFI_STA_GOT_IP) p->got_ip = true;
    else if (id == ARDUINO_EVENT_WIFI_AP_STACONNECTED) Serial.printf("[setup] %8u ms  a phone joined the access point\n", (unsigned)millis());
    else if (id == ARDUINO_EVENT_WIFI_AP_STADISCONNECTED)
      Serial.printf("[setup] %8u ms  a phone left the access point (reason %d)\n", (unsigned)millis(), (int)info.wifi_ap_stadisconnected.reason);
  });
  p->dns.setErrorReplyCode(DNSReplyCode::NoError);
  p->dns.start(53, "*", WiFi.softAPIP());
  p->web.onNotFound([p] { p->dispatch(); });
  p->web.on("/", [p] { p->dispatch(); });
  p->web.on("/qr.js", [p] { p->dispatch(); });
  p->web.on("/api/portal/release", HTTP_ANY, [p] { p->dispatch(); });
  p->web.on("/api/state", [p] { p->dispatch(); });
  p->web.on("/api/networks", [p] { p->dispatch(); });
  p->web.on("/api/wifi", HTTP_ANY, [p] { p->dispatch(); });
  p->web.on("/api/wifi/status", [p] { p->dispatch(); });
  p->web.on("/api/ha/test", HTTP_ANY, [p] { p->dispatch(); });
  p->web.on("/api/devices", [p] { p->dispatch(); });
  p->web.on("/api/commit", HTTP_ANY, [p] { p->dispatch(); });
  p->web.on("/api/login", HTTP_ANY, [p] { p->dispatch(); });
  static const char* kHeaders[] = {"User-Agent", "Cookie"};
  p->web.collectHeaders(kHeaders, 2);
  p->web.begin();
  p->do_scan();
  Serial.printf("[setup] access point up, %d KB internal free\n", (int)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
  return true;
}

bool SetupServer::begin_lan(hacore::Storage& store, const hacore::DeviceConfig& saved, hacore::LanAuth& auth) {
  if (p_) end();
  if (WiFi.status() != WL_CONNECTED) return false;
  p_ = new Impl;
  Impl* p = p_;
  p->lan = true;
  p->auth = &auth;
  p->store = &store;
  p->released = true;
  p->verified = saved;      // the network is the one the panel is on; the Home Assistant details are read, not typed
  p->wifi_verified = true;
  p->web.onNotFound([p] { p->dispatch(); });
  for (const char* path : {"/", "/qr.js", "/api/state", "/api/networks", "/api/wifi", "/api/wifi/status", "/api/ha/test", "/api/devices", "/api/commit", "/api/login"})
    p->web.on(path, HTTP_ANY, [p] { p->dispatch(); });
  static const char* kHeaders[] = {"User-Agent", "Cookie"};
  p->web.collectHeaders(kHeaders, 2);
  p->web.begin();
  uint8_t mac[6];
  WiFi.macAddress(mac);
  std::string suffix = mac_suffix(mac);
  for (char& c : suffix) c = (char)tolower((unsigned char)c);
  p->mdns_host = std::string(brand::kHostPrefix) + suffix;
  if (MDNS.begin(p->mdns_host.c_str())) MDNS.addService("http", "tcp", 80);
  Serial.printf("[lan] up, %d KB internal free\n", (int)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
  return true;
}

bool SetupServer::lan_active() const { return p_ && p_->lan && p_->auth && p_->auth->on(millis()); }
std::string SetupServer::lan_host() const { return p_ && p_->lan ? p_->mdns_host + ".local" : ""; }

void SetupServer::poll() {
  if (!p_) return;
  if (p_->lan) {
    p_->web.handleClient();
    return;
  }
  p_->dns.processNextRequest();
  p_->web.handleClient();
  if (p_->start_join) p_->run_join();
  const int r = p_->reason.exchange(-1);
  if (r >= 0) {
    p_->join.on_disconnect(r);
    Serial.printf("[setup] wifi: disconnect reason %d -> %s\n", r, join_state_code(p_->join.state()));
  }
  if (p_->got_ip.exchange(false)) {
    const bool ours = p_->join.state() == JoinState::Joining && !p_->pending_ssid.empty();   // not a join made outside the page
    p_->join.on_connected(WiFi.RSSI(), (uint32_t)WiFi.localIP());
    if (ours) {
      p_->verified.wifi_ssid = p_->pending_ssid;
      p_->verified.wifi_pass = p_->pending_pass;
      p_->wifi_verified = true;
    }
    Serial.printf("[setup] %8u ms  wifi: joined, signal %d dBm, channel %d\n", (unsigned)millis(), (int)WiFi.RSSI(), (int)WiFi.channel());
  }
  const JoinState before = p_->join.state();
  p_->join.tick(millis());
  if (before == JoinState::Joining && p_->join.state() == JoinState::Timeout) Serial.println("[setup] wifi: timed out");
  if (p_->join.finished() && p_->join.state() != JoinState::Ok && WiFi.status() != WL_CONNECTED) WiFi.disconnect(false);   // stop retrying
}

void SetupServer::end() {
  if (!p_) return;
  if (p_->lan) {
    p_->web.stop();
    MDNS.end();
    delete p_;
    p_ = nullptr;
    return;
  }
  WiFi.removeEvent(p_->ev);
  p_->web.stop();
  p_->dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_OFF);
  delete p_;
  p_ = nullptr;
}

IPAddress SetupServer::ap_ip() const { return WiFi.softAPIP(); }
int SetupServer::stations() const { return WiFi.softAPgetStationNum(); }
uint32_t SetupServer::page_loads() const { return p_ ? p_->pages : 0; }
bool SetupServer::committed() const { return p_ && p_->committed_at && millis() - p_->committed_at > 1500; }

}  // namespace hows
