#pragma once
// WebSocket framing (RFC 6455) without any socket: a decoder fed with whatever bytes arrive, and an encoder for the
// masked frames a client sends. Kept separate from the network code so it can be tested on the host with every split
// of the byte stream. Home Assistant sends a 40 to 120 KB registry reply as one frame, so there is no per-frame limit,
// only one on the assembled message.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace hacore {

struct WsSink {
  virtual ~WsSink() = default;
  virtual void on_text(const char* data, size_t len) = 0;   // data[len] is a NUL; valid only during the call
  virtual void on_ping(const uint8_t* data, size_t len) { (void)data; (void)len; }
  virtual void on_close(uint16_t code) { (void)code; }       // 1005 when the frame carried no code
};

enum class WsStatus { Ok, TooBig, Protocol };

class WsDecoder {
 public:
  explicit WsDecoder(size_t max_message = 512 * 1024) : max_(max_message) {}

  // Consumes all of `p` unless a frame is invalid. After TooBig or Protocol the decoder stays failed until reset().
  // Binary frames are skipped. A server frame that is masked is a protocol error.
  WsStatus feed(const uint8_t* p, size_t n, WsSink& sink);
  void reset();
  size_t pending() const { return msg_.size(); }   // bytes of a message still being assembled

 private:
  enum class St { Head, Ext, Payload, Failed };
  WsStatus fail(WsStatus s) { st_ = St::Failed; return s; }
  WsStatus start_payload(WsSink& sink);
  WsStatus finish_frame(WsSink& sink);

  size_t max_;
  St st_ = St::Head;
  uint8_t hdr_[10] = {};
  size_t hdr_have_ = 0, hdr_need_ = 2;
  bool fin_ = false, in_msg_ = false, skip_ = false;
  uint8_t op_ = 0;
  uint64_t len_ = 0, got_ = 0;
  std::string msg_;
  uint8_t ctl_[125] = {};
};

// Appends one client frame (always masked, FIN set) to `out`. `op`: 1 text, 8 close, 9 ping, 10 pong.
void ws_encode(uint8_t op, const uint8_t* payload, size_t len, const uint8_t mask[4], std::vector<uint8_t>& out);

}  // namespace hacore
