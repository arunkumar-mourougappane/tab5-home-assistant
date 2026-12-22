#include "state_store.h"

#include <algorithm>

namespace hacore {
namespace {

void note(std::vector<std::string>* changed, const std::string& id) {
  if (changed && std::find(changed->begin(), changed->end(), id) == changed->end()) changed->push_back(id);
}

}  // namespace

const std::vector<const char*>& stored_attributes() {
  static const std::vector<const char*> k = [] {
    std::vector<const char*> v = capability_attributes();
    // What the sheets show and change: light, climate, humidifier, fan, vacuum and media player state.
    for (const char* a : {"brightness", "color_mode", "color_temp_kelvin", "hs_color", "rgb_color", "effect",                   //
                          "temperature", "current_temperature", "target_temp_low", "target_temp_high", "hvac_action", "fan_mode",  //
                          "humidity", "current_humidity", "mode", "action", "percentage", "preset_mode", "direction",             //
                          "battery_level", "fan_speed", "status", "volume_level", "is_volume_muted", "media_title", "media_artist",  //
                          "media_duration", "media_position", "media_position_updated_at", "media_content_type", "source", "sound_mode",
                          "shuffle", "app_name", "unit_of_measurement", "temperature_unit"})
      v.push_back(a);
    return v;
  }();
  return k;
}

bool StateStore::apply_event(const char* msg, std::vector<std::string>* changed) {
  if (!msg) return false;
  while (*msg == ' ' || *msg == '\n' || *msg == '\r' || *msg == '\t') msg++;
  if (*msg != '{') return false;

  JsonDocument filter, doc;
  filter["type"] = true;
  JsonObject ev = filter["event"].to<JsonObject>();
  ev["a"]["*"]["s"] = true;
  ev["c"]["*"]["+"]["s"] = true;
  ev["c"]["*"]["-"]["a"] = true;   // names of removed attributes: removing one that was never stored is harmless
  for (const char* k : stored_attributes()) {
    ev["a"]["*"]["a"][k] = true;
    ev["c"]["*"]["+"]["a"][k] = true;
  }
  ev["r"] = true;
  if (deserializeJson(doc, msg, DeserializationOption::Filter(filter))) return false;
  if (strcmp(doc["type"] | "", "event") != 0 || !doc["event"].is<JsonObjectConst>()) return false;

  JsonObjectConst e = doc["event"].as<JsonObjectConst>();
  for (JsonPairConst kv : e["a"].as<JsonObjectConst>()) {
    EntityState& st = map_[kv.key().c_str()];
    st.state = kv.value()["s"] | "";
    st.attrs.clear();
    if (kv.value()["a"].is<JsonObjectConst>()) st.attrs.set(kv.value()["a"]);
    st.attrs.shrinkToFit();   // a document grows by doubling: left alone, each entity held about 5 KB for 0.4 KB of data
    note(changed, kv.key().c_str());
  }
  for (JsonPairConst kv : e["c"].as<JsonObjectConst>()) {
    auto it = map_.find(kv.key().c_str());
    if (it == map_.end()) continue;   // a change for an entity that was never in a snapshot: nothing to apply it to
    EntityState& st = it->second;
    JsonObjectConst plus = kv.value()["+"].as<JsonObjectConst>();
    if (plus["s"].is<const char*>()) st.state = plus["s"].as<const char*>();
    for (JsonPairConst a : plus["a"].as<JsonObjectConst>()) st.attrs[a.key().c_str()] = a.value();
    for (JsonVariantConst k : kv.value()["-"]["a"].as<JsonArrayConst>())
      if (k.is<const char*>()) st.attrs.remove(k.as<const char*>());
    if (!plus["a"].isNull() || !kv.value()["-"]["a"].isNull()) st.attrs.shrinkToFit();
    note(changed, kv.key().c_str());
  }
  for (JsonVariantConst id : e["r"].as<JsonArrayConst>()) {
    if (id.is<const char*>() && map_.erase(id.as<const char*>())) note(changed, id.as<const char*>());
  }
  return true;
}

const EntityState* StateStore::find(const std::string& id) const {
  auto it = map_.find(id);
  return it == map_.end() ? nullptr : &it->second;
}

bool StateStore::capabilities(const std::string& id, Capabilities& out) const {
  const EntityState* s = find(id);
  return s && capabilities_of(id, s->state, s->attrs.as<JsonObjectConst>(), out);
}

}  // namespace hacore
