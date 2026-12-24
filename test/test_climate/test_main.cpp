// Climate mapping on attributes shaped like the Sensi thermostat's (HA 2026.6.3); values are made up.
#include <unity.h>

#include "climate_view.h"
#include "state_store.h"

using namespace hacore;
using V = ClimateView;

void setUp() {}
void tearDown() {}

// Builds Capabilities and attributes from one entity JSON, the way the store hands them out.
struct Ent {
  JsonDocument doc;
  Capabilities caps;
  explicit Ent(const char* json) {
    TEST_ASSERT_FALSE(deserializeJson(doc, json));
    TEST_ASSERT_TRUE(capabilities_of(doc["entity_id"], doc["state"], doc["attributes"], caps));
  }
  JsonObjectConst attrs() { return doc["attributes"].as<JsonObjectConst>(); }
};

static const char* kAuto = R"({"entity_id":"climate.t","state":"auto","attributes":{"hvac_modes":["off","heat","cool","auto"],"min_temp":45,"max_temp":99,
 "fan_modes":["auto","on","Circulate"],"current_temperature":72,"target_temp_high":74,"target_temp_low":72,"current_humidity":46,"fan_mode":"Circulate",
 "hvac_action":"heating","supported_features":394}})";
static const char* kHeat = R"({"entity_id":"climate.t","state":"heat","attributes":{"hvac_modes":["off","heat","cool","auto"],"min_temp":45,"max_temp":80,
 "fan_modes":["auto","on","Circulate"],"current_temperature":71.6,"temperature":68,"current_humidity":44,"fan_mode":"auto","hvac_action":"idle","supported_features":393}})";

void test_auto_view() {
  Ent e(kAuto);
  V v;
  TEST_ASSERT_TRUE(climate_view(e.caps, e.attrs(), v));
  TEST_ASSERT_EQUAL(3, v.mode);
  TEST_ASSERT_EQUAL(72, v.lo);
  TEST_ASSERT_EQUAL(74, v.hi);
  TEST_ASSERT_EQUAL(72, v.cur);
  TEST_ASSERT_EQUAL(46, v.humidity);
  TEST_ASSERT_EQUAL(1, v.action);
  TEST_ASSERT_EQUAL(2, v.fan);          // "Circulate" with a capital
}

void test_heat_view_sets_only_the_heat_target_and_rounds() {
  Ent e(kHeat);
  V v;
  TEST_ASSERT_TRUE(climate_view(e.caps, e.attrs(), v));
  TEST_ASSERT_EQUAL(1, v.mode);
  TEST_ASSERT_EQUAL(68, v.lo);
  TEST_ASSERT_EQUAL(V::kUnknown, v.hi);
  TEST_ASSERT_EQUAL(72, v.cur);         // 71.6 rounds
  TEST_ASSERT_EQUAL(0, v.action);
  TEST_ASSERT_EQUAL(0, v.fan);
}

void test_cool_and_off_views() {
  Ent c(R"({"entity_id":"climate.t","state":"cool","attributes":{"temperature":75,"hvac_action":"cooling"}})");
  V v;
  TEST_ASSERT_TRUE(climate_view(c.caps, c.attrs(), v));
  TEST_ASSERT_EQUAL(2, v.mode);
  TEST_ASSERT_EQUAL(75, v.hi);
  TEST_ASSERT_EQUAL(V::kUnknown, v.lo);
  TEST_ASSERT_EQUAL(2, v.action);
  Ent o(R"({"entity_id":"climate.t","state":"off","attributes":{"temperature":68,"hvac_action":"off"}})");
  TEST_ASSERT_TRUE(climate_view(o.caps, o.attrs(), v));
  TEST_ASSERT_EQUAL(0, v.mode);
  TEST_ASSERT_EQUAL(V::kUnknown, v.lo);   // an Off thermostat has no setpoint to show
  TEST_ASSERT_EQUAL(0, v.action);
}

void test_heat_cool_is_auto() {
  Ent e(R"({"entity_id":"climate.t","state":"heat_cool","attributes":{"target_temp_low":70,"target_temp_high":76}})");
  V v;
  TEST_ASSERT_TRUE(climate_view(e.caps, e.attrs(), v));
  TEST_ASSERT_EQUAL(3, v.mode);
  TEST_ASSERT_EQUAL(76, v.hi);
}

void test_unknown_and_unavailable_values() {
  Ent e(R"({"entity_id":"climate.t","state":"unavailable","attributes":{"fan_mode":"turbo","hvac_action":"drying","current_temperature":null}})");
  V v;
  TEST_ASSERT_TRUE(climate_view(e.caps, e.attrs(), v));
  TEST_ASSERT_EQUAL(V::kUnknown, v.mode);
  TEST_ASSERT_EQUAL(V::kUnknown, v.fan);
  TEST_ASSERT_EQUAL(V::kUnknown, v.cur);
  TEST_ASSERT_EQUAL(3, v.action);
}

void test_modes_the_entity_does_not_list_are_not_ok() {
  Ent e(R"({"entity_id":"climate.t","state":"heat","attributes":{"hvac_modes":["off","heat"],"fan_modes":["auto","on"]}})");
  V v;
  TEST_ASSERT_TRUE(climate_view(e.caps, e.attrs(), v));
  TEST_ASSERT_TRUE(v.mode_ok[0] && v.mode_ok[1]);
  TEST_ASSERT_FALSE(v.mode_ok[2]);
  TEST_ASSERT_FALSE(v.mode_ok[3]);
  TEST_ASSERT_TRUE(v.fan_ok[0] && v.fan_ok[1]);
  TEST_ASSERT_FALSE(v.fan_ok[2]);
  Ent n(R"({"entity_id":"climate.t","state":"heat","attributes":{}})");
  TEST_ASSERT_TRUE(climate_view(n.caps, n.attrs(), v));
  TEST_ASSERT_TRUE(v.mode_ok[3] && v.fan_ok[2]);   // nothing listed: do not disable everything
}

void test_heat_cool_listing_counts_as_auto() {
  Ent e(R"({"entity_id":"climate.t","state":"heat","attributes":{"hvac_modes":["off","heat","cool","heat_cool"]}})");
  V v;
  TEST_ASSERT_TRUE(climate_view(e.caps, e.attrs(), v));
  TEST_ASSERT_TRUE(v.mode_ok[3]);
}

static V view(int mode, int lo, int hi, int cur, int action) {
  V v;
  v.mode = mode; v.lo = lo; v.hi = hi; v.cur = cur; v.action = action;
  return v;
}
void test_entity_temperature_limits() {
  Ent heat(kHeat);
  V v;
  TEST_ASSERT_TRUE(climate_view(heat.caps, heat.attrs(), v));
  TEST_ASSERT_EQUAL_INT(45, v.min_t);
  TEST_ASSERT_EQUAL_INT(80, v.max_t);
  Ent odd(R"({"entity_id":"climate.t","state":"cool","attributes":{"hvac_modes":["off","cool"],"min_temp":69.5,"max_temp":80.4,"current_temperature":71,"temperature":72}})");
  TEST_ASSERT_TRUE(climate_view(odd.caps, odd.attrs(), v));
  TEST_ASSERT_EQUAL_INT(70, v.min_t);   // inside the limits: round the low end up
  TEST_ASSERT_EQUAL_INT(80, v.max_t);   // and the high end down
  Ent none(R"({"entity_id":"climate.t","state":"heat","attributes":{"hvac_modes":["off","heat"],"current_temperature":71,"temperature":72}})");
  TEST_ASSERT_TRUE(climate_view(none.caps, none.attrs(), v));
  TEST_ASSERT_EQUAL_INT(V::kUnknown, v.min_t);   // the entity lists no limits: the sheet keeps its own
}
void test_unmet_demand() {
  TEST_ASSERT_EQUAL_INT(2, unmet_demand(view(2, V::kUnknown, 70, 71, 0)));    // Cool to 70, room 71, idle: the 28 s seen on the Sensi
  TEST_ASSERT_EQUAL_INT(0, unmet_demand(view(2, V::kUnknown, 70, 71, 2)));    // and once cooling it is met
  TEST_ASSERT_EQUAL_INT(1, unmet_demand(view(1, 74, V::kUnknown, 71, 2)));    // Heat to 74 while it still reports cooling: the 30 s seen
  TEST_ASSERT_EQUAL_INT(0, unmet_demand(view(1, 74, V::kUnknown, 71, 1)));
  TEST_ASSERT_EQUAL_INT(1, unmet_demand(view(1, 74, V::kUnknown, 71, 3)));    // fan only is not heat
  TEST_ASSERT_EQUAL_INT(0, unmet_demand(view(1, 70, V::kUnknown, 70, 0)));    // at the setpoint: no demand
  TEST_ASSERT_EQUAL_INT(0, unmet_demand(view(1, 70, V::kUnknown, 72, 0)));    // warmer than the heat setpoint
  TEST_ASSERT_EQUAL_INT(0, unmet_demand(view(0, 70, 72, 60, 0)));             // Off
  TEST_ASSERT_EQUAL_INT(0, unmet_demand(view(2, V::kUnknown, 70, 80, V::kUnknown)));   // action not reported: cannot say
  TEST_ASSERT_EQUAL_INT(0, unmet_demand(view(2, V::kUnknown, 70, V::kUnknown, 0)));    // no room temperature
}
void test_unmet_demand_in_auto() {
  TEST_ASSERT_EQUAL_INT(1, unmet_demand(view(3, 70, 74, 68, 0)));
  TEST_ASSERT_EQUAL_INT(2, unmet_demand(view(3, 70, 74, 76, 0)));
  TEST_ASSERT_EQUAL_INT(0, unmet_demand(view(3, 70, 74, 72, 0)));             // between the setpoints
  TEST_ASSERT_EQUAL_INT(0, unmet_demand(view(3, 70, 74, 68, 1)));
  TEST_ASSERT_EQUAL_INT(2, unmet_demand(view(3, 70, 74, 76, 1)));             // heating reported while it needs cooling
}

void test_not_a_climate_entity() {
  Ent e(R"({"entity_id":"light.a","state":"on","attributes":{}})");
  V v;
  TEST_ASSERT_FALSE(climate_view(e.caps, e.attrs(), v));
}

void test_mode_commands() {
  Ent e(kAuto);
  TEST_ASSERT_EQUAL_STRING("set_hvac_mode", climate_cmd_mode(e.caps, 1).service.c_str());
  TEST_ASSERT_EQUAL_STRING(R"({"hvac_mode":"heat"})", climate_cmd_mode(e.caps, 1).data.c_str());
  TEST_ASSERT_EQUAL_STRING(R"({"hvac_mode":"off"})", climate_cmd_mode(e.caps, 0).data.c_str());
  TEST_ASSERT_EQUAL_STRING(R"({"hvac_mode":"auto"})", climate_cmd_mode(e.caps, 3).data.c_str());
  Ent h(R"({"entity_id":"climate.t","state":"heat","attributes":{"hvac_modes":["off","heat","heat_cool"]}})");
  TEST_ASSERT_EQUAL_STRING(R"({"hvac_mode":"heat_cool"})", climate_cmd_mode(h.caps, 3).data.c_str());
  TEST_ASSERT_EQUAL_STRING("", climate_cmd_mode(e.caps, 4).service.c_str());
  TEST_ASSERT_EQUAL_STRING("", climate_cmd_mode(e.caps, -1).service.c_str());
}

void test_target_commands() {
  TEST_ASSERT_EQUAL_STRING(R"({"temperature":68})", climate_cmd_target(1, 68, 74).data.c_str());
  TEST_ASSERT_EQUAL_STRING(R"({"temperature":74})", climate_cmd_target(2, 68, 74).data.c_str());
  TEST_ASSERT_EQUAL_STRING(R"({"target_temp_low":68,"target_temp_high":74})", climate_cmd_target(3, 68, 74).data.c_str());
  TEST_ASSERT_EQUAL_STRING("set_temperature", climate_cmd_target(3, 68, 74).service.c_str());
  TEST_ASSERT_EQUAL_STRING("", climate_cmd_target(0, 68, 74).service.c_str());   // nothing to set while Off
}

void test_fan_commands_use_the_entitys_spelling() {
  Ent e(kAuto);
  TEST_ASSERT_EQUAL_STRING(R"({"fan_mode":"Circulate"})", climate_cmd_fan(e.caps, 2).data.c_str());
  TEST_ASSERT_EQUAL_STRING(R"({"fan_mode":"auto"})", climate_cmd_fan(e.caps, 0).data.c_str());
  Ent n(R"({"entity_id":"climate.t","state":"heat","attributes":{"fan_modes":["auto","on"]}})");
  TEST_ASSERT_EQUAL_STRING("", climate_cmd_fan(n.caps, 2).service.c_str());   // not offered: nothing to send
  TEST_ASSERT_EQUAL_STRING("", climate_cmd_fan(e.caps, 3).service.c_str());
}

// The path the firmware takes: a store holding the entity, a diff that switches mode, then the view.
void test_view_follows_a_live_mode_change() {
  StateStore s;
  TEST_ASSERT_TRUE(s.apply_event(R"({"type":"event","event":{"a":{"climate.t":{"s":"heat","a":{"temperature":68,"hvac_modes":["off","heat","cool","auto"],"supported_features":393}}}}})"));
  TEST_ASSERT_TRUE(s.apply_event(R"({"type":"event","event":{"c":{"climate.t":{"+":{"s":"auto","a":{"target_temp_low":70,"target_temp_high":75,"supported_features":394}},"-":{"a":["temperature"]}}}}})"));
  Capabilities c;
  TEST_ASSERT_TRUE(s.capabilities("climate.t", c));
  V v;
  TEST_ASSERT_TRUE(climate_view(c, s.find("climate.t")->attrs.as<JsonObjectConst>(), v));
  TEST_ASSERT_EQUAL(3, v.mode);
  TEST_ASSERT_EQUAL(70, v.lo);
  TEST_ASSERT_EQUAL(75, v.hi);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_auto_view);
  RUN_TEST(test_heat_view_sets_only_the_heat_target_and_rounds);
  RUN_TEST(test_cool_and_off_views);
  RUN_TEST(test_heat_cool_is_auto);
  RUN_TEST(test_unknown_and_unavailable_values);
  RUN_TEST(test_modes_the_entity_does_not_list_are_not_ok);
  RUN_TEST(test_heat_cool_listing_counts_as_auto);
  RUN_TEST(test_not_a_climate_entity);
  RUN_TEST(test_entity_temperature_limits);
  RUN_TEST(test_unmet_demand);
  RUN_TEST(test_unmet_demand_in_auto);
  RUN_TEST(test_mode_commands);
  RUN_TEST(test_target_commands);
  RUN_TEST(test_fan_commands_use_the_entitys_spelling);
  RUN_TEST(test_view_follows_a_live_mode_change);
  return UNITY_END();
}
