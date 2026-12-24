#pragma once
// hacore::Storage on the board's flash filesystem (LittleFS on the "spiffs" partition of default_16MB.csv, 3.4 MB).
#include <Arduino.h>
#include <FS.h>
#include <LittleFS.h>

#include "profile_store.h"

namespace hows {

class FsStorage : public hacore::Storage {
 public:
  // Formats the partition when it cannot be mounted (first boot, or a partition table change).
  bool begin() { return ok_ = LittleFS.begin(true, "/littlefs", 10, "spiffs"); }
  bool mounted() const { return ok_; }
  size_t total_bytes() const { return ok_ ? LittleFS.totalBytes() : 0; }
  size_t used_bytes() const { return ok_ ? LittleFS.usedBytes() : 0; }

  bool read(const char* name, std::string& out) override {
    if (!ok_) return false;
    File f = LittleFS.open(path(name), "r");
    if (!f || f.isDirectory()) return false;
    out.resize(f.size());
    const size_t n = out.empty() ? 0 : f.read((uint8_t*)&out[0], out.size());
    f.close();
    out.resize(n);
    return true;
  }
  bool write(const char* name, const std::string& data) override {
    if (!ok_) return false;
    File f = LittleFS.open(path(name), "w");
    if (!f) return false;
    const size_t n = f.write((const uint8_t*)data.data(), data.size());
    f.close();   // close flushes; a short count means the partition is full
    return n == data.size();
  }
  bool remove(const char* name) override {
    if (!ok_) return false;
    const String p = path(name);
    if (!LittleFS.exists(p)) return true;   // nothing to delete
    return LittleFS.remove(p) && !LittleFS.exists(p);
  }

 private:
  static String path(const char* name) { return String("/") + name; }
  bool ok_ = false;
};

}  // namespace hows
