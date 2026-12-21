// Light mapping on attributes shaped like Home Assistant's; ids and values are made up.
#include <unity.h>

#include "light_view.h"
#include "state_store.h"

using namespace hacore;
using V = LightView;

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

static const char* kColour = R"({"entity_id":"light.l","state":"on","attributes":{"supported_color_modes":["color_temp","xy"],"min_color_temp_kelvin":2000,
 "max_color_temp_kelvin":6535,"brightness":128,"color_temp_kelvin":2700,"hs_color":[30.4,60.2],"effect":"Fire","effect_list":["None","Candle","Fire"],
 "supported_features":4}})";
static const char* kOff = R"({"entity_id":"light.l","state":"off","attributes":{"supported_color_modes":["color_temp"],"min_color_temp_kelvin":2000,
 "max_color_temp_kelvin":6535,"brightness":null,"color_temp_kelvin":null}})";

void test_on_view() {
  Ent e(kColour);
  V v;
  TEST_ASSERT_TRUE(light_view(e.caps, e.attrs(), v));
  TEST_ASSERT_TRUE(v.available);
  TEST_ASSERT_TRUE(v.on);
  TEST_ASSERT_EQUAL(50, v.brightness);   // 128 / 255
  TEST_ASSERT_EQUAL(2700, v.kelvin);
  TEST_ASSERT_EQUAL(30, v.hue);
  TEST_ASSERT_EQUAL(60, v.sat);
  TEST_ASSERT_EQUAL(2, v.effect);
}

void test_off_view_has_no_values() {
  Ent e(kOff);
  V v;
  TEST_ASSERT_TRUE(light_view(e.caps, e.attrs(), v));
  TEST_ASSERT_TRUE(v.available);
  TEST_ASSERT_FALSE(v.on);
  TEST_ASSERT_EQUAL(V::kUnknown, v.brightness);
  TEST_ASSERT_EQUAL(V::kUnknown, v.kelvin);
}

void test_unavailable_is_not_off() {
  Ent e(R"({"entity_id":"light.l","state":"unavailable","attributes":{}})");
  V v;
  TEST_ASSERT_TRUE(light_view(e.caps, e.attrs(), v));
  TEST_ASSERT_FALSE(v.available);
  TEST_ASSERT_FALSE(v.on);
}

void test_brightness_never_rounds_to_zero_while_on() {
  Ent e(R"({"entity_id":"light.l","state":"on","attributes":{"supported_color_modes":["brightness"],"brightness":1}})");
  V v;
  TEST_ASSERT_TRUE(light_view(e.caps, e.attrs(), v));
  TEST_ASSERT_EQUAL(1, v.brightness);
  Ent f(R"({"entity_id":"light.l","state":"on","attributes":{"supported_color_modes":["brightness"],"brightness":255}})");
  TEST_ASSERT_TRUE(light_view(f.caps, f.attrs(), v));
  TEST_ASSERT_EQUAL(100, v.brightness);
}

void test_on_without_attributes_is_on() {
  Ent e(R"({"entity_id":"light.l","state":"on","attributes":{"supported_color_modes":["onoff"]}})");
  V v;
  TEST_ASSERT_TRUE(light_view(e.caps, e.attrs(), v));
  TEST_ASSERT_TRUE(v.on);
  TEST_ASSERT_EQUAL(V::kUnknown, v.brightness);
  TEST_ASSERT_EQUAL(V::kUnknown, v.hue);
  TEST_ASSERT_EQUAL(V::kUnknown, v.effect);
}

void test_effect_not_in_list_is_unknown() {
  Ent e(R"({"entity_id":"light.l","state":"on","attributes":{"effect":"Mystery","effect_list":["None","Candle"],"supported_features":4}})");
  V v;
  TEST_ASSERT_TRUE(light_view(e.caps, e.attrs(), v));
  TEST_ASSERT_EQUAL(V::kUnknown, v.effect);
}

void test_group_is_detected_by_its_member_list() {
  Ent g(R"({"entity_id":"light.room","state":"on","attributes":{"entity_id":["light.a","light.b"],"supported_color_modes":["color_temp"]}})");
  TEST_ASSERT_TRUE(g.caps.group);
  Ent l(kColour);
  TEST_ASSERT_FALSE(l.caps.group);
}

void test_get_states_marks_groups() {
  std::vector<Capabilities> all;
  TEST_ASSERT_TRUE(parse_states_message(R"({"id":4,"type":"result","success":true,"result":[
    {"entity_id":"light.lamp","state":"on","attributes":{"supported_color_modes":["color_temp"]}},
    {"entity_id":"light.room","state":"on","attributes":{"entity_id":["light.lamp","light.b"],"supported_color_modes":["color_temp"]}}]})", all));
  TEST_ASSERT_EQUAL(2, (int)all.size());
  TEST_ASSERT_FALSE(all[0].group);
  TEST_ASSERT_TRUE(all[1].group);
}

void test_not_a_light() {
  Ent e(R"({"entity_id":"switch.s","state":"on","attributes":{}})");
  V v;
  TEST_ASSERT_FALSE(light_view(e.caps, e.attrs(), v));
}

void test_power_commands() {
  TEST_ASSERT_EQUAL_STRING("turn_on", light_cmd_power(true).service.c_str());
  TEST_ASSERT_EQUAL_STRING("turn_off", light_cmd_power(false).service.c_str());
  TEST_ASSERT_EQUAL_STRING("", light_cmd_power(true).data.c_str());
}

void test_brightness_command() {
  const LightCall c = light_cmd_brightness(40);
  TEST_ASSERT_EQUAL_STRING("turn_on", c.service.c_str());
  TEST_ASSERT_EQUAL_STRING("{\"brightness_pct\":40}", c.data.c_str());
  TEST_ASSERT_EQUAL_STRING("{\"brightness_pct\":1}", light_cmd_brightness(0).data.c_str());     // 0 would turn it off
  TEST_ASSERT_EQUAL_STRING("{\"brightness_pct\":100}", light_cmd_brightness(250).data.c_str());
}

void test_kelvin_command_is_clamped_to_the_lights_range() {
  Ent e(kColour);
  TEST_ASSERT_EQUAL_STRING("{\"color_temp_kelvin\":4000}", light_cmd_kelvin(e.caps, 4000).data.c_str());
  TEST_ASSERT_EQUAL_STRING("{\"color_temp_kelvin\":2000}", light_cmd_kelvin(e.caps, 1000).data.c_str());
  TEST_ASSERT_EQUAL_STRING("{\"color_temp_kelvin\":6535}", light_cmd_kelvin(e.caps, 9000).data.c_str());
  Capabilities none;   // no range reported: send what was asked
  TEST_ASSERT_EQUAL_STRING("{\"color_temp_kelvin\":9000}", light_cmd_kelvin(none, 9000).data.c_str());
}

void test_hs_and_effect_commands() {
  TEST_ASSERT_EQUAL_STRING("{\"hs_color\":[200,50]}", light_cmd_hs(200, 50).data.c_str());
  TEST_ASSERT_EQUAL_STRING("{\"hs_color\":[359,100]}", light_cmd_hs(400, 120).data.c_str());
  Ent e(kColour);
  TEST_ASSERT_EQUAL_STRING("{\"effect\":\"Candle\"}", light_cmd_effect(e.caps, 1).data.c_str());
  TEST_ASSERT_EQUAL_STRING("", light_cmd_effect(e.caps, 9).service.c_str());
  TEST_ASSERT_EQUAL_STRING("", light_cmd_effect(e.caps, -1).service.c_str());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_on_view);
  RUN_TEST(test_off_view_has_no_values);
  RUN_TEST(test_unavailable_is_not_off);
  RUN_TEST(test_brightness_never_rounds_to_zero_while_on);
  RUN_TEST(test_on_without_attributes_is_on);
  RUN_TEST(test_effect_not_in_list_is_unknown);
  RUN_TEST(test_group_is_detected_by_its_member_list);
  RUN_TEST(test_get_states_marks_groups);
  RUN_TEST(test_not_a_light);
  RUN_TEST(test_power_commands);
  RUN_TEST(test_brightness_command);
  RUN_TEST(test_kelvin_command_is_clamped_to_the_lights_range);
  RUN_TEST(test_hs_and_effect_commands);
  return UNITY_END();
}
