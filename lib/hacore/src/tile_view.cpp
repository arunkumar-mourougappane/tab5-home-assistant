#include "tile_view.h"

#include <algorithm>
#include <cmath>

namespace hacore {
namespace {

int whole(JsonVariantConst v, int none = -1) { return v.is<double>() || v.is<int>() ? (int)std::lround(v.as<double>()) : none; }

std::string with_pct(const char* word, int pct) { return pct >= 0 ? std::string(word) + " · " + std::to_string(pct) + "%" : word; }

std::string cap(std::string s) {
  if (!s.empty()) s[0] = (char)toupper((unsigned char)s[0]);
  return s;
}

}  // namespace

TileState tile_state(Kind kind, const std::string& state, JsonObjectConst a) {
  TileState t;
  if (state == "unavailable" || state == "unknown" || state.empty()) {
    t.text = "Unavailable";
    return t;
  }
  t.available = true;
  switch (kind) {
    case Kind::Light: {
      t.on = state == "on";
      const int b = whole(a["brightness"]);
      if (t.on && b >= 0) t.level = std::clamp((int)std::lround(b * 100.0 / 255.0), 1, 100);
      t.text = t.on ? with_pct("On", t.level) : "Off";
      break;
    }
    case Kind::Plug:
      t.on = state == "on";
      t.text = t.on ? "On" : "Off";
      break;
    case Kind::Fan: {
      t.on = state == "on";
      t.text = t.on ? with_pct("On", whole(a["percentage"])) : "Off";
      break;
    }
    case Kind::Humidifier:
      t.on = state == "on";
      t.text = t.on ? with_pct("On", whole(a["humidity"])) : "Off";
      break;
    case Kind::Media:
      t.on = state == "playing" || state == "on" || state == "buffering" || state == "paused";
      t.text = state == "playing" ? "Playing" : state == "paused" ? "Paused" : state == "off" ? "Off" : state == "idle" ? "Idle" : cap(state);   // "on" and "standby" fall to cap()
      break;
    case Kind::Vacuum:
      t.on = state == "cleaning" || state == "returning";
      t.text = cap(state);
      break;
    case Kind::Climate: {
      const std::string act = a["hvac_action"] | "";
      const int cur = whole(a["current_temperature"]);
      t.on = state != "off";
      std::string word = state == "off" ? "Off" : act == "heating" ? "Heating" : act == "cooling" ? "Cooling" : act == "idle" ? "Idle" : cap(act.empty() ? state : act);
      t.text = cur >= 0 ? word + " · " + std::to_string(cur) + "°" : word;
      break;
    }
    case Kind::Door:
      t.on = state == "on";   // a binary sensor is "on" when open
      t.text = t.on ? "Open" : "Closed";
      break;
    case Kind::Scene:
      t.text = "Scene";
      break;
    case Kind::None:
      t.text = cap(state);
      break;
  }
  return t;
}

TileTap tile_tap(Kind kind, const std::string& id, bool on) {
  const std::string domain = id.substr(0, id.find('.'));
  switch (kind) {
    case Kind::Light:
    case Kind::Plug:
    case Kind::Fan:
    case Kind::Humidifier: return {domain, on ? "turn_off" : "turn_on"};
    case Kind::Scene: return {"scene", "turn_on"};
    default: return {};
  }
}

bool kind_has_sheet(Kind kind) {
  return kind == Kind::Climate || kind == Kind::Light || kind == Kind::Media || kind == Kind::Humidifier || kind == Kind::Fan || kind == Kind::Vacuum;
}

}  // namespace hacore
