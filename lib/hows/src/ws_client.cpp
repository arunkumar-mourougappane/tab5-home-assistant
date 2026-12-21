#include "ws_client.h"

#include <esp_random.h>
#include <mbedtls/base64.h>
#include <mbedtls/sha1.h>

#include <vector>

namespace hows {
namespace {

const char kGuid[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

std::string base64(const uint8_t* p, size_t n) {
  unsigned char out[64];
  size_t olen = 0;
  mbedtls_base64_encode(out, sizeof out, &olen, p, n);
  return std::string((const char*)out, olen);
}

std::string accept_for(const std::string& key) {
  const std::string in = key + kGuid;
  uint8_t sha[20];
  mbedtls_sha1((const unsigned char*)in.data(), in.size(), sha);
  return base64(sha, sizeof sha);
}

std::string lower(std::string s) {
  for (char& c : s) c = (char)tolower((unsigned char)c);
  return s;
}

}  // namespace

bool WsClient::connect(Client& tcp, const char* host, uint16_t port, const char* path, uint32_t timeout_ms) {
  if (up_) close();
  tcp_ = &tcp;
  dec_.reset();
  err_ = "";
  if (!tcp.connect(host, port)) { err_ = "tcp connect failed"; return false; }

  uint8_t raw[16];
  esp_fill_random(raw, sizeof raw);
  const std::string key = base64(raw, sizeof raw);
  const std::string req = std::string("GET ") + path + " HTTP/1.1\r\nHost: " + host + ":" + std::to_string(port) +
                          "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + key + "\r\nSec-WebSocket-Version: 13\r\n\r\n";
  if (!write_all((const uint8_t*)req.data(), req.size())) { tcp.stop(); err_ = "handshake write failed"; return false; }

  // Read the response header up to the blank line, one byte at a time so nothing of the first frame is consumed.
  std::string head;
  const uint32_t t0 = millis();
  while (head.size() < 2048 && (head.size() < 4 || head.compare(head.size() - 4, 4, "\r\n\r\n") != 0)) {
    if (millis() - t0 > timeout_ms) { tcp.stop(); err_ = "handshake timeout"; return false; }
    if (!tcp.connected() && !tcp.available()) { err_ = "closed during handshake"; return false; }
    if (tcp.available() <= 0) { delay(1); continue; }
    head.push_back((char)tcp.read());
  }
  const std::string h = lower(head);
  if (h.rfind("http/1.1 101", 0) != 0) { tcp.stop(); err_ = "server did not upgrade"; return false; }
  const std::string want = lower(std::string("sec-websocket-accept: ") + accept_for(key));
  if (h.find(want) == std::string::npos) { tcp.stop(); err_ = "bad accept key"; return false; }
  up_ = true;
  return true;
}

void WsClient::poll() {
  if (!up_) return;
  uint8_t buf[2048];
  while (up_ && tcp_->available() > 0) {
    const int n = tcp_->read(buf, sizeof buf);
    if (n <= 0) break;
    const hacore::WsStatus s = dec_.feed(buf, (size_t)n, *this);
    if (s == hacore::WsStatus::TooBig) { close(1009); down("message too big"); return; }
    if (s == hacore::WsStatus::Protocol) { close(1002); down("protocol error"); return; }
  }
  if (up_ && !tcp_->connected() && tcp_->available() <= 0) down("connection lost");
}

bool WsClient::write_all(const uint8_t* p, size_t n) {
  size_t sent = 0;
  uint32_t last = millis();
  while (sent < n) {
    const size_t w = tcp_->write(p + sent, n - sent);
    if (w) { sent += w; last = millis(); continue; }
    if (!tcp_->connected() || millis() - last > 3000) return false;
    delay(1);
  }
  return true;
}

bool WsClient::send_text(const char* s, size_t n) {
  if (!up_) return false;
  uint8_t mask[4];
  esp_fill_random(mask, sizeof mask);
  std::vector<uint8_t> out;
  out.reserve(n + 14);
  hacore::ws_encode(1, (const uint8_t*)s, n, mask, out);
  if (write_all(out.data(), out.size())) return true;
  down("write failed");
  return false;
}

void WsClient::on_ping(const uint8_t* d, size_t n) {
  uint8_t mask[4];
  esp_fill_random(mask, sizeof mask);
  std::vector<uint8_t> out;
  hacore::ws_encode(10, d, n, mask, out);
  write_all(out.data(), out.size());
}

void WsClient::on_close(uint16_t code) {
  (void)code;
  down("server closed");
}

void WsClient::close(uint16_t code) {
  if (!up_) return;
  const uint8_t payload[2] = {(uint8_t)(code >> 8), (uint8_t)code};
  uint8_t mask[4];
  esp_fill_random(mask, sizeof mask);
  std::vector<uint8_t> out;
  hacore::ws_encode(8, payload, 2, mask, out);
  write_all(out.data(), out.size());
  down("closed");
}

void WsClient::down(const char* why) {
  if (!up_) return;
  up_ = false;
  err_ = why;
  tcp_->stop();
}

}  // namespace hows
