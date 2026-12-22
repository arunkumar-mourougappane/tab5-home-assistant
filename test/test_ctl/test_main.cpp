// Humidifier, purifier and vacuum sheets: spec, view and service calls, on attributes shaped like Home Assistant's. Ids and values are made up.
#include <unity.h>

#include "ctl_view.h"
#include "state_store.h"

using namespace hacore;

void setUp() {}
void tearDown() {}

struct Ent {
  JsonDocument doc;
  Capabilities caps;
  CtlSheet sheet;
  explicit Ent(const char* json) {
    TEST_ASSERT_FALSE(deserializeJson(doc, json));
    TEST_ASSERT_TRUE(capabilities_of(doc["entity_id"], doc["state"], doc["attributes"], caps));
    ctl_sheet(caps, sheet);
  }
  JsonObjectConst attrs() { return doc["attributes"].as<JsonObjectConst>(); }
  CtlView view() { CtlView v; TEST_ASSERT_TRUE(ctl_view(caps, sheet, attrs(), v)); return v; }
};

static const char* kHum = R"({"entity_id":"humidifier.h1","state":"on","attributes":{"supported_features":1,"min_humidity":30,"max_humidity":80,
 "available_modes":["auto","normal","sleep"],"mode":"auto","humidity":55,"current_humidity":48}})";
static const char* kFan = R"({"entity_id":"fan.f1","state":"on","attributes":{"supported_features":57,"percentage_step":25,"percentage":50,
 "preset_modes":["auto","sleep"],"preset_mode":"auto"}})";
static const char* kVac = R"({"entity_id":"vacuum.v1","state":"cleaning","attributes":{"supported_features":8756,"battery_level":82,
 "fan_speed_list":["quiet","balanced","max_plus"],"fan_speed":"balanced"}})";

void test_humidifier_sheet() {
  Ent e(kHum);
  TEST_ASSERT_EQUAL(3, (int)e.sheet.controls.size());
  TEST_ASSERT_EQUAL((int)CtlType::Power, (int)e.sheet.controls[0].type);
  TEST_ASSERT_EQUAL(30, e.sheet.controls[1].lo);
  TEST_ASSERT_EQUAL(80, e.sheet.controls[1].hi);
  TEST_ASSERT_EQUAL(3, (int)e.sheet.controls[2].options.size());
}

void test_humidifier_view() {
  Ent e(kHum);
  const CtlView v = e.view();
  TEST_ASSERT_TRUE(v.available);
  TEST_ASSERT_TRUE(v.on);
  TEST_ASSERT_EQUAL(1, v.values[0]);
  TEST_ASSERT_EQUAL(55, v.values[1]);
  TEST_ASSERT_EQUAL(0, v.values[2]);
  TEST_ASSERT_EQUAL_STRING("On · Auto · now 48%", v.sub.c_str());
}

void test_humidifier_off_has_no_target() {
  Ent e(R"({"entity_id":"humidifier.h1","state":"off","attributes":{"supported_features":1,"min_humidity":30,"max_humidity":80,"available_modes":["auto"],"humidity":55}})");
  const CtlView v = e.view();
  TEST_ASSERT_FALSE(v.on);
  TEST_ASSERT_EQUAL(0, v.values[0]);
  TEST_ASSERT_EQUAL(CtlView::kUnknown, v.values[1]);
  TEST_ASSERT_EQUAL_STRING("Off", v.sub.c_str());
}

void test_humidifier_calls() {
  Ent e(kHum);
  CtlCall c = ctl_cmd(e.caps, e.sheet, 1, 62);
  TEST_ASSERT_EQUAL_STRING("humidifier", c.domain.c_str());
  TEST_ASSERT_EQUAL_STRING("set_humidity", c.service.c_str());
  TEST_ASSERT_EQUAL_STRING("{\"humidity\":62}", c.data.c_str());
  c = ctl_cmd(e.caps, e.sheet, 1, 99);   // clamped to the humidifier's own range
  TEST_ASSERT_EQUAL_STRING("{\"humidity\":80}", c.data.c_str());
  c = ctl_cmd(e.caps, e.sheet, 2, 2);
  TEST_ASSERT_EQUAL_STRING("set_mode", c.service.c_str());
  TEST_ASSERT_EQUAL_STRING("{\"mode\":\"sleep\"}", c.data.c_str());
  c = ctl_cmd(e.caps, e.sheet, 0, 0);
  TEST_ASSERT_EQUAL_STRING("turn_off", c.service.c_str());
  TEST_ASSERT_EQUAL_STRING("", c.data.c_str());
}

void test_fan_sheet_view_and_calls() {
  Ent e(kFan);
  TEST_ASSERT_EQUAL(3, (int)e.sheet.controls.size());
  TEST_ASSERT_EQUAL(25, e.sheet.controls[1].lo);   // four steps: the lowest speed is 25%
  const CtlView v = e.view();
  TEST_ASSERT_EQUAL(50, v.values[1]);
  TEST_ASSERT_EQUAL(0, v.values[2]);
  TEST_ASSERT_EQUAL_STRING("On · Auto · 50%", v.sub.c_str());
  CtlCall c = ctl_cmd(e.caps, e.sheet, 1, 75);
  TEST_ASSERT_EQUAL_STRING("fan", c.domain.c_str());
  TEST_ASSERT_EQUAL_STRING("set_percentage", c.service.c_str());
  TEST_ASSERT_EQUAL_STRING("{\"percentage\":75}", c.data.c_str());
  c = ctl_cmd(e.caps, e.sheet, 2, 1);
  TEST_ASSERT_EQUAL_STRING("set_preset_mode", c.service.c_str());
  TEST_ASSERT_EQUAL_STRING("{\"preset_mode\":\"sleep\"}", c.data.c_str());
}

void test_vacuum_sheet_view_and_calls() {
  Ent e(kVac);
  // start, pause, dock, locate and suction: only what the vacuum reports
  TEST_ASSERT_TRUE(e.sheet.controls.size() >= 2);
  const CtlView v = e.view();
  TEST_ASSERT_TRUE(v.on);
  TEST_ASSERT_EQUAL_STRING("Cleaning · Battery 82%", v.sub.c_str());
  int suction = -1, dock = -1;
  for (size_t i = 0; i < e.sheet.controls.size(); i++) {
    if (e.sheet.controls[i].key == "suction") suction = (int)i;
    if (e.sheet.controls[i].key == "dock") dock = (int)i;
  }
  TEST_ASSERT_TRUE(suction >= 0);
  TEST_ASSERT_EQUAL(1, v.values[suction]);
  CtlCall c = ctl_cmd(e.caps, e.sheet, suction, 2);
  TEST_ASSERT_EQUAL_STRING("set_fan_speed", c.service.c_str());
  TEST_ASSERT_EQUAL_STRING("{\"fan_speed\":\"max_plus\"}", c.data.c_str());
  if (dock >= 0) TEST_ASSERT_EQUAL_STRING("return_to_base", ctl_cmd(e.caps, e.sheet, dock, 0).service.c_str());
  TEST_ASSERT_EQUAL_STRING("Max plus", ctl_option_label("max_plus").c_str());
}

void test_unavailable_and_bad_input() {
  Ent e(R"({"entity_id":"humidifier.h1","state":"unavailable","attributes":{"supported_features":1,"min_humidity":30,"max_humidity":80}})");
  const CtlView v = e.view();
  TEST_ASSERT_FALSE(v.available);
  TEST_ASSERT_EQUAL_STRING("Unavailable", v.sub.c_str());
  TEST_ASSERT_EQUAL_STRING("", ctl_cmd(e.caps, e.sheet, 7, 1).service.c_str());
  Ent l(R"({"entity_id":"light.x","state":"on","attributes":{}})");
  CtlSheet s;
  TEST_ASSERT_FALSE(ctl_sheet(l.caps, s));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_humidifier_sheet);
  RUN_TEST(test_humidifier_view);
  RUN_TEST(test_humidifier_off_has_no_target);
  RUN_TEST(test_humidifier_calls);
  RUN_TEST(test_fan_sheet_view_and_calls);
  RUN_TEST(test_vacuum_sheet_view_and_calls);
  RUN_TEST(test_unavailable_and_bad_input);
  return UNITY_END();
}
