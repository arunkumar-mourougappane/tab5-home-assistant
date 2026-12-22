#pragma once
// Debug: the whole screen over serial as RGB565 hex (each value as the two bytes the panel holds, swapped), one line per pixel row between
// SHOT_BEGIN and SHOT_END, for a tool to turn into a picture. The panel builds drop serial output instead of waiting, so the dump waits for it
// and blocks for a few seconds. Used only by builds that define BOOT_SHOT_MS or SETTINGS_SHOT.
#include <Arduino.h>
#include <M5Unified.h>

namespace live {

inline void dump_screen() {
  static uint16_t row[1280];
  static char hex[1280 * 4 + 1];
  Serial.setTxTimeoutMs(2000);
  Serial.println("SHOT_BEGIN 1280 720");
  for (int y = 0; y < 720; y++) {
    M5.Display.readRect(0, y, 1280, 1, row);
    for (int x = 0; x < 1280; x++) snprintf(hex + 4 * x, 5, "%04x", row[x]);
    Serial.println(hex);
    if ((y & 15) == 15) delay(1);
  }
  Serial.println("SHOT_END");
  Serial.setTxTimeoutMs(0);
}

}  // namespace live
