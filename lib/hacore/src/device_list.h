#pragma once
// The "choose devices" step: what the setup page is shown, and which ids it may send back. Pure C++, host-tested.
#include <cstdint>
#include <string>
#include <vector>

#include "registry.h"
#include "selection.h"

namespace hacore {

struct DeviceList {
  std::string json;                  // the body of GET /api/devices
  std::vector<std::string> offered;  // every id in `json`; a commit may choose only from these
};

// Offers the candidates the rules would not hide, each ticked by default on the page. The rest are only counted
// (`left_out`): the page says how many were left out and why they are not listed (hidden in Home Assistant, a
// diagnostic, a duplicate).
//   {"rooms":[{"id","name"}], "items":[{"id","name","room","type","unavailable"}], "left_out":N, "generation":G}
// `rooms` holds only the areas that have an offered item, in registry order, with "Whole home" (id "_none") last when
// any offered item has no area. `generation` is that of the saved profile (0 when there is none); the commit sends it back.
DeviceList device_list(const Registry& reg, const std::vector<Candidate>& cands, uint32_t generation);

}  // namespace hacore
