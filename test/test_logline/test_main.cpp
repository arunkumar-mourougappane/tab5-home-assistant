// The layout of a serial log line. Pure formatting: no device.
#include <unity.h>

#include <cstring>
#include <string>

#include "logline.h"

void setUp() {}
void tearDown() {}

static int fmt(char* buf, size_t cap, uint64_t ms, char lv, const char* tag, const char* f, ...) {
  va_list ap;
  va_start(ap, f);
  const int n = hacore::format_log_line(buf, cap, ms, lv, tag, f, ap);
  va_end(ap);
  return n;
}

static void test_layout() {
  char b[128];
  const int n = fmt(b, sizeof b, 12345, 'I', "live", "storage mounted=%d load=%d", 1, 0);
  TEST_ASSERT_EQUAL_STRING("[    12.345][I][live] storage mounted=1 load=0\n", b);
  TEST_ASSERT_EQUAL_INT((int)strlen(b), n);
}

static void test_milliseconds_are_padded() {
  char b[64];
  fmt(b, sizeof b, 3007, 'W', "boot", "x");
  TEST_ASSERT_EQUAL_STRING("[     3.007][W][boot] x\n", b);
}

static void test_wide_uptime_widens_not_wraps() {
  char b[64];
  fmt(b, sizeof b, 1234567890ULL, 'E', "t", "x");  // about 14 days
  TEST_ASSERT_EQUAL_STRING("[1234567.890][E][t] x\n", b);
}

static void test_return_value_is_the_length_needed() {
  char small[16];
  const std::string long_text(100, 'a');
  const int n = fmt(small, sizeof small, 0, 'I', "t", "%s", long_text.c_str());
  char big[256];
  const int m = fmt(big, sizeof big, 0, 'I', "t", "%s", long_text.c_str());
  TEST_ASSERT_EQUAL_INT(m, n);
  TEST_ASSERT_EQUAL_INT((int)strlen(big), m);
  TEST_ASSERT_TRUE(n >= (int)sizeof small);
}

static void test_cut_line_is_terminated_and_ends_the_line() {
  char b[24];
  fmt(b, sizeof b, 0, 'I', "t", "%s", "0123456789012345678901234567890");
  TEST_ASSERT_EQUAL_INT((int)sizeof b - 1, (int)strlen(b));
  TEST_ASSERT_EQUAL_CHAR('\n', b[sizeof b - 2]);
}

static void test_header_alone_overflows_a_tiny_buffer() {
  char b[8];
  const int n = fmt(b, sizeof b, 0, 'I', "tag", "hello");
  TEST_ASSERT_TRUE(n >= (int)sizeof b);
  TEST_ASSERT_EQUAL_INT((int)sizeof b - 1, (int)strlen(b));
}

static void test_percent_in_an_argument_is_not_a_format() {
  char b[64];
  fmt(b, sizeof b, 0, 'I', "t", "%s", "100%s done");
  TEST_ASSERT_NOT_NULL(strstr(b, "100%s done"));
}

static void test_entity_ids_are_redacted() {
  TEST_ASSERT_EQUAL_STRING("Provided temperature 69.0 is not valid. Accepted range is 45 to 80",
                           hacore::redact_entity_ids("Provided temperature 69.0 is not valid. Accepted range is 45 to 80").c_str());
  TEST_ASSERT_EQUAL_STRING("Entity climate.* does not support light.*.", hacore::redact_entity_ids("Entity climate.sensi_hall does not support light.desk_1.").c_str());
  TEST_ASSERT_EQUAL_STRING("xclimate.a stays", hacore::redact_entity_ids("xclimate.a stays").c_str());   // not at a word start
  TEST_ASSERT_EQUAL_STRING("climate. alone", hacore::redact_entity_ids("climate. alone").c_str());       // no object
  TEST_ASSERT_EQUAL_STRING("", hacore::redact_entity_ids("").c_str());
}

static void test_level_filter() {
  TEST_ASSERT_TRUE(hacore::log_enabled('E', 1));
  TEST_ASSERT_FALSE(hacore::log_enabled('W', 1));
  TEST_ASSERT_TRUE(hacore::log_enabled('W', 2));
  TEST_ASSERT_FALSE(hacore::log_enabled('I', 2));
  TEST_ASSERT_TRUE(hacore::log_enabled('I', 3));
  TEST_ASSERT_FALSE(hacore::log_enabled('E', 0));  // 0 is off: not even errors
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_layout);
  RUN_TEST(test_milliseconds_are_padded);
  RUN_TEST(test_wide_uptime_widens_not_wraps);
  RUN_TEST(test_return_value_is_the_length_needed);
  RUN_TEST(test_cut_line_is_terminated_and_ends_the_line);
  RUN_TEST(test_header_alone_overflows_a_tiny_buffer);
  RUN_TEST(test_percent_in_an_argument_is_not_a_format);
  RUN_TEST(test_level_filter);
  RUN_TEST(test_entity_ids_are_redacted);
  return UNITY_END();
}
