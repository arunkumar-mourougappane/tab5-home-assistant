#pragma once
// Saving and loading the profile so that losing power in the middle of a save cannot lose it. Pure C++: the flash is
// behind the Storage interface (hows::FsStorage on the device, a map in the tests).
//
// The profile lives in two files, "profile.a" and "profile.b". Each holds one line
//     TAB5P1 <generation> <length> <crc32 in hex>
// followed by exactly <length> bytes of profile JSON. A save writes the slot that is not the newest, with the next
// generation, then reads it back and checks it. A load takes the valid slot with the highest generation. A save
// interrupted at any point damages only the older slot, so the newest valid copy always survives.
#include <cstdint>
#include <string>

#include "profile.h"

namespace hacore {

class Storage {
 public:
  virtual ~Storage() = default;
  virtual bool read(const char* name, std::string& out) = 0;   // false when the file does not exist
  virtual bool write(const char* name, const std::string& data) = 0;   // replaces the file; false on any error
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

LoadStatus profile_load(Storage& st, Profile& out, StoreInfo* info = nullptr);
// False when the write failed or did not read back intact (the previous copy is then still the newest), or when the
// newest copy on flash is TooNew.
bool profile_save(Storage& st, const Profile& p, StoreInfo* info = nullptr);

uint32_t crc32(const std::string& data);

}  // namespace hacore
