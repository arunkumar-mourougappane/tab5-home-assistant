#include "ha_session.h"

#include <ArduinoJson.h>

#include "json_alloc.h"

#include <cmath>
#include <cstring>

namespace hacore {

bool HaSession::begin(const std::string& token, const std::vector<std::string>& entity_ids) {
  if (entity_ids.empty() || token.empty()) return false;
  if (state_ != SessionState::Idle) link_.close();
  token_ = token;
  ids_ = entity_ids;
  attempt_ = 0;
  err_ = SessionError::None;
  set_state(SessionState::WaitWifi);   // the first tick connects if Wi-Fi is up
  return true;
}

void HaSession::stop() {
  if (state_ != SessionState::Idle) link_.close();
  err_ = SessionError::None;
  set_state(SessionState::Idle);
}

void HaSession::set_token(const std::string& token) {
  if (token.empty()) return;
  token_ = token;
  restart();
}

void HaSession::restart() {
  if (state_ == SessionState::Idle) return;
  link_.close();
  attempt_ = 0;
  err_ = SessionError::None;
  set_state(SessionState::WaitWifi);
}

uint32_t HaSession::retry_in_ms() const {
  if (state_ != SessionState::Backoff) return 0;
  const uint32_t waited = link_.now_ms() - since_;
  return waited >= delay_ ? 0 : delay_ - waited;
}

void HaSession::set_state(SessionState s) {
  if (s == state_) return;
  state_ = s;
  since_ = link_.now_ms();
  if (state_fn_) state_fn_(s);
}

uint32_t HaSession::backoff_for(uint32_t attempt) {
  uint64_t d = (uint64_t)cfg_.backoff_min_ms << (attempt < 16 ? attempt : 16);
  if (d > cfg_.backoff_max_ms) d = cfg_.backoff_max_ms;
  if (cfg_.jitter_pct) {
    const uint32_t span = 2 * cfg_.jitter_pct + 1;                      // 100-j .. 100+j
    d = d * (100 - cfg_.jitter_pct + link_.random32() % span) / 100;
  }
  return d < 1 ? 1 : (uint32_t)d;
}

void HaSession::fail(SessionError e) {
  link_.close();
  err_ = e;
  delay_ = backoff_for(attempt_);
  attempt_++;
  set_state(SessionState::Backoff);
  since_ = link_.now_ms();
}

void HaSession::lose_wifi() {
  link_.close();
  err_ = SessionError::WifiDown;
  set_state(SessionState::WaitWifi);
}

void HaSession::connect_now() {
  if (!link_.open()) { fail(SessionError::ConnectFailed); return; }
  id_ = 0;
  sub_id_ = 0;
  fc_id_ = 0;
  ping_out_ = false;
  snapshot_ = false;
  err_ = SessionError::None;
  set_state(SessionState::Auth);
  since_ = last_ping_ = link_.now_ms();   // open() may have taken seconds; time the handshake from its end
}

void HaSession::send_subscribe() {
  JsonDocument d;
  sub_id_ = next_id();
  d["id"] = sub_id_;
  d["type"] = "subscribe_entities";
  JsonArray a = d["entity_ids"].to<JsonArray>();
  for (const std::string& id : ids_) a.add(id);
  std::string s;
  serializeJson(d, s);
  send_json(s);
}

void HaSession::send_forecast_subscribe() {
  if (fc_entity_.empty()) return;
  JsonDocument d;
  fc_id_ = next_id();
  d["id"] = fc_id_;
  d["type"] = "weather/subscribe_forecast";
  d["forecast_type"] = "daily";
  d["entity_id"] = fc_entity_;
  std::string s;
  serializeJson(d, s);
  send_json(s);
}

// {"id":N,"type":"event","event":{"type":"daily","forecast":[{"datetime":..,"temperature":52,"templow":38,..},..]}}: the first
// entry is today's.
void HaSession::apply_forecast(const char* msg, size_t len) {
  PsDoc filter, doc;
  filter["event"]["forecast"][0]["temperature"] = true;
  filter["event"]["forecast"][0]["templow"] = true;
  if (deserializeJson(doc, msg, len, DeserializationOption::Filter(filter))) return;
  JsonVariantConst first = doc["event"]["forecast"][0];
  if (!first["temperature"].is<double>() && !first["temperature"].is<int>()) return;
  Forecast f;
  f.valid = true;
  f.high = (int)std::lround(first["temperature"].as<double>());
  f.has_low = first["templow"].is<double>() || first["templow"].is<int>();
  if (f.has_low) f.low = (int)std::lround(first["templow"].as<double>());
  f.seq = forecast_.seq + 1;
  forecast_ = f;
  if (forecast_fn_) forecast_fn_(forecast_);
}

uint32_t HaSession::call_service(const std::string& domain, const std::string& service, const std::string& entity_id, const std::string& data_json) {
  if (state_ != SessionState::Live || domain.empty() || service.empty() || entity_id.empty()) return 0;
  JsonDocument data;
  if (!data_json.empty() && (deserializeJson(data, data_json) || !data.is<JsonObject>())) return 0;
  JsonDocument d;
  const uint32_t id = next_id();
  d["id"] = id;
  d["type"] = "call_service";
  d["domain"] = domain;
  d["service"] = service;
  if (!data.isNull()) d["service_data"] = data;
  d["target"]["entity_id"] = entity_id;
  std::string s;
  serializeJson(d, s);
  send_json(s);
  return id;
}

void HaSession::tick() {
  const uint32_t now = link_.now_ms();
  switch (state_) {
    case SessionState::Idle:
    case SessionState::AuthFailed:
      return;
    case SessionState::WaitWifi:
      if (link_.wifi_up()) connect_now();
      return;
    case SessionState::Backoff:
      if (!link_.wifi_up()) { set_state(SessionState::WaitWifi); return; }
      if (now - since_ >= delay_) connect_now();
      return;
    default: break;   // Auth, Subscribing, Live
  }

  if (!link_.wifi_up()) { lose_wifi(); return; }
  if (!link_.is_open()) { fail(SessionError::ConnectionLost); return; }

  if (state_ == SessionState::Auth && now - since_ > cfg_.auth_timeout_ms) { fail(SessionError::AuthTimeout); return; }
  if (state_ == SessionState::Subscribing && now - since_ > cfg_.subscribe_timeout_ms) { fail(SessionError::SubscribeTimeout); return; }
  if (state_ == SessionState::Live) {
    if (ping_out_ && now - ping_sent_ > cfg_.pong_timeout_ms) { fail(SessionError::PongTimeout); return; }
    if (!ping_out_ && now - last_ping_ >= cfg_.ping_interval_ms) {
      JsonDocument d;
      d["id"] = next_id();
      d["type"] = "ping";
      std::string s;
      serializeJson(d, s);
      send_json(s);
      last_ping_ = ping_sent_ = now;
      ping_out_ = true;
    }
  }
}

void HaSession::on_message(const char* msg, size_t len) {
  if (!msg || (state_ != SessionState::Auth && state_ != SessionState::Subscribing && state_ != SessionState::Live)) return;

  PsDoc filter, doc;
  filter["type"] = true;
  filter["id"] = true;
  filter["success"] = true;
  filter["error"]["code"] = true;
  filter["error"]["message"] = true;
  if (deserializeJson(doc, msg, DeserializationOption::Filter(filter))) return;
  const char* type = doc["type"] | "";

  // Any traffic proves the link is alive, so it answers an outstanding ping as well as a pong does.
  ping_out_ = false;
  last_ping_ = link_.now_ms();

  if (!strcmp(type, "auth_required")) {
    if (state_ != SessionState::Auth) return;
    JsonDocument d;
    d["type"] = "auth";
    d["access_token"] = token_;
    std::string s;
    serializeJson(d, s);
    send_json(s);
  } else if (!strcmp(type, "auth_ok")) {
    if (state_ != SessionState::Auth) return;
    set_state(SessionState::Subscribing);
    send_subscribe();
  } else if (!strcmp(type, "auth_invalid")) {
    link_.close();
    err_ = SessionError::AuthInvalid;
    set_state(SessionState::AuthFailed);
  } else if (!strcmp(type, "result")) {
    const uint32_t rid = doc["id"] | 0u;
    if (rid == sub_id_ && sub_id_ != 0) {
      if (!(doc["success"] | false)) fail(SessionError::SubscribeFailed);
    } else if (rid == fc_id_ && fc_id_ != 0) {
      // the forecast subscription: a refusal (an entity without forecasts) only means there is none
    } else if (rid != 0 && call_fn_) {
      std::string message = doc["error"]["message"] | "";
      if (message.size() > 200) message.resize(200);
      call_fn_(rid, doc["success"] | false, std::string(doc["error"]["code"] | ""), message);
    }
  } else if (!strcmp(type, "event")) {
    if (fc_id_ != 0 && (doc["id"] | 0u) == fc_id_) { apply_forecast(msg, len); return; }
    if ((doc["id"] | 0u) != sub_id_ || sub_id_ == 0) return;
    if (!snapshot_) {
      store_.clear();   // the first event of a connection is the whole picture: drop what the last connection left
      snapshot_ = true;
    }
    std::vector<std::string> changed;
    if (store_.apply_event(msg, &changed) && !changed.empty() && changed_) changed_(changed);
    if (state_ == SessionState::Subscribing) {
      attempt_ = 0;   // a connection that got this far is healthy: the next failure starts the backoff over
      set_state(SessionState::Live);
      send_forecast_subscribe();
    }
  }
}

}  // namespace hacore
