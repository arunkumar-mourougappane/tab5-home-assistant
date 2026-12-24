#pragma once
// Two-slot files that a power cut cannot damage, shared by the profile and the device configuration. Pure C++: the flash is
// behind the Storage interface (hows::FsStorage on the device, a map in the tests).
//
// A store is two files. Each holds one line
//     <magic><generation> <length> <crc32 in hex>
// followed by exactly <length> bytes of JSON. A save writes the slot that is not the newest, with the next generation, then
// reads it back and checks it. A load takes the valid slot with the highest generation. A save interrupted at any point damages
// only the older slot, so the newest valid copy always survives.
#include <cstdint>
#include <functional>
#include <string>

namespace hacore {

class Storage {
 public:
  virtual ~Storage() = default;
  virtual bool read(const char* name, std::string& out) = 0;   // false when the file does not exist
  virtual bool write(const char* name, const std::string& data) = 0;   // replaces the file; false on any error
  virtual bool remove(const char* name) = 0;   // true when the file is gone afterwards (it did not exist, or was deleted); false on any error
};

enum class LoadStatus {
  Ok,
  Missing,   // neither slot exists: first boot
  Corrupt,   // slots exist but none is intact (or none parses): treat as first boot, and say so
  TooNew,    // the newest copy was written by newer firmware: use it read-only, never overwrite it
};

struct StoreInfo {
  uint32_t generation = 0;   // of the copy that was loaded or written
  char slot = 0;             // 'a' or 'b'
};

uint32_t crc32(const std::string& data);

struct SlotSpec {
  const char* file_a;
  const char* file_b;
  const char* magic;   // ends with a space, e.g. "TAB5P1 "
};

enum class SlotParse { Ok, Invalid, TooNew };
// Parses the JSON of one slot into the caller's object (which the callback owns); Ok only when it took the data.
using SlotParseFn = std::function<SlotParse(const std::string& json)>;

LoadStatus slot_load(Storage& st, const SlotSpec& spec, const SlotParseFn& parse, StoreInfo* info);
// `probe` parses the newest copy that is on flash into a scratch object: a TooNew copy is never overwritten (false).
bool slot_save(Storage& st, const SlotSpec& spec, const SlotParseFn& probe, const std::string& json, StoreInfo* info);
// Deletes both files of the store (true when both are gone). Both are tried even when the first fails.
bool slot_erase(Storage& st, const SlotSpec& spec);

}  // namespace hacore
