// The values a configuration or a result starts with, the numbers of the public enumerations and
// the state of an object that was not brought up yet. An application relies on all of them. Test
// code. SPDX-License-Identifier: MIT Copyright (c) 2026 Kokeb Labs
#include <algorithm>
#include <cstdint>

#include "support.hpp"

namespace {
using kb::Milliseconds;

constexpr esp::CanConfig kCan{};
static_assert((kCan.controller == 0U) && (kCan.tx_pin == -1) && (kCan.rx_pin == -1));
static_assert((kCan.bitrate == 500000U) && (kCan.mode == esp::CanMode::Normal));
static_assert((kCan.tx_queue == 8U) && (kCan.rx_queue == 16U));
static_assert(static_cast<int>(esp::CanMode::ListenOnly) == 2);
static_assert(static_cast<int>(esp::CanState::Recovering) == 3);
constexpr esp::CanStatus kCanStatus{};
static_assert((kCanStatus.tx_error_counter == 0U) && (kCanStatus.rx_error_counter == 0U));
static_assert((kCanStatus.tx_failed == 0U) && (kCanStatus.rx_missed == 0U) &&
              (kCanStatus.bus_errors == 0U));

constexpr esp::I2cConfig kI2c{};
static_assert((kI2c.port == 0U) && (kI2c.clock_hz == 100000U) &&
              (kI2c.timeout == Milliseconds{50U}));
static_assert(!kI2c.internal_pullups && (kI2c.glitch_filter_cycles == 7U) && kI2c.auto_recover);
static_assert(kI2c.stretch_limit_us == 0U);
constexpr esp::I2cStats kI2cStats{};
static_assert((kI2cStats.transfers == 0U) && (kI2cStats.failures == 0U));
static_assert((kI2cStats.recoveries == 0U) && (kI2cStats.lock_timeouts == 0U));

constexpr esp::SpiBusConfig kSpiBus{};
static_assert((kSpiBus.host == 1U) && (kSpiBus.mosi_pin == -1) && (kSpiBus.miso_pin == -1));
static_assert((kSpiBus.sclk_pin == -1) && !kSpiBus.dma && !kSpiBus.dma_fallback);
static_assert((kSpiBus.dma_buffer_bytes == 4092U) && (kSpiBus.interrupt_level == 0U));
constexpr esp::SpiDeviceConfig kSpiDev{};
static_assert((kSpiDev.cs_pin == -1) && (kSpiDev.mode == 0U) && (kSpiDev.clock_hz == 1000000U));
static_assert((kSpiDev.timeout == Milliseconds{20U}) && (kSpiDev.cs_setup_cycles == 0U) &&
              (kSpiDev.cs_hold_cycles == 0U));
constexpr esp::SpiStats kSpiStats{};
static_assert((kSpiStats.transfers == 0U) && (kSpiStats.failures == 0U));
static_assert((kSpiStats.late == 0U) && (kSpiStats.lock_timeouts == 0U));
constexpr esp::SpiStagingRef kStaging{};
static_assert((kStaging.half == 0U) && (kStaging.frame == 0U));
static_assert(static_cast<int>(esp::SpiDmaState::Done) == 2);

static_assert(static_cast<int>(esp::UartParity::Odd) == 2);
static_assert(static_cast<int>(esp::UartStopBits::One) == 1);
static_assert(static_cast<int>(esp::UartStopBits::Two) == 2);
static_assert(esp::uart_flags::kEventsLost == 0x20U);
constexpr esp::UartConfig kUart{};
static_assert((kUart.port == 1U) && (kUart.baud == 115200U) && (kUart.data_bits == 8U));
static_assert((kUart.rx_buffer_bytes == 512U) && (kUart.write_timeout == Milliseconds{100U}));
static_assert((kUart.event_queue == 32U) && !kUart.rs485);
constexpr esp::UartStats kUartStats{};
static_assert((kUartStats.bytes_written == 0U) && (kUartStats.bytes_read == 0U));
static_assert((kUartStats.errors == 0U) && (kUartStats.lock_timeouts == 0U));

static_assert(static_cast<int>(esp::Pull::Down) == 2);
static_assert(static_cast<int>(esp::SafeLevel::High) == 2);

static_assert(static_cast<int>(esp::Target::Esp32) == 0);
static_assert(static_cast<int>(esp::Target::Esp32S2) == 1);
static_assert(static_cast<int>(esp::Target::Esp32S3) == 2);
static_assert(static_cast<int>(esp::Target::Esp32H2) == 5);
static_assert(static_cast<int>(esp::Target::Esp32P4) == 6);
static_assert(esp::kInterruptLimits.priority_bits == 3U);

constexpr esp::PwmConfig kPwm{};
static_assert((kPwm.channel == 0U) && (kPwm.timer == 0U) && (kPwm.frequency_hz == 1000U) &&
              !kPwm.idle_high);

constexpr esp::AdcConfig kAdc{};
static_assert((kAdc.attenuation == esp::AdcAttenuation::Db12) &&
              (kAdc.lock_timeout == Milliseconds{10U}) && (kAdc.default_vref_mv == 0U));
constexpr esp::AdcSample kSample{};
static_assert((kSample.unit == 0U) && (kSample.channel == 0U) && (kSample.raw == 0U));

static_assert(esp::NvsBlobStore::kKeyNameBytes == 6U);
} // namespace

KB_TEST("defaults: an ADC stream starts with no pins, 3 kHz and a pool of four frames") {
  const esp::AdcStreamConfig c{};
  KB_CHECK(std::all_of(c.pins.begin(), c.pins.end(), [](int16_t p) { return p == -1; }));
  KB_CHECK_EQ(c.sample_hz, 3000U);
  KB_CHECK_EQ(c.pool_frames, 4U);
  KB_CHECK(!c.iram_safe);
}

KB_TEST("defaults: an object that was not brought up reports nothing it has not done") {
  Fresh();
  esp::AdcChannel adc{esp::AdcConfig{}};
  KB_CHECK_EQ(adc.FullScale(), 0U);
  KB_CHECK(!adc.Calibrated());
  esp::AdcStreamCore stream{esp::AdcStreamConfig{}};
  KB_CHECK_EQ(stream.LapThresholdUs(), 0U);
  KB_CHECK_EQ(stream.SdkBuffers(), 0U);
  KB_CHECK(!stream.IsOpen());
  esp::SpiBus bus{esp::SpiBusConfig{}};
  KB_CHECK(!bus.DmaActive());
  KB_CHECK_EQ(bus.MaxFrameBytes(), 64U);
  esp::PwmChannel pwm{esp::PwmConfig{}};
  KB_CHECK_EQ(pwm.ResolutionBits(), 0U);
}
