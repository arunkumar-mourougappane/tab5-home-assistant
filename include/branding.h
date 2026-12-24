#pragma once
// The product's names, in one place. Everything the panel shows or announces under a name comes from here: the start-up screen, the setup
// network and host name, the setup page's title, the About tab. To rename the product, change this file (and assets/web/setup.html's
// fallback title).
//
// "Gundam" is a registered trademark of Sunrise and Bandai Namco: fine on a private wall panel, to change before publishing or selling the
// firmware under it (docs/design/07-provisioning.md, section 1). The artwork of the start-up screen is not ours either and is not in git.
#include <cstddef>

namespace brand {

inline constexpr const char* kProduct = "Gundam Tab";
inline constexpr const char* kOs = "GUNDAM TAB OS";    // the start-up screen's title
inline constexpr const char* kVersion = "0.3.0";       // the release; the build (commit and date) comes from include/build_info.h
inline constexpr const char* kLicence = "GPL-3.0";

// The setup network is kApPrefix + four hex digits of the radio's address ("Gundam-Setup-0DB2"); the computer-setup host is kHostPrefix +
// the same digits in lower case ("gundam-0db2.local"). A dot cannot be in either name.
inline constexpr const char* kApPrefix = "Gundam-Setup-";
inline constexpr const char* kHostPrefix = "gundam-";

// G.U.N.D.A.M., spelled out on the start-up screen and the About tab.
inline constexpr const char* kInitials = "GUNDAM";
inline constexpr const char* kWords[6] = {"GENERAL", "UNIFIED", "NETWORK", "DOMOTICS", "AUTOMATED", "MANAGEMENT"};
inline constexpr const char* kExpansion = "General Unified Network for Domotics & Automated Management";

constexpr size_t len(const char* s) { size_t n = 0; while (s[n]) n++; return n; }
// A Wi-Fi network name is at most 32 bytes and a host name label at most 63; both get 4 digits.
static_assert(len(kApPrefix) + 4 <= 32, "setup network name too long");
static_assert(len(kHostPrefix) + 4 <= 63, "host name too long");

}  // namespace brand
