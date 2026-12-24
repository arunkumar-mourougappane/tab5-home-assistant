// One serial log line: "[   12.345][I][live] text\n". Pure C++ so the layout is tested on the host; include/applog.h sends it.
#pragma once
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>

namespace hacore {

// Rank of a level for filtering: E 1, W 2, I 3. A message is kept when its rank is at most the configured maximum (0 keeps none).
constexpr int log_rank(char level) { return level == 'E' ? 1 : level == 'W' ? 2 : 3; }
constexpr bool log_enabled(char level, int max_level) { return log_rank(level) <= max_level; }

// Home Assistant's error text can name an entity ("climate.living_room"). Replaces the object part of any `domain.object` for the
// domains the panel handles with `*`, so the text can be logged. A leftover id with an unlisted domain stays: log only what you must.
inline std::string redact_entity_ids(const std::string& in) {
  static const char* const kDomains[] = {"climate", "light", "media_player", "fan", "humidifier", "vacuum", "weather", "sensor", "binary_sensor",
                                         "switch", "cover", "lock", "scene", "script", "automation", "group", "input_boolean", "number", "select"};
  std::string out;
  size_t i = 0;
  while (i < in.size()) {
    bool hit = false;
    const bool word_start = i == 0 || !(std::isalnum(static_cast<unsigned char>(in[i - 1])) || in[i - 1] == '_');
    if (word_start) {
      for (const char* d : kDomains) {
        const size_t n = std::strlen(d);
        if (in.compare(i, n, d) == 0 && i + n < in.size() && in[i + n] == '.') {
          size_t j = i + n + 1, k = j;
          while (k < in.size() && (std::isalnum(static_cast<unsigned char>(in[k])) || in[k] == '_')) ++k;
          if (k > j) { out.append(d).append(".*"); i = k; hit = true; }
          break;
        }
      }
    }
    if (!hit) out.push_back(in[i++]);
  }
  return out;
}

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
