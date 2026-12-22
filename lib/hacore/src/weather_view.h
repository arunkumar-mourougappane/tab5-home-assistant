#pragma once
// A weather entity as the clock screen shows it. Pure functions over the stored state and attributes, tested on the host.
// Home Assistant's state is the condition ("partlycloudy"); the temperature is in the unit the attributes say.
#include <string>

#include "capabilities.h"

namespace hacore {

struct WeatherView {
  static constexpr int kUnknown = -999;
  bool available = false;   // false for "unavailable" and "unknown"
  std::string condition;    // "Partly cloudy"
  std::string icon;         // a name from the icon table, at its large size
  int temp = kUnknown;      // rounded, in the entity's own unit
  char unit = 0;            // 'C' or 'F' from temperature_unit, 0 when not reported
  int humidity = kUnknown;  // percent
};

WeatherView weather_view(const std::string& state, JsonObjectConst attrs);

}  // namespace hacore
