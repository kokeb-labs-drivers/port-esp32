# Watchdog and system

Two small types: `kb::port::esp32::Watchdog` (the ESP-IDF task watchdog, TWDT, as `kb::iface::Watchdog`) and
`kb::port::esp32::System` (reset cause, restart, die temperature).

!!! warning "Not yet built against ESP-IDF or run on a chip"
    The logic and the boundary files pass the host tests over the ESP-IDF fakes. The calls and values they use
    (`esp_task_wdt_*`, `esp_reset_reason`, `esp_restart`, `temperature_sensor_*`, the reset reason numbers, the
    measurement range) were written from the ESP-IDF v5.5 documentation as known when this was written and are
    not yet compiled against ESP-IDF or exercised on hardware. CI builds the example for the chips; the hardware
    check is the integrator's (see "What is not verified").

## Watchdog

| Call | What |
| --- | --- |
| `Arm(window)` | Sets the TWDT timeout to `window` (panic on a missed kick) and subscribes the calling task; the port never unsubscribes or stops it |
| `Kick()` | `esp_task_wdt_reset()` for the calling task; refused (counted, nothing called) until `Arm()` has succeeded |
| `ResetCause()` | Why the part last reset, read once per boot |
| `Armed()`, `RefusedKicks()`, `LastError()` | State, the kicks that reached no subscribed task, the last `Arm()` outcome with the `esp_err_t` |

| Result of `Arm()` | Meaning |
| --- | --- |
| `Ok` | Armed, or already armed with the same window |
| `InvalidArgument` | Window 0, longer than `WatchdogConfig::max_window` (default 30 s), or refused by the SDK |
| `AlreadyStarted` | Armed with another window; the running window is not touched |
| `Busy` | Another task is arming right now |
| other | The SDK refused a step (`LastError().Detail()` is the `esp_err_t`). The TWDT may hold the new timeout and panic setting with no task subscribed; arm again |

What it is, and what it is not:

- The TWDT is software supervision: a timer of the chip counts the timeout and an interrupt checks that every
  subscribed task kicked in time. It catches a task that stalls, not a CPU that runs with interrupts disabled.
- The port sets `trigger_panic`, so a missed window ends in the panic handler. Whether the part then restarts is
  the application's panic setting (`CONFIG_ESP_SYSTEM_PANIC`), which the port does not change.
- One task is watched: the task that made the successful `Arm()` call (a second `Arm()` with the same window
  from another task watches that task too). Kick from a watched task; a kick from another task is refused by the
  SDK and counted, and the SDK logs it inside a critical section, so it is slow and must not be a habit. Task
  context only, never from an interrupt handler.
- The application must build with `CONFIG_ESP_TASK_WDT_EN=y`; without it the TWDT functions are missing and the
  link fails.
- `Arm()` replaces the application's own TWDT settings (the automatic start of ESP-IDF, with or without idle
  task checks) with the timeout and `WatchdogConfig::idle_core_mask` given; the default, `kIdleFromSdkconfig`,
  keeps the idle checks the sdkconfig asks for (`CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU0` and `_CPU1`), 0 watches
  none. If the TWDT was never initialised the
  port initialises it.
- The TWDT exists once per chip, so the armed state belongs to the port, not to the object: a second `Watchdog`
  sees the first one's window and cannot change it (`AlreadyStarted`).
- Nothing waits: `Arm()` makes a fixed, short sequence of SDK calls. The TWDT counts in milliseconds, so the
  window is used as given, never shorter.

## System

| Call | What |
| --- | --- |
| `ResetCause()` | The mapped `esp_reset_reason()`, read from the SDK on first use and kept for the whole boot |
| `Restart()` | `esp_restart()`: runs the application's shutdown handlers, then restarts; does not return on a target |
| `DieTemperatureMilliCelsius()` | One reading of the die sensor in thousandths of a degree Celsius, as a `kb::Result<int32_t>` |

Reset reasons map as follows (`MapEspResetReason()`):

| ESP-IDF | `kb::utils::ResetReason` |
| --- | --- |
| `ESP_RST_POWERON` | `PowerOn` |
| `ESP_RST_EXT` | `External` |
| `ESP_RST_SW` | `Software` |
| `ESP_RST_PANIC`, `ESP_RST_CPU_LOCKUP` | `Panic` |
| `ESP_RST_INT_WDT`, `ESP_RST_TASK_WDT`, `ESP_RST_WDT` | `Watchdog` |
| `ESP_RST_DEEPSLEEP` | `Wakeup` |
| `ESP_RST_BROWNOUT`, `ESP_RST_PWR_GLITCH` | `Brownout` |
| `ESP_RST_SDIO`, `ESP_RST_USB`, `ESP_RST_JTAG`, `ESP_RST_EFUSE` | `Other` |
| `ESP_RST_UNKNOWN`, any other value | `Unknown` |

The die temperature sensor is installed and enabled by the first successful reading and stays enabled. It reads
the die, not the board or the air, and its accuracy depends on the chip and the range (the port asks for 20 to
100 degrees Celsius, a range ESP-IDF offers on the ESP32-S2, -S3, -C3, -C6 and -H2 as far as known; the ESP32-P4
and -C5 are unverified, and an unsupported range is refused with `InvalidArgument`): use it to see trends and gross overheating. A reading that is not a finite number is
`BusError` (`ESP_ERR_INVALID_RESPONSE`), never a value. A chip without the sensor reports `Unsupported`;
a second task calling while the first sets it up gets `Busy`.

| Type | State | Copies |
| --- | --- | --- |
| `Watchdog` | The config, a refused-kick counter, the last outcome; the armed phase is the port's | Not copyable; the armed state is shared by all |
| `System` | None (the reset cause and the sensor phase are the port's) | Any number |

## What is not verified

- A compile of the boundary files against real ESP-IDF headers: the fakes in `tests/fakes/esp-idf/` follow
  the signatures from memory of v5.5 (`esp_task_wdt_reconfigure`, `esp_task_wdt_status`, the names and values of
  `esp_reset_reason_t` including `ESP_RST_EFUSE` and `ESP_RST_USB`, `TEMPERATURE_SENSOR_CONFIG_DEFAULT`, the
  component names `esp_system` and `esp_driver_tsens` in `CMakeLists.txt`). The reset reason numbers are
  `static_assert`ed in `src/boundary/system.cpp`, so a mismatch stops the build.
- That the measurement range 20 to 100 degrees is accepted by every chip (ESP-IDF refuses a range it does not
  offer with `ESP_ERR_INVALID_ARG`).
- On hardware: that a stalled task is reset within the window, that the reset reason then reads `Watchdog`, and
  the reset reason after a power-on, a restart and a brown-out. These are hardware checks for the integrator.
