/**
 * @file outcome.hpp
 * @brief kb::Outcome, what a mutator did, and kb::Completion, where an exactly-once request is
 * (ADR-0037 point 3).
 *
 * | Kind | Meaning |
 * | --- | --- |
 * | `Done` | the effect happened and was verified in this call (the owner context's own call) |
 * | `Pending` | not done yet; confirm with the ticket (the owner's observation shows `applied_seq
 * >= ticket`, or the request ring's Poll() reports the completion; each mutator's doc says which) |
 * | `Refused` | nothing was done; the status says why |
 *
 * Nobody gets `Done` for an effect they did not cause (review findings M3 and M6): a context that
 * is not the owner holds only channel endpoints (a reader, an intent cell, a ring producer, a
 * SafeLine), and none of them returns `Done`. The fields are private, so an Outcome cannot be
 * written field by field; `Pending` carries `NotReady`, so code that looks only at the status
 * never takes it for a finished effect.
 *
 * Experimental, like kb::runtime: the API may change in any release candidate without a deprecation
 * period (components/lib/runtime/README.md, docs/versioning.md).
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The kb-core authors
 */
#ifndef KB_UTILS_OUTCOME_HPP
#define KB_UTILS_OUTCOME_HPP

#include <array>
#include <cstddef>
#include <cstdint>

#include "kb/utils/status.hpp"

namespace kb {

/** @brief What a mutator did. */
enum class OutcomeKind : uint8_t {
  Done = 0,    ///< The effect happened and was verified in this call.
  Pending = 1, ///< Not done yet; confirm with the ticket.
  Refused = 2, ///< Nothing was done; the status says why.
};

/** @brief What a mutator did, with its status and ticket. Made only by the factories below. */
class Outcome {
public:
  /** @brief A refusal for `NotReady` (the value of a default Outcome). */
  constexpr Outcome() noexcept = default;

  /** @brief The effect happened in this call; `status` is its verified result. */
  [[nodiscard]] static constexpr Outcome Done(kb::Status status) noexcept {
    return make(OutcomeKind::Done, status, 0U);
  }

  /** @brief Not done yet; `ticket` is what the caller confirms it with. */
  [[nodiscard]] static constexpr Outcome Pending(uint32_t ticket) noexcept {
    return make(OutcomeKind::Pending, kb::Status::NotReady, ticket);
  }

  /** @brief Nothing was done, because of `status`. `Refused(Ok)` is a programming error, recorded
   * as `Fault`. */
  [[nodiscard]] static constexpr Outcome Refused(kb::Status status) noexcept {
    const kb::Status reason = (status == kb::Status::Ok) ? kb::Status::Fault : status;
    return make(OutcomeKind::Refused, reason, 0U);
  }

  /** @brief What was done. */
  [[nodiscard]] constexpr OutcomeKind Kind() const noexcept {
    return kind_;
  }
  /** @brief The verified result for `Done`, the reason for `Refused`, `NotReady` for `Pending`. */
  [[nodiscard]] constexpr kb::Status Code() const noexcept {
    return status_;
  }
  /** @brief The ticket of a `Pending` outcome; 0 otherwise. */
  [[nodiscard]] constexpr uint32_t Ticket() const noexcept {
    return ticket_;
  }
  /** @brief True only for `Done` with `Ok`: the effect happened and was verified. */
  [[nodiscard]] constexpr bool IsDoneOk() const noexcept {
    return (kind_ == OutcomeKind::Done) && (status_ == kb::Status::Ok);
  }

private:
  [[nodiscard]] static constexpr Outcome make(OutcomeKind kind, kb::Status status,
                                              uint32_t ticket) noexcept {
    Outcome o{};
    o.kind_ = kind;
    o.status_ = status;
    o.ticket_ = ticket;
    return o;
  }

  OutcomeKind kind_{OutcomeKind::Refused};
  kb::Status status_{kb::Status::NotReady};
  uint32_t ticket_{0U};
};

/**
 * @brief Where an exactly-once request is. A caller's deadline is the caller's own business: it
 * compares its own clock, so there is no Timeout state.
 */
enum class CompletionState : uint8_t {
  Pending = 0, ///< Not finished yet (queued or running).
  Done = 1,    ///< Finished by the owner; `status` is its result.
  Lost = 2,    ///< The record was reused, the owner restarted or the ticket is unknown; the
               ///< effect is unknown.
};

/** @brief The number of `CompletionState` values. */
inline constexpr uint8_t kCompletionStateCount = 3U;

namespace detail {
/// The names of the CompletionState values, indexed by value.
inline constexpr std::array<const char*, kCompletionStateCount> kCompletionStateNames{
    "Pending", "Done", "Lost"};
/// The names of the OutcomeKind values, indexed by value.
inline constexpr std::array<const char*, 3U> kOutcomeKindNames{"Done", "Pending", "Refused"};
} // namespace detail

/** @brief The enumerator's name, for logs; "Unknown" for an out-of-range value. */
[[nodiscard]] constexpr const char* ToString(CompletionState state) noexcept {
  const auto index = static_cast<std::size_t>(state);
  return (index < detail::kCompletionStateNames.size()) ? detail::kCompletionStateNames[index]
                                                        : "Unknown";
}

/** @brief The enumerator's name, for logs; "Unknown" for an out-of-range value. */
[[nodiscard]] constexpr const char* ToString(OutcomeKind kind) noexcept {
  const auto index = static_cast<std::size_t>(kind);
  return (index < detail::kOutcomeKindNames.size()) ? detail::kOutcomeKindNames[index] : "Unknown";
}

/** @brief An exactly-once request's state, its result and the owner's detail code. */
struct Completion {
  CompletionState state{CompletionState::Pending}; ///< Where the request is.
  kb::Status status{kb::Status::NotReady};         ///< The owner's result when Done; why otherwise.
  uint32_t detail{0U};                             ///< The owner's detail (vendor code) when Done.

  /** @brief True when the owner finished the request with `Ok`. */
  [[nodiscard]] constexpr bool IsDoneOk() const noexcept {
    return (state == CompletionState::Done) && (status == kb::Status::Ok);
  }
};

} // namespace kb

#endif // KB_UTILS_OUTCOME_HPP
