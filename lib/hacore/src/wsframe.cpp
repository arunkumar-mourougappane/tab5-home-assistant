#include "wsframe.h"

#include <algorithm>
#include <cstring>

namespace hacore {

void WsDecoder::reset() {
  st_ = St::Head;
  hdr_have_ = 0;
  hdr_need_ = 2;
  in_msg_ = skip_ = false;
  got_ = len_ = 0;
  std::string().swap(msg_);
}

WsStatus WsDecoder::feed(const uint8_t* p, size_t n, WsSink& sink) {
  if (st_ == St::Failed) return WsStatus::Protocol;
  while (n) {
    if (st_ == St::Head || st_ == St::Ext) {
      const size_t take = std::min(n, hdr_need_ - hdr_have_);
      memcpy(hdr_ + hdr_have_, p, take);
      hdr_have_ += take;
      p += take;
      n -= take;
      if (hdr_have_ < hdr_need_) break;

      if (st_ == St::Head) {
        if (hdr_[0] & 0x70) return fail(WsStatus::Protocol);   // reserved bits: no extension was negotiated
        if (hdr_[1] & 0x80) return fail(WsStatus::Protocol);   // servers do not mask
        fin_ = hdr_[0] & 0x80;
        op_ = hdr_[0] & 0x0F;
        const uint8_t l = hdr_[1] & 0x7F;
        if (l >= 126) {
          hdr_need_ = 2 + (l == 126 ? 2 : 8);
          st_ = St::Ext;
          continue;
        }
        len_ = l;
      } else {
        len_ = 0;
        for (size_t i = 2; i < hdr_need_; i++) len_ = (len_ << 8) | hdr_[i];
      }
      if (const WsStatus s = start_payload(sink); s != WsStatus::Ok) return s;
      if (len_ == 0) {
        if (const WsStatus s = finish_frame(sink); s != WsStatus::Ok) return s;
      }
      continue;
    }

    // Payload
    const size_t take = (size_t)std::min<uint64_t>(n, len_ - got_);
    if (op_ >= 8) memcpy(ctl_ + got_, p, take);
    else if (!skip_) msg_.append((const char*)p, take);
    got_ += take;
    p += take;
    n -= take;
    if (got_ == len_) {
      if (const WsStatus s = finish_frame(sink); s != WsStatus::Ok) return s;
    }
  }
  return WsStatus::Ok;
}

// Validates a frame header and prepares to read its payload.
WsStatus WsDecoder::start_payload(WsSink&) {
  got_ = 0;
  skip_ = false;
  if (op_ >= 8) {
    if (!fin_ || len_ > 125 || op_ > 10) return fail(WsStatus::Protocol);   // control frames are short and never fragmented
  } else if (op_ == 0) {
    if (!in_msg_) return fail(WsStatus::Protocol);
  } else if (op_ == 1) {
    if (in_msg_) return fail(WsStatus::Protocol);
  } else if (op_ == 2) {
    skip_ = true;   // binary: nothing here sends it, drop it
  } else {
    return fail(WsStatus::Protocol);
  }
  if (!skip_ && op_ < 8) {
    if (len_ > max_ || msg_.size() + len_ > max_) return fail(WsStatus::TooBig);
    msg_.reserve(msg_.size() + (size_t)len_);
  }
  st_ = St::Payload;
  return WsStatus::Ok;
}

WsStatus WsDecoder::finish_frame(WsSink& sink) {
  st_ = St::Head;
  hdr_have_ = 0;
  hdr_need_ = 2;
  if (op_ == 9) {
    sink.on_ping(ctl_, (size_t)len_);
  } else if (op_ == 8) {
    sink.on_close(len_ >= 2 ? (uint16_t)((ctl_[0] << 8) | ctl_[1]) : 1005);
  } else if (op_ == 1 || op_ == 0) {
    in_msg_ = !fin_;
    if (fin_) {
      sink.on_text(msg_.c_str(), msg_.size());
      if (msg_.capacity() > 16 * 1024) std::string().swap(msg_); else msg_.clear();   // do not keep a registry-sized buffer
    }
  } else if (op_ == 2) {
    // A binary message ends with FIN; it never began a text message, so in_msg_ stays as it was.
  }
  return WsStatus::Ok;
}

void ws_encode(uint8_t op, const uint8_t* payload, size_t len, const uint8_t mask[4], std::vector<uint8_t>& out) {
  out.push_back(0x80 | (op & 0x0F));
  if (len < 126) {
    out.push_back(0x80 | (uint8_t)len);
  } else if (len <= 0xFFFF) {
    out.push_back(0x80 | 126);
    out.push_back((uint8_t)(len >> 8));
    out.push_back((uint8_t)len);
  } else {
    out.push_back(0x80 | 127);
    for (int i = 7; i >= 0; i--) out.push_back((uint8_t)((uint64_t)len >> (8 * i)));
  }
  out.insert(out.end(), mask, mask + 4);
  for (size_t i = 0; i < len; i++) out.push_back(payload[i] ^ mask[i & 3]);
}

}  // namespace hacore
