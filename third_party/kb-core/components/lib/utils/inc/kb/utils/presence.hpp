/**
 * @file presence.hpp
 * @brief kb::Presence, kb::PresenceEntry<Part> and kb::PartSet<Part, N>: whether each part of a
 * board is there and usable, and why not (ADR-0037 point 3).
 *
 * A HAL names its parts with its own `enum class Part`, dense from 0; nothing here knows a part.
 * `NotFitted` comes only from the board description; `Absent` means nothing answered (or a
 * floating-bus identity); `Blocked` is derived from dependencies and names the first cause of the
 * chain (`root`).
 *
 * Experimental, like kb::runtime: the API may change in any release candidate without a deprecation
 * period (components/lib/runtime/README.md, docs/versioning.md).
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The kb-core authors
 */
#ifndef KB_UTILS_PRESENCE_HPP
#define KB_UTILS_PRESENCE_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "kb/utils/status.hpp"

namespace kb {

/** @brief Whether a part is there and usable. */
enum class Presence : uint8_t {
  NotFitted = 0, ///< Not on this board (from the board description only).
  Probing = 1,   ///< Being probed, or its owner is silent (cause Timeout).
  Ok = 2,        ///< There and working.
  Degraded = 3,  ///< There and usable with reduced function (detail names the fallback).
  Absent = 4,    ///< Nothing answered after the probe budget (or a floating-bus identity).
  Faulted = 5,   ///< It answered but failed (start-up, live checks or a fatal error).
  Blocked = 6,   ///< Waiting for a dependency (`root` names the first cause).
};

/** @brief The number of `Presence` values. */
inline constexpr uint8_t kPresenceCount = 7U;

namespace detail {
/// The names of the Presence values, indexed by value.
inline constexpr std::array<const char*, kPresenceCount> kPresenceNames{
    "NotFitted", "Probing", "Ok", "Degraded", "Absent", "Faulted", "Blocked"};
} // namespace detail

/** @brief The enumerator's name, for logs; "Unknown" for an out-of-range value. */
[[nodiscard]] constexpr const char* ToString(Presence presence) noexcept {
  const auto index = static_cast<std::size_t>(presence);
  return (index < detail::kPresenceNames.size()) ? detail::kPresenceNames[index] : "Unknown";
}

/** @brief True for `Ok` and `Degraded`: the part may be used. */
[[nodiscard]] constexpr bool IsUsable(Presence p) noexcept {
  return (p == Presence::Ok) || (p == Presence::Degraded);
}

/**
 * @brief The presence of one part with its cause.
 * @tparam Part The HAL's part enum.
 */
template <typename Part>
struct PresenceEntry {
  Part part{};                          ///< The part.
  Presence presence{Presence::Probing}; ///< Its presence.
  kb::Status cause{kb::Status::Ok};     ///< Why it is not Ok (Ok when it is).
  uint32_t detail{0U};                  ///< The driver's code, or the fallback of Degraded.
  Part root{}; ///< For Blocked: the first part of the chain that is not Blocked.
};

/**
 * @brief A set of parts: one bit per part, sized by the HAL's part count (no fixed limit).
 * @tparam Part The HAL's part enum, dense from 0.
 * @tparam N The number of parts.
 */
template <typename Part, std::size_t N>
  requires(std::is_enum_v<Part> && (N >= 1U))
class PartSet {
public:
  constexpr PartSet() noexcept = default;

  /** @brief The number of parts the set can hold. */
  [[nodiscard]] static constexpr std::size_t Capacity() noexcept {
    return N;
  }

  /** @brief True when `p` is one of the N parts. */
  [[nodiscard]] static constexpr bool InRange(Part p) noexcept {
    return indexOf(p) < N;
  }

  /** @brief Adds `p`; a part outside the N is ignored. Returns *this. */
  constexpr PartSet& Insert(Part p) noexcept {
    if (InRange(p)) {
      words_[indexOf(p) / kBits] |= bitOf(p);
    }
    return *this;
  }

  /** @brief Removes `p`. Returns *this. */
  constexpr PartSet& Erase(Part p) noexcept {
    if (InRange(p)) {
      words_[indexOf(p) / kBits] &= ~bitOf(p);
    }
    return *this;
  }

  /** @brief True when `p` is in the set. */
  [[nodiscard]] constexpr bool Contains(Part p) const noexcept {
    return InRange(p) && ((words_[indexOf(p) / kBits] & bitOf(p)) != 0U);
  }

  /** @brief The number of parts in the set. */
  [[nodiscard]] constexpr std::size_t Count() const noexcept {
    std::size_t n = 0U;
    for (std::size_t i = 0U; i < N; ++i) {
      if ((words_[i / kBits] & (1U << static_cast<uint32_t>(i % kBits))) != 0U) {
        ++n;
      }
    }
    return n;
  }

  /** @brief True when the set holds no part. */
  [[nodiscard]] constexpr bool Empty() const noexcept {
    return Count() == 0U;
  }

  /** @brief The parts in this set or in `other`. */
  [[nodiscard]] constexpr PartSet Union(const PartSet& other) const noexcept {
    PartSet out = *this;
    for (std::size_t w = 0U; w < kWords; ++w) {
      out.words_[w] |= other.words_[w];
    }
    return out;
  }

  /** @brief The parts in both this set and `other`. */
  [[nodiscard]] constexpr PartSet Intersect(const PartSet& other) const noexcept {
    PartSet out = *this;
    for (std::size_t w = 0U; w < kWords; ++w) {
      out.words_[w] &= other.words_[w];
    }
    return out;
  }

  /** @brief The parts in this set and not in `other`. */
  [[nodiscard]] constexpr PartSet Minus(const PartSet& other) const noexcept {
    PartSet out = *this;
    for (std::size_t w = 0U; w < kWords; ++w) {
      out.words_[w] &= ~other.words_[w];
    }
    return out;
  }

  /** @brief The part with the lowest value in the set; `fallback` when the set is empty. */
  [[nodiscard]] constexpr Part First(Part fallback) const noexcept {
    Part out = fallback;
    bool found = false;
    for (std::size_t i = 0U; i < N; ++i) {
      const bool set = (words_[i / kBits] & (1U << static_cast<uint32_t>(i % kBits))) != 0U;
      if ((!found) && set) {
        out = static_cast<Part>(static_cast<std::underlying_type_t<Part>>(i));
        found = true;
      }
    }
    return out;
  }

  /** @brief Equality of two sets. */
  [[nodiscard]] friend constexpr bool operator==(const PartSet& a, const PartSet& b) noexcept {
    bool same = true;
    for (std::size_t w = 0U; w < kWords; ++w) {
      same = same && (a.words_[w] == b.words_[w]);
    }
    return same;
  }

private:
  static constexpr std::size_t kBits = 32U;
  static constexpr std::size_t kWords = (N + kBits - 1U) / kBits;

  [[nodiscard]] static constexpr std::size_t indexOf(Part p) noexcept {
    return static_cast<std::size_t>(static_cast<std::underlying_type_t<Part>>(p));
  }
  [[nodiscard]] static constexpr uint32_t bitOf(Part p) noexcept {
    return 1U << static_cast<uint32_t>(indexOf(p) % kBits);
  }

  std::array<uint32_t, kWords> words_{};
};

} // namespace kb

#endif // KB_UTILS_PRESENCE_HPP
