#include "capabilities.h"

#include <ArduinoJson.h>

#include "json_alloc.h"

#include <algorithm>

namespace hacore {
namespace {

// Home Assistant supported_features bits.
enum : unsigned long {
  // light (EFFECT is the only one used; colour modes come from supported_color_modes)
  L_EFFECT = 4,
  // climate
  C_TARGET = 1, C_RANGE = 2, C_FAN = 8,
  // humidifier
  H_MODES = 1,
  // fan
  F_SET_SPEED = 1, F_PRESET = 8,
  // vacuum
  V_PAUSE = 4, V_STOP = 8, V_RETURN_HOME = 16, V_FAN_SPEED = 32, V_LOCATE = 512, V_CLEAN_SPOT = 1024, V_START = 8192, V_CLEAN_AREA = 16384,
  // media player
  M_PAUSE = 1, M_SEEK = 2, M_VOLUME_SET = 4, M_VOLUME_MUTE = 8, M_PREV = 16, M_NEXT = 32, M_TURN_ON = 128, M_TURN_OFF = 256,
  M_VOLUME_STEP = 1024, M_SELECT_SOURCE = 2048, M_PLAY = 16384, M_SHUFFLE = 32768, M_SOUND_MODE = 65536,
};

bool has(unsigned long f, unsigned long bit) { return (f & bit) != 0; }

void strings(JsonVariantConst v, std::vector<std::string>& out) {
  out.clear();
  if (!v.is<JsonArrayConst>()) return;
  for (JsonVariantConst s : v.as<JsonArrayConst>()) if (s.is<const char*>()) out.emplace_back(s.as<const char*>());
}

bool contains(const std::vector<std::string>& v, const char* s) { return std::find(v.begin(), v.end(), s) != v.end(); }

}  // namespace

Domain domain_of(const std::string& id) {
  const std::string d = id.substr(0, id.find('.'));
  if (d == "light") return Domain::Light;
  if (d == "climate") return Domain::Climate;
  if (d == "humidifier") return Domain::Humidifier;
  if (d == "fan") return Domain::Fan;
  if (d == "vacuum") return Domain::Vacuum;
  if (d == "media_player") return Domain::MediaPlayer;
  if (d == "binary_sensor") return Domain::BinarySensor;
  if (d == "switch") return Domain::Switch;
  if (d == "scene") return Domain::Scene;
  return Domain::Unknown;
}

namespace {

bool fill(const char* id, const char* state, JsonObjectConst a, Capabilities& c) {
  if (!id || !*id) return false;
  c = Capabilities{};
  c.entity_id = id;
  c.domain = domain_of(c.entity_id);
  c.state = state ? state : "";
  c.friendly_name = a["friendly_name"] | "";
  c.features = a["supported_features"] | 0UL;
  const unsigned long f = c.features;

  switch (c.domain) {
    case Domain::Light: {
      std::vector<std::string> modes;
      strings(a["supported_color_modes"], modes);
      c.group = a["entity_id"].is<JsonArrayConst>();
      c.onoff_only = modes.size() == 1 && modes[0] == "onoff";
      c.white = contains(modes, "color_temp");
      c.colour = contains(modes, "xy") || contains(modes, "hs") || contains(modes, "rgb") || contains(modes, "rgbw") || contains(modes, "rgbww");
      c.kelvin_min = a["min_color_temp_kelvin"] | 0;
      c.kelvin_max = a["max_color_temp_kelvin"] | 0;
      strings(a["effect_list"], c.effect_list);
      c.effects = has(f, L_EFFECT) && !c.effect_list.empty();
      break;
    }
    case Domain::Climate:
      c.single_target = has(f, C_TARGET);
      c.range_target = has(f, C_RANGE);
      c.fan_mode = has(f, C_FAN);
      c.min_temp = a["min_temp"] | 0.0;
      c.max_temp = a["max_temp"] | 0.0;
      c.temp_step = a["target_temp_step"] | 1.0;
      strings(a["hvac_modes"], c.hvac_modes);
      strings(a["fan_modes"], c.fan_modes);
      break;
    case Domain::Humidifier:
      c.min_humidity = a["min_humidity"] | 0;
      c.max_humidity = a["max_humidity"] | 100;
      c.has_modes = has(f, H_MODES);
      strings(a["available_modes"], c.modes);
      break;
    case Domain::Fan: {
      const double step = a["percentage_step"] | 0.0;
      c.speeds = has(f, F_SET_SPEED) && step > 0 ? (int)(100.0 / step + 0.5) : 0;
      c.presets = has(f, F_PRESET);
      strings(a["preset_modes"], c.preset_modes);
      break;
    }
    case Domain::Vacuum:
      c.start = has(f, V_START);
      c.pause = has(f, V_PAUSE);
      c.stop = has(f, V_STOP);
      c.dock = has(f, V_RETURN_HOME);
      c.locate = has(f, V_LOCATE);
      c.spot = has(f, V_CLEAN_SPOT);
      c.clean_area = has(f, V_CLEAN_AREA);
      c.suction = has(f, V_FAN_SPEED);
      strings(a["fan_speed_list"], c.fan_speeds);
      break;
    case Domain::MediaPlayer: {
      c.seek = has(f, M_SEEK);
      c.volume_set = has(f, M_VOLUME_SET);
      c.volume_step = has(f, M_VOLUME_STEP) && !c.volume_set;   // a slider wins when both exist
      c.mute = has(f, M_VOLUME_MUTE);
      c.power = has(f, M_TURN_ON) || has(f, M_TURN_OFF);
      c.transport = has(f, M_PAUSE) || has(f, M_PLAY) || has(f, M_PREV) || has(f, M_NEXT);
      c.playback = has(f, M_PAUSE) || has(f, M_PLAY);
      c.tv = !strcmp(a["device_class"] | "", "tv");
      c.track = has(f, M_PREV) || has(f, M_NEXT);
      c.shuffle = has(f, M_SHUFFLE);
      strings(a["source_list"], c.source_list);
      c.sources = has(f, M_SELECT_SOURCE) && !c.source_list.empty();
      std::vector<std::string> sm;
      strings(a["sound_mode_list"], sm);
      c.sound_modes = has(f, M_SOUND_MODE) && sm.size() > 1;   // a single mode is not a choice
      break;
    }
    case Domain::BinarySensor: {
      const char* dc = a["device_class"] | "";
      c.door = !strcmp(dc, "door") || !strcmp(dc, "window") || !strcmp(dc, "opening") || !strcmp(dc, "garage_door");
      break;
    }
    default: break;
  }
  return true;
}

}  // namespace

const std::vector<const char*>& capability_attributes() {
  static const std::vector<const char*> k = {"supported_features", "supported_color_modes", "min_color_temp_kelvin", "max_color_temp_kelvin", "effect_list",
                                             "min_temp", "max_temp", "target_temp_step", "hvac_modes", "fan_modes", "min_humidity", "max_humidity",
                                             "available_modes", "percentage_step", "preset_modes", "fan_speed_list", "source_list", "sound_mode_list",
                                             "device_class", "friendly_name"};
  return k;
}

bool parse_capabilities(const char* json, Capabilities& c) {
  JsonDocument doc;
  if (!json || deserializeJson(doc, json)) return false;
  return fill(doc["entity_id"] | "", doc["state"] | "", doc["attributes"].as<JsonObjectConst>(), c);
}

bool capabilities_of(const std::string& id, const std::string& state, JsonObjectConst attributes, Capabilities& out) {
  return fill(id.c_str(), state.c_str(), attributes, out);
}

bool parse_states_message(const char* json, std::vector<Capabilities>& out) {
  if (!json) return false;
  PsDoc filter, outer, doc;
  // Only the attributes fill() reads; everything else in a 200 KB reply is skipped as it is read.
  JsonObject e = filter[0].to<JsonObject>();
  e["entity_id"] = true;
  e["state"] = true;
  for (const char* k : capability_attributes()) e["attributes"][k] = true;
  e["attributes"]["entity_id"] = true;   // only to tell light groups apart; the state store does not keep it (a scene lists every light)
  outer["success"] = true;
  outer["result"].set(filter);
  while (*json == ' ' || *json == '\n' || *json == '\r' || *json == '\t') json++;
  if (*json != '{' || deserializeJson(doc, json, DeserializationOption::Filter(outer))) return false;
  if (!(doc["success"] | false) || !doc["result"].is<JsonArrayConst>()) return false;
  out.clear();
  for (JsonVariantConst v : doc["result"].as<JsonArrayConst>()) {
    Capabilities c;
    if (fill(v["entity_id"] | "", v["state"] | "", v["attributes"].as<JsonObjectConst>(), c)) out.push_back(std::move(c));
  }
  return true;
}

Sheet sheet_for(const Capabilities& c) {
  switch (c.domain) {
    case Domain::Light: return c.onoff_only ? Sheet::Status : Sheet::Lamp;
    case Domain::Switch: return Sheet::Status;
    case Domain::BinarySensor: return c.door ? Sheet::Status : Sheet::None;
    case Domain::Climate: return Sheet::Thermostat;
    case Domain::Humidifier: return Sheet::Humidifier;
    case Domain::Fan: return Sheet::Purifier;
    case Domain::Vacuum: return Sheet::Vacuum;
    case Domain::MediaPlayer: return Sheet::Media;
    default: return Sheet::None;
  }
}

std::vector<Tab> tabs_for(const Capabilities& c, const Extras& x) {
  std::vector<Tab> t;
  switch (sheet_for(c)) {
    case Sheet::Lamp:
      // A dimmable light with no colour modes still has a White tab holding the brightness slider.
      t.push_back(Tab::White);
      if (c.colour) t.push_back(Tab::Colour);
      if (c.effects) t.push_back(Tab::Effects);
      if (x.scenes) t.push_back(Tab::Scenes);
      break;
    case Sheet::Thermostat:
    case Sheet::Humidifier:
      t.push_back(Tab::Control);
      if (x.siblings) t.push_back(Tab::Settings);
      break;
    case Sheet::Vacuum:
      t.push_back(Tab::Control);
      if (c.clean_area) t.push_back(Tab::Rooms);
      if (x.siblings) t.push_back(Tab::Settings);
      break;
    case Sheet::Purifier:
    case Sheet::Media:
    case Sheet::Status:
      t.push_back(Tab::Control);
      break;
    case Sheet::None: break;
  }
  return t;
}

const char* tab_name(Tab t) {
  switch (t) {
    case Tab::Control: return "Control";
    case Tab::White: return "White";
    case Tab::Colour: return "Colour";
    case Tab::Effects: return "Effects";
    case Tab::Scenes: return "Scenes";
    case Tab::Rooms: return "Rooms";
    case Tab::Settings: return "Settings";
  }
  return "";
}

Target target_for(const Capabilities& c, const std::string& hvac_mode) {
  if (hvac_mode == "off") return Target::Off;
  if (c.range_target) return Target::Range;
  return c.single_target ? Target::Single : Target::Off;
}

Setpoints move_handle(Setpoints s, Handle h, int v, int mn, int mx, bool range, int gap) {
  if (h == Handle::Lo) s.lo = std::clamp(v, mn, range ? s.hi - gap : mx);
  else s.hi = std::clamp(v, range ? s.lo + gap : mn, mx);
  return s;
}

Handle nearest_handle(Setpoints s, int v) {
  const int dl = v > s.lo ? v - s.lo : s.lo - v, dh = v > s.hi ? v - s.hi : s.hi - v;
  return (dl <= dh && !(v > s.hi)) ? Handle::Lo : Handle::Hi;
}

}  // namespace hacore
