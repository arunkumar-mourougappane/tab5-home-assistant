#pragma once
// Turns the registries plus the current states into the list the "choose devices" step shows, and the chosen
// ones into a Profile. The rules are the ones in docs/design/02-architecture.md §2.
#include <string>
#include <vector>

#include "capabilities.h"
#include "profile.h"
#include "registry.h"

namespace hacore {

// Kind a state tile has for this entity; None when the panel has no tile for it.
Kind kind_of(const Capabilities& c);

// Why a candidate starts hidden. None means it is offered normally.
enum class Hide { None, Category, HiddenByUser, DeviceDisabled, Duplicate };

struct Candidate {
  std::string id, name, room, platform;   // room is an area id, "" for none
  Kind kind = Kind::None;
  bool group = false;
  bool available = true;                  // state is not "unavailable"
  Hide hide = Hide::None;
};

// One candidate per registry entity that has a state and a tile kind, ordered by room (registry order, no-room
// last), then kind, then name. States without a registry entry (no unique id, so no room) are not offered.
//
// Duplicates: the same kind and name from different integrations (a TV that exposes both Cast and Android TV
// players). The best one stays: available, then the TV (device class tv), then one that can switch on and off, then a
// volume slider (steps next), then most features, then one that has a room, then the first. The
// others from a different integration start hidden, and the kept one takes a room from a duplicate when it has none.
std::vector<Candidate> suggest(const Registry& r, const std::vector<Capabilities>& states);

// Builds a profile from the chosen ids. Rooms are the areas that hold a chosen entity, in registry order, plus
// "Whole home" when any chosen entity has no room. `hidden` records candidates offered normally that were not chosen,
// so "Manage devices" does not offer them again.
Profile build_profile(const Registry& r, const std::vector<Candidate>& all, const std::vector<std::string>& chosen, const std::string& ha_url);

}  // namespace hacore
