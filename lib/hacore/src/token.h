#pragma once
// A new Home Assistant token read from a QR code on the panel (the scan screen, docs/design/07-provisioning.md section 9):
// is it shaped like a token, and replacing only the token in the saved configuration. Pure C++, host-tested.
#include <string>

#include "slot_store.h"

namespace hacore {

// Home Assistant's long-lived tokens are JWTs: three parts of base64url characters joined by dots, the first starting "eyJ"
// (a JSON header). A cheap check so a code that is not a token (a Wi-Fi code, a web address) is turned away without a round trip
// to Home Assistant. It says nothing about whether Home Assistant accepts the token. `s` is taken as it is; trim it first.
bool looks_like_token(const std::string& s);

enum class TokenSave {
  Ok,
  NoConfig,    // no complete saved configuration to put the token into (missing or damaged)
  TooNew,      // the saved configuration was written by newer firmware and is left alone
  SaveFailed,  // the write failed; the old token is still there
};

// Replaces the saved token and nothing else: the Wi-Fi details, the Home Assistant address and the profile stay as they are.
TokenSave replace_token(Storage& st, const std::string& token);

}  // namespace hacore
