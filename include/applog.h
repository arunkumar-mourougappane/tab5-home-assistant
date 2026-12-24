// Serial logging with a level, the uptime and a tag:   LOGI("live", "storage mounted=%d", ok);
//   -> [    12.345][I][live] storage mounted=1
// A thin layer over Serial.printf, not ESP_LOGx/log_x/printf: those send each character on its own through the USB port
// (about 2 to 8 ms a line here) while one write of the finished line costs about 35 us. Measured in docs/design/06-performance.md.
// The line is formatted once and sent in a single write, so lines from two tasks do not mix. Never put a token or a device's
// name in a message. The camera and screen dumps are binary and keep using Serial.write directly.
//
// APPLOG_LEVEL (a build flag, default 3): 0 no lines, 1 errors, 2 plus warnings, 3 plus info. env:prod sets 0.
// RULE: no side effects in the arguments of a LOGx call (no call_service(), begin(), save, ++): run the work first, log its result.
// A LOGx call is a real no-op at level 0 and its arguments are not evaluated.
#pragma once
#include <Arduino.h>
#include <esp_timer.h>

#include <cstdarg>
#include <cstdlib>

#include "logline.h"

#ifndef APPLOG_LEVEL
#define APPLOG_LEVEL 3
#endif

namespace applog {

// Call instead of Serial.begin. A 4 KB ring takes a burst of lines that the default 256 bytes drop, and a timeout of 0 means a
// full ring or a port nobody has open never stalls the calling task.
inline void begin(unsigned long baud = 115200) {
#if APPLOG_LEVEL > 0
  Serial.setTxBufferSize(4096);  // before begin(): it creates the ring (internal RAM; a build that logs nothing keeps the core's 256 bytes)
#endif
  Serial.begin(baud);
  Serial.setTxTimeoutMs(0);
}

inline void write(char level, const char* tag, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
inline void write(char level, const char* tag, const char* fmt, ...) {
  if (!hacore::log_enabled(level, APPLOG_LEVEL)) return;
  const uint64_t ms = static_cast<uint64_t>(esp_timer_get_time()) / 1000;
  char small[200];
  va_list ap;
  va_start(ap, fmt);
  const int need = hacore::format_log_line(small, sizeof small, ms, level, tag, fmt, ap);
  va_end(ap);
  if (need < 0) return;
  if (static_cast<size_t>(need) < sizeof small) {
    Serial.write(reinterpret_cast<const uint8_t*>(small), static_cast<size_t>(need));
    return;
  }
  char* big = static_cast<char*>(std::malloc(static_cast<size_t>(need) + 1));
  if (!big) {  // no memory for a long line: send what fits, cut
    Serial.write(reinterpret_cast<const uint8_t*>(small), sizeof small - 1);
    return;
  }
  va_start(ap, fmt);
  hacore::format_log_line(big, static_cast<size_t>(need) + 1, ms, level, tag, fmt, ap);
  va_end(ap);
  Serial.write(reinterpret_cast<const uint8_t*>(big), static_cast<size_t>(need));
  std::free(big);
}

}  // namespace applog

// if constexpr: below the level the call is dropped at compile time, arguments included (they are checked, never evaluated).
#define APPLOG_(lv, tag, ...) \
  do { if constexpr (::hacore::log_enabled(lv, APPLOG_LEVEL)) ::applog::write(lv, tag, __VA_ARGS__); } while (0)
#define LOGI(tag, ...) APPLOG_('I', tag, __VA_ARGS__)
#define LOGW(tag, ...) APPLOG_('W', tag, __VA_ARGS__)
#define LOGE(tag, ...) APPLOG_('E', tag, __VA_ARGS__)
