// One serial log line: "[   12.345][I][live] text\n". Pure C++ so the layout is tested on the host; include/applog.h sends it.
#pragma once
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace hacore {

// Rank of a level for filtering: E 1, W 2, I 3. A message is kept when its rank is at most the configured maximum (0 keeps none).
constexpr int log_rank(char level) { return level == 'E' ? 1 : level == 'W' ? 2 : 3; }
constexpr bool log_enabled(char level, int max_level) { return log_rank(level) <= max_level; }

// Writes the whole line, newline included, into buf (cap bytes, always NUL-terminated) and returns the length the full line
// needs, like snprintf: a result >= cap means the line was cut. Level is one of I, W, E. The seconds field widens past 6 digits
// rather than wrapping (about 11 days).
inline int format_log_line(char* buf, size_t cap, uint64_t uptime_ms, char level, const char* tag, const char* fmt, va_list ap) {
  const unsigned long s = static_cast<unsigned long>(uptime_ms / 1000);
  const unsigned ms = static_cast<unsigned>(uptime_ms % 1000);
  const int head = std::snprintf(buf, cap, "[%6lu.%03u][%c][%s] ", s, ms, level, tag);
  if (head < 0) return head;
  int body = 0;
  if (static_cast<size_t>(head) < cap) body = std::vsnprintf(buf + head, cap - static_cast<size_t>(head), fmt, ap);
  else body = std::vsnprintf(nullptr, 0, fmt, ap);
  if (body < 0) return body;
  const size_t total = static_cast<size_t>(head) + static_cast<size_t>(body) + 1;  // + newline
  if (total < cap) {
    buf[total - 1] = '\n';
    buf[total] = '\0';
  } else if (cap >= 2) {
    buf[cap - 2] = '\n';  // a cut line still ends its line, so the next one starts clean
    buf[cap - 1] = '\0';
  }
  return static_cast<int>(total);
}

}  // namespace hacore
