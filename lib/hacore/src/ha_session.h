#pragma once
// The Home Assistant connection as a state machine: wait for Wi-Fi, open the socket, authenticate, subscribe to the
// profile's entities, stay live, and come back after any failure with exponential backoff. It owns no socket and no
// clock. A HaLink supplies both, so the whole thing runs on the host against a scripted link.
//
//   WaitWifi -> (Backoff) -> Auth -> Subscribing -> Live
//        ^          ^           \________________/    |
//        |          '---- any failure, 1 2 4 8 16 30 30 .. s (+-20%) ----'
//        '---- Wi-Fi lost at any point (no attempts are counted while it is down)
//   AuthFailed: the token was refused. It is not retried; set_token() or restart() resumes.
//
// The last known states are kept while the link is down (see stale()), and replaced as a whole by the next
// snapshot, so an entity deleted during the outage does not linger.
//
// One task owns a session: tick() and on_message() must not run concurrently.
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "state_store.h"

namespace hacore {

struct HaLink {
  virtual ~HaLink() = default;
  virtual bool wifi_up() = 0;
  virtual bool open() = 0;                       // TCP connect and WebSocket upgrade; may block for seconds
  virtual void close() = 0;
  virtual bool send(const std::string& text) = 0;
  virtual bool is_open() = 0;                    // false once the peer or the network has gone
  virtual uint32_t now_ms() = 0;                 // wraps at 2^32; the session only takes differences
  virtual uint32_t random32() { return 0; }      // for jitter
};

enum class SessionState { Idle, WaitWifi, Backoff, Auth, Subscribing, Live, AuthFailed };

enum class SessionError { None, WifiDown, ConnectFailed, AuthTimeout, AuthInvalid, SubscribeFailed, SubscribeTimeout, ConnectionLost, PongTimeout };

// Today's high and low from a weather entity's daily forecast (`weather/subscribe_forecast`), in the entity's own unit.
struct Forecast {
  bool valid = false;
  bool has_low = false;
  int high = 0, low = 0;
  uint32_t seq = 0;   // changes with every update
};

struct SessionConfig {
  uint32_t backoff_min_ms = 1000, backoff_max_ms = 30000;
  uint32_t auth_timeout_ms = 10000;        // from open to auth_ok
  uint32_t subscribe_timeout_ms = 10000;   // from auth_ok to the first snapshot
  uint32_t ping_interval_ms = 20000;
  uint32_t pong_timeout_ms = 10000;        // an unanswered ping this long means the link is dead
  uint32_t jitter_pct = 20;                // each backoff is scaled by 100 +- jitter_pct percent
};

class HaSession {
 public:
  using ChangedFn = std::function<void(const std::vector<std::string>& ids)>;
  using StateFn = std::function<void(SessionState)>;
  // A service call's reply: its id, whether it succeeded, and HA's error code when it did not ("" otherwise).
  using CallResultFn = std::function<void(uint32_t id, bool ok, const std::string& code, const std::string& message)>;   // code and message are empty on success
  using ForecastFn = std::function<void(const Forecast&)>;

  HaSession(HaLink& link, StateStore& store, SessionConfig cfg = {}) : link_(link), store_(store), cfg_(cfg) {}

  // Starts (or restarts) the session. False, and nothing starts, when `entity_ids` is empty: subscribing to nothing
  // would not mean "everything" and the panel must not guess. The token is kept in memory only and never logged.
  bool begin(const std::string& token, const std::vector<std::string>& entity_ids);
  void stop();                                  // closes the link; back to Idle
  void set_token(const std::string& token);     // after AuthFailed; reconnects at once
  void restart();                               // drop the connection and reconnect at once, backoff reset

  void tick();                                  // call every ~100 ms or faster
  void on_message(const char* msg, size_t len); // the transport's text frames, in order

  void on_changed(ChangedFn f) { changed_ = std::move(f); }
  void on_state(StateFn f) { state_fn_ = std::move(f); }
  void on_call_result(CallResultFn f) { call_fn_ = std::move(f); }
  // A weather entity whose daily forecast is wanted. Subscribed each time the session goes live; the last forecast is kept while
  // reconnecting. An entity without forecast support makes the subscription fail, which is ignored.
  void set_forecast(const std::string& weather_id) { fc_entity_ = weather_id; }
  void on_forecast(ForecastFn f) { forecast_fn_ = std::move(f); }
  const Forecast& forecast() const { return forecast_; }

  // Sends `{"type":"call_service",...,"target":{"entity_id":..}}`. Returns the message id, or 0 when nothing was sent: not
  // live, no entity, or `data_json` is not a JSON object ("" means no service data). The panel does not change its
  // own state: it waits for the state event HA sends back, so the screen only shows what HA reports.
  uint32_t call_service(const std::string& domain, const std::string& service, const std::string& entity_id, const std::string& data_json = "");

  SessionState state() const { return state_; }
  SessionError error() const { return err_; }   // why the last connection ended; None while Live
  bool live() const { return state_ == SessionState::Live; }
  // Data is shown but may be out of date: not Live, yet a snapshot from an earlier connection is held.
  bool stale() const { return state_ != SessionState::Live && store_.size() > 0; }
  uint32_t attempts() const { return attempt_; }        // failures since the last Live
  uint32_t retry_in_ms() const;                         // 0 unless Backoff

 private:
  void set_state(SessionState s);
  void fail(SessionError e);                    // close, then Backoff
  void lose_wifi();
  void connect_now();
  uint32_t backoff_for(uint32_t attempt);
  uint32_t next_id() { return ++id_; }
  void send_json(const std::string& s) { link_.send(s); }
  void send_subscribe();

  HaLink& link_;
  StateStore& store_;
  SessionConfig cfg_;
  ChangedFn changed_;
  StateFn state_fn_;
  CallResultFn call_fn_;
  ForecastFn forecast_fn_;
  std::string fc_entity_;
  uint32_t fc_id_ = 0;
  Forecast forecast_;
  void send_forecast_subscribe();
  void apply_forecast(const char* msg, size_t len);

  std::string token_;
  std::vector<std::string> ids_;
  SessionState state_ = SessionState::Idle;
  SessionError err_ = SessionError::None;
  uint32_t since_ = 0;          // when the current state began
  uint32_t delay_ = 0;          // Backoff length
  uint32_t attempt_ = 0;
  uint32_t id_ = 0;             // last message id used on this connection
  uint32_t sub_id_ = 0;
  uint32_t last_ping_ = 0;
  uint32_t ping_sent_ = 0;      // when an unanswered ping went out; 0 when none
  bool ping_out_ = false;
  bool snapshot_ = false;
};

}  // namespace hacore
