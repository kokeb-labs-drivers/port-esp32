// The ESP-IDF fake: definitions of every SDK function the boundary files call (the link seam), with
// error injection by function name and a small model of each peripheral. Test code.
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Kokeb Labs
#include "fake_esp_idf.hpp"

#include <algorithm>
#include <array>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

struct fake_queue {
  int id{0};
  bool generic{false}; // a queue the port created (xQueueCreate), not the UART driver's
  std::size_t item_size{0U};
  std::size_t length{0U};
  std::deque<std::vector<uint8_t>> items;
};
struct i2c_master_bus_t {
  int id;
};
struct i2c_master_dev_t {
  int id;
};
struct spi_device_t {
  int id;
};
struct adc_continuous_ctx_t {
  int id;
};
struct adc_oneshot_unit_ctx_t {
  int id;
};
struct adc_cali_scheme_t {
  int id;
};
struct twai_obj_t {
  int id;
};
#ifdef KB_FAKE_IDF_V6
struct twai_node_base {
  bool exists{false};
  // One state, as in the SDK: a node that is not enabled (new, disabled) is BUS_OFF, like one that
  // went bus-off. Enable, disable, delete and callback registration all key on it.
  twai_error_state_t state{TWAI_ERROR_BUS_OFF};
  uint16_t tec{0U};
  uint16_t rec{0U};
  uint32_t bus_err{0U};
  int8_t retry_cnt{0};
  int intr_priority{0};
  int tx_pin{0};
  int rx_pin{0};
  twai_event_callbacks_t cbs{};
  void* user_ctx{nullptr};
  uint32_t bitrate{0U};
  uint32_t depth{0U};
  bool self_test{false};
  bool listen_only{false};
  uint32_t recovery_left{0U};
  // The SDK keeps the caller's frame until it is done. The front is in the hardware buffer, the
  // rest wait in the SDK's queue.
  std::deque<const twai_frame_t*> in_flight;
  twai_frame_t rx_current{};
};
#endif

namespace fake {
namespace {
constexpr int kPins = 64;

struct Injection {
  std::string function;
  esp_err_t err;
  uint32_t count;
};

struct Pin {
  int driven{1};
  int forced{-1};
  gpio_mode_t mode{GPIO_MODE_DISABLE};
  bool config_pull_up{false};
  bool config_pull_down{false};
  gpio_pull_mode_t pull_mode{GPIO_FLOATING};
  gpio_int_type_t type{GPIO_INTR_DISABLE};
  bool enabled{false};
  gpio_isr_t isr{nullptr};
  void* arg{nullptr};
};

struct PendingHook {
  std::string function;
  void (*fn)(void*);
  void* context;
};

struct State {
  std::vector<Injection> injections;
  int spi_queue_size{-1};
  i2c_master_bus_config_t i2c_bus_config{};
  int gpio_isr_flags{-1};
  int ledc_hpoint{-1};
  uintptr_t iram_low{0U};
  uintptr_t iram_high{0U};
  int twai_mode{-1};
  uint32_t twai_clkout_divider{UINT32_MAX};
  int twai_clkout_pin{0};
  int twai_bus_off_pin{0};
  std::vector<PendingHook> hooks;
  std::map<std::string, uint32_t> calls;
  uint64_t now{0U};
  UBaseType_t irq_level{0U}; // the interrupt mask: 0 = open
  UBaseType_t irq_peak{0U};  // the highest level since Reset()
  uint64_t step{1U};
  std::array<Pin, kPins> pins{};
  bool isr_service{false};
  // I2C
  std::array<i2c_master_bus_t, 2> buses{};
  std::array<i2c_master_dev_t, 2> devs{};
  std::array<bool, 128> present{};
  std::vector<uint8_t> i2c_reply;
  std::vector<uint8_t> i2c_written;
  uint16_t i2c_address{0U};
  uint32_t i2c_clock{0U};
  uint32_t i2c_stretch_limit{0U};
  bool i2c_data_nack{false};
  uint64_t i2c_stretch_us{
      0U}; // the next transfer to a present device stretches this long, then fails
  int i2c_last_ms{0};
  // SPI: each device remembers its host and clock; each host its SDK bus lock and the transaction
  // in flight (ESP-IDF v5.5 semantics: polling_start takes the lock, polling_end gives it back only
  // when the transaction ended, remove_device refuses a device with a transaction in flight).
  std::array<bool, 3> spi_bus{};
  std::array<spi_device_t, 8> spi_devs{};
  std::array<int, 8> spi_dev_host{};
  std::array<int, 8> spi_dev_clock{};
  std::array<bool, 8> spi_dev_used{};
  std::array<int, 3> spi_holder{-1, -1, -1};
  std::array<uint64_t, 3> spi_remaining_us{};
  uint32_t spi_slow{1U};
  bool spi_stuck{false};
  uint32_t spi_would_block{0U};
  int heap_blocks{0};
  uint32_t sdk_bounces{0U};
  int spi_khz_override{-1};
  size_t heap_last_align{0U};
  size_t cache_align{0U};
  bool iram_all{false};
  std::vector<uint8_t> spi_reply;
  std::vector<uint8_t> spi_sent;
  uint32_t spi_transactions{0U};
  uint32_t spi_keep_cs{0U};
  int spi_clock{0};
  spi_dma_chan_t spi_dma{SPI_DMA_DISABLED};
  bool spi_pending{false};
  int spi_intr_flags{-1};
  spi_bus_config_t spi_bus_config{};
  uint32_t spi_last_flags{0U};
  bool spi_dma_exhausted{false};
  bool spi_dma_lost{false};
  std::array<bool, 8> spi_queued{};
  std::array<spi_transaction_t*, 8> spi_queued_trans{};
  TickType_t queue_last_ticks{0U}; // the wait of the last receive on a queue of the port
  bool dma_capable{true};
  const void* dma_first{nullptr}; // when set, only addresses from dma_first to dma_last are capable
  const void* dma_last{nullptr};
  bool internal_all{true};
  uint32_t cache_syncs{0U};
  int cache_last_flags{0};
  uint32_t cycles{0U};
  // ADC continuous
  adc_continuous_ctx_t adc_stream{};
  bool adc_stream_alive{false};
  bool adc_stream_running{false};
  adc_continuous_handle_cfg_t adc_stream_cfg{};
  adc_continuous_config_t adc_stream_config{};
  std::vector<adc_digi_pattern_config_t> adc_stream_pattern;
  adc_continuous_evt_cbs_t adc_stream_cbs{};
  void* adc_stream_user{nullptr};
  uint32_t adc_stream_pool{0U}; // frames waiting in the SDK pool
  uint32_t adc_stream_reads{0U};
  std::vector<uint8_t> adc_frame_buffer;
  // UART
  std::array<fake_queue, 3> queues{};
  std::array<bool, 3> uart_installed{};
  uint32_t uart_queue_len{0U};
  int uart_tx_buffer{-1};
  int uart_intr_flags{-1};
  uint32_t uart_events_dropped{0U};
  std::deque<uint8_t> uart_rx;
  std::vector<uint8_t> uart_tx;
  std::deque<uart_event_t> uart_events;
  uint32_t uart_fifo{128U};
  uint32_t uart_baud{0U};
  uart_mode_t uart_mode{UART_MODE_UART};
  TickType_t uart_read_ticks{0U};
  uart_config_t uart_config{};
  // LEDC
  uint64_t ledc_source{40000000U};
  uint32_t ledc_bits{0U};
  uint32_t ledc_freq{0U};
  std::array<uint32_t, 4> ledc_timer_bits{};
  std::array<uint32_t, 4> ledc_timer_freq{};
  std::array<int, 8> ledc_channel_timer{};
  std::array<bool, 8> ledc_inverted{};
  std::array<uint32_t, 8> ledc_duty{};
  std::array<bool, 8> ledc_running{};
  std::array<uint32_t, 8> ledc_idle{};
  // ADC
  int adc_raw{0};
  uint32_t adc_default_vref{0U};
  adc_atten_t adc_atten{};
  std::array<adc_oneshot_unit_ctx_t, 2> adc_units{};
  int adc_units_alive{0};
  std::array<adc_cali_scheme_t, 32> calis{};
  int calis_alive{0};
  // TWAI
#ifndef KB_FAKE_IDF_V6
  std::array<twai_obj_t, 2> twai{};
  int twai_alive{0};
  twai_state_t twai_state{TWAI_STATE_STOPPED};
  uint32_t twai_recovery_reads{2U};
  uint32_t twai_recovery_left{0U};
  std::deque<twai_message_t> twai_rx;
  std::vector<twai_message_t> twai_tx;
  uint32_t twai_quanta{0U};
#else
  std::array<twai_node_base, 2> tnodes{};
  int tnodes_alive{0};
  uint32_t tnode_recovery_reads{2U};
  std::vector<fake::TwaiSentFrame> tnode_sent; // as read by each twai_node_transmit call
  bool tnode_late_idle{false}; // wait_all_done answers OK while frames are still held
  int tnode_last_tx_timeout{-99};
  std::vector<fake::TwaiSentFrame> tnode_wire; // as the hardware started each frame
  std::vector<uint8_t> tnode_rx_data;
#endif
  std::vector<std::unique_ptr<fake_queue>> rtos_queues; // xQueueCreate
  // system
  esp_reset_reason_t reset_reason{ESP_RST_POWERON};
  bool twdt_init{true};
  esp_task_wdt_config_t twdt_config{};
  std::array<bool, 4> twdt_tasks{};
  int current_task{1};
  bool tsens_installed{false};
  bool tsens_enabled{false};
  int tsens_min{0};
  int tsens_max{0};
  float die_celsius{40.0F};
  // NVS
  // One NVS entry: a blob, or a u8 (`is_u8`, one byte in `data`).
  struct NvsBlob {
    std::vector<uint8_t> data;
    bool damaged{false};
    bool is_u8{false};
    bool chunk_gone{false}; // a read found the data damaged and erased it; the index item is left
  };
  struct NvsHandleRecord {
    bool open{false};
    bool write{false};
    std::string part;
    std::string space;
  };
  bool nvs_init{true};
  bool nvs_power{true};
  bool nvs_cut_armed{false};
  uint32_t nvs_cut_left{0U};
  uint32_t nvs_transitions{0U};
  bool nvs_flip_next{false};
  bool nvs_short_next{false};
  std::size_t nvs_capacity{std::numeric_limits<std::size_t>::max()};
  std::set<std::string> nvs_partitions{"nvs"};
  std::set<std::string> nvs_spaces;         // "partition/namespace"
  std::map<std::string, NvsBlob> nvs_blobs; // "partition/namespace/key"
  std::array<NvsHandleRecord, 8> nvs_handles{};
  // log
  std::string log;
  esp_log_level_t log_level{ESP_LOG_NONE};
};

State& S() {
  static State state{};
  return state;
}

// Counts the call and returns true (with the injected code) when an injection is pending.
bool Injected(const char* function, esp_err_t& err) {
  State& s = S();
  ++s.calls[function];
  for (std::size_t h = 0U; h < s.hooks.size(); ++h) {
    if (s.hooks[h].function == function) {
      const PendingHook hook = s.hooks[h];
      s.hooks.erase(s.hooks.begin() + static_cast<std::ptrdiff_t>(h));
      hook.fn(hook.context);
      break;
    }
  }
  for (Injection& i : s.injections) {
    if ((i.count > 0U) && (i.function == function)) {
      --i.count;
      err = i.err;
      return true;
    }
  }
  return false;
}

#define FAKE_INJECT(name)                                                                          \
  do {                                                                                             \
    esp_err_t injected_ = ESP_OK;                                                                  \
    if (Injected(name, injected_)) {                                                               \
      return injected_;                                                                            \
    }                                                                                              \
  } while (false)

int Level(int pin) {
  const Pin& p = S().pins[static_cast<std::size_t>(pin)];
  return (p.forced >= 0) ? p.forced : p.driven;
}
} // namespace

void Reset() {
  S() = State{};
}
void Fail(const char* function, esp_err_t err, uint32_t count) {
  S().injections.push_back(Injection{function, err, count});
}
void Hook(const char* function, void (*fn)(void*), void* context) {
  S().hooks.push_back(PendingHook{function, fn, context});
}
uint32_t Calls(const char* function) {
  const auto it = S().calls.find(function);
  return (it == S().calls.end()) ? 0U : it->second;
}
uint32_t IrqLevel() {
  return static_cast<uint32_t>(S().irq_level);
}
void SetIrqLevel(uint32_t level) {
  S().irq_level = static_cast<UBaseType_t>(level);
}
void ResetReason(esp_reset_reason_t reason) {
  S().reset_reason = reason;
}
void TwdtInitialised(bool on) {
  S().twdt_init = on;
}
void CurrentTask(int task) {
  S().current_task = task;
}
bool TwdtIsInitialised() {
  return S().twdt_init;
}
const esp_task_wdt_config_t& TwdtConfig() {
  return S().twdt_config;
}
bool TwdtSubscribed(int task) {
  return S().twdt_tasks[static_cast<std::size_t>(task)];
}
// --- NVS
// -----------------------------------------------------------------------------------------------
void NvsInitialised(bool on) {
  S().nvs_init = on;
}
void NvsAddPartition(const char* label) {
  S().nvs_partitions.insert(label);
}
void NvsCapacityBytes(std::size_t bytes) {
  S().nvs_capacity = bytes;
}
void NvsCutAfter(uint32_t transitions) {
  S().nvs_cut_armed = true;
  S().nvs_cut_left = transitions;
}
void NvsReboot() {
  State& s = S();
  s.nvs_power = true;
  s.nvs_cut_armed = false;
  // NVS starts again: an index item whose data is gone is removed (Storage::init,
  // eraseMismatchedBlobIndexes).
  for (auto it = s.nvs_blobs.begin(); it != s.nvs_blobs.end();) {
    it = it->second.chunk_gone ? s.nvs_blobs.erase(it) : std::next(it);
  }
  for (State::NvsHandleRecord& h : s.nvs_handles) {
    h = State::NvsHandleRecord{};
  }
}
bool NvsPowerLost() {
  return !S().nvs_power;
}
uint32_t NvsTransitions() {
  return S().nvs_transitions;
}
int NvsHandlesOpen() {
  int open = 0;
  for (const State::NvsHandleRecord& h : S().nvs_handles) {
    open += h.open ? 1 : 0;
  }
  return open;
}
void NvsPut(const char* name_space, const char* key, std::span<const uint8_t> bytes) {
  S().nvs_spaces.insert(std::string{"nvs/"} + name_space);
  State::NvsBlob& blob = S().nvs_blobs[std::string{"nvs/"} + name_space + "/" + key];
  blob.data.assign(bytes.begin(), bytes.end());
  blob.damaged = false;
  blob.is_u8 = false;
}
bool NvsHas(const char* name_space, const char* key) {
  return S().nvs_blobs.count(std::string{"nvs/"} + name_space + "/" + key) != 0U;
}
std::vector<uint8_t> NvsGet(const char* name_space, const char* key) {
  const auto it = S().nvs_blobs.find(std::string{"nvs/"} + name_space + "/" + key);
  return (it == S().nvs_blobs.end()) ? std::vector<uint8_t>{} : it->second.data;
}
bool NvsNamespaceExists(const char* name_space) {
  return S().nvs_spaces.count(std::string{"nvs/"} + name_space) != 0U;
}
void NvsDamage(const char* name_space, const char* key) {
  const auto it = S().nvs_blobs.find(std::string{"nvs/"} + name_space + "/" + key);
  if (it != S().nvs_blobs.end()) {
    it->second.damaged = true;
  }
}
void NvsFlipNextSet() {
  S().nvs_flip_next = true;
}
void NvsShortNextRead() {
  S().nvs_short_next = true;
}
void NvsPutU8(const char* name_space, const char* key, uint8_t value) {
  S().nvs_spaces.insert(std::string{"nvs/"} + name_space);
  State::NvsBlob& entry = S().nvs_blobs[std::string{"nvs/"} + name_space + "/" + key];
  entry.data.assign(1U, value);
  entry.damaged = false;
  entry.is_u8 = true;
}
bool NvsIsU8(const char* name_space, const char* key) {
  const auto it = S().nvs_blobs.find(std::string{"nvs/"} + name_space + "/" + key);
  return (it != S().nvs_blobs.end()) && it->second.is_u8;
}
void NvsRemove(const char* name_space, const char* key) {
  S().nvs_blobs.erase(std::string{"nvs/"} + name_space + "/" + key);
}
void DieCelsius(float celsius) {
  S().die_celsius = celsius;
}
bool TsensEnabled() {
  return S().tsens_enabled;
}
void SetTimeStepUs(uint64_t step) {
  S().step = step;
}
uint64_t TimeUs() {
  return S().now;
}
void SetTimeUs(uint64_t us) {
  S().now = us;
}
void ForceLevel(int pin, int level) {
  S().pins[static_cast<std::size_t>(pin)].forced = level;
}
int DrivenLevel(int pin) {
  return S().pins[static_cast<std::size_t>(pin)].driven;
}
gpio_mode_t Mode(int pin) {
  return S().pins[static_cast<std::size_t>(pin)].mode;
}
gpio_int_type_t IrqType(int pin) {
  return S().pins[static_cast<std::size_t>(pin)].type;
}
bool IrqEnabled(int pin) {
  return S().pins[static_cast<std::size_t>(pin)].enabled;
}
void FireIrq(int pin) {
  const Pin& p = S().pins[static_cast<std::size_t>(pin)];
  if (p.enabled && (p.isr != nullptr)) {
    p.isr(p.arg);
  }
}
void I2cPresent(uint16_t address, bool present) {
  S().present[address & 0x7FU] = present;
}
void I2cReply(std::span<const uint8_t> bytes) {
  S().i2c_reply.assign(bytes.begin(), bytes.end());
}
const std::vector<uint8_t>& I2cWritten() {
  return S().i2c_written;
}
uint16_t I2cAddress() {
  return S().i2c_address;
}
uint32_t I2cClockHz() {
  return S().i2c_clock;
}
void I2cDataNack(bool on) {
  S().i2c_data_nack = on;
}
void I2cStretchUs(uint64_t us) {
  S().i2c_stretch_us = us;
}
int I2cLastTimeoutMs() {
  return S().i2c_last_ms;
}
uint32_t I2cStretchLimitUs() {
  return S().i2c_stretch_limit;
}
void SpiSlow(uint32_t factor) {
  S().spi_slow = factor;
}
void SpiStuck(bool on) {
  S().spi_stuck = on;
}
uint32_t SpiWouldBlock() {
  return S().spi_would_block;
}
bool SpiInFlight(int host) {
  return S().spi_holder[static_cast<std::size_t>(host)] >= 0;
}
int HeapBlocks() {
  return S().heap_blocks;
}
uint32_t SdkBounces() {
  return S().sdk_bounces;
}
void SpiReportKhz(int khz) {
  S().spi_khz_override = khz;
}
size_t HeapLastAlign() {
  return S().heap_last_align;
}
void CacheAlign(size_t bytes) {
  S().cache_align = bytes;
}
int SpiQueueSize() {
  return S().spi_queue_size;
}
const i2c_master_bus_config_t& I2cBusConfigSeen() {
  return S().i2c_bus_config;
}
int GpioIsrFlags() {
  return S().gpio_isr_flags;
}
int LedcHpoint() {
  return S().ledc_hpoint;
}
void IramRange(uintptr_t low, uintptr_t high) {
  S().iram_low = low;
  S().iram_high = high;
}
#ifndef KB_FAKE_IDF_V6
twai_mode_t TwaiInstallMode() {
  return static_cast<twai_mode_t>(S().twai_mode);
}
uint32_t TwaiClkoutDivider() {
  return S().twai_clkout_divider;
}
#else
int TwaiClkoutPin() {
  return S().twai_clkout_pin;
}
int TwaiBusOffPin() {
  return S().twai_bus_off_pin;
}
#endif
void IramAll(bool on) {
  S().iram_all = on;
}
void SpiElapse(uint64_t us) {
  for (uint64_t& left : S().spi_remaining_us) {
    left = (left > us) ? (left - us) : 0U;
  }
  S().now += us;
}
int SpiIntrFlags() {
  return S().spi_intr_flags;
}
uint32_t SpiLastFlags() {
  return S().spi_last_flags;
}
void SpiDmaExhausted(bool on) {
  S().spi_dma_exhausted = on;
}
void SpiDmaLost(bool on) {
  S().spi_dma_lost = on;
}
void DmaCapable(bool on) {
  S().dma_capable = on;
}
void DmaCapableRange(const void* first, const void* last) {
  S().dma_first = first;
  S().dma_last = last;
}
void InternalAll(bool on) {
  S().internal_all = on;
}
uint32_t CacheSyncs() {
  return S().cache_syncs;
}
int CacheLastFlags() {
  return S().cache_last_flags;
}
bool AdcStreamAlive() {
  return S().adc_stream_alive;
}
bool AdcStreamRunning() {
  return S().adc_stream_running;
}
const adc_continuous_handle_cfg_t& AdcStreamHandleConfig() {
  return S().adc_stream_cfg;
}
const adc_continuous_config_t& AdcStreamConfig() {
  return S().adc_stream_config;
}
const std::vector<adc_digi_pattern_config_t>& AdcStreamPattern() {
  return S().adc_stream_pattern;
}
bool AdcStreamFrame(std::span<const uint8_t> bytes) {
  State& s = S();
  bool woke = false;
  if (s.adc_stream_running) {
    // The SDK puts the frame in its pool, then calls on_conv_done, then on_pool_ovf when the pool
    // was full (adc_continuous.c, adc_dma_intr).
    s.adc_frame_buffer.assign(bytes.begin(), bytes.end());
    const uint32_t capacity =
        s.adc_stream_cfg.max_store_buf_size / s.adc_stream_cfg.conv_frame_size;
    const bool full = s.adc_stream_pool >= capacity;
    if (!full) {
      ++s.adc_stream_pool;
    }
    if (s.adc_stream_cbs.on_conv_done != nullptr) {
      adc_continuous_evt_data_t data{s.adc_frame_buffer.data(),
                                     static_cast<uint32_t>(s.adc_frame_buffer.size())};
      woke = s.adc_stream_cbs.on_conv_done(&s.adc_stream, &data, s.adc_stream_user);
    }
    std::fill(s.adc_frame_buffer.begin(), s.adc_frame_buffer.end(), uint8_t{0xA5U}); // reused
    if (full && (s.adc_stream_cbs.on_pool_ovf != nullptr)) {
      adc_continuous_evt_data_t none{};
      woke = s.adc_stream_cbs.on_pool_ovf(&s.adc_stream, &none, s.adc_stream_user) || woke;
    }
  }
  return woke;
}
uint32_t AdcStreamPool() {
  return S().adc_stream_pool;
}
uint32_t AdcStreamReads() {
  return S().adc_stream_reads;
}
uint32_t UartEventsDropped() {
  return S().uart_events_dropped;
}
uint32_t LedcTimerBits(int timer) {
  return S().ledc_timer_bits[static_cast<std::size_t>(timer)];
}
uint32_t LedcTimerFrequency(int timer) {
  return S().ledc_timer_freq[static_cast<std::size_t>(timer)];
}
bool LedcInverted(int channel) {
  return S().ledc_inverted[static_cast<std::size_t>(channel)];
}
const spi_bus_config_t& SpiBusConfigSeen() {
  return S().spi_bus_config;
}
bool PullUp(int pin) {
  return S().pins[static_cast<std::size_t>(pin)].config_pull_up;
}
bool PullDown(int pin) {
  return S().pins[static_cast<std::size_t>(pin)].config_pull_down;
}
gpio_pull_mode_t PullMode(int pin) {
  return S().pins[static_cast<std::size_t>(pin)].pull_mode;
}
adc_atten_t AdcAtten() {
  return S().adc_atten;
}
int UartTxBuffer() {
  return S().uart_tx_buffer;
}
int UartIntrFlags() {
  return S().uart_intr_flags;
}
uint32_t AdcDefaultVref() {
  return S().adc_default_vref;
}
void SpiReply(std::span<const uint8_t> bytes) {
  S().spi_reply.assign(bytes.begin(), bytes.end());
}
const std::vector<uint8_t>& SpiSent() {
  return S().spi_sent;
}
uint32_t SpiTransactions() {
  return S().spi_transactions;
}
uint32_t SpiKeepCs() {
  return S().spi_keep_cs;
}
int SpiClockHz() {
  return S().spi_clock;
}
spi_dma_chan_t SpiDma() {
  return S().spi_dma;
}
void UartFeed(std::span<const uint8_t> bytes) {
  S().uart_rx.insert(S().uart_rx.end(), bytes.begin(), bytes.end());
}
const std::vector<uint8_t>& UartWritten() {
  return S().uart_tx;
}
void UartFifoSpace(uint32_t bytes) {
  S().uart_fifo = bytes;
}
void UartEvent(uart_event_type_t type) {
  // As the SDK's ISR: an event that finds the queue full is dropped.
  if ((S().uart_queue_len > 0U) && (S().uart_events.size() >= S().uart_queue_len)) {
    ++S().uart_events_dropped;
  } else {
    S().uart_events.push_back(uart_event_t{type, 0U, 0});
  }
}
uint32_t UartBaud() {
  return S().uart_baud;
}
uart_mode_t UartMode() {
  return S().uart_mode;
}
TickType_t UartLastReadTicks() {
  return S().uart_read_ticks;
}
const uart_config_t& UartLastConfig() {
  return S().uart_config;
}
void LedcSourceHz(uint64_t hz) {
  S().ledc_source = hz;
}
uint32_t LedcBits() {
  return S().ledc_bits;
}
uint32_t LedcFrequency() {
  return S().ledc_freq;
}
uint32_t LedcDuty(int channel) {
  return S().ledc_duty[static_cast<std::size_t>(channel)];
}
bool LedcRunning(int channel) {
  return S().ledc_running[static_cast<std::size_t>(channel)];
}
uint32_t LedcIdle(int channel) {
  return S().ledc_idle[static_cast<std::size_t>(channel)];
}
void AdcRaw(int raw) {
  S().adc_raw = raw;
}
int AdcUnitsAlive() {
  return S().adc_units_alive;
}
int AdcCalisAlive() {
  return S().calis_alive;
}
#ifndef KB_FAKE_IDF_V6
void TwaiState(twai_state_t state) {
  S().twai_state = state;
}
void TwaiRecoveryReads(uint32_t reads) {
  S().twai_recovery_reads = reads;
}
void TwaiFeed(const twai_message_t& message) {
  S().twai_rx.push_back(message);
}
const std::vector<twai_message_t>& TwaiSent() {
  return S().twai_tx;
}
uint32_t TwaiBitrateQuanta() {
  return S().twai_quanta;
}
int TwaiHandlesAlive() {
  return S().twai_alive;
}
#else
namespace {
twai_node_base& Node() {
  return S().tnodes[0];
}
TwaiSentFrame Snapshot(const twai_frame_t& frame) {
  TwaiSentFrame sent{};
  sent.id = frame.header.id;
  sent.extended = frame.header.ide != 0U;
  sent.remote = frame.header.rtr != 0U;
  sent.dlc = frame.header.dlc;
  sent.buffer_len = static_cast<uint32_t>(frame.buffer_len);
  for (std::size_t i = 0U; (i < frame.buffer_len) && (i < sent.data.size()); ++i) {
    sent.data[i] = frame.buffer[i]; // the SDK reads the caller's buffer when the frame starts
  }
  return sent;
}
// The front frame of the queue goes into the hardware buffer.
void StartFront(twai_node_base& n) {
  if (!n.in_flight.empty()) {
    S().tnode_wire.push_back(Snapshot(*n.in_flight.front()));
  }
}
void SetState(twai_node_base& n, twai_error_state_t to) {
  const twai_error_state_t from = n.state;
  n.state = to;
  if (n.cbs.on_state_change != nullptr) {
    const twai_state_change_event_data_t e{from, to};
    n.cbs.on_state_change(&n, &e, n.user_ctx);
  }
  if ((from == TWAI_ERROR_BUS_OFF) && (to == TWAI_ERROR_ACTIVE)) {
    // As the SDK's interrupt: the frame in the hardware buffer when the node went bus-off is
    // forgotten with no callback; what waits in the queue is started now.
    if (!n.in_flight.empty()) {
      n.in_flight.pop_front();
    }
    StartFront(n);
  }
}
} // namespace
void TwaiNodeState(twai_error_state_t state) {
  SetState(Node(), state);
}
void TwaiRecoveryReads(uint32_t reads) {
  S().tnode_recovery_reads = reads;
}
void TwaiErrors(uint16_t tec, uint16_t rec, uint32_t bus_errors) {
  Node().tec = tec;
  Node().rec = rec;
  Node().bus_err = bus_errors;
}
void TwaiUserContext(void* context) {
  Node().user_ctx = context;
}
void TwaiFeed(uint32_t id, bool extended, bool remote, uint16_t dlc, std::span<const uint8_t> data,
              bool fd) {
  twai_node_base& n = Node();
  n.rx_current = twai_frame_t{};
  n.rx_current.header.id = id;
  n.rx_current.header.ide = extended ? 1U : 0U;
  n.rx_current.header.rtr = remote ? 1U : 0U;
  n.rx_current.header.fdf = fd ? 1U : 0U;
  n.rx_current.header.dlc = dlc;
  if (n.cbs.on_rx_done != nullptr) {
    S().tnode_rx_data.assign(data.begin(), data.end());
    const twai_rx_done_event_data_t e{};
    n.cbs.on_rx_done(&n, &e, n.user_ctx);
  }
}
void TwaiFinishTx(bool success) {
  twai_node_base& n = Node();
  // A bus-off node completes nothing: its hardware buffer is cleared without an interrupt.
  if (!n.in_flight.empty() && (n.state != TWAI_ERROR_BUS_OFF)) {
    const twai_tx_done_event_data_t e{success, n.in_flight.front()};
    if (n.cbs.on_tx_done != nullptr) {
      n.cbs.on_tx_done(&n, &e, n.user_ctx);
    }
    n.in_flight.pop_front();
    StartFront(n);
  }
}
const std::vector<TwaiSentFrame>& TwaiSent() {
  return S().tnode_sent;
}
const std::vector<TwaiSentFrame>& TwaiWire() {
  return S().tnode_wire;
}
void TwaiLateIdle(bool on) {
  S().tnode_late_idle = on;
}
int TwaiLastTransmitTimeout() {
  return S().tnode_last_tx_timeout;
}
TwaiSentFrame TwaiHeld() {
  const twai_node_base& n = Node();
  return n.in_flight.empty() ? TwaiSentFrame{} : Snapshot(*n.in_flight.front());
}
uint32_t QueueLastTicks() {
  return S().queue_last_ticks;
}
int TwaiRetryCount() {
  return Node().retry_cnt;
}
int TwaiInterruptPriority() {
  return Node().intr_priority;
}
int TwaiTxPin() {
  return Node().tx_pin;
}
int TwaiRxPin() {
  return Node().rx_pin;
}
std::size_t TwaiInFlight() {
  return Node().in_flight.size();
}
uint32_t TwaiBitrate() {
  return Node().bitrate;
}
uint32_t TwaiDepth() {
  return Node().depth;
}
bool TwaiSelfTest() {
  return Node().self_test;
}
bool TwaiListenOnly() {
  return Node().listen_only;
}
int TwaiNodesAlive() {
  return S().tnodes_alive;
}
#endif
const std::string& LastLog() {
  return S().log;
}
esp_log_level_t LastLogLevel() {
  return S().log_level;
}

// --- NVS model helpers
namespace {
constexpr std::size_t kNvsEntryBytes = 32U; // one entry of a page: the space a u8 takes
// One flash transition: false when the power is cut at it (the transition does not happen).
bool NvsTransition() {
  State& s = S();
  if (s.nvs_cut_armed) {
    if (s.nvs_cut_left == 0U) {
      s.nvs_power = false;
      s.nvs_cut_armed = false;
      return false;
    }
    --s.nvs_cut_left;
  }
  ++s.nvs_transitions;
  return true;
}

esp_err_t NvsReady() {
  const State& s = S();
  return (s.nvs_power && s.nvs_init) ? ESP_OK : ESP_ERR_NVS_NOT_INITIALIZED;
}

State::NvsHandleRecord* NvsHandleOf(nvs_handle_t handle) {
  State& s = S();
  const bool valid = (handle >= 1U) && (handle <= s.nvs_handles.size()) &&
                     s.nvs_handles[static_cast<std::size_t>(handle) - 1U].open;
  return valid ? &s.nvs_handles[static_cast<std::size_t>(handle) - 1U] : nullptr;
}

std::string NvsPath(const State::NvsHandleRecord& h, const char* key) {
  return h.part + "/" + h.space + "/" + key;
}

std::size_t NvsUsedBytes() {
  std::size_t used = 0U;
  for (const auto& entry : S().nvs_blobs) {
    used += entry.second.is_u8 ? kNvsEntryBytes : entry.second.data.size();
  }
  return used;
}
} // namespace
} // namespace fake

using fake::Injected;
using fake::kNvsEntryBytes;
using fake::NvsHandleOf;
using fake::NvsPath;
using fake::NvsReady;
using fake::NvsTransition;
using fake::NvsUsedBytes;
using fake::S;
using fake::State;

extern "C" {

// --- FreeRTOS
// --------------------------------------------------------------------------------------
namespace {
bool IsPortQueue(QueueHandle_t queue) {
  for (const auto& q : S().rtos_queues) {
    if (q.get() == queue) {
      return true;
    }
  }
  return false;
}
bool QueuePush(QueueHandle_t queue, const void* item, const char* name) {
  esp_err_t err = ESP_OK;
  if (Injected(name, err) || (queue->items.size() >= queue->length)) {
    return false;
  }
  const auto* const bytes = static_cast<const uint8_t*>(item);
  queue->items.emplace_back(bytes, bytes + queue->item_size);
  return true;
}
} // namespace
QueueHandle_t xQueueCreate(UBaseType_t length, UBaseType_t item_size) {
  esp_err_t err = ESP_OK;
  if (Injected("xQueueCreate", err)) {
    return nullptr;
  }
  S().rtos_queues.push_back(std::make_unique<fake_queue>());
  fake_queue& q = *S().rtos_queues.back();
  q.generic = true;
  q.length = length;
  q.item_size = item_size;
  return &q;
}
QueueHandle_t xQueueCreateStatic(UBaseType_t length, UBaseType_t item_size, uint8_t* storage,
                                 StaticQueue_t* control) {
  esp_err_t err = ESP_OK;
  if (Injected("xQueueCreateStatic", err) || (storage == nullptr) || (control == nullptr)) {
    return nullptr;
  }
  S().rtos_queues.push_back(std::make_unique<fake_queue>());
  fake_queue& q = *S().rtos_queues.back();
  q.generic = true;
  q.length = length;
  q.item_size = item_size;
  return &q;
}
BaseType_t xQueueSend(QueueHandle_t queue, const void* item, TickType_t) {
  return QueuePush(queue, item, "xQueueSend") ? pdTRUE : pdFALSE;
}
BaseType_t xQueueSendFromISR(QueueHandle_t queue, const void* item, BaseType_t* woken) {
  *woken = pdFALSE;
  return QueuePush(queue, item, "xQueueSendFromISR") ? pdTRUE : pdFALSE;
}
void vQueueDelete(QueueHandle_t queue) {
  ++S().calls["vQueueDelete"];
  auto& all = S().rtos_queues;
  all.erase(
      std::remove_if(all.begin(), all.end(),
                     [queue](const std::unique_ptr<fake_queue>& q) { return q.get() == queue; }),
      all.end());
}
BaseType_t xQueueReceive(QueueHandle_t queue, void* item, TickType_t ticks) {
  esp_err_t err = ESP_OK;
  if (IsPortQueue(queue)) {
    S().queue_last_ticks = ticks;
    if (Injected("xQueueReceive", err) || queue->items.empty()) {
      return pdFALSE;
    }
    std::memcpy(item, queue->items.front().data(), queue->item_size);
    queue->items.pop_front();
    return pdTRUE;
  }
  if (Injected("xQueueReceive", err) || S().uart_events.empty()) {
    return pdFALSE;
  }
  std::memcpy(item, &S().uart_events.front(), sizeof(uart_event_t));
  S().uart_events.pop_front();
  return pdTRUE;
}
UBaseType_t uxQueueMessagesWaiting(QueueHandle_t) {
  return static_cast<UBaseType_t>(S().uart_events.size());
}
UBaseType_t xPortSetInterruptMaskFromISR(void) {
  fake::State& s = S();
  ++s.calls["xPortSetInterruptMaskFromISR"];
  const UBaseType_t previous = s.irq_level;
  s.irq_level = 3U; // FreeRTOS's maximum level
  s.irq_peak = 3U;
  return previous;
}
void vPortClearInterruptMaskFromISR(UBaseType_t prev_level) {
  ++S().calls["vPortClearInterruptMaskFromISR"];
  S().irq_level = prev_level;
}
void vTaskDelay(TickType_t ticks) {
  esp_err_t err = ESP_OK;
  static_cast<void>(Injected("vTaskDelay", err));
  S().now += (uint64_t{ticks} * 1000000U) / configTICK_RATE_HZ;
}
void* heap_caps_aligned_alloc(size_t alignment, size_t size, uint32_t) {
  esp_err_t err = ESP_OK;
  if (Injected("heap_caps_aligned_alloc", err)) {
    return nullptr;
  }
  ++S().heap_blocks;
  S().heap_last_align = alignment;
  // Over-allocate and keep the block's origin just below the aligned address: portable to targets
  // whose C library has no aligned_alloc (the Cortex-M scan builds these fakes too).
  const size_t a = std::max(alignment, alignof(std::max_align_t)); // the host's minimum
  void* const raw = std::malloc(size + a + sizeof(void*));
  if (raw == nullptr) {
    return nullptr;
  }
  const uintptr_t base = reinterpret_cast<uintptr_t>(raw) + sizeof(void*);
  const uintptr_t aligned = (base + (a - 1U)) & ~(static_cast<uintptr_t>(a) - 1U);
  void* const origin_slot = reinterpret_cast<void*>(aligned - sizeof(void*));
  std::memcpy(origin_slot, &raw, sizeof(void*));
  return reinterpret_cast<void*>(aligned);
}
void heap_caps_free(void* ptr) {
  if (ptr == nullptr) {
    return;
  }
  --S().heap_blocks;
  void* raw = nullptr;
  std::memcpy(&raw, reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(ptr) - sizeof(void*)),
              sizeof(void*));
  std::free(raw);
}
esp_err_t esp_clk_tree_src_get_freq_hz(soc_module_clk_t, esp_clk_tree_src_freq_precision_t,
                                       uint32_t* freq) {
  FAKE_INJECT("esp_clk_tree_src_get_freq_hz");
  *freq = 40000000U;
  return ESP_OK;
}
uintptr_t fake_iram_low(void) {
  return S().iram_low;
}
uintptr_t fake_iram_high(void) {
  if (S().iram_high != 0U) {
    return S().iram_high;
  }
  return S().iram_all ? UINTPTR_MAX : 0U;
}
esp_err_t esp_cache_get_alignment(uint32_t, size_t* out_alignment) {
  *out_alignment = S().cache_align;
  return ESP_OK;
}
bool esp_ptr_dma_capable(const void* p) {
  const bool in_range = (S().dma_first == nullptr) || ((p >= S().dma_first) && (p <= S().dma_last));
  return (p != nullptr) && S().dma_capable && in_range;
}
bool esp_ptr_internal(const void* p) {
  return (p != nullptr) && S().internal_all;
}
#ifndef KB_FAKE_IDF_V6
bool esp_dma_is_buffer_alignment_satisfied(const void* ptr, size_t size, esp_dma_mem_info_t info) {
  const size_t align = std::max(info.dma_alignment_bytes, std::max<size_t>(S().cache_align, 1U));
  return esp_ptr_dma_capable(ptr) && ((reinterpret_cast<uintptr_t>(ptr) % align) == 0U) &&
         ((size % align) == 0U);
}
#endif
esp_err_t esp_cache_msync(void* addr, size_t size, int flags) {
  FAKE_INJECT("esp_cache_msync");
  ++S().cache_syncs;
  S().cache_last_flags = flags;
  const size_t line = S().cache_align;
  if ((addr == nullptr) || (line <= 1U) || ((reinterpret_cast<uintptr_t>(addr) % line) != 0U) ||
      ((size % line) != 0U)) {
    return ESP_ERR_INVALID_ARG; // no cache in front of it, or not whole lines
  }
  return ESP_OK;
}
uint32_t esp_cpu_get_cycle_count(void) {
  S().cycles += 100U;
  return S().cycles;
}

// --- GPIO
// ------------------------------------------------------------------------------------------
esp_err_t gpio_config(const gpio_config_t* config) {
  FAKE_INJECT("gpio_config");
  for (int pin = 0; pin < fake::kPins; ++pin) {
    if ((config->pin_bit_mask & (uint64_t{1U} << static_cast<unsigned>(pin))) != 0U) {
      auto& p = S().pins[static_cast<std::size_t>(pin)];
      p.mode = config->mode;
      p.config_pull_up = config->pull_up_en == GPIO_PULLUP_ENABLE;
      p.config_pull_down = config->pull_down_en == GPIO_PULLDOWN_ENABLE;
    }
  }
  return ESP_OK;
}
esp_err_t gpio_set_level(gpio_num_t pin, uint32_t level) {
  FAKE_INJECT("gpio_set_level");
  S().pins[static_cast<std::size_t>(pin)].driven = (level != 0U) ? 1 : 0;
  return ESP_OK;
}
int gpio_get_level(gpio_num_t pin) {
  esp_err_t err = ESP_OK;
  static_cast<void>(Injected("gpio_get_level", err));
  return fake::Level(static_cast<int>(pin));
}
esp_err_t gpio_set_pull_mode(gpio_num_t pin, gpio_pull_mode_t mode) {
  FAKE_INJECT("gpio_set_pull_mode");
  S().pins[static_cast<std::size_t>(pin)].pull_mode = mode;
  return ESP_OK;
}
esp_err_t gpio_reset_pin(gpio_num_t pin) {
  FAKE_INJECT("gpio_reset_pin");
  S().pins[static_cast<std::size_t>(pin)].mode = GPIO_MODE_DISABLE;
  return ESP_OK;
}
esp_err_t gpio_install_isr_service(int flags) {
  FAKE_INJECT("gpio_install_isr_service");
  S().gpio_isr_flags = flags;
  if (S().isr_service) {
    return ESP_ERR_INVALID_STATE;
  }
  S().isr_service = true;
  return ESP_OK;
}
esp_err_t gpio_isr_handler_add(gpio_num_t pin, gpio_isr_t handler, void* args) {
  FAKE_INJECT("gpio_isr_handler_add");
  S().pins[static_cast<std::size_t>(pin)].isr = handler;
  S().pins[static_cast<std::size_t>(pin)].arg = args;
  return ESP_OK;
}
esp_err_t gpio_isr_handler_remove(gpio_num_t pin) {
  FAKE_INJECT("gpio_isr_handler_remove");
  S().pins[static_cast<std::size_t>(pin)].isr = nullptr;
  return ESP_OK;
}
esp_err_t gpio_set_intr_type(gpio_num_t pin, gpio_int_type_t type) {
  FAKE_INJECT("gpio_set_intr_type");
  S().pins[static_cast<std::size_t>(pin)].type = type;
  return ESP_OK;
}
esp_err_t gpio_intr_enable(gpio_num_t pin) {
  FAKE_INJECT("gpio_intr_enable");
  S().pins[static_cast<std::size_t>(pin)].enabled = true;
  return ESP_OK;
}
esp_err_t gpio_intr_disable(gpio_num_t pin) {
  FAKE_INJECT("gpio_intr_disable");
  S().pins[static_cast<std::size_t>(pin)].enabled = false;
  return ESP_OK;
}

// --- I2C
// -------------------------------------------------------------------------------------------
esp_err_t i2c_new_master_bus(const i2c_master_bus_config_t* config, i2c_master_bus_handle_t* bus) {
  FAKE_INJECT("i2c_new_master_bus");
  S().i2c_bus_config = *config;
  *bus = &S().buses[static_cast<std::size_t>(config->i2c_port)];
  return ESP_OK;
}
esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t bus, const i2c_device_config_t* config,
                                    i2c_master_dev_handle_t* dev) {
  FAKE_INJECT("i2c_master_bus_add_device");
  *dev = &S().devs[static_cast<std::size_t>(bus - S().buses.data())];
  S().i2c_address = config->device_address;
  S().i2c_clock = config->scl_speed_hz;
  S().i2c_stretch_limit = config->scl_wait_us;
  return ESP_OK;
}
esp_err_t i2c_del_master_bus(i2c_master_bus_handle_t) {
  FAKE_INJECT("i2c_del_master_bus");
  return ESP_OK;
}
esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t) {
  FAKE_INJECT("i2c_master_bus_rm_device");
  return ESP_OK;
}
namespace {
#ifdef KB_FAKE_IDF_V6
constexpr esp_err_t kTransferFailed = ESP_ERR_INVALID_RESPONSE; // v6.0: every failed transfer
#else
constexpr esp_err_t kTransferFailed = ESP_ERR_INVALID_STATE; // v5.5: NACK, timeout, arbitration
#endif
// As ESP-IDF's synchronous transfer: a NACK ends it at once; a stretch past the SCL limit (or the
// software timeout) ends it later; both return the same code. ESP_ERR_TIMEOUT only for the lock.
esp_err_t I2cAck() {
  if (S().i2c_stretch_us > 0U) {
    S().now += S().i2c_stretch_us;
    S().i2c_stretch_us = 0U;
    return kTransferFailed;
  }
  if (!S().present[S().i2c_address & 0x7FU]) {
    return kTransferFailed;
  }
  return S().i2c_data_nack ? kTransferFailed : ESP_OK;
}
void I2cCopyReply(uint8_t* rx, size_t n) {
  for (size_t i = 0U; i < n; ++i) {
    rx[i] = (i < S().i2c_reply.size()) ? S().i2c_reply[i] : 0xFFU;
  }
}
} // namespace
esp_err_t i2c_master_transmit(i2c_master_dev_handle_t, const uint8_t* tx, size_t n, int ms) {
  S().i2c_last_ms = ms;
  FAKE_INJECT("i2c_master_transmit");
  S().i2c_written.assign(tx, tx + n);
  return I2cAck();
}
esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t, const uint8_t* tx, size_t n,
                                      uint8_t* rx, size_t m, int ms) {
  S().i2c_last_ms = ms;
  FAKE_INJECT("i2c_master_transmit_receive");
  S().i2c_written.assign(tx, tx + n);
  const esp_err_t err = I2cAck();
  if (err == ESP_OK) {
    I2cCopyReply(rx, m);
  }
  return err;
}
esp_err_t i2c_master_receive(i2c_master_dev_handle_t, uint8_t* rx, size_t m, int ms) {
  S().i2c_last_ms = ms;
  FAKE_INJECT("i2c_master_receive");
  const esp_err_t err = I2cAck();
  if (err == ESP_OK) {
    I2cCopyReply(rx, m);
  }
  return err;
}
esp_err_t i2c_master_probe(i2c_master_bus_handle_t, uint16_t address, int ms) {
  S().i2c_last_ms = ms;
  FAKE_INJECT("i2c_master_probe");
  return S().present[address & 0x7FU] ? ESP_OK : ESP_ERR_NOT_FOUND;
}
esp_err_t i2c_master_bus_reset(i2c_master_bus_handle_t) {
  FAKE_INJECT("i2c_master_bus_reset");
  return ESP_OK;
}
esp_err_t i2c_master_device_change_address(i2c_master_dev_handle_t, uint16_t address, int) {
  FAKE_INJECT("i2c_master_device_change_address");
  S().i2c_address = address;
  return ESP_OK;
}

// --- SPI
// -------------------------------------------------------------------------------------------
esp_err_t spi_bus_initialize(spi_host_device_t host, const spi_bus_config_t* config,
                             spi_dma_chan_t dma) {
  FAKE_INJECT("spi_bus_initialize");
  if (S().spi_bus[static_cast<std::size_t>(host)]) {
    return ESP_ERR_INVALID_STATE;
  }
  if ((dma != SPI_DMA_DISABLED) && S().spi_dma_exhausted) {
    return ESP_ERR_NOT_FOUND; // "no free GDMA channel" (the C6 has three pairs)
  }
  S().spi_intr_flags = config->intr_flags;
  S().spi_bus_config = *config;
  S().spi_bus[static_cast<std::size_t>(host)] = true;
  S().spi_dma = dma;
  return ESP_OK;
}
esp_err_t spi_bus_free(spi_host_device_t host) {
  FAKE_INJECT("spi_bus_free");
  S().spi_bus[static_cast<std::size_t>(host)] = false;
  return ESP_OK;
}
namespace {
int SpiIndex(spi_device_handle_t handle) {
  return static_cast<int>(handle - S().spi_devs.data());
}
} // namespace
esp_err_t spi_bus_add_device(spi_host_device_t host, const spi_device_interface_config_t* config,
                             spi_device_handle_t* handle) {
  FAKE_INJECT("spi_bus_add_device");
  std::size_t i = 0U;
  while ((i < S().spi_dev_used.size()) && S().spi_dev_used[i]) {
    ++i;
  }
  if (i == S().spi_dev_used.size()) {
    return ESP_ERR_NO_MEM;
  }
  S().spi_dev_used[i] = true;
  S().spi_dev_host[i] = static_cast<int>(host);
  S().spi_dev_clock[i] = config->clock_speed_hz;
  S().spi_queue_size = config->queue_size;
  *handle = &S().spi_devs[i];
  S().spi_clock = config->clock_speed_hz;
  return ESP_OK;
}
esp_err_t spi_device_get_actual_freq(spi_device_handle_t handle, int* freq_khz) {
  FAKE_INJECT("spi_device_get_actual_freq");
  *freq_khz = (S().spi_khz_override >= 0)
                  ? S().spi_khz_override
                  : S().spi_dev_clock[static_cast<std::size_t>(SpiIndex(handle))] / 1000;
  return ESP_OK;
}
esp_err_t spi_bus_remove_device(spi_device_handle_t handle) {
  FAKE_INJECT("spi_bus_remove_device");
  const int i = SpiIndex(handle);
  const auto host = static_cast<std::size_t>(S().spi_dev_host[static_cast<std::size_t>(i)]);
  if (S().spi_holder[host] == i) {
    return ESP_ERR_INVALID_STATE; // "Have unfinished transactions"
  }
  S().spi_dev_used[static_cast<std::size_t>(i)] = false;
  return ESP_OK;
}
esp_err_t spi_device_polling_start(spi_device_handle_t handle, spi_transaction_t* t,
                                   TickType_t ticks) {
  FAKE_INJECT("spi_device_polling_start");
  if (ticks != portMAX_DELAY) {
    return ESP_ERR_INVALID_ARG; // "currently timeout is not available for polling transactions"
  }
  if ((t->flags & static_cast<uint32_t>(SPI_TRANS_CS_KEEP_ACTIVE)) != 0U) {
    return ESP_ERR_INVALID_ARG; // the bus is not acquired
  }
  const int i = SpiIndex(handle);
  const auto host = static_cast<std::size_t>(S().spi_dev_host[static_cast<std::size_t>(i)]);
  if (S().spi_holder[host] >= 0) {
    ++S().spi_would_block; // the real call waits for the SDK bus lock for ever
    return ESP_ERR_TIMEOUT;
  }
  const size_t n = t->length / 8U;
  const auto* tx = static_cast<const uint8_t*>(t->tx_buffer);
  auto* rx = static_cast<uint8_t*>(t->rx_buffer);
  S().spi_last_flags = t->flags;
  if ((rx != nullptr) && (S().spi_dma != SPI_DMA_DISABLED) && (S().cache_align > 1U) &&
      (((reinterpret_cast<uintptr_t>(rx) | n) % S().cache_align) != 0U)) {
    // setup_dma_priv_buffer: on a cached chip a receive buffer whose start or length is not a whole
    // number of cache lines is bounced through a heap block for this transaction, unless the
    // transaction asked for manual alignment: then it is refused.
    if ((t->flags & static_cast<uint32_t>(SPI_TRANS_DMA_BUFFER_ALIGN_MANUAL)) != 0U) {
      return ESP_ERR_INVALID_ARG;
    }
    esp_err_t nomem = ESP_OK;
    if (Injected("spi_sdk_bounce_alloc", nomem)) {
      return ESP_ERR_NO_MEM;
    }
    ++S().sdk_bounces;
  }
  const size_t offset = S().spi_sent.size();
  for (size_t k = 0U; k < n; ++k) {
    S().spi_sent.push_back(tx[k]);
    if (rx != nullptr) {
      const size_t at = offset + k;
      rx[k] = (at < S().spi_reply.size()) ? S().spi_reply[at] : 0x00U;
    }
  }
  if ((rx != nullptr) && (S().spi_dma != SPI_DMA_DISABLED)) {
    // ESP-IDF rounds a DMA receive descriptor up to whole words: the hardware writes past n.
    for (size_t k = n; (k % 4U) != 0U; ++k) {
      rx[k] = 0xEEU;
    }
  }
  ++S().spi_transactions;
  S().spi_pending = true;
  S().spi_holder[host] = i;
  const uint64_t clock = static_cast<uint64_t>(S().spi_dev_clock[static_cast<std::size_t>(i)]);
  S().spi_remaining_us[host] = ((uint64_t{t->length} * 1000000U) / clock + 1U) * S().spi_slow;
  return ESP_OK;
}
esp_err_t spi_device_polling_end(spi_device_handle_t handle, TickType_t ticks) {
  const int i = SpiIndex(handle);
  const auto host = static_cast<std::size_t>(S().spi_dev_host[static_cast<std::size_t>(i)]);
  esp_err_t injected = ESP_OK;
  if (Injected("spi_device_polling_end", injected)) {
    if (injected != ESP_ERR_TIMEOUT) { // any other code comes after the transaction ended
      S().spi_holder[host] = -1;
      S().spi_pending = false;
    }
    return injected;
  }
  if (S().spi_holder[host] != i) {
    return ESP_ERR_INVALID_STATE; // asserts in the real SDK
  }
  const uint64_t budget = (uint64_t{ticks} * 1000000U) / configTICK_RATE_HZ;
  if (S().spi_stuck || (S().spi_remaining_us[host] > budget)) {
    S().now += budget;
    if (!S().spi_stuck) {
      S().spi_remaining_us[host] -= budget;
    }
    return ESP_ERR_TIMEOUT; // still in flight, the lock stays taken
  }
  S().now += S().spi_remaining_us[host];
  S().spi_remaining_us[host] = 0U;
  S().spi_holder[host] = -1;
  S().spi_pending = false;
  return ESP_OK;
}
esp_err_t spi_device_acquire_bus(spi_device_handle_t handle, TickType_t ticks) {
  FAKE_INJECT("spi_device_acquire_bus");
  if (ticks != portMAX_DELAY) {
    return ESP_ERR_INVALID_ARG; // "acquire finite time not supported now"
  }
  const int i = SpiIndex(handle);
  if (S().spi_holder[static_cast<std::size_t>(S().spi_dev_host[static_cast<std::size_t>(i)])] >=
      0) {
    ++S().spi_would_block;
    return ESP_ERR_TIMEOUT;
  }
  return ESP_OK;
}
void spi_device_release_bus(spi_device_handle_t) {
  esp_err_t err = ESP_OK;
  static_cast<void>(Injected("spi_device_release_bus", err));
}
esp_err_t spi_device_queue_trans(spi_device_handle_t handle, spi_transaction_t* t, TickType_t) {
  FAKE_INJECT("spi_device_queue_trans");
  const int i = SpiIndex(handle);
  const auto slot = static_cast<std::size_t>(i);
  const auto host = static_cast<std::size_t>(S().spi_dev_host[slot]);
  if ((S().spi_holder[host] >= 0) || S().spi_queued[slot]) {
    return ESP_ERR_INVALID_STATE; // "Cannot queue new transaction while previous polling ..."
  }
  S().spi_last_flags = t->flags;
  const size_t n = t->length / 8U;
  const auto* tx = static_cast<const uint8_t*>(t->tx_buffer);
  auto* rx = static_cast<uint8_t*>(t->rx_buffer);
  const bool manual = (t->flags & static_cast<uint32_t>(SPI_TRANS_DMA_BUFFER_ALIGN_MANUAL)) != 0U;
  const auto misaligned = [](const void* p, size_t align) {
    return (align > 1U) && ((reinterpret_cast<uintptr_t>(p) % align) != 0U);
  };
  if (manual && (((rx != nullptr) && (misaligned(rx, 4U) || !S().dma_capable)) ||
                 ((tx != nullptr) && !S().dma_capable))) {
    return ESP_ERR_INVALID_ARG; // manual alignment: refused instead of a heap copy
  }
  const size_t offset = S().spi_sent.size();
  for (size_t k = 0U; k < n; ++k) {
    S().spi_sent.push_back((tx != nullptr) ? tx[k] : uint8_t{0x00U});
    if (rx != nullptr) {
      const size_t at = offset + k;
      rx[k] = (at < S().spi_reply.size()) ? S().spi_reply[at] : 0x00U;
    }
  }
  if (rx != nullptr) {
    for (size_t k = n; (k % 4U) != 0U; ++k) {
      rx[k] = 0xEEU; // the receive descriptor rounds up to whole words
    }
  }
  ++S().spi_transactions;
  S().spi_queued[slot] = true;
  S().spi_queued_trans[slot] = t;
  S().spi_holder[host] = i;
  const uint64_t clock = static_cast<uint64_t>(S().spi_dev_clock[slot]);
  S().spi_remaining_us[host] = ((uint64_t{t->length} * 1000000U) / clock + 1U) * S().spi_slow;
  return ESP_OK;
}
esp_err_t spi_device_get_trans_result(spi_device_handle_t handle, spi_transaction_t** t,
                                      TickType_t ticks) {
  FAKE_INJECT("spi_device_get_trans_result");
  const int i = SpiIndex(handle);
  const auto slot = static_cast<std::size_t>(i);
  const auto host = static_cast<std::size_t>(S().spi_dev_host[slot]);
  const uint64_t budget = (uint64_t{ticks} * 1000000U) / configTICK_RATE_HZ;
  if (!S().spi_queued[slot]) {
    S().now += budget;
    return ESP_ERR_TIMEOUT; // nothing queued: the real call waits the whole time
  }
  if (S().spi_stuck || (S().spi_remaining_us[host] > budget)) {
    S().now += budget;
    if (!S().spi_stuck) {
      S().spi_remaining_us[host] -= budget;
    }
    return ESP_ERR_TIMEOUT;
  }
  S().now += S().spi_remaining_us[host];
  S().spi_remaining_us[host] = 0U;
  S().spi_holder[host] = -1;
  S().spi_queued[slot] = false;
  S().spi_pending = false;
  spi_transaction_t* const done = S().spi_queued_trans[slot];
  *t = done;
  if (S().spi_dma_lost) {
    S().spi_dma_lost = false;
    done->flags |= SPI_TRANS_DMA_RX_FAIL;
    return ESP_ERR_INVALID_STATE;
  }
  return ESP_OK;
}

// --- UART
// ------------------------------------------------------------------------------------------
esp_err_t uart_driver_install(uart_port_t port, int, int tx_bytes, int queue_size,
                              QueueHandle_t* queue, int intr_flags) {
  FAKE_INJECT("uart_driver_install");
  if (S().uart_installed[static_cast<std::size_t>(port)]) {
    return ESP_FAIL; // "UART driver already installed", the queue untouched
  }
  S().uart_queue_len = static_cast<uint32_t>(queue_size);
  S().uart_tx_buffer = tx_bytes;
  S().uart_intr_flags = intr_flags;
  S().uart_installed[static_cast<std::size_t>(port)] = true;
  *queue = &S().queues[static_cast<std::size_t>(port)];
  return ESP_OK;
}
esp_err_t uart_driver_delete(uart_port_t port) {
  FAKE_INJECT("uart_driver_delete");
  S().uart_installed[static_cast<std::size_t>(port)] = false;
  return ESP_OK;
}
esp_err_t uart_param_config(uart_port_t, const uart_config_t* config) {
  FAKE_INJECT("uart_param_config");
  S().uart_config = *config;
  S().uart_baud = static_cast<uint32_t>(config->baud_rate);
  return ESP_OK;
}
esp_err_t uart_set_pin(uart_port_t, int, int, int, int) {
  FAKE_INJECT("uart_set_pin");
  return ESP_OK;
}
esp_err_t uart_set_mode(uart_port_t, uart_mode_t mode) {
  FAKE_INJECT("uart_set_mode");
  S().uart_mode = mode;
  return ESP_OK;
}
int uart_tx_chars(uart_port_t, const char* buffer, uint32_t len) {
  esp_err_t err = ESP_OK;
  if (Injected("uart_tx_chars", err)) {
    return -1;
  }
  const uint32_t n = std::min(len, S().uart_fifo);
  const std::size_t old = S().uart_tx.size();
  S().uart_tx.resize(old + n);
  if (n > 0U) {
    std::memcpy(S().uart_tx.data() + old, buffer, n);
  }
  return static_cast<int>(n);
}
int uart_read_bytes(uart_port_t, void* buf, uint32_t length, TickType_t ticks) {
  esp_err_t err = ESP_OK;
  if (Injected("uart_read_bytes", err)) {
    return -1;
  }
  S().uart_read_ticks = ticks;
  auto* out = static_cast<uint8_t*>(buf);
  uint32_t n = 0U;
  while ((n < length) && !S().uart_rx.empty()) {
    out[n++] = S().uart_rx.front();
    S().uart_rx.pop_front();
  }
  return static_cast<int>(n);
}
esp_err_t uart_get_buffered_data_len(uart_port_t, size_t* size) {
  FAKE_INJECT("uart_get_buffered_data_len");
  *size = S().uart_rx.size();
  return ESP_OK;
}
esp_err_t uart_flush_input(uart_port_t) {
  FAKE_INJECT("uart_flush_input");
  S().uart_rx.clear();
  return ESP_OK;
}
esp_err_t uart_set_baudrate(uart_port_t, uint32_t baud) {
  FAKE_INJECT("uart_set_baudrate");
  S().uart_baud = baud;
  return ESP_OK;
}
esp_err_t uart_wait_tx_done(uart_port_t, TickType_t) {
  FAKE_INJECT("uart_wait_tx_done");
  return ESP_OK;
}

// --- LEDC
// ------------------------------------------------------------------------------------------
esp_err_t ledc_timer_config(const ledc_timer_config_t* config) {
  FAKE_INJECT("ledc_timer_config");
  const unsigned bits = static_cast<unsigned>(config->duty_resolution);
  if ((uint64_t{config->freq_hz} << bits) > S().ledc_source) {
    return ESP_FAIL; // the divider is out of range at this resolution
  }
  S().ledc_bits = bits;
  S().ledc_freq = config->freq_hz;
  S().ledc_timer_bits[static_cast<std::size_t>(config->timer_num)] = bits;
  S().ledc_timer_freq[static_cast<std::size_t>(config->timer_num)] = config->freq_hz;
  return ESP_OK;
}
esp_err_t ledc_channel_config(const ledc_channel_config_t* config) {
  FAKE_INJECT("ledc_channel_config");
  S().ledc_hpoint = config->hpoint;
  S().ledc_running[static_cast<std::size_t>(config->channel)] = true;
  S().ledc_duty[static_cast<std::size_t>(config->channel)] = config->duty;
  S().ledc_channel_timer[static_cast<std::size_t>(config->channel)] =
      static_cast<int>(config->timer_sel);
  S().ledc_inverted[static_cast<std::size_t>(config->channel)] = config->flags.output_invert != 0U;
  return ESP_OK;
}
esp_err_t ledc_set_duty(ledc_mode_t, ledc_channel_t channel, uint32_t duty) {
  FAKE_INJECT("ledc_set_duty"); // like ESP-IDF v5.5: no check against the timer's resolution
  S().ledc_duty[static_cast<std::size_t>(channel)] = duty;
  return ESP_OK;
}
esp_err_t ledc_update_duty(ledc_mode_t, ledc_channel_t channel) {
  FAKE_INJECT("ledc_update_duty");
  S().ledc_running[static_cast<std::size_t>(channel)] = true;
  return ESP_OK;
}
esp_err_t ledc_stop(ledc_mode_t, ledc_channel_t channel, uint32_t idle) {
  FAKE_INJECT("ledc_stop");
  S().ledc_running[static_cast<std::size_t>(channel)] = false;
  S().ledc_idle[static_cast<std::size_t>(channel)] = idle;
  return ESP_OK;
}

// --- ADC
// -------------------------------------------------------------------------------------------
esp_err_t adc_oneshot_io_to_channel(int io, adc_unit_t* unit, adc_channel_t* channel) {
  FAKE_INJECT("adc_oneshot_io_to_channel");
  if ((io < 1) || (io > 20)) {
    return ESP_ERR_NOT_FOUND;
  }
  *unit = (io <= 10) ? ADC_UNIT_1 : ADC_UNIT_2;
  *channel = static_cast<adc_channel_t>((io - 1) % 10);
  return ESP_OK;
}
esp_err_t adc_oneshot_new_unit(const adc_oneshot_unit_init_cfg_t* config,
                               adc_oneshot_unit_handle_t* handle) {
  FAKE_INJECT("adc_oneshot_new_unit");
  *handle = &S().adc_units[static_cast<std::size_t>(config->unit_id)];
  ++S().adc_units_alive;
  return ESP_OK;
}
esp_err_t adc_oneshot_config_channel(adc_oneshot_unit_handle_t, adc_channel_t,
                                     const adc_oneshot_chan_cfg_t* config) {
  FAKE_INJECT("adc_oneshot_config_channel");
  S().adc_atten = config->atten;
  return ESP_OK;
}
esp_err_t adc_oneshot_read(adc_oneshot_unit_handle_t, adc_channel_t, int* raw) {
  FAKE_INJECT("adc_oneshot_read");
  *raw = S().adc_raw;
  return ESP_OK;
}
esp_err_t adc_oneshot_del_unit(adc_oneshot_unit_handle_t) {
  FAKE_INJECT("adc_oneshot_del_unit");
  --S().adc_units_alive;
  return ESP_OK;
}
namespace {
esp_err_t CaliNew(adc_cali_handle_t* handle) {
  *handle = &S().calis[static_cast<std::size_t>(S().calis_alive % 32)];
  ++S().calis_alive;
  return ESP_OK;
}
} // namespace
esp_err_t adc_cali_create_scheme_curve_fitting(const adc_cali_curve_fitting_config_t*,
                                               adc_cali_handle_t* handle) {
  FAKE_INJECT("adc_cali_create_scheme_curve_fitting");
  return CaliNew(handle);
}
esp_err_t adc_cali_delete_scheme_curve_fitting(adc_cali_handle_t) {
  FAKE_INJECT("adc_cali_delete_scheme_curve_fitting");
  --S().calis_alive;
  return ESP_OK;
}
esp_err_t adc_cali_create_scheme_line_fitting(const adc_cali_line_fitting_config_t* config,
                                              adc_cali_handle_t* handle) {
  S().adc_default_vref = config->default_vref;
  FAKE_INJECT("adc_cali_create_scheme_line_fitting");
  return CaliNew(handle);
}
esp_err_t adc_cali_delete_scheme_line_fitting(adc_cali_handle_t) {
  FAKE_INJECT("adc_cali_delete_scheme_line_fitting");
  --S().calis_alive;
  return ESP_OK;
}
esp_err_t adc_cali_raw_to_voltage(adc_cali_handle_t, int raw, int* voltage) {
  FAKE_INJECT("adc_cali_raw_to_voltage");
  *voltage = (raw * 3100) / 4095;
  return ESP_OK;
}

// --- TWAI
#ifndef KB_FAKE_IDF_V6
// ------------------------------------------------------------------------------------------
esp_err_t twai_driver_install_v2(const twai_general_config_t* general,
                                 const twai_timing_config_t* timing, const twai_filter_config_t*,
                                 twai_handle_t* handle) {
  FAKE_INJECT("twai_driver_install_v2");
  *handle = &S().twai[static_cast<std::size_t>(general->controller_id)];
  S().twai_quanta = timing->quanta_resolution_hz;
  S().twai_mode = static_cast<int>(general->mode);
  S().twai_clkout_divider = general->clkout_divider;
  ++S().twai_alive;
  S().twai_state = TWAI_STATE_STOPPED;
  return ESP_OK;
}
esp_err_t twai_driver_uninstall_v2(twai_handle_t) {
  FAKE_INJECT("twai_driver_uninstall_v2");
  --S().twai_alive;
  return ESP_OK;
}
esp_err_t twai_start_v2(twai_handle_t) {
  FAKE_INJECT("twai_start_v2");
  if (S().twai_state != TWAI_STATE_STOPPED) {
    return ESP_ERR_INVALID_STATE;
  }
  S().twai_state = TWAI_STATE_RUNNING;
  return ESP_OK;
}
esp_err_t twai_stop_v2(twai_handle_t) {
  FAKE_INJECT("twai_stop_v2");
  S().twai_state = TWAI_STATE_STOPPED;
  return ESP_OK;
}
esp_err_t twai_transmit_v2(twai_handle_t, const twai_message_t* message, TickType_t) {
  FAKE_INJECT("twai_transmit_v2");
  if (S().twai_state != TWAI_STATE_RUNNING) {
    return ESP_ERR_INVALID_STATE;
  }
  S().twai_tx.push_back(*message);
  return ESP_OK;
}
esp_err_t twai_receive_v2(twai_handle_t, twai_message_t* message, TickType_t) {
  FAKE_INJECT("twai_receive_v2");
  if (S().twai_rx.empty()) {
    return ESP_ERR_TIMEOUT;
  }
  *message = S().twai_rx.front();
  S().twai_rx.pop_front();
  return ESP_OK;
}
esp_err_t twai_get_status_info_v2(twai_handle_t, twai_status_info_t* info) {
  FAKE_INJECT("twai_get_status_info_v2");
  if ((S().twai_state == TWAI_STATE_RECOVERING) && (S().twai_recovery_left > 0U)) {
    --S().twai_recovery_left;
    if (S().twai_recovery_left == 0U) {
      S().twai_state = TWAI_STATE_STOPPED;
    }
  }
  *info = twai_status_info_t{};
  info->state = S().twai_state;
  info->tx_error_counter = 7U;
  info->rx_error_counter = 3U;
  info->bus_error_count = 1U;
  return ESP_OK;
}
esp_err_t twai_initiate_recovery_v2(twai_handle_t) {
  FAKE_INJECT("twai_initiate_recovery_v2");
  if (S().twai_state != TWAI_STATE_BUS_OFF) {
    return ESP_ERR_INVALID_STATE;
  }
  S().twai_state = TWAI_STATE_RECOVERING;
  S().twai_recovery_left = S().twai_recovery_reads;
  return ESP_OK;
}
#else
esp_err_t twai_new_node_onchip(const twai_onchip_node_config_t* config, twai_node_handle_t* ret) {
  FAKE_INJECT("twai_new_node_onchip");
  twai_node_base* free_node = nullptr;
  for (twai_node_base& n : S().tnodes) {
    if (!n.exists && (free_node == nullptr)) {
      free_node = &n; // the SDK picks the hardware controller itself
    }
  }
  if (free_node == nullptr) {
    return ESP_ERR_NOT_FOUND;
  }
  if ((config->bit_timing.bitrate == 0U) || (config->tx_queue_depth == 0U)) {
    return ESP_ERR_INVALID_ARG;
  }
  *free_node = twai_node_base{};
  free_node->exists = true; // and BUS_OFF, until it is enabled
  free_node->bitrate = config->bit_timing.bitrate;
  free_node->depth = config->tx_queue_depth;
  free_node->retry_cnt = config->fail_retry_cnt;
  free_node->intr_priority = config->intr_priority;
  free_node->tx_pin = static_cast<int>(config->io_cfg.tx);
  free_node->rx_pin = static_cast<int>(config->io_cfg.rx);
  S().twai_clkout_pin = static_cast<int>(config->io_cfg.quanta_clk_out);
  S().twai_bus_off_pin = static_cast<int>(config->io_cfg.bus_off_indicator);
  free_node->self_test = config->flags.enable_self_test != 0U;
  free_node->listen_only = config->flags.enable_listen_only != 0U;
  ++S().tnodes_alive;
  *ret = free_node;
  return ESP_OK;
}
esp_err_t twai_node_register_event_callbacks(twai_node_handle_t node,
                                             const twai_event_callbacks_t* cbs, void* user_data) {
  FAKE_INJECT("twai_node_register_event_callbacks");
  if (node->state != TWAI_ERROR_BUS_OFF) {
    return ESP_ERR_INVALID_STATE; // "must when node stopped"
  }
  node->cbs = *cbs;
  node->user_ctx = user_data;
  return ESP_OK;
}
esp_err_t twai_node_enable(twai_node_handle_t node) {
  FAKE_INJECT("twai_node_enable");
  if (node->state != TWAI_ERROR_BUS_OFF) {
    return ESP_ERR_INVALID_STATE; // already enabled
  }
  // A bus-off node is accepted too: it restarts at once, error counters cleared, with no
  // recovery sequence.
  node->state = TWAI_ERROR_ACTIVE;
  node->tec = 0U;
  node->rec = 0U;
  return ESP_OK;
}
esp_err_t twai_node_disable(twai_node_handle_t node) {
  FAKE_INJECT("twai_node_disable");
  if (node->state == TWAI_ERROR_BUS_OFF) {
    return ESP_ERR_INVALID_STATE; // "node already disabled": a bus-off node is refused too
  }
  node->state = TWAI_ERROR_BUS_OFF; // no callback: the SDK stores it silently
  return ESP_OK;
}
esp_err_t twai_node_delete(twai_node_handle_t node) {
  FAKE_INJECT("twai_node_delete");
  if (node->state != TWAI_ERROR_BUS_OFF) {
    return ESP_ERR_INVALID_STATE; // "must when node stopped"
  }
  *node = twai_node_base{};
  --S().tnodes_alive;
  return ESP_OK;
}
esp_err_t twai_node_recover(twai_node_handle_t node) {
  FAKE_INJECT("twai_node_recover");
  if (node->state != TWAI_ERROR_BUS_OFF) {
    return ESP_ERR_INVALID_STATE;
  }
  node->recovery_left = S().tnode_recovery_reads;
  node->bus_err = 0U;
  return ESP_OK;
}
esp_err_t twai_node_get_info(twai_node_handle_t node, twai_node_status_t* status,
                             twai_node_record_t* record) {
  FAKE_INJECT("twai_node_get_info");
  if ((node->recovery_left > 0U) && (node->state == TWAI_ERROR_BUS_OFF)) {
    --node->recovery_left;
    if (node->recovery_left == 0U) {
      fake::SetState(*node, TWAI_ERROR_ACTIVE); // a recovered node is on the bus again
    }
  }
  if (status != nullptr) {
    *status = twai_node_status_t{};
    status->state = node->state;
    status->tx_error_count = node->tec;
    status->rx_error_count = node->rec;
    const std::size_t queued = node->in_flight.empty() ? 0U : (node->in_flight.size() - 1U);
    status->tx_queue_remaining = node->depth - static_cast<uint32_t>(queued);
  }
  if (record != nullptr) {
    record->bus_err_num = node->bus_err;
  }
  return ESP_OK;
}
esp_err_t twai_node_transmit(twai_node_handle_t node, const twai_frame_t* frame, int timeout) {
  FAKE_INJECT("twai_node_transmit");
  S().tnode_last_tx_timeout = timeout;
  if (node->listen_only) {
    return ESP_ERR_NOT_SUPPORTED;
  }
  if (node->state == TWAI_ERROR_BUS_OFF) {
    return ESP_ERR_INVALID_STATE;
  }
  if (node->in_flight.size() >= (static_cast<std::size_t>(node->depth) + 1U)) {
    return ESP_ERR_TIMEOUT; // the SDK's queue and its one hardware slot are full
  }
  S().tnode_sent.push_back(fake::Snapshot(*frame));
  node->in_flight.push_back(frame);
  if (node->in_flight.size() == 1U) {
    fake::StartFront(*node); // the hardware was idle
  }
  return ESP_OK;
}
esp_err_t twai_node_transmit_wait_all_done(twai_node_handle_t node, int) {
  FAKE_INJECT("twai_node_transmit_wait_all_done");
  if (node->state == TWAI_ERROR_BUS_OFF) {
    return ESP_ERR_INVALID_STATE;
  }
  // The fake does not let time pass: frames still held are not done, unless a test sets the late
  // idle bit (the SDK sets it through the timer task, so a stale one can say "idle" too early).
  return (node->in_flight.empty() || S().tnode_late_idle) ? ESP_OK : ESP_ERR_TIMEOUT;
}
esp_err_t twai_node_receive_from_isr(twai_node_handle_t node, twai_frame_t* rx_frame) {
  FAKE_INJECT("twai_node_receive_from_isr");
  rx_frame->header = node->rx_current.header;
  const std::vector<uint8_t>& data = S().tnode_rx_data;
  for (std::size_t i = 0U; (i < data.size()) && (i < rx_frame->buffer_len); ++i) {
    rx_frame->buffer[i] = data[i];
  }
  return ESP_OK;
}
#endif

// --- ADC continuous
// ---------------------------------------------------------------------------------
esp_err_t adc_continuous_new_handle(const adc_continuous_handle_cfg_t* config,
                                    adc_continuous_handle_t* handle) {
  FAKE_INJECT("adc_continuous_new_handle");
  if ((config->conv_frame_size % SOC_ADC_DIGI_DATA_BYTES_PER_CONV) != 0U) {
    return ESP_ERR_INVALID_ARG;
  }
  S().adc_stream_cfg = *config;
  S().adc_stream_alive = true;
  S().adc_stream_pool = 0U;
  *handle = &S().adc_stream;
  return ESP_OK;
}
esp_err_t adc_continuous_config(adc_continuous_handle_t, const adc_continuous_config_t* config) {
  FAKE_INJECT("adc_continuous_config");
  S().adc_stream_config = *config;
  S().adc_stream_pattern.assign(config->adc_pattern, config->adc_pattern + config->pattern_num);
  S().adc_stream_config.adc_pattern = nullptr;
  return ESP_OK;
}
esp_err_t adc_continuous_register_event_callbacks(adc_continuous_handle_t,
                                                  const adc_continuous_evt_cbs_t* cbs,
                                                  void* user_data) {
  FAKE_INJECT("adc_continuous_register_event_callbacks");
  S().adc_stream_cbs = *cbs;
  S().adc_stream_user = user_data;
  return ESP_OK;
}
esp_err_t adc_continuous_start(adc_continuous_handle_t handle) {
  FAKE_INJECT("adc_continuous_start");
  if ((handle == nullptr) || S().adc_stream_running) {
    return ESP_ERR_INVALID_STATE;
  }
  S().adc_stream_running = true;
  return ESP_OK;
}
esp_err_t adc_continuous_stop(adc_continuous_handle_t handle) {
  FAKE_INJECT("adc_continuous_stop");
  if ((handle == nullptr) || !S().adc_stream_running) {
    return ESP_ERR_INVALID_STATE;
  }
  S().adc_stream_running = false;
  return ESP_OK;
}
esp_err_t adc_continuous_deinit(adc_continuous_handle_t handle) {
  FAKE_INJECT("adc_continuous_deinit");
  if ((handle == nullptr) || S().adc_stream_running) {
    return ESP_ERR_INVALID_STATE;
  }
  S().adc_stream_alive = false;
  S().adc_stream_cbs = adc_continuous_evt_cbs_t{};
  return ESP_OK;
}
esp_err_t adc_continuous_read(adc_continuous_handle_t handle, uint8_t* buf, uint32_t length_max,
                              uint32_t* out_length, uint32_t timeout_ms) {
  FAKE_INJECT("adc_continuous_read");
  ++S().adc_stream_reads;
  if ((handle == nullptr) || !S().adc_stream_running) {
    return ESP_ERR_INVALID_STATE;
  }
  if (timeout_ms != 0U) {
    return ESP_ERR_INVALID_ARG; // the port never waits here (the fake refuses a timeout)
  }
  *out_length = 0U;
  if (S().adc_stream_pool == 0U) {
    return ESP_ERR_TIMEOUT;
  }
  const uint32_t frame = S().adc_stream_cfg.conv_frame_size;
  const uint32_t n = std::min(frame, length_max);
  std::fill(buf, buf + n, uint8_t{0U});
  *out_length = n;
  --S().adc_stream_pool;
  return ESP_OK;
}

// --- system
// ----------------------------------------------------------------------------------------
esp_reset_reason_t esp_reset_reason(void) {
  ++S().calls["esp_reset_reason"];
  return S().reset_reason;
}
void esp_restart(void) {
  ++S().calls["esp_restart"];
}
esp_err_t esp_task_wdt_init(const esp_task_wdt_config_t* config) {
  FAKE_INJECT("esp_task_wdt_init");
  if (S().twdt_init) {
    return ESP_ERR_INVALID_STATE;
  }
  S().twdt_init = true;
  S().twdt_config = *config;
  return ESP_OK;
}
esp_err_t esp_task_wdt_reconfigure(const esp_task_wdt_config_t* config) {
  FAKE_INJECT("esp_task_wdt_reconfigure");
  if (!S().twdt_init) {
    return ESP_ERR_INVALID_STATE;
  }
  if (config->timeout_ms == 0U) {
    return ESP_ERR_INVALID_ARG;
  }
  S().twdt_config = *config;
  return ESP_OK;
}
esp_err_t esp_task_wdt_add(TaskHandle_t) {
  FAKE_INJECT("esp_task_wdt_add");
  if (!S().twdt_init) {
    return ESP_ERR_INVALID_STATE;
  }
  bool& subscribed = S().twdt_tasks[static_cast<std::size_t>(S().current_task)];
  if (subscribed) {
    return ESP_ERR_INVALID_ARG; // ESP-IDF: the task is subscribed already
  }
  subscribed = true;
  return ESP_OK;
}
esp_err_t esp_task_wdt_status(TaskHandle_t) {
  FAKE_INJECT("esp_task_wdt_status");
  if (!S().twdt_init) {
    return ESP_ERR_INVALID_STATE;
  }
  return S().twdt_tasks[static_cast<std::size_t>(S().current_task)] ? ESP_OK : ESP_ERR_NOT_FOUND;
}
esp_err_t esp_task_wdt_reset(void) {
  FAKE_INJECT("esp_task_wdt_reset");
  if (!S().twdt_init) {
    return ESP_ERR_INVALID_STATE;
  }
  return S().twdt_tasks[static_cast<std::size_t>(S().current_task)] ? ESP_OK : ESP_ERR_NOT_FOUND;
}
esp_err_t temperature_sensor_install(const temperature_sensor_config_t* config,
                                     temperature_sensor_handle_t* handle) {
  FAKE_INJECT("temperature_sensor_install");
  if ((config->range_min != 20) || (config->range_max != 100)) {
    return ESP_ERR_INVALID_ARG; // only the ranges the chip offers (here: 20 to 100)
  }
  if (S().tsens_installed) {
    return ESP_ERR_INVALID_STATE;
  }
  S().tsens_installed = true;
  S().tsens_min = config->range_min;
  S().tsens_max = config->range_max;
  *handle = reinterpret_cast<temperature_sensor_handle_t>(&S());
  return ESP_OK;
}
esp_err_t temperature_sensor_uninstall(temperature_sensor_handle_t) {
  FAKE_INJECT("temperature_sensor_uninstall");
  S().tsens_installed = false;
  return ESP_OK;
}
esp_err_t temperature_sensor_enable(temperature_sensor_handle_t) {
  FAKE_INJECT("temperature_sensor_enable");
  S().tsens_enabled = true;
  return ESP_OK;
}
esp_err_t temperature_sensor_get_celsius(temperature_sensor_handle_t, float* out) {
  FAKE_INJECT("temperature_sensor_get_celsius");
  if (!S().tsens_enabled) {
    return ESP_ERR_INVALID_STATE;
  }
  *out = S().die_celsius;
  return ESP_OK;
}

// --- NVS (nvs.h): the blob calls, over the model of nvs_storage.cpp
// ---------------------------------------

esp_err_t nvs_open_from_partition(const char* part_name, const char* namespace_name,
                                  nvs_open_mode_t open_mode, nvs_handle_t* out_handle) {
  FAKE_INJECT("nvs_open_from_partition");
  State& s = S();
  esp_err_t err = NvsReady();
  if (err != ESP_OK) {
    return err;
  }
  if (s.nvs_partitions.count(part_name) == 0U) {
    return ESP_ERR_NVS_PART_NOT_FOUND;
  }
  if ((std::strlen(namespace_name) == 0U) ||
      (std::strlen(namespace_name) >= NVS_NS_NAME_MAX_SIZE)) {
    return ESP_ERR_NVS_INVALID_NAME;
  }
  const std::string space = std::string{part_name} + "/" + namespace_name;
  if (s.nvs_spaces.count(space) == 0U) {
    if (open_mode == NVS_READONLY) {
      return ESP_ERR_NVS_NOT_FOUND;
    }
    if (!NvsTransition()) { // the namespace entry is a flash write
      return ESP_FAIL;
    }
    s.nvs_spaces.insert(space);
  }
  for (std::size_t i = 0U; i < s.nvs_handles.size(); ++i) {
    if (!s.nvs_handles[i].open) {
      s.nvs_handles[i] =
          State::NvsHandleRecord{true, open_mode == NVS_READWRITE, part_name, namespace_name};
      *out_handle = static_cast<nvs_handle_t>(i + 1U);
      return ESP_OK;
    }
  }
  return ESP_ERR_NVS_NOT_ENOUGH_SPACE;
}

esp_err_t nvs_set_blob(nvs_handle_t handle, const char* key, const void* value, size_t length) {
  FAKE_INJECT("nvs_set_blob");
  State& s = S();
  esp_err_t err = NvsReady();
  const State::NvsHandleRecord* h = NvsHandleOf(handle);
  if (err != ESP_OK) {
    return err;
  }
  if (h == nullptr) {
    return ESP_ERR_NVS_INVALID_HANDLE;
  }
  if (!h->write) {
    return ESP_ERR_NVS_READ_ONLY;
  }
  if ((std::strlen(key) == 0U) || (std::strlen(key) >= NVS_KEY_NAME_MAX_SIZE)) {
    return ESP_ERR_NVS_KEY_TOO_LONG;
  }
  const auto* bytes = static_cast<const uint8_t*>(value);
  const std::vector<uint8_t> data(bytes, bytes + length);
  const auto old = s.nvs_blobs.find(NvsPath(*h, key));
  if ((old != s.nvs_blobs.end()) && old->second.is_u8) {
    return ESP_ERR_NVS_TYPE_MISMATCH; // the key holds another type
  }
  if ((old != s.nvs_blobs.end()) && !old->second.damaged && !old->second.chunk_gone &&
      (old->second.data == data)) {
    return ESP_OK; // NVS writes nothing for an unchanged value
  }
  if ((NvsUsedBytes() + length) > s.nvs_capacity) {
    return ESP_ERR_NVS_NOT_ENOUGH_SPACE; // the old version stays
  }
  if (!NvsTransition()) { // the new chunks: not current yet
    return ESP_FAIL;
  }
  if (!NvsTransition()) { // the index item: the new version becomes current
    return ESP_FAIL;
  }
  State::NvsBlob& blob = s.nvs_blobs[NvsPath(*h, key)];
  blob.data = data;
  blob.damaged = false;
  blob.chunk_gone = false;
  blob.is_u8 = false;
  if (s.nvs_flip_next && !blob.data.empty()) {
    s.nvs_flip_next = false;
    blob.data[0] = static_cast<uint8_t>(~blob.data[0]);
  }
  if (!NvsTransition()) { // removal of the old version
    return ESP_FAIL;
  }
  return ESP_OK;
}

esp_err_t nvs_get_blob(nvs_handle_t handle, const char* key, void* out_value, size_t* length) {
  FAKE_INJECT("nvs_get_blob");
  State& s = S();
  esp_err_t err = NvsReady();
  const State::NvsHandleRecord* h = NvsHandleOf(handle);
  if (err != ESP_OK) {
    return err;
  }
  if (h == nullptr) {
    return ESP_ERR_NVS_INVALID_HANDLE;
  }
  const std::string path = NvsPath(*h, key);
  const auto it = s.nvs_blobs.find(path);
  if (it == s.nvs_blobs.end()) {
    return ESP_ERR_NVS_NOT_FOUND;
  }
  if (it->second.is_u8) {
    return ESP_ERR_NVS_TYPE_MISMATCH;
  }
  const std::size_t size = it->second.data.size();
  if (out_value == nullptr) {
    *length = size; // a size query reads the index item only, so it cannot see damage
    return ESP_OK;
  }
  if (*length < size) {
    *length = size;
    return ESP_ERR_NVS_INVALID_LENGTH;
  }
  if (it->second.chunk_gone) {
    // Storage::readMultiPageBlob: the chunk is missing, the whole blob is erased, and the length
    // check (offset != dataSize) answers ESP_FAIL (an assert with CONFIG_NVS_ASSERT_ERROR_CHECK=y).
    s.nvs_blobs.erase(it);
    return ESP_FAIL;
  }
  if (it->second.damaged) {
    // Page::readVariableLengthItemData: the check fails, the chunk is erased and NOT_FOUND comes
    // back; the index item stays until the next read (or the next start) removes it.
    it->second.chunk_gone = true;
    return ESP_ERR_NVS_NOT_FOUND;
  }
  if (s.nvs_short_next && (size != 0U)) {
    s.nvs_short_next = false; // a read that says OK with fewer bytes than the record has
    std::memcpy(out_value, it->second.data.data(), size - 1U);
    *length = size - 1U;
    return ESP_OK;
  }
  if (size != 0U) {
    std::memcpy(out_value, it->second.data.data(), size);
  }
  *length = size;
  return ESP_OK;
}

esp_err_t nvs_set_u8(nvs_handle_t handle, const char* key, uint8_t value) {
  FAKE_INJECT("nvs_set_u8");
  State& s = S();
  esp_err_t err = NvsReady();
  const State::NvsHandleRecord* h = NvsHandleOf(handle);
  if (err != ESP_OK) {
    return err;
  }
  if (h == nullptr) {
    return ESP_ERR_NVS_INVALID_HANDLE;
  }
  if (!h->write) {
    return ESP_ERR_NVS_READ_ONLY;
  }
  if ((std::strlen(key) == 0U) || (std::strlen(key) >= NVS_KEY_NAME_MAX_SIZE)) {
    return ESP_ERR_NVS_KEY_TOO_LONG;
  }
  const auto old = s.nvs_blobs.find(NvsPath(*h, key));
  if ((old != s.nvs_blobs.end()) && !old->second.is_u8) {
    return ESP_ERR_NVS_TYPE_MISMATCH;
  }
  if ((old != s.nvs_blobs.end()) && (old->second.data.front() == value)) {
    return ESP_OK; // NVS writes nothing for an unchanged value
  }
  if ((NvsUsedBytes() + kNvsEntryBytes) > s.nvs_capacity) {
    return ESP_ERR_NVS_NOT_ENOUGH_SPACE;
  }
  if (!NvsTransition()) { // one new entry (a changed value would add the removal of the old)
    return ESP_FAIL;
  }
  State::NvsBlob& entry = s.nvs_blobs[NvsPath(*h, key)];
  entry.data.assign(1U, value);
  entry.damaged = false;
  entry.is_u8 = true;
  return ESP_OK;
}

esp_err_t nvs_get_u8(nvs_handle_t handle, const char* key, uint8_t* out_value) {
  FAKE_INJECT("nvs_get_u8");
  State& s = S();
  const esp_err_t err = NvsReady();
  const State::NvsHandleRecord* h = NvsHandleOf(handle);
  if (err != ESP_OK) {
    return err;
  }
  if (h == nullptr) {
    return ESP_ERR_NVS_INVALID_HANDLE;
  }
  const auto it = s.nvs_blobs.find(NvsPath(*h, key));
  if (it == s.nvs_blobs.end()) {
    return ESP_ERR_NVS_NOT_FOUND;
  }
  if (!it->second.is_u8) {
    return ESP_ERR_NVS_TYPE_MISMATCH;
  }
  *out_value = it->second.data.front();
  return ESP_OK;
}

esp_err_t nvs_erase_key(nvs_handle_t handle, const char* key) {
  FAKE_INJECT("nvs_erase_key");
  State& s = S();
  esp_err_t err = NvsReady();
  const State::NvsHandleRecord* h = NvsHandleOf(handle);
  if (err != ESP_OK) {
    return err;
  }
  if (h == nullptr) {
    return ESP_ERR_NVS_INVALID_HANDLE;
  }
  if (!h->write) {
    return ESP_ERR_NVS_READ_ONLY;
  }
  const auto it = s.nvs_blobs.find(NvsPath(*h, key));
  if (it == s.nvs_blobs.end()) {
    return ESP_ERR_NVS_NOT_FOUND;
  }
  const bool is_u8 = it->second.is_u8;
  if (!NvsTransition()) { // the index item (or the u8 entry) is marked erased: it is gone
    return ESP_FAIL;
  }
  s.nvs_blobs.erase(it);
  if (!is_u8 && !NvsTransition()) { // the chunks are erased
    return ESP_FAIL;
  }
  return ESP_OK;
}

esp_err_t nvs_commit(nvs_handle_t handle) {
  FAKE_INJECT("nvs_commit");
  const esp_err_t err = NvsReady();
  if (err != ESP_OK) {
    return err;
  }
  // NVSHandleSimple::commit() of v5.5 does no flash work: every write is in flash when it returns.
  return (NvsHandleOf(handle) != nullptr) ? ESP_OK : ESP_ERR_NVS_INVALID_HANDLE;
}

void nvs_close(nvs_handle_t handle) {
  ++S().calls["nvs_close"];
  State::NvsHandleRecord* h = NvsHandleOf(handle);
  if (h != nullptr) {
    *h = State::NvsHandleRecord{};
  }
}

// --- time, log
// -------------------------------------------------------------------------------------
int64_t esp_timer_get_time(void) {
  const uint64_t now = S().now;
  S().now += S().step;
  return static_cast<int64_t>(now);
}
void esp_rom_delay_us(uint32_t us) {
  esp_err_t err = ESP_OK;
  static_cast<void>(Injected("esp_rom_delay_us", err));
  S().now += us;
}
uint32_t esp_log_timestamp(void) {
  return static_cast<uint32_t>(S().now / 1000U);
}
void esp_log_write(esp_log_level_t level, const char*, const char* format, ...) {
  std::array<char, 512> line{};
  va_list args;
  va_start(args, format);
  static_cast<void>(std::vsnprintf(line.data(), line.size(), format, args));
  va_end(args);
  S().log = line.data();
  S().log_level = level;
  ++S().calls["esp_log_write"];
}

} // extern "C"
