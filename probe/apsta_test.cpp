// Access point and station at the same time on the Tab5's radio (the ESP32-C6 behind esp_hosted). A throwaway check, env:apsta.
//
// What it does, all on the serial port (nothing on the screen, no address, name or token is printed):
//   1. starts an access point and joins the home network from include/secrets.h at the same time (WIFI_AP_STA);
//   2. prints the channel the access point was on before the join and after it, and the station's channel (a single radio has one channel);
//   3. every 5 s asks Home Assistant's /api/ without a token over the station side (401 means "reachable", that is what is wanted),
//      with the number of phones on the access point beside it;
//   4. serves "ok" at http://192.168.4.1/ping on the access point side, and says when somebody fetches it (join the test network from a phone,
//      open that address, and watch step 3 keep working);
//   5. once, scans for networks with both up, and says whether the station and the channel survived it; and again whenever a phone
//      opens http://192.168.4.1/scan, with the phone on the access point (the case that matters for the setup page).
// It ends with one SUMMARY line after 150 s and then keeps running so a phone can still be tried.
#include <Arduino.h>
#include <HTTPClient.h>
#include <M5Unified.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_wifi.h>

#include "applog.h"
#include "secrets.h"

namespace {
WebServer g_web(80);
String g_ap_pass;
uint32_t g_pings = 0;
int g_get_ok = 0, g_get_bad = 0, g_get_ok_with_phone = 0;

int channel() {
  uint8_t primary = 0;
  wifi_second_chan_t second;
  esp_wifi_get_channel(&primary, &second);
  return primary;
}

// 401 or 200 from Home Assistant's /api/ both prove the station side carries traffic.
bool ha_get(int* code, uint32_t* ms) {
  HTTPClient http;
  http.setTimeout(5000);
  const uint32_t t0 = millis();
  http.begin(String(HA_URL) + "api/");
  *code = http.GET();
  http.end();
  *ms = millis() - t0;
  return *code == 401 || *code == 200;
}
}  // namespace

void setup() {
  applog::begin();
  auto cfg = M5.config();
  M5.begin(cfg);   // powers the radio module
  delay(1000);

#ifdef APSTA_PASS   // a fixed password for this throwaway test network, so a phone that saved it rejoins after every reboot
  g_ap_pass = APSTA_PASS;
#else
  char pw[9];
  snprintf(pw, sizeof pw, "%08x", (unsigned)esp_random());
  g_ap_pass = pw;
#endif

  WiFi.mode(WIFI_AP_STA);
  const bool ap = WiFi.softAP("Gundam-APSTA-Test", g_ap_pass.c_str());
  LOGI("apsta", "access point %s, channel %d, address %s", ap ? "up" : "FAILED", channel(), WiFi.softAPIP().toString().c_str());
  LOGI("apsta", "test network Gundam-APSTA-Test, password %s", g_ap_pass.c_str());   // a throwaway password for a test network
  const int ap_channel_before = channel();

  const uint32_t t0 = millis();
#ifndef APSTA_NO_JOIN   // -DAPSTA_NO_JOIN: stay as the setup page is before the home network is joined (access point alone on its own channel)
  WiFi.begin(WIFI_SSID_VALUE, WIFI_PASS_VALUE);
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) delay(100);
#endif
  const bool sta = WiFi.status() == WL_CONNECTED;
  LOGI("apsta", "station %s after %u ms, signal %d dBm, channel %d (access point was on %d)", sta ? "joined" : "NOT JOINED",
       (unsigned)(millis() - t0), sta ? (int)WiFi.RSSI() : 0, channel(), ap_channel_before);
  LOGI("apsta", "both up: mode %d, access point phones %d", (int)WiFi.getMode(), WiFi.softAPgetStationNum());

  g_web.on("/ping", []() {
    g_pings++;
    LOGI("apsta", "ping from a phone on the access point (%u so far)", (unsigned)g_pings);
    g_web.send(200, "text/plain", "ok");
  });
  // A scan on request, with a phone on the access point: does the phone stay, does the channel move, does the station survive?
  g_web.on("/scan", []() {
    const int phones0 = WiFi.softAPgetStationNum(), ch0 = channel();
    LOGI("apsta", "scan asked for by a phone: phones %d, channel %d", phones0, ch0);
    const uint32_t s0 = millis();
    const int n = WiFi.scanNetworks();
    const uint32_t took = millis() - s0;
    WiFi.scanDelete();
    LOGI("apsta", "scan done: %d networks in %u ms, station %s, channel %d -> %d, phones %d -> %d", n, (unsigned)took,
         WiFi.status() == WL_CONNECTED ? "still joined" : "not joined", ch0, channel(), phones0, WiFi.softAPgetStationNum());
    g_web.send(200, "text/plain", String("scan done: ") + n + " networks in " + took + " ms");   // may never arrive if the phone was dropped
  });
  g_web.begin();

  // One scan with both up: scanning leaves the home channel for a moment.
  if (sta) {
    const int ch0 = channel();
    const uint32_t s0 = millis();
    const int n = WiFi.scanNetworks();
    LOGI("apsta", "scan with both up: %d networks in %u ms, station %s, channel %d -> %d", n, (unsigned)(millis() - s0),
         WiFi.status() == WL_CONNECTED ? "still joined" : "not joined", ch0, channel());
    WiFi.scanDelete();
  }
}

void loop() {
  static uint32_t last = 0, n = 0;
  static bool summed = false;
  g_web.handleClient();
  if (millis() - last < 5000) return;
  last = millis();
  n++;
  int code = 0;
  uint32_t ms = 0;
#ifdef APSTA_NO_JOIN
  LOGI("apsta", "#%u no home network joined (by design), channel %d, phones on the access point %d", (unsigned)n, channel(), WiFi.softAPgetStationNum());
  return;
#endif
  const bool ok = ha_get(&code, &ms);
  const int phones = WiFi.softAPgetStationNum();
  (ok ? g_get_ok : g_get_bad)++;
  if (ok && phones > 0) g_get_ok_with_phone++;
  LOGI("apsta", "#%u home network request: %s (HTTP %d, %u ms), signal %d dBm, channel %d, phones on the access point %d", (unsigned)n,
       ok ? "ok" : "FAILED", code, (unsigned)ms, (int)WiFi.RSSI(), channel(), phones);
  if (!summed && n >= 30) {
    summed = true;
    LOGI("apsta", "SUMMARY: station ok %d, failed %d, ok while a phone was on the access point %d, pings %u, mode %d", g_get_ok, g_get_bad,
         g_get_ok_with_phone, (unsigned)g_pings, (int)WiFi.getMode());
  }
}
