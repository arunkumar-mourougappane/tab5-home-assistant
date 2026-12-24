// Device list, commit and what an interrupted or refused save leaves behind. The registry and state fixtures are the ones in
// test_profile (synthetic ids and names); the Storage is in memory and fails the way flash can.
#include <unity.h>

#include <map>

#include "capabilities.h"
#include "commit.h"
#include "device_list.h"
#include "profile_store.h"
#include "registry.h"
#include "selection.h"

using namespace hacore;

void setUp() {}
void tearDown() {}

struct Mem : Storage {
  std::map<std::string, std::string> files;
  std::vector<std::string> written;
  enum Fault { None, TruncateAndFail, Refuse } fault = None;
  std::string refuse_prefix;   // with Refuse: only names starting with this (empty: every name)
  bool read(const char* n, std::string& out) override {
    auto it = files.find(n);
    if (it == files.end()) return false;
    out = it->second;
    return true;
  }
  bool write(const char* n, const std::string& d) override {
    written.push_back(n);
    if (fault == Refuse && std::string(n).rfind(refuse_prefix, 0) == 0) return false;
    if (fault == TruncateAndFail) { files[n] = d.substr(0, 20); return false; }
    files[n] = d;
    return true;
  }  std::string stuck;   // a file name that cannot be deleted
  bool remove(const char* n) override { if (stuck == n) return false; files.erase(n); return true; }
};


static const char* kAreas = R"([
 {"area_id":"kitchen","name":"Kitchen","icon":"mdi:silverware","floor_id":null,"aliases":[],"labels":[]},
 {"area_id":"den","name":"Den","icon":"mdi:sofa","floor_id":null,"aliases":[],"labels":[]},
 {"area_id":"unused","name":"Unused","icon":null}])";

static const char* kDevices = R"([
 {"id":"d_lamp","name":"Lamp","name_by_user":null,"area_id":"den","entry_type":null,"manufacturer":"Acme","model":"Colour lamp","disabled_by":null,
  "identifiers":[["hue","1"],["hue","2"]],"connections":[["mac","aa:bb"]]},
 {"id":"d_room","name":"Den room","name_by_user":"Den lights","area_id":"den","entry_type":"service","model":"Room","disabled_by":null},
 {"id":"d_plug","name":"Plug","area_id":null,"entry_type":null,"model":"Smart plug","disabled_by":null},
 {"id":"d_tv","name":"TV","area_id":"den","entry_type":null,"model":"Panel 4K","disabled_by":null},
 {"id":"d_tv2","name":"TV","area_id":null,"entry_type":null,"model":"Panel 4K","disabled_by":null},
 {"id":"d_off","name":"Old lamp","area_id":"kitchen","entry_type":null,"disabled_by":"user"},
 {"id":"d_stat","name":"Thermostat","area_id":null,"entry_type":null,"model":"T1","disabled_by":null},
 {"id":"d_door","name":"Back door","area_id":"kitchen","entry_type":null,"model":"Contact","disabled_by":null}])";

static const char* kEntities = R"({"entity_categories":{"0":"config","1":"diagnostic"},"entities":[
 {"ei":"light.lamp","di":"d_lamp","pl":"hue","hn":true,"lb":[]},
 {"ei":"light.den_lights","di":"d_room","pl":"hue","hn":true},
 {"ei":"scene.den_relax","di":"d_room","pl":"hue","en":"Relax"},
 {"ei":"light.plug","di":"d_plug","pl":"hue","hn":true},
 {"ei":"media_player.tv_cast","di":"d_tv2","pl":"cast","hn":true},
 {"ei":"media_player.tv_android","di":"d_tv","pl":"androidtv_remote","hn":true},
 {"ei":"light.old","di":"d_off","pl":"hue","hn":true},
 {"ei":"climate.stat","di":"d_stat","pl":"sensi","hn":true,"en":"Heating"},
 {"ei":"binary_sensor.back_door","di":"d_door","pl":"hue","hn":true,"en":"Contact"},
 {"ei":"light.lamp_night","di":"d_lamp","pl":"hue","hn":true,"en":"Night","ec":0},
 {"ei":"light.secret","di":"d_lamp","pl":"hue","en":"Secret","hb":true},
 {"ei":"light.override","di":"d_lamp","ai":"kitchen","pl":"hue","en":"Override"},
 {"ei":"sensor.lamp_power","di":"d_lamp","pl":"hue","ec":1},
 {"ei":"light.no_state","pl":"hue","en":"No state"}]})";

static void st(std::vector<Capabilities>& v, const char* json) {
  Capabilities c;
  TEST_ASSERT_TRUE(parse_capabilities(json, c));
  v.push_back(c);
}

static std::vector<Capabilities> states() {
  std::vector<Capabilities> v;
  st(v, R"({"entity_id":"light.lamp","state":"on","attributes":{"supported_features":44,"supported_color_modes":["xy"],"friendly_name":"Lamp"}})");
  st(v, R"({"entity_id":"light.den_lights","state":"on","attributes":{"supported_features":40,"supported_color_modes":["xy"]}})");
  st(v, R"({"entity_id":"scene.den_relax","state":"unknown","attributes":{"friendly_name":"Relax"}})");
  st(v, R"({"entity_id":"light.plug","state":"on","attributes":{"supported_color_modes":["onoff"]}})");
  st(v, R"({"entity_id":"media_player.tv_cast","state":"playing","attributes":{"supported_features":153529}})");
  st(v, R"({"entity_id":"media_player.tv_android","state":"on","attributes":{"supported_features":20409}})");
  st(v, R"({"entity_id":"light.old","state":"unavailable","attributes":{"supported_color_modes":["xy"]}})");
  st(v, R"({"entity_id":"climate.stat","state":"heat","attributes":{"supported_features":393}})");
  st(v, R"({"entity_id":"binary_sensor.back_door","state":"off","attributes":{"device_class":"door"}})");
  st(v, R"({"entity_id":"light.lamp_night","state":"off","attributes":{"supported_color_modes":["xy"]}})");
  st(v, R"({"entity_id":"light.secret","state":"off","attributes":{"supported_color_modes":["xy"]}})");
  st(v, R"({"entity_id":"light.override","state":"off","attributes":{"supported_color_modes":["xy"]}})");
  st(v, R"({"entity_id":"sensor.lamp_power","state":"3","attributes":{}})");
  st(v, R"({"entity_id":"light.no_state","state":"off","attributes":{"supported_color_modes":["xy"]}})");
  return v;
}

static Registry registry() {
  Registry r;
  TEST_ASSERT_TRUE(parse_areas(kAreas, r));
  TEST_ASSERT_TRUE(parse_devices(kDevices, r));
  TEST_ASSERT_TRUE(parse_entities_for_display(kEntities, r));
  return r;
}

static DeviceConfig config() { return {"Home", "12345678", "http://ha.local:8123", "tok-0123456789abcdefghij"}; }

static CommitRequest request(std::vector<std::string> sel, uint32_t base = 0) {
  CommitRequest r;
  r.selection = std::move(sel);
  r.base_generation = base;
  return r;
}

static bool has(const std::vector<std::string>& v, const char* id) {
  for (const std::string& s : v) if (s == id) return true;
  return false;
}

// ---- the device list --------------------------------------------------------------------------------------
void test_the_list_offers_what_the_rules_keep_and_counts_the_rest() {
  const Registry r = registry();
  const auto cands = suggest(r, states());
  const DeviceList l = device_list(r, cands, 7);
  TEST_ASSERT_TRUE(has(l.offered, "light.lamp"));
  TEST_ASSERT_TRUE(has(l.offered, "scene.den_relax"));
  TEST_ASSERT_FALSE(has(l.offered, "light.old"));        // device disabled
  TEST_ASSERT_FALSE(has(l.offered, "light.lamp_night"));  // config category
  TEST_ASSERT_FALSE(has(l.offered, "light.secret"));     // hidden by the user
  size_t kept = 0;
  for (const Candidate& c : cands) if (c.hide == Hide::None) kept++;
  TEST_ASSERT_EQUAL((int)kept, (int)l.offered.size());
  TEST_ASSERT_TRUE(l.json.find("\"left_out\":" + std::to_string(cands.size() - kept)) != std::string::npos);
  TEST_ASSERT_TRUE(l.json.find("\"generation\":7") != std::string::npos);
}

void test_the_list_has_only_rooms_that_hold_something_and_whole_home_last() {
  const Registry r = registry();
  const DeviceList l = device_list(r, suggest(r, states()), 0);
  TEST_ASSERT_TRUE(l.json.find("\"id\":\"den\",\"name\":\"Den\"") != std::string::npos);
  TEST_ASSERT_TRUE(l.json.find("\"id\":\"kitchen\",\"name\":\"Kitchen\"") != std::string::npos);
  TEST_ASSERT_TRUE(l.json.find("\"name\":\"Unused\"") == std::string::npos);   // no offered item
  const size_t home = l.json.find("{\"id\":\"_none\",\"name\":\"Whole home\"}");
  TEST_ASSERT_TRUE(home != std::string::npos);
  TEST_ASSERT_TRUE(home > l.json.find("\"name\":\"Kitchen\""));
  TEST_ASSERT_TRUE(home < l.json.find("\"items\""));
}

void test_an_item_carries_its_room_type_and_availability() {
  const Registry r = registry();
  const DeviceList l = device_list(r, suggest(r, states()), 0);
  TEST_ASSERT_TRUE(l.json.find("{\"id\":\"light.plug\",\"name\":\"Plug\",\"room\":\"_none\",\"type\":\"plug\",\"unavailable\":false}") != std::string::npos);
  TEST_ASSERT_TRUE(l.json.find("\"id\":\"light.override\",\"name\":\"Override\",\"room\":\"kitchen\"") != std::string::npos);
}

void test_an_empty_home_gives_an_empty_list() {
  const DeviceList l = device_list(Registry(), {}, 0);
  TEST_ASSERT_EQUAL(0, (int)l.offered.size());
  TEST_ASSERT_EQUAL_STRING("{\"rooms\":[],\"items\":[],\"left_out\":0,\"generation\":0}", l.json.c_str());
}

// ---- the profile a commit builds ----------------------------------------------------------------------------
void test_make_profile_applies_the_panel_choices() {
  const Registry r = registry();
  const auto cands = suggest(r, states());
  CommitRequest q = request({"light.lamp", "light.plug"});
  q.name = "Hallway";
  q.start = "clock";
  q.dim_after_s = 900;
  const Profile p = make_profile(r, cands, q, "http://ha.local:8123", "weather.home");
  TEST_ASSERT_EQUAL_STRING("Hallway", p.panel.name.c_str());
  TEST_ASSERT_EQUAL_STRING("clock", p.panel.start.c_str());
  TEST_ASSERT_EQUAL(900, p.panel.dim_after_s);
  TEST_ASSERT_EQUAL_STRING("weather.home", p.panel.weather.c_str());
  TEST_ASSERT_EQUAL_STRING("http://ha.local:8123", p.ha_url.c_str());
  TEST_ASSERT_EQUAL(2, (int)p.entities.size());
  TEST_ASSERT_NOT_NULL(p.find("light.plug"));
  TEST_ASSERT_NULL(p.find("scene.den_relax"));
}

void test_an_empty_name_keeps_the_default() {
  const Registry r = registry();
  const Profile p = make_profile(r, suggest(r, states()), request({"light.lamp"}), "", "");
  TEST_ASSERT_EQUAL_STRING("Tab5", p.panel.name.c_str());
  TEST_ASSERT_EQUAL_STRING("", p.panel.weather.c_str());
}

// ---- saving -------------------------------------------------------------------------------------------------
void test_a_commit_saves_both_and_they_load_back() {
  Mem m;
  Profile p;
  p.panel.name = "Hallway";
  TEST_ASSERT_EQUAL((int)CommitResult::Ok, (int)apply_commit(m, config(), p, 0));
  DeviceConfig c;
  Profile back;
  TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)config_load(m, c));
  TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)profile_load(m, back));
  TEST_ASSERT_EQUAL_STRING("Home", c.wifi_ssid.c_str());
  TEST_ASSERT_EQUAL_STRING("Hallway", back.panel.name.c_str());
  TEST_ASSERT_TRUE(config_complete(c));
}

void test_the_details_are_written_before_the_profile() {
  Mem m;
  TEST_ASSERT_EQUAL((int)CommitResult::Ok, (int)apply_commit(m, config(), Profile(), 0));
  TEST_ASSERT_TRUE(m.written.size() >= 2);
  TEST_ASSERT_EQUAL_STRING("config.a", m.written.front().c_str());
  TEST_ASSERT_EQUAL_STRING("profile.a", m.written.back().c_str());
}

void test_a_commit_over_a_changed_profile_writes_nothing() {
  Mem m;
  Profile old;
  old.panel.name = "Other phone";
  TEST_ASSERT_TRUE(profile_save(m, old));   // generation 1
  m.written.clear();
  TEST_ASSERT_EQUAL((int)CommitResult::Stale, (int)apply_commit(m, config(), Profile(), 0));   // the page saw "no profile"
  TEST_ASSERT_EQUAL(0, (int)m.written.size());
  TEST_ASSERT_EQUAL((int)CommitResult::Ok, (int)apply_commit(m, config(), Profile(), 1));    // the page saw generation 1
  Profile back;
  TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)profile_load(m, back));
  TEST_ASSERT_EQUAL_STRING("Tab5", back.panel.name.c_str());
}

void test_a_damaged_profile_does_not_block_a_commit() {
  Mem m;
  m.files["profile.a"] = "garbage";
  TEST_ASSERT_EQUAL((int)CommitResult::Ok, (int)apply_commit(m, config(), Profile(), 0));
}

void test_a_profile_from_newer_firmware_is_left_alone() {
  Mem m;
  const std::string json = R"({"v":99,"panel":{"name":"Future"}})";
  char head[64];
  snprintf(head, sizeof head, "TAB5P1 2 %zu %08x\n", json.size(), crc32(json));
  m.files["profile.b"] = std::string(head) + json;
  TEST_ASSERT_EQUAL((int)CommitResult::ProfileTooNew, (int)apply_commit(m, config(), Profile(), 0));
  TEST_ASSERT_EQUAL(0, (int)m.written.size());
}

void test_a_failed_details_write_leaves_the_profile_alone() {
  Mem m;
  m.fault = Mem::Refuse;
  m.refuse_prefix = "config";
  TEST_ASSERT_EQUAL((int)CommitResult::ConfigFailed, (int)apply_commit(m, config(), Profile(), 0));
  Profile p;
  TEST_ASSERT_EQUAL((int)LoadStatus::Missing, (int)profile_load(m, p));
}

void test_a_failed_profile_write_keeps_the_details() {
  Mem m;
  m.fault = Mem::Refuse;
  m.refuse_prefix = "profile";
  TEST_ASSERT_EQUAL((int)CommitResult::ProfileFailed, (int)apply_commit(m, config(), Profile(), 0));
  DeviceConfig c;
  TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)config_load(m, c));   // the panel can start and build a profile itself
}

void test_a_power_cut_between_the_two_writes_still_starts_the_panel() {
  // Only the profile write dies part-way; the details go through first.
  struct Cut : Mem {
    bool write(const char* n, const std::string& d) override {
      fault = std::string(n).rfind("profile", 0) == 0 ? TruncateAndFail : None;
      return Mem::write(n, d);
    }
  } c;
  TEST_ASSERT_EQUAL((int)CommitResult::ProfileFailed, (int)apply_commit(c, config(), Profile(), 0));
  DeviceConfig cfg;
  Profile p;
  TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)config_load(c, cfg));
  TEST_ASSERT_TRUE(profile_load(c, p) != LoadStatus::Ok);   // damaged slot: the boot builds a new one
}

void test_keeping_the_layout_saves_the_details_and_leaves_the_profile_alone() {
  Mem m;
  Profile old;
  old.panel.name = "Hallway";
  TEST_ASSERT_TRUE(profile_save(m, old));
  TEST_ASSERT_TRUE(profile_save(m, old));   // generation 2
  m.written.clear();
  DeviceConfig cfg = config();
  cfg.wifi_ssid = "New network";
  TEST_ASSERT_EQUAL((int)CommitResult::Ok, (int)apply_keep(m, cfg));
  TEST_ASSERT_EQUAL(1, (int)m.written.size());
  TEST_ASSERT_EQUAL_STRING("config.a", m.written.front().c_str());
  DeviceConfig c;
  Profile back;
  StoreInfo info;
  TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)config_load(m, c));
  TEST_ASSERT_EQUAL_STRING("New network", c.wifi_ssid.c_str());
  TEST_ASSERT_EQUAL((int)LoadStatus::Ok, (int)profile_load(m, back, &info));
  TEST_ASSERT_EQUAL_STRING("Hallway", back.panel.name.c_str());
  TEST_ASSERT_EQUAL(2, (int)info.generation);
}

void test_keeping_a_layout_that_is_not_there_is_refused_and_writes_nothing() {
  Mem m;
  TEST_ASSERT_EQUAL((int)CommitResult::NoProfile, (int)apply_keep(m, config()));
  m.files["profile.a"] = "garbage";
  TEST_ASSERT_EQUAL((int)CommitResult::NoProfile, (int)apply_keep(m, config()));
  TEST_ASSERT_EQUAL(0, (int)m.written.size());
}

void test_keeping_a_layout_from_newer_firmware_saves_only_the_details() {
  Mem m;
  const std::string json = R"({"v":99,"panel":{"name":"Future"}})";
  char head[64];
  snprintf(head, sizeof head, "TAB5P1 2 %zu %08x\n", json.size(), crc32(json));
  m.files["profile.b"] = std::string(head) + json;
  TEST_ASSERT_EQUAL((int)CommitResult::Ok, (int)apply_keep(m, config()));
  TEST_ASSERT_EQUAL(1, (int)m.written.size());
}

void test_a_failed_details_write_when_keeping_is_reported() {
  Mem m;
  Profile old;
  TEST_ASSERT_TRUE(profile_save(m, old));
  m.fault = Mem::Refuse;
  m.refuse_prefix = "config";
  TEST_ASSERT_EQUAL((int)CommitResult::ConfigFailed, (int)apply_keep(m, config()));
}

void test_commit_codes() {
  TEST_ASSERT_EQUAL_STRING("", commit_code(CommitResult::Ok));
  TEST_ASSERT_EQUAL_STRING("changed_elsewhere", commit_code(CommitResult::Stale));
  TEST_ASSERT_EQUAL_STRING("save_failed", commit_code(CommitResult::ConfigFailed));
  TEST_ASSERT_EQUAL_STRING("save_failed", commit_code(CommitResult::ProfileFailed));
  TEST_ASSERT_EQUAL_STRING("newer_firmware", commit_code(CommitResult::ProfileTooNew));
  TEST_ASSERT_EQUAL_STRING("no_profile", commit_code(CommitResult::NoProfile));
}

void test_every_commit_code_has_wording_in_the_page() {
  FILE* f = fopen("assets/web/setup.html", "rb");
  TEST_ASSERT_NOT_NULL_MESSAGE(f, "run the tests from the project root");
  std::string page;
  char buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0) page.append(buf, n);
  fclose(f);
  for (CommitResult r : {CommitResult::Stale, CommitResult::ConfigFailed, CommitResult::ProfileFailed, CommitResult::ProfileTooNew, CommitResult::NoProfile}) {
    const std::string key = std::string("\n ") + commit_code(r) + ":[";
    TEST_ASSERT_TRUE_MESSAGE(page.find(key) != std::string::npos, commit_code(r));
  }
  for (const char* code : {"no_wifi", "no_ha"}) TEST_ASSERT_TRUE_MESSAGE(page.find(std::string("\n ") + code + ":[") != std::string::npos, code);   // the server's 409 answers
}

// ---- the prefix ---------------------------------------------------------------------------------------------
void test_prefixed_storage_never_touches_the_real_files() {
  Mem m;
  Profile real;
  real.panel.name = "Real panel";
  TEST_ASSERT_TRUE(profile_save(m, real));
  const std::string before = m.files["profile.a"];
  PrefixStorage t(m, "t.");
  TEST_ASSERT_EQUAL((int)CommitResult::Ok, (int)apply_commit(t, config(), Profile(), 0));   // the test copy starts empty
  TEST_ASSERT_EQUAL_STRING(before.c_str(), m.files["profile.a"].c_str());
  TEST_ASSERT_TRUE(m.files.count("t.profile.a") == 1);
  TEST_ASSERT_TRUE(m.files.count("t.config.a") == 1);
  TEST_ASSERT_TRUE(m.files.count("config.a") == 0);
}

void test_a_factory_reset_leaves_nothing_to_load() {
  Mem m;
  TEST_ASSERT_EQUAL((int)CommitResult::Ok, (int)apply_commit(m, config(), Profile(), 0));
  TEST_ASSERT_TRUE(profile_save(m, Profile()));   // the second slot of the profile is written too
  m.files["profile.b"] = "TAB5P9 3 4 00000000\nxxxx";   // a copy from newer firmware goes as well
  TEST_ASSERT_TRUE(erase_all(m));
  DeviceConfig c;
  Profile p;
  TEST_ASSERT_EQUAL((int)LoadStatus::Missing, (int)config_load(m, c));
  TEST_ASSERT_EQUAL((int)LoadStatus::Missing, (int)profile_load(m, p));
  TEST_ASSERT_EQUAL(0, (int)m.files.size());
  TEST_ASSERT_TRUE(erase_all(m));   // nothing there is not an error
}

void test_a_factory_reset_through_a_prefix_leaves_the_other_files() {
  Mem m;
  TEST_ASSERT_EQUAL((int)CommitResult::Ok, (int)apply_commit(m, config(), Profile(), 0));
  PrefixStorage t(m, "p.");
  TEST_ASSERT_EQUAL((int)CommitResult::Ok, (int)apply_commit(t, config(), Profile(), 0));
  TEST_ASSERT_TRUE(erase_all(t));
  TEST_ASSERT_TRUE(m.files.count("config.a") == 1);
  TEST_ASSERT_TRUE(m.files.count("profile.a") == 1);
  TEST_ASSERT_TRUE(m.files.count("p.config.a") == 0);
  TEST_ASSERT_TRUE(m.files.count("p.profile.a") == 0);
}

void test_a_factory_reset_that_cannot_delete_says_so_and_still_deletes_the_rest() {
  Mem m;
  TEST_ASSERT_EQUAL((int)CommitResult::Ok, (int)apply_commit(m, config(), Profile(), 0));
  m.stuck = "config.a";   // the token is the file that must go
  TEST_ASSERT_FALSE(erase_all(m));
  TEST_ASSERT_TRUE(m.files.count("config.a") == 1);
  TEST_ASSERT_TRUE(m.files.count("profile.a") == 0);   // the profile was still tried and deleted
  m.stuck.clear();
  TEST_ASSERT_TRUE(erase_all(m));   // a second try finishes the job
  TEST_ASSERT_EQUAL(0, (int)m.files.size());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_the_list_offers_what_the_rules_keep_and_counts_the_rest);
  RUN_TEST(test_the_list_has_only_rooms_that_hold_something_and_whole_home_last);
  RUN_TEST(test_an_item_carries_its_room_type_and_availability);
  RUN_TEST(test_an_empty_home_gives_an_empty_list);
  RUN_TEST(test_make_profile_applies_the_panel_choices);
  RUN_TEST(test_an_empty_name_keeps_the_default);
  RUN_TEST(test_a_commit_saves_both_and_they_load_back);
  RUN_TEST(test_the_details_are_written_before_the_profile);
  RUN_TEST(test_a_commit_over_a_changed_profile_writes_nothing);
  RUN_TEST(test_a_damaged_profile_does_not_block_a_commit);
  RUN_TEST(test_a_profile_from_newer_firmware_is_left_alone);
  RUN_TEST(test_a_failed_details_write_leaves_the_profile_alone);
  RUN_TEST(test_a_failed_profile_write_keeps_the_details);
  RUN_TEST(test_a_power_cut_between_the_two_writes_still_starts_the_panel);
  RUN_TEST(test_keeping_the_layout_saves_the_details_and_leaves_the_profile_alone);
  RUN_TEST(test_keeping_a_layout_that_is_not_there_is_refused_and_writes_nothing);
  RUN_TEST(test_keeping_a_layout_from_newer_firmware_saves_only_the_details);
  RUN_TEST(test_a_failed_details_write_when_keeping_is_reported);
  RUN_TEST(test_commit_codes);
  RUN_TEST(test_every_commit_code_has_wording_in_the_page);
  RUN_TEST(test_prefixed_storage_never_touches_the_real_files);
  RUN_TEST(test_a_factory_reset_leaves_nothing_to_load);
  RUN_TEST(test_a_factory_reset_through_a_prefix_leaves_the_other_files);
  RUN_TEST(test_a_factory_reset_that_cannot_delete_says_so_and_still_deletes_the_rest);
  return UNITY_END();
}
