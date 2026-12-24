#include "slot_store.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace hacore {
namespace {

struct Slot {
  bool valid = false;       // present, header and checksum intact
  uint32_t generation = 0;
  std::string json;
};

const char* file_of(const SlotSpec& spec, int i) { return i == 0 ? spec.file_a : spec.file_b; }

Slot read_slot(Storage& st, const SlotSpec& spec, int i) {
  Slot s;
  std::string raw;
  if (!st.read(file_of(spec, i), raw)) return s;
  const size_t mlen = strlen(spec.magic);
  if (raw.compare(0, mlen, spec.magic) != 0) return s;
  const size_t eol = raw.find('\n');
  if (eol == std::string::npos || eol > 64) return s;
  unsigned long gen = 0, len = 0, crc = 0;
  if (sscanf(raw.c_str() + mlen, "%lu %lu %lx", &gen, &len, &crc) != 3) return s;
  if (raw.size() - (eol + 1) != len) return s;   // truncated, or something was appended
  s.json = raw.substr(eol + 1);
  if (crc32(s.json) != (uint32_t)crc) return s;
  s.generation = (uint32_t)gen;
  s.valid = true;
  return s;
}

// `a` is newer than `b`, wrap-safe.
bool newer(uint32_t a, uint32_t b) { return (int32_t)(a - b) > 0; }

std::string frame(const SlotSpec& spec, uint32_t gen, const std::string& json) {
  char head[64];
  snprintf(head, sizeof head, "%lu %lu %08lx\n", (unsigned long)gen, (unsigned long)json.size(), (unsigned long)crc32(json));
  return std::string(spec.magic) + head + json;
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

LoadStatus slot_load(Storage& st, const SlotSpec& spec, const SlotParseFn& parse, StoreInfo* info) {
  Slot s[2] = {read_slot(st, spec, 0), read_slot(st, spec, 1)};
  std::string probe;
  const bool any_file = st.read(spec.file_a, probe) || st.read(spec.file_b, probe);
  if (!any_file) return LoadStatus::Missing;
  // Newest valid first; fall back to the other one if the newest does not parse.
  int order[2] = {0, 1};
  if (s[1].valid && (!s[0].valid || newer(s[1].generation, s[0].generation))) { order[0] = 1; order[1] = 0; }
  for (int i : order) {
    if (!s[i].valid) continue;
    const SlotParse r = parse(s[i].json);
    if (r == SlotParse::TooNew) return LoadStatus::TooNew;   // not the older copy: it would hide the newer one
    if (r != SlotParse::Ok) continue;
    if (info) { info->generation = s[i].generation; info->slot = (char)('a' + i); }
    return LoadStatus::Ok;
  }
  return LoadStatus::Corrupt;
}

bool slot_save(Storage& st, const SlotSpec& spec, const SlotParseFn& probe, const std::string& json, StoreInfo* info) {
  Slot s[2] = {read_slot(st, spec, 0), read_slot(st, spec, 1)};
  int newest = -1;
  if (s[0].valid) newest = 0;
  if (s[1].valid && (newest < 0 || newer(s[1].generation, s[0].generation))) newest = 1;
  if (newest >= 0 && probe(s[newest].json) == SlotParse::TooNew) return false;
  const int target = newest == 0 ? 1 : 0;
  const uint32_t gen = newest < 0 ? 1 : s[newest].generation + 1;
  if (!st.write(file_of(spec, target), frame(spec, gen, json))) return false;
  const Slot back = read_slot(st, spec, target);   // flash can accept a write and still not hold it
  if (!back.valid || back.generation != gen) return false;
  if (info) { info->generation = gen; info->slot = (char)('a' + target); }
  return true;
}

bool slot_erase(Storage& st, const SlotSpec& spec) {
  const bool a = st.remove(spec.file_a);
  const bool b = st.remove(spec.file_b);
  return a && b;
}

}  // namespace hacore
