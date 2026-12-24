// Reads a fuzz input as a sequence of values; past the end every read is zero. Host-only test code.
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Kokeb Labs
#ifndef KB_PORT_ESP32_FUZZ_INPUT_HPP
#define KB_PORT_ESP32_FUZZ_INPUT_HPP

#include <cstddef>
#include <cstdint>

/** @brief Fails the fuzz run (a crash libFuzzer records) when `condition` does not hold. */
#define FUZZ_CHECK(condition)                                                                      \
  do {                                                                                             \
    if (!(condition)) {                                                                            \
      __builtin_trap();                                                                            \
    }                                                                                              \
  } while (false)

class FuzzInput {
public:
  FuzzInput(const uint8_t* data, std::size_t size) noexcept : data_(data), size_(size) {}
  [[nodiscard]] bool Done() const noexcept {
    return used_ >= size_;
  }
  [[nodiscard]] uint8_t Byte() noexcept {
    return Done() ? uint8_t{0U} : data_[used_++];
  }
  [[nodiscard]] uint16_t Word() noexcept {
    const uint32_t low = Byte();
    return static_cast<uint16_t>(low | (static_cast<uint32_t>(Byte()) << 8U));
  }
  [[nodiscard]] uint32_t Long() noexcept {
    const uint32_t low = Word();
    return low | (static_cast<uint32_t>(Word()) << 16U);
  }

private:
  const uint8_t* data_;
  std::size_t size_;
  std::size_t used_{0U};
};

#endif
