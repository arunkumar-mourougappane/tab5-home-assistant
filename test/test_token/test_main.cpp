// The shape check for a scanned token and the save that replaces only the token. Storage is in memory; the tokens are made up.
#include <unity.h>

#include <map>

#include "device_config.h"
#include "token.h"

using namespace hacore;

void setUp() {}
void tearDown() {}

struct Mem : Storage {
  std::map<std::string, std::string> files;
  bool refuse = false;
  bool read(const char* n, std::string& out) override {
    auto it = files.find(n);
    if (it == files.end()) return false;
    out = it->second;
    return true;
  }
  bool write(const char* n, const std::string& d) override {
    if (refuse) return false;
    files[n] = d;
    return true;
  }
  bool remove(const char* n) override { files.erase(n); return true; }
};

// A frame as the store writes it, for planting a file by hand.
static std::string frame(const std::string& json, unsigned gen) {
  char head[64];
  snprintf(head, sizeof head, "%u %u %08x\n", gen, (unsigned)json.size(), (unsigned)crc32(json));
  return std::string("GTCFG1 ") + head + json;
}

static const char* kTok = "eyJhbGciOiJIUzI1NiJ9.eyJpc3MiOiJhYmMxMjMifQ.c2lnbmF0dXJlLXRleHQtaGVyZS0xMjM0NTY3ODkw";

static DeviceConfig sample() {
  DeviceConfig c;
  c.wifi_ssid = "Net-A";
  c.wifi_pass = "pw-1";
  c.ha_url = "http://ha.test:8123";
  c.ha_token = "old.token.value";
  return c;
}

void test_a_token_has_three_base64url_parts() {
  TEST_ASSERT_TRUE(looks_like_token(kTok));
  TEST_ASSERT_TRUE(looks_like_token("eyJhbGciOiJIUzI1NiJ9.eyJ4IjoxfQ.a-b_c-d_e-f_g"));
}

void test_other_codes_are_turned_away() {
  TEST_ASSERT_FALSE_MESSAGE(looks_like_token(""), "empty");
  TEST_ASSERT_FALSE_MESSAGE(looks_like_token("http://homeassistant.local:8123/profile/security"), "a web address");
  TEST_ASSERT_FALSE_MESSAGE(looks_like_token("WIFI:T:WPA;S:Net-A;P:secret-pass-phrase;;"), "a Wi-Fi code");
  TEST_ASSERT_FALSE_MESSAGE(looks_like_token("abcdefghij.klmnopqrstu.vwxyzabcdefg"), "three parts but no JSON header");
  TEST_ASSERT_FALSE_MESSAGE(looks_like_token("eyJhbGciOiJIUzI1NiJ9.eyJ4IjoxfQ"), "two parts");
  TEST_ASSERT_FALSE_MESSAGE(looks_like_token("eyJhbGciOiJIUzI1NiJ9.eyJ4IjoxfQ.sig.extra"), "four parts");
  TEST_ASSERT_FALSE_MESSAGE(looks_like_token("eyJhbGciOiJIUzI1NiJ9..c2lnbmF0dXJl"), "an empty part");
  TEST_ASSERT_FALSE_MESSAGE(looks_like_token("eyJhbGciOiJIUzI1NiJ9.eyJ4IjoxfQ.c2lnbmF0dXJl."), "a trailing dot");
  TEST_ASSERT_FALSE_MESSAGE(looks_like_token("eyJhbGciOiJIUzI1NiJ9.eyJ4Ijox Q.c2lnbmF0dXJl"), "a space inside");
  TEST_ASSERT_FALSE_MESSAGE(looks_like_token("eyJhbGciOiJIUzI1NiJ9.eyJ4Ijox\nQ.c2lnbmF0dXJl"), "a line break inside");
  TEST_ASSERT_FALSE_MESSAGE(looks_like_token(std::string(3000, 'e')), "far too long");
}

void test_replacing_the_token_keeps_everything_else() {
  Mem m;
  TEST_ASSERT_TRUE(config_save(m, sample()));
  TEST_ASSERT_EQUAL(int(TokenSave::Ok), int(replace_token(m, kTok)));
  DeviceConfig c;
  TEST_ASSERT_EQUAL(int(LoadStatus::Ok), int(config_load(m, c)));
  TEST_ASSERT_EQUAL_STRING(kTok, c.ha_token.c_str());
  TEST_ASSERT_EQUAL_STRING("Net-A", c.wifi_ssid.c_str());
  TEST_ASSERT_EQUAL_STRING("pw-1", c.wifi_pass.c_str());
  TEST_ASSERT_EQUAL_STRING("http://ha.test:8123", c.ha_url.c_str());
}

void test_with_nothing_saved_there_is_nothing_to_put_it_in() {
  Mem m;
  TEST_ASSERT_EQUAL(int(TokenSave::NoConfig), int(replace_token(m, kTok)));
  TEST_ASSERT_TRUE_MESSAGE(m.files.empty(), "nothing is written for a panel that was never set up");
}

void test_a_failed_write_keeps_the_old_token() {
  Mem m;
  TEST_ASSERT_TRUE(config_save(m, sample()));
  m.refuse = true;
  TEST_ASSERT_EQUAL(int(TokenSave::SaveFailed), int(replace_token(m, kTok)));
  m.refuse = false;
  DeviceConfig c;
  TEST_ASSERT_EQUAL(int(LoadStatus::Ok), int(config_load(m, c)));
  TEST_ASSERT_EQUAL_STRING("old.token.value", c.ha_token.c_str());
}

void test_a_configuration_from_newer_firmware_is_left_alone() {
  Mem m;
  m.files["config.a"] = frame("{\"v\":2,\"wifi\":{\"ssid\":\"x\"},\"ha\":{\"url\":\"u\",\"token\":\"t\"}}", 7);
  const auto before = m.files;
  TEST_ASSERT_EQUAL(int(TokenSave::TooNew), int(replace_token(m, kTok)));
  TEST_ASSERT_TRUE(before == m.files);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_a_token_has_three_base64url_parts);
  RUN_TEST(test_other_codes_are_turned_away);
  RUN_TEST(test_replacing_the_token_keeps_everything_else);
  RUN_TEST(test_with_nothing_saved_there_is_nothing_to_put_it_in);
  RUN_TEST(test_a_failed_write_keeps_the_old_token);
  RUN_TEST(test_a_configuration_from_newer_firmware_is_left_alone);
  return UNITY_END();
}
