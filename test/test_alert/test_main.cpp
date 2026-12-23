// Which state changes raise a banner; names are made up.
#include <unity.h>

#include "alert.h"

using namespace hacore;

void setUp() {}
void tearDown() {}

static TileState st(bool available, bool on) {
  TileState t;
  t.available = available;
  t.on = on;
  return t;
}

void test_door_opening_raises_a_banner() {
  Alert a;
  TEST_ASSERT_TRUE(alert_for(Kind::Door, "Garden door", st(true, false), st(true, true), a));
  TEST_ASSERT_EQUAL_STRING("Garden door opened", a.text.c_str());
  TEST_ASSERT_TRUE(a.tone == AlertTone::Coral);
}

void test_closing_or_staying_raises_nothing() {
  Alert a;
  TEST_ASSERT_FALSE(alert_for(Kind::Door, "D", st(true, true), st(true, false), a));
  TEST_ASSERT_FALSE(alert_for(Kind::Door, "D", st(true, true), st(true, true), a));
  TEST_ASSERT_FALSE(alert_for(Kind::Door, "D", st(true, false), st(true, false), a));
}

void test_coming_back_from_unavailable_raises_nothing() {
  Alert a;
  TEST_ASSERT_FALSE(alert_for(Kind::Door, "D", st(false, false), st(true, true), a));   // first snapshot or after a restart
  TEST_ASSERT_FALSE(alert_for(Kind::Door, "D", st(true, false), st(false, false), a));  // dropping out
}

void test_other_kinds_raise_nothing() {
  Alert a;
  TEST_ASSERT_FALSE(alert_for(Kind::Light, "L", st(true, false), st(true, true), a));
  TEST_ASSERT_FALSE(alert_for(Kind::Media, "M", st(true, false), st(true, true), a));
}

void test_an_unnamed_door_still_reads() {
  Alert a;
  TEST_ASSERT_TRUE(alert_for(Kind::Door, "", st(true, false), st(true, true), a));
  TEST_ASSERT_EQUAL_STRING("Door opened", a.text.c_str());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_door_opening_raises_a_banner);
  RUN_TEST(test_closing_or_staying_raises_nothing);
  RUN_TEST(test_coming_back_from_unavailable_raises_nothing);
  RUN_TEST(test_other_kinds_raise_nothing);
  RUN_TEST(test_an_unnamed_door_still_reads);
  return UNITY_END();
}
