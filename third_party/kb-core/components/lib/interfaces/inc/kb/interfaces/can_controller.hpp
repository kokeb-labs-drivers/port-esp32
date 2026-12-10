// clang-format off
// (the tables of this note are Markdown for the documentation site; clang-format would reflow them)
/**
 * @file can_controller.hpp
 * @brief The `CanController` contract: a CAN controller run by a protocol stack (the CANopen device
 * of ADR-0038), with acceptance filters, bus state and error counters, a bus-off policy, a
 * non-blocking send and receive delivery into a caller-owned sink from the interrupt (ADR-0042);
 * the sink vocabulary (`CanRxFrame`, `CanRxSink`, `CanRxSinkRef`, `CanRxRing`).
 *
 * | Member | Meaning |
 * | --- | --- |
 * | `Configure(config, filters, sink)` | Bit rate, mode, bus-off policy, filters and the receive sink, while stopped |
 * | `Start()` | Joins the bus (error active) |
 * | `Stop()` | Leaves the bus; frames still queued are dropped |
 * | `TrySend(frame)` | Queues `frame` in a free transmit slot or refuses at once; never waits |
 * | `TxFree() const` | Transmit slots free now |
 * | `BusStatus() const` | Bus state, error counters, receive losses and bus-off count |
 * | `StartRecovery()` | Starts the bus-off recovery; never waits |
 *
 * The exact signatures are the `CanController` concept below; every member is `noexcept` and
 * returns `kb::Status` except `TxFree` (`uint32_t`) and `BusStatus` (`CanControllerStatus`).
 *
 * | Result | Member | Meaning |
 * | --- | --- | --- |
 * | `Ok` | Configure | kept, controller stopped |
 * | `Ok` | Start, Stop | on (or off) the bus; also when it already was |
 * | `Ok` | TrySend | queued |
 * | `Ok` | StartRecovery | recovery started, or nothing to recover |
 * | `Busy` | Configure | the controller is not stopped |
 * | `InvalidArgument` | Configure | bit rate outside 1 to 1 000 000 or not made by the clock; no filter; a filter wider than its identifier; a mode or bus-off policy that is not an enumerator |
 * | `InvalidArgument` | TrySend | an invalid frame |
 * | `OutOfRange` | Configure | more than `kCanMaxFilters` filters |
 * | `Unsupported` | Configure | a mode the controller does not have |
 * | `Unsupported` | TrySend | sending in `ListenOnly` |
 * | `NotReady` | Start | not configured |
 * | `NotReady` | TrySend | not on the bus (stopped, unconfigured) |
 * | `NotReady` | StartRecovery | stopped |
 * | `Full` | TrySend | no free transmit slot; nothing queued |
 * | `BusError` | TrySend | bus-off or recovering |
 * | any other | any member | the hardware failed (vendor code in the port's own record) |
 *
 * The promises every port keeps:
 *
 * 1. **Receive goes to the sink, from the interrupt.** Every received frame that matches a filter
 *    is pushed into the sink, in arrival order, with the time it was received (a hardware stamp
 *    converted to the port's monotonic clock, or the clock read in the interrupt). A port may
 *    deliver more than the filters ask (a controller with one acceptance mask widens the list);
 *    the consumer checks identifiers again. A frame the sink refuses, and a frame the hardware
 *    lost, is counted in `CanControllerStatus::rx_lost`, never silent. The sink is never called
 *    after Stop() returns.
 * 2. **Send never waits.** Frames queued by TrySend leave in the order queued. A frame queued when
 *    the controller goes bus-off or is stopped may be lost.
 * 3. **Bus-off follows the policy.** `Automatic`: the controller starts the recovery (128 x 11
 *    recessive bits) itself and comes back error active. `Manual`: it stays bus-off until
 *    StartRecovery(). Each entry into bus-off is counted.
 * 4. **One owner context** calls every member (ADR-0038 point 4); no member is called from an
 *    interrupt. The sink's Push() is the only code the port runs in its interrupt.
 * 5. **The filters are read during Configure() only.** The `filters` span need not outlive the
 *    call: the port programs the hardware filters or copies them before it returns, and keeps no
 *    pointer into the span. (The sink is different: it is referenced until the next Configure()
 *    or the end of the controller's life, so it must outlive both.)
 * 6. **`rx_lost` is safe to read while the interrupt counts.** The interrupt is the only writer of
 *    the loss counter; BusStatus() runs in the owner context and may run at any instant relative
 *    to the interrupt, so the port keeps the counter in an atomic (or reads it with a single
 *    32-bit load) and BusStatus() gives a value the counter held at some instant, never a torn
 *    one. The other fields are read the same way or from the controller's registers.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The kb-core authors
 */
// clang-format on
#ifndef KB_INTERFACES_CAN_CONTROLLER_HPP
#define KB_INTERFACES_CAN_CONTROLLER_HPP

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

#include "kb/interfaces/types.hpp"
#include "kb/utils/ring_buffer.hpp"
#include "kb/utils/status.hpp"
#include "kb/utils/time.hpp"
#include "kb/utils/type_erasure.hpp"

namespace kb::iface {

/** @brief The state of a controller on the bus (ISO 11898-1 fault confinement). */
enum class CanBusState : uint8_t {
  Stopped = 0,      ///< Not on the bus (unconfigured, configured, or stopped).
  ErrorActive = 1,  ///< On the bus, both error counters below 96.
  ErrorWarning = 2, ///< On the bus, an error counter at 96 or above (still error active).
  ErrorPassive = 3, ///< On the bus, an error counter at 128 or above.
  BusOff = 4,       ///< Off the bus: the transmit error counter passed 255.
  Recovering = 5,   ///< Bus-off recovery running: waiting for 128 x 11 recessive bits.
};

/** @brief How a controller takes part in the bus. */
enum class CanMode : uint8_t {
  Normal = 0,     ///< Sends, receives and acknowledges.
  ListenOnly = 1, ///< Receives only; never drives the bus (no acknowledge, no error frame).
  Loopback = 2,   ///< Self test: frames sent are received, the bus is not driven.
};

/** @brief What a controller does after bus-off. */
enum class CanBusOffPolicy : uint8_t {
  Automatic = 0, ///< Starts the recovery itself.
  Manual = 1,    ///< Stays bus-off until StartRecovery().
};

/** @brief The settings Configure() takes besides the filters and the sink. */
struct CanControllerConfig {
  uint32_t bitrate{500000U};                           ///< Nominal bits per second.
  CanMode mode{CanMode::Normal};                       ///< Mode.
  CanBusOffPolicy bus_off{CanBusOffPolicy::Automatic}; ///< Bus-off policy.
};

/** @brief The largest classic CAN bit rate. */
inline constexpr uint32_t kCanMaxBitrate = 1000000U;

/** @brief The most filters Configure() takes. */
inline constexpr std::size_t kCanMaxFilters = 32U;

/**
 * @brief One acceptance filter: a frame matches when its identifier width equals `extended` and
 * every identifier bit set in `mask` equals that bit of `id`. A zero mask matches every frame of
 * that width.
 */
struct CanFilter {
  uint32_t id{0U};      ///< Identifier bits to compare.
  uint32_t mask{0U};    ///< Which bits are compared.
  bool extended{false}; ///< Matches 29-bit identifiers; else 11-bit.
};

/** @brief The state, counters and losses of a controller. */
struct CanControllerStatus {
  CanBusState state{CanBusState::Stopped}; ///< Bus state.
  uint16_t tx_errors{0U};                  ///< Transmit error counter (TEC).
  uint16_t rx_errors{0U};                  ///< Receive error counter (REC).
  uint32_t rx_lost{0U}; ///< Frames lost since Configure(): hardware overrun or sink full; counted
                        ///< in the interrupt, read by the owner (file note, promise 6).
  uint32_t bus_off_count{0U}; ///< Entries into bus-off since Configure().
};

/** @brief A received frame and when it was received. */
struct CanRxFrame {
  CanFrame frame{}; ///< The frame.
  kb::Instant at{}; ///< Reception time on the port's monotonic clock.
};

/** @brief The largest identifier of an 11-bit (`extended` false) or 29-bit identifier. */
[[nodiscard]] constexpr uint32_t CanIdLimit(bool extended) noexcept {
  return extended ? 0x1FFFFFFFU : 0x7FFU;
}

/** @brief True when classic CAN can carry `frame` (dlc up to 8, identifier within its width). */
[[nodiscard]] constexpr bool IsValidCanFrame(const CanFrame& frame) noexcept {
  return (frame.dlc <= kCanMaxDlc) && (frame.id <= CanIdLimit(frame.extended));
}

/** @brief True when `filter`'s identifier and mask fit its identifier width. */
[[nodiscard]] constexpr bool CanFilterValid(const CanFilter& filter) noexcept {
  const uint32_t limit = CanIdLimit(filter.extended);
  return (filter.id <= limit) && (filter.mask <= limit);
}

/** @brief True when `frame` matches `filter`. */
[[nodiscard]] constexpr bool CanFilterMatches(const CanFilter& filter,
                                              const CanFrame& frame) noexcept {
  return (frame.extended == filter.extended) && (((frame.id ^ filter.id) & filter.mask) == 0U);
}

/** @brief True when `frame` matches any of `filters`. */
[[nodiscard]] constexpr bool CanFiltersMatch(std::span<const CanFilter> filters,
                                             const CanFrame& frame) noexcept {
  bool any = false;
  for (const CanFilter& filter : filters) {
    any = any || CanFilterMatches(filter, frame);
  }
  return any;
}

/**
 * @brief What Configure() answers for `config` and `filters` before any hardware limit: `Ok`,
 * `InvalidArgument` or `OutOfRange` (the table of the file note). A port calls it first. A `mode`
 * or `bus_off` value that is not an enumerator (a corrupt or uninitialised configuration) is
 * `InvalidArgument`.
 */
[[nodiscard]] constexpr kb::Status CanConfigCheck(const CanControllerConfig& config,
                                                  std::span<const CanFilter> filters) noexcept {
  kb::Status status = kb::Status::Ok;
  const bool enums_ok =
      (static_cast<uint8_t>(config.mode) <= static_cast<uint8_t>(CanMode::Loopback)) &&
      (static_cast<uint8_t>(config.bus_off) <= static_cast<uint8_t>(CanBusOffPolicy::Manual));
  if ((config.bitrate == 0U) || (config.bitrate > kCanMaxBitrate) || filters.empty() || !enums_ok) {
    status = kb::Status::InvalidArgument;
  } else if (filters.size() > kCanMaxFilters) {
    status = kb::Status::OutOfRange;
  } else {
    for (const CanFilter& filter : filters) {
      if (!CanFilterValid(filter)) {
        status = kb::Status::InvalidArgument;
      }
    }
  }
  return status;
}

/** @brief Where a controller's interrupt puts received frames; Push() never blocks. */
template <typename S>
concept CanRxSink = requires(S& sink, const CanRxFrame& frame) {
  { sink.Push(frame) } noexcept -> std::same_as<bool>;
};

/** @brief The function table behind a CanRxSinkRef. */
struct CanRxSinkOps {
  bool (*push)(void* self, const CanRxFrame& frame) noexcept; ///< Push.
};

namespace detail {
/// The CanRxSinkOps of an implementation type T.
template <CanRxSink T>
inline constexpr CanRxSinkOps kCanRxSinkOps{
    .push =
        [](void* self, const CanRxFrame& frame) noexcept {
          return kb::detail::ContextAs<T>(self).Push(frame);
        },
};
} // namespace detail

/**
 * @brief A non-owning reference to any CanRxSink (a context pointer and a constant function table;
 * DEV-KBC-004). The sink must outlive the controller's configuration that holds it (the filters
 * given with it need not; see the file note).
 */
class CanRxSinkRef {
public:
  /** @brief Refers to `sink`. */
  template <CanRxSink T>
    requires(!std::same_as<std::remove_cvref_t<T>, CanRxSinkRef>)
  constexpr explicit CanRxSinkRef(T& sink) noexcept
      : self_(&sink), ops_(&detail::kCanRxSinkOps<T>) {
    static_assert(CanRxSink<T>, "the table and the context are made for the same type");
  }
  /** @brief CanRxSink::Push. */
  [[nodiscard]] bool Push(const CanRxFrame& frame) noexcept {
    return ops_->push(self_, frame);
  }
  /** @brief The referenced sink. */
  [[nodiscard]] const void* Context() const noexcept {
    return self_;
  }

private:
  void* self_;
  const CanRxSinkOps* ops_;
};

static_assert(CanRxSink<CanRxSinkRef>, "CanRxSinkRef satisfies the contract it erases");

/**
 * @brief A caller-owned CanRxSink: a wait-free single-producer, single-consumer ring of N received
 * frames (N a power of two). The controller's interrupt pushes; one owner context pops. A full ring
 * refuses the frame, and the controller counts it.
 */
template <std::size_t N>
class CanRxRing {
public:
  /** @brief Producer (the interrupt): queues `frame`; false when full. */
  [[nodiscard]] bool Push(const CanRxFrame& frame) noexcept {
    return ring_.TryPush(frame);
  }
  /** @brief Consumer (the owner context): takes the oldest frame; false when empty. */
  [[nodiscard]] bool Pop(CanRxFrame& out) noexcept {
    return ring_.TryPop(out);
  }
  /** @brief Frames waiting (exact in the producer or the consumer). */
  [[nodiscard]] std::size_t Size() const noexcept {
    return ring_.Size();
  }
  /** @brief N. */
  [[nodiscard]] static constexpr std::size_t Capacity() noexcept {
    return N;
  }

private:
  kb::utils::SpscRing<CanRxFrame, N> ring_{};
};

/** @brief A CAN controller run by a protocol stack (see the file note). */
template <typename C>
concept CanController =
    requires(C& can, const C& ccan, const CanControllerConfig& config,
             std::span<const CanFilter> filters, CanRxSinkRef sink, const CanFrame& frame) {
      { can.Configure(config, filters, sink) } noexcept -> std::same_as<kb::Status>;
      { can.Start() } noexcept -> std::same_as<kb::Status>;
      { can.Stop() } noexcept -> std::same_as<kb::Status>;
      { can.TrySend(frame) } noexcept -> std::same_as<kb::Status>;
      { ccan.TxFree() } noexcept -> std::same_as<uint32_t>;
      { ccan.BusStatus() } noexcept -> std::same_as<CanControllerStatus>;
      { can.StartRecovery() } noexcept -> std::same_as<kb::Status>;
    };

} // namespace kb::iface

#endif // KB_INTERFACES_CAN_CONTROLLER_HPP
