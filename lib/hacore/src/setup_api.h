#pragma once
// What the setup page may send the panel, checked before anything is saved or tried (docs/design/07-provisioning.md section 4).
// Pure C++, host-tested. Every refusal has a short code that goes back to the page as {"error": "<code>"}.
#include <string>
#include <vector>

#include "url.h"

namespace hacore {

enum class Reject {
  None,
  BadJson,         // the body is not JSON of the expected shape
  SsidEmpty,
  SsidTooLong,     // over 32 bytes
  SsidBadChars,    // a control character
  PassTooShort,    // 1 to 7 characters (empty means an open network)
  PassTooLong,     // over 63
  PassBadChars,    // not printable ASCII, which WPA passphrases must be
  UrlInvalid,
  UrlHttps,        // https:// and wss:// are not supported yet
  TokenEmpty,
  TokenTooShort,   // under 20 characters
  TokenTooLong,    // over 2048
  TokenBadChars,   // anything but visible ASCII (a pasted token with a space or a line break inside)
  SelectionEmpty,
  SelectionUnknown,   // an id that the device list never offered
  NameTooLong,
  StartInvalid,
  DimInvalid,
  PinFormat,       // a sign-in PIN that is not six digits: a typing mistake, not counted as a wrong try
};

// The code the page receives, e.g. "ssid_empty".
const char* reject_code(Reject r);

// Network name 1 to 32 bytes without control characters; password empty or 8 to 63 printable ASCII characters.
Reject validate_wifi(const std::string& ssid, const std::string& pass);

// `url` is trimmed by the parser, and an https address is refused. `token` has surrounding whitespace removed first
// (a paste usually brings a trailing line break); `token` comes back trimmed either way. `parsed` receives the address.
Reject validate_ha(const std::string& url, std::string& token, HaUrl* parsed = nullptr);

// Every chosen id must be one the device list offered (`offered`), and at least one must be chosen.
Reject validate_selection(const std::vector<std::string>& chosen, const std::vector<std::string>& offered);

// POST /api/commit. The Wi-Fi and Home Assistant details are not in it: the panel keeps the ones it has already tested
// (section 4), so a commit cannot save something that was never tried.
struct CommitRequest {
  std::vector<std::string> selection;
  std::string name;        // panel name, up to 40 bytes
  std::string start;       // "home" or "clock"
  int dim_after_s = 300;   // 0 (never) or 30 to 3600
  uint32_t base_generation = 0;   // of the profile the page was built from
  bool keep = false;       // "keep my devices and layout": save only the Wi-Fi and Home Assistant details; the rest of the request is not read
};

// Reads the body of POST /api/commit and applies every check (`offered` is the id list given by /api/devices).
Reject parse_commit(const char* body, const std::vector<std::string>& offered, CommitRequest& out);
// POST /api/login {pin}: the PIN as sent, six digits (BadJson when it is not a string, PinFormat when it is not six digits).
Reject parse_login(const char* body, std::string& pin);
// POST /api/wifi and POST /api/ha/test.
Reject parse_wifi_request(const char* body, std::string& ssid, std::string& pass);
Reject parse_ha_request(const char* body, std::string& url, std::string& token);

// {"error":"<code>"}
std::string error_body(Reject r);

}  // namespace hacore
