// Heap cost of connecting, failing to connect and reconnecting to Home Assistant, on its own and with the panel's allocator
// flags (-DJSON_PSRAM -DNEW_PSRAM -DTASK_PSRAM). A throwaway check, env:connheap.
//
// Why: during the 24 h soak the panel's internal heap stepped down across Home Assistant outages (largest free block 111, 105,
// 105, 85 KB) and the cost did not follow the number of failed connects. Earlier reconnect checks cut a live socket or switched
// Wi-Fi off; none connected to a host that answers with a reset. This runs each part of the path alone, N times, and says what each
// iteration costs, after a warm-up of three so that one-time allocations are not counted as a slope.
//
//   1. fail_raw   one WiFiClient, connect to a closed port on the Home Assistant host (the host resets it), N times
//   2. fail_ws    the same through WsClient::connect (the panel's own path)
//   3. ws_ok      WsClient::connect to the real port, wait for the first frame, close, N times (no token sent)
//   4. session    the real HaClient (token, a few dozen entity ids), reconnect() N times, each waited out to live
//
// Serial only; numbers only: no address, name, token or entity id is printed. Internal heap only (8-bit capable, internal), the
// same measure as the soak heartbeat, plus the block counts that show fragmentation.
#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <M5Unified.h>
#include <WiFi.h>
#include <esp_heap_caps.h>

#include <string>
#include <vector>

#include "applog.h"
#include "ha_client.h"
#include "secrets.h"
#include "url.h"
#include "ws_client.h"

namespace {

struct Heap {
  size_t free, largest, low, allocated, blocks;
};

Heap heap_now() {
  multi_heap_info_t i;
  heap_caps_get_info(&i, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  return {i.total_free_bytes, i.largest_free_block, i.minimum_free_bytes, i.allocated_blocks, i.free_blocks};
}

constexpr int kWarm = 3;

// Runs `step` kWarm + n times; the first kWarm are the warm-up. `step` returns false when an iteration did not do what was meant.
template <class F>
void phase(const char* name, int n, F step) {
  delay(500);
  const Heap h0 = heap_now();
  Heap hw = h0;
  std::vector<int> free_after;
  int bad = 0;
  for (int i = 0; i < kWarm + n; i++) {
    if (!step(i)) bad++;
    delay(300);   // let sockets close and the stack settle before reading
    const Heap h = heap_now();
    free_after.push_back((int)h.free);
    if (i == kWarm - 1) hw = h;
  }
  const Heap h1 = heap_now();
  const int steady = n > 0 ? ((int)h1.free - (int)hw.free) / n : 0;
  LOGI("conn", "phase %s n=%d (+%d warm-up), iterations that did not do as meant %d", name, n, kWarm, bad);
  LOGI("conn", "  free     %u -> %u after warm-up -> %u end   (warm-up %+d B, then %+d B per iteration, net %+d B)", (unsigned)h0.free,
       (unsigned)hw.free, (unsigned)h1.free, (int)hw.free - (int)h0.free, steady, (int)h1.free - (int)h0.free);
  LOGI("conn", "  largest  %u -> %u -> %u   lowest ever %u -> %u   allocated blocks %u -> %u -> %u   free blocks %u -> %u -> %u", (unsigned)h0.largest,
       (unsigned)hw.largest, (unsigned)h1.largest, (unsigned)h0.low, (unsigned)h1.low, (unsigned)h0.allocated, (unsigned)hw.allocated,
       (unsigned)h1.allocated, (unsigned)h0.blocks, (unsigned)hw.blocks, (unsigned)h1.blocks);
  std::string line = "  free after each iteration:";
  for (int v : free_after) line += " " + std::to_string(v);
  LOGI("conn", "%s", line.c_str());
}

hacore::HaUrl g_url;
WiFiClient g_tcp;
hows::WsClient g_ws;
int g_frames = 0;

// The first ids of Home Assistant's states, for the real session (the panel subscribes to its profile's ids; any are fine here).
std::vector<std::string> some_ids(size_t want) {
  std::vector<std::string> ids;
  HTTPClient http;
  http.setTimeout(8000);
  http.begin(String(HA_URL) + "api/states");
  http.addHeader("Authorization", String("Bearer ") + HA_TOKEN);
  if (http.GET() == 200) {
    JsonDocument filter;
    filter[0]["entity_id"] = true;
    JsonDocument doc;
    if (!deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter)))
      for (JsonObject o : doc.as<JsonArray>()) {
        if (ids.size() >= want) break;
        ids.emplace_back(o["entity_id"].as<const char*>());
      }
  }
  http.end();
  return ids;
}

}  // namespace

void setup() {
  applog::begin();
  auto cfg = M5.config();
  M5.begin(cfg);   // powers the radio module
  delay(1000);

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID_VALUE, WIFI_PASS_VALUE);
  const uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) delay(100);
  LOGI("conn", "station %s after %u ms, signal %d dBm", WiFi.status() == WL_CONNECTED ? "joined" : "NOT JOINED", (unsigned)(millis() - t0),
       WiFi.status() == WL_CONNECTED ? (int)WiFi.RSSI() : 0);
  if (WiFi.status() != WL_CONNECTED || !hacore::parse_ha_url(HA_URL, g_url)) { LOGI("conn", "cannot run: no Wi-Fi or a bad address"); return; }

  const std::vector<std::string> ids = some_ids(40);
  LOGI("conn", "entity ids for the session phase: %u", (unsigned)ids.size());
  g_ws.on_message([](const char*, size_t) { g_frames++; });
  const Heap start = heap_now();
  LOGI("conn", "start: free %u, largest %u, lowest %u, allocated blocks %u, free blocks %u", (unsigned)start.free, (unsigned)start.largest,
       (unsigned)start.low, (unsigned)start.allocated, (unsigned)start.blocks);

  // 1. a reset from a closed port, straight through the Arduino client
  phase("fail_raw", 40, [](int) { const bool up = g_tcp.connect(g_url.host.c_str(), 1); g_tcp.stop(); return !up; });

  // 2. the same through the panel's WebSocket client
  phase("fail_ws", 40, [](int) { const bool up = g_ws.connect(g_tcp, g_url.host.c_str(), 1, "/api/websocket"); g_tcp.stop(); return !up; });

  // 3. a good connect and upgrade, the first frame (auth_required), and a close
  phase("ws_ok", 40, [](int) {
    g_frames = 0;
    if (!g_ws.connect(g_tcp, g_url.host.c_str(), g_url.port, "/api/websocket")) { g_tcp.stop(); return false; }
    const uint32_t t = millis();
    while (g_frames == 0 && millis() - t < 2000) { g_ws.poll(); delay(5); }
    g_ws.close();
    g_tcp.stop();
    return g_frames > 0;
  });

  // 4. the whole thing: real session with a token, a snapshot, and reconnect() each time
  if (ids.size() >= 5) {
    static hows::HaClient client;
    const bool began = client.begin(HA_URL, HA_TOKEN, ids);
    LOGI("conn", "session begin %s", began ? "ok" : "FAILED");
    if (began) {
      uint32_t w = millis();
      while (!client.status().live && millis() - w < 20000) delay(50);
      LOGI("conn", "session live after %u ms, entities %u", (unsigned)(millis() - w), (unsigned)client.entity_count());
      uint32_t slowest = 0, version_moves = 0;
      phase("session", 25, [&](int) {
        const uint32_t v0 = client.version();
        client.reconnect();
        const uint32_t s = millis();
        bool dropped = false;
        while (millis() - s < 3000) { if (!client.status().live) { dropped = true; break; } delay(10); }   // it must be seen to go down
        const uint32_t down_at = millis();
        while (!client.status().live && millis() - down_at < 20000) delay(20);
        const uint32_t took = millis() - down_at;
        if (took > slowest) slowest = took;
        delay(1500);   // let the snapshot land
        version_moves += client.version() - v0;
        return dropped && client.status().live;
      });
      LOGI("conn", "session: version moved %u times in all (state changes and applied snapshots)", (unsigned)version_moves);
      LOGI("conn", "session: slowest down-to-live %u ms, entities %u", (unsigned)slowest, (unsigned)client.entity_count());
      client.stop();
      phase("after_stop", 0, [](int) { return true; });
    }
  } else {
    LOGI("conn", "session phase skipped: %u entity ids", (unsigned)ids.size());
  }
  const Heap end = heap_now();
  LOGI("conn", "SUMMARY free %u -> %u, largest %u -> %u, lowest ever %u -> %u", (unsigned)start.free, (unsigned)end.free, (unsigned)start.largest,
       (unsigned)end.largest, (unsigned)start.low, (unsigned)end.low);
}

void loop() { delay(1000); }
