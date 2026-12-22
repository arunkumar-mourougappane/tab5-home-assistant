// The pure parts of setup mode: the access point's name and password, routing, the Wi-Fi join test, the bodies the page reads.
#include <unity.h>

#include <ArduinoJson.h>
#include <cstring>
#include <set>

#include "setup_flow.h"

using namespace hacore;

void setUp() {}
void tearDown() {}

static JsonDocument parse(const std::string& s) {
  JsonDocument d;
  TEST_ASSERT_TRUE_MESSAGE(!deserializeJson(d, s), s.c_str());
  return d;
}

// ---- the access point -------------------------------------------------------------------------------------------------
void test_the_suffix_is_the_last_two_bytes_in_upper_case() {
  const uint8_t mac[6] = {0x30, 0xAE, 0xA4, 0x07, 0x0d, 0xb2};
  TEST_ASSERT_EQUAL_STRING("0DB2", mac_suffix(mac).c_str());
}

void test_the_password_is_three_words_and_a_number() {
  uint32_t seed = 12345;
  auto rnd = [&] { seed = seed * 1664525u + 1013904223u; return seed; };
  std::set<std::string> seen;
  for (int i = 0; i < 200; i++) {
    const std::string p = generate_ap_password(rnd);
    TEST_ASSERT_TRUE(p.size() >= 8 && p.size() <= 63);   // what WPA2 accepts
    int hyphens = 0;
    for (char c : p) {
      TEST_ASSERT_TRUE((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-');
      hyphens += c == '-';
    }
    TEST_ASSERT_EQUAL(3, hyphens);
    TEST_ASSERT_TRUE(isdigit((unsigned char)p[p.size() - 1]) && isdigit((unsigned char)p[p.size() - 2]));
    seen.insert(p);
  }
  TEST_ASSERT_TRUE(seen.size() > 190);   // not the same one every time
}

void test_the_password_can_reach_every_word_and_every_number() {
  std::set<std::string> words, numbers;
  for (uint32_t r = 0; r < 128; r++) {
    // first word r, second r, third r; the number from the second call
    uint32_t calls[2] = {r | (r << 7) | (r << 14), r};
    int n = 0;
    const std::string p = generate_ap_password([&] { return calls[n++ % 2]; });
    words.insert(p.substr(0, p.find('-')));
    numbers.insert(p.substr(p.size() - 2));
  }
  TEST_ASSERT_EQUAL(128, (int)words.size());   // 128 different words, so the list has no repeats
  TEST_ASSERT_EQUAL(128, (int)ap_word_count());
  std::set<std::string> all;
  for (uint32_t x = 0; x < 100; x++) {
    int n = 0;
    uint32_t calls[2] = {0, x};
    all.insert(generate_ap_password([&] { return calls[n++ % 2]; }).substr(0));
  }
  TEST_ASSERT_EQUAL(100, (int)all.size());
}

void test_no_word_is_a_part_of_another() {
  std::set<std::string> words;
  for (uint32_t r = 0; r < 128; r++) {
    int n = 0;
    uint32_t calls[2] = {r, 0};
    const std::string p = generate_ap_password([&] { return calls[n++ % 2]; });
    words.insert(p.substr(0, p.find('-')));
  }
  for (const auto& a : words)
    for (const auto& b : words)
      if (a != b) TEST_ASSERT_TRUE_MESSAGE(b.find(a) == std::string::npos, a.c_str());
}

// ---- routing ----------------------------------------------------------------------------------------------------------
void test_the_page_and_the_api_routes() {
  TEST_ASSERT_EQUAL((int)Route::Page, (int)route("GET", "/"));
  TEST_ASSERT_EQUAL((int)Route::QrScript, (int)route("GET", "/qr.js"));
  TEST_ASSERT_EQUAL((int)Route::NotFound, (int)route("POST", "/qr.js"));
  TEST_ASSERT_EQUAL((int)Route::ApiState, (int)route("GET", "/api/state"));
  TEST_ASSERT_EQUAL((int)Route::ApiNetworks, (int)route("GET", "/api/networks"));
  TEST_ASSERT_EQUAL((int)Route::ApiWifi, (int)route("POST", "/api/wifi"));
  TEST_ASSERT_EQUAL((int)Route::ApiWifiStatus, (int)route("GET", "/api/wifi/status"));
  TEST_ASSERT_EQUAL((int)Route::ApiHaTest, (int)route("POST", "/api/ha/test"));
  TEST_ASSERT_EQUAL((int)Route::ApiDevices, (int)route("GET", "/api/devices"));
  TEST_ASSERT_EQUAL((int)Route::ApiCommit, (int)route("POST", "/api/commit"));
}

void test_the_wrong_method_is_not_found_not_a_redirect() {
  TEST_ASSERT_EQUAL((int)Route::NotFound, (int)route("GET", "/api/wifi"));
  TEST_ASSERT_EQUAL((int)Route::NotFound, (int)route("POST", "/api/state"));
  TEST_ASSERT_EQUAL((int)Route::NotFound, (int)route("GET", "/api/ha/test"));
  TEST_ASSERT_EQUAL((int)Route::NotFound, (int)route("POST", "/api/devices"));
  TEST_ASSERT_EQUAL((int)Route::NotFound, (int)route("GET", "/api/commit"));   // a commit is never a link someone can open
  TEST_ASSERT_EQUAL((int)Route::NotFound, (int)route("POST", "/"));
  TEST_ASSERT_EQUAL((int)Route::NotFound, (int)route("DELETE", "/api/wifi"));
}

void test_connectivity_checks_are_recognised_and_strangers_go_to_the_page() {
  TEST_ASSERT_EQUAL((int)Route::ProbeApple, (int)route("GET", "/hotspot-detect.html"));
  TEST_ASSERT_EQUAL((int)Route::ProbeApple, (int)route("GET", "/library/test/success.html"));
  TEST_ASSERT_EQUAL((int)Route::ProbeAndroid, (int)route("GET", "/generate_204"));
  TEST_ASSERT_EQUAL((int)Route::ProbeAndroid, (int)route("GET", "/gen_204"));
  TEST_ASSERT_EQUAL((int)Route::ProbeWindows, (int)route("GET", "/connecttest.txt"));
  TEST_ASSERT_EQUAL((int)Route::ProbeWindowsNcsi, (int)route("GET", "/ncsi.txt"));
  for (const char* p : {"/anything/else", "/index.html", "/redirect"})
    TEST_ASSERT_EQUAL_MESSAGE((int)Route::Redirect, (int)route("GET", p), p);
  TEST_ASSERT_EQUAL((int)Route::NoContent, (int)route("GET", "/favicon.ico"));
}

void test_the_phones_expected_answers() {
  ProbeReply a = probe_reply(Route::ProbeApple);
  TEST_ASSERT_EQUAL(200, a.status);
  TEST_ASSERT_EQUAL_STRING("<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>", a.body);   // iOS compares this exactly
  TEST_ASSERT_EQUAL(204, probe_reply(Route::ProbeAndroid).status);
  TEST_ASSERT_EQUAL_STRING("", probe_reply(Route::ProbeAndroid).body);
  TEST_ASSERT_EQUAL_STRING("Microsoft Connect Test", probe_reply(Route::ProbeWindows).body);
  TEST_ASSERT_EQUAL_STRING("Microsoft NCSI", probe_reply(Route::ProbeWindowsNcsi).body);
}

void test_releasing_the_phone_is_a_post() {
  TEST_ASSERT_EQUAL((int)Route::ApiPortalRelease, (int)route("POST", "/api/portal/release"));
  TEST_ASSERT_EQUAL((int)Route::NotFound, (int)route("GET", "/api/portal/release"));
  TEST_ASSERT_EQUAL((int)Route::NotFound, (int)route("POST", "/generate_204"));
}

void test_an_unknown_api_path_is_not_redirected() {
  TEST_ASSERT_EQUAL((int)Route::NotFound, (int)route("GET", "/api/nothing"));
  TEST_ASSERT_EQUAL((int)Route::NotFound, (int)route("GET", "/api"));
  TEST_ASSERT_EQUAL((int)Route::NotFound, (int)route("GET", "/api/"));
}

// ---- the join test ----------------------------------------------------------------------------------------------------
void test_a_join_that_gets_an_address_is_ok() {
  WifiJoin j;
  TEST_ASSERT_EQUAL((int)JoinState::Idle, (int)j.state());
  j.begin(1000);
  TEST_ASSERT_EQUAL((int)JoinState::Joining, (int)j.state());
  j.on_connected(-58, 0x4B01A8C0);   // 192.168.1.75
  TEST_ASSERT_EQUAL((int)JoinState::Ok, (int)j.state());
  const JsonDocument d = parse(j.status_body());
  TEST_ASSERT_EQUAL_STRING("ok", d["state"]);
  TEST_ASSERT_EQUAL_STRING("192.168.1.75", d["ip"]);
  TEST_ASSERT_EQUAL(3, (int)d["bars"]);
}

void test_the_reasons_that_settle_it() {
  for (int r : {15, 202, 204, 14}) TEST_ASSERT_EQUAL_MESSAGE((int)JoinState::BadPassword, (int)join_state_for_reason(r), "bad password");
  for (int r : {201, 211, 212, 213}) TEST_ASSERT_EQUAL_MESSAGE((int)JoinState::NotFound, (int)join_state_for_reason(r), "not found");
  for (int r : {0, 1, 2, 3, 8, 200, 205, 999}) TEST_ASSERT_EQUAL_MESSAGE((int)JoinState::Joining, (int)join_state_for_reason(r), "a hiccup");
}

void test_a_hiccup_does_not_end_the_test_but_a_bad_password_does() {
  WifiJoin j;
  j.begin(0);
  j.on_disconnect(8);    // left, a retry follows
  j.on_disconnect(205);
  TEST_ASSERT_EQUAL((int)JoinState::Joining, (int)j.state());
  j.on_disconnect(202);
  TEST_ASSERT_EQUAL((int)JoinState::BadPassword, (int)j.state());
  TEST_ASSERT_TRUE(j.finished());
  TEST_ASSERT_EQUAL_STRING("{\"state\":\"bad_password\"}", j.status_body().c_str());
}

void test_the_first_answer_stays() {
  WifiJoin j;
  j.begin(0);
  j.on_disconnect(201);
  j.on_connected(-40, 1);   // a late event from the radio changes nothing
  j.on_disconnect(202);
  j.tick(999999);
  TEST_ASSERT_EQUAL((int)JoinState::NotFound, (int)j.state());
  WifiJoin k;
  k.begin(0);
  k.on_connected(-40, 1);
  k.on_disconnect(202);   // the connection drops later; the test already passed
  TEST_ASSERT_EQUAL((int)JoinState::Ok, (int)k.state());
}

void test_twenty_seconds_without_an_answer_is_a_timeout_even_when_the_clock_wraps() {
  WifiJoin j;
  j.begin(0xFFFFF000u);
  j.tick(0xFFFFF000u + 19999);
  TEST_ASSERT_EQUAL((int)JoinState::Joining, (int)j.state());
  j.tick(0xFFFFF000u + 20000);   // the clock wrapped in between
  TEST_ASSERT_EQUAL((int)JoinState::Timeout, (int)j.state());
}

void test_a_new_test_forgets_the_old_one() {
  WifiJoin j;
  j.begin(0);
  j.on_disconnect(202);
  j.begin(500);
  TEST_ASSERT_EQUAL((int)JoinState::Joining, (int)j.state());
  TEST_ASSERT_EQUAL_STRING("{\"state\":\"joining\"}", j.status_body().c_str());
}

void test_events_before_a_test_start_are_ignored() {
  WifiJoin j;
  j.on_connected(-40, 1);
  j.on_disconnect(202);
  j.tick(100000);
  TEST_ASSERT_EQUAL((int)JoinState::Idle, (int)j.state());
}

// ---- bodies -----------------------------------------------------------------------------------------------------------
void test_bars_follow_the_signal() {
  TEST_ASSERT_EQUAL(4, signal_bars(-30));
  TEST_ASSERT_EQUAL(4, signal_bars(-55));
  TEST_ASSERT_EQUAL(3, signal_bars(-56));
  TEST_ASSERT_EQUAL(2, signal_bars(-75));
  TEST_ASSERT_EQUAL(1, signal_bars(-76));
  TEST_ASSERT_EQUAL(1, signal_bars(-99));
}

void test_the_network_list_is_strongest_first_without_hidden_or_repeated_names() {
  std::vector<ScanEntry> f = {{"Far", -80, true}, {"", -30, true}, {"Near", -50, true}, {"Far", -60, true}, {"Cafe \"Free\"", -70, false}, {"Near", -90, true}};
  const JsonDocument d = parse(networks_body(f));
  JsonArrayConst n = d["networks"];
  TEST_ASSERT_EQUAL(3, (int)n.size());
  TEST_ASSERT_EQUAL_STRING("Near", n[0]["ssid"]);
  TEST_ASSERT_EQUAL(4, (int)n[0]["bars"]);
  TEST_ASSERT_EQUAL_STRING("Far", n[1]["ssid"]);   // the -60 entry, not the -80 one
  TEST_ASSERT_EQUAL(3, (int)n[1]["bars"]);
  TEST_ASSERT_EQUAL_STRING("Cafe \"Free\"", n[2]["ssid"]);
  TEST_ASSERT_FALSE((bool)n[2]["locked"]);
  TEST_ASSERT_TRUE((bool)n[0]["locked"]);
}

void test_the_network_list_is_capped_and_an_empty_scan_is_an_empty_list() {
  std::vector<ScanEntry> many;
  for (int i = 0; i < 60; i++) many.push_back({"net" + std::to_string(i), -40 - i, true});
  TEST_ASSERT_EQUAL(24, (int)parse(networks_body(many))["networks"].size());
  TEST_ASSERT_EQUAL_STRING("{\"networks\":[]}", networks_body({}).c_str());
}

void test_the_state_never_carries_the_token() {
  StateInfo s;
  s.mode = "setup";
  s.product = "Gundam Tab";
  s.panel_name = "Hall";
  s.wifi_ok = true;
  s.token_tail = "x9Qz";
  s.generation = 7;
  const std::string body = state_body(s);
  const JsonDocument d = parse(body);
  TEST_ASSERT_EQUAL_STRING("setup", d["mode"]);
  TEST_ASSERT_TRUE((bool)d["steps"]["wifi"]);
  TEST_ASSERT_FALSE((bool)d["steps"]["ha"]);
  TEST_ASSERT_TRUE((bool)d["token_saved"]);
  TEST_ASSERT_EQUAL_STRING("x9Qz", d["token_tail"]);
  TEST_ASSERT_EQUAL(7, (int)d["generation"]);
  TEST_ASSERT_TRUE(d["wifi_name"].isNull());   // no name until the panel has joined one
  s.wifi_name = "Home-WiFi";
  TEST_ASSERT_EQUAL_STRING("Home-WiFi", parse(state_body(s))["wifi_name"]);
  s.wifi_ok = false;
  TEST_ASSERT_TRUE(parse(state_body(s))["wifi_name"].isNull());
  StateInfo none;
  none.mode = "lan";
  const JsonDocument e = parse(state_body(none));
  TEST_ASSERT_FALSE((bool)e["token_saved"]);
  TEST_ASSERT_TRUE(e["token_tail"].isNull());
}

void test_the_ha_test_bodies() {
  const JsonDocument ok = parse(ha_test_ok_body("2026.6.3", 5, 41, 380));
  TEST_ASSERT_TRUE((bool)ok["ok"]);
  TEST_ASSERT_EQUAL_STRING("2026.6.3", ok["version"]);
  TEST_ASSERT_EQUAL(41, (int)ok["devices"]);
  TEST_ASSERT_EQUAL_STRING("{\"ok\":false,\"error\":\"bad_token\"}", ha_test_error_body(HaTestError::BadToken).c_str());
  TEST_ASSERT_EQUAL_STRING("{\"ok\":false,\"error\":\"unreachable\"}", ha_test_error_body(HaTestError::Unreachable).c_str());
  TEST_ASSERT_EQUAL_STRING("{\"ok\":false,\"error\":\"not_ha\"}", ha_test_error_body(HaTestError::NotHa).c_str());
}

void test_reading_home_assistants_first_messages() {
  std::string v;
  TEST_ASSERT_TRUE(parse_auth_ok("{\"type\":\"auth_ok\",\"ha_version\":\"2026.6.3\"}", v));
  TEST_ASSERT_EQUAL_STRING("2026.6.3", v.c_str());
  TEST_ASSERT_TRUE(parse_auth_ok("{\"type\":\"auth_ok\"}", v));   // an old server with no version
  TEST_ASSERT_EQUAL_STRING("", v.c_str());
  TEST_ASSERT_FALSE(parse_auth_ok("{\"type\":\"auth_invalid\",\"message\":\"Invalid access token\"}", v));
  TEST_ASSERT_FALSE(parse_auth_ok("garbage", v));
  TEST_ASSERT_FALSE(parse_auth_ok(nullptr, v));
  TEST_ASSERT_TRUE(is_auth_required("{\"type\":\"auth_required\",\"ha_version\":\"2026.6.3\"}"));
  TEST_ASSERT_FALSE(is_auth_required("{\"type\":\"auth_ok\"}"));
  TEST_ASSERT_FALSE(is_auth_required("<html>"));
  TEST_ASSERT_FALSE(is_auth_required(nullptr));
  const std::string longv = "{\"type\":\"auth_ok\",\"ha_version\":\"" + std::string(100, '9') + "\"}";
  TEST_ASSERT_TRUE(parse_auth_ok(longv.c_str(), v));
  TEST_ASSERT_EQUAL(32, (int)v.size());   // the page shows it in one line
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_the_suffix_is_the_last_two_bytes_in_upper_case);
  RUN_TEST(test_the_password_is_three_words_and_a_number);
  RUN_TEST(test_the_password_can_reach_every_word_and_every_number);
  RUN_TEST(test_no_word_is_a_part_of_another);
  RUN_TEST(test_the_page_and_the_api_routes);
  RUN_TEST(test_the_wrong_method_is_not_found_not_a_redirect);
  RUN_TEST(test_connectivity_checks_are_recognised_and_strangers_go_to_the_page);
  RUN_TEST(test_the_phones_expected_answers);
  RUN_TEST(test_releasing_the_phone_is_a_post);
  RUN_TEST(test_an_unknown_api_path_is_not_redirected);
  RUN_TEST(test_a_join_that_gets_an_address_is_ok);
  RUN_TEST(test_the_reasons_that_settle_it);
  RUN_TEST(test_a_hiccup_does_not_end_the_test_but_a_bad_password_does);
  RUN_TEST(test_the_first_answer_stays);
  RUN_TEST(test_twenty_seconds_without_an_answer_is_a_timeout_even_when_the_clock_wraps);
  RUN_TEST(test_a_new_test_forgets_the_old_one);
  RUN_TEST(test_events_before_a_test_start_are_ignored);
  RUN_TEST(test_bars_follow_the_signal);
  RUN_TEST(test_the_network_list_is_strongest_first_without_hidden_or_repeated_names);
  RUN_TEST(test_the_network_list_is_capped_and_an_empty_scan_is_an_empty_list);
  RUN_TEST(test_the_state_never_carries_the_token);
  RUN_TEST(test_the_ha_test_bodies);
  RUN_TEST(test_reading_home_assistants_first_messages);
  return UNITY_END();
}
