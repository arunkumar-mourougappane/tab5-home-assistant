// Capability rules against synthetic entity JSON. The attribute shapes and feature bits mirror what a live
// Home Assistant 2026.6 returns; the ids and names are made up.
#include <unity.h>

#include "capabilities.h"

using namespace hacore;

static Capabilities parse(const char* json) {
  Capabilities c;
  TEST_ASSERT_TRUE_MESSAGE(parse_capabilities(json, c), "parse failed");
  return c;
}

void setUp() {}
void tearDown() {}

// ---- parsing ----------------------------------------------------------------------------------------------
void test_rejects_bad_input() {
  Capabilities c;
  TEST_ASSERT_FALSE(parse_capabilities(nullptr, c));
  TEST_ASSERT_FALSE(parse_capabilities("not json", c));
  TEST_ASSERT_FALSE(parse_capabilities("{\"state\":\"on\"}", c));
}

void test_domain_of() {
  TEST_ASSERT_EQUAL(Domain::Light, domain_of("light.x"));
  TEST_ASSERT_EQUAL(Domain::MediaPlayer, domain_of("media_player.x"));
  TEST_ASSERT_EQUAL(Domain::Unknown, domain_of("sensor.x"));
  TEST_ASSERT_EQUAL(Domain::Unknown, domain_of(""));
}

// ---- light ------------------------------------------------------------------------------------------------
static const char* kBulb = R"({"entity_id":"light.bulb","state":"on","attributes":{"supported_features":44,
 "supported_color_modes":["color_temp","xy"],"min_color_temp_kelvin":2000,"max_color_temp_kelvin":6535,
 "effect_list":["candle","fire","prism"]}})";
static const char* kGroup = R"({"entity_id":"light.room","state":"on","attributes":{"supported_features":40,
 "supported_color_modes":["color_temp","xy"]}})";
static const char* kPlug = R"({"entity_id":"light.plug","state":"on","attributes":{"supported_features":0,
 "supported_color_modes":["onoff"]}})";
static const char* kDimmer = R"({"entity_id":"light.dim","state":"on","attributes":{"supported_features":0,
 "supported_color_modes":["brightness"]}})";

void test_light_bulb_has_all_tabs() {
  Capabilities c = parse(kBulb);
  TEST_ASSERT_TRUE(c.white && c.colour && c.effects);
  TEST_ASSERT_EQUAL(2000, c.kelvin_min);
  TEST_ASSERT_EQUAL(6535, c.kelvin_max);
  TEST_ASSERT_EQUAL(Sheet::Lamp, sheet_for(c));
  Extras x;
  auto t = tabs_for(c, x);
  TEST_ASSERT_EQUAL(3, (int)t.size());
  TEST_ASSERT_EQUAL(Tab::White, t[0]);
  TEST_ASSERT_EQUAL(Tab::Colour, t[1]);
  TEST_ASSERT_EQUAL(Tab::Effects, t[2]);
}

void test_light_group_has_no_effects_tab_but_scenes_when_given() {
  Capabilities c = parse(kGroup);
  TEST_ASSERT_FALSE(c.effects);
  Extras x;
  TEST_ASSERT_EQUAL(2, (int)tabs_for(c, x).size());
  x.scenes = true;
  auto t = tabs_for(c, x);
  TEST_ASSERT_EQUAL(3, (int)t.size());
  TEST_ASSERT_EQUAL(Tab::Scenes, t[2]);
}

void test_effect_bit_without_a_list_shows_no_tab() {
  Capabilities c = parse(R"({"entity_id":"light.a","attributes":{"supported_features":4,"supported_color_modes":["xy"]}})");
  TEST_ASSERT_FALSE(c.effects);
}

void test_plug_is_status_sheet() {
  Capabilities c = parse(kPlug);
  TEST_ASSERT_TRUE(c.onoff_only);
  TEST_ASSERT_EQUAL(Sheet::Status, sheet_for(c));
  TEST_ASSERT_EQUAL(1, (int)tabs_for(c, Extras{}).size());
}

void test_brightness_only_light_gets_white_tab_only() {
  Capabilities c = parse(kDimmer);
  TEST_ASSERT_FALSE(c.onoff_only);
  TEST_ASSERT_FALSE(c.colour);
  auto t = tabs_for(c, Extras{});
  TEST_ASSERT_EQUAL(1, (int)t.size());
  TEST_ASSERT_EQUAL(Tab::White, t[0]);
}

// ---- get_states reply -------------------------------------------------------------------------------------
void test_states_message() {
  const char* msg = R"({"id":4,"type":"result","success":true,"result":[
    {"entity_id":"light.bulb","state":"on","last_changed":"x","context":{"id":"y"},"attributes":{"supported_features":44,
      "supported_color_modes":["color_temp","xy"],"effect_list":["a"],"friendly_name":"Bulb","entity_picture":"/big/ignored"}},
    {"entity_id":"vacuum.v","state":"docked","attributes":{"supported_features":30524,"fan_speed_list":["quiet","max"]}},
    {"state":"broken, no id","attributes":{}}]})";
  std::vector<Capabilities> v;
  TEST_ASSERT_TRUE(parse_states_message(msg, v));
  TEST_ASSERT_EQUAL(2, (int)v.size());                       // the entry without an entity_id is skipped
  TEST_ASSERT_TRUE(v[0].colour && v[0].effects);
  TEST_ASSERT_EQUAL_STRING("Bulb", v[0].friendly_name.c_str());
  TEST_ASSERT_TRUE(v[1].clean_area);
  TEST_ASSERT_EQUAL(2, (int)v[1].fan_speeds.size());
}

void test_states_message_rejects_failures() {
  std::vector<Capabilities> v;
  v.resize(3);
  TEST_ASSERT_FALSE(parse_states_message(R"({"id":4,"type":"result","success":false,"result":[]})", v));
  TEST_ASSERT_FALSE(parse_states_message(R"({"id":4,"type":"result","success":true,"result":{"a":1}})", v));
  TEST_ASSERT_FALSE(parse_states_message("[]", v));
  TEST_ASSERT_FALSE(parse_states_message(nullptr, v));
  TEST_ASSERT_TRUE(parse_states_message(R"({"id":4,"type":"result","success":true,"result":[]})", v));
  TEST_ASSERT_EQUAL(0, (int)v.size());
}

// ---- climate ----------------------------------------------------------------------------------------------
static const char* kHeat = R"({"entity_id":"climate.t","state":"heat","attributes":{"supported_features":393,
 "min_temp":45,"max_temp":80,"target_temp_step":1,"hvac_modes":["off","heat","cool","heat_cool"],
 "fan_modes":["auto","on"],"temperature":68}})";
static const char* kAuto = R"({"entity_id":"climate.t","state":"heat_cool","attributes":{"supported_features":394,
 "min_temp":45,"max_temp":99,"hvac_modes":["off","heat","cool","heat_cool"],"fan_modes":["auto","on"],
 "target_temp_low":72,"target_temp_high":74}})";

void test_climate_single_vs_range_follows_mode_features() {
  Capabilities h = parse(kHeat), a = parse(kAuto);
  TEST_ASSERT_TRUE(h.single_target);
  TEST_ASSERT_FALSE(h.range_target);
  TEST_ASSERT_TRUE(a.range_target);
  TEST_ASSERT_FALSE(a.single_target);   // 394 = RANGE + FAN_MODE + TURN_OFF + TURN_ON, no TARGET_TEMPERATURE
  TEST_ASSERT_TRUE(h.fan_mode && a.fan_mode);
  TEST_ASSERT_EQUAL(Sheet::Thermostat, sheet_for(h));
  TEST_ASSERT_EQUAL(2, (int)h.fan_modes.size());
}

void test_target_for() {
  Capabilities h = parse(kHeat), a = parse(kAuto);
  TEST_ASSERT_EQUAL(Target::Single, target_for(h, "heat"));
  TEST_ASSERT_EQUAL(Target::Range, target_for(a, "heat_cool"));
  TEST_ASSERT_EQUAL(Target::Off, target_for(h, "off"));
  TEST_ASSERT_EQUAL(Target::Off, target_for(a, "off"));
}

// ---- humidifier / fan -------------------------------------------------------------------------------------
void test_humidifier() {
  Capabilities c = parse(R"({"entity_id":"humidifier.h","state":"on","attributes":{"supported_features":1,
    "min_humidity":30,"max_humidity":80,"available_modes":["auto","normal","sleep"]}})");
  TEST_ASSERT_TRUE(c.has_modes);
  TEST_ASSERT_EQUAL(30, c.min_humidity);
  TEST_ASSERT_EQUAL(80, c.max_humidity);
  TEST_ASSERT_EQUAL(3, (int)c.modes.size());
  TEST_ASSERT_EQUAL(Sheet::Humidifier, sheet_for(c));
}

void test_fan_speeds_from_percentage_step() {
  Capabilities c = parse(R"({"entity_id":"fan.p","state":"on","attributes":{"supported_features":57,
    "percentage_step":25,"preset_modes":["auto","sleep"]}})");
  TEST_ASSERT_EQUAL(4, c.speeds);
  TEST_ASSERT_TRUE(c.presets);
  TEST_ASSERT_EQUAL(Sheet::Purifier, sheet_for(c));
}

void test_fan_without_speed_control() {
  Capabilities c = parse(R"({"entity_id":"fan.p","attributes":{"supported_features":48,"percentage_step":1}})");
  TEST_ASSERT_EQUAL(0, c.speeds);
}

// ---- vacuum -----------------------------------------------------------------------------------------------
static const char* kVac = R"({"entity_id":"vacuum.v","state":"docked","attributes":{"supported_features":30524,
 "fan_speed_list":["off","quiet","balanced","turbo","max","max_plus","custom","smart"]}})";

void test_vacuum_flags() {
  Capabilities c = parse(kVac);
  TEST_ASSERT_TRUE(c.start && c.pause && c.stop && c.dock && c.locate && c.spot && c.clean_area && c.suction);
  TEST_ASSERT_EQUAL(8, (int)c.fan_speeds.size());
}

void test_vacuum_rooms_tab_only_with_clean_area() {
  Capabilities c = parse(kVac);
  auto t = tabs_for(c, Extras{});
  TEST_ASSERT_EQUAL(2, (int)t.size());
  TEST_ASSERT_EQUAL(Tab::Rooms, t[1]);
  Capabilities n = parse(R"({"entity_id":"vacuum.v","attributes":{"supported_features":12348}})");  // no CLEAN_AREA
  TEST_ASSERT_FALSE(n.clean_area);
  TEST_ASSERT_EQUAL(1, (int)tabs_for(n, Extras{}).size());
}

void test_settings_tab_needs_siblings() {
  Capabilities c = parse(kVac);
  Extras x;
  x.siblings = true;
  auto t = tabs_for(c, x);
  TEST_ASSERT_EQUAL(Tab::Settings, t.back());
}

// ---- media player -----------------------------------------------------------------------------------------
void test_speaker_hides_single_sound_mode() {
  Capabilities c = parse(R"({"entity_id":"media_player.s","state":"idle","attributes":{"supported_features":250431,
    "sound_mode_list":["normal"]}})");
  TEST_ASSERT_TRUE(c.volume_set && c.seek && c.shuffle && c.mute && c.transport);
  TEST_ASSERT_FALSE(c.power);   // 250431 has neither TURN_ON (128) nor TURN_OFF (256)
  TEST_ASSERT_FALSE(c.sound_modes);   // the feature bit is set but there is nothing to choose
  TEST_ASSERT_FALSE(c.volume_step);
}

void test_sound_modes_shown_with_choice() {
  Capabilities c = parse(R"({"entity_id":"media_player.s","attributes":{"supported_features":65536,
    "sound_mode_list":["normal","movie"]}})");
  TEST_ASSERT_TRUE(c.sound_modes);
}

void test_tv_uses_volume_buttons() {
  Capabilities c = parse(R"({"entity_id":"media_player.tv","state":"on","attributes":{"supported_features":153529}})");
  TEST_ASSERT_TRUE(c.volume_step);
  TEST_ASSERT_FALSE(c.volume_set);
  TEST_ASSERT_FALSE(c.seek);
  TEST_ASSERT_FALSE(c.sources);
}

void test_sources_need_a_list() {
  Capabilities c = parse(R"({"entity_id":"media_player.tv","attributes":{"supported_features":2048,"source_list":["a","b"]}})");
  TEST_ASSERT_TRUE(c.sources);
  Capabilities e = parse(R"({"entity_id":"media_player.tv","attributes":{"supported_features":2048}})");
  TEST_ASSERT_FALSE(e.sources);
}

// ---- binary sensor ----------------------------------------------------------------------------------------
void test_door_sensor() {
  Capabilities d = parse(R"({"entity_id":"binary_sensor.d","state":"off","attributes":{"device_class":"door"}})");
  TEST_ASSERT_TRUE(d.door);
  TEST_ASSERT_EQUAL(Sheet::Status, sheet_for(d));
  Capabilities m = parse(R"({"entity_id":"binary_sensor.m","state":"off","attributes":{"device_class":"motion"}})");
  TEST_ASSERT_EQUAL(Sheet::None, sheet_for(m));
  TEST_ASSERT_EQUAL(0, (int)tabs_for(m, Extras{}).size());
}

// ---- setpoints --------------------------------------------------------------------------------------------
void test_range_keeps_gap() {
  Setpoints s{72, 74};
  Setpoints a = move_handle(s, Handle::Lo, 80, 45, 80, true, 2);
  TEST_ASSERT_EQUAL(72, a.lo);      // lo cannot pass hi - gap
  Setpoints b = move_handle(s, Handle::Hi, 60, 45, 80, true, 2);
  TEST_ASSERT_EQUAL(74, b.hi);      // hi cannot drop below lo + gap
  Setpoints c = move_handle(s, Handle::Lo, 70, 45, 80, true, 2);
  TEST_ASSERT_EQUAL(70, c.lo);
  TEST_ASSERT_EQUAL(74, c.hi);
}

void test_range_clamps_to_limits() {
  Setpoints s{60, 70};
  TEST_ASSERT_EQUAL(45, move_handle(s, Handle::Lo, 10, 45, 80, true, 2).lo);
  TEST_ASSERT_EQUAL(80, move_handle(s, Handle::Hi, 99, 45, 80, true, 2).hi);
}

void test_single_ignores_gap() {
  Setpoints s{68, 68};
  TEST_ASSERT_EQUAL(80, move_handle(s, Handle::Lo, 90, 45, 80, false, 2).lo);
  TEST_ASSERT_EQUAL(45, move_handle(s, Handle::Hi, 0, 45, 80, false, 2).hi);
}

void test_nearest_handle() {
  Setpoints s{60, 70};
  TEST_ASSERT_EQUAL(Handle::Lo, nearest_handle(s, 50));
  TEST_ASSERT_EQUAL(Handle::Lo, nearest_handle(s, 64));
  TEST_ASSERT_EQUAL(Handle::Hi, nearest_handle(s, 66));
  TEST_ASSERT_EQUAL(Handle::Hi, nearest_handle(s, 75));
  TEST_ASSERT_EQUAL(Handle::Lo, nearest_handle(s, 65));   // equidistant: lower wins
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_rejects_bad_input);
  RUN_TEST(test_domain_of);
  RUN_TEST(test_light_bulb_has_all_tabs);
  RUN_TEST(test_light_group_has_no_effects_tab_but_scenes_when_given);
  RUN_TEST(test_effect_bit_without_a_list_shows_no_tab);
  RUN_TEST(test_plug_is_status_sheet);
  RUN_TEST(test_brightness_only_light_gets_white_tab_only);
  RUN_TEST(test_states_message);
  RUN_TEST(test_states_message_rejects_failures);
  RUN_TEST(test_climate_single_vs_range_follows_mode_features);
  RUN_TEST(test_target_for);
  RUN_TEST(test_humidifier);
  RUN_TEST(test_fan_speeds_from_percentage_step);
  RUN_TEST(test_fan_without_speed_control);
  RUN_TEST(test_vacuum_flags);
  RUN_TEST(test_vacuum_rooms_tab_only_with_clean_area);
  RUN_TEST(test_settings_tab_needs_siblings);
  RUN_TEST(test_speaker_hides_single_sound_mode);
  RUN_TEST(test_sound_modes_shown_with_choice);
  RUN_TEST(test_tv_uses_volume_buttons);
  RUN_TEST(test_sources_need_a_list);
  RUN_TEST(test_door_sensor);
  RUN_TEST(test_range_keeps_gap);
  RUN_TEST(test_range_clamps_to_limits);
  RUN_TEST(test_single_ignores_gap);
  RUN_TEST(test_nearest_handle);
  return UNITY_END();
}
