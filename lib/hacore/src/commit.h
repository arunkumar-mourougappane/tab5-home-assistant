#pragma once
// The last step of setup: turn the choices into a profile and save it with the Wi-Fi and Home Assistant details the panel
// has already tested. Pure C++, host-tested against a Storage that fails in the ways flash does.
#include <cstdint>
#include <string>
#include <vector>

#include "device_config.h"
#include "profile.h"
#include "registry.h"
#include "selection.h"
#include "setup_api.h"

namespace hacore {

// The profile for a commit: the chosen entities and their rooms (build_profile), the panel name, start screen and dim timer
// from the request (an empty name keeps the default), and the weather entity found while the registries were fetched.
Profile make_profile(const Registry& reg, const std::vector<Candidate>& cands, const CommitRequest& req, const std::string& ha_url,
                     const std::string& weather_entity);

enum class CommitResult {
  Ok,
  Stale,          // the saved profile changed since the page loaded the list (another phone, or Manage devices): nothing was written
  ConfigFailed,   // the Wi-Fi and Home Assistant details could not be saved: the profile was not touched
  ProfileFailed,  // the details were saved, the profile was not; the panel can still build one on its first start
  ProfileTooNew,  // the saved profile was written by newer firmware and is left alone
  NoProfile,      // "keep my layout" with no saved profile to keep (apply_keep)
};

// Saves `cfg`, then `profile`. The details go first: if the second write fails the panel still starts and builds a default
// profile from Home Assistant, where the other order would leave a profile that no start can use.
// `base_generation` is the generation of the saved profile the page was built from (0 when there was none).
CommitResult apply_commit(Storage& st, const DeviceConfig& cfg, const Profile& profile, uint32_t base_generation);

// "Keep my devices and layout": saves only the details. The profile is never written, so its generation and every choice in it stay.
// NoProfile when there is none to keep (missing or damaged); a profile from newer firmware is kept too, it is left alone either way.
CommitResult apply_keep(Storage& st, const DeviceConfig& cfg);

// Factory reset: deletes the device configuration (Wi-Fi, Home Assistant address and token) and the profile (devices, rooms, panel settings),
// both slots of each, so the next start finds nothing and opens the setup mode. Both stores are always tried. True only when all four files are gone;
// false means something may be left and the person is told. Home Assistant itself is not touched.
bool erase_all(Storage& st);

// The code the page receives, e.g. "changed_elsewhere"; "" for Ok.
const char* commit_code(CommitResult r);

// Files under a prefix, so a test run on the device can write "t.profile.a" and leave the panel's real files alone.
class PrefixStorage : public Storage {
 public:
  PrefixStorage(Storage& inner, std::string prefix) : inner_(inner), prefix_(std::move(prefix)) {}
  bool read(const char* name, std::string& out) override { return inner_.read((prefix_ + name).c_str(), out); }
  bool write(const char* name, const std::string& data) override { return inner_.write((prefix_ + name).c_str(), data); }
  bool remove(const char* name) override { return inner_.remove((prefix_ + name).c_str()); }

 private:
  Storage& inner_;
  std::string prefix_;
};

}  // namespace hacore
