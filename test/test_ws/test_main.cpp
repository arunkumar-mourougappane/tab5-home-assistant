// WebSocket framing: decode every way the bytes can arrive, reject bad frames, encode masked client frames.
#include <unity.h>

#include <string>
#include <vector>

#include "wsframe.h"

using namespace hacore;
using Bytes = std::vector<uint8_t>;

void setUp() {}
void tearDown() {}

struct Rec : WsSink {
  std::vector<std::string> texts;
  std::vector<std::string> pings;
  std::vector<int> closes;
  void on_text(const char* d, size_t n) override { TEST_ASSERT_EQUAL('\0', d[n]); texts.emplace_back(d, n); }
  void on_ping(const uint8_t* d, size_t n) override { pings.emplace_back((const char*)d, n); }
  void on_close(uint16_t c) override { closes.push_back(c); }
};

// A server frame (unmasked).
static Bytes frame(uint8_t op, const std::string& payload, bool fin = true) {
  Bytes b{(uint8_t)((fin ? 0x80 : 0) | op)};
  const size_t n = payload.size();
  if (n < 126) b.push_back((uint8_t)n);
  else if (n <= 0xFFFF) { b.push_back(126); b.push_back(n >> 8); b.push_back(n & 0xFF); }
  else { b.push_back(127); for (int i = 7; i >= 0; i--) b.push_back((uint64_t)n >> (8 * i)); }
  b.insert(b.end(), payload.begin(), payload.end());
  return b;
}

static WsStatus feed_all(WsDecoder& d, const Bytes& b, Rec& r, size_t chunk) {
  WsStatus s = WsStatus::Ok;
  for (size_t i = 0; i < b.size() && s == WsStatus::Ok; i += chunk) s = d.feed(b.data() + i, std::min(chunk, b.size() - i), r);
  return s;
}

void test_small_text_any_split() {
  const Bytes b = frame(1, "hello");
  for (size_t chunk = 1; chunk <= b.size(); chunk++) {
    WsDecoder d; Rec r;
    TEST_ASSERT_EQUAL(WsStatus::Ok, feed_all(d, b, r, chunk));
    TEST_ASSERT_EQUAL(1, (int)r.texts.size());
    TEST_ASSERT_EQUAL_STRING("hello", r.texts[0].c_str());
  }
}

void test_extended_lengths() {
  for (size_t n : {125u, 126u, 127u, 65535u, 65536u, 120000u}) {
    const std::string s(n, 'x');
    const Bytes b = frame(1, s);
    WsDecoder d; Rec r;
    TEST_ASSERT_EQUAL(WsStatus::Ok, feed_all(d, b, r, 1460));   // a TCP segment at a time
    TEST_ASSERT_EQUAL(1, (int)r.texts.size());
    TEST_ASSERT_EQUAL(n, r.texts[0].size());
  }
}

void test_big_frame_byte_at_a_time() {
  const std::string s(70000, 'y');
  WsDecoder d; Rec r;
  TEST_ASSERT_EQUAL(WsStatus::Ok, feed_all(d, frame(1, s), r, 1));
  TEST_ASSERT_EQUAL(70000, (int)r.texts[0].size());
}

void test_two_messages_in_one_read() {
  Bytes b = frame(1, "one");
  const Bytes c = frame(1, "two");
  b.insert(b.end(), c.begin(), c.end());
  WsDecoder d; Rec r;
  TEST_ASSERT_EQUAL(WsStatus::Ok, feed_all(d, b, r, b.size()));
  TEST_ASSERT_EQUAL(2, (int)r.texts.size());
  TEST_ASSERT_EQUAL_STRING("two", r.texts[1].c_str());
}

void test_empty_text_frame() {
  WsDecoder d; Rec r;
  TEST_ASSERT_EQUAL(WsStatus::Ok, feed_all(d, frame(1, ""), r, 1));
  TEST_ASSERT_EQUAL(1, (int)r.texts.size());
  TEST_ASSERT_EQUAL(0, (int)r.texts[0].size());
}

void test_fragmented_message_with_interleaved_ping() {
  Bytes b = frame(1, "abc", false);
  for (const Bytes& x : {frame(9, "p"), frame(0, "def", false), frame(0, "ghi", true)}) b.insert(b.end(), x.begin(), x.end());
  for (size_t chunk : {1u, 3u, 100u}) {
    WsDecoder d; Rec r;
    TEST_ASSERT_EQUAL(WsStatus::Ok, feed_all(d, b, r, chunk));
    TEST_ASSERT_EQUAL(1, (int)r.texts.size());
    TEST_ASSERT_EQUAL_STRING("abcdefghi", r.texts[0].c_str());
    TEST_ASSERT_EQUAL(1, (int)r.pings.size());
    TEST_ASSERT_EQUAL_STRING("p", r.pings[0].c_str());
  }
}

void test_close_with_and_without_code() {
  WsDecoder d; Rec r;
  TEST_ASSERT_EQUAL(WsStatus::Ok, feed_all(d, frame(8, std::string("\x03\xE8", 2) + "bye"), r, 2));
  TEST_ASSERT_EQUAL(WsStatus::Ok, feed_all(d, frame(8, ""), r, 1));
  TEST_ASSERT_EQUAL(2, (int)r.closes.size());
  TEST_ASSERT_EQUAL(1000, r.closes[0]);
  TEST_ASSERT_EQUAL(1005, r.closes[1]);
}

void test_binary_is_skipped_and_does_not_disturb_text() {
  Bytes b = frame(1, "ab", false);
  for (const Bytes& x : {frame(2, "BINARY"), frame(0, "cd", true), frame(2, std::string(300, 'z')), frame(1, "next")}) b.insert(b.end(), x.begin(), x.end());
  WsDecoder d; Rec r;
  TEST_ASSERT_EQUAL(WsStatus::Ok, feed_all(d, b, r, 7));
  TEST_ASSERT_EQUAL(2, (int)r.texts.size());
  TEST_ASSERT_EQUAL_STRING("abcd", r.texts[0].c_str());
  TEST_ASSERT_EQUAL_STRING("next", r.texts[1].c_str());
}

void test_protocol_errors() {
  Rec r;
  { WsDecoder d; Bytes m = frame(1, "x"); m[1] |= 0x80; TEST_ASSERT_EQUAL(WsStatus::Protocol, d.feed(m.data(), m.size(), r)); }   // masked server frame
  { WsDecoder d; Bytes m = frame(1, "x"); m[0] |= 0x40; TEST_ASSERT_EQUAL(WsStatus::Protocol, d.feed(m.data(), m.size(), r)); }   // RSV1 (compression)
  { WsDecoder d; Bytes m = frame(0, "x"); TEST_ASSERT_EQUAL(WsStatus::Protocol, d.feed(m.data(), m.size(), r)); }                // continuation with nothing to continue
  { WsDecoder d; Bytes m = frame(1, "a", false), n = frame(1, "b"); m.insert(m.end(), n.begin(), n.end()); TEST_ASSERT_EQUAL(WsStatus::Protocol, d.feed(m.data(), m.size(), r)); }  // new message mid-message
  { WsDecoder d; Bytes m = frame(9, "p", false); TEST_ASSERT_EQUAL(WsStatus::Protocol, d.feed(m.data(), m.size(), r)); }          // fragmented ping
  { WsDecoder d; Bytes m = frame(9, std::string(126, 'p')); TEST_ASSERT_EQUAL(WsStatus::Protocol, d.feed(m.data(), m.size(), r)); }  // long ping
  { WsDecoder d; Bytes m = frame(3, "x"); TEST_ASSERT_EQUAL(WsStatus::Protocol, d.feed(m.data(), m.size(), r)); }                // reserved opcode
}

void test_failed_decoder_stays_failed_until_reset() {
  WsDecoder d; Rec r;
  Bytes bad = frame(3, "x"), ok = frame(1, "fine");
  TEST_ASSERT_EQUAL(WsStatus::Protocol, d.feed(bad.data(), bad.size(), r));
  TEST_ASSERT_EQUAL(WsStatus::Protocol, d.feed(ok.data(), ok.size(), r));
  TEST_ASSERT_EQUAL(0, (int)r.texts.size());
  d.reset();
  TEST_ASSERT_EQUAL(WsStatus::Ok, d.feed(ok.data(), ok.size(), r));
  TEST_ASSERT_EQUAL(1, (int)r.texts.size());
}

void test_message_limit() {
  Rec r;
  { WsDecoder d(100); Bytes m = frame(1, std::string(101, 'x')); TEST_ASSERT_EQUAL(WsStatus::TooBig, d.feed(m.data(), m.size(), r)); }
  { WsDecoder d(100); Bytes m = frame(1, std::string(100, 'x')); TEST_ASSERT_EQUAL(WsStatus::Ok, d.feed(m.data(), m.size(), r)); }
  // The limit is on the assembled message, not on each frame.
  { WsDecoder d(100); Bytes m = frame(1, std::string(60, 'x'), false), n = frame(0, std::string(60, 'y')); m.insert(m.end(), n.begin(), n.end());
    TEST_ASSERT_EQUAL(WsStatus::TooBig, d.feed(m.data(), m.size(), r)); }
  // A 64-bit length that would overflow a size_t on a 32-bit target is rejected up front, with no allocation.
  { WsDecoder d(1000); const uint8_t h[] = {0x81, 127, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}; TEST_ASSERT_EQUAL(WsStatus::TooBig, d.feed(h, sizeof h, r)); }
}

void test_memory_is_released_after_a_big_message() {
  WsDecoder d; Rec r;
  TEST_ASSERT_EQUAL(WsStatus::Ok, feed_all(d, frame(1, std::string(100000, 'q')), r, 4096));
  TEST_ASSERT_EQUAL(0, (int)d.pending());
}

void test_encode_masks_and_round_trips() {
  const uint8_t mask[4] = {0x12, 0x34, 0x56, 0x78};
  for (size_t n : {0u, 5u, 125u, 126u, 300u, 70000u}) {
    std::string s(n, '\0');
    for (size_t i = 0; i < n; i++) s[i] = (char)('a' + i % 26);
    Bytes out;
    ws_encode(1, (const uint8_t*)s.data(), n, mask, out);
    TEST_ASSERT_EQUAL(0x81, out[0]);
    TEST_ASSERT_TRUE(out[1] & 0x80);                       // masked
    size_t at = 2, len = out[1] & 0x7F;
    if (len == 126) { len = (out[2] << 8) | out[3]; at = 4; }
    else if (len == 127) { len = 0; for (int i = 0; i < 8; i++) len = (len << 8) | out[2 + i]; at = 10; }
    TEST_ASSERT_EQUAL(n, len);
    TEST_ASSERT_EQUAL_MEMORY(mask, &out[at], 4);
    std::string back;
    for (size_t i = 0; i < n; i++) back.push_back((char)(out[at + 4 + i] ^ mask[i & 3]));
    TEST_ASSERT_TRUE(back == s);
    TEST_ASSERT_EQUAL(at + 4 + n, out.size());
  }
}

void test_encode_pong_echoes_ping_payload() {
  const uint8_t mask[4] = {1, 2, 3, 4};
  Bytes out;
  ws_encode(10, (const uint8_t*)"hi", 2, mask, out);
  TEST_ASSERT_EQUAL(0x8A, out[0]);
  TEST_ASSERT_EQUAL(0x82, out[1]);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_small_text_any_split);
  RUN_TEST(test_extended_lengths);
  RUN_TEST(test_big_frame_byte_at_a_time);
  RUN_TEST(test_two_messages_in_one_read);
  RUN_TEST(test_empty_text_frame);
  RUN_TEST(test_fragmented_message_with_interleaved_ping);
  RUN_TEST(test_close_with_and_without_code);
  RUN_TEST(test_binary_is_skipped_and_does_not_disturb_text);
  RUN_TEST(test_protocol_errors);
  RUN_TEST(test_failed_decoder_stays_failed_until_reset);
  RUN_TEST(test_message_limit);
  RUN_TEST(test_memory_is_released_after_a_big_message);
  RUN_TEST(test_encode_masks_and_round_trips);
  RUN_TEST(test_encode_pong_echoes_ping_payload);
  return UNITY_END();
}
