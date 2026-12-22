#include "ctl_view.h"

#include <algorithm>
#include <cmath>

namespace hacore {
namespace {

CtlSpec power() {
  CtlSpec s;
  s.type = CtlType::Power;
  s.key = "power";
  s.label = "Power";
  return s;
}
CtlSpec choice(const char* key, const char* label, const std::vector<std::string>& options) {
  CtlSpec s;
  s.type = CtlType::Choice;
  s.key = key;
  s.label = label;
  s.options = options;
  return s;
}
CtlSpec action(const char* key, const char* label, const char* icon) {
  CtlSpec s;
  s.type = CtlType::Action;
  s.key = key;
  s.label = label;
  s.icon = icon;
  return s;
}

int whole(JsonVariantConst v) { return v.is<double>() || v.is<int>() ? (int)std::lround(v.as<double>()) : CtlView::kUnknown; }

int index_of(const std::vector<std::string>& list, const std::string& s) {
  for (size_t i = 0; i < list.size(); i++) if (list[i] == s) return (int)i;
  return CtlView::kUnknown;
}

std::string cap(const std::string& s) { return s.empty() ? s : std::string(1, (char)toupper((unsigned char)s[0])) + s.substr(1); }

CtlCall make(const std::string& domain, const char* service, JsonDocument& d) {
  CtlCall c{domain, service, ""};
  if (!d.isNull()) serializeJson(d, c.data);
  return c;
}

}  // namespace

std::string ctl_option_label(const std::string& option) {
  std::string s = cap(option);
  for (char& c : s) if (c == '_') c = ' ';
  return s;
}

bool ctl_sheet(const Capabilities& caps, CtlSheet& out) {
  CtlSheet s;
  switch (caps.domain) {
    case Domain::Humidifier: {
      s.icon = "drop";
      s.controls.push_back(power());
      CtlSpec t;
      t.type = CtlType::Slider;
      t.key = "target";
      t.label = "Target humidity";
      t.lo = caps.min_humidity;
      t.hi = caps.max_humidity > caps.min_humidity ? caps.max_humidity : caps.min_humidity + 1;
      s.controls.push_back(t);
      if (caps.has_modes && !caps.modes.empty()) s.controls.push_back(choice("mode", "Mode", caps.modes));
      break;
    }
    case Domain::Fan: {
      s.icon = "fan";
      s.controls.push_back(power());
      if (caps.speeds > 0) {
        CtlSpec t;
        t.type = CtlType::Slider;
        t.key = "speed";
        t.label = "Speed";
        t.lo = std::max(1, 100 / caps.speeds);
        t.hi = 100;
        s.controls.push_back(t);
      }
      if (caps.presets && !caps.preset_modes.empty()) s.controls.push_back(choice("mode", "Mode", caps.preset_modes));
      break;
    }
    case Domain::Vacuum: {
      s.icon = "vac";
      if (caps.start) s.controls.push_back(action("start", "Start", "play"));
      if (caps.pause) s.controls.push_back(action("pause", "Pause", "pause"));
      if (caps.dock) s.controls.push_back(action("dock", "Dock", "dock"));
      if (caps.locate) s.controls.push_back(action("locate", "Locate", "pin"));
      if (caps.suction && !caps.fan_speeds.empty()) s.controls.push_back(choice("suction", "Suction", caps.fan_speeds));
      break;
    }
    default: return false;
  }
  out = std::move(s);
  return true;
}

bool ctl_view(const Capabilities& caps, const CtlSheet& sheet, JsonObjectConst a, CtlView& out) {
  if (sheet.controls.empty() && caps.domain != Domain::Vacuum) return false;
  CtlView v;
  v.available = caps.state != "unavailable" && caps.state != "unknown" && !caps.state.empty();
  v.values.assign(sheet.controls.size(), CtlView::kUnknown);
  if (!v.available) { v.sub = "Unavailable"; out = v; return true; }
  switch (caps.domain) {
    case Domain::Humidifier:
    case Domain::Fan: {
      v.on = caps.state == "on";
      const bool hum = caps.domain == Domain::Humidifier;
      const int target = whole(a[hum ? "humidity" : "percentage"]);
      const std::string mode = a[hum ? "mode" : "preset_mode"] | "";
      for (size_t i = 0; i < sheet.controls.size(); i++) {
        const CtlSpec& c = sheet.controls[i];
        if (c.type == CtlType::Power) v.values[i] = v.on ? 1 : 0;
        else if (c.type == CtlType::Slider && v.on) v.values[i] = target;
        else if (c.type == CtlType::Choice && v.on) v.values[i] = index_of(c.options, mode);
      }
      v.sub = v.on ? "On" : "Off";
      if (v.on && !mode.empty()) v.sub += " · " + ctl_option_label(mode);
      if (v.on && !hum && target >= 0) v.sub += " · " + std::to_string(target) + "%";
      if (hum) {
        const int now = whole(a["current_humidity"]);
        if (now >= 0) v.sub += " · now " + std::to_string(now) + "%";
      }
      break;
    }
    case Domain::Vacuum: {
      v.on = caps.state == "cleaning" || caps.state == "returning";
      const std::string suction = a["fan_speed"] | "";
      for (size_t i = 0; i < sheet.controls.size(); i++)
        if (sheet.controls[i].type == CtlType::Choice) v.values[i] = index_of(sheet.controls[i].options, suction);
      v.sub = ctl_option_label(caps.state);
      const int bat = whole(a["battery_level"]);
      if (bat >= 0) v.sub += " · Battery " + std::to_string(bat) + "%";
      break;
    }
    default: return false;
  }
  out = v;
  return true;
}

CtlCall ctl_cmd(const Capabilities& caps, const CtlSheet& sheet, int index, int value) {
  if (index < 0 || (size_t)index >= sheet.controls.size()) return {};
  const CtlSpec& c = sheet.controls[index];
  const std::string domain = caps.entity_id.substr(0, caps.entity_id.find('.'));
  JsonDocument d;
  switch (c.type) {
    case CtlType::Power: return make(domain, value ? "turn_on" : "turn_off", d);
    case CtlType::Slider: {
      const int v = std::clamp(value, c.lo, c.hi);
      if (c.key == "target") { d["humidity"] = v; return make(domain, "set_humidity", d); }
      d["percentage"] = v;
      return make(domain, "set_percentage", d);
    }
    case CtlType::Choice: {
      if (value < 0 || (size_t)value >= c.options.size()) return {};
      if (c.key == "suction") { d["fan_speed"] = c.options[value]; return make(domain, "set_fan_speed", d); }
      if (domain == "fan") { d["preset_mode"] = c.options[value]; return make(domain, "set_preset_mode", d); }
      d["mode"] = c.options[value];
      return make(domain, "set_mode", d);
    }
    case CtlType::Action: {
      const char* svc = c.key == "start" ? "start" : c.key == "pause" ? "pause" : c.key == "dock" ? "return_to_base" : c.key == "locate" ? "locate" : "";
      if (!*svc) return {};
      return make(domain, svc, d);
    }
  }
  return {};
}

}  // namespace hacore
