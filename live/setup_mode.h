#pragma once
// Setup mode: the panel's own Wi-Fi network, the setup page, and the screens that tell the person what to do (docs/design/07-provisioning.md,
// boards B1 to B3). Drawn straight on the display with M5GFX, before LVGL starts; the real screens are M3d. Used by the panel at start-up when it
// holds no Wi-Fi or Home Assistant details (home_main.cpp) and by the setup-only test build (setup_main.cpp). Serial lines start with [setup]; the
// access point's password is not printed.
#include <Arduino.h>
#include <M5Unified.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_random.h>

#include <string>

#include "branding.h"
#include "setup_flow.h"
#include "setup_server.h"

namespace live {
namespace setup_mode {
inline hows::SetupServer g_srv;
inline uint32_t g_last = 0;
inline int g_shown = -1;   // which screen is up: 1 waiting for a phone, 2 phone joined, 3 the page is open

inline constexpr uint32_t kBg = 0x05070B, kText = 0xEAF0F7, kMuted = 0x9AA9BA, kBlue = 0x5AB0FF, kGreen = 0x2FA866, kCard = 0x0E141C, kEdge = 0x243242;

// docs/design/07-provisioning.md section 2, mockup boards B1 and B2.
inline void badge(int x, int y, int n, bool done, bool dim) {
  auto& d = M5.Display;
  d.fillCircle(x + 26, y + 26, 26, done ? kGreen : dim ? kEdge : kBlue);
  d.setTextColor(dim ? kMuted : kBg, done ? kGreen : dim ? kEdge : kBlue);
  if (done) {   // a check mark drawn as two thick strokes inside the solid green circle
    const int cx = x + 26, cy = y + 26;
    d.drawWideLine(cx - 13, cy + 1, cx - 4, cy + 10, 2.5f, kBg);
    d.drawWideLine(cx - 4, cy + 10, cx + 14, cy - 10, 2.5f, kBg);
    return;
  }
  d.setFont(&fonts::DejaVu24);
  d.setTextDatum(middle_center);
  d.drawString(String(n), x + 26, y + 26);
  d.setTextDatum(top_left);
}
inline void text(int x, int y, const char* s, const lgfx::IFont* f, uint32_t color) {
  auto& d = M5.Display;
  d.setFont(f);
  d.setTextColor(color, kBg);
  d.setCursor(x, y);
  d.print(s);
}
inline void box(int x, int y, int w, int h) {
  auto& d = M5.Display;
  d.fillRoundRect(x, y, w, h, 14, kCard);
  d.drawRoundRect(x, y, w, h, 14, kEdge);
}
inline void qr_card(const char* data, int version, const char* caption) {
  auto& d = M5.Display;
  d.fillRoundRect(840, 130, 368, 368, 20, TFT_WHITE);
  d.qrcode(data, 860, 150, 328, version);
  d.setTextDatum(top_center);
  d.setFont(&fonts::DejaVu18);
  d.setTextColor(kMuted, kBg);
  d.drawString(caption, 1024, 514);
  d.setTextDatum(top_left);
}
// A message in the middle of the screen: the check badge (or none) above a headline and one line under it.
inline void centered(const char* headline, const char* detail, bool check) {
  auto& d = M5.Display;
  d.fillScreen(kBg);
  if (check) badge(640 - 26, 230, 0, true, false);
  d.setTextDatum(middle_center);
  d.setFont(&fonts::DejaVu40);
  d.setTextColor(kText, kBg);
  d.drawString(headline, 640, 360);
  if (detail) {
    d.setFont(&fonts::DejaVu24);
    d.setTextColor(kMuted, kBg);
    d.drawString(detail, 640, 420);
  }
  d.setTextDatum(top_left);
}
inline void status(const char* s) {
  auto& d = M5.Display;
  d.fillCircle(84, 664, 9, kBlue);
  text(108, 650, s, &fonts::DejaVu24, TFT_LIGHTGRAY);
}

inline void draw(int screen) {
  auto& d = M5.Display;
  d.fillScreen(kBg);
  const std::string ssid = g_srv.ssid(), pass = g_srv.password();
  char buf[96];
  if (screen == 1) {
    text(72, 36, "SETUP  -  STEP 1 OF 3", &fonts::DejaVu18, kMuted);
    text(72, 70, "Set up this panel from your phone", &fonts::DejaVu40, kText);
    badge(72, 150, 1, false, false);
    text(148, 156, "Scan the code to join this Wi-Fi network", &fonts::DejaVu24, kText);
    box(148, 204, 640, 108);
    snprintf(buf, sizeof buf, "Network   %s", ssid.c_str());
    text(172, 222, buf, &fonts::DejaVu24, kText);
    snprintf(buf, sizeof buf, "Password  %s", pass.c_str());
    text(172, 264, buf, &fonts::DejaVu24, kText);
    text(148, 328, "Or join it by hand in your phone's Wi-Fi settings.", &fonts::DejaVu18, kMuted);
    badge(72, 400, 2, false, true);
    text(148, 414, "Open the setup page in your browser", &fonts::DejaVu24, kMuted);
    badge(72, 480, 3, false, true);
    text(148, 494, "Finish setup there", &fonts::DejaVu24, kMuted);
    const std::string q = "WIFI:T:WPA;S:" + ssid + ";P:" + pass + ";;";
    qr_card(q.c_str(), 6, "Join the Wi-Fi network");
    status("Waiting for a phone to join");
  } else if (screen == 2) {
    text(72, 36, "SETUP  -  STEP 2 OF 3", &fonts::DejaVu18, kMuted);
    text(72, 70, "Phone connected. Now open the setup page", &fonts::DejaVu40, kText);
    badge(72, 150, 1, true, false);
    snprintf(buf, sizeof buf, "Phone joined %s", ssid.c_str());
    text(148, 164, buf, &fonts::DejaVu24, kMuted);
    badge(72, 226, 2, false, false);
    text(148, 220, "Scan this code with your camera, or type", &fonts::DejaVu24, kText);
    text(148, 254, "the address in Safari or Chrome", &fonts::DejaVu24, kText);
    box(148, 306, 520, 70);
    text(172, 325, "http://192.168.4.1", &fonts::DejaVu24, kText);
    text(148, 396, "Nothing pops up on your phone. That is normal.", &fonts::DejaVu18, kMuted);
    badge(72, 480, 3, false, true);
    text(148, 494, "Finish setup there", &fonts::DejaVu24, kMuted);
    qr_card("http://192.168.4.1/", 3, "Open the setup page");
    status("Waiting for the page to open");
  } else {
    text(72, 36, "SETUP  -  STEP 3 OF 3", &fonts::DejaVu18, kMuted);
    text(72, 70, "Someone is setting up this panel", &fonts::DejaVu40, kText);
    badge(72, 170, 1, true, false);
    text(148, 184, "Phone joined the Wi-Fi network", &fonts::DejaVu24, kMuted);
    badge(72, 250, 2, true, false);
    text(148, 264, "Setup page open in a browser", &fonts::DejaVu24, kMuted);
    badge(72, 330, 3, false, false);
    text(148, 344, "Finish setup in the browser", &fonts::DejaVu24, kText);
    text(72, 470, "You can walk away. Setup carries on there.", &fonts::DejaVu24, kMuted);
  }
}

inline int screen_now() {
  if (g_srv.stations() == 0) return 1;
  return g_srv.page_loads() ? 3 : 2;
}

// Starts the access point and the first screen. False when the access point did not start. A commit saves through `store`.
inline bool begin(hacore::Storage& store) {
  uint8_t mac[6];
  WiFi.mode(WIFI_AP_STA);   // the address belongs to the Wi-Fi radio (the ESP32-C6), so it is known only once that is started
  for (int i = 0; i < 40; i++) {   // up to 2 s
    WiFi.softAPmacAddress(mac);
    if (mac[4] | mac[5]) break;
    delay(50);
  }
  const std::string ssid = std::string(brand::kApPrefix) + hacore::mac_suffix(mac);
  const std::string pass = hacore::generate_ap_password([] { return esp_random(); });
  Serial.printf("[setup] starting %s\n", ssid.c_str());
#ifdef SETUP_CAPTIVE_POPUP
  const bool popup = true;    // the old behaviour: joining opens the page in the phone's captive-portal pop-up
#else
  const bool popup = false;   // joining opens nothing and the phone keeps the Wi-Fi; the second QR code opens the page in the browser
#endif
  if (!g_srv.begin(ssid, pass, store, popup)) {
    centered("The setup network did not start", "Restart the panel to try again.", false);
    return false;
  }
  g_shown = screen_now();
  draw(g_shown);
  return true;
}

// Call from loop(). Restarts the panel once a commit has been saved.
inline void poll() {
  g_srv.poll();
  if (g_srv.committed()) {
    Serial.println("[setup] saved; restarting");
    centered("Saved", "The panel is starting.", true);
    delay(800);
    ESP.restart();
  }
  const int scr = screen_now();
  if (scr != g_shown) {
    g_shown = scr;
    Serial.printf("[setup] %8u ms  screen %d\n", (unsigned)millis(), scr);
    draw(scr);
  }
  if (millis() - g_last > 10000) {
    g_last = millis();
    Serial.printf("[setup] heap internal %u KB (min %u)\n", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                  (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024));
  }
}
}  // namespace setup_mode
}  // namespace live
