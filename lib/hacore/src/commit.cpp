#include "commit.h"

#include "profile_store.h"

namespace hacore {

Profile make_profile(const Registry& reg, const std::vector<Candidate>& cands, const CommitRequest& req, const std::string& ha_url,
                     const std::string& weather_entity) {
  Profile p = build_profile(reg, cands, req.selection, ha_url);
  if (!req.name.empty()) p.panel.name = req.name;
  p.panel.start = req.start;
  p.panel.dim_after_s = req.dim_after_s;
  p.panel.weather = weather_entity;
  return p;
}

CommitResult apply_commit(Storage& st, const DeviceConfig& cfg, const Profile& profile, uint32_t base_generation) {
  Profile saved;
  StoreInfo info;
  const LoadStatus ls = profile_load(st, saved, &info);
  if (ls == LoadStatus::TooNew) return CommitResult::ProfileTooNew;
  if (ls == LoadStatus::Ok && info.generation != base_generation) return CommitResult::Stale;
  if (!config_save(st, cfg)) return CommitResult::ConfigFailed;
  if (!profile_save(st, profile)) return CommitResult::ProfileFailed;
  return CommitResult::Ok;
}

CommitResult apply_keep(Storage& st, const DeviceConfig& cfg) {
  Profile saved;
  const LoadStatus ls = profile_load(st, saved);
  if (ls != LoadStatus::Ok && ls != LoadStatus::TooNew) return CommitResult::NoProfile;
  return config_save(st, cfg) ? CommitResult::Ok : CommitResult::ConfigFailed;
}

const char* commit_code(CommitResult r) {
  switch (r) {
    case CommitResult::Ok: return "";
    case CommitResult::Stale: return "changed_elsewhere";
    case CommitResult::ConfigFailed: return "save_failed";
    case CommitResult::ProfileFailed: return "save_failed";
    case CommitResult::ProfileTooNew: return "newer_firmware";
    case CommitResult::NoProfile: return "no_profile";
  }
  return "save_failed";
}

bool erase_all(Storage& st) {
  const bool c = config_erase(st);
  const bool p = profile_erase(st);
  return c && p;
}

}  // namespace hacore
