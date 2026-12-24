#include "ha_client.h"

#include "applog.h"
#include "logline.h"
#include "url.h"

#ifdef TASK_PSRAM
#include <esp_heap_caps.h>
#include <freertos/idf_additions.h>
#endif

namespace hows {
namespace {

struct Lock {
  SemaphoreHandle_t m;
  explicit Lock(SemaphoreHandle_t mu) : m(mu) { xSemaphoreTake(m, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(m); }
};

constexpr size_t kMaxQueuedCalls = 16;
constexpr uint32_t kCallMaxAgeMs = 3000;   // a call older than this when the session finally is live is dropped

}  // namespace

bool HaClient::begin(const std::string& base_url, const std::string& token, const std::vector<std::string>& entity_ids, int core, UBaseType_t priority) {
  if (task_) return false;
  hacore::HaUrl url;
  if (!hacore::parse_ha_url(base_url, url) || url.tls) return false;   // wss needs WiFiClientSecure; not wired yet
  if (token.empty() || entity_ids.empty()) return false;

  if (!mu_) mu_ = xSemaphoreCreateMutex();
  if (!done_) done_ = xSemaphoreCreateBinary();
  if (!mu_ || !done_) return false;

  store_.clear();
  changes_.clear();
  calls_.clear();
  status_ = Status{};
  calls_failed_ = 0;
  stop_ = false;

  link_.reset(new HaWsLink(ws_, tcp_, url.host.c_str(), url.port));
  session_.reset(new hacore::HaSession(*link_, store_));
  // This callback runs inside deliver(), which already holds mu_.
  session_->on_changed([this](const std::vector<std::string>& ids) {
    for (const std::string& id : ids) changes_.insert(id);
    version_++;
  });
  session_->on_state([this](hacore::SessionState) { version_++; });
  session_->set_forecast(forecast_entity_);
  session_->on_forecast([this](const hacore::Forecast& f) { forecast_ = f; version_++; });   // inside deliver(), which holds mu_
  session_->on_call_result([this](uint32_t, bool ok, const std::string& code, const std::string& message) {
    if (ok) return;
    calls_failed_++;
    snprintf(last_reject_, sizeof last_reject_, "%s", code.c_str());
    version_++;   // the open sheet hears of it through the status
    LOGW("live", "Home Assistant rejected a service call: %s: %s", code.empty() ? "(no code)" : code.c_str(), hacore::redact_entity_ids(message).c_str());
  });
  ws_.on_message([this](const char* m, size_t n) { deliver(m, n); });
  if (!session_->begin(token, entity_ids)) return false;

#ifdef TASK_PSRAM
  // The 16 KB stack in PSRAM (a task with an external stack must not call flash functions; this one only does network and JSON).
  const BaseType_t made = xTaskCreatePinnedToCoreWithCaps(task_entry, "ha", 16384, this, priority, &task_, core, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
  const BaseType_t made = xTaskCreatePinnedToCore(task_entry, "ha", 16384, this, priority, &task_, core);
#endif
  if (made != pdPASS) {
    task_ = nullptr;
    return false;
  }
  return true;
}

void HaClient::stop() {
  if (!task_) return;
  stop_ = true;
  xSemaphoreTake(done_, pdMS_TO_TICKS(12000));   // the task may be inside a blocking connect (5 s)
#ifdef TASK_PSRAM
  // A task made with a stack of its own is deleted from outside, once it has parked itself (see run()).
  for (int i = 0; i < 100 && eTaskGetState(task_) != eSuspended; i++) vTaskDelay(pdMS_TO_TICKS(1));
  vTaskDeleteWithCaps(task_);
#endif
  task_ = nullptr;
  session_.reset();
  link_.reset();
}

void HaClient::deliver(const char* msg, size_t len) {
  Lock l(mu_);
  session_->on_message(msg, len);
}

void HaClient::publish_status() {
  Lock l(mu_);
  status_.state = session_->state();
  status_.error = session_->error();
  status_.live = session_->live();
  status_.stale = session_->stale();
  status_.attempts = session_->attempts();
  status_.calls_failed = calls_failed_;
  snprintf(status_.last_reject, sizeof status_.last_reject, "%s", last_reject_);
}

void HaClient::run() {
  while (!stop_) {
    // Calls first, so a tap is sent before the next block on the socket.
    for (int i = 0; i < 4; i++) {
      Call c;
      {
        Lock l(mu_);
        if (calls_.empty()) break;
        c = std::move(calls_.front());
        calls_.pop_front();
      }
      if (millis() - c.queued_at <= kCallMaxAgeMs) session_->call_service(c.domain, c.service, c.entity, c.data);
    }
    if (reconnect_.exchange(false)) session_->restart();
    ws_.poll();
    session_->tick();
    publish_status();
    vTaskDelay(pdMS_TO_TICKS(5));
  }
  session_->stop();
  {
    Lock l(mu_);
    status_ = Status{};
  }
  xSemaphoreGive(done_);
#ifdef TASK_PSRAM
  vTaskSuspend(nullptr);   // stop() deletes this task and frees its stack
#else
  vTaskDelete(nullptr);
#endif
}

HaClient::Status HaClient::status() const {
  if (!mu_) return Status{};
  Lock l(mu_);
  return status_;
}

std::vector<std::string> HaClient::take_changes() {
  if (!mu_) return {};
  Lock l(mu_);
  std::vector<std::string> out(changes_.begin(), changes_.end());
  changes_.clear();
  return out;
}

bool HaClient::read(const std::string& id, hacore::EntityState& state, hacore::Capabilities* caps) const {
  if (!mu_) return false;
  Lock l(mu_);
  const hacore::EntityState* e = store_.find(id);
  if (!e) return false;
  state = *e;
  if (caps) hacore::capabilities_of(id, e->state, e->attrs.as<JsonObjectConst>(), *caps);
  return true;
}

bool HaClient::forecast(hacore::Forecast& out) const {
  if (!mu_) return false;
  Lock l(mu_);
  out = forecast_;
  return forecast_.valid;
}

size_t HaClient::entity_count() const {
  if (!mu_) return 0;
  Lock l(mu_);
  return store_.size();
}

bool HaClient::call_service(const std::string& domain, const std::string& service, const std::string& entity_id, const std::string& data_json) {
  if (!mu_ || !task_) return false;
  Lock l(mu_);
  if (calls_.size() >= kMaxQueuedCalls) return false;
  calls_.push_back({domain, service, entity_id, data_json, millis()});
  return true;
}

}  // namespace hows
