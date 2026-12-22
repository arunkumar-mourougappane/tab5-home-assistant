#include "lan_auth.h"

#include <cstdio>

namespace hacore {

namespace {

// Same length and no early exit, so the time taken does not say how many digits were right.
bool same(const std::string& a, const std::string& b) {
  if (a.size() != b.size()) return false;
  unsigned char d = 0;
  for (size_t i = 0; i < a.size(); i++) d |= (unsigned char)(a[i] ^ b[i]);
  return d == 0;
}

// Wrap-safe "now is at or past t".
bool reached(uint32_t now, uint32_t t) { return (int32_t)(now - t) >= 0; }

}  // namespace

bool is_pin(const std::string& s) {
  if (s.size() != 6) return false;
  for (char c : s) if (c < '0' || c > '9') return false;
  return true;
}

std::string LanAuth::enable(uint32_t now_ms) {
  on_ = true;
  until_ = now_ms + kOnMs;
  wrong_ = 0;
  sessions_.clear();
  char b[8];
  uint32_t v;
  do {   // a PIN of one repeated digit is the first thing anyone would try
    v = rnd_() % 1000000u;
    snprintf(b, sizeof b, "%06u", (unsigned)v);
  } while (v % 111111u == 0);
  pin_ = b;
  return pin_;
}

void LanAuth::disable() {
  on_ = false;
  pin_.clear();
  sessions_.clear();
  wrong_ = 0;
  until_ = 0;
}

void LanAuth::tick(uint32_t now_ms) {
  if (on_ && reached(now_ms, until_)) disable();
}

bool LanAuth::on(uint32_t now_ms) {
  tick(now_ms);
  return on_;
}

LoginResult LanAuth::login(const std::string& pin, uint32_t now_ms, std::string& cookie, int* tries_left) {
  cookie.clear();
  if (!on(now_ms)) { if (tries_left) *tries_left = 0; return LoginResult::Off; }
  if (!same(pin, pin_)) {
    wrong_++;
    if (wrong_ >= kMaxWrong) {
      disable();
      if (tries_left) *tries_left = 0;
      return LoginResult::TooMany;
    }
    if (tries_left) *tries_left = kMaxWrong - wrong_;
    return LoginResult::Wrong;
  }
  wrong_ = 0;
  char b[40];
  snprintf(b, sizeof b, "%08x%08x%08x%08x", (unsigned)rnd_(), (unsigned)rnd_(), (unsigned)rnd_(), (unsigned)rnd_());
  cookie = b;
  if (sessions_.size() >= kMaxSessions) sessions_.erase(sessions_.begin());   // the oldest signs out
  sessions_.push_back(cookie);
  if (tries_left) *tries_left = kMaxWrong;
  return LoginResult::Ok;
}

bool LanAuth::valid(const std::string& cookie, uint32_t now_ms) {
  if (!on(now_ms) || cookie.size() != 32) return false;
  bool ok = false;
  for (const std::string& s : sessions_) ok |= same(s, cookie);   // every session is compared: no early exit
  return ok;
}

uint32_t LanAuth::seconds_left(uint32_t now_ms) {
  if (!on(now_ms)) return 0;
  return (until_ - now_ms + 999) / 1000;
}

bool LanAuth::editing(uint32_t now_ms) { return on(now_ms) && !sessions_.empty(); }

std::string session_cookie_header(const std::string& cookie, uint32_t max_age_s) {
  return "gundam_sid=" + cookie + "; Path=/; HttpOnly; SameSite=Strict; Max-Age=" + std::to_string(max_age_s);
}

std::string session_cookie_from(const std::string& header) {
  static const std::string name = "gundam_sid=";
  size_t i = 0;
  while (i < header.size()) {
    while (i < header.size() && (header[i] == ' ' || header[i] == ';')) i++;
    if (header.compare(i, name.size(), name) == 0) {
      size_t j = i + name.size(), e = header.find(';', j);
      return header.substr(j, e == std::string::npos ? std::string::npos : e - j);
    }
    i = header.find(';', i);
    if (i == std::string::npos) break;
  }
  return "";
}

}  // namespace hacore
