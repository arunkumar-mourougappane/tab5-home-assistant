// Which of the Wi-Fi driver's allocations are moved to PSRAM (lib/hacore/src/hosted_alloc.h).
#include <unity.h>

#include "hosted_alloc.h"

using namespace hacore;

void setUp() {}
void tearDown() {}

// The driver's fallback asks for internal + DMA + 8-bit, 64-byte aligned. Stand-in values: only equality matters.
static const uint32_t kInternalDma = 0x0A0C;
void test_hosted_rx_buffer_goes_to_psram() {
  TEST_ASSERT_TRUE(hosted_rx_wants_psram(64, 6144, kInternalDma, kInternalDma));
  TEST_ASSERT_TRUE(hosted_rx_wants_psram(64, 18432, kInternalDma, kInternalDma));
  TEST_ASSERT_TRUE(hosted_rx_wants_psram(64, kHostedMinBytes, kInternalDma, kInternalDma));
}
void test_other_requests_stay_where_they_are() {
  TEST_ASSERT_FALSE(hosted_rx_wants_psram(64, kHostedMinBytes - 1, kInternalDma, kInternalDma));   // the small register buffer
  TEST_ASSERT_FALSE(hosted_rx_wants_psram(32, 6144, kInternalDma, kInternalDma));                  // another alignment: another driver
  TEST_ASSERT_FALSE(hosted_rx_wants_psram(64, 6144, kInternalDma | 0x1000, kInternalDma));         // other caps (already PSRAM, or more)
  TEST_ASSERT_FALSE(hosted_rx_wants_psram(64, 6144, 0x0A08, kInternalDma));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_hosted_rx_buffer_goes_to_psram);
  RUN_TEST(test_other_requests_stay_where_they_are);
  return UNITY_END();
}
