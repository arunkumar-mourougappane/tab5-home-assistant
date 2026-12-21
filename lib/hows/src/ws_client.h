#pragma once
// A small WebSocket client for Home Assistant on a LAN. links2004/WebSockets was tried first: it closes the
// connection on any frame over 15 KB, and HA sends the 41 KB device registry as one frame.
//
// One task owns the client: connect(), poll() and send_text() are not thread-safe against each other.
// Plain TCP only for now; give it a WiFiClientSecure for wss.
#include <Arduino.h>
#include <Client.h>

#include <functional>
#include <string>

#include "wsframe.h"

namespace hows {

class WsClient : private hacore::WsSink {
 public:
  using MessageFn = std::function<void(const char* msg, size_t len)>;   // msg is valid only during the call

  explicit WsClient(size_t max_message = 512 * 1024) : dec_(max_message) {}

  // Opens the connection and does the HTTP upgrade, blocking up to `timeout_ms`. The server's accept key is checked.
  bool connect(Client& tcp, const char* host, uint16_t port, const char* path, uint32_t timeout_ms = 5000);

  // Reads what has arrived and calls the handler for each complete message. Answers pings. Cheap when idle.
  void poll();

  bool send_text(const char* s, size_t n);
  bool send_text(const String& s) { return send_text(s.c_str(), s.length()); }
  void close(uint16_t code = 1000);

  bool connected() const { return up_; }
  void on_message(MessageFn f) { fn_ = std::move(f); }
  // Why the last connection ended: "" while up, else a short reason.
  const char* last_error() const { return err_; }

 private:
  void on_text(const char* d, size_t n) override { if (fn_) fn_(d, n); }
  void on_ping(const uint8_t* d, size_t n) override;
  void on_close(uint16_t code) override;
  bool write_all(const uint8_t* p, size_t n);
  void down(const char* why);

  Client* tcp_ = nullptr;
  hacore::WsDecoder dec_;
  MessageFn fn_;
  bool up_ = false;
  const char* err_ = "";
};

}  // namespace hows
