#pragma once
// The secrets the panel needs to start: the home Wi-Fi and the Home Assistant address and token. Kept apart from the profile on
// purpose: editing devices never rewrites them, and the profile stays free of them. Two-slot files (config.a, config.b), see
// slot_store.h. Not encrypted: the flash holds them in the clear (docs/design/07-provisioning.md section 5).
#include <string>

#include "slot_store.h"

namespace hacore {

struct DeviceConfig {
  std::string wifi_ssid;
  std::string wifi_pass;   // empty for an open network
  std::string ha_url;      // as entered, e.g. "http://homeassistant.local:8123"
  std::string ha_token;
};

// Enough to start: a network name, a usable http address and a token.
bool config_complete(const DeviceConfig& c);

std::string config_serialize(const DeviceConfig& c);
SlotParse config_parse(const std::string& json, DeviceConfig& out);   // TooNew: written by newer firmware ("v" above 1)

LoadStatus config_load(Storage& st, DeviceConfig& out, StoreInfo* info = nullptr);
// False on a failed or unreadable write, or when the newest copy is TooNew.
bool config_save(Storage& st, const DeviceConfig& c, StoreInfo* info = nullptr);
// Deletes both slots (true when both are gone).
bool config_erase(Storage& st);

}  // namespace hacore
