/**
 * @file reading.hpp
 * @brief kb::Reading<T>: a value with the reason it may or may not be used (ADR-0037 point 3).
 *
 * Two rules keep a frozen value from looking fresh (review finding M8):
 *
 * - `sample_seq` moves with every new sample, a failed one included, and never on a re-publish. A
 *   producer that marks an old value `Stale` keeps `sample_seq` and `sampled_at_us` (MarkStale()).
 * - Age is judged by the reader, on the reader's clock, from the last time the sequence moved
 *   (kb::runtime::SnapshotReader), never from a time stamp the producer could re-stamp.
 *   `sampled_at_us` is the producer domain's clock: a reader in another domain must not compare it
 *   with its own clock.
 *
 * @code
 * // Producer (the owner context of the sensor):
 * kb::Reading<int32_t> r = kb::NewSample(last, raw_mbar, kb::Quality::Ok, now);
 * @endcode
 *
 * Experimental, like kb::runtime: the API may change in any release candidate without a deprecation
 * period (components/lib/runtime/README.md, docs/versioning.md).
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The kb-core authors
 */
#ifndef KB_UTILS_READING_HPP
#define KB_UTILS_READING_HPP

#include <array>
#include <cstddef>
#include <cstdint>

#include "kb/utils/time.hpp"

namespace kb {

/** @brief Why a value may or may not be used. "No data" is `NotYet`, never a zero value tagged
 * `Ok`. */
enum class Quality : uint8_t {
  NotYet = 0, ///< No sample was ever taken.
  Ok = 1,     ///< A good sample within its age limits.
  Stale = 2,  ///< Good when taken, but older than the reader's stale limit.
  Failed = 3, ///< The last sample failed, or nothing new arrived within the reader's fail limit.
  OutOfRange = 4, ///< Taken, but outside the physical or calibrated range.
  NotFitted = 5,  ///< The source is not fitted on this board (from the board description only).
};

/** @brief The number of `Quality` values. */
inline constexpr uint8_t kQualityCount = 6U;

namespace detail {
/// The names of the Quality values, indexed by value.
inline constexpr std::array<const char*, kQualityCount> kQualityNames{
    "NotYet", "Ok", "Stale", "Failed", "OutOfRange", "NotFitted"};
} // namespace detail

/** @brief The enumerator's name, for logs; "Unknown" for an out-of-range value. */
[[nodiscard]] constexpr const char* ToString(Quality quality) noexcept {
  const auto index = static_cast<std::size_t>(quality);
  return (index < detail::kQualityNames.size()) ? detail::kQualityNames[index] : "Unknown";
}

/**
 * @brief A value with why it may be used.
 * @tparam T The value (trivially copyable when it crosses a channel).
 */
template <typename T>
struct Reading {
  T value{};                        ///< The value; meaningful only when `quality` says so.
  Quality quality{Quality::NotYet}; ///< Why it may or may not be used.
  uint32_t sample_seq{
      0U}; ///< Moves with every new sample (a failed one included); never on a re-publish.
  uint64_t sampled_at_us{0U}; ///< The producer domain's clock at the sample; never re-stamped.

  /** @brief True when the quality is `Ok`. */
  [[nodiscard]] constexpr bool IsOk() const noexcept {
    return quality == Quality::Ok;
  }
};

/**
 * @brief The next reading after `last`: a new sample of `value` with `quality`, taken at `at` on
 * the producer's clock. `sample_seq` moves by one.
 */
template <typename T>
[[nodiscard]] constexpr Reading<T> NewSample(const Reading<T>& last, const T& value,
                                             Quality quality, kb::Instant at) noexcept {
  Reading<T> next{};
  next.value = value;
  next.quality = quality;
  next.sample_seq = last.sample_seq + 1U;
  next.sampled_at_us = at.Us();
  return next;
}

/**
 * @brief A failed sample after `last`: the last value is kept (for diagnostics), the quality is
 * `Failed`, and `sample_seq` moves, because a sampling attempt happened at `at`.
 */
template <typename T>
[[nodiscard]] constexpr Reading<T> FailedSample(const Reading<T>& last, kb::Instant at) noexcept {
  Reading<T> next = last;
  next.quality = Quality::Failed;
  next.sample_seq = last.sample_seq + 1U;
  next.sampled_at_us = at.Us();
  return next;
}

/**
 * @brief `r` marked `Stale` by its producer: the value, `sample_seq` and `sampled_at_us` stay
 * exactly as they were, so a sequence-based reader still sees a value that is not moving. A reading
 * that never had a sample stays `NotYet`.
 */
template <typename T>
[[nodiscard]] constexpr Reading<T> MarkStale(const Reading<T>& r) noexcept {
  Reading<T> out = r;
  if (r.quality == Quality::Ok) {
    out.quality = Quality::Stale;
  }
  return out;
}

} // namespace kb

#endif // KB_UTILS_READING_HPP
