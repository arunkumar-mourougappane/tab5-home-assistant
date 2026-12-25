// Setup mode on its own: the panel's access point and the setup page, nothing else (the screens are in setup_mode.h). Saves under the
// prefix "t." so a test commit never touches the panel's real profile or configuration in LittleFS.
//
// -DSETUP_DEV_JOIN also joins the home network from include/secrets.h, so the page and its calls can be tried from a computer on
// that network (curl http://<panel ip>/...). It prints the panel's address. A development convenience, not part of the product.
#include <Arduino.h>
#include <M5Unified.h>
#include <WiFi.h>

#include "commit.h"
#include "fs_storage.h"
#include "setup_mode.h"
#ifdef SETUP_SHOTS
#include "screen_dump.h"
#endif
#ifdef SETUP_DEV_JOIN
#include "secrets.h"
#include "applog.h"
#endif

namespace {
hows::FsStorage g_fs;
hacore::PrefixStorage g_store(g_fs, "t.");
}  // namespace

void setup() {
  applog::begin();
  auto cfg = M5.config();
  M5.begin(cfg);
  delay(1000);
  M5.Display.setRotation(1);
  if (!g_fs.begin()) LOGW("setup", "the flash file system did not mount: nothing can be saved");
  if (!live::setup_mode::begin(g_store)) return;
#ifdef SETUP_SHOTS   // debug build only: each of the three screens, sent over serial as a picture (for docs/setup.md); nothing else runs
  for (int screen = 1; screen <= 3; screen++) {
    live::setup_mode::draw(screen);
    delay(1500);
    live::dump_screen();
  }
#endif
#ifdef SETUP_DEV_JOIN
  WiFi.begin(WIFI_SSID_VALUE, WIFI_PASS_VALUE);
  const uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) delay(100);
  LOGI("setup", "dev join: status %d, address %s", (int)WiFi.status(), WiFi.localIP().toString().c_str());
#endif
}

void loop() {
  live::setup_mode::poll();
  delay(1);
}
