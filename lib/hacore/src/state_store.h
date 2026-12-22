#pragma once
// Live entity states, kept current from Home Assistant's `subscribe_entities` events.
//
//   first event   {"id":N,"type":"event","event":{"a":{<id>:{"s":state,"a":{attrs},"c":ctx,"lc":..}, ...}}}
//   later events  {"event":{"c":{<id>:{"+":{"s":..,"a":{changed attrs},"c":..,"lu":..},"-":{"a":[removed attr names]}}}}}
//                 {"event":{"r":[<id>, ...]}}
// "c" under an entity (context) and the timestamps are dropped while the event is read, and so is every attribute the
// panel does not use (see stored_attributes()): a group light's member list or a scene's entity_id list is bigger than
// everything else about the entity, and the whole snapshot held 13 times its own size in heap before this. Shapes were observed on
// HA 2026.6.3 from both a Python client and the Tab5.
#include <ArduinoJson.h>

#include "json_alloc.h"

#include <map>
#include <string>
#include <vector>

#include "capabilities.h"

namespace hacore {

// The attribute names kept: what the capability rules read plus what the control sheets display.
const std::vector<const char*>& stored_attributes();

struct EntityState {
  std::string state;
  PsDoc attrs;
};

class StateStore {
 public:
  // Applies one websocket message. False when it is not an entity event (a result, a pong) or is malformed; the
  // store is then unchanged. Ids whose state or attributes were added, changed or removed are appended to `changed`
  // (without repeats within this call).
  bool apply_event(const char* msg, std::vector<std::string>* changed = nullptr);

  const EntityState* find(const std::string& id) const;
  // Capabilities from the current state and attributes; false when the entity is unknown.
  bool capabilities(const std::string& id, Capabilities& out) const;
  size_t size() const { return map_.size(); }
  void clear() { map_.clear(); }   // a reconnect starts from a fresh snapshot

 private:
  std::map<std::string, EntityState> map_;
};

}  // namespace hacore
