// The test control of the ESP-IDF fake (fake_esp_idf.cpp): error injection per SDK function, call
// counts and a small model of each peripheral, so the tests drive every branch of the port.
// Test code. SPDX-License-Identifier: MIT
// Copyright (c) 2026 Kokeb Labs
#ifndef KB_FAKE_ESP_IDF_CONTROL_HPP
#define KB_FAKE_ESP_IDF_CONTROL_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "esp_idf_fake.h"

namespace fake {

/** @brief Everything back to power-on: no injection, no handles, pins high, time at 0. */
void Reset();
/** @brief The next `count` calls of `function` return `err` without doing anything. */
void Fail(const char* function, esp_err_t err, uint32_t count = 1U);
/** @brief Calls `fn(context)` once, at the start of the next call of `function` (re-entrancy
 * tests). */
void Hook(const char* function, void (*fn)(void*), void* context);
/** @brief Calls of `function` since Reset(). */
[[nodiscard]] uint32_t Calls(const char* function);

// --- interrupt mask (xPortSetInterruptMaskFromISR and its pair)
// ------------------------------------------
/** @brief The level the fake interrupt mask is at: 0 when nothing is masked. */
[[nodiscard]] uint32_t IrqLevel();
/** @brief Forces the level (a test of a state restored from elsewhere). */
void SetIrqLevel(uint32_t level);

// --- time: each esp_timer_get_time() advances the clock by the step
// ---------------------------------
void SetTimeStepUs(uint64_t step);
[[nodiscard]] uint64_t TimeUs();
void SetTimeUs(uint64_t us);

// --- GPIO
// ---------------------------------------------------------------------------------------------
/** @brief The level the pin reads: -1 follows the driven level, 0 or 1 forces it. */
void ForceLevel(int pin, int level);
[[nodiscard]] int DrivenLevel(int pin);
[[nodiscard]] gpio_mode_t Mode(int pin);
[[nodiscard]] gpio_int_type_t IrqType(int pin);
[[nodiscard]] bool IrqEnabled(int pin);
/** @brief Calls the registered handler of `pin`, as the ISR service would. */
void FireIrq(int pin);

// --- I2C
// ----------------------------------------------------------------------------------------------
void I2cPresent(uint16_t address, bool present);
void I2cReply(std::span<const uint8_t> bytes);
[[nodiscard]] const std::vector<uint8_t>& I2cWritten();
[[nodiscard]] uint16_t I2cAddress();
[[nodiscard]] uint32_t I2cClockHz();
/** @brief Makes every transfer to a present device fail with a data NACK. */
void I2cDataNack(bool on);
/** @brief The next transfer stretches `us` (fake time) and then fails with the SDK's one code. */
void I2cStretchUs(uint64_t us);
/** @brief The millisecond timeout of the last transfer or probe. */
[[nodiscard]] int I2cLastTimeoutMs();
/** @brief scl_wait_us of the device handle. */
[[nodiscard]] uint32_t I2cStretchLimitUs();

// --- SPI
// ----------------------------------------------------------------------------------------------
void SpiReply(std::span<const uint8_t> bytes);
[[nodiscard]] const std::vector<uint8_t>& SpiSent();
[[nodiscard]] uint32_t SpiTransactions();
[[nodiscard]] uint32_t SpiKeepCs();
[[nodiscard]] int SpiClockHz();
[[nodiscard]] spi_dma_chan_t SpiDma();
/** @brief The hardware takes `factor` times the wire time of a transaction. */
void SpiSlow(uint32_t factor);
/** @brief Transactions never end. */
void SpiStuck(bool on);
/** @brief Calls that would wait for ever on the SDK's bus lock (polling_start, acquire_bus). */
[[nodiscard]] uint32_t SpiWouldBlock();
/** @brief True while a transaction of `host` holds the SDK's bus lock. */
[[nodiscard]] bool SpiInFlight(int host);
/** @brief esp_cache_get_alignment's value. */
void CacheAlign(size_t bytes);
/** @brief Blocks of heap_caps_aligned_alloc not yet freed; the alignment of the last one. */
[[nodiscard]] int HeapBlocks();
/** @brief Transactions ESP-IDF bounced through a heap block (receive not on whole cache lines). */
[[nodiscard]] uint32_t SdkBounces();
/** @brief spi_device_get_actual_freq reports this many kHz (-1: the clock asked). */
void SpiReportKhz(int khz);
[[nodiscard]] size_t HeapLastAlign();
/** @brief What esp_ptr_in_iram answers. */
void IramAll(bool on);
/** @brief The hardware runs `us` (fake time) on every host: transactions in flight progress. */
void SpiElapse(uint64_t us);
/** @brief intr_flags of the last spi_bus_initialize (-1: none yet). */
[[nodiscard]] int SpiIntrFlags();
/** @brief flags of the last transaction started or queued. */
[[nodiscard]] uint32_t SpiLastFlags();
/** @brief spi_bus_initialize with DMA finds no free channel (ESP_ERR_NOT_FOUND). */
void SpiDmaExhausted(bool on);
/** @brief The next queued transaction ends with SPI_TRANS_DMA_RX_FAIL (ESP_ERR_INVALID_STATE). */
void SpiDmaLost(bool on);
/** @brief What esp_ptr_dma_capable answers (default true). */
void DmaCapable(bool on);
/** @brief esp_ptr_dma_capable answers true only for addresses from `first` to `last` (both
 *         included); nullptr, nullptr removes the limit. Reset() removes it. */
void DmaCapableRange(const void* first, const void* last);
/** @brief What esp_ptr_internal answers (default true). */
void InternalAll(bool on);
/** @brief esp_cache_msync calls and the flags of the last. */
[[nodiscard]] uint32_t CacheSyncs();
[[nodiscard]] int CacheLastFlags();

// --- UART
// ---------------------------------------------------------------------------------------------
void UartFeed(std::span<const uint8_t> bytes);
[[nodiscard]] const std::vector<uint8_t>& UartWritten();
/** @brief Bytes uart_tx_chars accepts per call (default 128). */
void UartFifoSpace(uint32_t bytes);
/** @brief An event from the ISR; dropped (counted) when the queue is full, as ESP-IDF does. */
void UartEvent(uart_event_type_t type);
[[nodiscard]] uint32_t UartEventsDropped();
[[nodiscard]] uint32_t UartBaud();
[[nodiscard]] uart_mode_t UartMode();
[[nodiscard]] TickType_t UartLastReadTicks();
[[nodiscard]] const uart_config_t& UartLastConfig();

// --- LEDC
// ---------------------------------------------------------------------------------------------
/** @brief ledc_timer_config fails when hz << bits exceeds this (default 40 MHz). */
void LedcSourceHz(uint64_t hz);
[[nodiscard]] uint32_t LedcBits();
[[nodiscard]] uint32_t LedcFrequency();
[[nodiscard]] uint32_t LedcDuty(int channel);
[[nodiscard]] bool LedcRunning(int channel);
[[nodiscard]] uint32_t LedcIdle(int channel);
[[nodiscard]] uint32_t LedcTimerBits(int timer);
[[nodiscard]] uint32_t LedcTimerFrequency(int timer);
[[nodiscard]] bool LedcInverted(int channel);

// --- ADC
// ----------------------------------------------------------------------------------------------
/** @brief Pins 1 to 10 are ADC1 channels 0 to 9, 11 to 20 are ADC2; others are not ADC pins. */
void AdcRaw(int raw);
[[nodiscard]] int AdcUnitsAlive();
[[nodiscard]] int AdcCalisAlive();
/** @brief The attenuation of the last adc_oneshot_config_channel. */
[[nodiscard]] adc_atten_t AdcAtten();
/** @brief The configuration of the last spi_bus_initialize. */
[[nodiscard]] const spi_bus_config_t& SpiBusConfigSeen();
/** @brief The pulls of the last gpio_config of the pin, and of gpio_set_pull_mode. */
[[nodiscard]] bool PullUp(int pin);
[[nodiscard]] bool PullDown(int pin);
[[nodiscard]] gpio_pull_mode_t PullMode(int pin);
/** @brief The TX ring buffer and the interrupt flags of the last uart_driver_install. */
[[nodiscard]] int UartTxBuffer();
[[nodiscard]] int UartIntrFlags();
/** @brief default_vref of the last line-fitting calibration. */
[[nodiscard]] uint32_t AdcDefaultVref();
/** @brief ADC continuous: the driver exists / runs; what it was given. */
[[nodiscard]] bool AdcStreamAlive();
[[nodiscard]] bool AdcStreamRunning();
[[nodiscard]] const adc_continuous_handle_cfg_t& AdcStreamHandleConfig();
[[nodiscard]] const adc_continuous_config_t& AdcStreamConfig();
[[nodiscard]] const std::vector<adc_digi_pattern_config_t>& AdcStreamPattern();
/** @brief One finished frame, as the SDK's interrupt delivers it: into the pool (if not full),
 * on_conv_done, then on_pool_ovf when the pool was full; the frame buffer is then reused. */
bool AdcStreamFrame(std::span<const uint8_t> bytes);
/** @brief Frames waiting in the SDK's pool; adc_continuous_read calls. */
[[nodiscard]] uint32_t AdcStreamPool();
[[nodiscard]] uint32_t AdcStreamReads();

// --- TWAI
// ---------------------------------------------------------------------------------------------
#ifndef KB_FAKE_IDF_V6
void TwaiState(twai_state_t state);
/** @brief After twai_initiate_recovery_v2, this many status reads say RECOVERING, then STOPPED. */
void TwaiRecoveryReads(uint32_t reads);
void TwaiFeed(const twai_message_t& message);
[[nodiscard]] const std::vector<twai_message_t>& TwaiSent();
[[nodiscard]] uint32_t TwaiBitrateQuanta();
[[nodiscard]] int TwaiHandlesAlive();
#else
// ESP-IDF 6 node API (the fake calls the port's callbacks directly, as the interrupt would).
/** @brief A frame the port handed to twai_node_transmit, as read at that call. */
struct TwaiSentFrame {
  uint32_t id{0U};
  bool extended{false};
  bool remote{false};
  uint16_t dlc{0U};
  uint32_t buffer_len{0U};
  std::array<uint8_t, 8> data{};
};
/** @brief The hardware's error state changes (on_state_change runs when the node is enabled). */
void TwaiNodeState(twai_error_state_t state);
/** @brief After twai_node_recover, this many get_info calls say BUS_OFF, then the node is ACTIVE.
 */
void TwaiRecoveryReads(uint32_t reads);
/** @brief A frame arrives: on_rx_done runs, which takes it with twai_node_receive_from_isr. */
void TwaiFeed(uint32_t id, bool extended, bool remote, uint16_t dlc, std::span<const uint8_t> data,
              bool fd = false);
/** @brief The oldest frame the SDK holds is done: on_tx_done runs with its pointer. */
void TwaiFinishTx(bool success);
/** @brief TEC, REC and the bus-error count the SDK reports (a new node reports 0; an enable
 *         clears the counters, a recover clears the bus-error count). */
void TwaiErrors(uint16_t tec, uint16_t rec, uint32_t bus_errors);
/** @brief Replace the user pointer the SDK hands to the callbacks (a port must not rely on it). */
void TwaiUserContext(void* context);
/** @brief Frames as each twai_node_transmit call read them. */
[[nodiscard]] const std::vector<TwaiSentFrame>& TwaiSent();
/** @brief Frames as the hardware started them: a frame in an idle node at once, a queued one when
 *         the one before it is done or, after a bus-off, when the recovery ends. */
[[nodiscard]] const std::vector<TwaiSentFrame>& TwaiWire();
/** @brief twai_node_transmit_wait_all_done answers OK although frames are still held (the SDK's
 *         idle bit is set late, through the timer task). The port must not depend on it. */
void TwaiLateIdle(bool on);
/** @brief The timeout argument of the last twai_node_transmit (-99 before any). */
[[nodiscard]] int TwaiLastTransmitTimeout();
/** @brief The frame at the front of the SDK queue as it reads now (the hardware reads it live). */
[[nodiscard]] TwaiSentFrame TwaiHeld();
/** @brief The tick count of the last receive on a queue the port made (xQueueReceive). */
[[nodiscard]] uint32_t QueueLastTicks();
[[nodiscard]] int TwaiRetryCount();
[[nodiscard]] int TwaiInterruptPriority();
[[nodiscard]] int TwaiTxPin();
[[nodiscard]] int TwaiRxPin();
[[nodiscard]] std::size_t TwaiInFlight(); ///< Frames the SDK holds a pointer to.
[[nodiscard]] uint32_t TwaiBitrate();
[[nodiscard]] uint32_t TwaiDepth();
[[nodiscard]] bool TwaiSelfTest();
[[nodiscard]] bool TwaiListenOnly();
[[nodiscard]] int TwaiNodesAlive();
#endif

// --- system: reset reason, restart, task watchdog, die temperature
// ---------------------------------------
/** @brief What esp_reset_reason() returns (default ESP_RST_POWERON). */
void ResetReason(esp_reset_reason_t reason);
/** @brief The task watchdog is initialised before the port arms it (ESP-IDF's default; true). */
void TwdtInitialised(bool on);
/** @brief The task that calls into the SDK (a small number; default 1). */
void CurrentTask(int task);
[[nodiscard]] bool TwdtIsInitialised();
[[nodiscard]] const esp_task_wdt_config_t& TwdtConfig();
[[nodiscard]] bool TwdtSubscribed(int task);
/** @brief The die temperature sensor reads this many degrees Celsius. */
void DieCelsius(float celsius);
[[nodiscard]] bool TsensEnabled();

// --- NVS: a model of the blob store of ESP-IDF v5.5 nvs_flash (nvs_storage.cpp), power cuts
// included
// -------------
/** @brief nvs_flash_init has run (default true); false: every NVS call says NOT_INITIALIZED. */
void NvsInitialised(bool on);
/** @brief The partition `label` exists in the partition table ("nvs" does from the start). */
void NvsAddPartition(const char* label);
/** @brief The partition holds this many data bytes; a blob's old and new version count together
 * (the new one is written before the old one is removed). Default: no limit. */
void NvsCapacityBytes(std::size_t bytes);
/**
 * @brief The power fails after `transitions` more flash transitions. A write of a changed blob has
 * three (new chunks, index switch, removal of the old), an erase two (index removed, chunks
 * erased), the first open for writing of a namespace one, a new u8 entry one, an erased u8 entry
 * one. A step cut short is dropped when NVS starts again, so the state after the cut is the state
 * after the last whole transition. The call that is cut returns ESP_FAIL; every later call says
 * NOT_INITIALIZED until NvsReboot().
 */
void NvsCutAfter(uint32_t transitions);
/** @brief Power back and NVS started again: no handle is open, the stored records stay. */
void NvsReboot();
[[nodiscard]] bool NvsPowerLost();
/** @brief Flash transitions since Reset(). */
[[nodiscard]] uint32_t NvsTransitions();
/** @brief Handles opened and not closed. */
[[nodiscard]] int NvsHandlesOpen();
/** @brief Stores a blob without a transition (a record from an earlier firmware). */
void NvsPut(const char* name_space, const char* key, std::span<const uint8_t> bytes);
[[nodiscard]] bool NvsHas(const char* name_space, const char* key);
[[nodiscard]] std::vector<uint8_t> NvsGet(const char* name_space, const char* key);
[[nodiscard]] bool NvsNamespaceExists(const char* name_space);
/**
 * @brief The data check of the blob fails when it is read. As ESP-IDF v5.5.6 does: the first data
 * read erases the chunk and says NOT_FOUND, the index item stays (a size query still answers); the
 * second data read removes the blob and says ESP_FAIL (an assert with
 * CONFIG_NVS_ASSERT_ERROR_CHECK=y); a start of NVS removes an index without its data; after either
 * the key reads NOT_FOUND.
 */
void NvsDamage(const char* name_space, const char* key);
/** @brief The next changed nvs_set_blob returns OK and stores the data with its first byte inverted
 * (a write the flash lost without saying so). */
void NvsFlipNextSet();
/** @brief The next data read of a blob says OK and gives one byte less than the record has (a
 * driver that returns a short length without an error). */
void NvsShortNextRead();
/** @brief Stores a u8 entry without a transition (the marker of an earlier firmware, or another
 * type under a key of the store). */
void NvsPutU8(const char* name_space, const char* key, uint8_t value);
/** @brief The entry `key` is a u8. */
[[nodiscard]] bool NvsIsU8(const char* name_space, const char* key);
/** @brief Removes an entry without a transition (a record the flash lost). */
void NvsRemove(const char* name_space, const char* key);

// --- what the SDK was configured with
// ----------------------------------------------------------------------
/** @brief The queue size of the last spi_bus_add_device. */
[[nodiscard]] int SpiQueueSize();
/** @brief The configuration of the last i2c_new_master_bus. */
[[nodiscard]] const i2c_master_bus_config_t& I2cBusConfigSeen();
/** @brief The flags of the last gpio_install_isr_service (-1: none yet). */
[[nodiscard]] int GpioIsrFlags();
/** @brief The hpoint of the last ledc_channel_config. */
[[nodiscard]] int LedcHpoint();
/** @brief IRAM is [low, high) for esp_ptr_in_iram()'s test on an address; 0, 0 follows IramAll().
 */
void IramRange(uintptr_t low, uintptr_t high);
#ifndef KB_FAKE_IDF_V6
/** @brief The mode and the CLKOUT divider of the last twai_driver_install_v2. */
[[nodiscard]] twai_mode_t TwaiInstallMode();
[[nodiscard]] uint32_t TwaiClkoutDivider();
#else
/** @brief The CLKOUT and bus-off indicator pins of the last node. */
[[nodiscard]] int TwaiClkoutPin();
[[nodiscard]] int TwaiBusOffPin();
#endif

// --- log
// ----------------------------------------------------------------------------------------------
[[nodiscard]] const std::string& LastLog();
[[nodiscard]] esp_log_level_t LastLogLevel();

} // namespace fake

#endif // KB_FAKE_ESP_IDF_CONTROL_HPP
