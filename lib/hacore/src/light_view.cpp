#include "light_view.h"

#include <algorithm>
#include <cmath>

namespace hacore {
namespace {

int whole(JsonVariantConst v) { return v.is<double>() || v.is<int>() ? (int)std::lround(v.as<double>()) : LightView::kUnknown; }

LightCall make(const char* service, JsonDocument& d) {
  LightCall c{service, ""};
  if (!d.isNull()) serializeJson(d, c.data);
  return c;
}

}  // namespace

bool light_view(const Capabilities& caps, JsonObjectConst a, LightView& out) {
  if (caps.domain != Domain::Light) return false;
  LightView v;
  v.available = caps.state == "on" || caps.state == "off";
  v.on = caps.state == "on";
  if (v.on) {
    const int b = whole(a["brightness"]);
    if (b != LightView::kUnknown) v.brightness = std::clamp((int)std::lround(b * 100.0 / 255.0), 1, 100);
    v.kelvin = whole(a["color_temp_kelvin"]);
    JsonArrayConst hs = a["hs_color"];
    if (hs.size() == 2) {
      v.hue = std::clamp(whole(hs[0]), 0, 359);
      v.sat = std::clamp(whole(hs[1]), 0, 100);
    }
    const std::string e = a["effect"] | "";
    for (size_t i = 0; i < caps.effect_list.size(); i++) if (caps.effect_list[i] == e) v.effect = (int)i;
  }
  out = v;
  return true;
}

LightCall light_cmd_power(bool on) {
  JsonDocument d;
  return make(on ? "turn_on" : "turn_off", d);
}

LightCall light_cmd_brightness(int percent) {
  JsonDocument d;
  d["brightness_pct"] = std::clamp(percent, 1, 100);
  return make("turn_on", d);
}

LightCall light_cmd_kelvin(const Capabilities& caps, int kelvin) {
  if (caps.kelvin_min > 0 && caps.kelvin_max >= caps.kelvin_min) kelvin = std::clamp(kelvin, caps.kelvin_min, caps.kelvin_max);
  JsonDocument d;
  d["color_temp_kelvin"] = kelvin;
  return make("turn_on", d);
}

LightCall light_cmd_hs(int hue, int sat) {
  JsonDocument d;
  JsonArray hs = d["hs_color"].to<JsonArray>();
  hs.add(std::clamp(hue, 0, 359));
  hs.add(std::clamp(sat, 0, 100));
  return make("turn_on", d);
}

LightCall light_cmd_effect(const Capabilities& caps, int index) {
  if (index < 0 || (size_t)index >= caps.effect_list.size()) return {};
  JsonDocument d;
  d["effect"] = caps.effect_list[index];
  return make("turn_on", d);
}

}  // namespace hacore
