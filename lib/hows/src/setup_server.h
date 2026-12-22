#pragma once
// Setup mode on the panel (docs/design/07-provisioning.md): its own Wi-Fi network, a DNS server that answers every name with the
// panel's address, and the setup page with its JSON calls on port 80. The pure parts (routing, the join state machine, the
// bodies) are in hacore/setup_flow.*, the request checks in hacore/setup_api.*.
//
// Single task: begin() once, then poll() from loop(). A call that waits (the Home Assistant test, up to 20 s) keeps answering DNS
// but not other web requests until it is done.
#include <Arduino.h>

#include <string>

#include "slot_store.h"

namespace hows {

class SetupServer {
 public:
  // Starts the access point `ssid` (WPA2 with `password`), the DNS server and the web server, and scans for networks once so the
  // page has a list that does not cost a radio hop while someone is connected. False when the access point does not start.
  // `captive_popup` false answers the phone's connectivity checks "online" from the start, so no pop-up opens: the person joins and then
  // opens the address in a real browser (the second QR code on the panel's screen does that).
  // `store` is where a commit saves the device configuration and the profile; it must outlive the server.
  bool begin(const std::string& ssid, const std::string& password, hacore::Storage& store, bool captive_popup = true);
  void poll();
  // Stops everything and leaves Wi-Fi off.
  void end();

  const std::string& ssid() const { return ssid_; }
  const std::string& password() const { return pass_; }
  IPAddress ap_ip() const;
  int stations() const;   // phones joined to the access point
  // True once a commit has been saved and its reply has had time to reach the phone (1.5 s): the caller restarts the panel.
  bool committed() const;
  uint32_t page_loads() const;   // times the setup page itself has been fetched (not the connectivity checks)

 private:
  struct Impl;
  Impl* p_ = nullptr;
  std::string ssid_, pass_;
};

}  // namespace hows
