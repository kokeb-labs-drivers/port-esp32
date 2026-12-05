/**
 * @file watchdog.hpp
 * @brief The `Watchdog` contract: the hardware watchdog a domain's safety context kicks only on a
 * clean liveness verdict (ADR-0037 points 1 and 7), with `WatchdogRef`.
 *
 * | Concept | Member | Meaning |
 * | --- | --- | --- |
 * | `Watchdog` | `kb::Status Arm(kb::Milliseconds window) noexcept` | Starts the watchdog with
 * `window` (rounded up by the port to what the hardware offers); once armed it cannot be stopped |
 * | | `void Kick() noexcept` | Restarts the window; never blocks |
 * | | `kb::utils::ResetReason ResetCause() const noexcept` | Why the part last reset (the fault
 * journal's vocabulary), read at start-up |
 *
 * `Arm` returns `InvalidArgument` for a window the hardware cannot hold, `AlreadyStarted` when it
 * is already armed with another window, and `Ok` when it runs with `window` or longer.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The kb-core authors
 */
#ifndef KB_INTERFACES_WATCHDOG_HPP
#define KB_INTERFACES_WATCHDOG_HPP

#include <concepts>

#include "kb/utils/fault_journal.hpp"
#include "kb/utils/status.hpp"
#include "kb/utils/time.hpp"

namespace kb::iface {

/** @brief The hardware watchdog of one domain. */
template <typename W>
concept Watchdog = requires(W& dog, const W& cdog, kb::Milliseconds window) {
  { dog.Arm(window) } noexcept -> std::same_as<kb::Status>;
  { dog.Kick() } noexcept -> std::same_as<void>;
  { cdog.ResetCause() } noexcept -> std::same_as<kb::utils::ResetReason>;
};

} // namespace kb::iface

#endif // KB_INTERFACES_WATCHDOG_HPP
