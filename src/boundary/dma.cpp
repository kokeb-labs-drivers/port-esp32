// Boundary file (deviations/boundary-files.yml): the DMA memory and cache calls of ESP-IDF v5.5 and
// v6 (esp_mm esp_cache_msync, esp_hw_support esp_ptr_dma_capable; v5.5 also
// esp_dma_is_buffer_alignment_satisfied) behind sdk.hpp. Each function converts its arguments,
// calls the SDK and returns its result. v6 removed the public esp_dma_utils.h (the alignment
// helper and esp_dma_mem_info_t); the v6 branch of DmaMemoryUsable applies the same rule from the
// calls that remain (docs/dma.md, "ESP-IDF 6").
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The port-esp32 authors
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>

#include "esp_cache.h"
#include "esp_err.h"
#include "esp_idf_version.h"
#include "esp_memory_utils.h"
#include "sdk.hpp"
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0)
#include "esp_heap_caps.h"
#include "esp_private/esp_cache_private.h"
#else
#include "esp_dma_utils.h"
#endif

namespace kb::port::esp32::sdk {

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0)
namespace {
constexpr std::size_t kDmaAlignmentBytes = 4U; // the GDMA and SPI DMA descriptor rule
} // namespace

bool DmaMemoryUsable(std::span<const uint8_t> memory) noexcept {
  // v5.5's rule for internal RAM, rebuilt: first and last byte DMA-capable, start and length whole
  // multiples of lcm(DMA alignment, cache line of DMA-capable internal RAM). A cache line is a
  // power of two (16, 32, 64, 128) or 0 (none), so 4 divides it or it divides 4: the lcm is the
  // larger of the two. An empty span is refused here too: it only guards `size - 1` (the
  // platform-free DmaMemoryUsable has refused it before this is called).
  const uint8_t* const base = memory.data();
  std::size_t cache = 0U;
  bool usable = !memory.empty() && esp_ptr_dma_capable(base) &&
                esp_ptr_dma_capable(base + (memory.size() - 1U)) &&
                (esp_cache_get_alignment(MALLOC_CAP_DMA, &cache) == ESP_OK);
  if (usable) {
    const std::size_t unit = (cache > kDmaAlignmentBytes) ? cache : kDmaAlignmentBytes;
    usable = ((std::bit_cast<std::uintptr_t>(base) % unit) == 0U) && ((memory.size() % unit) == 0U);
  }
  return usable;
}
#else
bool DmaMemoryUsable(std::span<const uint8_t> memory) noexcept {
  esp_dma_mem_info_t info{};
  info.extra_heap_caps = 0;
  info.dma_alignment_bytes = 4U; // the GDMA and SPI DMA descriptor rule; the cache line is added
  const void* const base = memory.data();
  return esp_ptr_dma_capable(base) &&
         esp_dma_is_buffer_alignment_satisfied(base, memory.size(), info);
}
#endif

int32_t CacheWriteBack(std::span<const std::byte> range) noexcept {
  // esp_cache_msync takes `void*` for both directions; C2M only writes cache lines back to memory,
  // nothing is written through the pointer.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast): DEV-006, the SDK takes void* for a clean
  void* const base = const_cast<std::byte*>(range.data());
  return esp_cache_msync(base, range.size(), ESP_CACHE_MSYNC_FLAG_DIR_C2M);
}

int32_t CacheInvalidate(std::span<std::byte> range) noexcept {
  return esp_cache_msync(range.data(), range.size(), ESP_CACHE_MSYNC_FLAG_DIR_M2C);
}

void MemoryBarrier() noexcept {
  __atomic_thread_fence(__ATOMIC_SEQ_CST); // the compiler builtin: no <atomic> in the boundary
}

} // namespace kb::port::esp32::sdk
