// A debug ledger of the small allocations that sit in internal RAM, for finding what a step of the free-heap number is made of.
// Built only with -DHEAP_LEDGER (env:ledger), which also wraps the allocators at link time (-Wl,--wrap=...). Off, this file is empty.
//
// What it keeps: for each live block in internal RAM, its address, size, the phase it was allocated in and the three nearest return
// addresses on the stack. The table is in PSRAM and the wrappers never allocate. Decode the addresses offline:
//   riscv32-esp-elf-addr2line -pfiaC -e .pio/build/<env>/firmware.elf 0x4....
// A line can lie: a block freed by a path that is not wrapped stays in the table. Read counts as hints, and trust a group that
// repeats once per step.
#pragma once
#include <stdint.h>

#ifdef HEAP_LEDGER
void heap_ledger_begin();                 // allocate the table (PSRAM) and start recording; call first thing in setup()
uint8_t heap_ledger_phase(const char* n); // blocks allocated from now on carry this phase; returns its id (0 is "boot")
// Print live blocks per phase, then the biggest groups (same phase and call chain). phase < 0: every phase.
void heap_ledger_dump(const char* label, int phase, int top);
#else
inline void heap_ledger_begin() {}
inline uint8_t heap_ledger_phase(const char*) { return 0; }
inline void heap_ledger_dump(const char*, int, int) {}
#endif
