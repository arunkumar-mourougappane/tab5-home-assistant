// C++ `new` on the Tab5's PSRAM, built only with -DNEW_PSRAM. The app's std::string, std::vector, std::map and std::function
// allocate through operator new in pieces far below 4 KB, which ESP-IDF's malloc keeps in internal RAM. C code (Wi-Fi, lwIP,
// FreeRTOS) uses malloc and is not affected. Falls back to internal RAM when PSRAM is full.
#ifdef NEW_PSRAM
#include <esp_heap_caps.h>
#include <stdlib.h>

#include <new>

namespace {
constexpr uint32_t kCaps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
void* take(size_t n) {
  void* p = heap_caps_malloc(n ? n : 1, kCaps);
  return p ? p : malloc(n ? n : 1);
}
}  // namespace

void* operator new(size_t n) {
  void* p = take(n);
  if (!p) abort();
  return p;
}
void* operator new[](size_t n) { return operator new(n); }
void* operator new(size_t n, const std::nothrow_t&) noexcept { return take(n); }
void* operator new[](size_t n, const std::nothrow_t&) noexcept { return take(n); }
void operator delete(void* p) noexcept { free(p); }
void operator delete[](void* p) noexcept { free(p); }
void operator delete(void* p, size_t) noexcept { free(p); }
void operator delete[](void* p, size_t) noexcept { free(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { free(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { free(p); }
#endif
