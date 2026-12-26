// An open-addressing table keyed by a 32-bit address, for the heap ledger (gallery/heap_ledger.cpp). Linear probing, backward-shift
// delete (no tombstones, so a long run does not clog it). No allocation: the caller gives it the memory. Not thread-safe; the caller locks.
// Kept free of ESP headers so the host tests can run it.
#pragma once
#include <stdint.h>

namespace hacore {

// E must have a `uint32_t ptr` member; 0 marks an empty slot, so 0 is not a valid key.
template <typename E>
class PtrTable {
 public:
  static constexpr uint32_t kMaxProbe = 256;

  // `slots` must be a power of two. The memory must be zeroed.
  void init(E* mem, uint32_t slots) {
    tab_ = mem;
    n_ = slots;
    shift_ = 32;
    for (uint32_t s = slots; s > 1; s >>= 1) shift_--;
  }
  bool ready() const { return tab_ != nullptr; }
  uint32_t slots() const { return n_; }
  E* data() { return tab_; }

  // Insert, or replace the entry with the same key. False when no room is found within kMaxProbe slots.
  bool put(const E& e) {
    uint32_t i = home(e.ptr);
    for (uint32_t k = 0; k < kMaxProbe; k++, i = (i + 1) & (n_ - 1)) {
      if (tab_[i].ptr == 0 || tab_[i].ptr == e.ptr) { tab_[i] = e; return true; }
    }
    return false;
  }

  const E* find(uint32_t key) const {
    uint32_t i = home(key);
    for (uint32_t k = 0; k < kMaxProbe; k++, i = (i + 1) & (n_ - 1)) {
      if (tab_[i].ptr == 0) return nullptr;
      if (tab_[i].ptr == key) return &tab_[i];
    }
    return nullptr;
  }

  bool erase(uint32_t key) {
    uint32_t i = home(key);
    for (uint32_t k = 0; k < kMaxProbe; k++, i = (i + 1) & (n_ - 1)) {
      if (tab_[i].ptr == 0) return false;
      if (tab_[i].ptr != key) continue;
      uint32_t hole = i, j = i;
      for (;;) {   // pull later members of the run into the hole, unless their home lies after the hole and not past them
        j = (j + 1) & (n_ - 1);
        if (tab_[j].ptr == 0) break;
        const uint32_t h = home(tab_[j].ptr);
        const bool stays = hole <= j ? (h > hole && h <= j) : (h > hole || h <= j);
        if (stays) continue;
        tab_[hole] = tab_[j];
        hole = j;
      }
      tab_[hole].ptr = 0;
      return true;
    }
    return false;
  }

 private:
  uint32_t home(uint32_t p) const { return ((p >> 3) * 2654435761u) >> shift_; }
  E* tab_ = nullptr;
  uint32_t n_ = 0, shift_ = 32;
};

}  // namespace hacore
