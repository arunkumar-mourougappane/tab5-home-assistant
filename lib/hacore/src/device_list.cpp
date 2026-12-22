#include "device_list.h"

#include "json_alloc.h"
#include "profile.h"

namespace hacore {

DeviceList device_list(const Registry& reg, const std::vector<Candidate>& cands, uint32_t generation) {
  DeviceList out;
  PsDoc d;
  JsonArray rooms = d["rooms"].to<JsonArray>();
  JsonArray items = d["items"].to<JsonArray>();

  std::vector<bool> used(reg.areas.size(), false);
  bool none = false;
  unsigned left_out = 0;
  for (const Candidate& c : cands) {
    if (c.hide != Hide::None) { left_out++; continue; }
    const int ai = reg.area_index(c.room);
    if (ai >= 0) used[ai] = true; else none = true;
    JsonObject o = items.add<JsonObject>();
    o["id"] = c.id;
    o["name"] = c.name;
    o["room"] = ai >= 0 ? c.room.c_str() : kNoRoom;
    o["type"] = kind_name(c.kind);
    o["unavailable"] = !c.available;
    out.offered.push_back(c.id);
  }
  for (size_t i = 0; i < reg.areas.size(); i++) {
    if (!used[i]) continue;
    JsonObject o = rooms.add<JsonObject>();
    o["id"] = reg.areas[i].id;
    o["name"] = reg.areas[i].name;
  }
  if (none) {
    JsonObject o = rooms.add<JsonObject>();
    o["id"] = kNoRoom;
    o["name"] = "Whole home";
  }
  d["left_out"] = left_out;
  d["generation"] = generation;
  serializeJson(d, out.json);
  return out;
}

}  // namespace hacore
