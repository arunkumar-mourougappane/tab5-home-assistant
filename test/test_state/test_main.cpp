// StateStore against subscribe_entities events shaped like the ones HA 2026.6.3 sends; ids and values are made up.
#include <unity.h>

#include "state_store.h"

using namespace hacore;

void setUp() {}
void tearDown() {}

static const char* kSnapshot = R"({"id":5,"type":"event","event":{"a":{
 "climate.stat":{"s":"heat","a":{"supported_features":393,"min_temp":45,"max_temp":80,"temperature":68,"hvac_modes":["off","heat","heat_cool"]},
                 "c":"01CTX","lc":1766000000.5},
 "light.lamp":{"s":"on","a":{"supported_features":44,"supported_color_modes":["color_temp","xy"],"brightness":200,"friendly_name":"Lamp"},"c":"01CTY","lc":1766000001.5},
 "binary_sensor.door":{"s":"off","a":{"device_class":"door"},"c":"c","lc":1.5}}}})";

static StateStore loaded() {
  StateStore s;
  TEST_ASSERT_TRUE(s.apply_event(kSnapshot));
  return s;
}

void test_snapshot_loads_state_and_attributes() {
  StateStore s = loaded();
  TEST_ASSERT_EQUAL(3, (int)s.size());
  TEST_ASSERT_EQUAL_STRING("heat", s.find("climate.stat")->state.c_str());
  TEST_ASSERT_EQUAL(68, (int)s.find("climate.stat")->attrs["temperature"]);
  TEST_ASSERT_EQUAL_STRING("Lamp", s.find("light.lamp")->attrs["friendly_name"]);
  TEST_ASSERT_NULL(s.find("light.nothing"));
}

void test_context_and_timestamps_are_not_kept() {
  StateStore s = loaded();
  const EntityState* e = s.find("light.lamp");
  TEST_ASSERT_TRUE(e->attrs["c"].isNull());    // the filter dropped the entity's context, and it is not an attribute either
  TEST_ASSERT_TRUE(e->attrs["lc"].isNull());
}

void test_snapshot_reports_every_entity_changed() {
  StateStore s;
  std::vector<std::string> ch;
  TEST_ASSERT_TRUE(s.apply_event(kSnapshot, &ch));
  TEST_ASSERT_EQUAL(3, (int)ch.size());
}

void test_state_change() {
  StateStore s = loaded();
  std::vector<std::string> ch;
  TEST_ASSERT_TRUE(s.apply_event(R"({"id":5,"type":"event","event":{"c":{"light.lamp":{"+":{"s":"off","c":{"id":"x"},"lc":2.5,"lu":2.5}}}}})", &ch));
  TEST_ASSERT_EQUAL_STRING("off", s.find("light.lamp")->state.c_str());
  TEST_ASSERT_EQUAL(200, (int)s.find("light.lamp")->attrs["brightness"]);   // untouched attributes stay
  TEST_ASSERT_EQUAL(1, (int)ch.size());
  TEST_ASSERT_EQUAL_STRING("light.lamp", ch[0].c_str());
}

void test_attribute_only_change_merges() {
  StateStore s = loaded();
  TEST_ASSERT_TRUE(s.apply_event(R"({"type":"event","event":{"c":{"light.lamp":{"+":{"a":{"brightness":90,"color_temp_kelvin":2700},"c":"z","lu":3.5}}}}})"));
  TEST_ASSERT_EQUAL_STRING("on", s.find("light.lamp")->state.c_str());
  TEST_ASSERT_EQUAL(90, (int)s.find("light.lamp")->attrs["brightness"]);
  TEST_ASSERT_EQUAL(2700, (int)s.find("light.lamp")->attrs["color_temp_kelvin"]);   // new attribute added
  TEST_ASSERT_EQUAL(44, (int)s.find("light.lamp")->attrs["supported_features"]);
}

void test_attribute_removal() {
  StateStore s = loaded();
  TEST_ASSERT_TRUE(s.apply_event(R"({"type":"event","event":{"c":{"light.lamp":{"-":{"a":["brightness"]},"+":{"s":"off"}}}}})"));
  TEST_ASSERT_TRUE(s.find("light.lamp")->attrs["brightness"].isNull());
  TEST_ASSERT_EQUAL_STRING("off", s.find("light.lamp")->state.c_str());
  TEST_ASSERT_EQUAL(44, (int)s.find("light.lamp")->attrs["supported_features"]);
}

void test_entity_removal() {
  StateStore s = loaded();
  std::vector<std::string> ch;
  TEST_ASSERT_TRUE(s.apply_event(R"({"type":"event","event":{"r":["light.lamp","light.never_there"]}})", &ch));
  TEST_ASSERT_NULL(s.find("light.lamp"));
  TEST_ASSERT_EQUAL(2, (int)s.size());
  TEST_ASSERT_EQUAL(1, (int)ch.size());   // only the one that existed
}

void test_change_for_unknown_entity_is_ignored() {
  StateStore s = loaded();
  std::vector<std::string> ch;
  TEST_ASSERT_TRUE(s.apply_event(R"({"type":"event","event":{"c":{"light.ghost":{"+":{"s":"on"}}}}})", &ch));
  TEST_ASSERT_NULL(s.find("light.ghost"));
  TEST_ASSERT_EQUAL(0, (int)ch.size());
}

void test_one_event_with_several_entities_and_no_repeats() {
  StateStore s = loaded();
  std::vector<std::string> ch;
  TEST_ASSERT_TRUE(s.apply_event(R"({"type":"event","event":{"c":{"light.lamp":{"+":{"s":"off"}},"binary_sensor.door":{"+":{"s":"on"}}}}})", &ch));
  TEST_ASSERT_EQUAL(2, (int)ch.size());
  TEST_ASSERT_EQUAL_STRING("on", s.find("binary_sensor.door")->state.c_str());
}

void test_snapshot_replaces_an_entity_it_already_had() {
  StateStore s = loaded();
  TEST_ASSERT_TRUE(s.apply_event(R"({"type":"event","event":{"a":{"light.lamp":{"s":"unavailable","a":{"friendly_name":"Lamp"}}}}})"));
  TEST_ASSERT_EQUAL_STRING("unavailable", s.find("light.lamp")->state.c_str());
  TEST_ASSERT_TRUE(s.find("light.lamp")->attrs["brightness"].isNull());   // old attributes do not linger
  TEST_ASSERT_EQUAL(3, (int)s.size());
}

void test_non_events_and_garbage_leave_the_store_alone() {
  StateStore s = loaded();
  TEST_ASSERT_FALSE(s.apply_event(R"({"id":5,"type":"result","success":true,"result":null})"));
  TEST_ASSERT_FALSE(s.apply_event(R"({"id":9,"type":"pong"})"));
  TEST_ASSERT_FALSE(s.apply_event("not json"));
  TEST_ASSERT_FALSE(s.apply_event("[]"));
  TEST_ASSERT_FALSE(s.apply_event(nullptr));
  TEST_ASSERT_EQUAL(3, (int)s.size());
}

void test_clear_for_reconnect() {
  StateStore s = loaded();
  s.clear();
  TEST_ASSERT_EQUAL(0, (int)s.size());
  TEST_ASSERT_TRUE(s.apply_event(kSnapshot));
  TEST_ASSERT_EQUAL(3, (int)s.size());
}

// The Sensi thermostat reports one setpoint in Heat and a range in Auto by switching supported_features and max_temp.
void test_capabilities_follow_a_mode_change() {
  StateStore s = loaded();
  Capabilities c;
  TEST_ASSERT_TRUE(s.capabilities("climate.stat", c));
  TEST_ASSERT_TRUE(c.single_target);
  TEST_ASSERT_FALSE(c.range_target);
  TEST_ASSERT_EQUAL(80, (int)c.max_temp);
  TEST_ASSERT_TRUE(s.apply_event(R"({"type":"event","event":{"c":{"climate.stat":{"+":{"s":"heat_cool","a":{"supported_features":394,"max_temp":99,"target_temp_low":72,"target_temp_high":74}}}}}})"));
  TEST_ASSERT_TRUE(s.capabilities("climate.stat", c));
  TEST_ASSERT_FALSE(c.single_target);
  TEST_ASSERT_TRUE(c.range_target);
  TEST_ASSERT_EQUAL(99, (int)c.max_temp);
  TEST_ASSERT_EQUAL_STRING("heat_cool", c.state.c_str());
  TEST_ASSERT_FALSE(s.capabilities("climate.nothing", c));
}

void test_capabilities_match_the_one_shot_parser() {
  StateStore s = loaded();
  Capabilities a, b;
  TEST_ASSERT_TRUE(s.capabilities("light.lamp", a));
  TEST_ASSERT_TRUE(parse_capabilities(R"({"entity_id":"light.lamp","state":"on","attributes":{"supported_features":44,"supported_color_modes":["color_temp","xy"],"friendly_name":"Lamp"}})", b));
  TEST_ASSERT_EQUAL(b.features, a.features);
  TEST_ASSERT_EQUAL(b.colour, a.colour);
  TEST_ASSERT_EQUAL_STRING(b.friendly_name.c_str(), a.friendly_name.c_str());
  TEST_ASSERT_TRUE(s.capabilities("binary_sensor.door", a));
  TEST_ASSERT_TRUE(a.door);
}

void test_unused_attributes_are_not_stored() {
  StateStore s;
  TEST_ASSERT_TRUE(s.apply_event(R"({"type":"event","event":{"a":{"scene.relax":{"s":"unknown","a":{"entity_id":["light.a","light.b","light.c"],
    "friendly_name":"Relax","icon":"mdi:x","entity_picture":"/local/very/long/url.png","restored":true}}}}})"));
  const EntityState* e = s.find("scene.relax");
  TEST_ASSERT_TRUE(e->attrs["entity_id"].isNull());
  TEST_ASSERT_TRUE(e->attrs["entity_picture"].isNull());
  TEST_ASSERT_TRUE(e->attrs["restored"].isNull());
  TEST_ASSERT_EQUAL_STRING("Relax", e->attrs["friendly_name"]);
  // The same filter applies to diffs.
  TEST_ASSERT_TRUE(s.apply_event(R"({"type":"event","event":{"c":{"scene.relax":{"+":{"a":{"entity_picture":"/x.png","friendly_name":"Relax 2"}}}}}})"));
  TEST_ASSERT_TRUE(e->attrs["entity_picture"].isNull());
  TEST_ASSERT_EQUAL_STRING("Relax 2", e->attrs["friendly_name"]);
}

void test_every_attribute_the_rules_read_is_stored() {
  // Each name capabilities reads must survive the store, or capabilities() would quietly lose a control.
  const auto& kept = stored_attributes();
  for (const char* need : capability_attributes()) {
    bool found = false;
    for (const char* k : kept) found = found || !strcmp(k, need);
    TEST_ASSERT_TRUE_MESSAGE(found, need);
  }
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_snapshot_loads_state_and_attributes);
  RUN_TEST(test_context_and_timestamps_are_not_kept);
  RUN_TEST(test_snapshot_reports_every_entity_changed);
  RUN_TEST(test_state_change);
  RUN_TEST(test_attribute_only_change_merges);
  RUN_TEST(test_attribute_removal);
  RUN_TEST(test_entity_removal);
  RUN_TEST(test_change_for_unknown_entity_is_ignored);
  RUN_TEST(test_one_event_with_several_entities_and_no_repeats);
  RUN_TEST(test_snapshot_replaces_an_entity_it_already_had);
  RUN_TEST(test_non_events_and_garbage_leave_the_store_alone);
  RUN_TEST(test_clear_for_reconnect);
  RUN_TEST(test_unused_attributes_are_not_stored);
  RUN_TEST(test_every_attribute_the_rules_read_is_stored);
  RUN_TEST(test_capabilities_follow_a_mode_change);
  RUN_TEST(test_capabilities_match_the_one_shot_parser);
  return UNITY_END();
}
