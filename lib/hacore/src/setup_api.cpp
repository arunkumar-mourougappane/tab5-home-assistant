#include "setup_api.h"

#include "lan_auth.h"

#include <algorithm>
#include <set>

#include <ArduinoJson.h>

#include "json_alloc.h"

namespace hacore {
namespace {

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

std::string trimmed(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && is_space(s[a])) a++;
  while (b > a && is_space(s[b - 1])) b--;
  return s.substr(a, b - a);
}

bool printable_ascii(const std::string& s) {
  for (unsigned char c : s) if (c < 0x20 || c > 0x7E) return false;
  return true;
}

}  // namespace

const char* reject_code(Reject r) {
  switch (r) {
    case Reject::None: return "ok";
    case Reject::BadJson: return "bad_json";
    case Reject::SsidEmpty: return "ssid_empty";
    case Reject::SsidTooLong: return "ssid_too_long";
    case Reject::SsidBadChars: return "ssid_bad_chars";
    case Reject::PassTooShort: return "pass_too_short";
    case Reject::PassTooLong: return "pass_too_long";
    case Reject::PassBadChars: return "pass_bad_chars";
    case Reject::UrlInvalid: return "bad_url";
    case Reject::UrlHttps: return "url_https";
    case Reject::TokenEmpty: return "token_empty";
    case Reject::TokenTooShort: return "token_too_short";
    case Reject::TokenTooLong: return "token_too_long";
    case Reject::TokenBadChars: return "token_bad_chars";
    case Reject::SelectionEmpty: return "selection_empty";
    case Reject::SelectionUnknown: return "selection_unknown";
    case Reject::NameTooLong: return "name_too_long";
    case Reject::StartInvalid: return "start_invalid";
    case Reject::DimInvalid: return "dim_invalid";
    case Reject::PinFormat: return "pin_format";
  }
  return "unknown";
}

std::string error_body(Reject r) { return std::string("{\"error\":\"") + reject_code(r) + "\"}"; }

Reject validate_wifi(const std::string& ssid, const std::string& pass) {
  if (ssid.empty()) return Reject::SsidEmpty;
  if (ssid.size() > 32) return Reject::SsidTooLong;
  for (unsigned char c : ssid) if (c < 0x20 || c == 0x7F) return Reject::SsidBadChars;
  if (pass.empty()) return Reject::None;   // an open network
  if (pass.size() < 8) return Reject::PassTooShort;
  if (pass.size() > 63) return Reject::PassTooLong;
  if (!printable_ascii(pass)) return Reject::PassBadChars;
  return Reject::None;
}

Reject validate_ha(const std::string& url, std::string& token, HaUrl* parsed) {
  HaUrl u;
  if (!parse_ha_url(url, u)) return Reject::UrlInvalid;
  if (u.tls) return Reject::UrlHttps;
  token = trimmed(token);
  if (token.empty()) return Reject::TokenEmpty;
  if (token.size() < 20) return Reject::TokenTooShort;
  if (token.size() > 2048) return Reject::TokenTooLong;
  for (unsigned char c : token) if (c <= 0x20 || c > 0x7E) return Reject::TokenBadChars;
  if (parsed) *parsed = u;
  return Reject::None;
}

Reject validate_selection(const std::vector<std::string>& chosen, const std::vector<std::string>& offered) {
  if (chosen.empty()) return Reject::SelectionEmpty;
  const std::set<std::string> ok(offered.begin(), offered.end());
  for (const std::string& id : chosen) if (!ok.count(id)) return Reject::SelectionUnknown;
  return Reject::None;
}

Reject parse_wifi_request(const char* body, std::string& ssid, std::string& pass) {
  PsDoc d;
  if (!body || deserializeJson(d, body) || !d["ssid"].is<const char*>()) return Reject::BadJson;
  if (!d["pass"].isNull() && !d["pass"].is<const char*>()) return Reject::BadJson;
  ssid = d["ssid"].as<const char*>();
  pass = d["pass"] | "";
  return validate_wifi(ssid, pass);
}

Reject parse_ha_request(const char* body, std::string& url, std::string& token) {
  PsDoc d;
  if (!body || deserializeJson(d, body) || !d["url"].is<const char*>() || !d["token"].is<const char*>()) return Reject::BadJson;
  url = d["url"].as<const char*>();
  token = d["token"].as<const char*>();
  return validate_ha(url, token);
}

Reject parse_commit(const char* body, const std::vector<std::string>& offered, CommitRequest& out) {
  PsDoc d;
  if (!body || deserializeJson(d, body)) return Reject::BadJson;
  if (!d["keep"].isNull() && !d["keep"].is<bool>()) return Reject::BadJson;
  if (d["keep"] | false) {   // the saved profile stays as it is: there is no selection to check
    CommitRequest k;
    k.keep = true;
    out = std::move(k);
    return Reject::None;
  }
  if (!d["selection"].is<JsonArrayConst>()) return Reject::BadJson;
  CommitRequest r;
  for (JsonVariantConst v : d["selection"].as<JsonArrayConst>()) {
    if (!v.is<const char*>()) return Reject::BadJson;
    r.selection.push_back(v.as<const char*>());
  }
  if (!d["name"].isNull() && !d["name"].is<const char*>()) return Reject::BadJson;
  if (!d["start"].isNull() && !d["start"].is<const char*>()) return Reject::BadJson;
  r.name = d["name"] | "";
  r.start = d["start"] | "home";
  r.dim_after_s = d["dim_after_s"] | 300;
  r.base_generation = d["base_generation"] | 0u;

  if (Reject x = validate_selection(r.selection, offered); x != Reject::None) return x;
  if (r.name.size() > 40) return Reject::NameTooLong;
  if (r.start != "home" && r.start != "clock") return Reject::StartInvalid;
  if (r.dim_after_s != 0 && (r.dim_after_s < 30 || r.dim_after_s > 3600)) return Reject::DimInvalid;
  out = std::move(r);
  return Reject::None;
}

Reject parse_login(const char* body, std::string& pin) {
  PsDoc d;
  if (!body || deserializeJson(d, body) || !d["pin"].is<const char*>()) return Reject::BadJson;
  const std::string p = d["pin"].as<const char*>();
  if (!is_pin(p)) return Reject::PinFormat;
  pin = p;
  return Reject::None;
}

}  // namespace hacore
