// clang-format off
/**
 * @file watchdog.hpp
 * @brief `kb::port::esp32::Watchdog`: the ESP-IDF task watchdog (TWDT) as `kb::iface::Watchdog`.
 *
 * | Call | What |
 * | --- | --- |
 * | `Arm(window)` | Sets the TWDT timeout to `window` and subscribes the calling task; the port never unsubscribes or stops it |
 * | `Kick()` | `esp_task_wdt_reset()` for the calling task; refused (counted, nothing called) until `Arm()` has succeeded |
 * | `ResetCause()` | Why the part last reset, read once per boot (see system.hpp) |
 *
 * What this watchdog is: the TWDT is software supervision. A timer of the chip counts the timeout and an
 * interrupt checks that every subscribed task kicked within it, so it catches a stalled task, not a CPU
 * that runs with interrupts disabled. The port sets the TWDT to panic on a missed kick, so a missed window
 * ends in the panic handler; whether the part then restarts depends on the application's panic
 * configuration (`CONFIG_ESP_SYSTEM_PANIC`), which this port does not change. After such a reset
 * `ResetCause()` is expected to read `Watchdog`; confirm it on the target. The application must build with
 * `CONFIG_ESP_TASK_WDT_EN=y`, or the TWDT functions are missing and the link fails.
 *
 * One task is watched: the task that made the successful `Arm()` call (a second `Arm()` with the same
 * window from another task watches that task too). Kick from a watched task. A kick from any other task
 * is refused by the SDK (`ESP_ERR_NOT_FOUND`) and counted in `RefusedKicks()`; the SDK logs that inside a
 * critical section, so a wrong-task kick is slow and must not be a habit. `Kick()` is for task context
 * only (the SDK takes a short critical section), never from an interrupt handler.
 *
 * The TWDT exists once per chip, so the armed state belongs to the port, not to the object: a second
 * `Watchdog` sees the first one's window. `Arm()` with the same window is `Ok`; with another window it is
 * `AlreadyStarted` and nothing is changed.
 *
 * `Arm()` makes bounded SDK calls only (it never waits). The TWDT counts in milliseconds, so the window is
 * used as given (never shorter); `WatchdogConfig::max_window` bounds what `Arm()` accepts.
 *
 * | Result of `Arm()` | Meaning |
 * | --- | --- |
 * | `Ok` | Armed, or already armed with the same window (the calling task is watched) |
 * | `InvalidArgument` | Window 0, longer than `max_window`, or refused by the SDK |
 * | `AlreadyStarted` | Armed with another window |
 * | `Busy` | Another task is arming |
 * | other | The SDK refused a step; `LastError().Detail()` is the `esp_err_t`. The TWDT may hold the new timeout and panic setting with no task subscribed; arm again |
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The port-esp32 authors
 */
// clang-format on
#ifndef KB_PORT_ESP32_WATCHDOG_HPP
#define KB_PORT_ESP32_WATCHDOG_HPP

// Counters shared between tasks need lock-free std::atomic (as in error.hpp).
// misra-lint: ignore KB-CPP-012
#include <atomic>
#include <cstdint>

#include "kb/interfaces/watchdog.hpp"
#include "kb/port/esp32/error.hpp"
#include "kb/utils/reset_reason.hpp"
#include "kb/utils/result.hpp"
#include "kb/utils/status.hpp"
#include "kb/utils/time.hpp"

namespace kb::port::esp32 {

/** @brief `WatchdogConfig::idle_core_mask`: take the idle task checks from the application's
 * sdkconfig. */
inline constexpr uint32_t kIdleFromSdkconfig = 0xFFFFFFFFU;

/** @brief What the task watchdog is set to. */
struct WatchdogConfig {
  /** @brief The longest window `Arm()` accepts. */
  kb::Milliseconds max_window{30000U};
  /**
   * @brief The idle tasks the TWDT also watches, one bit per core (bit 0 is core 0). The default,
   * `kIdleFromSdkconfig`, keeps what the sdkconfig asks for
   * (`CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU0` and `_CPU1`); 0 watches no idle task. Arming
   * replaces the application's own TWDT settings.
   */
  uint32_t idle_core_mask{kIdleFromSdkconfig};
};

/** @brief The task watchdog; satisfies kb::iface::Watchdog. */
class Watchdog {
public:
  /** @brief Keeps `config`; touches nothing. */
  explicit Watchdog(const WatchdogConfig& config) noexcept : config_(config) {}
  Watchdog(const Watchdog&) = delete;
  Watchdog& operator=(const Watchdog&) = delete;
  Watchdog(Watchdog&&) = delete;
  Watchdog& operator=(Watchdog&&) = delete;
  /** @brief Does nothing: an armed TWDT stays armed. */
  ~Watchdog() noexcept = default;

  /** @brief Arms the TWDT for `window` and subscribes the calling task. See the table above. */
  [[nodiscard]] kb::Status Arm(kb::Milliseconds window) noexcept;
  /** @brief Resets the TWDT for the calling task. Before a successful Arm() nothing is called. */
  void Kick() noexcept;
  /** @brief The reset cause, read once per boot for the whole port. */
  [[nodiscard]] kb::utils::ResetReason ResetCause() const noexcept;
  /** @brief True once the TWDT was armed, by this object or another. */
  [[nodiscard]] bool Armed() const noexcept;
  /** @brief The kicks that did not reach a subscribed task: before the arm, or from another task.
   */
  [[nodiscard]] uint32_t RefusedKicks() const noexcept {
    return refused_.load(std::memory_order_relaxed);
  }
  /** @brief The last Arm() status and its `esp_err_t` in Detail(). */
  [[nodiscard]] kb::Result<void> LastError() const noexcept {
    return error_.Get();
  }

private:
  [[nodiscard]] kb::Status startHardware(kb::Milliseconds window) noexcept;

  WatchdogConfig config_;
  LastErrorRecord error_;
  std::atomic<uint32_t> refused_{0U};
};

static_assert(kb::iface::Watchdog<Watchdog>, "Watchdog satisfies kb::iface::Watchdog");

} // namespace kb::port::esp32

#endif // KB_PORT_ESP32_WATCHDOG_HPP
