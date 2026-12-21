// Device check for profile storage: mounts the flash filesystem, saves a realistic profile, reads it back, then damages the
// newest copy on the flash itself and loads again. Serial lines start with [store]. Writes only profile.a and profile.b.
#include <Arduino.h>
#include <M5Unified.h>

#include "fs_storage.h"
#include "profile_store.h"

using namespace hacore;

static Profile make(const char* name, int n) {
  Profile p;
  p.panel.name = name;
  p.ha_url = "http://ha.local:8123/";
  p.rooms.push_back({"r1", "Room", "sofa"});
  for (int i = 0; i < n; i++) {
    ProfileEntity e;
    e.id = "light.test_" + std::to_string(i);
    e.room = "r1";
    e.name = "Test light " + std::to_string(i);
    e.kind = Kind::Light;
    p.entities.push_back(e);
  }
  return p;
}

static const char* status_name(LoadStatus s) {
  switch (s) {
    case LoadStatus::Ok: return "ok";
    case LoadStatus::Missing: return "missing";
    case LoadStatus::Corrupt: return "corrupt";
    case LoadStatus::TooNew: return "too-new";
  }
  return "?";
}

static int fails = 0;
static void check(bool ok, const char* what) {
  Serial.printf("[store] %s %s\n", ok ? "PASS" : "FAIL", what);
  if (!ok) fails++;
}

void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  Serial.begin(115200);
  delay(1500);
  Serial.println("[store] start");
  hows::FsStorage fs;
  uint32_t t = millis();
  check(fs.begin(), "mount (formats on first use)");
  Serial.printf("[store] mount took %u ms, %u of %u bytes used\n", (unsigned)(millis() - t), (unsigned)fs.used_bytes(), (unsigned)fs.total_bytes());

  Profile p;
  StoreInfo li;
  const LoadStatus first = profile_load(fs, p, &li);
  Serial.printf("[store] load before any save: %s (generation %u slot %c)\n", status_name(first), (unsigned)li.generation, li.slot ? li.slot : '-');

  const Profile big = make("First", 70);   // about the size of the real profile (7 KB)
  StoreInfo si;
  t = millis();
  check(profile_save(fs, big, &si), "save a 70-entity profile");
  Serial.printf("[store] save took %u ms (generation %u, slot %c, %u bytes)\n", (unsigned)(millis() - t), (unsigned)si.generation, si.slot, (unsigned)profile_serialize(big).size());
  t = millis();
  check(profile_load(fs, p, &li) == LoadStatus::Ok && profile_serialize(p) == profile_serialize(big), "load it back identical");
  Serial.printf("[store] load took %u ms\n", (unsigned)(millis() - t));

  StoreInfo s2;
  check(profile_save(fs, make("Second", 70), &s2) && s2.slot != si.slot && s2.generation == si.generation + 1, "second save goes to the other slot");

  // Damage the newest copy on the flash: the older one must come back.
  std::string raw;
  const char* newest = s2.slot == 'a' ? "profile.a" : "profile.b";
  fs.read(newest, raw);
  raw[raw.size() / 2] ^= 0x20;
  check(fs.write(newest, raw), "damage the newest copy in place");
  check(profile_load(fs, p, &li) == LoadStatus::Ok && p.panel.name == "First", "load falls back to the older copy");

  // Cut the newest copy short, as power loss would.
  check(profile_save(fs, make("Third", 70), &s2), "save after damage");
  fs.read(s2.slot == 'a' ? "profile.a" : "profile.b", raw);
  fs.write(s2.slot == 'a' ? "profile.a" : "profile.b", raw.substr(0, raw.size() / 3));
  // "Second" was destroyed by the damage above, so the survivor is "First" (generation 1), not the copy just cut.
  check(profile_load(fs, p, &li) == LoadStatus::Ok && p.panel.name == "First", "load survives a truncated newest copy");
  check(profile_save(fs, make("Fourth", 70)) && profile_load(fs, p) == LoadStatus::Ok && p.panel.name == "Fourth", "next save repairs it");

  Serial.printf("[store] SUMMARY %s (%d failing); used %u bytes\n", fails ? "FAIL" : "PASS", fails, (unsigned)fs.used_bytes());
}

void loop() { delay(1000); }
