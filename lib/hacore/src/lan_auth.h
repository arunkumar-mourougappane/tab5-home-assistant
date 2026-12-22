#pragma once
// Access control for "set up from a computer" (docs/design/07-provisioning.md section 2): a switch in Settings turns it on, a 6-digit PIN
// is shown on the panel, a correct PIN gives a random session cookie, five wrong tries turn the service off, and it turns itself off
// after 10 minutes. Pure C++ with injected time and randomness, so every rule is host-tested; nothing here prints or stores the PIN.
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace hacore {

enum class LoginResult {
  Ok,           // `cookie` holds the new session
  Wrong,        // the PIN was not right; `tries_left` says how many are left before the service turns itself off
  TooMany,      // that was the last wrong try: the service is now off
  Off,          // the service is not on
};

class LanAuth {
 public:
  static constexpr uint32_t kOnMs = 10 * 60 * 1000;   // how long it stays on
  static constexpr int kMaxWrong = 5;
  static constexpr size_t kMaxSessions = 4;

  // `rnd` returns 32 random bits.
  explicit LanAuth(std::function<uint32_t()> rnd) : rnd_(std::move(rnd)) {}

  // Turns it on with a new PIN (every earlier session and the old PIN are void) and returns the PIN, six digits, never starting a run of
  // the same digit six times. Safe to call when it is already on: that is "show me a new PIN".
  std::string enable(uint32_t now_ms);
  void disable();
  // Off after kOnMs or after the last wrong try. Call it from the loop; the other calls check too.
  void tick(uint32_t now_ms);
  bool on(uint32_t now_ms);

  // Checks a PIN. `pin` must be six digits (the caller refuses anything else without counting it: it is a typing mistake, not a guess).
  LoginResult login(const std::string& pin, uint32_t now_ms, std::string& cookie, int* tries_left = nullptr);
  // True when `cookie` is a live session of a service that is on.
  bool valid(const std::string& cookie, uint32_t now_ms);

  // For the panel's own screen.
  const std::string& pin() const { return pin_; }                 // empty when off
  uint32_t seconds_left(uint32_t now_ms);                          // 0 when off
  bool editing(uint32_t now_ms);                                   // someone has signed in: "Being edited from a computer"
  int wrong_so_far() const { return wrong_; }

 private:
  std::function<uint32_t()> rnd_;
  bool on_ = false;
  uint32_t until_ = 0;   // millis() when it turns itself off
  std::string pin_;
  int wrong_ = 0;
  std::vector<std::string> sessions_;
};

// Six digits: "048213". False for anything else.
bool is_pin(const std::string& s);

// The Set-Cookie value for a session: "gundam_sid=<cookie>; Path=/; HttpOnly; SameSite=Strict; Max-Age=<seconds>".
std::string session_cookie_header(const std::string& cookie, uint32_t max_age_s);
// The value of the "gundam_sid" cookie in a Cookie header, "" when there is none.
std::string session_cookie_from(const std::string& cookie_header);

}  // namespace hacore
