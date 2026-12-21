#include "registry.h"

#include <ArduinoJson.h>

namespace hacore {
namespace {

std::string str(JsonVariantConst v) { return v.is<const char*>() ? std::string(v.as<const char*>()) : std::string(); }

// First character that is not whitespace.
char first(const char* json) {
  while (*json == ' ' || *json == '\n' || *json == '\r' || *json == '\t') json++;
  return *json;
}

// A filter turns both an empty array and a wrong-shaped document into null, so the shape is checked on the text:
// `want` is the opening bracket the payload must have.
bool load(const char* json, char want, JsonDocument& doc, JsonDocument& filter) {
  if (!json || first(json) != want) return false;
  return !deserializeJson(doc, json, DeserializationOption::Filter(filter));
}

}  // namespace

const Area* Registry::area(const std::string& id) const {
  for (const Area& a : areas) if (a.id == id) return &a;
  return nullptr;
}
const Device* Registry::device(const std::string& id) const {
  if (id.empty()) return nullptr;
  for (const Device& d : devices) if (d.id == id) return &d;
  return nullptr;
}
int Registry::area_index(const std::string& id) const {
  for (size_t i = 0; i < areas.size(); i++) if (areas[i].id == id) return (int)i;
  return -1;
}

bool parse_areas(const char* json, Registry& r) {
  JsonDocument filter, doc;
  filter[0]["area_id"] = true;
  filter[0]["name"] = true;
  filter[0]["icon"] = true;
  if (!load(json, '[', doc, filter)) return false;
  r.areas.clear();
  for (JsonObjectConst o : doc.as<JsonArrayConst>()) {
    Area a{str(o["area_id"]), str(o["name"]), str(o["icon"])};
    if (!a.id.empty()) r.areas.push_back(a);
  }
  return true;
}

bool parse_devices(const char* json, Registry& r) {
  JsonDocument filter, doc;
  for (const char* k : {"id", "name", "name_by_user", "area_id", "manufacturer", "model", "entry_type", "disabled_by"}) filter[0][k] = true;
  if (!load(json, '[', doc, filter)) return false;
  r.devices.clear();
  for (JsonObjectConst o : doc.as<JsonArrayConst>()) {
    Device d;
    d.id = str(o["id"]);
    if (d.id.empty()) continue;
    d.name = str(o["name_by_user"]);
    if (d.name.empty()) d.name = str(o["name"]);
    d.area_id = str(o["area_id"]);
    d.manufacturer = str(o["manufacturer"]);
    d.model = str(o["model"]);
    d.service = str(o["entry_type"]) == "service";
    d.disabled = !str(o["disabled_by"]).empty();
    r.devices.push_back(d);
  }
  return true;
}

bool parse_entities_for_display(const char* json, Registry& r) {
  JsonDocument filter, doc;
  filter["entity_categories"] = true;
  for (const char* k : {"ei", "di", "ai", "en", "ec", "pl", "hb", "hn"}) filter["entities"][0][k] = true;
  if (!load(json, '{', doc, filter)) return false;
  JsonObjectConst cats = doc["entity_categories"].as<JsonObjectConst>();
  r.entities.clear();
  for (JsonObjectConst o : doc["entities"].as<JsonArrayConst>()) {
    RegEntity e;
    e.id = str(o["ei"]);
    if (e.id.empty()) continue;
    e.device_id = str(o["di"]);
    e.area_id = str(o["ai"]);
    e.name = str(o["en"]);
    e.platform = str(o["pl"]);
    e.hidden = o["hb"] | false;
    e.has_entity_name = o["hn"] | false;
    if (o["ec"].is<int>()) {
      // `ec` indexes the payload's own entity_categories table.
      const std::string cat = str(cats[std::to_string(o["ec"].as<int>())]);
      e.category = cat == "config" ? Category::Config : Category::Diagnostic;   // an unknown category is still not a main control
    }
    r.entities.push_back(e);
  }
  return true;
}

std::string room_of(const Registry& r, const RegEntity& e) {
  if (!e.area_id.empty()) return e.area_id;
  const Device* d = r.device(e.device_id);
  return d ? d->area_id : std::string();
}

std::string name_of(const Registry& r, const RegEntity& e, const std::string& fallback) {
  if (e.has_entity_name) {
    if (const Device* d = r.device(e.device_id); d && !d->name.empty()) return e.name.empty() ? d->name : d->name + " " + e.name;
  }
  if (!e.name.empty()) return e.name;
  return fallback.empty() ? e.id : fallback;
}

bool is_group(const Registry& r, const RegEntity& e) {
  if (e.id.rfind("light.", 0) != 0) return false;
  const Device* d = r.device(e.device_id);
  return d && d->service;
}

}  // namespace hacore
