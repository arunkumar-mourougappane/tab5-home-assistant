#pragma once
// A climate entity as the thermostat sheet shows it, and the service calls the sheet's controls turn into. Pure
// functions over the stored attributes, so the mapping is tested on the host. The mode, action and fan indices are the
// sheet's own: mode 0 Off, 1 Heat, 2 Cool, 3 Auto; fan 0 Auto, 1 On, 2 Circulate.
#include <string>

#include "capabilities.h"

namespace hacore {

struct ClimateView {
  static constexpr int kUnknown = -999;
  int mode = kUnknown;
  int lo = kUnknown, hi = kUnknown;   // Heat sets lo, Cool sets hi, Auto sets both; Off sets neither
  int cur = kUnknown;                 // current temperature
  int humidity = kUnknown;            // current humidity
  int action = kUnknown;              // 0 idle or off, 1 heating, 2 cooling, 3 fan, drying or other
  int fan = kUnknown;
  int min_t = kUnknown, max_t = kUnknown;   // the lowest and highest setpoint the entity takes (its min_temp / max_temp), whole degrees inside them
  bool mode_ok[4] = {true, true, true, true};   // false for modes the entity does not list
  bool fan_ok[3] = {true, true, true};
};

// Heat (1) or cool (2) that the setpoints ask for and the thermostat's reported action is not delivering, else 0. This is what an HVAC
// protection delay looks like from here (Sensi's A/C Protection, a compressor's minimum off time): the thermostat accepts the mode and
// the setpoint at once and starts the equipment later, and after a mode change it can keep reporting the old action for as long.
// Seen on a Sensi: 28 s idle with the room 1 degree past the setpoint, 30 s of "cooling" after switching to Heat. It cannot tell a
// delay from a thermostat's own differential (a degree or two of slack before it calls), so the sheet only says "Waiting" after a few
// seconds of it and stops after five minutes. 0 when the mode is Off, the temperatures are unknown or the action is not reported.
int unmet_demand(const ClimateView& v);

// `caps` and `attrs` come from the store (StateStore::capabilities and EntityState::attrs). False if `caps` is not a
// climate entity. Temperatures are rounded to whole degrees: the sheet's dial has one-degree steps.
bool climate_view(const Capabilities& caps, JsonObjectConst attrs, ClimateView& out);

// service == "" means there is nothing to send (for example a setpoint while Off).
struct ServiceCall {
  std::string service, data;   // domain is "climate"; data is a JSON object, or "" for none
};

// Mode 3 is sent as whichever of "auto" or "heat_cool" the entity lists ("auto" if neither is listed).
ServiceCall climate_cmd_mode(const Capabilities& caps, int mode);
// Heat sends `temperature` = lo, Cool sends `temperature` = hi, Auto sends target_temp_low and target_temp_high.
ServiceCall climate_cmd_target(int mode, int lo, int hi);
// Sends the entity's own spelling of the mode ("Circulate", not "circulate").
ServiceCall climate_cmd_fan(const Capabilities& caps, int fan);

}  // namespace hacore
