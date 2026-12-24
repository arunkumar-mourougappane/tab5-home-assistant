#include "profile.h"

#include <ArduinoJson.h>

#include <algorithm>

namespace hacore {
namespace {

struct KindName { Kind k; const char* n; };
const KindName kKinds[] = {{Kind::Light, "light"},   {Kind::Plug, "plug"},     {Kind::Media, "media"}, {Kind::Fan, "fan"},   {Kind::Humidifier, "humidifier"},
                           {Kind::Vacuum, "vacuum"}, {Kind::Climate, "climate"}, {Kind::Door, "door"},   {Kind::Scene, "scene"}};

const char* const kKnownKeys[] = {"v", "panel", "ha", "rooms", "entities", "off", "favourite_scenes", "hidden"};

std::string str(JsonVariantConst v, const char* dflt = "") { return v.is<const char*>() ? std::string(v.as<const char*>()) : std::string(dflt); }

bool known_key(const char* k) {
  for (const char* n : kKnownKeys) if (!strcmp(n, k)) return true;
  return false;
}

void ensure_no_room(Profile& p) {
  for (const ProfileRoom& r : p.rooms) if (r.id == kNoRoom) return;
  p.rooms.push_back({kNoRoom, "Whole home", "home"});
}

}  // namespace

const char* kind_name(Kind k) {
  for (const KindName& e : kKinds) if (e.k == k) return e.n;
  return "";
}

Kind kind_from_name(const char* s) {
  if (s) for (const KindName& e : kKinds) if (!strcmp(e.n, s)) return e.k;
  return Kind::None;
}

const ProfileEntity* Profile::find(const std::string& id) const {
  for (const ProfileEntity& e : entities) if (e.id == id) return &e;
  return nullptr;
}

ParseResult profile_parse(const char* json, Profile& out) {
  JsonDocument doc;
  if (!json || deserializeJson(doc, json) || !doc.is<JsonObject>()) return ParseResult::Invalid;
  const int v = doc["v"] | 0;
  if (v > kProfileVersion) return ParseResult::TooNew;
  if (v < 1) return ParseResult::Invalid;

  Profile p;
  p.v = v;
  JsonObjectConst pn = doc["panel"].as<JsonObjectConst>();
  p.panel.name = str(pn["name"], p.panel.name.c_str());
  p.panel.start = str(pn["start"], p.panel.start.c_str());
  p.panel.motion = str(pn["motion"], p.panel.motion.c_str());
  p.panel.weather = str(pn["weather"]);
  p.panel.dim_after_s = pn["dim_after_s"] | p.panel.dim_after_s;
  p.panel.brightness = std::clamp(pn["brightness"] | p.panel.brightness, 1, 100);
  p.ha_url = str(doc["ha"]["url"]);
  p.ha_uuid = str(doc["ha"]["uuid"]);

  for (JsonObjectConst o : doc["rooms"].as<JsonArrayConst>()) {
    ProfileRoom r{str(o["id"]), str(o["name"]), str(o["icon"])};
    if (r.id.empty()) continue;
    if (std::any_of(p.rooms.begin(), p.rooms.end(), [&](const ProfileRoom& x) { return x.id == r.id; })) continue;
    p.rooms.push_back(r);
  }
  for (JsonObjectConst o : doc["entities"].as<JsonArrayConst>()) {
    ProfileEntity e;
    e.id = str(o["id"]);
    e.kind = kind_from_name(o["kind"] | "");
    if (e.id.empty() || e.kind == Kind::None || p.find(e.id)) continue;
    e.name = str(o["name"]);
    e.group = o["group"] | false;
    e.room = str(o["room"], kNoRoom);
    if (std::none_of(p.rooms.begin(), p.rooms.end(), [&](const ProfileRoom& x) { return x.id == e.room; })) e.room = kNoRoom;
    p.entities.push_back(e);
  }
  for (JsonObjectConst o : doc["off"].as<JsonArrayConst>()) {   // hidden on the panel: the same checks, and never a device that is also shown
    ProfileEntity e;
    e.id = str(o["id"]);
    e.kind = kind_from_name(o["kind"] | "");
    if (e.id.empty() || e.kind == Kind::None || p.find(e.id) || std::any_of(p.off.begin(), p.off.end(), [&](const ProfileEntity& x) { return x.id == e.id; })) continue;
    e.name = str(o["name"]);
    e.group = o["group"] | false;
    e.at = std::max(0, o["at"] | 0);
    e.room = str(o["room"], kNoRoom);
    if (std::none_of(p.rooms.begin(), p.rooms.end(), [&](const ProfileRoom& x) { return x.id == e.room; })) e.room = kNoRoom;
    p.off.push_back(e);
  }
  if (std::any_of(p.entities.begin(), p.entities.end(), [](const ProfileEntity& e) { return e.room == kNoRoom; }) ||
      std::any_of(p.off.begin(), p.off.end(), [](const ProfileEntity& e) { return e.room == kNoRoom; }))
    ensure_no_room(p);

  for (JsonVariantConst s : doc["favourite_scenes"].as<JsonArrayConst>()) {
    const char* id = s.is<const char*>() ? s.as<const char*>() : nullptr;
    const ProfileEntity* e = id ? p.find(id) : nullptr;
    if (!e && id) for (const ProfileEntity& o : p.off) if (o.id == id) e = &o;   // a favourite that is hidden for now stays a favourite
    if (e && e->kind == Kind::Scene) p.favourite_scenes.push_back(e->id);
  }
  for (JsonVariantConst s : doc["hidden"].as<JsonArrayConst>()) if (s.is<const char*>()) p.hidden.emplace_back(s.as<const char*>());

  JsonDocument extra;
  for (JsonPairConst kv : doc.as<JsonObjectConst>()) if (!known_key(kv.key().c_str())) extra[kv.key().c_str()] = kv.value();
  if (!extra.isNull()) serializeJson(extra, p.extra);

  out = std::move(p);
  return ParseResult::Ok;
}

std::string profile_serialize(const Profile& p) {
  JsonDocument doc;
  doc["v"] = p.v;
  JsonObject pn = doc["panel"].to<JsonObject>();
  pn["name"] = p.panel.name;
  pn["start"] = p.panel.start;
  pn["dim_after_s"] = p.panel.dim_after_s;
  pn["motion"] = p.panel.motion;
  if (!p.panel.weather.empty()) pn["weather"] = p.panel.weather;
  pn["brightness"] = p.panel.brightness;
  JsonObject ha = doc["ha"].to<JsonObject>();
  ha["url"] = p.ha_url;
  ha["uuid"] = p.ha_uuid;
  JsonArray rooms = doc["rooms"].to<JsonArray>();
  for (const ProfileRoom& r : p.rooms) {
    JsonObject o = rooms.add<JsonObject>();
    o["id"] = r.id;
    o["name"] = r.name;
    o["icon"] = r.icon;
  }
  JsonArray ents = doc["entities"].to<JsonArray>();
  for (const ProfileEntity& e : p.entities) {
    JsonObject o = ents.add<JsonObject>();
    o["id"] = e.id;
    o["room"] = e.room;
    o["kind"] = kind_name(e.kind);
    o["name"] = e.name;
    if (e.group) o["group"] = true;
  }
  if (!p.off.empty()) {
    JsonArray off = doc["off"].to<JsonArray>();
    for (const ProfileEntity& e : p.off) {
      JsonObject o = off.add<JsonObject>();
      o["id"] = e.id;
      o["room"] = e.room;
      o["kind"] = kind_name(e.kind);
      o["name"] = e.name;
      if (e.group) o["group"] = true;
      o["at"] = e.at;
    }
  }
  JsonArray fav = doc["favourite_scenes"].to<JsonArray>();
  for (const std::string& s : p.favourite_scenes) fav.add(s);
  JsonArray hid = doc["hidden"].to<JsonArray>();
  for (const std::string& s : p.hidden) hid.add(s);

  if (!p.extra.empty()) {
    JsonDocument extra;
    if (!deserializeJson(extra, p.extra))
      for (JsonPairConst kv : extra.as<JsonObjectConst>()) if (!known_key(kv.key().c_str())) doc[kv.key().c_str()] = kv.value();
  }
  std::string out;
  serializeJson(doc, out);
  return out;
}

}  // namespace hacore
