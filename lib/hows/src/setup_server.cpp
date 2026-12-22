#include "setup_server.h"

#include <DNSServer.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_heap_caps.h>

#include <atomic>

#include "ha_fetch.h"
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
  WifiJoin join;
  std::vector<ScanEntry> scan;
  bool ha_ok = false;
  uint32_t pages = 0;
  bool released = false;             // the page asked to let the phone go: connectivity checks now answer "online"
  bool start_join = false;           // set by the POST, acted on in poll() once the reply has gone out
  std::string join_ssid, join_pass;
  std::atomic<int> reason{-1};      // the radio's disconnect reason, handed from the event task to poll()
  std::atomic<bool> got_ip{false};
  WiFiEventId_t ev = 0;

  void json(int code, const std::string& body) {
    web.sendHeader("Cache-Control", "no-store");
    web.send(code, "application/json", body.c_str());
  }
  void reject(Reject r) { json(400, error_body(r)); }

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
    join_ssid = ssid;
    join_pass = pass;
    start_join = true;
    ha_ok = false;
    json(200, join.status_body());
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
    Registry reg;
    const FetchResult f = fetch_registries(u, token, reg, nullptr, true, [this] { dns.processNextRequest(); });
    ha_ok = f.error == HaTestError::None;
    if (!ha_ok) return json(200, ha_test_error_body(f.error));
    json(200, ha_test_ok_body(f.version, (int)reg.areas.size(), (int)reg.devices.size(), (int)reg.entities.size()));
  }

  void dispatch() {
    const std::string path = web.uri().c_str();
    Serial.printf("[setup] %8u ms  %s %s\n", (unsigned)millis(), web.method() == HTTP_GET ? "GET" : web.method() == HTTP_POST ? "POST" : "OTHER", path.c_str());
    if (path == "/" && web.hasHeader("User-Agent")) Serial.printf("[setup]              browser: %.100s\n", web.header("User-Agent").c_str());
    const std::string method = web.method() == HTTP_GET ? "GET" : web.method() == HTTP_POST ? "POST" : web.method() == HTTP_HEAD ? "HEAD" : "OTHER";
    switch (route(method, path)) {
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
        s.mode = "setup";
        s.product = "Gundam Tab";
        s.wifi_ok = join.state() == JoinState::Ok && WiFi.status() == WL_CONNECTED;
        if (s.wifi_ok) s.wifi_name = WiFi.SSID().c_str();
        s.ha_ok = ha_ok;
        json(200, state_body(s));
        break;
      }
      case Route::ApiNetworks:
        if (web.hasArg("rescan")) do_scan();
        json(200, networks_body(scan));
        break;
      case Route::ApiWifi: on_wifi_post(); break;
      case Route::ApiWifiStatus:
        join.tick(millis());
        json(200, join.status_body());
        break;
      case Route::ApiHaTest: on_ha_post(); break;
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

bool SetupServer::begin(const std::string& ssid, const std::string& password, bool captive_popup) {
  if (p_) end();
  p_ = new Impl;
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
  static const char* kHeaders[] = {"User-Agent"};
  p->web.collectHeaders(kHeaders, 1);
  p->web.begin();
  p->do_scan();
  Serial.printf("[setup] access point up, %d KB internal free\n", (int)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
  return true;
}

void SetupServer::poll() {
  if (!p_) return;
  p_->dns.processNextRequest();
  p_->web.handleClient();
  if (p_->start_join) p_->run_join();
  const int r = p_->reason.exchange(-1);
  if (r >= 0) {
    p_->join.on_disconnect(r);
    Serial.printf("[setup] wifi: disconnect reason %d -> %s\n", r, join_state_code(p_->join.state()));
  }
  if (p_->got_ip.exchange(false)) {
    p_->join.on_connected(WiFi.RSSI(), (uint32_t)WiFi.localIP());
    Serial.printf("[setup] %8u ms  wifi: joined, signal %d dBm, channel %d\n", (unsigned)millis(), (int)WiFi.RSSI(), (int)WiFi.channel());
  }
  const JoinState before = p_->join.state();
  p_->join.tick(millis());
  if (before == JoinState::Joining && p_->join.state() == JoinState::Timeout) Serial.println("[setup] wifi: timed out");
  if (p_->join.finished() && p_->join.state() != JoinState::Ok && WiFi.status() != WL_CONNECTED) WiFi.disconnect(false);   // stop retrying
}

void SetupServer::end() {
  if (!p_) return;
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

}  // namespace hows
