#pragma once
// One blocking pass over Home Assistant's websocket: sign in, then read the three registries and the states. Used by the first-boot
// fallback (live/provision.h) and by the setup page's "Test connection" and device list. Nothing is sent that changes anything.
// Serial output is counts and timings only; never the address, the token or a name.
#include <Arduino.h>

#include <functional>
#include <string>
#include <vector>

#include "capabilities.h"
#include "registry.h"
#include "setup_flow.h"
#include "url.h"

namespace hows {

struct FetchResult {
  hacore::HaTestError error = hacore::HaTestError::None;   // None: everything arrived
  std::string version;                                      // ha_version from auth_ok, "" if the server sent none
  int failed_step = 0;                                      // for the log: 0 connect, 1 auth, 2 areas, 3 devices, 4 entities, 5 states
  uint32_t ms = 0;
};

// `idle` is called every few milliseconds while waiting (the setup server uses it to keep answering its other visitors); may be empty.
// With `want_registries` false it stops after sign-in and reads only the version. `states` may be null when only counts are needed.
FetchResult fetch_registries(const hacore::HaUrl& url, const std::string& token, hacore::Registry& reg, std::vector<hacore::Capabilities>* states,
                             bool want_registries = true, const std::function<void()>& idle = {});

}  // namespace hows
