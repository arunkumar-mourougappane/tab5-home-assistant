#include "thermo_range.h"

#include <algorithm>

namespace hacore {
namespace {
constexpr int U = ClimateView::kUnknown;

Range panel_range() { return {kPanelMin, kPanelMax, true, true}; }

// [lo, hi] cut to the panel's range; the ends say which side set them.
Range cut(int lo, int hi) {
  Range r = panel_range();
  if (lo != U && lo > r.lo) { r.lo = lo; r.lo_panel = false; }
  if (hi != U && hi < r.hi) { r.hi = hi; r.hi_panel = false; }
  if (lo != U && lo == kPanelMin) r.lo_panel = true;   // the panel's floor is the same number: name the panel's
  if (r.hi < r.lo) {                                   // no overlap: one value, the panel's nearest end
    const int v = (hi != U && hi < kPanelMin) ? kPanelMin : kPanelMax;
    r.lo = r.hi = v;
  }
  return r;
}
}  // namespace

void learn_limits(LearnedLimits& l, const ClimateView& v) {
  if (v.mode == 1 && v.max_t != U) l.heat_max = v.max_t;
  if (v.mode == 2 && v.min_t != U) l.cool_min = v.min_t;
}

Range handle_range(int mode, int handle, int min_t, int max_t, const LearnedLimits& learned) {
  if (mode == 3) {   // the entity says 45 to 99 here: only what was learned in Heat and Cool is the thermostat's own
    return handle == 0 ? cut(U, learned.heat_max) : cut(learned.cool_min, U);
  }
  return cut(min_t, max_t);
}

Range dial_scale(int mode, int min_t, int max_t, const LearnedLimits& learned, int lo_value, int hi_value) {
  const Range a = handle_range(mode, 0, min_t, max_t, learned), b = handle_range(mode, 1, min_t, max_t, learned);
  Range s = {std::min(a.lo, b.lo), std::max(a.hi, b.hi), a.lo <= b.lo ? a.lo_panel : b.lo_panel, a.hi >= b.hi ? a.hi_panel : b.hi_panel};
  const int vals[2] = {lo_value, hi_value};
  // only the values the mode uses count: Heat shows the low one, Cool the high one, Auto both
  for (int i = 0; i < 2; i++) {
    const int v = vals[i];
    if (v == U) continue;
    if ((mode == 1 && i == 1) || (mode == 2 && i == 0) || mode == 0) continue;
    if (v < s.lo) s.lo = v;
    if (v > s.hi) s.hi = v;
  }
  return s;
}

Setpoints move_setpoint(Setpoints s, int h, int v, const Range& lo_r, const Range& hi_r, bool range, int gap) {
  if (h == 0) {
    s.lo = std::clamp(v, lo_r.lo, lo_r.hi);
    if (range && s.hi < s.lo + gap) {
      s.hi = std::min(s.lo + gap, hi_r.hi);
      if (s.hi < s.lo + gap) s.lo = std::max(lo_r.lo, s.hi - gap);
    }
  } else {
    s.hi = std::clamp(v, hi_r.lo, hi_r.hi);
    if (range && s.lo > s.hi - gap) {
      s.lo = std::max(s.hi - gap, lo_r.lo);
      if (s.lo > s.hi - gap) s.hi = std::min(hi_r.hi, s.lo + gap);
    }
  }
  return s;
}

int shown_action(const ClimateView& v) {
  if (v.action == U) return U;
  const int m = v.mode;
  if (m == 0) return v.action == 3 ? 3 : 0;          // Off: nothing runs
  if (v.action == 1) {                                // heating
    if (m == 2) return 0;
    if (m == 3 && v.cur != U && v.hi != U && v.cur > v.hi) return 0;   // asked to cool, so the heating is the previous action
    return 1;
  }
  if (v.action == 2) {                                // cooling
    if (m == 1) return 0;
    if (m == 3 && v.cur != U && v.lo != U && v.cur < v.lo) return 0;
    return 2;
  }
  return v.action;
}

}  // namespace hacore
