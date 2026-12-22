#pragma once
// A JsonDocument whose storage comes from PSRAM on the device (-DJSON_PSRAM), and from malloc elsewhere (host tests).
//
// ESP-IDF's malloc here puts every allocation of 4 KB or less in internal RAM (CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL), and the
// panel keeps one small document per entity plus the documents it parses each message into. Nothing reads them in a render loop,
// so they can sit behind the PSRAM cache. When PSRAM is full the allocation falls back to internal RAM.
#include <ArduinoJson.h>

#if defined(ARDUINO) && defined(ESP32) && defined(JSON_PSRAM)
#include <esp_heap_caps.h>
#include <cstdlib>
namespace hacore {
class PsramAllocator : public ArduinoJson::Allocator {
 public:
  void* allocate(size_t n) override {
    void* p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : malloc(n);
  }
  void deallocate(void* p) override { heap_caps_free(p); }   // heap_caps_free frees from any heap, internal or PSRAM
  void* reallocate(void* p, size_t n) override {
    void* q = heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);   // moves a block that is in internal RAM
    return q ? q : realloc(p, n);
  }
  static ArduinoJson::Allocator* instance() {
    static PsramAllocator a;
    return &a;
  }
};
}  // namespace hacore
#define HACORE_JSON_ALLOCATOR ::hacore::PsramAllocator::instance()
#else
#define HACORE_JSON_ALLOCATOR ::ArduinoJson::detail::DefaultAllocator::instance()
#endif

namespace hacore {
struct PsDoc : JsonDocument {
  PsDoc() : JsonDocument(HACORE_JSON_ALLOCATOR) {}
};
}  // namespace hacore
