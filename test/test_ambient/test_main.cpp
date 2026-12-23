// The clock screen's lights line.
#include <unity.h>

#include "ambient.h"

using namespace hacore;

void setUp() {}
void tearDown() {}

void test_no_lights_says_nothing() {
  TEST_ASSERT_EQUAL_STRING("", lights_summary(0, 0).c_str());
  TEST_ASSERT_EQUAL_STRING("", lights_summary(3, 0).c_str());
}
void test_one_light() {
  TEST_ASSERT_EQUAL_STRING("Light on", lights_summary(1, 1).c_str());
  TEST_ASSERT_EQUAL_STRING("Light off", lights_summary(0, 1).c_str());
}
void test_several_lights() {
  TEST_ASSERT_EQUAL_STRING("All lights off", lights_summary(0, 9).c_str());
  TEST_ASSERT_EQUAL_STRING("2 of 9 lights on", lights_summary(2, 9).c_str());
  TEST_ASSERT_EQUAL_STRING("All 9 lights on", lights_summary(9, 9).c_str());
}
void test_out_of_range_counts_are_clamped() {
  TEST_ASSERT_EQUAL_STRING("All lights off", lights_summary(-2, 4).c_str());
  TEST_ASSERT_EQUAL_STRING("All 4 lights on", lights_summary(7, 4).c_str());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_no_lights_says_nothing);
  RUN_TEST(test_one_light);
  RUN_TEST(test_several_lights);
  RUN_TEST(test_out_of_range_counts_are_clamped);
  return UNITY_END();
}
