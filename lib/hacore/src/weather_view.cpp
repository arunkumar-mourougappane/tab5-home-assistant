#include "weather_view.h"

#include <algorithm>
#include <cmath>

namespace hacore {
namespace {

int whole(JsonVariantConst v) { return v.is<double>() || v.is<int>() ? (int)std::lround(v.as<double>()) : WeatherView::kUnknown; }

struct Cond { const char* state; const char* word; const char* icon; };
const Cond kConditions[] = {
    {"sunny", "Sunny", "sun"},
    {"clear-night", "Clear", "moon"},
    {"partlycloudy", "Partly cloudy", "cloud_sun"},
    {"cloudy", "Cloudy", "cloud"},
    {"fog", "Fog", "fog"},
    {"rainy", "Rain", "rain"},
    {"pouring", "Heavy rain", "rain"},
    {"lightning", "Thunderstorm", "storm"},
    {"lightning-rainy", "Thunderstorm", "storm"},
    {"snowy", "Snow", "snowcloud"},
    {"snowy-rainy", "Sleet", "snowcloud"},
    {"hail", "Hail", "snowcloud"},
    {"windy", "Windy", "wind"},
    {"windy-variant", "Windy", "wind"},
    {"exceptional", "Severe weather", "alert"},
};

}  // namespace

WeatherView weather_view(const std::string& state, JsonObjectConst a) {
  WeatherView v;
  v.available = !state.empty() && state != "unavailable" && state != "unknown";
  if (!v.available) return v;
  v.icon = "cloud";
  v.condition = state;
  for (const Cond& c : kConditions) {
    if (state == c.state) { v.condition = c.word; v.icon = c.icon; break; }
  }
  v.temp = whole(a["temperature"]);
  v.humidity = whole(a["humidity"]);
  if (v.humidity != WeatherView::kUnknown) v.humidity = std::clamp(v.humidity, 0, 100);
  const std::string u = a["temperature_unit"] | "";
  if (u.size() >= 1 && (u.back() == 'C' || u.back() == 'F')) v.unit = u.back();
  return v;
}

}  // namespace hacore
