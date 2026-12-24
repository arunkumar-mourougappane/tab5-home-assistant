#include "device_config.h"

#include <ArduinoJson.h>

#include "json_alloc.h"
#include "url.h"

namespace hacore {
namespace {

const SlotSpec kSpec = {"config.a", "config.b", "GTCFG1 "};
constexpr int kVersion = 1;

}  // namespace

bool config_complete(const DeviceConfig& c) {
  HaUrl u;
  return !c.wifi_ssid.empty() && !c.ha_token.empty() && parse_ha_url(c.ha_url, u) && !u.tls;
}

std::string config_serialize(const DeviceConfig& c) {
  PsDoc d;
  d["v"] = kVersion;
  d["wifi"]["ssid"] = c.wifi_ssid;
  d["wifi"]["pass"] = c.wifi_pass;
  d["ha"]["url"] = c.ha_url;
  d["ha"]["token"] = c.ha_token;
  std::string out;
  serializeJson(d, out);
  return out;
}

SlotParse config_parse(const std::string& json, DeviceConfig& out) {
  PsDoc d;
  if (deserializeJson(d, json)) return SlotParse::Invalid;
  if (!d["v"].is<int>()) return SlotParse::Invalid;
  if (d["v"].as<int>() > kVersion) return SlotParse::TooNew;
  if (!d["wifi"]["ssid"].is<const char*>() || !d["ha"]["url"].is<const char*>() || !d["ha"]["token"].is<const char*>()) return SlotParse::Invalid;
  DeviceConfig c;
  c.wifi_ssid = d["wifi"]["ssid"].as<const char*>();
  c.wifi_pass = d["wifi"]["pass"] | "";
  c.ha_url = d["ha"]["url"].as<const char*>();
  c.ha_token = d["ha"]["token"].as<const char*>();
  out = std::move(c);
  return SlotParse::Ok;
}

LoadStatus config_load(Storage& st, DeviceConfig& out, StoreInfo* info) {
  return slot_load(st, kSpec, [&](const std::string& json) { return config_parse(json, out); }, info);
}

bool config_save(Storage& st, const DeviceConfig& c, StoreInfo* info) {
  return slot_save(st, kSpec, [](const std::string& json) { DeviceConfig scratch; return config_parse(json, scratch); }, config_serialize(c), info);
}

bool config_erase(Storage& st) { return slot_erase(st, kSpec); }

}  // namespace hacore
