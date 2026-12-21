#include "profile_store.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace hacore {
namespace {

const char* kSlotName[2] = {"profile.a", "profile.b"};
const char kMagic[] = "TAB5P1 ";

struct Slot {
  bool valid = false;       // present, header and checksum intact
  uint32_t generation = 0;
  std::string json;
};

Slot read_slot(Storage& st, int i) {
  Slot s;
  std::string raw;
  if (!st.read(kSlotName[i], raw)) return s;
  if (raw.compare(0, sizeof kMagic - 1, kMagic) != 0) return s;
  const size_t eol = raw.find('\n');
  if (eol == std::string::npos || eol > 64) return s;
  unsigned long gen = 0, len = 0, crc = 0;
  if (sscanf(raw.c_str() + sizeof kMagic - 1, "%lu %lu %lx", &gen, &len, &crc) != 3) return s;
  if (raw.size() - (eol + 1) != len) return s;   // truncated, or something was appended
  s.json = raw.substr(eol + 1);
  if (crc32(s.json) != (uint32_t)crc) return s;
  s.generation = (uint32_t)gen;
  s.valid = true;
  return s;
}

// `a` is newer than `b`, wrap-safe.
bool newer(uint32_t a, uint32_t b) { return (int32_t)(a - b) > 0; }

std::string frame(uint32_t gen, const std::string& json) {
  char head[64];
  snprintf(head, sizeof head, "%s%lu %lu %08lx\n", kMagic, (unsigned long)gen, (unsigned long)json.size(), (unsigned long)crc32(json));
  return std::string(head) + json;
}

}  // namespace

uint32_t crc32(const std::string& data) {
  uint32_t c = 0xFFFFFFFFu;
  for (unsigned char b : data) {
    c ^= b;
    for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
  }
  return ~c;
}

LoadStatus profile_load(Storage& st, Profile& out, StoreInfo* info) {
  Slot s[2] = {read_slot(st, 0), read_slot(st, 1)};
  std::string probe;
  const bool any_file = st.read(kSlotName[0], probe) || st.read(kSlotName[1], probe);
  if (!any_file) return LoadStatus::Missing;
  // Newest valid first; fall back to the other one if the newest does not parse.
  int order[2] = {0, 1};
  if (s[1].valid && (!s[0].valid || newer(s[1].generation, s[0].generation))) { order[0] = 1; order[1] = 0; }
  for (int i : order) {
    if (!s[i].valid) continue;
    Profile p;
    const ParseResult r = profile_parse(s[i].json.c_str(), p);
    if (r == ParseResult::TooNew) return LoadStatus::TooNew;   // not the older copy: it would hide the newer one
    if (r != ParseResult::Ok) continue;
    out = std::move(p);
    if (info) { info->generation = s[i].generation; info->slot = (char)('a' + i); }
    return LoadStatus::Ok;
  }
  return LoadStatus::Corrupt;
}

bool profile_save(Storage& st, const Profile& p, StoreInfo* info) {
  Slot s[2] = {read_slot(st, 0), read_slot(st, 1)};
  int newest = -1;
  if (s[0].valid) newest = 0;
  if (s[1].valid && (newest < 0 || newer(s[1].generation, s[0].generation))) newest = 1;
  if (newest >= 0) {
    Profile probe;
    if (profile_parse(s[newest].json.c_str(), probe) == ParseResult::TooNew) return false;
  }
  const int target = newest == 0 ? 1 : 0;
  const uint32_t gen = newest < 0 ? 1 : s[newest].generation + 1;
  const std::string data = frame(gen, profile_serialize(p));
  if (!st.write(kSlotName[target], data)) return false;
  const Slot back = read_slot(st, target);   // flash can accept a write and still not hold it
  if (!back.valid || back.generation != gen) return false;
  if (info) { info->generation = gen; info->slot = (char)('a' + target); }
  return true;
}

}  // namespace hacore
