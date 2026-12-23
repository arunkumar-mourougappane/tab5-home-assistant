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

int glow_colour(int r, int g, int b) {
  if (r < 0 || g < 0 || b < 0 || r > 255 || g > 255 || b > 255) return -1;
  const int hi = std::max({r, g, b}), lo = std::min({r, g, b});
  if (hi == 0 || (hi - lo) * 100 < hi * 30) return -1;
  return (r << 16) | (g << 8) | b;
}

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
      if (t.on && a["rgb_color"].is<JsonArrayConst>() && a["rgb_color"].size() == 3) {
        JsonArrayConst c = a["rgb_color"].as<JsonArrayConst>();
        t.glow = glow_colour(whole(c[0]), whole(c[1]), whole(c[2]));
      }
      break;
    }
    case Kind::Plug:
      t.on = state == "on";
      t.text = t.on ? "On" : "Off";
      break;
    case Kind::Fan: {
      t.on = state == "on";
      const int pct = whole(a["percentage"]);
      t.text = t.on ? with_pct("On", pct) : "Off";
      if (t.on) {   // faster at a higher speed: 0% turns once in 2.6 s, 100% in 0.7 s
        t.motion = TileMotion::Spin;
        t.period_ms = pct < 0 ? kSpinUnknownMs : kSpinSlowMs - (kSpinSlowMs - kSpinFastMs) * std::clamp(pct, 0, 100) / 100;
      }
      break;
    }
    case Kind::Humidifier:
      t.on = state == "on";
      t.text = t.on ? with_pct("On", whole(a["humidity"])) : "Off";
      break;
    case Kind::Media:
      t.on = state == "playing" || state == "on" || state == "buffering" || state == "paused";
      if (state == "playing") t.motion = TileMotion::Equaliser;   // paused and buffering stay still
      t.text = state == "playing" ? "Playing" : state == "paused" ? "Paused" : state == "off" ? "Off" : state == "idle" ? "Idle" : cap(state);   // "on" and "standby" fall to cap()
      break;
    case Kind::Vacuum:
      t.on = state == "cleaning" || state == "returning";
      t.text = cap(state);
      if (state == "cleaning") { t.motion = TileMotion::Ring; t.period_ms = kRingMs; }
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

bool power_kind(Kind kind) { return kind == Kind::Light || kind == Kind::Plug; }

RoomPower room_power(const Kind* kinds, const TileState* states, size_t n) {
  bool any = false, any_on = false;
  for (size_t i = 0; i < n; i++) {
    if (!power_kind(kinds[i]) || !states[i].available) continue;
    any = true;
    any_on = any_on || states[i].on;
  }
  return !any ? RoomPower::None : any_on ? RoomPower::TurnOff : RoomPower::TurnOn;
}

bool room_has_power(const Kind* kinds, size_t n) {
  for (size_t i = 0; i < n; i++) if (power_kind(kinds[i])) return true;
  return false;
}

}  // namespace hacore
