#include "media_view.h"

#include <algorithm>
#include <cmath>

namespace hacore {
namespace {

MediaCall make(const char* service, JsonDocument& d) {
  MediaCall c{service, ""};
  if (!d.isNull()) serializeJson(d, c.data);
  return c;
}

std::string word(const std::string& s) {
  if (s == "playing") return "Playing";
  if (s == "paused") return "Paused";
  if (s == "buffering") return "Buffering";
  if (s == "off") return "Off";
  if (s == "standby") return "Standby";
  if (s == "idle") return "Idle";
  if (s == "on") return "On";
  return s.empty() ? s : std::string(1, (char)toupper((unsigned char)s[0])) + s.substr(1);
}

}  // namespace

bool media_view(const Capabilities& caps, JsonObjectConst a, MediaView& out) {
  if (caps.domain != Domain::MediaPlayer) return false;
  MediaView v;
  v.available = caps.state != "unavailable" && caps.state != "unknown" && !caps.state.empty();
  v.on = v.available && caps.state != "off" && caps.state != "standby";
  v.playing = caps.state == "playing" || caps.state == "buffering";
  v.state = word(caps.state);
  if (v.on) {
    v.title = a["media_title"] | "";
    v.artist = a["media_artist"] | "";
    const std::string src = a["source"] | "";
    for (size_t i = 0; i < caps.source_list.size(); i++) if (caps.source_list[i] == src) v.source = (int)i;
    if (a["volume_level"].is<double>()) v.volume = std::clamp((int)std::lround(a["volume_level"].as<double>() * 100.0), 0, 100);
    if (a["is_volume_muted"].is<bool>()) v.muted = a["is_volume_muted"].as<bool>() ? 1 : 0;
  }
  out = v;
  return true;
}

MediaCall media_cmd_power(bool on) { JsonDocument d; return make(on ? "turn_on" : "turn_off", d); }
MediaCall media_cmd_play_pause(bool playing_now) { JsonDocument d; return make(playing_now ? "media_pause" : "media_play", d); }
MediaCall media_cmd_previous() { JsonDocument d; return make("media_previous_track", d); }
MediaCall media_cmd_next() { JsonDocument d; return make("media_next_track", d); }
MediaCall media_cmd_volume_step(bool up) { JsonDocument d; return make(up ? "volume_up" : "volume_down", d); }

MediaCall media_cmd_volume(int percent) {
  JsonDocument d;
  d["volume_level"] = std::clamp(percent, 0, 100) / 100.0;
  return make("volume_set", d);
}

MediaCall media_cmd_mute(bool mute) {
  JsonDocument d;
  d["is_volume_muted"] = mute;
  return make("volume_mute", d);
}

MediaCall media_cmd_source(const Capabilities& caps, int index) {
  if (index < 0 || (size_t)index >= caps.source_list.size()) return {};
  JsonDocument d;
  d["source"] = caps.source_list[index];
  return make("select_source", d);
}

}  // namespace hacore
