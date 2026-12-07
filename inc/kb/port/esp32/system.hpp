/**
 * @file system.hpp
 * @brief `kb::port::esp32::System`: the reset cause, a software restart and the die temperature of
 * an ESP32 target.
 *
 * | Call | What |
 * | --- | --- |
 * | `ResetCause()` | Why the part last reset, read from the SDK on first use and kept (see below) |
 * | `Restart()` | Calls `esp_restart()`; it does not return on a target |
 * | `DieTemperatureMilliCelsius()` | One reading of the on-die temperature sensor, in thousandths
 * of a degree Celsius |
 *
 * The reset cause is read once per boot for the whole port: the first call of
 * `System::ResetCause()` or `Watchdog::ResetCause()` reads `esp_reset_reason()`, every later call
 * and every other object returns the same value. Nothing is cleared (the SDK keeps the value for
 * the whole run). The mapping of the SDK's reasons is in `MapEspResetReason()`.
 *
 * `Restart()` runs the shutdown handlers the application registered with ESP-IDF
 * (`esp_register_shutdown_handler`), then restarts. Call it from a task, not from an interrupt
 * handler. On the host test fake it returns after recording the call, so the code after it must be
 * written as if it could run only off target.
 *
 * The die temperature sensor is installed and enabled by the first successful reading and stays
 * enabled (a second reading does no setup). It measures the die, not the board or the air, and its
 * accuracy depends on the chip and the measurement range: use it to see trends and gross
 * overheating, not as a calibrated thermometer. The port asks ESP-IDF for the range 20 to 100
 * degrees Celsius.
 *
 * | Result of `DieTemperatureMilliCelsius()` | Meaning |
 * | --- | --- |
 * | value | One reading |
 * | `Unsupported` | The chip has no temperature sensor in ESP-IDF |
 * | `Busy` | Another task is starting the sensor |
 * | `InvalidArgument`, `Fault`, ... | The SDK refused the setup or the reading; `Detail()` is the
 * `esp_err_t` |
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The port-esp32 authors
 */
#ifndef KB_PORT_ESP32_SYSTEM_HPP
#define KB_PORT_ESP32_SYSTEM_HPP

#include <cstdint>

#include "kb/utils/reset_reason.hpp"
#include "kb/utils/result.hpp"

namespace kb::port::esp32 {

/** @brief The `esp_reset_reason_t` values this port maps (checked against the SDK in
 * src/boundary/system.cpp). */
namespace esp_reset_code {
inline constexpr int32_t kUnknown = 0;   ///< ESP_RST_UNKNOWN.
inline constexpr int32_t kPowerOn = 1;   ///< ESP_RST_POWERON.
inline constexpr int32_t kExternal = 2;  ///< ESP_RST_EXT.
inline constexpr int32_t kSoftware = 3;  ///< ESP_RST_SW.
inline constexpr int32_t kPanic = 4;     ///< ESP_RST_PANIC.
inline constexpr int32_t kIntWdt = 5;    ///< ESP_RST_INT_WDT.
inline constexpr int32_t kTaskWdt = 6;   ///< ESP_RST_TASK_WDT.
inline constexpr int32_t kOtherWdt = 7;  ///< ESP_RST_WDT.
inline constexpr int32_t kDeepSleep = 8; ///< ESP_RST_DEEPSLEEP.
inline constexpr int32_t kBrownout = 9;  ///< ESP_RST_BROWNOUT.
inline constexpr int32_t kSdio = 10;     ///< ESP_RST_SDIO.
inline constexpr int32_t kUsb = 11;      ///< ESP_RST_USB.
inline constexpr int32_t kJtag = 12;     ///< ESP_RST_JTAG.
inline constexpr int32_t kEfuse = 13;    ///< ESP_RST_EFUSE.
} // namespace esp_reset_code

/**
 * @brief The reason of an `esp_reset_reason_t` value.
 *
 * | ESP-IDF | kb::utils::ResetReason |
 * | --- | --- |
 * | `ESP_RST_POWERON` | `PowerOn` |
 * | `ESP_RST_EXT` | `External` |
 * | `ESP_RST_SW` | `Software` |
 * | `ESP_RST_PANIC` | `Panic` |
 * | `ESP_RST_INT_WDT`, `ESP_RST_TASK_WDT`, `ESP_RST_WDT` | `Watchdog` |
 * | `ESP_RST_DEEPSLEEP` | `Wakeup` |
 * | `ESP_RST_BROWNOUT` | `Brownout` |
 * | `ESP_RST_SDIO`, `ESP_RST_USB`, `ESP_RST_JTAG`, `ESP_RST_EFUSE` | `Other` |
 * | `ESP_RST_UNKNOWN` and any value not listed | `Unknown` |
 */
[[nodiscard]] kb::utils::ResetReason MapEspResetReason(int32_t code) noexcept;

/** @brief The chip: reset cause, restart, die temperature. Holds no state; any number may exist. */
class System {
public:
  /** @brief Why the part last reset; read from the SDK on first use, then the same value for ever.
   */
  [[nodiscard]] kb::utils::ResetReason ResetCause() const noexcept;
  /** @brief `esp_restart()`; does not return on a target. */
  void Restart() noexcept;
  /** @brief One reading of the die temperature in thousandths of a degree Celsius (see above). */
  [[nodiscard]] kb::Result<int32_t> DieTemperatureMilliCelsius() noexcept;
};

} // namespace kb::port::esp32

#endif // KB_PORT_ESP32_SYSTEM_HPP
