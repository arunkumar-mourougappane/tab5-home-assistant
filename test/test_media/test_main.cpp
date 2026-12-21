// Media player mapping on attributes shaped like Home Assistant's; ids and values are made up.
#include <unity.h>

#include "media_view.h"
#include "state_store.h"

using namespace hacore;

void setUp() {}
void tearDown() {}

struct Ent {
  JsonDocument doc;
  Capabilities caps;
  explicit Ent(const char* json) {
    TEST_ASSERT_FALSE(deserializeJson(doc, json));
    TEST_ASSERT_TRUE(capabilities_of(doc["entity_id"], doc["state"], doc["attributes"], caps));
  }
  JsonObjectConst attrs() { return doc["attributes"].as<JsonObjectConst>(); }
};

// Pause, mute, turn on/off, volume step, select source, play: power, volume step, mute, source selection and play/pause: a typical TV. No track buttons.
static const char* kTv = R"({"entity_id":"media_player.tv","state":"on","attributes":{"supported_features":19849,
 "source_list":["HDMI 1","HDMI 2","Streaming"],"source":"HDMI 2","volume_level":0.26,"is_volume_muted":false}})";
// A speaker: volume slider, transport with tracks, no power.
static const char* kSpeaker = R"({"entity_id":"media_player.sp","state":"playing","attributes":{"supported_features":21,"volume_level":0.4,
 "media_title":"A Title","media_artist":"An Artist","is_volume_muted":true}})";

void test_capabilities_split_transport() {
  Ent tv(kTv), sp(kSpeaker);
  TEST_ASSERT_TRUE(tv.caps.power);
  TEST_ASSERT_TRUE(tv.caps.sources);
  TEST_ASSERT_TRUE(tv.caps.playback);
  TEST_ASSERT_FALSE(tv.caps.track);
  TEST_ASSERT_TRUE(sp.caps.track);
  TEST_ASSERT_TRUE(sp.caps.playback);
  TEST_ASSERT_FALSE(sp.caps.power);
}

void test_tv_view() {
  Ent e(kTv);
  MediaView v;
  TEST_ASSERT_TRUE(media_view(e.caps, e.attrs(), v));
  TEST_ASSERT_TRUE(v.available);
  TEST_ASSERT_TRUE(v.on);
  TEST_ASSERT_FALSE(v.playing);
  TEST_ASSERT_EQUAL_STRING("On", v.state.c_str());
  TEST_ASSERT_EQUAL(1, v.source);
  TEST_ASSERT_EQUAL(26, v.volume);
  TEST_ASSERT_EQUAL(0, v.muted);
}

void test_speaker_view() {
  Ent e(kSpeaker);
  MediaView v;
  TEST_ASSERT_TRUE(media_view(e.caps, e.attrs(), v));
  TEST_ASSERT_TRUE(v.playing);
  TEST_ASSERT_EQUAL_STRING("Playing", v.state.c_str());
  TEST_ASSERT_EQUAL_STRING("A Title", v.title.c_str());
  TEST_ASSERT_EQUAL_STRING("An Artist", v.artist.c_str());
  TEST_ASSERT_EQUAL(40, v.volume);
  TEST_ASSERT_EQUAL(1, v.muted);
  TEST_ASSERT_EQUAL(-1, v.source);
}

void test_off_standby_and_unavailable() {
  Ent off(R"({"entity_id":"media_player.tv","state":"off","attributes":{"supported_features":19849,"volume_level":0.5,"source":"HDMI 1"}})");
  MediaView v;
  TEST_ASSERT_TRUE(media_view(off.caps, off.attrs(), v));
  TEST_ASSERT_TRUE(v.available);
  TEST_ASSERT_FALSE(v.on);
  TEST_ASSERT_EQUAL(-1, v.volume);   // stale attributes of an off player are not shown
  Ent sb(R"({"entity_id":"media_player.tv","state":"standby","attributes":{}})");
  TEST_ASSERT_TRUE(media_view(sb.caps, sb.attrs(), v));
  TEST_ASSERT_FALSE(v.on);
  TEST_ASSERT_EQUAL_STRING("Standby", v.state.c_str());
  Ent un(R"({"entity_id":"media_player.tv","state":"unavailable","attributes":{}})");
  TEST_ASSERT_TRUE(media_view(un.caps, un.attrs(), v));
  TEST_ASSERT_FALSE(v.available);
  TEST_ASSERT_FALSE(v.on);
}

void test_not_a_media_player() {
  Ent e(R"({"entity_id":"light.l","state":"on","attributes":{}})");
  MediaView v;
  TEST_ASSERT_FALSE(media_view(e.caps, e.attrs(), v));
}

void test_commands() {
  Ent e(kTv);
  TEST_ASSERT_EQUAL_STRING("turn_on", media_cmd_power(true).service.c_str());
  TEST_ASSERT_EQUAL_STRING("turn_off", media_cmd_power(false).service.c_str());
  TEST_ASSERT_EQUAL_STRING("media_pause", media_cmd_play_pause(true).service.c_str());
  TEST_ASSERT_EQUAL_STRING("media_play", media_cmd_play_pause(false).service.c_str());
  TEST_ASSERT_EQUAL_STRING("media_previous_track", media_cmd_previous().service.c_str());
  TEST_ASSERT_EQUAL_STRING("media_next_track", media_cmd_next().service.c_str());
  TEST_ASSERT_EQUAL_STRING("volume_up", media_cmd_volume_step(true).service.c_str());
  TEST_ASSERT_EQUAL_STRING("volume_down", media_cmd_volume_step(false).service.c_str());
  const MediaCall vol = media_cmd_volume(30);
  TEST_ASSERT_EQUAL_STRING("volume_set", vol.service.c_str());
  TEST_ASSERT_EQUAL_STRING("{\"volume_level\":0.3}", vol.data.c_str());
  TEST_ASSERT_EQUAL_STRING("{\"volume_level\":1}", media_cmd_volume(500).data.c_str());
  TEST_ASSERT_EQUAL_STRING("{\"volume_level\":0}", media_cmd_volume(-4).data.c_str());
  const MediaCall mute = media_cmd_mute(true);
  TEST_ASSERT_EQUAL_STRING("volume_mute", mute.service.c_str());
  TEST_ASSERT_EQUAL_STRING("{\"is_volume_muted\":true}", mute.data.c_str());
  const MediaCall src = media_cmd_source(e.caps, 2);
  TEST_ASSERT_EQUAL_STRING("select_source", src.service.c_str());
  TEST_ASSERT_EQUAL_STRING("{\"source\":\"Streaming\"}", src.data.c_str());   // the entity's own spelling
  TEST_ASSERT_TRUE(media_cmd_source(e.caps, 3).service.empty());
  TEST_ASSERT_TRUE(media_cmd_source(e.caps, -1).service.empty());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_capabilities_split_transport);
  RUN_TEST(test_tv_view);
  RUN_TEST(test_speaker_view);
  RUN_TEST(test_off_standby_and_unavailable);
  RUN_TEST(test_not_a_media_player);
  RUN_TEST(test_commands);
  return UNITY_END();
}
