/**
 * @file words.hpp
 * @brief A trivially copyable value as 32-bit words and back, for lock-free cells that move a value
 * through `uint32_t` atomics (kb::handlers::Seqlock, kb::runtime::SnapshotCell, RequestRing).
 *
 * - `ToWords(value)` and `FromWords<T>(words)`: the value's bytes in host order, least significant
 * byte first within a word; the bytes past `sizeof(T)` in the last word are zero. Both sides of a
 * cell run on one chip, so the bytes are copied, never reordered.
 * - `PaddingFree<T>`: T has no padding byte and no pointer, proved by the compiler (see below).
 *
 * Why no `memcpy`: MISRA C++:2023 Rule 24.5.2 bans the `<cstring>` copy functions. The bytes are
 * taken with `std::bit_cast` into a `std::byte` array (defined for every trivially copyable T) and
 * moved with shifts.
 *
 * Why `PaddingFree`: a padding byte holds an indeterminate value, and turning it into a number (the
 * shift into a word) is undefined behaviour in C++20. A value with no padding has every byte set,
 * so the copy is defined for every value. The check evaluates `ToWords(T{})` in a constant
 * expression: the compiler must reject a read of an indeterminate byte there, and it rejects a
 * `bit_cast` of a pointer, so a padded type or one with a pointer does not compile. Floats are
 * fine. A type that fails adds explicit fields where the padding was
 * (`std::array<uint8_t, 3U> reserved{}`), which also makes its layout explicit for a cell shared by
 * two images.
 *
 * @code
 * struct Obs { float volts; uint8_t state; std::array<uint8_t, 3U> reserved; uint32_t count; };
 * static_assert(kb::utils::PaddingFree<Obs>);
 * const kb::utils::Words<Obs> w = kb::utils::ToWords(obs);
 * const Obs back = kb::utils::FromWords<Obs>(w);
 * @endcode
 *
 * Experimental, like kb::runtime: the API may change in any release candidate without a deprecation
 * period (components/lib/runtime/README.md, docs/versioning.md).
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The kb-core authors
 */
#ifndef KB_UTILS_WORDS_HPP
#define KB_UTILS_WORDS_HPP

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace kb::utils {

/** @brief Bytes per word. */
inline constexpr std::size_t kWordBytes = 4U;

/** @brief The number of 32-bit words a T occupies. */
template <typename T>
inline constexpr std::size_t kWordsOf = (sizeof(T) + kWordBytes - 1U) / kWordBytes;

/** @brief The words of a T. */
template <typename T>
using Words = std::array<uint32_t, kWordsOf<T>>;

/** @brief The words of `value`; the bytes past `sizeof(T)` in the last word are zero. */
template <typename T>
  requires std::is_trivially_copyable_v<T>
[[nodiscard]] constexpr Words<T> ToWords(const T& value) noexcept {
  const auto bytes = std::bit_cast<std::array<std::byte, sizeof(T)>>(value);
  Words<T> words{};
  for (std::size_t i = 0U; i < sizeof(T); ++i) {
    const auto shift = static_cast<uint32_t>((i % kWordBytes) * 8U);
    words[i / kWordBytes] |= std::to_integer<uint32_t>(bytes[i]) << shift;
  }
  return words;
}

/** @brief The T whose words are `words` (the inverse of ToWords). */
template <typename T>
  requires std::is_trivially_copyable_v<T>
[[nodiscard]] constexpr T FromWords(const Words<T>& words) noexcept {
  std::array<std::byte, sizeof(T)> bytes{};
  for (std::size_t i = 0U; i < sizeof(T); ++i) {
    const auto shift = static_cast<uint32_t>((i % kWordBytes) * 8U);
    bytes[i] = static_cast<std::byte>((words[i / kWordBytes] >> shift) & 0xFFU);
  }
  return std::bit_cast<T>(bytes);
}

namespace detail {
/// Compiles as a constant only when every byte of T{} is set (no padding) and T has no pointer.
template <typename T>
consteval bool EveryByteSet() {
  const Words<T> words = ToWords(T{});
  return words.size() == kWordsOf<T>;
}
} // namespace detail

/**
 * @brief T is trivially copyable, constexpr default constructible, and has no padding byte and no
 * pointer: ToWords() reads only bytes that hold a value. False, never a hard error, for any other
 * type (the constant evaluation fails inside a requires-expression), so a caller can also branch on
 * it.
 */
template <typename T>
concept PaddingFree = std::is_trivially_copyable_v<T> &&
                      requires { typename std::enable_if_t<detail::EveryByteSet<T>()>; };

} // namespace kb::utils

#endif // KB_UTILS_WORDS_HPP
