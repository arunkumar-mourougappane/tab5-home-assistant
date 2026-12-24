// Profile storage: round trips, and what each kind of interrupted or damaged write leaves behind.
#include <unity.h>

#include <map>

#include "profile_store.h"

using namespace hacore;

void setUp() {}
void tearDown() {}

// Files in memory, with ways to fail.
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
      case TruncateAndFail: files[n] = d.substr(0, keep); return false;   // power lost part-way
      case SilentFlip: files[n] = d; files[n][d.size() - 3] ^= 0x10; return true;   // accepted, not held
      default: files[n] = d; return true;
    }
  }  bool remove(const char* n) override { files.erase(n); return true; }
};

static Profile make(const char* panel_name, int n) {
  Profile p;
  p.panel.name = panel_name;
  p.ha_url = "http://ha.local:8123/";
  p.rooms.push_back({"r1", "Kitchen", "sink"});
  for (int i = 0; i < n; i++) {
    ProfileEntity e;
    e.id = "light.l" + std::to_string(i);
    e.room = "r1";
    e.name = "Light " + std::to_string(i);
    e.kind = Kind::Light;
    p.entities.push_back(e);
  }
  return p;
}

void test_crc32_matches_the_standard_check_value() { TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, crc32("123456789")); }

void test_empty_storage_is_missing() {
  Mem m;
  Profile p;
  TEST_ASSERT_EQUAL((int)LoadStatus::Missing, (int)profile_load(m, p));
}

void test_save_then_load() {
  Mem m;
  StoreInfo si;
  TEST_ASSERT_TRUE(profile_save(m, make("One", 3), &si));
  TEST_ASSERT_EQUAL(1, si.generation);
  TEST_ASSERT_EQUAL('a', si.slot);
  Profile p;
  StoreInfo li;
  TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)profile_load(m, p, &li));
  TEST_ASSERT_EQUAL_STRING("One", p.panel.name.c_str());
  TEST_ASSERT_EQUAL(3, (int)p.entities.size());
  TEST_ASSERT_EQUAL(1, li.generation);
}

void test_saves_alternate_slots_and_load_takes_the_newest() {
  Mem m;
  StoreInfo si;
  TEST_ASSERT_TRUE(profile_save(m, make("One", 1), &si));
  TEST_ASSERT_TRUE(profile_save(m, make("Two", 1), &si));
  TEST_ASSERT_EQUAL('b', si.slot);
  TEST_ASSERT_EQUAL(2, si.generation);
  TEST_ASSERT_TRUE(profile_save(m, make("Three", 1), &si));
  TEST_ASSERT_EQUAL('a', si.slot);
  TEST_ASSERT_EQUAL(3, si.generation);
  Profile p;
  TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)profile_load(m, p));
  TEST_ASSERT_EQUAL_STRING("Three", p.panel.name.c_str());
}

void test_power_loss_part_way_through_a_save_keeps_the_previous_profile() {
  Mem m;
  TEST_ASSERT_TRUE(profile_save(m, make("Old", 5)));
  for (size_t keep : {0u, 5u, 20u, 60u, 200u}) {
    m.fault = Mem::TruncateAndFail;
    m.keep = keep;
    TEST_ASSERT_FALSE(profile_save(m, make("New", 5)));
    m.fault = Mem::None;
    Profile p;
    TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)profile_load(m, p));
    TEST_ASSERT_EQUAL_STRING("Old", p.panel.name.c_str());
  }
  // And the next good save still works and wins.
  TEST_ASSERT_TRUE(profile_save(m, make("New", 5)));
  Profile p;
  TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)profile_load(m, p));
  TEST_ASSERT_EQUAL_STRING("New", p.panel.name.c_str());
}

void test_a_write_that_is_accepted_but_not_held_is_caught() {
  Mem m;
  TEST_ASSERT_TRUE(profile_save(m, make("Old", 5)));
  m.fault = Mem::SilentFlip;
  TEST_ASSERT_FALSE(profile_save(m, make("New", 5)));
  m.fault = Mem::None;
  Profile p;
  TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)profile_load(m, p));
  TEST_ASSERT_EQUAL_STRING("Old", p.panel.name.c_str());
}

void test_a_refused_write_leaves_everything_alone() {
  Mem m;
  TEST_ASSERT_TRUE(profile_save(m, make("Old", 2)));
  m.fault = Mem::Refuse;
  TEST_ASSERT_FALSE(profile_save(m, make("New", 2)));
  m.fault = Mem::None;
  Profile p;
  TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)profile_load(m, p));
  TEST_ASSERT_EQUAL_STRING("Old", p.panel.name.c_str());
}

void test_a_damaged_newest_slot_falls_back_to_the_older() {
  Mem m;
  TEST_ASSERT_TRUE(profile_save(m, make("Old", 2)));
  TEST_ASSERT_TRUE(profile_save(m, make("New", 2)));   // slot b
  m.files["profile.b"][m.files["profile.b"].size() - 5] ^= 0x01;
  Profile p;
  StoreInfo li;
  TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)profile_load(m, p, &li));
  TEST_ASSERT_EQUAL_STRING("Old", p.panel.name.c_str());
  TEST_ASSERT_EQUAL('a', li.slot);
  // Saving after that overwrites the damaged slot with a generation above the survivor.
  StoreInfo si;
  TEST_ASSERT_TRUE(profile_save(m, make("Newer", 2), &si));
  TEST_ASSERT_EQUAL('b', si.slot);
  TEST_ASSERT_EQUAL(2, si.generation);
}

void test_both_slots_damaged_is_corrupt_not_missing() {
  Mem m;
  TEST_ASSERT_TRUE(profile_save(m, make("A", 1)));
  TEST_ASSERT_TRUE(profile_save(m, make("B", 1)));
  m.files["profile.a"] = "garbage";
  m.files["profile.b"] = "TAB5P1 9 999 deadbeef\n{}";
  Profile p;
  TEST_ASSERT_EQUAL((int)LoadStatus::Corrupt, (int)profile_load(m, p));
  TEST_ASSERT_TRUE(profile_save(m, make("Fresh", 1)));   // a corrupt store can be written over
  TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)profile_load(m, p));
  TEST_ASSERT_EQUAL_STRING("Fresh", p.panel.name.c_str());
}

void test_truncated_or_extended_file_is_not_trusted() {
  Mem m;
  TEST_ASSERT_TRUE(profile_save(m, make("One", 4)));
  std::string good = m.files["profile.a"];
  Profile p;
  m.files["profile.a"] = good + "x";
  TEST_ASSERT_EQUAL((int)LoadStatus::Corrupt, (int)profile_load(m, p));
  m.files["profile.a"] = good.substr(0, good.size() - 1);
  TEST_ASSERT_EQUAL((int)LoadStatus::Corrupt, (int)profile_load(m, p));
}

void test_a_profile_from_newer_firmware_is_never_overwritten() {
  Mem m;
  TEST_ASSERT_TRUE(profile_save(m, make("Mine", 1)));
  // A newer firmware wrote generation 2 with version 99.
  const std::string json = R"({"v":99,"panel":{"name":"Future"}})";
  char head[64];
  snprintf(head, sizeof head, "TAB5P1 2 %zu %08x\n", json.size(), crc32(json));
  m.files["profile.b"] = std::string(head) + json;
  Profile p;
  TEST_ASSERT_EQUAL((int)LoadStatus::TooNew, (int)profile_load(m, p));   // not the older copy
  TEST_ASSERT_FALSE(profile_save(m, make("Mine again", 1)));
  TEST_ASSERT_EQUAL_STRING(json.c_str(), m.files["profile.b"].substr(m.files["profile.b"].find('\n') + 1).c_str());
}

void test_generation_wraps() {
  Mem m;
  TEST_ASSERT_TRUE(profile_save(m, make("x", 1)));
  const std::string json = profile_serialize(make("Wrapped", 1));
  char head[64];
  snprintf(head, sizeof head, "TAB5P1 4294967295 %zu %08x\n", json.size(), crc32(json));
  m.files["profile.a"] = std::string(head) + json;   // generation 0xFFFFFFFF
  StoreInfo si;
  TEST_ASSERT_TRUE(profile_save(m, make("After", 1), &si));
  TEST_ASSERT_EQUAL(0, si.generation);               // wrapped past the maximum
  Profile p;
  TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)profile_load(m, p));
  TEST_ASSERT_EQUAL_STRING("After", p.panel.name.c_str());
}

void test_a_realistic_profile_round_trips() {
  Mem m;
  Profile in = make("Hall", 70);
  TEST_ASSERT_TRUE(profile_save(m, in));
  Profile out;
  TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)profile_load(m, out));
  TEST_ASSERT_EQUAL_STRING(profile_serialize(in).c_str(), profile_serialize(out).c_str());
  TEST_ASSERT_TRUE(m.files["profile.a"].size() > 4000);   // bigger than an NVS string would hold
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_crc32_matches_the_standard_check_value);
  RUN_TEST(test_empty_storage_is_missing);
  RUN_TEST(test_save_then_load);
  RUN_TEST(test_saves_alternate_slots_and_load_takes_the_newest);
  RUN_TEST(test_power_loss_part_way_through_a_save_keeps_the_previous_profile);
  RUN_TEST(test_a_write_that_is_accepted_but_not_held_is_caught);
  RUN_TEST(test_a_refused_write_leaves_everything_alone);
  RUN_TEST(test_a_damaged_newest_slot_falls_back_to_the_older);
  RUN_TEST(test_both_slots_damaged_is_corrupt_not_missing);
  RUN_TEST(test_truncated_or_extended_file_is_not_trusted);
  RUN_TEST(test_a_profile_from_newer_firmware_is_never_overwritten);
  RUN_TEST(test_generation_wraps);
  RUN_TEST(test_a_realistic_profile_round_trips);
  return UNITY_END();
}
