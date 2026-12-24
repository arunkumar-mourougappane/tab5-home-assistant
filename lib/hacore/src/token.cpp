#include "token.h"

#include "device_config.h"

namespace hacore {

namespace {
bool b64url(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_'; }
}  // namespace

bool looks_like_token(const std::string& s) {
  if (s.size() < 20 || s.size() > 2048 || s.compare(0, 3, "eyJ") != 0) return false;
  int dots = 0;
  size_t part = 0;   // characters in the current part
  for (char c : s) {
    if (c == '.') {
      if (part == 0) return false;   // an empty part
      ++dots;
      part = 0;
    } else if (b64url(c)) {
      ++part;
    } else {
      return false;
    }
  }
  return dots == 2 && part > 0;
}

TokenSave replace_token(Storage& st, const std::string& token) {
  DeviceConfig cfg;
  const LoadStatus ls = config_load(st, cfg);
  if (ls == LoadStatus::TooNew) return TokenSave::TooNew;
  if (ls != LoadStatus::Ok || !config_complete(cfg)) return TokenSave::NoConfig;
  cfg.ha_token = token;
  return config_save(st, cfg) ? TokenSave::Ok : TokenSave::SaveFailed;
}

}  // namespace hacore
