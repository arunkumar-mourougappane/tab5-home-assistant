// The device configuration store: round trips, interrupted saves, newer firmware, and that it stays apart from the profile.
#include <unity.h>

#include <map>

#include "device_config.h"
#include "profile_store.h"

using namespace hacore;

void setUp() {}
void tearDown() {}

struct Mem : Storage {
  std::map<std::string, std::string> files;
  enum Fault { None, TruncateAndFail, SilentFlip, Refuse } fault = None;
  size_t keep = 20;
  bool read(const char* n, std::string& out) override {
    auto it = files.find(n);
    if (it == files.end()) return false;
    out = it->second;
    return true;
  }
  bool write(const char* n, const std::string& d) override {
    switch (fault) {
      case Refuse: return false;
      case TruncateAndFail: files[n] = d.substr(0, keep); return false;
      case SilentFlip: files[n] = d; files[n][d.size() - 3] ^= 0x10; return true;
      default: files[n] = d; return true;
    }
  }  bool remove(const char* n) override { files.erase(n); return true; }
};

static DeviceConfig make(const char* ssid = "Home-WiFi") {
  DeviceConfig c;
  c.wifi_ssid = ssid;
  c.wifi_pass = "correct horse";
  c.ha_url = "http://homeassistant.local:8123";
  c.ha_token = "eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9.placeholder.not-a-real-token";
  return c;
}

static void same(const DeviceConfig& a, const DeviceConfig& b) {
  TEST_ASSERT_EQUAL_STRING(a.wifi_ssid.c_str(), b.wifi_ssid.c_str());
  TEST_ASSERT_EQUAL_STRING(a.wifi_pass.c_str(), b.wifi_pass.c_str());
  TEST_ASSERT_EQUAL_STRING(a.ha_url.c_str(), b.ha_url.c_str());
  TEST_ASSERT_EQUAL_STRING(a.ha_token.c_str(), b.ha_token.c_str());
}

// A frame as the store writes it, for tests that plant files by hand.
static std::string frame(const std::string& json, unsigned gen) {
  char head[64];
  snprintf(head, sizeof head, "%u %u %08x\n", gen, (unsigned)json.size(), (unsigned)crc32(json));
  return std::string("GTCFG1 ") + head + json;
}

void test_nothing_saved_is_missing() {
  Mem m;
  DeviceConfig c;
  TEST_ASSERT_EQUAL((int)LoadStatus::Missing, (int)config_load(m, c));
}

void test_a_config_round_trips_and_generations_count_up() {
  Mem m;
  StoreInfo info;
  TEST_ASSERT_TRUE(config_save(m, make(), &info));
  TEST_ASSERT_EQUAL_UINT32(1, info.generation);
  TEST_ASSERT_EQUAL_CHAR('a', info.slot);
  DeviceConfig second = make("Other-Net");
  TEST_ASSERT_TRUE(config_save(m, second, &info));
  TEST_ASSERT_EQUAL_UINT32(2, info.generation);
  TEST_ASSERT_EQUAL_CHAR('b', info.slot);
  DeviceConfig back;
  StoreInfo li;
  TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)config_load(m, back, &li));
  same(second, back);
  TEST_ASSERT_EQUAL_UINT32(2, li.generation);
}

void test_awkward_characters_and_an_open_network_survive() {
  Mem m;
  DeviceConfig c = make("Caf\xC3\xA9 \"Net\" \\ 5G");
  c.wifi_pass = "p\"a\\ss'word{}[]\n";
  TEST_ASSERT_TRUE(config_save(m, c));
  DeviceConfig back;
  TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)config_load(m, back));
  same(c, back);
  c.wifi_pass = "";   // open network
  TEST_ASSERT_TRUE(config_save(m, c));
  TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)config_load(m, back));
  TEST_ASSERT_EQUAL_STRING("", back.wifi_pass.c_str());
}

void test_complete_needs_a_network_a_usable_address_and_a_token() {
  TEST_ASSERT_TRUE(config_complete(make()));
  DeviceConfig c = make(); c.wifi_ssid = "";
  TEST_ASSERT_FALSE(config_complete(c));
  c = make(); c.ha_token = "";
  TEST_ASSERT_FALSE(config_complete(c));
  c = make(); c.ha_url = "https://ha.example.org";
  TEST_ASSERT_FALSE(config_complete(c));
  c = make(); c.ha_url = "";
  TEST_ASSERT_FALSE(config_complete(c));
  c = make(); c.wifi_pass = "";   // an open network is complete
  TEST_ASSERT_TRUE(config_complete(c));
}

void test_power_lost_at_any_point_of_a_save_keeps_the_previous_config() {
  const DeviceConfig old = make("Old-Net");
  for (size_t keep : {0u, 1u, 6u, 7u, 20u, 40u, 90u}) {
    Mem m;
    TEST_ASSERT_TRUE(config_save(m, old));
    m.fault = Mem::TruncateAndFail;
    m.keep = keep;
    TEST_ASSERT_FALSE(config_save(m, make("New-Net")));
    m.fault = Mem::None;
    DeviceConfig back;
    TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)config_load(m, back));
    same(old, back);
  }
}

void test_a_write_that_is_accepted_but_not_held_is_caught() {
  Mem m;
  const DeviceConfig old = make("Old-Net");
  TEST_ASSERT_TRUE(config_save(m, old));
  m.fault = Mem::SilentFlip;
  TEST_ASSERT_FALSE(config_save(m, make("New-Net")));
  m.fault = Mem::None;
  DeviceConfig back;
  TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)config_load(m, back));
  same(old, back);
}

void test_a_refused_write_changes_nothing() {
  Mem m;
  TEST_ASSERT_TRUE(config_save(m, make("Old-Net")));
  const auto before = m.files;
  m.fault = Mem::Refuse;
  TEST_ASSERT_FALSE(config_save(m, make("New-Net")));
  TEST_ASSERT_TRUE(before == m.files);
}

void test_both_slots_damaged_is_corrupt() {
  Mem m;
  m.files["config.a"] = "GTCFG1 garbage";
  m.files["config.b"] = "not even a header";
  DeviceConfig c;
  TEST_ASSERT_EQUAL((int)LoadStatus::Corrupt, (int)config_load(m, c));
}

void test_a_config_from_newer_firmware_is_used_never_overwritten() {
  Mem m;
  m.files["config.a"] = frame("{\"v\":2,\"wifi\":{\"ssid\":\"x\"},\"ha\":{\"url\":\"u\",\"token\":\"t\"},\"future\":true}", 7);
  DeviceConfig c;
  TEST_ASSERT_EQUAL((int)LoadStatus::TooNew, (int)config_load(m, c));
  const auto before = m.files;
  TEST_ASSERT_FALSE(config_save(m, make()));
  TEST_ASSERT_TRUE(before == m.files);
}

void test_a_valid_frame_with_the_wrong_shape_is_corrupt() {
  Mem m;
  m.files["config.a"] = frame("{\"v\":1,\"wifi\":{\"ssid\":5}}", 1);
  DeviceConfig c;
  TEST_ASSERT_EQUAL((int)LoadStatus::Corrupt, (int)config_load(m, c));
}

void test_the_config_and_the_profile_use_different_files() {
  Mem m;
  TEST_ASSERT_TRUE(config_save(m, make()));
  TEST_ASSERT_TRUE(m.files.count("config.a") == 1);
  TEST_ASSERT_TRUE(m.files.count("profile.a") == 0);
  Profile p;
  p.panel.name = "Hallway panel";
  TEST_ASSERT_TRUE(profile_save(m, p));
  DeviceConfig back;
  TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)config_load(m, back));
  same(make(), back);
}

void test_the_token_never_appears_outside_the_config_files() {
  Mem m;
  TEST_ASSERT_TRUE(config_save(m, make()));
  Profile p;
  TEST_ASSERT_TRUE(profile_save(m, p));
  const std::string token = make().ha_token;
  for (const auto& f : m.files)
    if (f.first.rfind("config.", 0) != 0) TEST_ASSERT_TRUE(f.second.find(token) == std::string::npos);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_nothing_saved_is_missing);
  RUN_TEST(test_a_config_round_trips_and_generations_count_up);
  RUN_TEST(test_awkward_characters_and_an_open_network_survive);
  RUN_TEST(test_complete_needs_a_network_a_usable_address_and_a_token);
  RUN_TEST(test_power_lost_at_any_point_of_a_save_keeps_the_previous_config);
  RUN_TEST(test_a_write_that_is_accepted_but_not_held_is_caught);
  RUN_TEST(test_a_refused_write_changes_nothing);
  RUN_TEST(test_both_slots_damaged_is_corrupt);
  RUN_TEST(test_a_config_from_newer_firmware_is_used_never_overwritten);
  RUN_TEST(test_a_valid_frame_with_the_wrong_shape_is_corrupt);
  RUN_TEST(test_the_config_and_the_profile_use_different_files);
  RUN_TEST(test_the_token_never_appears_outside_the_config_files);
  return UNITY_END();
}
