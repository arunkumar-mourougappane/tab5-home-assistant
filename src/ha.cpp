#include "ha.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>

#include <map>

#include "config.h"
#include "secrets.h"

namespace {

struct Call {
  char domain[24];
  char service[32];
  char entity[96];
};

std::map<String, Entity> g_states;
SemaphoreHandle_t g_lock;
QueueHandle_t g_queue;
volatile bool g_online = false;
volatile uint32_t g_version = 0;

void addAuth(HTTPClient& http) {
  http.addHeader("Authorization", String("Bearer ") + HA_TOKEN);
}

bool fetchAll() {
  HTTPClient http;
  http.useHTTP10(true);  // no chunked encoding
  http.setTimeout(8000);
  if (!http.begin(String(HA_URL) + "api/states")) return false;
  addAuth(http);
  int code = http.GET();
  if (code != 200) {
    log_w("GET /api/states -> %d", code);
    http.end();
    return false;
  }
  String body = http.getString();  // ~150KB; lands in PSRAM
  http.end();

  JsonDocument filter;
  filter[0]["entity_id"] = true;
  filter[0]["state"] = true;
  filter[0]["attributes"]["temperature"] = true;
  filter[0]["attributes"]["media_title"] = true;

  JsonDocument doc;
  DeserializationError err =
      deserializeJson(doc, body, DeserializationOption::Filter(filter));
  if (err) {
    log_w("JSON parse failed: %s", err.c_str());
    return false;
  }

  std::map<String, Entity> next;
  for (JsonObject o : doc.as<JsonArray>()) {
    Entity e;
    e.known = true;
    e.state = o["state"].as<String>();
    e.title = o["attributes"]["media_title"] | "";
    if (o["attributes"]["temperature"].is<float>())
      e.temp = o["attributes"]["temperature"].as<float>();
    next[o["entity_id"].as<String>()] = e;
  }
  xSemaphoreTake(g_lock, portMAX_DELAY);
  g_states.swap(next);
  xSemaphoreGive(g_lock);
  g_version = g_version + 1;
  return true;
}

void doCall(const Call& c) {
  HTTPClient http;
  http.setTimeout(8000);
  if (!http.begin(String(HA_URL) + "api/services/" + c.domain + "/" + c.service)) return;
  addAuth(http);
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(String("{\"entity_id\":\"") + c.entity + "\"}");
  if (code != 200) log_w("service %s.%s -> %d", c.domain, c.service, code);
  http.end();
}

void worker(void*) {
  uint32_t lastPoll = 0;
  bool refresh = true;
  for (;;) {
    Call c;
    if (xQueueReceive(g_queue, &c, pdMS_TO_TICKS(250)) == pdTRUE) {
      if (WiFi.status() == WL_CONNECTED) {
        doCall(c);
        vTaskDelay(pdMS_TO_TICKS(300));  // let HA settle before re-reading
        refresh = true;
      }
    }
    if (WiFi.status() != WL_CONNECTED) {
      g_online = false;
      continue;
    }
    if (refresh || millis() - lastPoll > POLL_MS) {
      g_online = fetchAll();
      lastPoll = millis();
      refresh = false;
    }
  }
}

}  // namespace

namespace ha {

void begin() {
  g_lock = xSemaphoreCreateMutex();
  g_queue = xQueueCreate(8, sizeof(Call));
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID_VALUE, WIFI_PASS_VALUE);
  configTzTime(TZ_POSIX, "pool.ntp.org", "time.nist.gov");
  // Core 0 keeps network I/O off the core that runs loop() and touch.
  xTaskCreatePinnedToCore(worker, "ha", 16384, nullptr, 1, nullptr, 0);
}

Entity get(const char* entityId) {
  Entity e;
  xSemaphoreTake(g_lock, portMAX_DELAY);
  auto it = g_states.find(entityId);
  if (it != g_states.end()) e = it->second;
  xSemaphoreGive(g_lock);
  return e;
}

void call(const char* domain, const char* service, const char* entityId) {
  Call c{};
  strlcpy(c.domain, domain, sizeof(c.domain));
  strlcpy(c.service, service, sizeof(c.service));
  strlcpy(c.entity, entityId, sizeof(c.entity));
  xQueueSend(g_queue, &c, 0);  // drop if the queue is full
}

bool online() { return g_online; }
uint32_t version() { return g_version; }

}  // namespace ha
