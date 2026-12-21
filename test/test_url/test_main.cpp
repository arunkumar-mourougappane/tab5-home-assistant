#include <unity.h>

#include "url.h"

using namespace hacore;

void setUp() {}
void tearDown() {}

static HaUrl ok(const char* s) {
  HaUrl u;
  TEST_ASSERT_TRUE_MESSAGE(parse_ha_url(s, u), s);
  return u;
}
static void bad(const char* s) {
  HaUrl u;
  TEST_ASSERT_FALSE_MESSAGE(parse_ha_url(s, u), s);
}

void test_common_forms() {
  HaUrl u = ok("http://192.168.1.10:8123/");
  TEST_ASSERT_EQUAL_STRING("192.168.1.10", u.host.c_str());
  TEST_ASSERT_EQUAL(8123, u.port);
  TEST_ASSERT_FALSE(u.tls);
  TEST_ASSERT_EQUAL_STRING("homeassistant.local", ok("homeassistant.local").host.c_str());
  TEST_ASSERT_EQUAL(8123, ok("homeassistant.local").port);
  TEST_ASSERT_EQUAL(8124, ok("http://ha:8124").port);
  TEST_ASSERT_EQUAL_STRING("ha", ok("ha:9000").host.c_str());
}

void test_tls_defaults() {
  HaUrl u = ok("https://ha.example.org");
  TEST_ASSERT_TRUE(u.tls);
  TEST_ASSERT_EQUAL(443, u.port);
  TEST_ASSERT_EQUAL(8443, ok("https://ha.example.org:8443/").port);
  TEST_ASSERT_TRUE(ok("wss://ha").tls);
  TEST_ASSERT_FALSE(ok("ws://ha").tls);
}

void test_path_query_and_whitespace_are_ignored() {
  TEST_ASSERT_EQUAL_STRING("ha", ok("  http://ha:8123/lovelace/0?x=1#y \n").host.c_str());
  TEST_ASSERT_EQUAL(8123, ok("http://ha:8123/api/websocket").port);
}

void test_scheme_case() {
  TEST_ASSERT_TRUE(ok("HTTPS://ha").tls);
}

void test_ipv6() {
  HaUrl u = ok("http://[fd00::1]:8123/");
  TEST_ASSERT_EQUAL_STRING("fd00::1", u.host.c_str());
  TEST_ASSERT_EQUAL(8123, u.port);
  TEST_ASSERT_EQUAL(8123, ok("[fd00::1]").port);
  TEST_ASSERT_EQUAL(9, ok("[::1]:9").port);
}

void test_rejects() {
  bad("");
  bad("   ");
  bad("http://");
  bad("http:///path");
  bad("ftp://ha");
  bad("ha:");
  bad("ha:0");
  bad("ha:65536");
  bad("ha:80a");
  bad("ha:-1");
  bad("user@ha");
  bad("my host");
  bad("[::1");
  bad("[::1]x");
  bad("[::1]:");
  bad(":8123");
}

void test_port_boundaries() {
  TEST_ASSERT_EQUAL(1, ok("ha:1").port);
  TEST_ASSERT_EQUAL(65535, ok("ha:65535").port);
}

void test_failure_leaves_the_output_alone() {
  HaUrl u;
  u.host = "keep";
  u.port = 7;
  TEST_ASSERT_FALSE(parse_ha_url("ha:0", u));
  TEST_ASSERT_EQUAL_STRING("keep", u.host.c_str());
  TEST_ASSERT_EQUAL(7, u.port);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_common_forms);
  RUN_TEST(test_tls_defaults);
  RUN_TEST(test_path_query_and_whitespace_are_ignored);
  RUN_TEST(test_scheme_case);
  RUN_TEST(test_ipv6);
  RUN_TEST(test_rejects);
  RUN_TEST(test_port_boundaries);
  RUN_TEST(test_failure_leaves_the_output_alone);
  return UNITY_END();
}
