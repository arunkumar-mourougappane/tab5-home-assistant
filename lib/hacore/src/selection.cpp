#include "selection.h"

#include <algorithm>
#include <cctype>
#include <map>

namespace hacore {
namespace {

std::string lower(std::string s) {
  for (char& c : s) c = (char)tolower((unsigned char)c);
  return s;
}

int popcount(unsigned long v) {
  int n = 0;
  for (; v; v &= v - 1) n++;
  return n;
}

// What decides which of several players of one device is kept. Only media players set the last three; they are false or 0
// for every other kind, so those fall through to the feature count.
struct Rank {
  unsigned long features = 0;
  bool tv = false;      // device_class tv: the integration that talks to the TV itself
  bool power = false;   // can switch on or off
  int volume = 0;       // 2 a slider, 1 steps, 0 none
};

Rank rank_of(const Capabilities& c) { return {c.features, c.tv, c.power, c.volume_set ? 2 : (c.volume_step ? 1 : 0)}; }

// Is `a` a better one to keep than `b`? Available first. Then the one that is the TV, then the one that can switch on and
// off, then the one with a volume slider (steps next), because a player that cannot be switched on makes the tile wrong
// however many features it has. Then the most features, then one that has a room, then the earlier one.
bool better(const Candidate& a, const Rank& ra, const Candidate& b, const Rank& rb) {
  if (a.available != b.available) return a.available;
  if (ra.tv != rb.tv) return ra.tv;
  if (ra.power != rb.power) return ra.power;
  if (ra.volume != rb.volume) return ra.volume > rb.volume;
  if (popcount(ra.features) != popcount(rb.features)) return popcount(ra.features) > popcount(rb.features);
  return a.room.empty() < b.room.empty();   // a room beats none; otherwise the earlier one (a) stays
}

}  // namespace

Kind kind_of(const Capabilities& c) {
  switch (c.domain) {
    case Domain::Light: return c.onoff_only ? Kind::Plug : Kind::Light;
    case Domain::Climate: return Kind::Climate;
    case Domain::Humidifier: return Kind::Humidifier;
    case Domain::Fan: return Kind::Fan;
    case Domain::Vacuum: return Kind::Vacuum;
    case Domain::MediaPlayer: return Kind::Media;
    case Domain::BinarySensor: return c.door ? Kind::Door : Kind::None;
    case Domain::Scene: return Kind::Scene;
    default: return Kind::None;
  }
}

std::vector<Candidate> suggest(const Registry& r, const std::vector<Capabilities>& states) {
  std::map<std::string, const Capabilities*> by_id;
  for (const Capabilities& c : states) by_id[c.entity_id] = &c;

  std::vector<Candidate> out;
  std::vector<Rank> ranks;
  for (const RegEntity& e : r.entities) {
    auto it = by_id.find(e.id);
    if (it == by_id.end()) continue;
    const Capabilities& c = *it->second;
    const Kind k = kind_of(c);
    if (k == Kind::None) continue;

    Candidate cd;
    cd.id = e.id;
    cd.name = name_of(r, e, c.friendly_name);
    cd.room = room_of(r, e);
    cd.platform = e.platform;
    cd.kind = k;
    cd.group = is_group(r, e);
    cd.available = c.state != "unavailable";
    const Device* d = r.device(e.device_id);
    if (e.category != Category::None) cd.hide = Hide::Category;
    else if (e.hidden) cd.hide = Hide::HiddenByUser;
    else if (d && d->disabled) cd.hide = Hide::DeviceDisabled;
    out.push_back(cd);
    ranks.push_back(rank_of(c));
  }

  // Duplicates: group the still-offered ones by kind and name.
  std::map<std::string, std::vector<size_t>> groups;
  for (size_t i = 0; i < out.size(); i++)
    if (out[i].hide == Hide::None) groups[std::string(kind_name(out[i].kind)) + "|" + lower(out[i].name)].push_back(i);
  for (auto& g : groups) {
    std::vector<size_t>& idx = g.second;
    if (idx.size() < 2) continue;
    size_t best = idx[0];
    for (size_t i : idx) if (better(out[i], ranks[i], out[best], ranks[best])) best = i;
    for (size_t i : idx) {
      if (i == best || out[i].platform == out[best].platform) continue;
      out[i].hide = Hide::Duplicate;
      // The same hardware is one device: if the kept player was never given a room but a duplicate was, it goes there.
      if (out[best].room.empty()) out[best].room = out[i].room;
    }
  }

  auto room_rank = [&](const Candidate& c) { const int i = r.area_index(c.room); return i < 0 ? 1 << 20 : i; };
  std::stable_sort(out.begin(), out.end(), [&](const Candidate& a, const Candidate& b) {
    if (room_rank(a) != room_rank(b)) return room_rank(a) < room_rank(b);
    if (a.kind != b.kind) return (int)a.kind < (int)b.kind;
    return lower(a.name) < lower(b.name);
  });
  return out;
}

Profile build_profile(const Registry& r, const std::vector<Candidate>& all, const std::vector<std::string>& chosen, const std::string& ha_url) {
  Profile p;
  p.ha_url = ha_url;
  auto is_chosen = [&](const std::string& id) { return std::find(chosen.begin(), chosen.end(), id) != chosen.end(); };

  bool none = false;
  std::vector<bool> used(r.areas.size(), false);
  for (const Candidate& c : all) {
    if (!is_chosen(c.id)) {
      if (c.hide == Hide::None) p.hidden.push_back(c.id);
      continue;
    }
    const int ai = r.area_index(c.room);
    if (ai >= 0) used[ai] = true; else none = true;
    p.entities.push_back({c.id, ai >= 0 ? c.room : kNoRoom, c.name, c.kind, c.group});
  }
  for (size_t i = 0; i < r.areas.size(); i++)
    if (used[i]) p.rooms.push_back({r.areas[i].id, r.areas[i].name, r.areas[i].icon});
  if (none) p.rooms.push_back({kNoRoom, "Whole home", "home"});
  return p;
}

}  // namespace hacore
