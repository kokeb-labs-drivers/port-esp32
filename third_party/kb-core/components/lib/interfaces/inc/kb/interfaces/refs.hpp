/**
 * @file refs.hpp
 * @brief The type-erased `*Ref` values of every kb::iface contract (ADR-0006 rule 5), in one
 * header.
 *
 * A `*Ref` is a non-owning value: a context pointer and a pointer to a constant table of function
 * pointers, made from any type that satisfies the contract and itself `static_assert`ed against it.
 * It is how a HAL chooses an implementation at run time without a virtual function or a heap.
 *
 * Each table entry converts the `void*` context back to the type the table was built for with
 * kb::detail::ContextAs (kb/utils/type_erasure.hpp), kb-core's one recorded library deviation,
 * DEV-KBC-004 (MISRA C++:2023 Rule 8.2.6). The context and the table are set together by one
 * constructor template constrained by the concept, and each constructor `static_assert`s that the
 * table it takes was generated for the same type, so a context can only reach the functions of its
 * own type.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The kb-core authors
 */
#ifndef KB_INTERFACES_REFS_HPP
#define KB_INTERFACES_REFS_HPP

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>

#include "kb/interfaces/adc.hpp"
#include "kb/interfaces/blob_store.hpp"
#include "kb/interfaces/can.hpp"
#include "kb/interfaces/can_controller.hpp"
#include "kb/interfaces/gpio.hpp"
#include "kb/interfaces/i2c.hpp"
#include "kb/interfaces/log.hpp"
#include "kb/interfaces/pwm.hpp"
#include "kb/interfaces/spi.hpp"
#include "kb/interfaces/time.hpp"
#include "kb/interfaces/types.hpp"
#include "kb/interfaces/uart.hpp"
#include "kb/interfaces/watchdog.hpp"
#include "kb/utils/reset_reason.hpp"
#include "kb/utils/result.hpp"
#include "kb/utils/status.hpp"
#include "kb/utils/time.hpp"
#include "kb/utils/type_erasure.hpp"

namespace kb::iface {

namespace detail {
// The one conversion of DEV-KBC-004, shared with product HALs' application-facing *Ref values.
using kb::detail::ContextAs;
} // namespace detail

// --- I2C
// ---------------------------------------------------------------------------------------------------
/** @brief The function table behind an I2cBusRef. */
struct I2cBusOps {
  kb::Status (*ensure_ready)(void* self) noexcept; ///< EnsureReady.
  kb::Status (*write)(void* self, uint8_t address,
                      std::span<const uint8_t> tx) noexcept; ///< Write.
  kb::Status (*write_read)(void* self, uint8_t address, std::span<const uint8_t> tx,
                           std::span<uint8_t> rx) noexcept;                        ///< WriteRead.
  kb::Status (*read)(void* self, uint8_t address, std::span<uint8_t> rx) noexcept; ///< Read.
  I2cFailure (*last_failure)(const void* self) noexcept;                           ///< LastFailure.
};

namespace detail {
/// The I2cBusOps of an implementation type T.
template <I2cBus T>
inline constexpr I2cBusOps kI2cBusOps{
    .ensure_ready = [](void* self) noexcept { return detail::ContextAs<T>(self).EnsureReady(); },
    .write =
        [](void* self, uint8_t address, std::span<const uint8_t> tx) noexcept {
          return detail::ContextAs<T>(self).Write(address, tx);
        },
    .write_read =
        [](void* self, uint8_t address, std::span<const uint8_t> tx,
           std::span<uint8_t> rx) noexcept {
          return detail::ContextAs<T>(self).WriteRead(address, tx, rx);
        },
    .read =
        [](void* self, uint8_t address, std::span<uint8_t> rx) noexcept {
          return detail::ContextAs<T>(self).Read(address, rx);
        },
    .last_failure =
        [](const void* self) noexcept { return detail::ContextAs<T>(self).LastFailure(); },
};
} // namespace detail

/**
 * @brief A non-owning reference to any I2cBus, chosen at run time (a context pointer and a constant
 * function table; no virtual function, no heap). The referenced bus must outlive the reference.
 */
class I2cBusRef {
public:
  /** @brief The referenced object (copies of a I2cBusRef refer to the same one). */
  [[nodiscard]] const void* Context() const noexcept {
    return self_;
  }
  /** @brief Refers to `bus`. */
  template <I2cBus T>
    requires(!std::same_as<std::remove_cvref_t<T>, I2cBusRef>)
  constexpr explicit I2cBusRef(T& bus) noexcept : self_(&bus), ops_(&detail::kI2cBusOps<T>) {
    static_assert(I2cBus<T>, "the table and the context are made for the same type");
  }
  /** @brief I2cBus::EnsureReady. */
  [[nodiscard]] kb::Status EnsureReady() noexcept {
    return ops_->ensure_ready(self_);
  }
  /** @brief I2cBus::Write. */
  [[nodiscard]] kb::Status Write(uint8_t address, std::span<const uint8_t> tx) noexcept {
    return ops_->write(self_, address, tx);
  }
  /** @brief I2cBus::WriteRead. */
  [[nodiscard]] kb::Status WriteRead(uint8_t address, std::span<const uint8_t> tx,
                                     std::span<uint8_t> rx) noexcept {
    return ops_->write_read(self_, address, tx, rx);
  }
  /** @brief I2cBus::Read. */
  [[nodiscard]] kb::Status Read(uint8_t address, std::span<uint8_t> rx) noexcept {
    return ops_->read(self_, address, rx);
  }
  /** @brief I2cBus::LastFailure. */
  [[nodiscard]] I2cFailure LastFailure() const noexcept {
    return ops_->last_failure(self_);
  }

private:
  void* self_;
  const I2cBusOps* ops_;
};

static_assert(I2cBus<I2cBusRef>, "I2cBusRef satisfies the contract it erases");

// --- SPI
// ---------------------------------------------------------------------------------------------------
/** @brief The function table behind an SpiDeviceRef. */
struct SpiDeviceOps {
  kb::Status (*ensure_ready)(void* self) noexcept; ///< EnsureReady.
  kb::Status (*transfer)(void* self, std::span<const uint8_t> tx,
                         std::span<uint8_t> rx) noexcept; ///< Transfer.
};

namespace detail {
/// The SpiDeviceOps of an implementation type T.
template <SpiDevice T>
inline constexpr SpiDeviceOps kSpiDeviceOps{
    .ensure_ready = [](void* self) noexcept { return detail::ContextAs<T>(self).EnsureReady(); },
    .transfer =
        [](void* self, std::span<const uint8_t> tx, std::span<uint8_t> rx) noexcept {
          return detail::ContextAs<T>(self).Transfer(tx, rx);
        },
};
} // namespace detail

/** @brief A non-owning, run-time chosen reference to any SpiDevice (context pointer and function
 * table). */
class SpiDeviceRef {
public:
  /** @brief The referenced object (copies of a SpiDeviceRef refer to the same one). */
  [[nodiscard]] const void* Context() const noexcept {
    return self_;
  }
  /** @brief Refers to `device`, which must outlive the reference. */
  template <SpiDevice T>
    requires(!std::same_as<std::remove_cvref_t<T>, SpiDeviceRef>)
  constexpr explicit SpiDeviceRef(T& device) noexcept
      : self_(&device), ops_(&detail::kSpiDeviceOps<T>) {
    static_assert(SpiDevice<T>, "the table and the context are made for the same type");
  }
  /** @brief SpiDevice::EnsureReady. */
  [[nodiscard]] kb::Status EnsureReady() noexcept {
    return ops_->ensure_ready(self_);
  }
  /** @brief SpiDevice::Transfer. */
  [[nodiscard]] kb::Status Transfer(std::span<const uint8_t> tx, std::span<uint8_t> rx) noexcept {
    return ops_->transfer(self_, tx, rx);
  }

private:
  void* self_;
  const SpiDeviceOps* ops_;
};

static_assert(SpiDevice<SpiDeviceRef>, "SpiDeviceRef satisfies the contract it erases");

// --- UART
// --------------------------------------------------------------------------------------------------
/** @brief The function table behind a UartPortRef. */
struct UartPortOps {
  kb::Status (*ensure_ready)(void* self) noexcept;                       ///< EnsureReady.
  kb::Status (*write)(void* self, std::span<const uint8_t> tx) noexcept; ///< Write.
  kb::Result<std::size_t> (*read)(void* self, std::span<uint8_t> rx,
                                  kb::Milliseconds t) noexcept; ///< Read.
  kb::Status (*flush_input)(void* self) noexcept;               ///< FlushInput.
};

namespace detail {
/// The UartPortOps of an implementation type T.
template <UartPort T>
inline constexpr UartPortOps kUartPortOps{
    .ensure_ready = [](void* self) noexcept { return detail::ContextAs<T>(self).EnsureReady(); },
    .write =
        [](void* self, std::span<const uint8_t> tx) noexcept {
          return detail::ContextAs<T>(self).Write(tx);
        },
    .read = [](void* self, std::span<uint8_t> rx,
               kb::Milliseconds t) noexcept { return detail::ContextAs<T>(self).Read(rx, t); },
    .flush_input = [](void* self) noexcept { return detail::ContextAs<T>(self).FlushInput(); },
};
} // namespace detail

/** @brief A non-owning, run-time chosen reference to any UartPort. */
class UartPortRef {
public:
  /** @brief The referenced object (copies of a UartPortRef refer to the same one). */
  [[nodiscard]] const void* Context() const noexcept {
    return self_;
  }
  /** @brief Refers to `port`, which must outlive the reference. */
  template <UartPort T>
    requires(!std::same_as<std::remove_cvref_t<T>, UartPortRef>)
  constexpr explicit UartPortRef(T& port) noexcept : self_(&port), ops_(&detail::kUartPortOps<T>) {
    static_assert(UartPort<T>, "the table and the context are made for the same type");
  }
  /** @brief UartPort::EnsureReady. */
  [[nodiscard]] kb::Status EnsureReady() noexcept {
    return ops_->ensure_ready(self_);
  }
  /** @brief UartPort::Write. */
  [[nodiscard]] kb::Status Write(std::span<const uint8_t> tx) noexcept {
    return ops_->write(self_, tx);
  }
  /** @brief UartPort::Read. */
  [[nodiscard]] kb::Result<std::size_t> Read(std::span<uint8_t> rx,
                                             kb::Milliseconds timeout) noexcept {
    return ops_->read(self_, rx, timeout);
  }
  /** @brief UartPort::FlushInput. */
  [[nodiscard]] kb::Status FlushInput() noexcept {
    return ops_->flush_input(self_);
  }

private:
  void* self_;
  const UartPortOps* ops_;
};

static_assert(UartPort<UartPortRef>, "UartPortRef satisfies the contract it erases");

// --- GPIO
// --------------------------------------------------------------------------------------------------
/** @brief The function table behind a GpioOutputRef. */
struct GpioOutputOps {
  kb::Status (*set)(void* self, Level level) noexcept; ///< Set.
  kb::Status (*toggle)(void* self) noexcept;           ///< Toggle.
};

/** @brief The function table behind a GpioInputRef. */
struct GpioInputOps {
  kb::Status (*get)(void* self, Level& out) noexcept; ///< Get.
};

namespace detail {
/// The GpioOutputOps of an implementation type T.
template <GpioOutput T>
inline constexpr GpioOutputOps kGpioOutputOps{
    .set = [](void* self, Level level) noexcept { return detail::ContextAs<T>(self).Set(level); },
    .toggle = [](void* self) noexcept { return detail::ContextAs<T>(self).Toggle(); },
};
/// The GpioInputOps of an implementation type T.
template <GpioInput T>
inline constexpr GpioInputOps kGpioInputOps{
    .get = [](void* self, Level& out) noexcept { return detail::ContextAs<T>(self).Get(out); },
};
} // namespace detail

/**
 * @brief A non-owning, run-time chosen reference to any GpioOutput: one board can mix an MCU pin
 * and an I/O-expander pin behind the same type.
 */
class GpioOutputRef {
public:
  /** @brief The referenced object (copies of a GpioOutputRef refer to the same one). */
  [[nodiscard]] const void* Context() const noexcept {
    return self_;
  }
  /** @brief Refers to `pin`, which must outlive the reference. */
  template <GpioOutput T>
    requires(!std::same_as<std::remove_cvref_t<T>, GpioOutputRef>)
  constexpr explicit GpioOutputRef(T& pin) noexcept
      : self_(&pin), ops_(&detail::kGpioOutputOps<T>) {
    static_assert(GpioOutput<T>, "the table and the context are made for the same type");
  }
  /** @brief GpioOutput::Set. */
  [[nodiscard]] kb::Status Set(Level level) noexcept {
    return ops_->set(self_, level);
  }
  /** @brief GpioOutput::Toggle. */
  [[nodiscard]] kb::Status Toggle() noexcept {
    return ops_->toggle(self_);
  }

private:
  void* self_;
  const GpioOutputOps* ops_;
};

/** @brief A non-owning, run-time chosen reference to any GpioInput. */
class GpioInputRef {
public:
  /** @brief The referenced object (copies of a GpioInputRef refer to the same one). */
  [[nodiscard]] const void* Context() const noexcept {
    return self_;
  }
  /** @brief Refers to `pin`, which must outlive the reference. */
  template <GpioInput T>
    requires(!std::same_as<std::remove_cvref_t<T>, GpioInputRef>)
  constexpr explicit GpioInputRef(T& pin) noexcept : self_(&pin), ops_(&detail::kGpioInputOps<T>) {
    static_assert(GpioInput<T>, "the table and the context are made for the same type");
  }
  /** @brief GpioInput::Get. */
  [[nodiscard]] kb::Status Get(Level& out) noexcept {
    return ops_->get(self_, out);
  }

private:
  void* self_;
  const GpioInputOps* ops_;
};

static_assert(GpioOutput<GpioOutputRef>, "GpioOutputRef satisfies the contract it erases");
static_assert(GpioInput<GpioInputRef>, "GpioInputRef satisfies the contract it erases");

// --- ADC
// ---------------------------------------------------------------------------------------------------
/** @brief The function table behind an AdcChannelRef. */
struct AdcChannelOps {
  kb::Result<uint32_t> (*read_raw)(void* self) noexcept;       ///< ReadRaw.
  kb::Result<int32_t> (*read_millivolts)(void* self) noexcept; ///< ReadMillivolts.
  uint32_t (*full_scale)(const void* self) noexcept;           ///< FullScale.
};

namespace detail {
/// The AdcChannelOps of an implementation type T.
template <AdcChannel T>
inline constexpr AdcChannelOps kAdcChannelOps{
    .read_raw = [](void* self) noexcept { return detail::ContextAs<T>(self).ReadRaw(); },
    .read_millivolts =
        [](void* self) noexcept { return detail::ContextAs<T>(self).ReadMillivolts(); },
    .full_scale = [](const void* self) noexcept { return detail::ContextAs<T>(self).FullScale(); },
};
} // namespace detail

/** @brief A non-owning, run-time chosen reference to any AdcChannel. */
class AdcChannelRef {
public:
  /** @brief The referenced object (copies of a AdcChannelRef refer to the same one). */
  [[nodiscard]] const void* Context() const noexcept {
    return self_;
  }
  /** @brief Refers to `adc`, which must outlive the reference. */
  template <AdcChannel T>
    requires(!std::same_as<std::remove_cvref_t<T>, AdcChannelRef>)
  constexpr explicit AdcChannelRef(T& adc) noexcept
      : self_(&adc), ops_(&detail::kAdcChannelOps<T>) {
    static_assert(AdcChannel<T>, "the table and the context are made for the same type");
  }
  /** @brief AdcChannel::ReadRaw. */
  [[nodiscard]] kb::Result<uint32_t> ReadRaw() noexcept {
    return ops_->read_raw(self_);
  }
  /** @brief AdcChannel::ReadMillivolts. */
  [[nodiscard]] kb::Result<int32_t> ReadMillivolts() noexcept {
    return ops_->read_millivolts(self_);
  }
  /** @brief AdcChannel::FullScale. */
  [[nodiscard]] uint32_t FullScale() const noexcept {
    return ops_->full_scale(self_);
  }

private:
  void* self_;
  const AdcChannelOps* ops_;
};

static_assert(AdcChannel<AdcChannelRef>, "AdcChannelRef satisfies the contract it erases");

// --- PWM
// ---------------------------------------------------------------------------------------------------
/** @brief The function table behind a PwmOutputRef. */
struct PwmOutputOps {
  kb::Status (*set_frequency_hz)(void* self, uint32_t hz) noexcept; ///< SetFrequencyHz.
  kb::Status (*set_duty)(void* self, Duty duty) noexcept;           ///< SetDuty.
  kb::Status (*enable)(void* self, bool on) noexcept;               ///< Enable.
};

namespace detail {
/// The PwmOutputOps of an implementation type T.
template <PwmOutput T>
inline constexpr PwmOutputOps kPwmOutputOps{
    .set_frequency_hz =
        [](void* self, uint32_t hz) noexcept {
          return detail::ContextAs<T>(self).SetFrequencyHz(hz);
        },
    .set_duty = [](void* self,
                   Duty duty) noexcept { return detail::ContextAs<T>(self).SetDuty(duty); },
    .enable = [](void* self, bool on) noexcept { return detail::ContextAs<T>(self).Enable(on); },
};
} // namespace detail

/** @brief A non-owning, run-time chosen reference to any PwmOutput. */
class PwmOutputRef {
public:
  /** @brief The referenced object (copies of a PwmOutputRef refer to the same one). */
  [[nodiscard]] const void* Context() const noexcept {
    return self_;
  }
  /** @brief Refers to `pwm`, which must outlive the reference. */
  template <PwmOutput T>
    requires(!std::same_as<std::remove_cvref_t<T>, PwmOutputRef>)
  constexpr explicit PwmOutputRef(T& pwm) noexcept : self_(&pwm), ops_(&detail::kPwmOutputOps<T>) {
    static_assert(PwmOutput<T>, "the table and the context are made for the same type");
  }
  /** @brief PwmOutput::SetFrequencyHz. */
  [[nodiscard]] kb::Status SetFrequencyHz(uint32_t hz) noexcept {
    return ops_->set_frequency_hz(self_, hz);
  }
  /** @brief PwmOutput::SetDuty. */
  [[nodiscard]] kb::Status SetDuty(Duty duty) noexcept {
    return ops_->set_duty(self_, duty);
  }
  /** @brief PwmOutput::Enable. */
  [[nodiscard]] kb::Status Enable(bool on) noexcept {
    return ops_->enable(self_, on);
  }

private:
  void* self_;
  const PwmOutputOps* ops_;
};

static_assert(PwmOutput<PwmOutputRef>, "PwmOutputRef satisfies the contract it erases");

// --- CAN
// ---------------------------------------------------------------------------------------------------
/** @brief The function table behind a CanBusRef. */
struct CanBusOps {
  kb::Status (*ensure_ready)(void* self) noexcept; ///< EnsureReady.
  kb::Status (*send)(void* self, const CanFrame& frame, kb::Milliseconds t) noexcept; ///< Send.
  kb::Status (*receive)(void* self, CanFrame& frame, kb::Milliseconds t) noexcept;    ///< Receive.
};

namespace detail {
/// The CanBusOps of an implementation type T.
template <CanBus T>
inline constexpr CanBusOps kCanBusOps{
    .ensure_ready = [](void* self) noexcept { return detail::ContextAs<T>(self).EnsureReady(); },
    .send = [](void* self, const CanFrame& frame,
               kb::Milliseconds t) noexcept { return detail::ContextAs<T>(self).Send(frame, t); },
    .receive =
        [](void* self, CanFrame& frame, kb::Milliseconds t) noexcept {
          return detail::ContextAs<T>(self).Receive(frame, t);
        },
};
} // namespace detail

/** @brief A non-owning, run-time chosen reference to any CanBus. */
class CanBusRef {
public:
  /** @brief The referenced object (copies of a CanBusRef refer to the same one). */
  [[nodiscard]] const void* Context() const noexcept {
    return self_;
  }
  /** @brief Refers to `can`, which must outlive the reference. */
  template <CanBus T>
    requires(!std::same_as<std::remove_cvref_t<T>, CanBusRef>)
  constexpr explicit CanBusRef(T& can) noexcept : self_(&can), ops_(&detail::kCanBusOps<T>) {
    static_assert(CanBus<T>, "the table and the context are made for the same type");
  }
  /** @brief CanBus::EnsureReady. */
  [[nodiscard]] kb::Status EnsureReady() noexcept {
    return ops_->ensure_ready(self_);
  }
  /** @brief CanBus::Send. */
  [[nodiscard]] kb::Status Send(const CanFrame& frame, kb::Milliseconds timeout) noexcept {
    return ops_->send(self_, frame, timeout);
  }
  /** @brief CanBus::Receive. */
  [[nodiscard]] kb::Status Receive(CanFrame& frame, kb::Milliseconds timeout) noexcept {
    return ops_->receive(self_, frame, timeout);
  }

private:
  void* self_;
  const CanBusOps* ops_;
};

static_assert(CanBus<CanBusRef>, "CanBusRef satisfies the contract it erases");

// --- TIME
// --------------------------------------------------------------------------------------------------
/** @brief The function table behind a MonotonicClockRef. */
struct MonotonicClockOps {
  kb::Instant (*now)(const void* self) noexcept; ///< Now.
};

/** @brief The function table behind a BusyWaitRef. */
struct BusyWaitOps {
  void (*wait_us)(void* self, kb::Microseconds us) noexcept; ///< WaitUs.
};

namespace detail {
/// The MonotonicClockOps of an implementation type T.
template <MonotonicClock T>
inline constexpr MonotonicClockOps kMonotonicClockOps{
    [](const void* self) noexcept { return detail::ContextAs<T>(self).Now(); },
};
/// The BusyWaitOps of an implementation type T.
template <BusyWait T>
inline constexpr BusyWaitOps kBusyWaitOps{
    [](void* self, kb::Microseconds us) noexcept { detail::ContextAs<T>(self).WaitUs(us); },
};
} // namespace detail

/** @brief A non-owning, run-time chosen reference to any MonotonicClock. */
class MonotonicClockRef {
public:
  /** @brief The referenced object (copies of a MonotonicClockRef refer to the same one). */
  [[nodiscard]] const void* Context() const noexcept {
    return self_;
  }
  /** @brief Refers to `clock`, which must outlive the reference. */
  template <MonotonicClock T>
    requires(!std::same_as<std::remove_cvref_t<T>, MonotonicClockRef>)
  constexpr explicit MonotonicClockRef(const T& clock) noexcept
      : self_(&clock), ops_(&detail::kMonotonicClockOps<T>) {
    static_assert(MonotonicClock<T>, "the table and the context are made for the same type");
  }
  /** @brief MonotonicClock::Now. */
  [[nodiscard]] kb::Instant Now() const noexcept {
    return ops_->now(self_);
  }

private:
  const void* self_;
  const MonotonicClockOps* ops_;
};

/** @brief A non-owning, run-time chosen reference to any BusyWait. */
class BusyWaitRef {
public:
  /** @brief The referenced object (copies of a BusyWaitRef refer to the same one). */
  [[nodiscard]] const void* Context() const noexcept {
    return self_;
  }
  /** @brief Refers to `delay`, which must outlive the reference. */
  template <BusyWait T>
    requires(!std::same_as<std::remove_cvref_t<T>, BusyWaitRef>)
  constexpr explicit BusyWaitRef(T& delay) noexcept
      : self_(&delay), ops_(&detail::kBusyWaitOps<T>) {
    static_assert(BusyWait<T>, "the table and the context are made for the same type");
  }
  /** @brief BusyWait::WaitUs. */
  void WaitUs(kb::Microseconds us) noexcept {
    ops_->wait_us(self_, us);
  }

private:
  void* self_;
  const BusyWaitOps* ops_;
};

static_assert(MonotonicClock<MonotonicClockRef>,
              "MonotonicClockRef satisfies the contract it erases");
static_assert(BusyWait<BusyWaitRef>, "BusyWaitRef satisfies the contract it erases");

// --- LOG
// ---------------------------------------------------------------------------------------------------
/** @brief The function table behind a LogSinkRef. */
struct LogSinkOps {
  void (*write)(void* self, LogLevel level, std::string_view text) noexcept; ///< Write.
};

namespace detail {
/// The LogSinkOps of an implementation type T.
template <LogSink T>
inline constexpr LogSinkOps kLogSinkOps{
    [](void* self, LogLevel level, std::string_view text) noexcept {
      detail::ContextAs<T>(self).Write(level, text);
    },
};
} // namespace detail

/** @brief A non-owning, run-time chosen reference to any LogSink. */
class LogSinkRef {
public:
  /** @brief The referenced object (copies of a LogSinkRef refer to the same one). */
  [[nodiscard]] const void* Context() const noexcept {
    return self_;
  }
  /** @brief Refers to `sink`, which must outlive the reference. */
  template <LogSink T>
    requires(!std::same_as<std::remove_cvref_t<T>, LogSinkRef>)
  constexpr explicit LogSinkRef(T& sink) noexcept : self_(&sink), ops_(&detail::kLogSinkOps<T>) {
    static_assert(LogSink<T>, "the table and the context are made for the same type");
  }
  /** @brief LogSink::Write. */
  void Write(LogLevel level, std::string_view text) noexcept {
    ops_->write(self_, level, text);
  }

private:
  void* self_;
  const LogSinkOps* ops_;
};

static_assert(LogSink<LogSinkRef>, "LogSinkRef satisfies the contract it erases");

// --- WATCHDOG (ADR-0037)
// ---------------------------------------------------------------------------------------------------
/** @brief The function table behind a WatchdogRef. */
struct WatchdogOps {
  kb::Status (*arm)(void* self, kb::Milliseconds window) noexcept;  ///< Arm.
  void (*kick)(void* self) noexcept;                                ///< Kick.
  kb::utils::ResetReason (*reset_cause)(const void* self) noexcept; ///< ResetCause.
};

namespace detail {
/// The WatchdogOps of an implementation type T.
template <Watchdog T>
inline constexpr WatchdogOps kWatchdogOps{
    .arm = [](void* self,
              kb::Milliseconds window) noexcept { return detail::ContextAs<T>(self).Arm(window); },
    .kick = [](void* self) noexcept { detail::ContextAs<T>(self).Kick(); },
    .reset_cause =
        [](const void* self) noexcept { return detail::ContextAs<T>(self).ResetCause(); },
};
} // namespace detail

/** @brief A non-owning, run-time chosen reference to any Watchdog. */
class WatchdogRef {
public:
  /** @brief The referenced object (copies of a WatchdogRef refer to the same one). */
  [[nodiscard]] const void* Context() const noexcept {
    return self_;
  }
  /** @brief Refers to `dog`, which must outlive the reference. */
  template <Watchdog T>
    requires(!std::same_as<std::remove_cvref_t<T>, WatchdogRef>)
  constexpr explicit WatchdogRef(T& dog) noexcept : self_(&dog), ops_(&detail::kWatchdogOps<T>) {
    static_assert(Watchdog<T>, "the table and the context are made for the same type");
  }
  /** @brief Watchdog::Arm. */
  [[nodiscard]] kb::Status Arm(kb::Milliseconds window) noexcept {
    return ops_->arm(self_, window);
  }
  /** @brief Watchdog::Kick. */
  void Kick() noexcept {
    ops_->kick(self_);
  }
  /** @brief Watchdog::ResetCause. */
  [[nodiscard]] kb::utils::ResetReason ResetCause() const noexcept {
    return ops_->reset_cause(self_);
  }

private:
  void* self_;
  const WatchdogOps* ops_;
};

static_assert(Watchdog<WatchdogRef>, "WatchdogRef satisfies the contract it erases");

// --- CAN CONTROLLER (ADR-0042)
// ---------------------------------------------------------------------------------------------------
/** @brief The function table behind a CanControllerRef. */
struct CanControllerOps {
  kb::Status (*configure)(void* self, const CanControllerConfig& config,
                          std::span<const CanFilter> filters,
                          CanRxSinkRef sink) noexcept;                ///< Configure.
  kb::Status (*start)(void* self) noexcept;                           ///< Start.
  kb::Status (*stop)(void* self) noexcept;                            ///< Stop.
  kb::Status (*try_send)(void* self, const CanFrame& frame) noexcept; ///< TrySend.
  uint32_t (*tx_free)(const void* self) noexcept;                     ///< TxFree.
  CanControllerStatus (*bus_status)(const void* self) noexcept;       ///< BusStatus.
  kb::Status (*start_recovery)(void* self) noexcept;                  ///< StartRecovery.
};

namespace detail {
/// The CanControllerOps of an implementation type T.
template <CanController T>
inline constexpr CanControllerOps kCanControllerOps{
    .configure =
        [](void* self, const CanControllerConfig& config, std::span<const CanFilter> filters,
           CanRxSinkRef sink) noexcept {
          return detail::ContextAs<T>(self).Configure(config, filters, sink);
        },
    .start = [](void* self) noexcept { return detail::ContextAs<T>(self).Start(); },
    .stop = [](void* self) noexcept { return detail::ContextAs<T>(self).Stop(); },
    .try_send =
        [](void* self, const CanFrame& frame) noexcept {
          return detail::ContextAs<T>(self).TrySend(frame);
        },
    .tx_free = [](const void* self) noexcept { return detail::ContextAs<T>(self).TxFree(); },
    .bus_status = [](const void* self) noexcept { return detail::ContextAs<T>(self).BusStatus(); },
    .start_recovery =
        [](void* self) noexcept { return detail::ContextAs<T>(self).StartRecovery(); },
};
} // namespace detail

/** @brief A non-owning, run-time chosen reference to any CanController. */
class CanControllerRef {
public:
  /** @brief The referenced object (copies of a CanControllerRef refer to the same one). */
  [[nodiscard]] const void* Context() const noexcept {
    return self_;
  }
  /** @brief Refers to `can`, which must outlive the reference. */
  template <CanController T>
    requires(!std::same_as<std::remove_cvref_t<T>, CanControllerRef>)
  constexpr explicit CanControllerRef(T& can) noexcept
      : self_(&can), ops_(&detail::kCanControllerOps<T>) {
    static_assert(CanController<T>, "the table and the context are made for the same type");
  }
  /** @brief CanController::Configure. */
  [[nodiscard]] kb::Status Configure(const CanControllerConfig& config,
                                     std::span<const CanFilter> filters,
                                     CanRxSinkRef sink) noexcept {
    return ops_->configure(self_, config, filters, sink);
  }
  /** @brief CanController::Start. */
  [[nodiscard]] kb::Status Start() noexcept {
    return ops_->start(self_);
  }
  /** @brief CanController::Stop. */
  [[nodiscard]] kb::Status Stop() noexcept {
    return ops_->stop(self_);
  }
  /** @brief CanController::TrySend. */
  [[nodiscard]] kb::Status TrySend(const CanFrame& frame) noexcept {
    return ops_->try_send(self_, frame);
  }
  /** @brief CanController::TxFree. */
  [[nodiscard]] uint32_t TxFree() const noexcept {
    return ops_->tx_free(self_);
  }
  /** @brief CanController::BusStatus. */
  [[nodiscard]] CanControllerStatus BusStatus() const noexcept {
    return ops_->bus_status(self_);
  }
  /** @brief CanController::StartRecovery. */
  [[nodiscard]] kb::Status StartRecovery() noexcept {
    return ops_->start_recovery(self_);
  }

private:
  void* self_;
  const CanControllerOps* ops_;
};

static_assert(CanController<CanControllerRef>, "CanControllerRef satisfies the contract it erases");

// --- BLOB STORE (ADR-0042)
// ---------------------------------------------------------------------------------------------------
/** @brief The function table behind a BlobStoreRef. */
struct BlobStoreOps {
  kb::Result<std::size_t> (*read)(void* self, BlobKey key,
                                  std::span<uint8_t> out) noexcept; ///< Read.
  kb::Status (*write)(void* self, BlobKey key, std::span<const uint8_t> data,
                      WriteGateRef gate) noexcept;                          ///< Write.
  kb::Status (*erase)(void* self, BlobKey key, WriteGateRef gate) noexcept; ///< Erase.
  std::size_t (*capacity)(const void* self, BlobKey key) noexcept;          ///< Capacity.
};

namespace detail {
/// The BlobStoreOps of an implementation type T.
template <BlobStore T>
inline constexpr BlobStoreOps kBlobStoreOps{
    .read =
        [](void* self, BlobKey key, std::span<uint8_t> out) noexcept {
          return detail::ContextAs<T>(self).Read(key, out);
        },
    .write =
        [](void* self, BlobKey key, std::span<const uint8_t> data, WriteGateRef gate) noexcept {
          return detail::ContextAs<T>(self).Write(key, data, gate);
        },
    .erase = [](void* self, BlobKey key,
                WriteGateRef gate) noexcept { return detail::ContextAs<T>(self).Erase(key, gate); },
    .capacity = [](const void* self,
                   BlobKey key) noexcept { return detail::ContextAs<T>(self).Capacity(key); },
};
} // namespace detail

/** @brief A non-owning, run-time chosen reference to any BlobStore. */
class BlobStoreRef {
public:
  /** @brief The referenced object (copies of a BlobStoreRef refer to the same one). */
  [[nodiscard]] const void* Context() const noexcept {
    return self_;
  }
  /** @brief Refers to `store`, which must outlive the reference. */
  template <BlobStore T>
    requires(!std::same_as<std::remove_cvref_t<T>, BlobStoreRef>)
  constexpr explicit BlobStoreRef(T& store) noexcept
      : self_(&store), ops_(&detail::kBlobStoreOps<T>) {
    static_assert(BlobStore<T>, "the table and the context are made for the same type");
  }
  /** @brief BlobStore::Read. */
  [[nodiscard]] kb::Result<std::size_t> Read(BlobKey key, std::span<uint8_t> out) noexcept {
    return ops_->read(self_, key, out);
  }
  /** @brief BlobStore::Write. */
  [[nodiscard]] kb::Status Write(BlobKey key, std::span<const uint8_t> data,
                                 WriteGateRef gate) noexcept {
    return ops_->write(self_, key, data, gate);
  }
  /** @brief BlobStore::Erase. */
  [[nodiscard]] kb::Status Erase(BlobKey key, WriteGateRef gate) noexcept {
    return ops_->erase(self_, key, gate);
  }
  /** @brief BlobStore::Capacity. */
  [[nodiscard]] std::size_t Capacity(BlobKey key) const noexcept {
    return ops_->capacity(self_, key);
  }

private:
  void* self_;
  const BlobStoreOps* ops_;
};

static_assert(BlobStore<BlobStoreRef>, "BlobStoreRef satisfies the contract it erases");

static_assert(
    std::is_trivially_copyable_v<I2cBusRef> && std::is_trivially_copyable_v<SpiDeviceRef> &&
        std::is_trivially_copyable_v<UartPortRef> && std::is_trivially_copyable_v<GpioOutputRef> &&
        std::is_trivially_copyable_v<GpioInputRef> && std::is_trivially_copyable_v<AdcChannelRef> &&
        std::is_trivially_copyable_v<PwmOutputRef> && std::is_trivially_copyable_v<CanBusRef> &&
        std::is_trivially_copyable_v<MonotonicClockRef> &&
        std::is_trivially_copyable_v<BusyWaitRef> && std::is_trivially_copyable_v<LogSinkRef> &&
        std::is_trivially_copyable_v<WatchdogRef> &&
        std::is_trivially_copyable_v<CanControllerRef> &&
        std::is_trivially_copyable_v<BlobStoreRef> && std::is_trivially_copyable_v<CanRxSinkRef> &&
        std::is_trivially_copyable_v<WriteGateRef>,
    "a *Ref is a plain pair of pointers: copying it copies the reference, never wraps it");

} // namespace kb::iface

#endif // KB_INTERFACES_REFS_HPP
