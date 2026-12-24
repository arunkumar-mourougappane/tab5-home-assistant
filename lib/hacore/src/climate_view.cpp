#include "climate_view.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace hacore {
namespace {

std::string lower(std::string s) {
  for (char& c : s) c = (char)tolower((unsigned char)c);
  return s;
}

const char* const kFanNames[3] = {"auto", "on", "circulate"};

// The entity's spelling of `want` (compared without case) from `list`, or "".
std::string find_ci(const std::vector<std::string>& list, const char* want) {
  for (const std::string& s : list) if (lower(s) == want) return s;
  return "";
}

int mode_of(const std::string& s) {
  const std::string l = lower(s);
  if (l == "off") return 0;
  if (l == "heat") return 1;
  if (l == "cool") return 2;
  if (l == "auto" || l == "heat_cool") return 3;
  return ClimateView::kUnknown;
}

int whole(JsonVariantConst v) { return v.is<double>() || v.is<int>() ? (int)std::lround(v.as<double>()) : ClimateView::kUnknown; }

}  // namespace

bool climate_view(const Capabilities& caps, JsonObjectConst a, ClimateView& out) {
  if (caps.domain != Domain::Climate) return false;
  ClimateView v;
  v.mode = mode_of(caps.state);
  if (caps.max_temp > caps.min_temp && caps.max_temp > 0) {   // 0 and 0 when the entity lists none
    v.min_t = (int)std::ceil(caps.min_temp - 1e-6);
    v.max_t = (int)std::floor(caps.max_temp + 1e-6);
  }
  v.cur = whole(a["current_temperature"]);
  v.humidity = whole(a["current_humidity"]);

  const int single = whole(a["temperature"]);
  if (v.mode == 1) v.lo = single;
  else if (v.mode == 2) v.hi = single;
  else if (v.mode == 3) { v.lo = whole(a["target_temp_low"]); v.hi = whole(a["target_temp_high"]); }

  const std::string act = lower(a["hvac_action"] | "");
  if (act == "heating") v.action = 1;
  else if (act == "cooling") v.action = 2;
  else if (act == "idle" || act == "off") v.action = 0;
  else if (!act.empty()) v.action = 3;

  const std::string fan = lower(a["fan_mode"] | "");
  for (int i = 0; i < 3; i++) if (fan == kFanNames[i]) v.fan = i;

  if (!caps.hvac_modes.empty()) {
    v.mode_ok[0] = !find_ci(caps.hvac_modes, "off").empty();
    v.mode_ok[1] = !find_ci(caps.hvac_modes, "heat").empty();
    v.mode_ok[2] = !find_ci(caps.hvac_modes, "cool").empty();
    v.mode_ok[3] = !find_ci(caps.hvac_modes, "auto").empty() || !find_ci(caps.hvac_modes, "heat_cool").empty();
  }
  if (!caps.fan_modes.empty()) for (int i = 0; i < 3; i++) v.fan_ok[i] = !find_ci(caps.fan_modes, kFanNames[i]).empty();
  out = v;
  return true;
}

ServiceCall climate_cmd_mode(const Capabilities& caps, int mode) {
  if (mode < 0 || mode > 3) return {};
  std::string name;
  switch (mode) {
    case 0: name = "off"; break;
    case 1: name = "heat"; break;
    case 2: name = "cool"; break;
    default: {
      const std::string a = find_ci(caps.hvac_modes, "auto"), h = find_ci(caps.hvac_modes, "heat_cool");
      name = !a.empty() ? a : !h.empty() ? h : "auto";
    }
  }
  JsonDocument d;
  d["hvac_mode"] = name;
  ServiceCall c{"set_hvac_mode", ""};
  serializeJson(d, c.data);
  return c;
}

ServiceCall climate_cmd_target(int mode, int lo, int hi) {
  JsonDocument d;
  if (mode == 1) d["temperature"] = lo;
  else if (mode == 2) d["temperature"] = hi;
  else if (mode == 3) { d["target_temp_low"] = lo; d["target_temp_high"] = hi; }
  else return {};
  ServiceCall c{"set_temperature", ""};
  serializeJson(d, c.data);
  return c;
}

ServiceCall climate_cmd_fan(const Capabilities& caps, int fan) {
  if (fan < 0 || fan > 2) return {};
  const std::string name = find_ci(caps.fan_modes, kFanNames[fan]);
  if (name.empty()) return {};
  JsonDocument d;
  d["fan_mode"] = name;
  ServiceCall c{"set_fan_mode", ""};
  serializeJson(d, c.data);
  return c;
}

int unmet_demand(const ClimateView& v) {
  constexpr int U = ClimateView::kUnknown;
  if (v.cur == U || v.action == U || v.mode <= 0) return 0;
  int want = 0;
  if ((v.mode == 1 || v.mode == 3) && v.lo != U && v.cur < v.lo) want = 1;
  else if ((v.mode == 2 || v.mode == 3) && v.hi != U && v.cur > v.hi) want = 2;
  return want != 0 && v.action != want ? want : 0;
}

}  // namespace hacore
