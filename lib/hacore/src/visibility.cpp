#include "visibility.h"

#include <algorithm>

#include "profile_store.h"

namespace hacore {
namespace {

struct Slot {
  const ProfileEntity* e;
  bool shown;
  int key;   // 2 x the index among the shown ones; a hidden one sits just before the shown device it was in front of
};

// Shown and hidden devices in their original order.
std::vector<Slot> ordered(const Profile& p) {
  std::vector<Slot> v;
  for (size_t i = 0; i < p.entities.size(); i++) v.push_back({&p.entities[i], true, 2 * (int)i});
  for (const ProfileEntity& e : p.off) v.push_back({&e, false, 2 * e.at - 1});
  std::stable_sort(v.begin(), v.end(), [](const Slot& a, const Slot& b) { return a.key < b.key; });
  return v;
}

}  // namespace

std::vector<DeviceRow> device_rows(const Profile& p) {
  const std::vector<Slot> all = ordered(p);
  std::vector<DeviceRow> rows;
  for (const ProfileRoom& r : p.rooms)
    for (const Slot& s : all)
      if (s.e->room == r.id) rows.push_back({s.e->id, s.e->name, r.id, r.name, s.e->kind, s.shown});
  return rows;
}

bool apply_visibility(Profile& p, const std::vector<std::string>& hidden_ids) {
  const std::vector<Slot> all = ordered(p);
  std::vector<ProfileEntity> shown, off;
  for (const Slot& s : all) {
    ProfileEntity e = *s.e;
    if (std::find(hidden_ids.begin(), hidden_ids.end(), e.id) != hidden_ids.end()) {
      e.at = (int)shown.size();
      off.push_back(e);
    } else {
      e.at = 0;
      shown.push_back(e);
    }
  }
  if (shown.empty()) return false;
  p.entities = std::move(shown);
  p.off = std::move(off);
  return true;
}

VisResult save_visibility(Storage& st, Profile& working, uint32_t base_generation, const std::vector<std::string>& hidden_ids, uint32_t* generation) {
  Profile flash;
  StoreInfo info;
  const LoadStatus ls = profile_load(st, flash, &info);
  if (ls == LoadStatus::TooNew) return VisResult::TooNew;
  if (ls != LoadStatus::Ok) return VisResult::NoProfile;
  if (info.generation != base_generation) return VisResult::Stale;
  Profile trial = working;
  if (!apply_visibility(trial, hidden_ids)) return VisResult::NothingShown;
  if (generation) *generation = info.generation;
  if (profile_serialize(trial) == profile_serialize(working)) return VisResult::Ok;   // the same devices are hidden: nothing to write
  if (!profile_save(st, trial, &info)) return VisResult::SaveFailed;
  working = std::move(trial);
  if (generation) *generation = info.generation;
  return VisResult::Ok;
}

}  // namespace hacore
