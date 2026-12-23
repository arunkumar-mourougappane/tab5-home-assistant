// "Set up from a computer": the PIN, the sessions, the five-tries rule and the 10-minute switch-off, with time and randomness injected.
#include <unity.h>

#include <set>

#include "lan_auth.h"
#include "setup_api.h"
#include "setup_flow.h"

using namespace hacore;

void setUp() {}
void tearDown() {}

struct Rng {
  uint32_t s = 7;
  uint32_t operator()() { s = s * 1664525u + 1013904223u; return s; }
};

static LanAuth make(Rng& r) { return LanAuth([&r] { return r(); }); }

void test_it_is_off_until_enabled() {
  Rng r;
  LanAuth a = make(r);
  std::string c;
  TEST_ASSERT_FALSE(a.on(0));
  TEST_ASSERT_EQUAL((int)LoginResult::Off, (int)a.login("123456", 0, c));
  TEST_ASSERT_FALSE(a.valid("x", 0));
  TEST_ASSERT_EQUAL(0, (int)a.seconds_left(0));
  TEST_ASSERT_EQUAL(0, (int)a.pin().size());
}

void test_the_pin_is_six_digits_and_never_one_repeated_digit() {
  Rng r;
  LanAuth a = make(r);
  std::set<std::string> seen;
  for (int i = 0; i < 2000; i++) {
    const std::string p = a.enable(0);
    TEST_ASSERT_TRUE_MESSAGE(is_pin(p), p.c_str());
    TEST_ASSERT_TRUE_MESSAGE(p != "000000" && p != "111111" && p != "999999", p.c_str());
    seen.insert(p);
  }
  TEST_ASSERT_TRUE(seen.size() > 1500);   // not the same few
  TEST_ASSERT_TRUE(is_pin("048213"));
  TEST_ASSERT_FALSE(is_pin("12345"));
  TEST_ASSERT_FALSE(is_pin("1234567"));
  TEST_ASSERT_FALSE(is_pin("12a456"));
  TEST_ASSERT_FALSE(is_pin(""));
}

void test_the_right_pin_gives_a_session_that_stays_valid() {
  Rng r;
  LanAuth a = make(r);
  const std::string pin = a.enable(1000);
  std::string c;
  int left = 0;
  TEST_ASSERT_EQUAL((int)LoginResult::Ok, (int)a.login(pin, 2000, c, &left));
  TEST_ASSERT_EQUAL(32, (int)c.size());
  TEST_ASSERT_TRUE(a.valid(c, 3000));
  TEST_ASSERT_FALSE(a.valid("", 3000));
  TEST_ASSERT_FALSE(a.valid(std::string(32, 'a'), 3000));
  TEST_ASSERT_TRUE(a.editing(3000));
}

void test_a_wrong_pin_counts_and_five_turn_the_service_off() {
  Rng r;
  LanAuth a = make(r);
  const std::string pin = a.enable(0);
  const std::string bad = pin == "123456" ? "654321" : "123456";
  std::string c;
  int left = -1;
  for (int i = 1; i <= 4; i++) {
    TEST_ASSERT_EQUAL((int)LoginResult::Wrong, (int)a.login(bad, 100 * i, c, &left));
    TEST_ASSERT_EQUAL(5 - i, left);
  }
  TEST_ASSERT_EQUAL((int)LoginResult::TooMany, (int)a.login(bad, 1000, c, &left));
  TEST_ASSERT_FALSE(a.on(1000));
  TEST_ASSERT_EQUAL((int)LoginResult::Off, (int)a.login(pin, 1001, c));   // even the right PIN: it is off, and the PIN is void
  TEST_ASSERT_EQUAL(0, (int)a.pin().size());
}

void test_a_right_pin_between_wrong_ones_resets_the_count() {
  Rng r;
  LanAuth a = make(r);
  const std::string pin = a.enable(0);
  const std::string bad = pin == "123456" ? "654321" : "123456";
  std::string c;
  for (int i = 0; i < 4; i++) a.login(bad, i, c);
  TEST_ASSERT_EQUAL((int)LoginResult::Ok, (int)a.login(pin, 10, c));
  int left = 0;
  TEST_ASSERT_EQUAL((int)LoginResult::Wrong, (int)a.login(bad, 11, c, &left));
  TEST_ASSERT_EQUAL(4, left);
}

void test_it_turns_itself_off_after_ten_minutes_and_the_sessions_go_with_it() {
  Rng r;
  LanAuth a = make(r);
  const std::string pin = a.enable(5000);
  std::string c;
  TEST_ASSERT_EQUAL((int)LoginResult::Ok, (int)a.login(pin, 6000, c));
  TEST_ASSERT_EQUAL(600 - 1, (int)a.seconds_left(6000));
  TEST_ASSERT_TRUE(a.valid(c, 5000 + LanAuth::kOnMs - 1));
  TEST_ASSERT_FALSE(a.valid(c, 5000 + LanAuth::kOnMs));
  TEST_ASSERT_FALSE(a.on(5000 + LanAuth::kOnMs));
  TEST_ASSERT_EQUAL(0, (int)a.seconds_left(5000 + LanAuth::kOnMs));
  TEST_ASSERT_FALSE(a.editing(5000 + LanAuth::kOnMs));
}

void test_the_clock_may_wrap_around() {
  Rng r;
  LanAuth a = make(r);
  const uint32_t start = 0xFFFFFFFFu - 1000;   // millis() about to wrap
  const std::string pin = a.enable(start);
  std::string c;
  TEST_ASSERT_EQUAL((int)LoginResult::Ok, (int)a.login(pin, start + 5000, c));   // past the wrap, five seconds in
  TEST_ASSERT_TRUE(a.on(start + 5000));
  TEST_ASSERT_FALSE(a.on(start + LanAuth::kOnMs));
}

void test_enabling_again_gives_a_new_pin_and_voids_the_sessions() {
  Rng r;
  LanAuth a = make(r);
  const std::string p1 = a.enable(0);
  std::string c;
  TEST_ASSERT_EQUAL((int)LoginResult::Ok, (int)a.login(p1, 10, c));
  const std::string p2 = a.enable(20);
  TEST_ASSERT_TRUE(p1 != p2);
  TEST_ASSERT_FALSE(a.valid(c, 30));
  TEST_ASSERT_FALSE(a.editing(30));
  std::string c2;
  TEST_ASSERT_EQUAL((int)LoginResult::Ok, (int)a.login(p2, 40, c2));
}

void test_disabling_ends_the_sessions() {
  Rng r;
  LanAuth a = make(r);
  const std::string pin = a.enable(0);
  std::string c;
  a.login(pin, 1, c);
  a.disable();
  TEST_ASSERT_FALSE(a.valid(c, 2));
  TEST_ASSERT_FALSE(a.on(2));
}

void test_only_the_last_four_sessions_stay_signed_in() {
  Rng r;
  LanAuth a = make(r);
  const std::string pin = a.enable(0);
  std::string c[6];
  for (int i = 0; i < 6; i++) TEST_ASSERT_EQUAL((int)LoginResult::Ok, (int)a.login(pin, i, c[i]));
  TEST_ASSERT_FALSE(a.valid(c[0], 10));
  TEST_ASSERT_FALSE(a.valid(c[1], 10));
  for (int i = 2; i < 6; i++) TEST_ASSERT_TRUE(a.valid(c[i], 10));
  std::set<std::string> distinct(c, c + 6);
  TEST_ASSERT_EQUAL(6, (int)distinct.size());
}

void test_the_cookie_header_and_reading_it_back() {
  const std::string h = session_cookie_header("abc", 600);
  TEST_ASSERT_EQUAL_STRING("gundam_sid=abc; Path=/; HttpOnly; SameSite=Strict; Max-Age=600", h.c_str());
  TEST_ASSERT_EQUAL_STRING("abc", session_cookie_from("gundam_sid=abc").c_str());
  TEST_ASSERT_EQUAL_STRING("abc", session_cookie_from("a=1; gundam_sid=abc; b=2").c_str());
  TEST_ASSERT_EQUAL_STRING("abc", session_cookie_from("a=1;gundam_sid=abc").c_str());
  TEST_ASSERT_EQUAL_STRING("", session_cookie_from("a=1; xgundam_sid=abc").c_str());
  TEST_ASSERT_EQUAL_STRING("", session_cookie_from("").c_str());
  TEST_ASSERT_EQUAL_STRING("", session_cookie_from("gundam_sid_other=abc").c_str());
}

// ---- the request and the routes ----------------------------------------------------------------------------------
void test_login_request_parsing() {
  std::string pin;
  TEST_ASSERT_EQUAL((int)Reject::None, (int)parse_login("{\"pin\":\"048213\"}", pin));
  TEST_ASSERT_EQUAL_STRING("048213", pin.c_str());
  TEST_ASSERT_EQUAL((int)Reject::PinFormat, (int)parse_login("{\"pin\":\"1234\"}", pin));
  TEST_ASSERT_EQUAL((int)Reject::PinFormat, (int)parse_login("{\"pin\":\"12345a\"}", pin));
  TEST_ASSERT_EQUAL((int)Reject::BadJson, (int)parse_login("{\"pin\":123456}", pin));   // a number, not a string
  TEST_ASSERT_EQUAL((int)Reject::BadJson, (int)parse_login("{}", pin));
  TEST_ASSERT_EQUAL((int)Reject::BadJson, (int)parse_login("nope", pin));
  TEST_ASSERT_EQUAL_STRING("pin_format", reject_code(Reject::PinFormat));
}

void test_which_calls_need_a_session() {
  TEST_ASSERT_EQUAL((int)Route::ApiLogin, (int)route("POST", "/api/login"));
  TEST_ASSERT_EQUAL((int)Route::NotFound, (int)route("GET", "/api/login"));
  for (Route r : {Route::ApiNetworks, Route::ApiWifi, Route::ApiWifiStatus, Route::ApiHaTest, Route::ApiDevices, Route::ApiCommit, Route::ApiPortalRelease})
    TEST_ASSERT_TRUE(needs_session(r));
  for (Route r : {Route::Page, Route::QrScript, Route::ApiState, Route::ApiLogin, Route::NoContent, Route::Redirect, Route::NotFound})
    TEST_ASSERT_FALSE(needs_session(r));
}

void test_login_answers() {
  TEST_ASSERT_EQUAL(200, login_status(LoginResult::Ok));
  TEST_ASSERT_EQUAL(401, login_status(LoginResult::Wrong));
  TEST_ASSERT_EQUAL(423, login_status(LoginResult::TooMany));
  TEST_ASSERT_EQUAL(409, login_status(LoginResult::Off));
  TEST_ASSERT_EQUAL_STRING("{\"ok\":true}", login_body(LoginResult::Ok, 5).c_str());
  TEST_ASSERT_EQUAL_STRING("{\"ok\":false,\"error\":\"wrong_pin\",\"tries_left\":3}", login_body(LoginResult::Wrong, 3).c_str());
  TEST_ASSERT_EQUAL_STRING("{\"ok\":false,\"error\":\"too_many_tries\"}", login_body(LoginResult::TooMany, 0).c_str());
  TEST_ASSERT_EQUAL_STRING("{\"ok\":false,\"error\":\"lan_off\"}", login_body(LoginResult::Off, 0).c_str());
}

void test_the_state_says_whether_to_ask_for_the_pin_in_lan_mode_only() {
  StateInfo s;
  s.mode = "lan";
  s.signed_in = true;
  s.seconds_left = 540;
  const std::string lan = state_body(s);
  TEST_ASSERT_TRUE(lan.find("\"signed_in\":true") != std::string::npos);
  TEST_ASSERT_TRUE(lan.find("\"seconds_left\":540") != std::string::npos);
  s.mode = "setup";
  const std::string ap = state_body(s);
  TEST_ASSERT_TRUE(ap.find("signed_in") == std::string::npos);
}

void test_every_sign_in_code_has_wording_in_the_page() {
  FILE* f = fopen("assets/web/setup.html", "rb");
  TEST_ASSERT_NOT_NULL_MESSAGE(f, "run the tests from the project root");
  std::string page;
  char buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0) page.append(buf, n);
  fclose(f);
  // what /api/login and the session check can answer, and the one the page has no step for
  for (const char* code : {"wrong_pin", "too_many_tries", "lan_off", "pin_format", "login", "lan_wifi"})
    TEST_ASSERT_TRUE_MESSAGE(page.find(std::string("\n ") + code + ":[") != std::string::npos, code);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_it_is_off_until_enabled);
  RUN_TEST(test_the_pin_is_six_digits_and_never_one_repeated_digit);
  RUN_TEST(test_the_right_pin_gives_a_session_that_stays_valid);
  RUN_TEST(test_a_wrong_pin_counts_and_five_turn_the_service_off);
  RUN_TEST(test_a_right_pin_between_wrong_ones_resets_the_count);
  RUN_TEST(test_it_turns_itself_off_after_ten_minutes_and_the_sessions_go_with_it);
  RUN_TEST(test_the_clock_may_wrap_around);
  RUN_TEST(test_enabling_again_gives_a_new_pin_and_voids_the_sessions);
  RUN_TEST(test_disabling_ends_the_sessions);
  RUN_TEST(test_only_the_last_four_sessions_stay_signed_in);
  RUN_TEST(test_the_cookie_header_and_reading_it_back);
  RUN_TEST(test_login_request_parsing);
  RUN_TEST(test_which_calls_need_a_session);
  RUN_TEST(test_login_answers);
  RUN_TEST(test_the_state_says_whether_to_ask_for_the_pin_in_lan_mode_only);
  RUN_TEST(test_every_sign_in_code_has_wording_in_the_page);
  return UNITY_END();
}
