#pragma once
// Home Assistant registries as the panel needs them during provisioning: areas, devices and the
// entity registry's display list. Payloads are the `result` of the websocket commands
//   config/area_registry/list, config/device_registry/list, config/entity_registry/list_for_display
// (field names checked against HA 2026.6.3). Parsing filters each payload down to the few fields used, so
// the device registry's large identifier and connection arrays are never held in memory.
#include <string>
#include <vector>

namespace hacore {

enum class Category { None, Config, Diagnostic };

struct Area {
  std::string id, name, icon;
};

struct Device {
  std::string id, name, area_id, manufacturer, model;
  bool service = false;    // entry_type "service": not physical hardware (Hue rooms, backups, TTS)
  bool disabled = false;
};

struct RegEntity {
  std::string id, device_id, area_id, name, platform;
  Category category = Category::None;
  bool hidden = false;           // hidden_by is set
  bool has_entity_name = false;  // name is relative to the device name
};

struct Registry {
  std::vector<Area> areas;
  std::vector<Device> devices;
  std::vector<RegEntity> entities;

  const Area* area(const std::string& id) const;
  const Device* device(const std::string& id) const;
  int area_index(const std::string& id) const;   // position in `areas`, -1 when absent
};

// Each replaces the matching list. False on malformed JSON or the wrong top-level type.
bool parse_areas(const char* json, Registry& r);
bool parse_devices(const char* json, Registry& r);
bool parse_entities_for_display(const char* json, Registry& r);

// The same, from a whole websocket reply `{"id":N,"type":"result","success":true,"result":...}`. False when the
// reply is not a success. The filter is applied while the reply is read, so a 100 KB device list never exists unfiltered.
bool parse_areas_message(const char* json, Registry& r);
bool parse_devices_message(const char* json, Registry& r);
bool parse_entities_message(const char* json, Registry& r);

// The entity's own area, else its device's, else "" (no room).
std::string room_of(const Registry& r, const RegEntity& e);

// Name to show. Entities named relative to their device read "<device> <name>", or just the device name when
// the entity has no name of its own. `fallback` (the state's friendly_name) is used when nothing else is known.
std::string name_of(const Registry& r, const RegEntity& e, const std::string& fallback);

// A light that belongs to a service device is a room or zone group (Hue), not a lamp.
bool is_group(const Registry& r, const RegEntity& e);

}  // namespace hacore
