#pragma once
// Connects hacore::HaSession to the Arduino network stack: Wi-Fi status from WiFi, the socket from a WsClient.
#include <WiFi.h>
#include <esp_random.h>

#include "ha_session.h"
#include "ws_client.h"

namespace hows {

class HaWsLink : public hacore::HaLink {
 public:
  HaWsLink(WsClient& ws, Client& tcp, const char* host, uint16_t port, const char* path = "/api/websocket")
      : ws_(ws), tcp_(tcp), host_(host), port_(port), path_(path) {}

  bool wifi_up() override { return WiFi.status() == WL_CONNECTED; }
  bool open() override { return ws_.connect(tcp_, host_.c_str(), port_, path_.c_str()); }
  void close() override { ws_.close(); tcp_.stop(); }
  bool send(const std::string& s) override { return ws_.send_text(s.c_str(), s.size()); }
  bool is_open() override { return ws_.connected(); }
  uint32_t now_ms() override { return millis(); }
  uint32_t random32() override { return esp_random(); }

 private:
  WsClient& ws_;
  Client& tcp_;
  String host_;
  uint16_t port_;
  String path_;
};

}  // namespace hows
