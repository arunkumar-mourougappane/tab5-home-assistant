#pragma once
// The humidifier, purifier (fan) and vacuum sheets are one layout driven by this spec: a list of controls built from what the
// entity reports, the values those controls show for the current state, and the service call a control turns into. Pure
// functions, tested on the host. A control's value is an int: 0 or 1 for Power, the number for a Slider, an index into
// `options` for a Choice, and unused for an Action.
#include <string>
#include <vector>

#include "capabilities.h"

namespace hacore {

enum class CtlType { Power, Slider, Choice, Action };

struct CtlSpec {
  CtlType type = CtlType::Power;
  std::string key;                    // "power", "target", "mode", "speed", "suction", "start", "pause", "dock", "locate"
  std::string label;                  // "Target humidity", "Mode", "Start"
  std::string icon;                   // Action buttons only
  int lo = 0, hi = 100;               // Slider
  std::string unit = "%";             // Slider read-out suffix
  std::vector<std::string> options;   // Choice: the original Home Assistant strings (sent as they are)
};

struct CtlSheet {
  std::string icon;                   // the sheet's header icon
  std::vector<CtlSpec> controls;      // in the order the layout places them
};

// False for domains without one of these sheets.
bool ctl_sheet(const Capabilities& caps, CtlSheet& out);

struct CtlView {
  static constexpr int kUnknown = -999;
  bool available = false;             // false for "unavailable" and "unknown": show the sheet as offline, not as off
  bool on = false;                    // lit state: humidifier or fan on, vacuum cleaning or returning
  std::string sub;                    // the sub-title: "On · Auto · now 48%", "Cleaning · Battery 82%"
  std::vector<int> values;            // one per control of the sheet, kUnknown when not reported
};

// False if `caps` has no sheet. `values` has one entry per control.
bool ctl_view(const Capabilities& caps, const CtlSheet& sheet, JsonObjectConst attrs, CtlView& out);

struct CtlCall {
  std::string domain, service, data;   // data is a JSON object, or "" for none; service is empty when the call makes no sense
};

// The call for control `index` set to `value`. For an Action `value` is ignored.
CtlCall ctl_cmd(const Capabilities& caps, const CtlSheet& sheet, int index, int value);

// "auto" -> "Auto", "max_plus" -> "Max plus": how an option is shown.
std::string ctl_option_label(const std::string& option);

}  // namespace hacore
