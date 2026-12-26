// The schedule of the long reconnect run (env:ledger_long): one cycle of 15 minutes, repeated. The panel walks the steps and prints a marker
// line for each; the driver on the PC watches for the RESTART marker and then acts on the Home Assistant container. Pure, so it is tested on
// the host. The four outage kinds rotate, so a run of 12 cycles has each three times.
#pragma once
#include <stdint.h>

namespace hacore {

enum class OutageKind : uint8_t { Restart = 0, Stop60, RestartDimmed, Stop180, kCount };

inline const char* outage_name(OutageKind k) {
  switch (k) {
    case OutageKind::Restart: return "restart";
    case OutageKind::Stop60: return "stop60";
    case OutageKind::RestartDimmed: return "restart_dimmed";
    default: return "stop180";
  }
}
inline OutageKind outage_kind(uint32_t cycle) { return (OutageKind)(cycle % (uint32_t)OutageKind::kCount); }
// Seconds the container stays down before it is started again; 0: a plain restart.
inline uint32_t outage_stop_s(OutageKind k) { return k == OutageKind::Stop60 ? 60 : k == OutageKind::Stop180 ? 180 : 0; }
inline bool outage_dimmed(OutageKind k) { return k == OutageKind::RestartDimmed; }

enum class LongStep : uint8_t { Ui, Pre, Go, After, Done };
constexpr uint32_t kCycleS = 900;
// The step due `s` seconds into a cycle, and none after Done. UI activity first; a dump just before the outage; the outage itself; a dump once
// the longest outage (180 s stopped, about a minute for Home Assistant to come up) and the panel's retries have had time to settle.
inline LongStep long_step_at(uint32_t s) {
  if (s >= 600) return LongStep::Done;   // wait out the rest of the cycle
  if (s >= 480) return LongStep::After;
  if (s >= 150) return LongStep::Go;
  if (s >= 120) return LongStep::Pre;
  return LongStep::Ui;
}
// The second a step first becomes due.
inline uint32_t long_step_start_s(LongStep st) {
  switch (st) {
    case LongStep::Ui: return 0;
    case LongStep::Pre: return 120;
    case LongStep::Go: return 150;
    case LongStep::After: return 480;
    default: return 600;
  }
}

}  // namespace hacore
