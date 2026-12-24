// HaSession against a scripted link and a virtual clock. Nothing here touches a network.
#include <unity.h>

#include "ha_session.h"

using namespace hacore;

void setUp() {}
void tearDown() {}

struct FakeLink : HaLink {
  bool wifi = true, open_ok = true, opened = false;
  uint32_t t = 0, rnd = 0;
  int opens = 0, closes = 0;
  std::vector<std::string> sent;
  bool wifi_up() override { return wifi; }
  bool open() override { opens++; if (open_ok) opened = true; return open_ok; }
  void close() override { if (opened) closes++; opened = false; }
  bool send(const std::string& s) override { sent.push_back(s); return true; }
  bool is_open() override { return opened; }
  uint32_t now_ms() override { return t; }
  uint32_t random32() override { return rnd; }
};

struct Rig {
  FakeLink link;
  StateStore store;
  SessionConfig cfg;
  HaSession s;
  std::vector<std::vector<std::string>> changes;
  std::vector<SessionState> states;
  explicit Rig(SessionConfig c = noJitter()) : cfg(c), s(link, store, c) {
    s.on_changed([this](const std::vector<std::string>& ids) { changes.push_back(ids); });
    s.on_state([this](SessionState st) { states.push_back(st); });
  }
  static SessionConfig noJitter() { SessionConfig c; c.jitter_pct = 0; return c; }
  void run(uint32_t ms) { for (uint32_t i = 0; i < ms; i += 100) { link.t += 100; s.tick(); } }
  void msg(const char* m) { s.on_message(m, strlen(m)); }
  const std::string& last() const { return link.sent.back(); }
};

static const char* kAuthReq = R"({"type":"auth_required","ha_version":"2026.6.3"})";
static const char* kAuthOk = R"({"type":"auth_ok","ha_version":"2026.6.3"})";
static const char* kSnap = R"({"id":1,"type":"event","event":{"a":{"light.a":{"s":"on","a":{"supported_features":44}},"light.b":{"s":"off","a":{}}}}})";
static const char* kSnap2 = R"({"id":1,"type":"event","event":{"a":{"light.a":{"s":"off","a":{}}}}})";

// Drives a fresh rig to Live.
static void go_live(Rig& r) {
  TEST_ASSERT_TRUE(r.s.begin("tok", {"light.a", "light.b"}));
  r.s.tick();
  r.msg(kAuthReq);
  r.msg(kAuthOk);
  r.msg(R"({"id":1,"type":"result","success":true,"result":null})");
  r.msg(kSnap);
  TEST_ASSERT_EQUAL(SessionState::Live, r.s.state());
}

void test_happy_path_sends_auth_then_subscribe_and_goes_live() {
  Rig r;
  TEST_ASSERT_TRUE(r.s.begin("secret-token", {"light.a", "light.b"}));
  TEST_ASSERT_EQUAL(SessionState::WaitWifi, r.s.state());
  r.s.tick();
  TEST_ASSERT_EQUAL(SessionState::Auth, r.s.state());
  TEST_ASSERT_EQUAL(0, (int)r.link.sent.size());          // nothing is sent until the server speaks
  r.msg(kAuthReq);
  TEST_ASSERT_EQUAL_STRING(R"({"type":"auth","access_token":"secret-token"})", r.last().c_str());
  r.msg(kAuthOk);
  TEST_ASSERT_EQUAL(SessionState::Subscribing, r.s.state());
  TEST_ASSERT_EQUAL_STRING(R"({"id":1,"type":"subscribe_entities","entity_ids":["light.a","light.b"]})", r.last().c_str());
  r.msg(R"({"id":1,"type":"result","success":true,"result":null})");
  TEST_ASSERT_EQUAL(SessionState::Subscribing, r.s.state());   // not live until the data is here
  r.msg(kSnap);
  TEST_ASSERT_EQUAL(SessionState::Live, r.s.state());
  TEST_ASSERT_EQUAL(2, (int)r.store.size());
  TEST_ASSERT_EQUAL(1, (int)r.changes.size());
  TEST_ASSERT_EQUAL(2, (int)r.changes[0].size());
  TEST_ASSERT_FALSE(r.s.stale());
}

void test_begin_refuses_nothing_to_subscribe_or_no_token() {
  Rig r;
  TEST_ASSERT_FALSE(r.s.begin("tok", {}));
  TEST_ASSERT_FALSE(r.s.begin("", {"light.a"}));
  TEST_ASSERT_EQUAL(SessionState::Idle, r.s.state());
  r.run(5000);
  TEST_ASSERT_EQUAL(0, r.link.opens);
}

void test_token_with_quotes_is_escaped() {
  Rig r;
  r.s.begin("a\"b\\c", {"light.a"});
  r.s.tick();
  r.msg(kAuthReq);
  TEST_ASSERT_EQUAL_STRING("{\"type\":\"auth\",\"access_token\":\"a\\\"b\\\\c\"}", r.last().c_str());
}

void test_waits_for_wifi_without_counting_attempts() {
  Rig r;
  r.link.wifi = false;
  r.s.begin("tok", {"light.a"});
  r.run(60000);
  TEST_ASSERT_EQUAL(0, r.link.opens);
  TEST_ASSERT_EQUAL(0, (int)r.s.attempts());
  r.link.wifi = true;
  r.run(100);
  TEST_ASSERT_EQUAL(1, r.link.opens);                    // straight away, not after a backoff
  TEST_ASSERT_EQUAL(SessionState::Auth, r.s.state());
}

void test_backoff_doubles_to_the_cap() {
  Rig r;
  r.link.open_ok = false;
  r.s.begin("tok", {"light.a"});
  const uint32_t want[] = {1000, 2000, 4000, 8000, 16000, 30000, 30000};
  r.s.tick();                                            // attempt 1 fails
  for (uint32_t w : want) {
    TEST_ASSERT_EQUAL(SessionState::Backoff, r.s.state());
    TEST_ASSERT_EQUAL_UINT32(w, r.s.retry_in_ms());
    r.run(w - 100);
    TEST_ASSERT_EQUAL(SessionState::Backoff, r.s.state());   // not early
    r.run(100);                                          // the next attempt happens (and fails)
  }
  TEST_ASSERT_EQUAL(8, r.link.opens);
  TEST_ASSERT_EQUAL(SessionError::ConnectFailed, r.s.error());
}

void test_backoff_resets_once_live() {
  Rig r;
  r.link.open_ok = false;
  r.s.begin("tok", {"light.a"});
  r.s.tick();
  r.run(1000);
  r.run(2000);
  TEST_ASSERT_TRUE(r.s.attempts() >= 2);
  r.link.open_ok = true;
  r.run(4000);
  TEST_ASSERT_EQUAL(SessionState::Auth, r.s.state());
  r.msg(kAuthReq); r.msg(kAuthOk); r.msg(kSnap);
  TEST_ASSERT_EQUAL(SessionState::Live, r.s.state());
  TEST_ASSERT_EQUAL(0, (int)r.s.attempts());
  r.link.opened = false;                                 // the server goes away
  r.run(100);
  TEST_ASSERT_EQUAL_UINT32(1000, r.s.retry_in_ms());     // starts over at one second
  TEST_ASSERT_EQUAL(SessionError::ConnectionLost, r.s.error());
}

void test_failure_during_auth_does_not_reset_the_backoff() {
  Rig r;
  r.s.begin("tok", {"light.a"});
  uint32_t last = 0;
  for (int i = 0; i < 4; i++) {
    r.s.tick();
    TEST_ASSERT_EQUAL(SessionState::Auth, r.s.state());
    r.msg(kAuthReq);
    r.msg(kAuthOk);                                      // gets as far as Subscribing, never a snapshot
    r.link.opened = false;
    r.run(100);
    TEST_ASSERT_TRUE(r.s.retry_in_ms() >= last);
    last = r.s.retry_in_ms();
    r.run(last);
  }
  TEST_ASSERT_TRUE(last >= 4000 - 100);
}

void test_jitter_stays_within_bounds() {
  SessionConfig c;
  c.jitter_pct = 20;
  for (uint32_t rnd : {0u, 1u, 20u, 40u, 41u, 1000u, 0xFFFFFFFFu}) {
    Rig r(c);
    r.link.rnd = rnd;
    r.link.open_ok = false;
    r.s.begin("tok", {"light.a"});
    r.s.tick();
    const uint32_t d = r.s.retry_in_ms();
    TEST_ASSERT_TRUE(d >= 800 && d <= 1200);
  }
}

void test_wifi_lost_while_live_keeps_the_data_and_reconnects_at_once() {
  Rig r;
  go_live(r);
  r.link.wifi = false;
  r.run(100);
  TEST_ASSERT_EQUAL(SessionState::WaitWifi, r.s.state());
  TEST_ASSERT_EQUAL(SessionError::WifiDown, r.s.error());
  TEST_ASSERT_TRUE(r.s.stale());                         // still showing the last known states
  TEST_ASSERT_EQUAL(2, (int)r.store.size());
  TEST_ASSERT_EQUAL(0, (int)r.s.attempts());
  r.run(120000);
  TEST_ASSERT_EQUAL(1, r.link.opens);                    // no attempts while down
  r.link.wifi = true;
  r.run(100);
  TEST_ASSERT_EQUAL(2, r.link.opens);
  TEST_ASSERT_EQUAL(SessionState::Auth, r.s.state());
}

void test_reconnect_replaces_the_store_so_deleted_entities_go() {
  Rig r;
  go_live(r);
  r.link.opened = false;                                 // outage
  r.run(100);
  r.run(1000);
  TEST_ASSERT_EQUAL(2, (int)r.store.size());             // old data still held during the outage
  r.msg(kAuthReq); r.msg(kAuthOk);
  TEST_ASSERT_EQUAL_STRING(R"({"id":1,"type":"subscribe_entities","entity_ids":["light.a","light.b"]})", r.last().c_str());   // ids restart at 1
  TEST_ASSERT_EQUAL(2, (int)r.store.size());             // and not cleared until the data arrives
  r.msg(kSnap2);                                         // light.b was deleted while away
  TEST_ASSERT_EQUAL(1, (int)r.store.size());
  TEST_ASSERT_NULL(r.store.find("light.b"));
  TEST_ASSERT_EQUAL_STRING("off", r.store.find("light.a")->state.c_str());
  TEST_ASSERT_EQUAL(SessionState::Live, r.s.state());
}

void test_later_events_do_not_clear_the_store() {
  Rig r;
  go_live(r);
  r.msg(R"({"id":1,"type":"event","event":{"c":{"light.a":{"+":{"s":"off"}}}}})");
  TEST_ASSERT_EQUAL(2, (int)r.store.size());
  TEST_ASSERT_EQUAL(2, (int)r.changes.size());
  TEST_ASSERT_EQUAL_STRING("light.a", r.changes[1][0].c_str());
}

void test_auth_invalid_stops_retrying_until_a_new_token() {
  Rig r;
  r.s.begin("bad", {"light.a"});
  r.s.tick();
  r.msg(kAuthReq);
  r.msg(R"({"type":"auth_invalid","message":"Invalid access token"})");
  TEST_ASSERT_EQUAL(SessionState::AuthFailed, r.s.state());
  TEST_ASSERT_EQUAL(SessionError::AuthInvalid, r.s.error());
  r.run(600000);
  TEST_ASSERT_EQUAL(1, r.link.opens);                    // ten minutes later: still one attempt
  r.s.set_token("good");
  r.run(100);
  TEST_ASSERT_EQUAL(2, r.link.opens);
  r.msg(kAuthReq);
  TEST_ASSERT_EQUAL_STRING(R"({"type":"auth","access_token":"good"})", r.last().c_str());
}

void test_auth_and_subscribe_timeouts() {
  Rig r;
  r.s.begin("tok", {"light.a"});
  r.s.tick();
  r.run(9900);
  TEST_ASSERT_EQUAL(SessionState::Auth, r.s.state());
  r.run(300);
  TEST_ASSERT_EQUAL(SessionState::Backoff, r.s.state());
  TEST_ASSERT_EQUAL(SessionError::AuthTimeout, r.s.error());
  r.run(1000);
  TEST_ASSERT_EQUAL(SessionState::Auth, r.s.state());
  r.msg(kAuthReq); r.msg(kAuthOk);
  r.run(10300);
  TEST_ASSERT_EQUAL(SessionState::Backoff, r.s.state());
  TEST_ASSERT_EQUAL(SessionError::SubscribeTimeout, r.s.error());
}

void test_subscribe_rejected() {
  Rig r;
  r.s.begin("tok", {"light.a"});
  r.s.tick();
  r.msg(kAuthReq); r.msg(kAuthOk);
  r.msg(R"({"id":1,"type":"result","success":false,"error":{"code":"invalid_format","message":"x"}})");
  TEST_ASSERT_EQUAL(SessionState::Backoff, r.s.state());
  TEST_ASSERT_EQUAL(SessionError::SubscribeFailed, r.s.error());
}

void test_results_for_other_requests_are_ignored() {
  Rig r;
  go_live(r);
  r.msg(R"({"id":77,"type":"result","success":false})");
  TEST_ASSERT_EQUAL(SessionState::Live, r.s.state());
}

void test_keepalive_pings_when_quiet_and_dies_without_a_pong() {
  Rig r;
  go_live(r);
  const size_t before = r.link.sent.size();
  r.run(19000);
  TEST_ASSERT_EQUAL(before, r.link.sent.size());
  r.run(1500);
  TEST_ASSERT_EQUAL(before + 1, r.link.sent.size());
  TEST_ASSERT_EQUAL_STRING(R"({"id":2,"type":"ping"})", r.last().c_str());
  r.run(9000);
  TEST_ASSERT_EQUAL(SessionState::Live, r.s.state());    // still within the pong timeout
  r.run(700);                                            // the ping went out at 20 s; the timeout (over 10 s) fires at 30.1 s
  TEST_ASSERT_EQUAL(SessionState::Backoff, r.s.state());
  TEST_ASSERT_EQUAL(SessionError::PongTimeout, r.s.error());
  TEST_ASSERT_TRUE(r.s.stale());
}

void test_a_pong_or_any_traffic_keeps_the_link_alive() {
  Rig r;
  go_live(r);
  for (int i = 0; i < 6; i++) {
    r.run(20100);
    r.msg(R"({"id":2,"type":"pong"})");
  }
  TEST_ASSERT_EQUAL(SessionState::Live, r.s.state());
  // Events count too: a busy link is never pinged.
  const size_t n = r.link.sent.size();
  for (int i = 0; i < 20; i++) { r.run(5000); r.msg(R"({"id":1,"type":"event","event":{"c":{"light.a":{"+":{"s":"on"}}}}})"); }
  TEST_ASSERT_EQUAL(n, r.link.sent.size());
  TEST_ASSERT_EQUAL(SessionState::Live, r.s.state());
}

void test_garbage_and_stray_messages_are_ignored() {
  Rig r;
  r.s.begin("tok", {"light.a"});
  r.msg(kAuthReq);                                       // before connecting: ignored
  TEST_ASSERT_EQUAL(0, (int)r.link.sent.size());
  r.s.tick();
  r.msg("not json");
  r.msg("");
  r.msg(kAuthOk);                                        // out of order: auth_ok before auth_required is still the server's word
  r.msg(R"({"id":9,"type":"event","event":{"a":{"light.z":{"s":"on","a":{}}}}})");   // wrong subscription id
  TEST_ASSERT_EQUAL(0, (int)r.store.size());
}

void test_stop_closes_and_stays_quiet() {
  Rig r;
  go_live(r);
  r.s.stop();
  TEST_ASSERT_EQUAL(SessionState::Idle, r.s.state());
  TEST_ASSERT_FALSE(r.link.opened);
  r.run(120000);
  TEST_ASSERT_EQUAL(1, r.link.opens);
  r.msg(kSnap2);
  TEST_ASSERT_EQUAL(2, (int)r.store.size());             // messages after stop() do nothing
}

void test_restart_reconnects_at_once_and_resets_backoff() {
  Rig r;
  r.link.open_ok = false;
  r.s.begin("tok", {"light.a"});
  r.s.tick();
  r.run(3000);
  r.link.open_ok = true;
  r.s.restart();
  r.run(100);
  TEST_ASSERT_EQUAL(SessionState::Auth, r.s.state());
  TEST_ASSERT_EQUAL(0, (int)r.s.attempts());
}

void test_clock_wraparound() {
  Rig r;
  r.link.t = 0xFFFFFF00u;
  r.link.open_ok = false;
  r.s.begin("tok", {"light.a"});
  r.s.tick();
  TEST_ASSERT_EQUAL_UINT32(1000, r.s.retry_in_ms());
  r.link.open_ok = true;
  r.run(1100);                                           // crosses 2^32
  TEST_ASSERT_EQUAL(SessionState::Auth, r.s.state());
  r.run(9800);
  TEST_ASSERT_EQUAL(SessionState::Auth, r.s.state());
  r.run(400);
  TEST_ASSERT_EQUAL(SessionError::AuthTimeout, r.s.error());
}

void test_state_callbacks_report_each_transition_once() {
  Rig r;
  go_live(r);
  const std::vector<SessionState> want = {SessionState::WaitWifi, SessionState::Auth, SessionState::Subscribing, SessionState::Live};
  TEST_ASSERT_EQUAL(want.size(), r.states.size());
  for (size_t i = 0; i < want.size(); i++) TEST_ASSERT_EQUAL(want[i], r.states[i]);
}

// ---- service calls -----------------------------------------------------------------------------------------
void test_call_service_message_and_ids() {
  Rig r;
  go_live(r);
  const uint32_t a = r.s.call_service("light", "turn_on", "light.a", R"({"brightness":100})");
  TEST_ASSERT_EQUAL(2, (int)a);                          // 1 is the subscription
  TEST_ASSERT_EQUAL_STRING(R"({"id":2,"type":"call_service","domain":"light","service":"turn_on","service_data":{"brightness":100},"target":{"entity_id":"light.a"}})", r.last().c_str());
  const uint32_t b = r.s.call_service("light", "turn_off", "light.a");
  TEST_ASSERT_EQUAL(3, (int)b);
  TEST_ASSERT_EQUAL_STRING(R"({"id":3,"type":"call_service","domain":"light","service":"turn_off","target":{"entity_id":"light.a"}})", r.last().c_str());
  r.run(20500);                                          // a ping afterwards takes the next id, not a repeat
  TEST_ASSERT_EQUAL_STRING(R"({"id":4,"type":"ping"})", r.last().c_str());
}

void test_call_service_refused_when_it_cannot_be_sent() {
  Rig r;
  TEST_ASSERT_EQUAL(0, (int)r.s.call_service("light", "turn_on", "light.a"));   // not begun
  go_live(r);
  const size_t n = r.link.sent.size();
  TEST_ASSERT_EQUAL(0, (int)r.s.call_service("", "turn_on", "light.a"));
  TEST_ASSERT_EQUAL(0, (int)r.s.call_service("light", "", "light.a"));
  TEST_ASSERT_EQUAL(0, (int)r.s.call_service("light", "turn_on", ""));
  TEST_ASSERT_EQUAL(0, (int)r.s.call_service("light", "turn_on", "light.a", "{broken"));
  TEST_ASSERT_EQUAL(0, (int)r.s.call_service("light", "turn_on", "light.a", "[1,2]"));   // data must be an object
  TEST_ASSERT_EQUAL(n, r.link.sent.size());               // nothing went out
  r.link.opened = false;
  r.run(100);
  TEST_ASSERT_EQUAL(0, (int)r.s.call_service("light", "turn_on", "light.a"));   // link is down
}

void test_call_results_are_reported() {
  Rig r;
  std::vector<std::string> got;
  r.s.on_call_result([&](uint32_t id, bool ok, const std::string& code, const std::string& message) { got.push_back(std::to_string(id) + (ok ? ":ok" : ":" + code + ":" + message)); });
  go_live(r);
  r.s.call_service("light", "turn_on", "light.a");
  r.s.call_service("light", "turn_on", "light.zzz");
  r.msg(R"({"id":2,"type":"result","success":true,"result":{"context":{"id":"x"}}})");
  r.msg(R"({"id":3,"type":"result","success":false,"error":{"code":"not_found","message":"Service not found."}})");
  TEST_ASSERT_EQUAL(2, (int)got.size());
  TEST_ASSERT_EQUAL_STRING("2:ok", got[0].c_str());
  TEST_ASSERT_EQUAL_STRING("3:not_found:Service not found.", got[1].c_str());
  TEST_ASSERT_EQUAL(SessionState::Live, r.s.state());     // a failed call does not drop the connection
}

void test_forecast_is_subscribed_once_live_and_read() {
  Rig r;
  std::vector<std::string> sent_after_live;
  Forecast got;
  int calls = 0;
  r.s.set_forecast("weather.home");
  r.s.on_forecast([&](const Forecast& f) { got = f; calls++; });
  go_live(r);
  TEST_ASSERT_EQUAL_STRING(R"({"id":2,"type":"weather/subscribe_forecast","forecast_type":"daily","entity_id":"weather.home"})", r.last().c_str());
  TEST_ASSERT_FALSE(r.s.forecast().valid);
  r.msg(R"({"id":2,"type":"result","success":true,"result":null})");
  r.msg(R"({"id":2,"type":"event","event":{"type":"daily","forecast":[{"datetime":"2026-12-21T00:00:00-06:00","condition":"cloudy","temperature":51.6,"templow":38.2},{"datetime":"2026-12-22T00:00:00-06:00","temperature":60,"templow":40}]}})");
  TEST_ASSERT_EQUAL(1, calls);
  TEST_ASSERT_TRUE(got.valid);
  TEST_ASSERT_EQUAL(52, got.high);   // today's, rounded
  TEST_ASSERT_TRUE(got.has_low);
  TEST_ASSERT_EQUAL(38, got.low);
  TEST_ASSERT_EQUAL(SessionState::Live, r.s.state());
}

void test_forecast_without_low_and_refused_subscription() {
  Rig r;
  Forecast got;
  r.s.set_forecast("weather.home");
  r.s.on_forecast([&](const Forecast& f) { got = f; });
  go_live(r);
  r.msg(R"({"id":2,"type":"event","event":{"type":"daily","forecast":[{"temperature":48}]}})");
  TEST_ASSERT_TRUE(got.valid);
  TEST_ASSERT_FALSE(got.has_low);
  // An entity that cannot forecast: the refusal must not drop the session or reach the call-result callback.
  Rig q;
  int results = 0;
  q.s.set_forecast("weather.home");
  q.s.on_call_result([&](uint32_t, bool, const std::string&, const std::string&) { results++; });
  go_live(q);
  q.msg(R"({"id":2,"type":"result","success":false,"error":{"code":"not_supported","message":"no"}})");
  TEST_ASSERT_EQUAL(SessionState::Live, q.s.state());
  TEST_ASSERT_EQUAL(0, results);
  TEST_ASSERT_FALSE(q.s.forecast().valid);
}

void test_forecast_resubscribes_after_a_reconnect_and_keeps_the_last_value() {
  Rig r;
  r.s.set_forecast("weather.home");
  go_live(r);
  r.msg(R"({"id":2,"type":"event","event":{"type":"daily","forecast":[{"temperature":50,"templow":30}]}})");
  const uint32_t seq = r.s.forecast().seq;
  r.s.restart();
  r.s.tick();
  r.msg(kAuthReq);
  r.msg(kAuthOk);
  r.msg(R"({"id":1,"type":"result","success":true,"result":null})");
  r.msg(kSnap);
  TEST_ASSERT_TRUE(r.s.forecast().valid);   // shown while reconnecting
  TEST_ASSERT_EQUAL(seq, r.s.forecast().seq);
  TEST_ASSERT_EQUAL_STRING(R"({"id":2,"type":"weather/subscribe_forecast","forecast_type":"daily","entity_id":"weather.home"})", r.last().c_str());
  r.msg(R"({"id":2,"type":"event","event":{"type":"daily","forecast":[{"temperature":55,"templow":33}]}})");
  TEST_ASSERT_EQUAL(55, r.s.forecast().high);
  TEST_ASSERT_TRUE(r.s.forecast().seq != seq);
}

void test_no_forecast_entity_sends_nothing_extra() {
  Rig r;
  go_live(r);
  TEST_ASSERT_EQUAL_STRING(R"({"id":1,"type":"subscribe_entities","entity_ids":["light.a","light.b"]})", r.last().c_str());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_happy_path_sends_auth_then_subscribe_and_goes_live);
  RUN_TEST(test_begin_refuses_nothing_to_subscribe_or_no_token);
  RUN_TEST(test_token_with_quotes_is_escaped);
  RUN_TEST(test_waits_for_wifi_without_counting_attempts);
  RUN_TEST(test_backoff_doubles_to_the_cap);
  RUN_TEST(test_backoff_resets_once_live);
  RUN_TEST(test_failure_during_auth_does_not_reset_the_backoff);
  RUN_TEST(test_jitter_stays_within_bounds);
  RUN_TEST(test_wifi_lost_while_live_keeps_the_data_and_reconnects_at_once);
  RUN_TEST(test_reconnect_replaces_the_store_so_deleted_entities_go);
  RUN_TEST(test_later_events_do_not_clear_the_store);
  RUN_TEST(test_auth_invalid_stops_retrying_until_a_new_token);
  RUN_TEST(test_auth_and_subscribe_timeouts);
  RUN_TEST(test_subscribe_rejected);
  RUN_TEST(test_results_for_other_requests_are_ignored);
  RUN_TEST(test_keepalive_pings_when_quiet_and_dies_without_a_pong);
  RUN_TEST(test_a_pong_or_any_traffic_keeps_the_link_alive);
  RUN_TEST(test_garbage_and_stray_messages_are_ignored);
  RUN_TEST(test_stop_closes_and_stays_quiet);
  RUN_TEST(test_restart_reconnects_at_once_and_resets_backoff);
  RUN_TEST(test_clock_wraparound);
  RUN_TEST(test_state_callbacks_report_each_transition_once);
  RUN_TEST(test_call_service_message_and_ids);
  RUN_TEST(test_call_service_refused_when_it_cannot_be_sent);
  RUN_TEST(test_call_results_are_reported);
  RUN_TEST(test_forecast_is_subscribed_once_live_and_read);
  RUN_TEST(test_forecast_without_low_and_refused_subscription);
  RUN_TEST(test_forecast_resubscribes_after_a_reconnect_and_keeps_the_last_value);
  RUN_TEST(test_no_forecast_entity_sends_nothing_extra);
  return UNITY_END();
}
