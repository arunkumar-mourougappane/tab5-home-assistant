#pragma once
// A light entity as the lamp sheet shows it, and the service calls its controls turn into. Pure functions over the stored
// attributes, tested on the host. Brightness is a percentage (1 to 100) because that is what the slider shows and what
// `brightness_pct` takes; Home Assistant stores 0 to 255.
#include <string>

#include "capabilities.h"

namespace hacore {

struct LightView {
  static constexpr int kUnknown = -999;
  bool available = false;        // false for "unavailable" and "unknown": show the sheet as offline, not as off
  bool on = false;
  int brightness = kUnknown;     // 1 to 100 while on; kUnknown when off or not reported
  int kelvin = kUnknown;         // while on in a colour-temperature mode
  int hue = kUnknown, sat = kUnknown;   // hs_color, while on in a colour mode (hue 0 to 359, saturation 0 to 100)
  int effect = kUnknown;         // index into caps.effect_list; kUnknown for none
};

// False if `caps` is not a light.
bool light_view(const Capabilities& caps, JsonObjectConst attrs, LightView& out);

struct LightCall {
  std::string service, data;     // domain is "light"; data is a JSON object, or "" for none
};

LightCall light_cmd_power(bool on);
// Turns the light on at this brightness (1 to 100): setting brightness on a light that is off also switches it on.
LightCall light_cmd_brightness(int percent);
// Clamped to the light's own range when it reports one.
LightCall light_cmd_kelvin(const Capabilities& caps, int kelvin);
LightCall light_cmd_hs(int hue, int sat);
// Empty service for an index outside caps.effect_list.
LightCall light_cmd_effect(const Capabilities& caps, int index);

}  // namespace hacore
