#pragma once
// What the thermostat dial may show and take, as pure functions so the rules are tested on the host.
//
// The panel's own range is 65 to 85 °F in every mode (a 99 °F cooling setpoint is one tap away on a wall panel). Inside that, the
// thermostat's limits win: the entity's min_temp / max_temp for the mode it is in. A Sensi only reports its own limits for the mode
// it is in (Heat's maximum while in Heat, Cool's minimum while in Cool) and 45 to 99 in Auto, so the panel remembers the last limit
// it saw for each and uses it for the matching handle in Auto.
#include "climate_view.h"

namespace hacore {

constexpr int kPanelMin = 65, kPanelMax = 85;

struct Range {
  int lo, hi;
  bool lo_panel, hi_panel;   // true when that end is the panel's own 65 / 85 and not the thermostat's: the note names who set the limit
};

struct LearnedLimits {
  int heat_max = ClimateView::kUnknown;   // the entity's max_temp last seen in Heat
  int cool_min = ClimateView::kUnknown;   // the entity's min_temp last seen in Cool
};
// Remember what `v` says about its own mode (Heat: its maximum, Cool: its minimum). Other modes leave them as they are.
void learn_limits(LearnedLimits& l, const ClimateView& v);

// The range one handle may take. `mode` is the thermostat's mode (0 Off, 1 Heat, 2 Cool, 3 Auto); `handle` is 0 for the Heat/low
// handle and 1 for the Cool/high one (it only matters in Auto, where the two have different limits). `min_t`/`max_t` are the entity's
// (ClimateView::kUnknown when it did not say). If the panel's range and the thermostat's do not overlap the result is one value, the
// panel's nearest end, and the dial cannot move.
Range handle_range(int mode, int handle, int min_t, int max_t, const LearnedLimits& learned);

// What the dial scale spans: the union of both handles' ranges, widened to include a setpoint the thermostat already has outside the
// panel's range (set from the Sensi app, say). That value is shown, and the handle can only be moved back inside the range.
Range dial_scale(int mode, int min_t, int max_t, const LearnedLimits& learned, int lo_value, int hi_value);

// Moves handle `h` (0 low, 1 high) of `s` to `v`: clamped to that handle's own range, and in Auto (`range`) the two stay `gap` apart,
// the handle that was not touched giving way inside its own range. If it cannot give way the moved handle stops short of it.
Setpoints move_setpoint(Setpoints s, int h, int v, const Range& lo_r, const Range& hi_r, bool range, int gap);

// The action to show for a view: the thermostat's hvac_action unless it cannot be true of the mode and temperatures, which is a
// thermostat still reporting the previous mode's action (Sensi: about 30 s of "cooling" after switching to Heat). Returns the
// ClimateView::action values, 0 for "show Idle".
int shown_action(const ClimateView& v);

}  // namespace hacore
