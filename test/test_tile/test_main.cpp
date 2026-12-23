// Tile text and tap actions; ids and values are made up.
#include <unity.h>

#include "tile_view.h"

using namespace hacore;

void setUp() {}
void tearDown() {}

static TileState ts(Kind k, const char* state, const char* attrs = "{}") {
  static JsonDocument doc;
  doc.clear();
  TEST_ASSERT_FALSE(deserializeJson(doc, attrs));
  return tile_state(k, state, doc.as<JsonObjectConst>());
}

void test_light_on_off_and_brightness() {
  TileState on = ts(Kind::Light, "on", R"({"brightness":128})");
  TEST_ASSERT_TRUE(on.available);
  TEST_ASSERT_TRUE(on.on);
  TEST_ASSERT_EQUAL_STRING("On · 50%", on.text.c_str());
  TEST_ASSERT_EQUAL(50, on.level);
  TileState off = ts(Kind::Light, "off", R"({"brightness":null})");
  TEST_ASSERT_FALSE(off.on);
  TEST_ASSERT_EQUAL_STRING("Off", off.text.c_str());
  TEST_ASSERT_EQUAL(-1, off.level);
  TEST_ASSERT_EQUAL_STRING("On", ts(Kind::Light, "on").text.c_str());   // no brightness reported
  TEST_ASSERT_EQUAL(1, ts(Kind::Light, "on", R"({"brightness":1})").level);
}

void test_unavailable_and_unknown_are_not_off() {
  for (const char* s : {"unavailable", "unknown", ""}) {
    TileState t = ts(Kind::Light, s);
    TEST_ASSERT_FALSE(t.available);
    TEST_ASSERT_FALSE(t.on);
    TEST_ASSERT_EQUAL_STRING("Unavailable", t.text.c_str());
  }
}

void test_other_kinds() {
  TEST_ASSERT_EQUAL_STRING("On", ts(Kind::Plug, "on").text.c_str());
  TEST_ASSERT_EQUAL_STRING("On · 40%", ts(Kind::Fan, "on", R"({"percentage":40})").text.c_str());
  TEST_ASSERT_EQUAL_STRING("On · 55%", ts(Kind::Humidifier, "on", R"({"humidity":55})").text.c_str());
  TEST_ASSERT_EQUAL_STRING("Off", ts(Kind::Humidifier, "off", R"({"humidity":55})").text.c_str());
  TEST_ASSERT_EQUAL_STRING("Playing", ts(Kind::Media, "playing").text.c_str());
  TEST_ASSERT_TRUE(ts(Kind::Media, "playing").on);
  TEST_ASSERT_EQUAL_STRING("Standby", ts(Kind::Media, "standby").text.c_str());
  TEST_ASSERT_FALSE(ts(Kind::Media, "standby").on);
  TEST_ASSERT_TRUE(ts(Kind::Media, "on").on);   // a TV that is on but not playing is lit
  TEST_ASSERT_EQUAL_STRING("On", ts(Kind::Media, "on").text.c_str());
  TEST_ASSERT_FALSE(ts(Kind::Media, "off").on);
  TEST_ASSERT_EQUAL_STRING("Docked", ts(Kind::Vacuum, "docked").text.c_str());
  TEST_ASSERT_FALSE(ts(Kind::Vacuum, "docked").on);
  TEST_ASSERT_TRUE(ts(Kind::Vacuum, "cleaning").on);
  TEST_ASSERT_EQUAL_STRING("Scene", ts(Kind::Scene, "2026-01-01T00:00:00+00:00").text.c_str());
}

void test_door_is_open_when_the_sensor_is_on() {
  TileState open = ts(Kind::Door, "on");
  TEST_ASSERT_TRUE(open.on);
  TEST_ASSERT_EQUAL_STRING("Open", open.text.c_str());
  TEST_ASSERT_EQUAL_STRING("Closed", ts(Kind::Door, "off").text.c_str());
}

void test_climate_text() {
  TEST_ASSERT_EQUAL_STRING("Heating · 70°", ts(Kind::Climate, "auto", R"({"hvac_action":"heating","current_temperature":70.4})").text.c_str());
  TEST_ASSERT_EQUAL_STRING("Idle · 72°", ts(Kind::Climate, "heat", R"({"hvac_action":"idle","current_temperature":72})").text.c_str());
  TileState off = ts(Kind::Climate, "off", R"({"current_temperature":71})");
  TEST_ASSERT_FALSE(off.on);
  TEST_ASSERT_EQUAL_STRING("Off · 71°", off.text.c_str());
  TEST_ASSERT_EQUAL_STRING("Heat", ts(Kind::Climate, "heat").text.c_str());   // no action, no temperature: the mode
}

void test_tap_actions() {
  TileTap t = tile_tap(Kind::Light, "light.a", false);
  TEST_ASSERT_EQUAL_STRING("light", t.domain.c_str());
  TEST_ASSERT_EQUAL_STRING("turn_on", t.service.c_str());
  TEST_ASSERT_EQUAL_STRING("turn_off", tile_tap(Kind::Light, "light.a", true).service.c_str());
  TEST_ASSERT_EQUAL_STRING("switch", tile_tap(Kind::Plug, "switch.p", true).domain.c_str());
  TEST_ASSERT_EQUAL_STRING("scene", tile_tap(Kind::Scene, "scene.s", false).domain.c_str());
  TEST_ASSERT_EQUAL_STRING("turn_on", tile_tap(Kind::Scene, "scene.s", false).service.c_str());
  TEST_ASSERT_EQUAL_STRING("", tile_tap(Kind::Climate, "climate.c", false).service.c_str());
  TEST_ASSERT_EQUAL_STRING("", tile_tap(Kind::Door, "binary_sensor.d", false).service.c_str());
}

void test_sheets_exist_for_the_wired_kinds() {
  TEST_ASSERT_TRUE(kind_has_sheet(Kind::Climate));
  TEST_ASSERT_TRUE(kind_has_sheet(Kind::Light));
  TEST_ASSERT_TRUE(kind_has_sheet(Kind::Media));
  TEST_ASSERT_TRUE(kind_has_sheet(Kind::Vacuum));
  TEST_ASSERT_TRUE(kind_has_sheet(Kind::Humidifier));
  TEST_ASSERT_TRUE(kind_has_sheet(Kind::Fan));
  TEST_ASSERT_FALSE(kind_has_sheet(Kind::Plug));
}

void test_media_moves_only_while_playing() {
  TEST_ASSERT_EQUAL(TileMotion::Equaliser, ts(Kind::Media, "playing").motion);
  for (const char* s : {"paused", "buffering", "idle", "off", "on", "standby", "unavailable"}) TEST_ASSERT_EQUAL_MESSAGE(TileMotion::None, ts(Kind::Media, s).motion, s);
}

void test_a_fan_turns_faster_at_a_higher_speed() {
  const TileState slow = ts(Kind::Fan, "on", R"({"percentage":0})"), mid = ts(Kind::Fan, "on", R"({"percentage":50})"), fast = ts(Kind::Fan, "on", R"({"percentage":100})");
  TEST_ASSERT_EQUAL(TileMotion::Spin, mid.motion);
  TEST_ASSERT_EQUAL(2600, slow.period_ms);
  TEST_ASSERT_EQUAL(700, fast.period_ms);
  TEST_ASSERT_TRUE(mid.period_ms < slow.period_ms && mid.period_ms > fast.period_ms);
  TEST_ASSERT_EQUAL(1650, mid.period_ms);
  TEST_ASSERT_EQUAL(700, ts(Kind::Fan, "on", R"({"percentage":250})").period_ms);   // out of range is clamped
  TEST_ASSERT_EQUAL(1800, ts(Kind::Fan, "on").period_ms);                           // no speed reported
  TEST_ASSERT_EQUAL(TileMotion::None, ts(Kind::Fan, "off", R"({"percentage":100})").motion);   // stops when off
  TEST_ASSERT_EQUAL(TileMotion::None, ts(Kind::Fan, "unavailable").motion);
}

void test_a_vacuum_pulses_only_while_cleaning() {
  const TileState c = ts(Kind::Vacuum, "cleaning");
  TEST_ASSERT_EQUAL(TileMotion::Ring, c.motion);
  TEST_ASSERT_EQUAL(1600, c.period_ms);
  for (const char* s : {"returning", "docked", "paused", "idle", "error"}) TEST_ASSERT_EQUAL_MESSAGE(TileMotion::None, ts(Kind::Vacuum, s).motion, s);
}

void test_nothing_else_moves() {
  for (Kind k : {Kind::Light, Kind::Plug, Kind::Humidifier, Kind::Climate, Kind::Door, Kind::Scene, Kind::None})
    for (const char* s : {"on", "off", "heat", "playing", "cleaning"}) TEST_ASSERT_EQUAL(TileMotion::None, ts(k, s).motion);
}

void test_a_coloured_light_has_a_glow_colour() {
  TileState red = ts(Kind::Light, "on", R"({"brightness":200,"rgb_color":[255,20,20]})");
  TEST_ASSERT_EQUAL_INT(0xFF1414, red.glow);
  TileState teal = ts(Kind::Light, "on", R"({"rgb_color":[0,200,180]})");
  TEST_ASSERT_EQUAL_INT(0x00C8B4, teal.glow);
}

void test_a_white_light_keeps_the_default() {
  TEST_ASSERT_EQUAL_INT(-1, ts(Kind::Light, "on", R"({"rgb_color":[255,249,253]})").glow);   // near white
  TEST_ASSERT_EQUAL_INT(-1, glow_colour(255, 200, 190));    // 25% saturated
  TEST_ASSERT_TRUE(glow_colour(255, 160, 100) >= 0);        // 61%: clearly orange
  TEST_ASSERT_EQUAL_INT(-1, glow_colour(0, 0, 0));
  TEST_ASSERT_EQUAL_INT(-1, glow_colour(300, 0, 0));
}

void test_only_a_lit_light_glows() {
  TEST_ASSERT_EQUAL_INT(-1, ts(Kind::Light, "off", R"({"rgb_color":[255,20,20]})").glow);
  TEST_ASSERT_EQUAL_INT(-1, ts(Kind::Light, "on", "{}").glow);
  TEST_ASSERT_EQUAL_INT(-1, ts(Kind::Light, "on", R"({"rgb_color":[255,20]})").glow);
  TEST_ASSERT_EQUAL_INT(-1, ts(Kind::Plug, "on", R"({"rgb_color":[255,20,20]})").glow);
}

static TileState st(bool available, bool on) {
  TileState s;
  s.available = available;
  s.on = on;
  return s;
}

void test_room_switch_turns_all_off_when_any_is_on() {
  const Kind k[3] = {Kind::Light, Kind::Light, Kind::Plug};
  const TileState s[3] = {st(true, true), st(true, false), st(true, false)};
  TEST_ASSERT_EQUAL((int)RoomPower::TurnOff, (int)room_power(k, s, 3));
}

void test_room_switch_turns_all_on_when_none_is_on() {
  const Kind k[2] = {Kind::Light, Kind::Plug};
  const TileState s[2] = {st(true, false), st(true, false)};
  TEST_ASSERT_EQUAL((int)RoomPower::TurnOn, (int)room_power(k, s, 2));
}

void test_room_switch_moves_only_lamps_and_plugs() {
  // a playing speaker, a running fan and an open door do not count as "on"
  const Kind k[4] = {Kind::Media, Kind::Fan, Kind::Door, Kind::Light};
  const TileState s[4] = {st(true, true), st(true, true), st(true, true), st(true, false)};
  TEST_ASSERT_EQUAL((int)RoomPower::TurnOn, (int)room_power(k, s, 4));
  TEST_ASSERT_FALSE(power_kind(Kind::Fan));
  TEST_ASSERT_TRUE(power_kind(Kind::Plug));
}

void test_room_switch_ignores_offline_devices() {
  // the only lamp that is on is offline: it is not counted, so the reachable ones are turned on
  const Kind k[2] = {Kind::Light, Kind::Light};
  const TileState s[2] = {st(false, true), st(true, false)};
  TEST_ASSERT_EQUAL((int)RoomPower::TurnOn, (int)room_power(k, s, 2));
  const TileState gone[2] = {st(false, true), st(false, false)};
  TEST_ASSERT_EQUAL((int)RoomPower::None, (int)room_power(k, gone, 2));
}

void test_a_room_without_lamps_or_plugs_has_no_switch() {
  const Kind none[2] = {Kind::Media, Kind::Climate};
  TEST_ASSERT_FALSE(room_has_power(none, 2));
  const Kind some[2] = {Kind::Media, Kind::Plug};
  TEST_ASSERT_TRUE(room_has_power(some, 2));
  TEST_ASSERT_EQUAL((int)RoomPower::None, (int)room_power(none, nullptr, 0));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_light_on_off_and_brightness);
  RUN_TEST(test_unavailable_and_unknown_are_not_off);
  RUN_TEST(test_other_kinds);
  RUN_TEST(test_door_is_open_when_the_sensor_is_on);
  RUN_TEST(test_climate_text);
  RUN_TEST(test_tap_actions);
  RUN_TEST(test_sheets_exist_for_the_wired_kinds);
  RUN_TEST(test_media_moves_only_while_playing);
  RUN_TEST(test_a_fan_turns_faster_at_a_higher_speed);
  RUN_TEST(test_a_vacuum_pulses_only_while_cleaning);
  RUN_TEST(test_nothing_else_moves);
  RUN_TEST(test_a_coloured_light_has_a_glow_colour);
  RUN_TEST(test_a_white_light_keeps_the_default);
  RUN_TEST(test_only_a_lit_light_glows);
  RUN_TEST(test_room_switch_turns_all_off_when_any_is_on);
  RUN_TEST(test_room_switch_turns_all_on_when_none_is_on);
  RUN_TEST(test_room_switch_moves_only_lamps_and_plugs);
  RUN_TEST(test_room_switch_ignores_offline_devices);
  RUN_TEST(test_a_room_without_lamps_or_plugs_has_no_switch);
  return UNITY_END();
}
