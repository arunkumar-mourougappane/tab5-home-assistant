#pragma once
// Capability rules: what a Home Assistant entity can do, read from its state object (as returned by
// GET /api/states or the websocket), and which control sheet that implies. Pure C++ with ArduinoJson,
// no Arduino or LVGL, so it runs on the host (`pio test -e native`) against saved entity JSON.
//
// supported_features bit values are Home Assistant's. They were checked against the live instance
// (2026.6.3): every bit this file uses is consistent with the attributes the same entity reports.
#include <ArduinoJson.h>

#include <string>
#include <vector>

namespace hacore {

enum class Domain { Unknown, Light, Climate, Humidifier, Fan, Vacuum, MediaPlayer, BinarySensor, Switch, Scene };

Domain domain_of(const std::string& entity_id);

// Which sheet layout the UI builds. Plug and Door share the status sheet.
enum class Sheet { None, Lamp, Status, Thermostat, Humidifier, Purifier, Vacuum, Media };

struct Capabilities {
  Domain domain = Domain::Unknown;
  std::string entity_id;
  unsigned long features = 0;
  std::string state;
  std::string friendly_name;     // attributes.friendly_name, the last-resort display name

  // light
  bool group = false;            // the light is a group of others (its attributes list them in entity_id). Set by the one-shot
                                 // parsers only: the state store drops entity_id, so capabilities read back from it say false
  bool onoff_only = false;       // supported_color_modes == ["onoff"] (a smart plug)
  bool white = false;            // color_temp
  bool colour = false;           // xy, hs or rgb
  bool effects = false;          // EFFECT feature and a non-empty effect_list
  int kelvin_min = 0, kelvin_max = 0;
  std::vector<std::string> effect_list;

  // climate
  bool single_target = false;    // TARGET_TEMPERATURE
  bool range_target = false;     // TARGET_TEMPERATURE_RANGE (Sensi reports it only in Auto)
  bool fan_mode = false;
  double min_temp = 0, max_temp = 0, temp_step = 1;
  std::vector<std::string> hvac_modes, fan_modes;

  // humidifier
  int min_humidity = 0, max_humidity = 100;
  bool has_modes = false;
  std::vector<std::string> modes;

  // fan (purifier)
  int speeds = 0;                // 100 / percentage_step, 0 when the fan has no speed control
  bool presets = false;
  std::vector<std::string> preset_modes;

  // vacuum
  bool start = false, pause = false, stop = false, dock = false, locate = false, spot = false, clean_area = false, suction = false;
  std::vector<std::string> fan_speeds;

  // media player
  bool seek = false, volume_set = false, volume_step = false, mute = false, power = false, transport = false;
  bool playback = false;         // PAUSE or PLAY: a play/pause button makes sense
  bool tv = false;               // device_class tv
  bool track = false;            // PREVIOUS_TRACK or NEXT_TRACK
  bool shuffle = false, sources = false, sound_modes = false;
  std::vector<std::string> source_list;

  // binary sensor
  bool door = false;             // device_class door, window, opening or garage_door
};

// The attribute names parse_capabilities() and capabilities_of() read. Anything that stores attributes must keep these.
const std::vector<const char*>& capability_attributes();

// Parses one entity state object. False if the text is not a JSON object with an entity_id.
bool parse_capabilities(const char* json, Capabilities& out);

// The same from an entity already split into id, state and attributes (what StateStore holds).
bool capabilities_of(const std::string& id, const std::string& state, JsonObjectConst attributes, Capabilities& out);

// The same for every state in a `get_states` reply `{"id":N,"type":"result","success":true,"result":[...]}`. Only the
// attributes the rules read are kept. Replaces `out`; false when the reply is not a successful list.
bool parse_states_message(const char* json, std::vector<Capabilities>& out);

Sheet sheet_for(const Capabilities& c);

// Things the capabilities alone cannot know: other entities in the profile that belong with this one.
struct Extras {
  bool scenes = false;           // the light is a room group with scenes
  bool siblings = false;         // same-device switch/select/number entities for a Settings tab
};

enum class Tab { Control, White, Colour, Effects, Scenes, Rooms, Settings };

// Tabs in display order. A sheet with one tab shows no tab bar.
std::vector<Tab> tabs_for(const Capabilities& c, const Extras& x);

const char* tab_name(Tab t);

// ---- thermostat setpoints ---------------------------------------------------------------------------------
// Heat/Cool use one value; Auto uses a low (heat) and a high (cool) at least `gap` apart.
enum class Target { Off, Single, Range };
Target target_for(const Capabilities& c, const std::string& hvac_mode);

struct Setpoints { int lo, hi; };
enum class Handle { Lo, Hi };

// Moves one handle to v, clamped to [min, max] and, when `range`, kept `gap` away from the other.
Setpoints move_handle(Setpoints s, Handle h, int v, int min, int max, bool range, int gap);
// The handle closest to a touched value (ties go to Lo unless the touch is above Hi).
Handle nearest_handle(Setpoints s, int v);

}  // namespace hacore
