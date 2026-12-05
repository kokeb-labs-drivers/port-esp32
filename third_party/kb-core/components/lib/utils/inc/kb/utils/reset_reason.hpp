/**
 * @file reset_reason.hpp
 * @brief kb::utils::ResetReason, why the MCU last reset, as a port maps its own reset cause.
 *
 * Shared vocabulary: the `Watchdog` contract returns it (kb/interfaces/watchdog.hpp) and the fault
 * journal stores it in a `Reset` record's value (fault_journal.hpp). It has its own header so a
 * contract names it without including the journal (ADR-0040).
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The kb-core authors
 */
#ifndef KB_UTILS_RESET_REASON_HPP
#define KB_UTILS_RESET_REASON_HPP

#include <cstdint>

namespace kb::utils {

/** @brief Why the MCU last reset, as the port maps its own reset cause. */
enum class ResetReason : uint8_t {
  Unknown = 0,  ///< The port cannot tell.
  PowerOn = 1,  ///< Power-on or brown-out-free cold start.
  External = 2, ///< The reset pin.
  Software = 3, ///< A requested restart.
  Watchdog = 4, ///< A watchdog (task, interrupt or hardware) fired.
  Brownout = 5, ///< Supply below threshold.
  Panic = 6,    ///< A fault handler or panic restarted the MCU.
  Wakeup = 7,   ///< Wake from a deep low-power state.
  Other = 8,    ///< A cause the port knows but kb has no name for (see detail).
};

} // namespace kb::utils

#endif // KB_UTILS_RESET_REASON_HPP
