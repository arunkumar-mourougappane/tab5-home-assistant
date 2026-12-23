#pragma once
// What the clock screen (ambient mode) says about the lights. Pure, tested on the host. The words carry the meaning; colour only backs them up.
#include <string>

namespace hacore {

// `total` counts the lights that are reachable, `on` those lit. Empty when there are none to speak of (the line is then not shown).
std::string lights_summary(int on, int total);

}  // namespace hacore
