// Weather mapping on attributes shaped like Home Assistant's; values are made up.
#include <unity.h>

#include "weather_view.h"

using namespace hacore;

void setUp() {}
void tearDown() {}

static JsonDocument doc(const char* json) {
  JsonDocument d;
  TEST_ASSERT_FALSE(deserializeJson(d, json));
  return d;
}

void test_known_conditions() {
  JsonDocument a = doc(R"({"temperature":71.6,"humidity":58,"temperature_unit":"\u00b0F"})");
  WeatherView v = weather_view("partlycloudy", a.as<JsonObjectConst>());
  TEST_ASSERT_TRUE(v.available);
  TEST_ASSERT_EQUAL_STRING("Partly cloudy", v.condition.c_str());
  TEST_ASSERT_EQUAL_STRING("cloud_sun", v.icon.c_str());
  TEST_ASSERT_EQUAL(72, v.temp);   // rounded
  TEST_ASSERT_EQUAL(58, v.humidity);
  TEST_ASSERT_EQUAL('F', v.unit);
  TEST_ASSERT_EQUAL_STRING("sun", weather_view("sunny", a.as<JsonObjectConst>()).icon.c_str());
  TEST_ASSERT_EQUAL_STRING("moon", weather_view("clear-night", a.as<JsonObjectConst>()).icon.c_str());
  TEST_ASSERT_EQUAL_STRING("storm", weather_view("lightning-rainy", a.as<JsonObjectConst>()).icon.c_str());
  TEST_ASSERT_EQUAL_STRING("Heavy rain", weather_view("pouring", a.as<JsonObjectConst>()).condition.c_str());
}

void test_celsius_and_negative() {
  JsonDocument a = doc(R"({"temperature":-3.4,"temperature_unit":"\u00b0C"})");
  WeatherView v = weather_view("snowy", a.as<JsonObjectConst>());
  TEST_ASSERT_EQUAL(-3, v.temp);
  TEST_ASSERT_EQUAL('C', v.unit);
  TEST_ASSERT_EQUAL(WeatherView::kUnknown, v.humidity);
}

void test_unknown_condition_still_shows() {
  JsonDocument a = doc(R"({"temperature":10})");
  WeatherView v = weather_view("volcanic", a.as<JsonObjectConst>());
  TEST_ASSERT_TRUE(v.available);
  TEST_ASSERT_EQUAL_STRING("volcanic", v.condition.c_str());   // the entity's own word rather than nothing
  TEST_ASSERT_EQUAL_STRING("cloud", v.icon.c_str());
  TEST_ASSERT_EQUAL(0, v.unit);
}

void test_unavailable() {
  JsonDocument a = doc(R"({"temperature":10})");
  TEST_ASSERT_FALSE(weather_view("unavailable", a.as<JsonObjectConst>()).available);
  TEST_ASSERT_FALSE(weather_view("unknown", a.as<JsonObjectConst>()).available);
  TEST_ASSERT_FALSE(weather_view("", a.as<JsonObjectConst>()).available);
}

void test_missing_temperature() {
  JsonDocument a = doc(R"({"temperature":null,"humidity":150})");
  WeatherView v = weather_view("cloudy", a.as<JsonObjectConst>());
  TEST_ASSERT_EQUAL(WeatherView::kUnknown, v.temp);
  TEST_ASSERT_EQUAL(100, v.humidity);   // clamped
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_known_conditions);
  RUN_TEST(test_celsius_and_negative);
  RUN_TEST(test_unknown_condition_still_shows);
  RUN_TEST(test_unavailable);
  RUN_TEST(test_missing_temperature);
  return UNITY_END();
}
