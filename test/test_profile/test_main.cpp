// Registry parsing, joins, device suggestions and profile round-trips on synthetic payloads. Field names follow
// HA 2026.6.3 (area_registry/list, device_registry/list, entity_registry/list_for_display); ids and names are made up.
#include <unity.h>

#include "capabilities.h"
#include "profile.h"
#include "registry.h"
#include "selection.h"

using namespace hacore;

void setUp() {}
void tearDown() {}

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

static const Candidate* find(const std::vector<Candidate>& v, const char* id) {
  for (const Candidate& c : v) if (c.id == id) return &c;
  return nullptr;
}

// ---- registry parsing -------------------------------------------------------------------------------------
void test_parse_registries() {
  Registry r = registry();
  TEST_ASSERT_EQUAL(3, (int)r.areas.size());
  TEST_ASSERT_EQUAL_STRING("mdi:sofa", r.area("den")->icon.c_str());
  TEST_ASSERT_EQUAL_STRING("", r.area("unused")->icon.c_str());       // null icon
  TEST_ASSERT_EQUAL(8, (int)r.devices.size());
  TEST_ASSERT_EQUAL_STRING("Den lights", r.device("d_room")->name.c_str());   // name_by_user wins
  TEST_ASSERT_TRUE(r.device("d_room")->service);
  TEST_ASSERT_TRUE(r.device("d_off")->disabled);
  TEST_ASSERT_FALSE(r.device("d_lamp")->disabled);
  TEST_ASSERT_EQUAL(14, (int)r.entities.size());
}

void test_parse_rejects_wrong_shapes() {
  Registry r;
  TEST_ASSERT_FALSE(parse_areas("{\"a\":1}", r));
  TEST_ASSERT_FALSE(parse_areas("nope", r));
  TEST_ASSERT_FALSE(parse_areas(nullptr, r));
  TEST_ASSERT_FALSE(parse_devices("{}", r));
  TEST_ASSERT_FALSE(parse_entities_for_display("[]", r));
}

void test_parse_empty_lists() {
  Registry r;
  TEST_ASSERT_TRUE(parse_areas("[]", r));
  TEST_ASSERT_EQUAL(0, (int)r.areas.size());
  TEST_ASSERT_TRUE(parse_devices("[]", r));
  TEST_ASSERT_TRUE(parse_entities_for_display("{\"entity_categories\":{},\"entities\":[]}", r));
}

void test_entity_category_uses_payload_table() {
  Registry r = registry();
  auto cat = [&](const char* id) { for (auto& e : r.entities) if (e.id == id) return e.category; return Category::None; };
  TEST_ASSERT_EQUAL(Category::Config, cat("light.lamp_night"));
  TEST_ASSERT_EQUAL(Category::Diagnostic, cat("sensor.lamp_power"));
  TEST_ASSERT_EQUAL(Category::None, cat("light.lamp"));
}

// ---- websocket envelopes ----------------------------------------------------------------------------------
static std::string wrap(const char* result, bool success = true) {
  return std::string("{\"id\":7,\"type\":\"result\",\"success\":") + (success ? "true" : "false") + ",\"result\":" + result + "}";
}

void test_message_parsers_match_bare_parsers() {
  Registry bare = registry(), msg;
  TEST_ASSERT_TRUE(parse_areas_message(wrap(kAreas).c_str(), msg));
  TEST_ASSERT_TRUE(parse_devices_message(wrap(kDevices).c_str(), msg));
  TEST_ASSERT_TRUE(parse_entities_message(wrap(kEntities).c_str(), msg));
  TEST_ASSERT_EQUAL(bare.areas.size(), msg.areas.size());
  TEST_ASSERT_EQUAL(bare.devices.size(), msg.devices.size());
  TEST_ASSERT_EQUAL(bare.entities.size(), msg.entities.size());
  TEST_ASSERT_EQUAL_STRING("Den lights", msg.device("d_room")->name.c_str());
  TEST_ASSERT_EQUAL(Category::Config, msg.entities[9].category);
}

void test_message_parsers_reject_failures_and_wrong_shapes() {
  Registry r;
  TEST_ASSERT_FALSE(parse_areas_message(wrap("[]", false).c_str(), r));                 // success:false
  TEST_ASSERT_FALSE(parse_areas_message("{\"id\":1,\"type\":\"result\"}", r));         // no success flag
  TEST_ASSERT_FALSE(parse_areas_message(wrap("{\"a\":1}").c_str(), r));                 // object where a list belongs
  TEST_ASSERT_FALSE(parse_entities_message(wrap("[]").c_str(), r));                     // list where an object belongs
  TEST_ASSERT_FALSE(parse_devices_message("[]", r));                                    // not an envelope
  TEST_ASSERT_FALSE(parse_devices_message(nullptr, r));
}

void test_message_empty_result_is_an_empty_list() {
  Registry r = registry();
  TEST_ASSERT_TRUE(parse_areas_message(wrap("[]").c_str(), r));
  TEST_ASSERT_EQUAL(0, (int)r.areas.size());   // replaced, not left stale
}

// ---- joins ------------------------------------------------------------------------------------------------
void test_room_join() {
  Registry r = registry();
  auto ent = [&](const char* id) -> const RegEntity& { for (auto& e : r.entities) if (e.id == id) return e; TEST_FAIL_MESSAGE("no entity"); return r.entities[0]; };
  TEST_ASSERT_EQUAL_STRING("den", room_of(r, ent("light.lamp")).c_str());          // through the device
  TEST_ASSERT_EQUAL_STRING("kitchen", room_of(r, ent("light.override")).c_str());  // entity area beats device area
  TEST_ASSERT_EQUAL_STRING("", room_of(r, ent("light.plug")).c_str());             // neither
  TEST_ASSERT_EQUAL_STRING("", room_of(r, ent("light.no_state")).c_str());         // no device at all
}

void test_name_join() {
  Registry r = registry();
  auto ent = [&](const char* id) -> const RegEntity& { for (auto& e : r.entities) if (e.id == id) return e; TEST_FAIL_MESSAGE("no entity"); return r.entities[0]; };
  TEST_ASSERT_EQUAL_STRING("Lamp", name_of(r, ent("light.lamp"), "").c_str());                  // device name only
  TEST_ASSERT_EQUAL_STRING("Thermostat Heating", name_of(r, ent("climate.stat"), "").c_str());  // device + entity name
  TEST_ASSERT_EQUAL_STRING("Relax", name_of(r, ent("scene.den_relax"), "").c_str());            // own name
  TEST_ASSERT_EQUAL_STRING("Plug", name_of(r, ent("light.plug"), "ignored").c_str());   // registry name beats the fallback
  RegEntity bare;
  bare.id = "light.bare";
  TEST_ASSERT_EQUAL_STRING("From state", name_of(r, bare, "From state").c_str());
  TEST_ASSERT_EQUAL_STRING("light.bare", name_of(r, bare, "").c_str());
}

void test_group_detection() {
  Registry r = registry();
  auto ent = [&](const char* id) -> const RegEntity& { for (auto& e : r.entities) if (e.id == id) return e; TEST_FAIL_MESSAGE("no entity"); return r.entities[0]; };
  TEST_ASSERT_TRUE(is_group(r, ent("light.den_lights")));
  TEST_ASSERT_FALSE(is_group(r, ent("light.lamp")));
  TEST_ASSERT_FALSE(is_group(r, ent("scene.den_relax")));   // on a service device, but not a light
}

// ---- suggestions ------------------------------------------------------------------------------------------
void test_kinds() {
  Registry r = registry();
  auto c = suggest(r, states());
  TEST_ASSERT_EQUAL(Kind::Light, find(c, "light.lamp")->kind);
  TEST_ASSERT_EQUAL(Kind::Plug, find(c, "light.plug")->kind);
  TEST_ASSERT_EQUAL(Kind::Climate, find(c, "climate.stat")->kind);
  TEST_ASSERT_EQUAL(Kind::Door, find(c, "binary_sensor.back_door")->kind);
  TEST_ASSERT_EQUAL(Kind::Scene, find(c, "scene.den_relax")->kind);
  TEST_ASSERT_NULL(find(c, "sensor.lamp_power"));   // no tile for sensors
}

void test_states_without_registry_entry_or_vice_versa_are_skipped() {
  Registry r = registry();
  auto c = suggest(r, states());
  TEST_ASSERT_NOT_NULL(find(c, "light.no_state"));     // registry + state, no device: offered with no room
  std::vector<Capabilities> only;
  st(only, R"({"entity_id":"light.ghost","state":"on","attributes":{"supported_color_modes":["xy"]}})");
  TEST_ASSERT_EQUAL(0, (int)suggest(r, only).size());   // state with no registry entry
  TEST_ASSERT_EQUAL(0, (int)suggest(r, {}).size());     // registry entries with no state
}

void test_default_hiding() {
  Registry r = registry();
  auto c = suggest(r, states());
  TEST_ASSERT_EQUAL(Hide::None, find(c, "light.lamp")->hide);
  TEST_ASSERT_EQUAL(Hide::Category, find(c, "light.lamp_night")->hide);
  TEST_ASSERT_EQUAL(Hide::HiddenByUser, find(c, "light.secret")->hide);
  TEST_ASSERT_EQUAL(Hide::DeviceDisabled, find(c, "light.old")->hide);
}

void test_group_flag_and_unavailable() {
  Registry r = registry();
  auto c = suggest(r, states());
  TEST_ASSERT_TRUE(find(c, "light.den_lights")->group);
  TEST_ASSERT_FALSE(find(c, "light.lamp")->group);
  TEST_ASSERT_FALSE(find(c, "light.old")->available);
}

void test_duplicate_across_integrations_keeps_the_richer_one() {
  Registry r = registry();
  auto c = suggest(r, states());
  // The Cast player has more features; the Android TV one has a room. Features come first.
  TEST_ASSERT_EQUAL(Hide::None, find(c, "media_player.tv_cast")->hide);
  TEST_ASSERT_EQUAL(Hide::Duplicate, find(c, "media_player.tv_android")->hide);
  TEST_ASSERT_EQUAL_STRING("den", find(c, "media_player.tv_cast")->room.c_str());   // the Cast player has no area of its own
}

void test_duplicate_prefers_available_then_room() {
  Registry r = registry();
  auto s = states();
  for (auto& x : s) if (x.entity_id == "media_player.tv_cast") x.state = "unavailable";
  auto c = suggest(r, s);
  TEST_ASSERT_EQUAL(Hide::Duplicate, find(c, "media_player.tv_cast")->hide);
  TEST_ASSERT_EQUAL(Hide::None, find(c, "media_player.tv_android")->hide);
}

// Players of one device, all named "Den TV", one device each, no room. {entity id, platform}.
static Registry players(const std::vector<std::pair<const char*, const char*>>& ps) {
  Registry r;
  std::string dev = "[", ent = R"({"entity_categories":{},"entities":[)";
  for (size_t i = 0; i < ps.size(); i++) {
    const std::string d = "d" + std::to_string(i);
    dev += std::string(i ? "," : "") + R"({"id":")" + d + R"(","name":"Den TV"})";
    ent += std::string(i ? "," : "") + R"({"ei":")" + ps[i].first + R"(","di":")" + d + R"(","pl":")" + ps[i].second + R"(","hn":true})";
  }
  parse_devices((dev + "]").c_str(), r);
  parse_entities_for_display((ent + "]}").c_str(), r);
  return r;
}

static void player(std::vector<Capabilities>& v, const char* id, const char* state, unsigned long features, const char* device_class = nullptr) {
  std::string j = std::string(R"({"entity_id":")") + id + R"(","state":")" + state + R"(","attributes":{"supported_features":)" + std::to_string(features);
  if (device_class) j += std::string(R"(,"device_class":")") + device_class + "\"";
  st(v, (j + "}}").c_str());
}

// Measured on a real TV (2026-12-25): the Cast and DLNA players tie on eleven features and the Android TV one has ten, but only
// the Android TV one follows the TV's power and has device class tv. It must be the one that stays.
void test_duplicate_keeps_the_tv_that_follows_power() {
  Registry r = players({{"media_player.tv_cast", "cast"}, {"media_player.tv_android", "androidtv_remote"}, {"media_player.tv_dlna", "dlna_dmr"}});
  std::vector<Capabilities> s;
  player(s, "media_player.tv_cast", "playing", 21439);          // pause seek volume-set mute prev next on off play-media stop play
  player(s, "media_player.tv_android", "on", 22457, "tv");      // pause mute prev next on off play-media volume-step stop play
  player(s, "media_player.tv_dlna", "idle", 119359);            // no power; shuffle and sound mode instead
  auto c = suggest(r, s);
  TEST_ASSERT_EQUAL(Hide::None, find(c, "media_player.tv_android")->hide);
  TEST_ASSERT_EQUAL(Hide::Duplicate, find(c, "media_player.tv_cast")->hide);
  TEST_ASSERT_EQUAL(Hide::Duplicate, find(c, "media_player.tv_dlna")->hide);
}

void test_duplicate_power_beats_feature_count_without_a_device_class() {
  Registry r = players({{"media_player.a_many", "dlna_dmr"}, {"media_player.b_power", "cast"}});
  std::vector<Capabilities> s;
  player(s, "media_player.a_many", "idle", 119359);   // eleven features, no power
  player(s, "media_player.b_power", "on", 385);       // pause, turn on, turn off: three features
  auto c = suggest(r, s);
  TEST_ASSERT_EQUAL(Hide::None, find(c, "media_player.b_power")->hide);
  TEST_ASSERT_EQUAL(Hide::Duplicate, find(c, "media_player.a_many")->hide);
}

void test_duplicate_volume_slider_beats_steps_when_power_ties() {
  Registry r = players({{"media_player.a_steps", "androidtv_remote"}, {"media_player.b_slider", "cast"}});
  std::vector<Capabilities> s;
  player(s, "media_player.a_steps", "on", 1 + 8 + 16 + 32 + 128 + 256 + 512 + 1024 + 4096 + 16384);   // power, volume steps, ten features
  player(s, "media_player.b_slider", "on", 4 + 128 + 256);                                              // power, volume slider, three features
  auto c = suggest(r, s);
  TEST_ASSERT_EQUAL(Hide::None, find(c, "media_player.b_slider")->hide);
  TEST_ASSERT_EQUAL(Hide::Duplicate, find(c, "media_player.a_steps")->hide);
}

void test_duplicate_an_unavailable_tv_still_loses_to_an_available_player() {
  Registry r = players({{"media_player.a_tv", "androidtv_remote"}, {"media_player.b_cast", "cast"}});
  std::vector<Capabilities> s;
  player(s, "media_player.a_tv", "unavailable", 22457, "tv");
  player(s, "media_player.b_cast", "playing", 21439);
  auto c = suggest(r, s);
  TEST_ASSERT_EQUAL(Hide::None, find(c, "media_player.b_cast")->hide);
  TEST_ASSERT_EQUAL(Hide::Duplicate, find(c, "media_player.a_tv")->hide);
}

// Device class tv outranks everything below it: power, a volume slider and more features.
void test_duplicate_device_class_tv_beats_a_richer_player() {
  Registry r = players({{"media_player.a_rich", "cast"}, {"media_player.b_tv", "androidtv_remote"}});
  std::vector<Capabilities> s;
  player(s, "media_player.a_rich", "on", 1 + 4 + 8 + 128 + 256 + 512 + 1024 + 16384);   // power, slider, mute, seven features
  player(s, "media_player.b_tv", "on", 1 + 128 + 256, "tv");                              // power, no volume, three features
  auto c = suggest(r, s);
  TEST_ASSERT_EQUAL(Hide::None, find(c, "media_player.b_tv")->hide);
  TEST_ASSERT_EQUAL(Hide::Duplicate, find(c, "media_player.a_rich")->hide);
}

// Players that tie on every rule: the one listed first stays, whichever it is, so the choice is stable from one start to the
// next. Two orders, and in each the first one listed is kept.
void test_duplicate_full_tie_keeps_the_one_listed_first() {
  for (int swap = 0; swap < 2; swap++) {
    const char* first = swap ? "media_player.y_dlna" : "media_player.x_cast";
    const char* second = swap ? "media_player.x_cast" : "media_player.y_dlna";
    Registry r = players({{first, swap ? "dlna_dmr" : "cast"}, {second, swap ? "cast" : "dlna_dmr"}});
    std::vector<Capabilities> s;
    player(s, "media_player.x_cast", "on", 1 + 4 + 128 + 256);
    player(s, "media_player.y_dlna", "on", 1 + 4 + 128 + 256);
    auto c = suggest(r, s);
    TEST_ASSERT_EQUAL(Hide::None, find(c, first)->hide);
    TEST_ASSERT_EQUAL(Hide::Duplicate, find(c, second)->hide);
  }
}

void test_same_name_same_integration_is_not_a_duplicate() {
  Registry r;
  parse_devices(R"([{"id":"a","name":"Ceiling"},{"id":"b","name":"Ceiling"}])", r);
  parse_entities_for_display(R"({"entity_categories":{},"entities":[
    {"ei":"light.c1","di":"a","pl":"hue","hn":true},{"ei":"light.c2","di":"b","pl":"hue","hn":true}]})", r);
  std::vector<Capabilities> s;
  st(s, R"({"entity_id":"light.c1","state":"on","attributes":{"supported_color_modes":["xy"]}})");
  st(s, R"({"entity_id":"light.c2","state":"on","attributes":{"supported_color_modes":["xy"]}})");
  auto c = suggest(r, s);
  TEST_ASSERT_EQUAL(Hide::None, c[0].hide);
  TEST_ASSERT_EQUAL(Hide::None, c[1].hide);
}

void test_order_is_room_then_kind_then_name() {
  Registry r = registry();
  auto c = suggest(r, states());
  // kitchen is first in the registry, and within it lights come before the door
  TEST_ASSERT_EQUAL_STRING("kitchen", c.front().room.c_str());
  TEST_ASSERT_EQUAL(Kind::Light, c.front().kind);
  int last_room = -1;
  for (const Candidate& x : c) {
    const int ri = r.area_index(x.room) < 0 ? 99 : r.area_index(x.room);
    TEST_ASSERT_TRUE(ri >= last_room);
    last_room = ri;
  }
  TEST_ASSERT_EQUAL_STRING("", c.back().room.c_str());
}

// ---- profile building -------------------------------------------------------------------------------------
void test_build_profile() {
  Registry r = registry();
  auto c = suggest(r, states());
  Profile p = build_profile(r, c, {"light.lamp", "scene.den_relax", "climate.stat", "binary_sensor.back_door"}, "http://ha.local:8123");
  TEST_ASSERT_EQUAL(4, (int)p.entities.size());
  TEST_ASSERT_EQUAL_STRING("http://ha.local:8123", p.ha_url.c_str());
  // Rooms: kitchen (door), den (lamp, scene), then Whole home (thermostat). "Unused" has nothing chosen.
  TEST_ASSERT_EQUAL(3, (int)p.rooms.size());
  TEST_ASSERT_EQUAL_STRING("kitchen", p.rooms[0].id.c_str());
  TEST_ASSERT_EQUAL_STRING("den", p.rooms[1].id.c_str());
  TEST_ASSERT_EQUAL_STRING(kNoRoom, p.rooms[2].id.c_str());
  TEST_ASSERT_EQUAL_STRING(kNoRoom, p.find("climate.stat")->room.c_str());
  TEST_ASSERT_EQUAL_STRING("den", p.find("light.lamp")->room.c_str());
  // Offered normally but not chosen: recorded as declined. Default-hidden ones are not.
  auto has = [&](const char* id) { for (auto& h : p.hidden) if (h == id) return true; return false; };
  TEST_ASSERT_TRUE(has("light.plug"));
  TEST_ASSERT_FALSE(has("light.secret"));
  TEST_ASSERT_FALSE(has("light.lamp"));
}

void test_build_profile_with_nothing_chosen_has_no_rooms() {
  Registry r = registry();
  Profile p = build_profile(r, suggest(r, states()), {}, "");
  TEST_ASSERT_EQUAL(0, (int)p.entities.size());
  TEST_ASSERT_EQUAL(0, (int)p.rooms.size());
}

// ---- profile JSON -----------------------------------------------------------------------------------------
void test_round_trip() {
  Registry r = registry();
  Profile p = build_profile(r, suggest(r, states()), {"light.lamp", "light.den_lights", "scene.den_relax", "climate.stat"}, "http://ha.local:8123");
  p.ha_uuid = "abcd";
  p.panel.name = "Hall";
  p.panel.weather = "weather.home";
  p.panel.start = "clock";
  p.favourite_scenes = {"scene.den_relax"};
  const std::string a = profile_serialize(p);
  Profile q;
  TEST_ASSERT_EQUAL(ParseResult::Ok, profile_parse(a.c_str(), q));
  TEST_ASSERT_EQUAL_STRING(a.c_str(), profile_serialize(q).c_str());
  TEST_ASSERT_EQUAL(4, (int)q.entities.size());
  TEST_ASSERT_TRUE(q.find("light.den_lights")->group);
  TEST_ASSERT_EQUAL_STRING("Hall", q.panel.name.c_str());
  TEST_ASSERT_EQUAL_STRING("weather.home", q.panel.weather.c_str());
  TEST_ASSERT_EQUAL_STRING("clock", q.panel.start.c_str());
  TEST_ASSERT_EQUAL(1, (int)q.favourite_scenes.size());
}

void test_parse_defaults() {
  Profile p;
  TEST_ASSERT_EQUAL(ParseResult::Ok, profile_parse(R"({"v":1})", p));
  TEST_ASSERT_EQUAL(60, p.panel.dim_after_s);
  TEST_ASSERT_EQUAL(80, p.panel.brightness);
  TEST_ASSERT_EQUAL(0, (int)p.entities.size());
}

void test_parse_rejects_bad_and_too_new() {
  Profile p;
  TEST_ASSERT_EQUAL(ParseResult::Invalid, profile_parse(nullptr, p));
  TEST_ASSERT_EQUAL(ParseResult::Invalid, profile_parse("[]", p));
  TEST_ASSERT_EQUAL(ParseResult::Invalid, profile_parse("{}", p));            // no version
  TEST_ASSERT_EQUAL(ParseResult::Invalid, profile_parse(R"({"v":0})", p));
  TEST_ASSERT_EQUAL(ParseResult::TooNew, profile_parse(R"({"v":2,"rooms":[]})", p));
}

void test_parse_repairs_inconsistencies() {
  Profile p;
  const char* j = R"({"v":1,"rooms":[{"id":"den","name":"Den"},{"id":"den","name":"Dup"}],"entities":[
    {"id":"light.a","room":"den","kind":"light","name":"A"},
    {"id":"light.a","room":"den","kind":"light","name":"Repeat"},
    {"id":"light.b","room":"gone","kind":"light","name":"B"},
    {"id":"x.future","room":"den","kind":"hologram","name":"F"},
    {"id":"scene.s","room":"den","kind":"scene","name":"S"}],
    "favourite_scenes":["scene.s","light.a","scene.missing"],"brightness":0})";
  TEST_ASSERT_EQUAL(ParseResult::Ok, profile_parse(j, p));
  TEST_ASSERT_EQUAL(2, (int)p.rooms.size());                            // den (the repeat is dropped) + the added whole-home room
  TEST_ASSERT_EQUAL(3, (int)p.entities.size());                         // repeat and unknown kind dropped
  TEST_ASSERT_EQUAL_STRING("A", p.find("light.a")->name.c_str());       // first one wins
  TEST_ASSERT_EQUAL_STRING(kNoRoom, p.find("light.b")->room.c_str());
  TEST_ASSERT_EQUAL(1, (int)p.favourite_scenes.size());                 // only the scene that exists
}

void test_brightness_is_clamped() {
  Profile p;
  TEST_ASSERT_EQUAL(ParseResult::Ok, profile_parse(R"({"v":1,"panel":{"brightness":0}})", p));
  TEST_ASSERT_EQUAL(1, p.panel.brightness);
  TEST_ASSERT_EQUAL(ParseResult::Ok, profile_parse(R"({"v":1,"panel":{"brightness":400}})", p));
  TEST_ASSERT_EQUAL(100, p.panel.brightness);
}

void test_unknown_top_level_fields_survive() {
  Profile p;
  TEST_ASSERT_EQUAL(ParseResult::Ok, profile_parse(R"({"v":1,"future":{"a":[1,2]},"flag":true})", p));
  const std::string out = profile_serialize(p);
  Profile q;
  TEST_ASSERT_EQUAL(ParseResult::Ok, profile_parse(out.c_str(), q));
  TEST_ASSERT_TRUE(out.find("\"future\":{\"a\":[1,2]}") != std::string::npos);
  TEST_ASSERT_TRUE(out.find("\"flag\":true") != std::string::npos);
}

void test_kind_names_round_trip() {
  for (int k = (int)Kind::Light; k <= (int)Kind::Scene; k++) TEST_ASSERT_EQUAL(k, (int)kind_from_name(kind_name((Kind)k)));
  TEST_ASSERT_EQUAL(Kind::None, kind_from_name("nope"));
  TEST_ASSERT_EQUAL(Kind::None, kind_from_name(nullptr));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_parse_registries);
  RUN_TEST(test_parse_rejects_wrong_shapes);
  RUN_TEST(test_parse_empty_lists);
  RUN_TEST(test_entity_category_uses_payload_table);
  RUN_TEST(test_message_parsers_match_bare_parsers);
  RUN_TEST(test_message_parsers_reject_failures_and_wrong_shapes);
  RUN_TEST(test_message_empty_result_is_an_empty_list);
  RUN_TEST(test_room_join);
  RUN_TEST(test_name_join);
  RUN_TEST(test_group_detection);
  RUN_TEST(test_kinds);
  RUN_TEST(test_states_without_registry_entry_or_vice_versa_are_skipped);
  RUN_TEST(test_default_hiding);
  RUN_TEST(test_group_flag_and_unavailable);
  RUN_TEST(test_duplicate_across_integrations_keeps_the_richer_one);
  RUN_TEST(test_duplicate_prefers_available_then_room);
  RUN_TEST(test_duplicate_keeps_the_tv_that_follows_power);
  RUN_TEST(test_duplicate_power_beats_feature_count_without_a_device_class);
  RUN_TEST(test_duplicate_volume_slider_beats_steps_when_power_ties);
  RUN_TEST(test_duplicate_an_unavailable_tv_still_loses_to_an_available_player);
  RUN_TEST(test_duplicate_device_class_tv_beats_a_richer_player);
  RUN_TEST(test_duplicate_full_tie_keeps_the_one_listed_first);
  RUN_TEST(test_same_name_same_integration_is_not_a_duplicate);
  RUN_TEST(test_order_is_room_then_kind_then_name);
  RUN_TEST(test_build_profile);
  RUN_TEST(test_build_profile_with_nothing_chosen_has_no_rooms);
  RUN_TEST(test_round_trip);
  RUN_TEST(test_parse_defaults);
  RUN_TEST(test_parse_rejects_bad_and_too_new);
  RUN_TEST(test_parse_repairs_inconsistencies);
  RUN_TEST(test_brightness_is_clamped);
  RUN_TEST(test_unknown_top_level_fields_survive);
  RUN_TEST(test_kind_names_round_trip);
  return UNITY_END();
}
