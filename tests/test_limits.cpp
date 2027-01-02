// Limits, edges and release paths, and what the boundary hands to ESP-IDF.
// Test code. SPDX-License-Identifier: MIT
// Copyright (c) 2026 Kokeb Labs
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "kb/dma/buffer.hpp"
#include "kb/interfaces/host/fake_blob_store.hpp"
#include "sdk.hpp"
#include "support.hpp"

namespace {
namespace sdk = kb::port::esp32::sdk;

esp::SpiBusConfig SpiBusCfg(bool dma) {
  esp::SpiBusConfig c{};
  c.mosi_pin = 11;
  c.miso_pin = 13;
  c.sclk_pin = 12;
  c.dma = dma;
  return c;
}

esp::SpiDeviceConfig SpiDevCfg(int16_t cs) {
  esp::SpiDeviceConfig c{};
  c.cs_pin = cs;
  c.clock_hz = 1000000U;
  return c;
}

void Callback(void* context) noexcept {
  static_cast<void>(context);
}

void FailNextOpenWithNoMemory(void* context) {
  static_cast<void>(context);
  fake::Fail("spi_bus_initialize", ESP_ERR_NO_MEM);
}

// Keeps the first injection (no DMA channel) and adds one for the fallback that follows it.
void FailFallbackToo() {
  fake::Fail("spi_bus_initialize", ESP_ERR_NOT_FOUND);
  fake::Hook("spi_bus_initialize", &FailNextOpenWithNoMemory, nullptr);
}

kb::dma::Buffer<esp::InternalRam, 64U> g_buf{};
esp::SpiStaging<128U> g_staging{};

esp::AdcStreamConfig StreamCfg(std::array<int16_t, esp::kAdcStreamMaxChannels> pins) {
  esp::AdcStreamConfig c{};
  c.pins = pins;
  c.sample_hz = 3000U;
  c.shape = kb::dma::StreamShape{.frames = 4U, .element_bytes = 4U, .elements = 48U};
  c.supervision.stall_periods = 4U;
  return c;
}

constexpr std::array<int16_t, esp::kAdcStreamMaxChannels> kUnit1{1, 2, 3, -1, -1, -1, -1, -1};
} // namespace

// --- SPI
// ------------------------------------------------------------------------------------------

KB_TEST("limits: at most eight SPI devices, and a released slot is used again") {
  Fresh();
  esp::SpiBus bus{SpiBusCfg(false)};
  std::array<std::unique_ptr<esp::SpiDevice>, 9> devices{};
  for (std::size_t i = 0U; i < devices.size(); ++i) {
    devices[i] = std::make_unique<esp::SpiDevice>(bus, SpiDevCfg(static_cast<int16_t>(i + 1U)));
  }
  for (std::size_t i = 0U; i < 8U; ++i) {
    KB_REQUIRE(devices[i]->EnsureReady() == Status::Ok);
  }
  KB_CHECK_EQ(devices[8]->EnsureReady(), Status::Busy);
  KB_CHECK_EQ(devices[0]->Release(), Status::Ok);
  KB_CHECK_EQ(devices[8]->EnsureReady(), Status::Ok);
}

KB_TEST("limits: releasing a bus frees no memory the port never allocated") {
  Fresh();
  {
    esp::SpiBus plain{SpiBusCfg(false)};
    KB_REQUIRE(plain.EnsureReady() == Status::Ok);
    KB_CHECK_EQ(plain.Release(), Status::Ok);
  }
  esp::SpiBusConfig c = SpiBusCfg(true);
  c.staging = g_staging.Ref();
  fake::DmaCapableRange(&g_staging,
                        std::bit_cast<const uint8_t*>(&g_staging) + sizeof(g_staging) - 1U);
  esp::SpiBus with_staging{c};
  KB_REQUIRE(with_staging.EnsureReady() == Status::Ok); // both halves, and nothing past them
  KB_CHECK(with_staging.DmaActive());
  KB_CHECK_EQ(with_staging.Release(), Status::Ok);
  KB_CHECK_EQ(fake::Calls("heap_caps_free"), 0U);
}

KB_TEST("limits: a DMA fallback that fails too reports the failure of the fallback") {
  Fresh();
  esp::SpiBusConfig c = SpiBusCfg(true);
  c.dma_fallback = true;
  esp::SpiBus bus{c};
  FailFallbackToo();
  KB_CHECK_EQ(bus.EnsureReady(), Status::Fault);
  KB_CHECK_EQ(bus.LastError().Detail(), static_cast<uint32_t>(ESP_ERR_NO_MEM));
}

KB_TEST("limits: SPI reports the clock ESP-IDF set, and a frame without DMA has no DMA flag") {
  Fresh();
  esp::SpiBus bus{SpiBusCfg(false)};
  esp::SpiDevice dev{bus, SpiDevCfg(10)};
  fake::SpiReportKhz(500);
  KB_REQUIRE(dev.EnsureReady() == Status::Ok);
  KB_CHECK_EQ(dev.ActualClockHz(), 500000U);
  KB_CHECK_EQ(fake::SpiQueueSize(), 1);
  const std::array<uint8_t, 2> tx{1U, 2U};
  std::array<uint8_t, 2> rx{};
  KB_CHECK_EQ(dev.Transfer(tx, rx), Status::Ok);
  KB_CHECK_EQ(fake::SpiLastFlags(), 0U);
}

KB_TEST("limits: the SPI boundary waits the ticks asked, rounded up, and flags a finished frame") {
  Fresh();
  esp::SpiBus bus{SpiBusCfg(false)};
  esp::SpiDevice dev{bus, SpiDevCfg(10)};
  KB_REQUIRE(dev.EnsureReady() == Status::Ok);
  uint32_t flags = 0U;
  const uint64_t before = fake::TimeUs();
  KB_CHECK_EQ(sdk::SpiQueueResult(0U, 1500U, flags), ESP_ERR_TIMEOUT);
  KB_CHECK_EQ(fake::TimeUs() - before, 1501000U); // one tick more: a tick may be nearly over
  const uint64_t at_once = fake::TimeUs();
  KB_CHECK_EQ(sdk::SpiQueueResult(0U, 0U, flags), ESP_ERR_TIMEOUT);
  KB_CHECK_EQ(fake::TimeUs(), at_once);
  KB_REQUIRE(sdk::SpiQueue(0U, std::as_bytes(g_buf.CpuView().first(4U)), {}, 4U) == ESP_OK);
  fake::SpiElapse(1000000U);
  KB_CHECK_EQ(sdk::SpiQueueResult(0U, 0U, flags), ESP_OK);
  KB_CHECK_EQ(flags, sdk::dma_flags::kComplete);
}

KB_TEST("limits: a DMA buffer asked in another size is allocated anew, never a smaller one") {
  Fresh();
  std::span<uint8_t> tx;
  std::span<uint8_t> rx;
  KB_REQUIRE(sdk::SpiDmaBufferOpen(2U, 100U, tx, rx) == ESP_OK);
  KB_REQUIRE(sdk::SpiDmaBufferOpen(2U, 100U, tx, rx) == ESP_OK);
  KB_CHECK_EQ(fake::Calls("heap_caps_aligned_alloc"), 1U);
  KB_REQUIRE(sdk::SpiDmaBufferOpen(2U, 200U, tx, rx) == ESP_OK);
  KB_CHECK_EQ(fake::Calls("heap_caps_aligned_alloc"), 2U);
  KB_CHECK_EQ(fake::HeapBlocks(), 1);
  KB_CHECK_EQ(tx.size(), 200U);
  KB_CHECK_EQ(rx.size(), 200U);
  KB_CHECK(rx.data() >= (tx.data() + 200U));
  sdk::SpiDmaBufferClose(2U);
  KB_CHECK_EQ(fake::HeapBlocks(), 0);
}

// --- GPIO and PWM
// ---------------------------------------------------------------------------------

KB_TEST("limits: releasing an input without an interrupt touches no interrupt") {
  Fresh();
  esp::InputConfig c{};
  c.pin = 4;
  esp::InputPin pin{c};
  KB_REQUIRE(pin.EnsureReady() == Status::Ok);
  KB_CHECK_EQ(pin.Release(), Status::Ok);
  KB_CHECK_EQ(fake::Calls("gpio_intr_disable"), 0U);
  KB_CHECK_EQ(fake::Calls("gpio_isr_handler_remove"), 0U);
}

KB_TEST("limits: the port installs the ISR service without flags") {
  Fresh();
  esp::InputConfig c{};
  c.pin = 4;
  c.foreign_isr_service_ok = true;
  esp::InputPin pin{c};
  KB_REQUIRE(pin.EnsureReady() == Status::Ok);
  KB_REQUIRE(pin.EnableInterrupt(kb::iface::Edge::Rising, &Callback, nullptr) == Status::Ok);
  KB_CHECK_EQ(fake::GpioIsrFlags(), 0);
}

KB_TEST("limits: IRAM starts at its first address and ends before its last") {
  Fresh();
  const auto address = std::bit_cast<std::uintptr_t>(&Callback);
  fake::IramRange(address, address + 1U);
  KB_CHECK(sdk::GpioCallbackInIram(&Callback));
  fake::IramRange(address + 1U, address + 2U);
  KB_CHECK(!sdk::GpioCallbackInIram(&Callback));
  fake::IramRange(address - 1U, address);
  KB_CHECK(!sdk::GpioCallbackInIram(&Callback));
}

KB_TEST("limits: a released PWM timer takes another frequency, and duty waits for Enable") {
  Fresh();
  esp::PwmConfig c{};
  c.pin = 2;
  c.channel = 1U;
  c.timer = 1U;
  {
    esp::PwmChannel first{c};
    KB_REQUIRE(first.EnsureReady() == Status::Ok);
    KB_CHECK_EQ(first.SetDuty(kb::iface::Duty{5000U}), Status::Ok);
    KB_CHECK_EQ(fake::Calls("ledc_set_duty"), 0U);
    KB_CHECK_EQ(fake::LedcHpoint(), 0);
    KB_CHECK_EQ(first.Release(), Status::Ok);
  }
  c.frequency_hz = 5000U;
  esp::PwmChannel second{c};
  KB_CHECK_EQ(second.EnsureReady(), Status::Ok);
  KB_CHECK_EQ(fake::LedcTimerFrequency(1), 5000U);
}

// --- ADC
// ------------------------------------------------------------------------------------------

KB_TEST("limits: sixteen ADC channels; the next is Busy until one is released") {
  Fresh();
  std::array<std::unique_ptr<esp::AdcChannel>, 17> channels{};
  for (std::size_t i = 0U; i < channels.size(); ++i) {
    esp::AdcConfig c{};
    c.pin = static_cast<int16_t>(i + 1U);
    channels[i] = std::make_unique<esp::AdcChannel>(c);
  }
  for (std::size_t i = 0U; i < 16U; ++i) {
    KB_REQUIRE(channels[i]->EnsureReady() == Status::Ok);
  }
  KB_CHECK_EQ(channels[16]->EnsureReady(), Status::Busy);
  KB_CHECK_EQ(channels[0]->Release(), Status::Ok);
  KB_CHECK_EQ(channels[16]->EnsureReady(), Status::Ok);
}

KB_TEST("limits: a released ADC channel reads nothing and is not calibrated") {
  Fresh();
  esp::AdcConfig c{};
  c.pin = 3;
  esp::AdcChannel ch{c};
  KB_REQUIRE(ch.EnsureReady() == Status::Ok);
  KB_CHECK_EQ(ch.Release(), Status::Ok);
  KB_CHECK(!ch.Calibrated());
  KB_CHECK(FailedWith(ch.ReadRaw(), Status::NotReady, ESP_ERR_INVALID_STATE));
  KB_CHECK_EQ(ch.EnsureReady(), Status::Ok);
}

KB_TEST("limits: a stream of one ADC2 pin converts unit 2, in the order of its pins") {
  Fresh();
  {
    esp::AdcStreamDefault one{StreamCfg({11, -1, -1, -1, -1, -1, -1, -1})};
    KB_REQUIRE(one.EnsureReady() == Status::Ok);
    KB_CHECK(fake::AdcStreamConfig().conv_mode == ADC_CONV_SINGLE_UNIT_2);
  }
  {
    esp::AdcStreamDefault three{StreamCfg({13, 12, 11, -1, -1, -1, -1, -1})};
    KB_REQUIRE(three.EnsureReady() == Status::Ok);
    KB_CHECK_EQ(fake::AdcStreamPattern()[0].channel, 2U);
    KB_CHECK_EQ(fake::AdcStreamPattern()[1].channel, 1U);
    KB_CHECK_EQ(fake::AdcStreamPattern()[2].channel, 0U);
  }
  esp::AdcStreamDefault bad{StreamCfg({30, 1, 2, -1, -1, -1, -1, -1})};
  KB_CHECK_EQ(bad.EnsureReady(), Status::InvalidArgument);
}

KB_TEST("limits: the lap threshold is four frame periods, from the rate when none is given") {
  Fresh();
  esp::AdcStreamDefault stream{StreamCfg(kUnit1)};
  KB_REQUIRE(stream.EnsureReady() == Status::Ok);
  KB_REQUIRE(stream.Start(kb::Instant{0U}) == Status::Ok);
  // 48 results at 3 kHz are 16000 us; the SDK has five buffers.
  fake::SetTimeUs(63999U);
  static_cast<void>(fake::AdcStreamFrame(std::array<uint8_t, 192>{}));
  esp::AdcStreamDefault::FrameView view{};
  KB_REQUIRE(stream.TryTake(view) == Status::Ok);
  KB_CHECK(!view.Torn());
  stream.Give(std::move(view));
  fake::SetTimeUs(63999U + 64000U);
  static_cast<void>(fake::AdcStreamFrame(std::array<uint8_t, 192>{}));
  KB_REQUIRE(stream.TryTake(view) == Status::Ok);
  KB_CHECK(view.Torn());
  stream.Give(std::move(view));
}

KB_TEST("limits: a short frame is torn; a stopped stream starts again") {
  Fresh();
  esp::AdcStreamDefault stream{StreamCfg(kUnit1)};
  KB_REQUIRE(stream.EnsureReady() == Status::Ok);
  KB_REQUIRE(stream.Start(kb::Instant{0U}) == Status::Ok);
  fake::SetTimeUs(16000U);
  static_cast<void>(fake::AdcStreamFrame(std::array<uint8_t, 188>{}));
  esp::AdcStreamDefault::FrameView view{};
  KB_REQUIRE(stream.TryTake(view) == Status::Ok);
  KB_CHECK(view.Torn());
  stream.Give(std::move(view));
  KB_CHECK_EQ(stream.Stats().max_isr_cycles > 0U, true);
  KB_CHECK(stream.Stats().max_isr_cycles < 1000000U);
  KB_CHECK_EQ(stream.Stop(), Status::Ok);
  KB_CHECK_EQ(stream.Start(kb::Instant{20000U}), Status::Ok);
  KB_CHECK_EQ(fake::Calls("adc_continuous_start"), 2U);
}

KB_TEST("limits: the ADC boundary refuses an empty pattern and drains an empty pool") {
  Fresh();
  esp::AdcStreamSink sink{};
  KB_CHECK_EQ(sdk::AdcStreamOpen(sdk::AdcStreamSetup{}, sink), ESP_ERR_INVALID_ARG);
  esp::AdcStreamDefault stream{StreamCfg(kUnit1)};
  KB_REQUIRE(stream.EnsureReady() == Status::Ok);
  KB_REQUIRE(stream.Start(kb::Instant{0U}) == Status::Ok);
  KB_CHECK_EQ(sdk::AdcStreamDrainPool(), ESP_OK);
}

// --- I2C, UART, time, watchdog, NVS
// ---------------------------------------------------------------

KB_TEST("limits: I2C bus settings handed to ESP-IDF") {
  for (const bool pullups : {false, true}) {
    Fresh();
    esp::I2cConfig c{};
    c.sda_pin = 8;
    c.scl_pin = 9;
    c.internal_pullups = pullups;
    esp::I2cController bus{c};
    KB_REQUIRE(bus.EnsureReady() == Status::Ok);
    KB_CHECK_EQ(fake::I2cBusConfigSeen().flags.enable_internal_pullup, pullups ? 1U : 0U);
    KB_CHECK_EQ(fake::I2cBusConfigSeen().intr_priority, 0);
    KB_CHECK_EQ(fake::I2cBusConfigSeen().trans_queue_depth, 0U); // synchronous transfers only
  }
}

KB_TEST("limits: an unknown I2C source clock gives no stretch limit") {
  Fresh();
  fake::Fail("esp_clk_tree_src_get_freq_hz", ESP_FAIL);
  KB_CHECK_EQ(sdk::I2cStretchLimitUs(100U), 0U);
}

KB_TEST("limits: a probe that fails with another code is a bus error, not a timeout") {
  Fresh();
  esp::I2cConfig c{};
  c.sda_pin = 8;
  c.scl_pin = 9;
  esp::I2cController bus{c};
  KB_REQUIRE(bus.EnsureReady() == Status::Ok);
  fake::Fail("i2c_master_probe", ESP_FAIL);
  KB_CHECK_EQ(bus.Write(0x20U, std::span<const uint8_t>{}), Status::BusError);
}

KB_TEST("limits: the UART sends every byte and asks no RX flow threshold") {
  Fresh();
  esp::UartConfig c{};
  c.tx_pin = 17;
  c.rx_pin = 18;
  esp::Uart uart{c};
  KB_REQUIRE(uart.EnsureReady() == Status::Ok);
  KB_CHECK_EQ(fake::UartLastConfig().rx_flow_ctrl_thresh, 0U);
  const std::array<uint8_t, 3> tx{0xA1U, 0xB2U, 0xC3U};
  KB_CHECK_EQ(uart.Write(tx), Status::Ok);
  KB_CHECK(std::equal(tx.begin(), tx.end(), fake::UartWritten().begin()));
}

KB_TEST("limits: a sleep of more than a second is not cut short by the tick conversion") {
  Fresh();
  const uint64_t before = fake::TimeUs();
  sdk::SleepMs(1001U);
  KB_CHECK_EQ(fake::TimeUs() - before, 1001000U);
}

KB_TEST("limits: the watchdog keeps both idle checks of the sdkconfig") {
  Fresh();
  esp::Watchdog dog{esp::WatchdogConfig{}};
  KB_REQUIRE(dog.Arm(kb::Milliseconds{1000U}) == Status::Ok);
  KB_CHECK_EQ(fake::TwdtConfig().idle_core_mask, 3U);
}

KB_TEST("limits: an empty record and a one-byte record read back as written") {
  Fresh();
  static constexpr std::array<esp::NvsBlobEntry, 1> kEntries{{{.key = 1U, .capacity = 4U}}};
  std::array<uint8_t, 4> scratch{};
  esp::NvsBlobStore store{
      {.name_space = "edges", .entries = kEntries, .scratch = std::span<uint8_t>{scratch}}};
  const kb::iface::host::FakeWriteGate gate{true};
  const kb::iface::WriteGateRef open{gate};
  const std::array<uint8_t, 1> one{0x5AU};
  std::array<uint8_t, 4> out{};
  KB_CHECK_EQ(store.Write(1U, one, open), Status::Ok);
  const kb::Result<std::size_t> r = store.Read(1U, out);
  KB_CHECK(r.IsOk() && (r.Value() == 1U));
  KB_CHECK_EQ(out[0], 0x5AU);
  KB_CHECK_EQ(store.Write(1U, std::span<const uint8_t>{}, open), Status::Ok);
  KB_CHECK_EQ(store.Read(1U, out).ValueOr(9U), 0U);
}

KB_TEST("limits: an empty namespace name is refused") {
  static constexpr std::array<esp::NvsBlobEntry, 1> kEntries{{{.key = 1U, .capacity = 4U}}};
  static std::array<uint8_t, 4> scratch{};
  KB_CHECK(!esp::NvsBlobConfigValid(
      {.name_space = "", .entries = kEntries, .scratch = std::span<uint8_t>{scratch}}));
}

// --- Last: these leave a transaction in flight, so its bus, pins and slot stay taken
// ---------------

KB_TEST("limits: a DMA channel reports a finished and a failed result") {
  Fresh();
  esp::SpiBusConfig c = SpiBusCfg(true);
  esp::SpiBus bus{c};
  esp::SpiDevice dev{bus, SpiDevCfg(10)};
  KB_REQUIRE(dev.EnsureReady() == Status::Ok);
  esp::SpiDmaChannel<esp::InternalRam> channel{dev};
  const kb::utils::Deadline far =
      kb::utils::Deadline::After(kb::Instant{fake::TimeUs()}, kb::Milliseconds{1000U});
  KB_REQUIRE(channel.Start(g_buf, kb::dma::Direction::ToDevice, 8U, far) == Status::Ok);
  fake::SpiElapse(1000000U);
  esp::SpiDmaResult done = channel.Poll(kb::Instant{fake::TimeUs()});
  KB_CHECK_EQ(done.status, Status::Ok);
  KB_CHECK_EQ(done.flags, 0U);
  KB_REQUIRE(channel.Start(g_buf, kb::dma::Direction::ToDevice, 8U, far) == Status::Ok);
  fake::Fail("spi_device_get_trans_result", ESP_FAIL);
  done = channel.Poll(kb::Instant{fake::TimeUs()});
  KB_CHECK_EQ(done.status, Status::Fault);
  KB_CHECK_EQ(done.flags, 0U);
}

KB_TEST("limits: a DMA channel is faulted when another transfer failed its host") {
  Fresh();
  esp::SpiBusConfig c = SpiBusCfg(true);
  c.host = 2U; // another host and other pins: the test before keeps its own
  c.mosi_pin = 14;
  c.miso_pin = 15;
  c.sclk_pin = 16;
  esp::SpiBus bus{c};
  esp::SpiDevice dev{bus, SpiDevCfg(17)};
  KB_REQUIRE(dev.EnsureReady() == Status::Ok);
  const esp::SpiDmaChannel<esp::InternalRam> channel{dev};
  KB_CHECK(!channel.Health().faulted);
  fake::SpiStuck(true);
  const std::array<uint8_t, 2> tx{1U, 2U};
  std::array<uint8_t, 2> rx{};
  KB_CHECK_EQ(dev.Transfer(tx, rx), Status::Fault);
  KB_CHECK(channel.Health().faulted);
}
