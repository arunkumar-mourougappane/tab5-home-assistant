#pragma once
// The Home Assistant connection as the firmware uses it: one FreeRTOS task, pinned to core 0, runs the socket poll and
// hacore::HaSession. The UI task (core 1) never touches the socket. It reads through this class:
//
//   status()        connection state, whether the shown data is stale, failure counts
//   version()       a counter that changes whenever the store does; compare it to the last one you saw
//   take_changes()  ids that changed since the last call (deduplicated)
//   read(id, ...)   a copy of one entity's state, attributes and capabilities
//   call_service()  queue a service call; returns at once
//
// Locking: one mutex guards the store, the change set and the status copy. The task holds it only while a message is
// applied (a 26 KB snapshot takes about 30 ms, a diff well under 1 ms), never while connecting or sending. Reads from
// the UI hold it for a copy. Do not call read() or take_changes() from inside a state callback.
#include <Arduino.h>
#include <WiFiClient.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <atomic>
#include <deque>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "ha_link.h"
#include "ha_session.h"
#include "ws_client.h"

namespace hows {

class HaClient {
 public:
  struct Status {
    hacore::SessionState state = hacore::SessionState::Idle;
    hacore::SessionError error = hacore::SessionError::None;
    bool live = false;
    bool stale = false;          // not live, but earlier states are still held
    uint32_t attempts = 0;       // failed connection attempts since the last live
    uint32_t calls_failed = 0;   // service calls HA rejected since begin()
    char last_reject[48] = {};   // the error code of the latest one ("service_validation_error", "home_assistant_error", ...), never its message
  };

  ~HaClient() { stop(); }

  // `base_url` is what the user typed ("http://host:8123/"). False, and nothing starts, for a bad URL, https (not
  // supported yet), a missing token, an empty entity list, or a client that is already running.
  bool begin(const std::string& base_url, const std::string& token, const std::vector<std::string>& entity_ids, int core = 0, UBaseType_t priority = 1);
  void stop();
  // Drops the connection and reconnects at once with the backoff reset (for example after the entity list changed).
  void reconnect() { reconnect_ = true; }

  Status status() const;
  uint32_t version() const { return version_.load(); }
  std::vector<std::string> take_changes();
  bool read(const std::string& entity_id, hacore::EntityState& state, hacore::Capabilities* caps = nullptr) const;
  size_t entity_count() const;

  // Today's high and low for a weather entity, from its daily forecast. Set before begin(); empty for none. forecast() is false
  // until the first one arrives; `seq` changes with each update.
  void set_forecast_entity(const std::string& weather_id) { forecast_entity_ = weather_id; }
  bool forecast(hacore::Forecast& out) const;

  // Queues a call; false when the client is not running or 16 calls are already waiting. The task sends it when the
  // session is live and drops it otherwise: a panel must not replay a tap from minutes ago after a reconnect.
  bool call_service(const std::string& domain, const std::string& service, const std::string& entity_id, const std::string& data_json = "");

 private:
  struct Call {
    std::string domain, service, entity, data;
    uint32_t queued_at;
  };
  static void task_entry(void* self) { static_cast<HaClient*>(self)->run(); }
  void run();
  void deliver(const char* msg, size_t len);
  void publish_status();

  mutable SemaphoreHandle_t mu_ = nullptr;
  SemaphoreHandle_t done_ = nullptr;
  TaskHandle_t task_ = nullptr;
  std::atomic<bool> stop_{false};
  std::atomic<bool> reconnect_{false};
  std::atomic<uint32_t> version_{0};
  std::string forecast_entity_;
  hacore::Forecast forecast_;

  // Owned by the task once started. The store, changes_, calls_ and status_ are shared and guarded by mu_.
  WiFiClient tcp_;
  WsClient ws_;
  std::unique_ptr<HaWsLink> link_;
  hacore::StateStore store_;
  std::unique_ptr<hacore::HaSession> session_;
  std::set<std::string> changes_;
  std::deque<Call> calls_;
  Status status_;
  uint32_t calls_failed_ = 0;
  char last_reject_[48] = {};
};

}  // namespace hows
