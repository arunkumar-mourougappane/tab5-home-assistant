// Which allocations of the Wi-Fi driver (esp_hosted, on the C6 radio's SDIO link) are moved to PSRAM. Pure, so the host tests run it.
//
// The driver keeps two receive buffers that grow to the biggest read it has seen and are never freed while it runs (sdio_drv.c in
// esp_hosted 2.12.13: sdio_rx_get_buffer allocates the bigger buffer first and sdio_rx_free_buffer does nothing). Each growth took 2 to
// 5 KB of internal RAM for good. The driver can place them in PSRAM itself (CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM) but the Arduino
// libraries are built with that off, so gallery/hosted_psram.cpp wraps heap_caps_aligned_alloc and does what the option does.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace hacore {

// `caps` is what the caller asked for, `internal_dma` is the exact set the driver's fallback uses (internal + DMA + 8-bit). The driver aligns to 64
// bytes (cache line), and its receive buffers are at least a few KB; the small register buffer, and other drivers' DMA buffers, are left alone.
constexpr size_t kHostedMinBytes = 2048;
constexpr size_t kHostedAlign = 64;
inline bool hosted_rx_wants_psram(size_t align, size_t size, uint32_t caps, uint32_t internal_dma) {
  return caps == internal_dma && align == kHostedAlign && size >= kHostedMinBytes;
}

}  // namespace hacore
