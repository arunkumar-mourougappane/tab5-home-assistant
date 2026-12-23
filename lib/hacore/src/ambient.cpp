#include "ambient.h"

namespace hacore {

std::string lights_summary(int on, int total) {
  if (total <= 0) return "";
  if (on < 0) on = 0;
  if (on > total) on = total;
  if (total == 1) return on ? "Light on" : "Light off";
  if (on == 0) return "All lights off";
  if (on == total) return "All " + std::to_string(total) + " lights on";
  return std::to_string(on) + " of " + std::to_string(total) + " lights on";
}

}  // namespace hacore
