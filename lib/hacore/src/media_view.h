#pragma once
// A media player entity (TV, projector, speaker) as the media sheet shows it, and the service calls its controls turn into.
// Pure functions over the stored attributes, tested on the host. Volume is a percentage; Home Assistant stores 0.0 to 1.0.
#include <string>

#include "capabilities.h"

namespace hacore {

struct MediaView {
  bool available = false;   // false for "unavailable" and "unknown": show the sheet as offline, not as off
  bool on = false;          // anything but off and standby
  bool playing = false;
  std::string state;        // "Playing", "Paused", "On", "Off", ... for the sub-title
  std::string title, artist;
  int source = -1;          // index into caps.source_list, -1 when none or not in the list
  int volume = -1;          // 0 to 100, -1 when not reported
  int muted = -1;           // 0 or 1, -1 when not reported
};

// False if `caps` is not a media player.
bool media_view(const Capabilities& caps, JsonObjectConst attrs, MediaView& out);

struct MediaCall {
  std::string service, data;   // domain is "media_player"; data is a JSON object, or "" for none
};

MediaCall media_cmd_power(bool on);
MediaCall media_cmd_play_pause(bool playing_now);   // pauses a player that is playing, plays otherwise
MediaCall media_cmd_previous();
MediaCall media_cmd_next();
MediaCall media_cmd_volume(int percent);            // volume_set, clamped to 0 to 100
MediaCall media_cmd_volume_step(bool up);
MediaCall media_cmd_mute(bool mute);
// Empty service for an index outside caps.source_list.
MediaCall media_cmd_source(const Capabilities& caps, int index);

}  // namespace hacore
