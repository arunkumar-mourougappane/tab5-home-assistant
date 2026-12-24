// Climate mapping on attributes shaped like the Sensi thermostat's (HA 2026.6.3); values are made up.
#include <unity.h>

#include "climate_view.h"
#include "thermo_range.h"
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

// ---- the dial's range: the thermostat's limits cut to the panel's own 65 to 85 ------------------------------------
static V view(int mode, int lo, int hi, int cur, int action, int mn, int mx) {
  V v;
  v.mode = mode; v.lo = lo; v.hi = hi; v.cur = cur; v.action = action; v.min_t = mn; v.max_t = mx;
  return v;
}

void test_range_is_the_thermostats_inside_the_panels() {
  const LearnedLimits none;
  Range h = handle_range(1, 0, 45, 80, none);            // a Sensi in Heat: 45 to 80
  TEST_ASSERT_EQUAL(65, h.lo); TEST_ASSERT_EQUAL(80, h.hi);
  TEST_ASSERT_TRUE(h.lo_panel); TEST_ASSERT_FALSE(h.hi_panel);   // the floor is the panel's, the 80 is the thermostat's
  Range c = handle_range(2, 1, 65, 99, none);            // in Cool: 65 to 99, cut to 85
  TEST_ASSERT_EQUAL(65, c.lo); TEST_ASSERT_EQUAL(85, c.hi);
  TEST_ASSERT_TRUE(c.lo_panel); TEST_ASSERT_TRUE(c.hi_panel);
  Range c2 = handle_range(2, 1, 70, 99, none);           // the user raised the thermostat's Cool minimum
  TEST_ASSERT_EQUAL(70, c2.lo); TEST_ASSERT_FALSE(c2.lo_panel);
  Range off = handle_range(0, 0, V::kUnknown, V::kUnknown, none);   // nothing reported: the panel's own
  TEST_ASSERT_EQUAL(65, off.lo); TEST_ASSERT_EQUAL(85, off.hi);
}

void test_no_overlap_gives_one_value() {
  Range r = handle_range(1, 0, 45, 60, LearnedLimits{});   // a thermostat that tops out below the panel's floor
  TEST_ASSERT_EQUAL(65, r.lo); TEST_ASSERT_EQUAL(65, r.hi);
  Range q = handle_range(2, 1, 90, 99, LearnedLimits{});   // and one that starts above the ceiling
  TEST_ASSERT_EQUAL(85, q.lo); TEST_ASSERT_EQUAL(85, q.hi);
}

void test_auto_uses_what_was_learned_in_heat_and_cool() {
  LearnedLimits l;
  // never seen Heat or Cool: the entity's 45 to 99 in Auto says nothing about the thermostat's own limits
  Range lo0 = handle_range(3, 0, 45, 99, l), hi0 = handle_range(3, 1, 45, 99, l);
  TEST_ASSERT_EQUAL(85, lo0.hi); TEST_ASSERT_EQUAL(65, hi0.lo);
  learn_limits(l, view(1, 74, V::kUnknown, 71, 0, 45, 80));
  learn_limits(l, view(2, V::kUnknown, 71, 71, 0, 65, 99));
  learn_limits(l, view(3, 74, 77, 71, 0, 45, 99));         // Auto teaches nothing
  TEST_ASSERT_EQUAL(80, l.heat_max); TEST_ASSERT_EQUAL(65, l.cool_min);
  Range lo = handle_range(3, 0, 45, 99, l), hi = handle_range(3, 1, 45, 99, l);
  TEST_ASSERT_EQUAL(65, lo.lo); TEST_ASSERT_EQUAL(80, lo.hi); TEST_ASSERT_FALSE(lo.hi_panel);
  TEST_ASSERT_EQUAL(65, hi.lo); TEST_ASSERT_EQUAL(85, hi.hi);
  learn_limits(l, view(2, V::kUnknown, 71, 71, 0, 70, 99));   // the Cool minimum changed in the Sensi app
  TEST_ASSERT_EQUAL(70, handle_range(3, 1, 45, 99, l).lo);
}

void test_scale_shows_a_setpoint_outside_the_range() {
  LearnedLimits l; l.heat_max = 80; l.cool_min = 65;
  Range a = dial_scale(2, 65, 99, l, V::kUnknown, 90);        // Cool set to 90 from the app: shown, though the panel stops at 85
  TEST_ASSERT_EQUAL(65, a.lo); TEST_ASSERT_EQUAL(90, a.hi);
  Range b = dial_scale(2, 65, 99, l, V::kUnknown, 75);
  TEST_ASSERT_EQUAL(85, b.hi);
  Range c = dial_scale(1, 45, 80, l, 60, V::kUnknown);        // Heat set to 60: shown, below the floor
  TEST_ASSERT_EQUAL(60, c.lo); TEST_ASSERT_EQUAL(80, c.hi);
  Range d = dial_scale(1, 45, 80, l, 74, 95);                 // Heat ignores the Cool value
  TEST_ASSERT_EQUAL(80, d.hi);
  Range e = dial_scale(3, 45, 99, l, 74, 77);
  TEST_ASSERT_EQUAL(65, e.lo); TEST_ASSERT_EQUAL(85, e.hi);
}

void test_move_setpoint_clamps_pushes_and_keeps_the_gap() {
  const Range lo_r{65, 80, true, false}, hi_r{65, 85, true, true};
  Setpoints s{74, 76};
  Setpoints a = move_setpoint(s, 0, 77, lo_r, hi_r, true, 2);   // Heat up past Cool - 2: Cool gives way
  TEST_ASSERT_EQUAL(77, a.lo); TEST_ASSERT_EQUAL(79, a.hi);
  Setpoints b = move_setpoint(s, 1, 75, lo_r, hi_r, true, 2);   // Cool down past Heat + 2: Heat gives way
  TEST_ASSERT_EQUAL(73, b.lo); TEST_ASSERT_EQUAL(75, b.hi);
  Setpoints c = move_setpoint(s, 0, 99, lo_r, hi_r, true, 2);   // the Heat limit is 80
  TEST_ASSERT_EQUAL(80, c.lo); TEST_ASSERT_EQUAL(82, c.hi);
  Setpoints d = move_setpoint(Setpoints{83, 85}, 0, 84, lo_r, hi_r, true, 2);   // Cool cannot give way past 85: Heat stops 2 short
  TEST_ASSERT_EQUAL(80, d.lo); TEST_ASSERT_EQUAL(85, d.hi);
  Setpoints e = move_setpoint(Setpoints{65, 67}, 1, 60, lo_r, hi_r, true, 2);   // below the floor
  TEST_ASSERT_EQUAL(65, e.lo); TEST_ASSERT_EQUAL(67, e.hi);
  Setpoints f = move_setpoint(Setpoints{74, 99}, 1, 90, lo_r, hi_r, false, 2);  // one value: a setpoint above the ceiling can only come down
  TEST_ASSERT_EQUAL(85, f.hi);
}

void test_a_stale_action_is_not_shown() {
  TEST_ASSERT_EQUAL(0, shown_action(view(2, V::kUnknown, 70, 71, 1, 65, 99)));   // heating while in Cool: the previous mode's action
  TEST_ASSERT_EQUAL(0, shown_action(view(1, 74, V::kUnknown, 71, 2, 45, 80)));   // cooling while in Heat
  TEST_ASSERT_EQUAL(1, shown_action(view(1, 74, V::kUnknown, 71, 1, 45, 80)));
  TEST_ASSERT_EQUAL(2, shown_action(view(2, V::kUnknown, 70, 71, 2, 65, 99)));
  TEST_ASSERT_EQUAL(0, shown_action(view(3, 74, 77, 79, 1, 45, 99)));            // Auto, room above Cool: heating cannot be current
  TEST_ASSERT_EQUAL(0, shown_action(view(3, 74, 77, 70, 2, 45, 99)));            // room below Heat: cooling cannot be current
  TEST_ASSERT_EQUAL(1, shown_action(view(3, 74, 77, 74, 1, 45, 99)));            // at the setpoint: the thermostat's own slack, believe it
  TEST_ASSERT_EQUAL(0, shown_action(view(0, V::kUnknown, V::kUnknown, 71, 1, 45, 99)));   // Off
  TEST_ASSERT_EQUAL(3, shown_action(view(1, 74, V::kUnknown, 71, 3, 45, 80)));            // fan and the rest pass through
  TEST_ASSERT_EQUAL(V::kUnknown, shown_action(view(1, 74, V::kUnknown, 71, V::kUnknown, 45, 80)));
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
  RUN_TEST(test_range_is_the_thermostats_inside_the_panels);
  RUN_TEST(test_no_overlap_gives_one_value);
  RUN_TEST(test_auto_uses_what_was_learned_in_heat_and_cool);
  RUN_TEST(test_scale_shows_a_setpoint_outside_the_range);
  RUN_TEST(test_move_setpoint_clamps_pushes_and_keeps_the_gap);
  RUN_TEST(test_a_stale_action_is_not_shown);
  return UNITY_END();
}
