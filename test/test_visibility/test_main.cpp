// Manage devices on the panel: hiding and showing, the order, the saved copy, and a stale list.
#include <unity.h>

#include <map>

#include "profile_store.h"
#include "visibility.h"

using namespace hacore;

void setUp() {}
void tearDown() {}

struct Mem : Storage {
  std::map<std::string, std::string> files;
  int writes = 0;
  bool read(const char* n, std::string& out) override {
    auto it = files.find(n);
    if (it == files.end()) return false;
    out = it->second;
    return true;
  }
  bool write(const char* n, const std::string& d) override { files[n] = d; writes++; return true; }
  bool remove(const char* n) override { files.erase(n); return true; }
};

static Profile make() {
  Profile p;
  p.rooms = {{"den", "Den", "sofa"}, {"kitchen", "Kitchen", "kitchen"}};
  auto add = [&](const char* id, const char* room, const char* name, Kind k) { ProfileEntity e; e.id = id; e.room = room; e.name = name; e.kind = k; p.entities.push_back(e); };
  add("light.a", "den", "Lamp", Kind::Light);
  add("media.tv", "den", "TV", Kind::Media);
  add("light.b", "kitchen", "Counter", Kind::Light);
  add("light.c", "den", "Reading", Kind::Light);
  add("scene.x", "kitchen", "Dinner", Kind::Scene);
  return p;
}
static std::vector<std::string> ids(const std::vector<ProfileEntity>& v) { std::vector<std::string> o; for (const ProfileEntity& e : v) o.push_back(e.id); return o; }
static std::vector<std::string> ids(const std::vector<DeviceRow>& v) { std::vector<std::string> o; for (const DeviceRow& e : v) o.push_back(e.id); return o; }

void test_rows_are_grouped_by_room_in_the_profiles_order() {
  const std::vector<DeviceRow> r = device_rows(make());
  TEST_ASSERT_EQUAL(5, (int)r.size());
  TEST_ASSERT_EQUAL_STRING("light.a", r[0].id.c_str());
  TEST_ASSERT_EQUAL_STRING("media.tv", r[1].id.c_str());
  TEST_ASSERT_EQUAL_STRING("light.c", r[2].id.c_str());   // the den first, in the order it had
  TEST_ASSERT_EQUAL_STRING("Den", r[2].room_name.c_str());
  TEST_ASSERT_EQUAL_STRING("light.b", r[3].id.c_str());
  TEST_ASSERT_TRUE(r[3].shown);
}

void test_a_hidden_device_leaves_the_shown_list_and_keeps_its_row() {
  Profile p = make();
  const std::vector<std::string> before = ids(device_rows(p));
  TEST_ASSERT_TRUE(apply_visibility(p, {"media.tv"}));
  TEST_ASSERT_EQUAL(4, (int)p.entities.size());
  TEST_ASSERT_EQUAL(1, (int)p.off.size());
  TEST_ASSERT_EQUAL_STRING("media.tv", p.off[0].id.c_str());
  TEST_ASSERT_EQUAL_STRING("TV", p.off[0].name.c_str());   // it keeps what it needs to come back
  const std::vector<DeviceRow> after = device_rows(p);
  TEST_ASSERT_TRUE(before == ids(after));   // the same rows in the same places
  TEST_ASSERT_FALSE(after[1].shown);
}

void test_showing_it_again_puts_it_back_where_it_was() {
  Profile p = make();
  const std::vector<std::string> original = ids(p.entities);
  TEST_ASSERT_TRUE(apply_visibility(p, {"media.tv", "light.b", "scene.x"}));
  TEST_ASSERT_EQUAL(3, (int)p.off.size());
  TEST_ASSERT_TRUE(apply_visibility(p, {}));
  TEST_ASSERT_TRUE(original == ids(p.entities));
  TEST_ASSERT_EQUAL(0, (int)p.off.size());
}

void test_hiding_a_device_that_is_already_hidden_changes_nothing() {
  Profile p = make();
  TEST_ASSERT_TRUE(apply_visibility(p, {"light.a"}));
  const std::string once = profile_serialize(p);
  TEST_ASSERT_TRUE(apply_visibility(p, {"light.a"}));
  TEST_ASSERT_EQUAL_STRING(once.c_str(), profile_serialize(p).c_str());
}

void test_hiding_everything_is_refused_and_leaves_the_profile_alone() {
  Profile p = make();
  const std::string before = profile_serialize(p);
  TEST_ASSERT_FALSE(apply_visibility(p, {"light.a", "media.tv", "light.b", "light.c", "scene.x"}));
  TEST_ASSERT_EQUAL_STRING(before.c_str(), profile_serialize(p).c_str());
}

void test_ids_that_are_not_in_the_profile_are_ignored() {
  Profile p = make();
  TEST_ASSERT_TRUE(apply_visibility(p, {"light.nope"}));
  TEST_ASSERT_EQUAL(5, (int)p.entities.size());
  TEST_ASSERT_EQUAL(0, (int)p.off.size());
}

void test_the_hidden_list_survives_a_save_and_a_load() {
  Profile p = make();
  p.favourite_scenes = {"scene.x"};
  TEST_ASSERT_TRUE(apply_visibility(p, {"media.tv", "scene.x"}));
  Profile q;
  TEST_ASSERT_EQUAL((int)ParseResult::Ok, (int)profile_parse(profile_serialize(p).c_str(), q));
  TEST_ASSERT_EQUAL(3, (int)q.entities.size());
  TEST_ASSERT_EQUAL(2, (int)q.off.size());
  TEST_ASSERT_EQUAL_STRING("Dinner", q.off[1].name.c_str());
  TEST_ASSERT_TRUE(q.off[1].kind == Kind::Scene);
  TEST_ASSERT_EQUAL(1, (int)q.favourite_scenes.size());   // a favourite that is hidden for now is still a favourite
  TEST_ASSERT_TRUE(apply_visibility(q, {}));
  TEST_ASSERT_TRUE(ids(make().entities) == ids(q.entities));
}

void test_a_profile_with_nothing_hidden_has_no_off_field() {
  TEST_ASSERT_NULL(strstr(profile_serialize(make()).c_str(), "\"off\""));
}

void test_a_damaged_hidden_entry_is_dropped_on_load() {
  const char* json = R"({"v":1,"rooms":[{"id":"den","name":"Den","icon":"sofa"}],
    "entities":[{"id":"light.a","room":"den","kind":"light","name":"Lamp"}],
    "off":[{"id":"light.a","room":"den","kind":"light","name":"Same as a shown one"},
           {"id":"x.y","room":"den","kind":"toaster","name":"Unknown kind"},
           {"id":"","room":"den","kind":"light"},
           {"id":"light.z","room":"gone","kind":"light","name":"Room is gone","at":-4}]})";
  Profile p;
  TEST_ASSERT_EQUAL((int)ParseResult::Ok, (int)profile_parse(json, p));
  TEST_ASSERT_EQUAL(1, (int)p.off.size());
  TEST_ASSERT_EQUAL_STRING("light.z", p.off[0].id.c_str());
  TEST_ASSERT_EQUAL_STRING(kNoRoom, p.off[0].room.c_str());   // like a shown device whose room is missing
  TEST_ASSERT_EQUAL(0, p.off[0].at);
}

void test_saving_writes_the_next_generation_and_a_load_sees_it() {
  Mem m;
  Profile w = make();
  TEST_ASSERT_TRUE(profile_save(m, w));
  w.panel.brightness = 30;   // a setting changed in the same Settings session travels with it
  uint32_t g = 0;
  TEST_ASSERT_EQUAL((int)VisResult::Ok, (int)save_visibility(m, w, 1, {"light.a"}, &g));
  TEST_ASSERT_EQUAL(2, (int)g);
  TEST_ASSERT_EQUAL(1, (int)w.off.size());   // the working copy follows what was saved
  Profile q;
  StoreInfo info;
  TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)profile_load(m, q, &info));
  TEST_ASSERT_EQUAL(2, (int)info.generation);
  TEST_ASSERT_EQUAL(1, (int)q.off.size());
  TEST_ASSERT_EQUAL(30, q.panel.brightness);
}

void test_a_list_made_from_an_older_copy_is_refused_and_writes_nothing() {
  Mem m;
  Profile w = make();
  TEST_ASSERT_TRUE(profile_save(m, w));
  TEST_ASSERT_TRUE(profile_save(m, w));   // edited from a computer meanwhile: generation 2
  const int before = m.writes;
  TEST_ASSERT_EQUAL((int)VisResult::Stale, (int)save_visibility(m, w, 1, {"light.a"}));
  TEST_ASSERT_EQUAL(before, m.writes);
  TEST_ASSERT_EQUAL(0, (int)w.off.size());
}

void test_no_saved_profile_and_nothing_shown_are_reported() {
  Mem m;
  Profile w = make();
  TEST_ASSERT_EQUAL((int)VisResult::NoProfile, (int)save_visibility(m, w, 0, {"light.a"}));
  TEST_ASSERT_TRUE(profile_save(m, w));
  const int before = m.writes;
  TEST_ASSERT_EQUAL((int)VisResult::NothingShown, (int)save_visibility(m, w, 1, {"light.a", "media.tv", "light.b", "light.c", "scene.x"}));
  TEST_ASSERT_EQUAL(before, m.writes);
  TEST_ASSERT_EQUAL(5, (int)w.entities.size());
}

void test_no_change_writes_nothing() {
  Mem m;
  Profile w = make();
  TEST_ASSERT_TRUE(profile_save(m, w));
  const int before = m.writes;
  uint32_t g = 0;
  TEST_ASSERT_EQUAL((int)VisResult::Ok, (int)save_visibility(m, w, 1, {}, &g));
  TEST_ASSERT_EQUAL(before, m.writes);
  TEST_ASSERT_EQUAL(1, (int)g);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_rows_are_grouped_by_room_in_the_profiles_order);
  RUN_TEST(test_a_hidden_device_leaves_the_shown_list_and_keeps_its_row);
  RUN_TEST(test_showing_it_again_puts_it_back_where_it_was);
  RUN_TEST(test_hiding_a_device_that_is_already_hidden_changes_nothing);
  RUN_TEST(test_hiding_everything_is_refused_and_leaves_the_profile_alone);
  RUN_TEST(test_ids_that_are_not_in_the_profile_are_ignored);
  RUN_TEST(test_the_hidden_list_survives_a_save_and_a_load);
  RUN_TEST(test_a_profile_with_nothing_hidden_has_no_off_field);
  RUN_TEST(test_a_damaged_hidden_entry_is_dropped_on_load);
  RUN_TEST(test_saving_writes_the_next_generation_and_a_load_sees_it);
  RUN_TEST(test_a_list_made_from_an_older_copy_is_refused_and_writes_nothing);
  RUN_TEST(test_no_saved_profile_and_nothing_shown_are_reported);
  RUN_TEST(test_no_change_writes_nothing);
  return UNITY_END();
}
