// System over the fake esp_system and temperature sensor: the reset reason map, the restart, the
// die temperature. Test code. SPDX-License-Identifier: MIT Copyright (c) 2026 The port-esp32
// authors
#include <array>
#include <cstdint>
#include <limits>

#include "support.hpp"
#include "system_state.hpp"

namespace {
using kb::utils::ResetReason;

void NewBoot() {
  namespace detail = kb::port::esp32::detail;
  detail::State().cause.store(detail::kCauseUnread);
  detail::State().twdt_phase.store(detail::kPhaseIdle);
  detail::State().tsens_phase.store(detail::kPhaseIdle);
}
} // namespace

KB_TEST("system: each SDK reset reason maps to its kb reason") {
  struct Row {
    esp_reset_reason_t sdk;
    ResetReason reason;
  };
  const std::array<Row, 16> rows{{{ESP_RST_UNKNOWN, ResetReason::Unknown},
                                  {ESP_RST_POWERON, ResetReason::PowerOn},
                                  {ESP_RST_EXT, ResetReason::External},
                                  {ESP_RST_SW, ResetReason::Software},
                                  {ESP_RST_PANIC, ResetReason::Panic},
                                  {ESP_RST_INT_WDT, ResetReason::Watchdog},
                                  {ESP_RST_TASK_WDT, ResetReason::Watchdog},
                                  {ESP_RST_WDT, ResetReason::Watchdog},
                                  {ESP_RST_DEEPSLEEP, ResetReason::Wakeup},
                                  {ESP_RST_BROWNOUT, ResetReason::Brownout},
                                  {ESP_RST_SDIO, ResetReason::Other},
                                  {ESP_RST_USB, ResetReason::Other},
                                  {ESP_RST_JTAG, ResetReason::Other},
                                  {ESP_RST_EFUSE, ResetReason::Other},
                                  {ESP_RST_PWR_GLITCH, ResetReason::Brownout},
                                  {ESP_RST_CPU_LOCKUP, ResetReason::Panic}}};
  for (const Row& row : rows) {
    Fresh();
    NewBoot();
    fake::ResetReason(row.sdk);
    KB_CHECK(esp::System{}.ResetCause() == row.reason);
  }
  KB_CHECK(esp::MapEspResetReason(kb_test::Rt(99)) ==
           ResetReason::Unknown); // a value this port does not know
  KB_CHECK(esp::MapEspResetReason(kb_test::Rt(-1)) == ResetReason::Unknown);
}

KB_TEST("system: the reset reason is read once however often it is asked") {
  Fresh();
  NewBoot();
  fake::ResetReason(ESP_RST_BROWNOUT);
  const esp::System sys{};
  KB_CHECK(sys.ResetCause() == ResetReason::Brownout);
  fake::ResetReason(ESP_RST_EXT);
  KB_CHECK(sys.ResetCause() == ResetReason::Brownout);
  KB_CHECK(esp::System{}.ResetCause() == ResetReason::Brownout);
  KB_CHECK_EQ(fake::Calls("esp_reset_reason"), 1U);
}

KB_TEST("system: Restart calls esp_restart once") {
  Fresh();
  esp::System sys{};
  sys.Restart();
  KB_CHECK_EQ(fake::Calls("esp_restart"), 1U);
}

KB_TEST("system: the die temperature is set up once and read in thousandths of a degree") {
  Fresh();
  NewBoot();
  fake::DieCelsius(41.5F);
  esp::System sys{};
  const kb::Result<int32_t> first = sys.DieTemperatureMilliCelsius();
  KB_REQUIRE(first.IsOk());
  KB_CHECK_EQ(first.Value(), 41500);
  KB_CHECK(fake::TsensEnabled());
  fake::DieCelsius(-12.25F);
  const kb::Result<int32_t> second = sys.DieTemperatureMilliCelsius();
  KB_REQUIRE(second.IsOk());
  KB_CHECK_EQ(second.Value(), -12250);
  KB_CHECK_EQ(fake::Calls("temperature_sensor_install"), 1U);
  KB_CHECK_EQ(fake::Calls("temperature_sensor_enable"), 1U);
}

KB_TEST("system: a refused sensor setup is reported, undone, and retried on the next call") {
  Fresh();
  NewBoot();
  esp::System sys{};
  fake::Fail("temperature_sensor_install", ESP_ERR_NO_MEM);
  const kb::Result<int32_t> bad = sys.DieTemperatureMilliCelsius();
  KB_CHECK(FailedWith(bad, Status::Fault, ESP_ERR_NO_MEM));
  fake::Fail("temperature_sensor_enable", ESP_ERR_INVALID_STATE);
  KB_CHECK(FailedWith(sys.DieTemperatureMilliCelsius(), Status::NotReady, ESP_ERR_INVALID_STATE));
  KB_CHECK_EQ(fake::Calls("temperature_sensor_uninstall"), 1U); // the half-made sensor was removed
  KB_CHECK(sys.DieTemperatureMilliCelsius().IsOk());
}

KB_TEST("system: a failing or implausible reading is an error, not a number") {
  Fresh();
  NewBoot();
  esp::System sys{};
  KB_REQUIRE(sys.DieTemperatureMilliCelsius().IsOk());
  fake::Fail("temperature_sensor_get_celsius", ESP_ERR_TIMEOUT);
  KB_CHECK(FailedWith(sys.DieTemperatureMilliCelsius(), Status::Timeout, ESP_ERR_TIMEOUT));
  fake::DieCelsius(125.5F); // a hot die is a reading, not an error
  const kb::Result<int32_t> hot = sys.DieTemperatureMilliCelsius();
  KB_REQUIRE(hot.IsOk());
  KB_CHECK_EQ(hot.Value(), 125500);
  fake::DieCelsius(std::numeric_limits<float>::infinity());
  KB_CHECK(
      FailedWith(sys.DieTemperatureMilliCelsius(), Status::BusError, ESP_ERR_INVALID_RESPONSE));
  fake::DieCelsius(std::numeric_limits<float>::quiet_NaN());
  KB_CHECK(
      FailedWith(sys.DieTemperatureMilliCelsius(), Status::BusError, ESP_ERR_INVALID_RESPONSE));
}

KB_TEST("system: a sensor being set up by another task makes this call Busy") {
  Fresh();
  NewBoot();
  esp::System sys{};
  static esp::System* inner_sys = &sys;
  static kb::Result<int32_t> inner = kb::Result<int32_t>::Success(0);
  fake::Hook(
      "temperature_sensor_install", [](void*) { inner = inner_sys->DieTemperatureMilliCelsius(); },
      nullptr);
  KB_CHECK(sys.DieTemperatureMilliCelsius().IsOk());
  KB_CHECK(FailedWith(inner, Status::Busy, ESP_ERR_NOT_FINISHED));
}
