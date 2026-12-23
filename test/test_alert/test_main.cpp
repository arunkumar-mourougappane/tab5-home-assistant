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

void test_a_long_name_keeps_the_verb() {
  TEST_ASSERT_EQUAL_STRING("Back patio sliding do... opened", door_text("Back patio sliding door sensor").c_str());   // 21 characters and "..."
  TEST_ASSERT_EQUAL_STRING("Garden door opened", door_text("Garden door").c_str());
  TEST_ASSERT_EQUAL_STRING("Exactly twenty-four chrs opened", door_text("Exactly twenty-four chrs").c_str());   // 24: kept whole
  TEST_ASSERT_EQUAL_STRING("Twenty-five character... opened", door_text("Twenty-five characters ok").c_str());   // 25: cut to 21 and "..."
}

void test_a_long_name_is_cut_between_characters_not_inside_one() {
  // 30 two-byte characters: the cut must land on a character boundary, so the result is valid UTF-8 and 21 characters plus the dots
  std::string name;
  for (int i = 0; i < 30; i++) name += "\xC3\xA9";   // "e" with an acute accent
  const std::string t = door_text(name);
  TEST_ASSERT_EQUAL_UINT(21 * 2 + 3 + 7, t.size());   // 21 characters of 2 bytes, "...", " opened"
  TEST_ASSERT_EQUAL_STRING("... opened", t.c_str() + 42);
}

// ---- the link --------------------------------------------------------------------------------------------------------------------

static bool tick(LinkWatch& w, uint32_t ms, bool wifi, bool ha, bool rejected, Alert& a) { return w.update(ms, wifi, ha, rejected, a); }

void test_nothing_before_the_link_was_ever_up() {
  LinkWatch w;
  Alert a;
  for (uint32_t t = 0; t < 120000; t += 1000) TEST_ASSERT_FALSE(tick(w, t, false, false, false, a));
  TEST_ASSERT_FALSE(tick(w, 130000, true, false, true, a));   // even a refused token: the start-up screen says so
}

void test_a_blip_is_not_an_alert() {
  LinkWatch w;
  Alert a;
  TEST_ASSERT_FALSE(tick(w, 0, true, true, false, a));
  for (uint32_t t = 1000; t < 10000; t += 1000) TEST_ASSERT_FALSE(tick(w, t, true, false, false, a));   // down for 9 s
  TEST_ASSERT_FALSE(tick(w, 10000, true, true, false, a));   // and back
}

void test_a_lasting_outage_raises_one_amber_alert() {
  LinkWatch w;
  Alert a;
  TEST_ASSERT_FALSE(tick(w, 0, true, true, false, a));
  TEST_ASSERT_FALSE(tick(w, 1000, true, false, false, a));
  for (uint32_t t = 2000; t < 11000; t += 1000) TEST_ASSERT_FALSE(tick(w, t, true, false, false, a));
  TEST_ASSERT_TRUE(tick(w, 11000, true, false, false, a));
  TEST_ASSERT_EQUAL_STRING("Home Assistant connection lost", a.text.c_str());
  TEST_ASSERT_TRUE(a.tone == AlertTone::Amber);
  for (uint32_t t = 12000; t < 60000; t += 1000) TEST_ASSERT_FALSE(tick(w, t, true, false, false, a));   // once per outage
}

void test_a_second_outage_raises_again() {
  LinkWatch w;
  Alert a;
  tick(w, 0, true, true, false, a);
  for (uint32_t t = 1000; t <= 11000; t += 1000) tick(w, t, true, false, false, a);
  TEST_ASSERT_TRUE(tick(w, 12000, true, true, false, a));   // back: one mint notice
  TEST_ASSERT_EQUAL_STRING("Back online", a.text.c_str());
  TEST_ASSERT_TRUE(a.tone == AlertTone::Mint);
  TEST_ASSERT_EQUAL_UINT32(kAlertShowMs, a.show_ms);
  TEST_ASSERT_FALSE(tick(w, 13000, true, true, false, a));   // once
  tick(w, 14000, true, false, false, a);
  TEST_ASSERT_TRUE(tick(w, 24000, true, false, false, a));
}

void test_no_wifi_says_so() {
  LinkWatch w;
  Alert a;
  tick(w, 0, true, true, false, a);
  tick(w, 1000, false, false, false, a);
  TEST_ASSERT_TRUE(tick(w, 11000, false, false, false, a));
  TEST_ASSERT_EQUAL_STRING("Wi-Fi connection lost", a.text.c_str());
  TEST_ASSERT_EQUAL_STRING("wifi", a.icon);
}

void test_a_refused_token_is_at_once_and_once() {
  LinkWatch w;
  Alert a;
  tick(w, 0, true, true, false, a);
  TEST_ASSERT_TRUE(tick(w, 1000, true, false, true, a));
  TEST_ASSERT_EQUAL_STRING("Home Assistant refused the sign-in", a.text.c_str());
  TEST_ASSERT_EQUAL_UINT32(kAlertHoldMs, a.show_ms);   // stays longer: it needs the owner
  TEST_ASSERT_TRUE(a.action == AlertAction::Setup);
  TEST_ASSERT_FALSE(tick(w, 2000, true, false, true, a));
  TEST_ASSERT_FALSE(tick(w, 20000, true, false, true, a));
}

void test_the_millisecond_counter_wrapping_does_not_matter() {
  LinkWatch w;
  Alert a;
  const uint32_t t0 = 0xFFFFFFFFu - 4000;
  tick(w, t0, true, true, false, a);
  tick(w, t0 + 1000, true, false, false, a);
  TEST_ASSERT_FALSE(tick(w, t0 + 8000, true, false, false, a));   // 7 s down, across the wrap
  TEST_ASSERT_TRUE(tick(w, t0 + 11000, true, false, false, a));   // 10 s down
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_door_opening_raises_a_banner);
  RUN_TEST(test_closing_or_staying_raises_nothing);
  RUN_TEST(test_coming_back_from_unavailable_raises_nothing);
  RUN_TEST(test_other_kinds_raise_nothing);
  RUN_TEST(test_an_unnamed_door_still_reads);
  RUN_TEST(test_a_long_name_keeps_the_verb);
  RUN_TEST(test_a_long_name_is_cut_between_characters_not_inside_one);
  RUN_TEST(test_nothing_before_the_link_was_ever_up);
  RUN_TEST(test_a_blip_is_not_an_alert);
  RUN_TEST(test_a_lasting_outage_raises_one_amber_alert);
  RUN_TEST(test_a_second_outage_raises_again);
  RUN_TEST(test_no_wifi_says_so);
  RUN_TEST(test_a_refused_token_is_at_once_and_once);
  RUN_TEST(test_the_millisecond_counter_wrapping_does_not_matter);
  return UNITY_END();
}
