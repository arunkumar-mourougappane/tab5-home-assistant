#pragma once
// The saved dashboard layout (LittleFS /profile.json, docs/design/02-architecture.md §3). Secrets are not in it.
#include <string>
#include <vector>

namespace hacore {

// What a tile is. Lights on a service device are Light with `group` set; smart plugs are Plug.
enum class Kind { None, Light, Plug, Media, Fan, Humidifier, Vacuum, Climate, Door, Scene };

const char* kind_name(Kind k);          // "light", "plug", ...; "" for None
Kind kind_from_name(const char* s);     // None when unknown

struct Panel {
  std::string name = "Tab5", start = "home", motion = "full";   // start: "home" or "clock"
  std::string weather;   // entity id of the weather entity the clock screen shows; empty for none
  int dim_after_s = 60, brightness = 80;
};

struct ProfileRoom {
  std::string id, name, icon;
};

struct ProfileEntity {
  std::string id, room, name;
  Kind kind = Kind::None;
  bool group = false;
  int at = 0;   // only for a hidden device (Profile::off): how many shown devices came before it, so showing it again puts it back in place
};

inline constexpr const char* kNoRoom = "_none";
inline constexpr int kProfileVersion = 1;

struct Profile {
  int v = kProfileVersion;
  Panel panel;
  std::string ha_url, ha_uuid;
  std::vector<ProfileRoom> rooms;
  std::vector<ProfileEntity> entities;
  std::vector<ProfileEntity> off;   // devices the person hid on the panel (Manage devices): kept whole so they can be shown again without asking Home Assistant
  std::vector<std::string> favourite_scenes, hidden;   // hidden: candidates the setup page left out, ids only
  std::string extra;   // top-level fields this firmware does not know, as a JSON object; written back unchanged

  const ProfileEntity* find(const std::string& id) const;
};

enum class ParseResult { Ok, Invalid, TooNew };

// TooNew: written by a newer firmware. Leave the file alone rather than overwrite it with a lossy copy.
// On Ok the profile is consistent: unknown kinds and repeated ids are dropped, an entity whose room is missing
// moves to kNoRoom (which is added), and favourites that are not scenes in the profile are dropped.
ParseResult profile_parse(const char* json, Profile& out);
std::string profile_serialize(const Profile& p);

}  // namespace hacore
