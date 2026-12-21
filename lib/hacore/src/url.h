#pragma once
// Splits the Home Assistant base URL the user enters ("http://host:8123/", "homeassistant.local", ...).
#include <cstdint>
#include <string>

namespace hacore {

struct HaUrl {
  std::string host;
  uint16_t port = 8123;
  bool tls = false;   // https or wss was given
};

// Accepts an optional http://, https://, ws:// or wss:// scheme, a host (name, IPv4, or [IPv6]), an optional port and
// an ignored path. Without a scheme the port defaults to 8123, with https to 443, with http to 8123 (HA's own default).
// False for an empty host, a port outside 1 to 65535, or whitespace in the host.
bool parse_ha_url(const std::string& text, HaUrl& out);

}  // namespace hacore
