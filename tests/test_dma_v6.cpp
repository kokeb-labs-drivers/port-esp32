// The DMA memory rule on ESP-IDF 6, where esp_dma_is_buffer_alignment_satisfied is gone: the port
// applies the same rule from esp_ptr_dma_capable and esp_cache_get_alignment. Test code.
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The port-esp32 authors
#include <array>
#include <cstdint>
#include <span>

#include "support.hpp"

KB_TEST("dma v6: memory is usable when start and length are whole words and cache lines") {
  Fresh();
  alignas(64) std::array<uint8_t, 256> block{};
  const auto usable = [&block](std::size_t offset, std::size_t length) {
    return esp::DmaMemoryUsable(std::span<const uint8_t>(block).subspan(offset, length));
  };
  fake::CacheAlign(0U); // a chip without a cache: the word rule only
  KB_CHECK(usable(0U, 128U));
  KB_CHECK(usable(4U, 8U));
  KB_CHECK(!usable(1U, 8U)); // start not on a word
  KB_CHECK(!usable(0U, 7U)); // length not whole words
  KB_CHECK(!usable(0U, 0U)); // nothing
  fake::CacheAlign(64U);     // a cache line in front of DMA-capable RAM: lcm(4, 64)
  KB_CHECK(usable(0U, 128U));
  KB_CHECK(usable(64U, 64U));
  KB_CHECK(!usable(4U, 64U)); // a word, not a line
  KB_CHECK(!usable(0U, 96U)); // not whole lines
  fake::DmaCapable(false);
  KB_CHECK(!usable(0U, 128U)); // not DMA-capable RAM
}

KB_TEST("dma v6: the last byte must be DMA-capable too, not only the first") {
  Fresh();
  alignas(64) std::array<uint8_t, 256> block{};
  fake::CacheAlign(0U);
  fake::DmaCapableRange(block.data(), block.data() + 127U); // the first half only
  KB_CHECK(esp::DmaMemoryUsable(std::span<const uint8_t>(block).subspan(0U, 128U)));
  KB_CHECK(!esp::DmaMemoryUsable(std::span<const uint8_t>(block).subspan(0U, 132U)));
  KB_CHECK(!esp::DmaMemoryUsable(std::span<const uint8_t>(block).subspan(128U, 64U)));
  fake::DmaCapableRange(nullptr, nullptr);
  KB_CHECK(esp::DmaMemoryUsable(std::span<const uint8_t>(block).subspan(0U, 132U)));
}

KB_TEST("dma v6: a cache line below the word size changes nothing, and 128 bytes is a unit") {
  Fresh();
  alignas(128) std::array<uint8_t, 512> block{};
  const auto usable = [&block](std::size_t offset, std::size_t length) {
    return esp::DmaMemoryUsable(std::span<const uint8_t>(block).subspan(offset, length));
  };
  fake::CacheAlign(2U); // not a real line: below the word, the word rule stays
  KB_CHECK(usable(4U, 8U));
  KB_CHECK(!usable(2U, 8U));
  fake::CacheAlign(128U);
  KB_CHECK(usable(128U, 256U));
  KB_CHECK(!usable(64U, 128U));
  KB_CHECK(!usable(0U, 192U));
}
