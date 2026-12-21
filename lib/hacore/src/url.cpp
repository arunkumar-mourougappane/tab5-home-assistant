#include "url.h"

#include <cctype>

namespace hacore {

bool parse_ha_url(const std::string& text, HaUrl& out) {
  std::string s = text;
  while (!s.empty() && isspace((unsigned char)s.front())) s.erase(s.begin());
  while (!s.empty() && isspace((unsigned char)s.back())) s.pop_back();

  HaUrl u;
  bool explicit_scheme = false;
  const size_t sch = s.find("://");
  if (sch != std::string::npos) {
    std::string scheme = s.substr(0, sch);
    for (char& c : scheme) c = (char)tolower((unsigned char)c);
    if (scheme == "https" || scheme == "wss") u.tls = true;
    else if (scheme != "http" && scheme != "ws") return false;
    explicit_scheme = true;
    s.erase(0, sch + 3);
  }
  s = s.substr(0, s.find_first_of("/?#"));
  if (s.empty()) return false;

  std::string port;
  if (s.front() == '[') {                                  // [IPv6] or [IPv6]:port
    const size_t close = s.find(']');
    if (close == std::string::npos) return false;
    u.host = s.substr(1, close - 1);
    if (close + 1 < s.size()) {
      if (s[close + 1] != ':') return false;
      port = s.substr(close + 2);
      if (port.empty()) return false;
    }
  } else {
    const size_t colon = s.rfind(':');
    if (colon == std::string::npos) {
      u.host = s;
    } else {
      u.host = s.substr(0, colon);
      port = s.substr(colon + 1);
      if (port.empty()) return false;
    }
  }
  if (u.host.empty()) return false;
  for (char c : u.host) if (isspace((unsigned char)c) || c == '@' || c == '/') return false;

  if (!port.empty()) {
    unsigned long p = 0;
    for (char c : port) {
      if (!isdigit((unsigned char)c)) return false;
      p = p * 10 + (unsigned long)(c - '0');
      if (p > 65535) return false;
    }
    if (p == 0) return false;
    u.port = (uint16_t)p;
  } else {
    u.port = (explicit_scheme && u.tls) ? 443 : 8123;
  }
  out = u;
  return true;
}

}  // namespace hacore
