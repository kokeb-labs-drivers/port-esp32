// The port's shared internals: the claim tables (claims.hpp), the per-task outcome records
// (CallerRecord) and the values a configuration starts with.
// Test code. SPDX-License-Identifier: MIT
// Copyright (c) 2026 Kokeb Labs
#include <array>
#include <bit>
#include <cstdint>

#include "claims.hpp"
#include "support.hpp"

namespace {
namespace detail = esp::detail;

// The boundary casts these to ESP-IDF's adc_atten_t.
static_assert(static_cast<int>(esp::AdcAttenuation::Db0) == ADC_ATTEN_DB_0);
static_assert(static_cast<int>(esp::AdcAttenuation::Db2p5) == ADC_ATTEN_DB_2_5);
static_assert(static_cast<int>(esp::AdcAttenuation::Db6) == ADC_ATTEN_DB_6);
static_assert(static_cast<int>(esp::AdcAttenuation::Db12) == ADC_ATTEN_DB_12);

// Every documented limit of the DMA templates is accepted.
static_assert(esp::Psram<16U>::kLineBytes == 16U);
static_assert(esp::Psram<64U>::kLineBytes == 64U);
static_assert(esp::SpiLimits<esp::Target::Esp32, true, 4U>::kBus.max_frame_dma == 4U);
static_assert(esp::SpiLimits<esp::Target::Esp32, true, 4092U>::kBus.max_frame_dma == 4092U);
static_assert(esp::SpiBusLimits(esp::Target::Esp32, true, 4093U).max_frame_dma == 4092U);
static_assert(esp::SpiStaging<4U>::kHalf == 64U);
static_assert(esp::SpiStaging<4092U>::kHalf == 4096U);
static_assert(sizeof(esp::SpiStaging<4U>) == 128U); // two halves
// kb priority 1 to 7 is ESP-IDF level 6 to 0; anything else is 0.
static_assert(esp::InterruptLevelOf(0U) == 0U);
static_assert(esp::InterruptLevelOf(1U) == 6U);
static_assert(esp::InterruptLevelOf(7U) == 0U);
static_assert(esp::InterruptLevelOf(8U) == 0U);
// One bit per DMA master, all different.
static_assert((esp::kMasterGdma | esp::kMasterSpiDma | esp::kMasterI2sDma | esp::kMasterAxiGdma) ==
              0xFU);
} // namespace

KB_TEST("claims: every bit of both words is separate; nothing past the end") {
  detail::BitClaims<2U> bits{};
  KB_CHECK(bits.Claim(0U));
  KB_CHECK(bits.Claim(32U));
  KB_CHECK(bits.Claim(63U));
  KB_CHECK(!bits.Claim(63U));
  KB_CHECK(!bits.Claim(64U));
  bits.Unclaim(64U); // no effect
  bits.Unclaim(32U);
  KB_CHECK(!bits.Claim(0U));
  KB_CHECK(bits.Claim(32U));
}

KB_TEST("claims: ClaimFirst takes the lowest free bit below the limit") {
  detail::BitClaims<1U> bits{};
  KB_CHECK_EQ(bits.ClaimFirst(2U), 0U);
  KB_CHECK_EQ(bits.ClaimFirst(2U), 1U);
  KB_CHECK_EQ(bits.ClaimFirst(2U), 2U); // none free: the limit
  KB_CHECK(bits.Claim(2U));
  for (uint32_t i = 3U; i < 32U; ++i) {
    KB_CHECK_EQ(bits.ClaimFirst(40U), i);
  }
  KB_CHECK_EQ(bits.ClaimFirst(40U), 40U); // the table has 32 bits
}

KB_TEST("claims: a pin list is claimed whole or not at all, -1 skipped, pin 0 included") {
  KB_REQUIRE(detail::ClaimPins(7));
  KB_CHECK(!detail::ClaimPins(0, -1, 5, 7));
  KB_CHECK(detail::ClaimPins(0, 5)); // given back by the refusal
  KB_CHECK(!detail::ClaimPins(0));
  detail::UnclaimPins(0, -1, 5, 7);
  KB_CHECK(detail::ClaimPins(0, 5, 7));
  detail::UnclaimPins(0, 5, 7);
}

KB_TEST("claims: the same controller number is separate for each peripheral") {
  using detail::Hardware;
  const std::array<Hardware, 4> kinds{Hardware::I2c, Hardware::Uart, Hardware::SpiHost,
                                      Hardware::Twai};
  for (const Hardware kind : kinds) {
    KB_CHECK(detail::ClaimHardware(kind, 1U));
  }
  for (const Hardware kind : kinds) {
    KB_CHECK(!detail::ClaimHardware(kind, 1U));
    detail::UnclaimHardware(kind, 1U);
  }
}

KB_TEST("caller records: a task keeps the last four objects' outcomes, the oldest goes first") {
  const esp::CallerRecord a{};
  const esp::CallerRecord b{};
  const esp::CallerRecord c{};
  const esp::CallerRecord d{};
  const esp::CallerRecord e{};
  KB_CHECK_EQ(a.Aux(), 0U);
  static_cast<void>(a.Set(Status::Busy, ESP_ERR_TIMEOUT, 3U));
  static_cast<void>(b.Set(Status::Fault, ESP_FAIL));
  static_cast<void>(c.Set(Status::Fault, ESP_FAIL));
  static_cast<void>(d.Set(Status::Fault, ESP_FAIL));
  KB_CHECK(FailedWith(a.Get(), Status::Busy, ESP_ERR_TIMEOUT));
  KB_CHECK_EQ(a.Aux(), 3U);
  static_cast<void>(a.Set(Status::Busy, ESP_ERR_TIMEOUT, 3U)); // now b is the oldest
  static_cast<void>(e.Set(Status::Fault, ESP_FAIL));
  KB_CHECK(!a.Get().IsOk());
  KB_CHECK(b.Get().IsOk());
  KB_CHECK(!c.Get().IsOk());
}

KB_TEST("defaults: a configuration without pins is refused") {
  Fresh();
  esp::UartConfig uart{};
  esp::Uart u{uart};
  KB_CHECK_EQ(u.EnsureReady(), Status::InvalidArgument);
  uart.tx_pin = 17; // still no rx pin
  esp::Uart tx_only{uart};
  KB_CHECK_EQ(tx_only.EnsureReady(), Status::InvalidArgument);
  uart = {};
  uart.rx_pin = 18;
  esp::Uart rx_only{uart};
  KB_CHECK_EQ(rx_only.EnsureReady(), Status::InvalidArgument);
  esp::I2cConfig i2c{};
  i2c.sda_pin = 8;
  esp::I2cController no_scl{i2c};
  KB_CHECK_EQ(no_scl.EnsureReady(), Status::InvalidArgument);
  i2c = {};
  i2c.scl_pin = 9;
  esp::I2cController no_sda{i2c};
  KB_CHECK_EQ(no_sda.EnsureReady(), Status::InvalidArgument);
  esp::SpiBusConfig spi{};
  spi.host = 1U;
  spi.mosi_pin = 11;
  esp::SpiBus no_clock{spi};
  KB_CHECK_EQ(no_clock.EnsureReady(), Status::InvalidArgument);
  spi.mosi_pin = -1;
  spi.sclk_pin = 12;
  esp::SpiBus no_data{spi};
  KB_CHECK_EQ(no_data.EnsureReady(), Status::InvalidArgument);
  esp::PwmChannel pwm{esp::PwmConfig{}};
  KB_CHECK_EQ(pwm.EnsureReady(), Status::InvalidArgument);
  esp::AdcChannel adc{esp::AdcConfig{}};
  KB_CHECK_EQ(adc.EnsureReady(), Status::InvalidArgument);
  esp::InputPin in{esp::InputConfig{}};
  KB_CHECK_EQ(in.EnsureReady(), Status::InvalidArgument);
  esp::OutputPin out{esp::OutputConfig{}};
  KB_CHECK_EQ(out.EnsureReady(), Status::InvalidArgument);
}

KB_TEST("defaults: what a board gets when it states only the pins") {
  Fresh();
  esp::UartConfig uart{};
  uart.port = 1U;
  uart.tx_pin = 17;
  uart.rx_pin = 18;
  esp::Uart u{uart};
  KB_REQUIRE(u.EnsureReady() == Status::Ok);
  KB_CHECK_EQ(fake::UartBaud(), 115200U);
  KB_CHECK(fake::UartLastConfig().data_bits == UART_DATA_8_BITS);
  KB_CHECK(fake::UartLastConfig().parity == UART_PARITY_DISABLE);
  KB_CHECK(fake::UartLastConfig().stop_bits == UART_STOP_BITS_1);
  KB_CHECK(fake::UartLastConfig().flow_ctrl == UART_HW_FLOWCTRL_DISABLE);
  const esp::UartStats uart_stats = u.Stats();
  KB_CHECK_EQ(uart_stats.bytes_written + uart_stats.bytes_read, 0U);
  KB_CHECK_EQ(uart_stats.errors + uart_stats.lock_timeouts, 0U);
  esp::I2cConfig i2c{};
  i2c.sda_pin = 8;
  i2c.scl_pin = 9;
  esp::I2cController bus{i2c};
  const esp::I2cStats i2c_stats = bus.Stats();
  KB_CHECK_EQ(i2c_stats.transfers + i2c_stats.failures + i2c_stats.recoveries, 0U);
  KB_REQUIRE(bus.EnsureReady() == Status::Ok);
  KB_CHECK_EQ(fake::I2cClockHz(), 100000U);
  fake::I2cPresent(0x20U, true);
  const std::array<uint8_t, 1> byte{1U};
  KB_CHECK_EQ(bus.Write(0x20U, byte), Status::Ok);
  KB_CHECK_EQ(fake::I2cLastTimeoutMs(), 51); // 50 ms and one tick
  esp::PwmConfig pwm{};
  pwm.pin = 2;
  esp::PwmChannel channel{pwm};
  KB_REQUIRE(channel.EnsureReady() == Status::Ok);
  KB_CHECK_EQ(fake::LedcTimerFrequency(0), 1000U);
  esp::SpiBusConfig spi{};
  spi.host = 1U;
  spi.sclk_pin = 12;
  spi.mosi_pin = 11;
  esp::SpiBus spi_bus{spi};
  esp::SpiDevice dev{spi_bus, esp::SpiDeviceConfig{}};
  const auto spi_stats = dev.Stats();
  KB_CHECK_EQ(spi_stats.transfers + spi_stats.failures, 0U);
  KB_CHECK_EQ(spi_stats.late + spi_stats.lock_timeouts, 0U);
  KB_CHECK_EQ(spi_bus.MaxFrameBytes(), esp::kSpiMaxFrameBytes);
}

namespace {
// Uart errors are reported as these bits in Detail(): each is one bit, all different.
namespace flags = esp::uart_flags;
static_assert((flags::kFifoOverflow | flags::kBufferFull | flags::kFrameError |
               flags::kParityError | flags::kBreak | flags::kEventsLost) ==
              (flags::kFifoOverflow + flags::kBufferFull + flags::kFrameError +
               flags::kParityError + flags::kBreak + flags::kEventsLost));
static_assert(std::popcount(flags::kFifoOverflow | flags::kBufferFull | flags::kFrameError |
                            flags::kParityError | flags::kBreak | flags::kEventsLost) == 6);
} // namespace
