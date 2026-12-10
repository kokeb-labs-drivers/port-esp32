// clang-format off
// (the tables of this note are Markdown for the documentation site; clang-format would reflow them)
/**
 * @file blob_store.hpp
 * @brief The `BlobStore` contract: small records that survive a reset (product settings, the
 * CANopen store of 0x1010/0x1011, a fault journal's copy), kept by a port in flash, EEPROM or NVS
 * (ADR-0042), with the `WriteGate` a writer passes and `WriteGateRef`.
 *
 * | Member | Meaning |
 * | --- | --- |
 * | `Read(key, out)` | Copies the newest committed record of `key` into `out`; the value is its length |
 * | `Write(key, data, gate)` | Replaces the record of `key` with `data`, all or nothing |
 * | `Erase(key, gate)` | Removes the record of `key`, all or nothing |
 * | `Capacity(key) const` | The largest record `key` holds; 0 for a key the store does not have |
 *
 * The exact signatures are the `BlobStore` concept below; every member is `noexcept`.
 *
 * | Result | Read | Write, Erase |
 * | --- | --- | --- |
 * | `Ok` | the record is in `out` (a record may be 0 bytes long) | the new state is committed and read back |
 * | `Empty` | no record: never written, or erased | - |
 * | `CrcMismatch` | a record was started or stored, and no copy of it is intact | - |
 * | `OutOfRange` | `out` is shorter than the record; `out` is unspecified | `data` is longer than `Capacity(key)`; nothing was done |
 * | `InvalidArgument` | the store has no `key` | the store has no `key` |
 * | `NotPermitted` | - | the gate was shut before the first step or between two steps |
 * | `NotReady` | the store is not set up (a port's layout check failed) | as Read |
 * | any other | the medium failed (the port's status, its vendor code in `Detail()`) | as Read; nothing was changed if it failed before the first step |
 *
 * A failed medium read is a medium failure, never "no record" and never an older record: a port
 * that cannot read a copy it needs to decide with answers with the medium's status, and a `Write`
 * or `Erase` stops before it changes anything.
 *
 * The promises every port keeps:
 *
 * 1. **All or nothing.** After a `Write` or an `Erase` that returns anything, and after a reset or
 *    a power cut at any instant during one, `Read` gives either the record from before the call or
 *    the one it asked for, never a mix and never an older record.
 * 2. **The gate is asked before every step that can stall the core** (an erase, a program, an NVS
 *    write, an NVS commit). A shut gate stops the call with `NotPermitted`; the record from before
 *    stays.
 * 3. **Blocking and bounded.** Each call returns within the port's documented worst case (a flash
 *    sector erase can take a second or more). Call it from a service context, never from a
 *    real-time context or an interrupt.
 * 4. **One caller.** A store is used by one owner context; it takes no lock of its own.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The kb-core authors
 */
// clang-format on
#ifndef KB_INTERFACES_BLOB_STORE_HPP
#define KB_INTERFACES_BLOB_STORE_HPP

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

#include "kb/utils/result.hpp"
#include "kb/utils/status.hpp"
#include "kb/utils/type_erasure.hpp"

namespace kb::iface {

/** @brief The name of one record in a BlobStore (a settings section, a CANopen storage group). */
using BlobKey = uint16_t;

/** @brief What a writer asks before every step that can stall the core: is a stall safe now? */
template <typename G>
concept WriteGate = requires(const G& gate) {
  { gate.IsOpen() } noexcept -> std::same_as<bool>;
};

/** @brief The function table behind a WriteGateRef. */
struct WriteGateOps {
  bool (*is_open)(const void* self) noexcept; ///< IsOpen.
};

namespace detail {
/// The WriteGateOps of an implementation type T.
template <WriteGate T>
inline constexpr WriteGateOps kWriteGateOps{
    .is_open = [](const void* self) noexcept { return kb::detail::ContextAs<T>(self).IsOpen(); },
};
} // namespace detail

/**
 * @brief A non-owning reference to any WriteGate (a context pointer and a constant function table;
 * DEV-KBC-004). The gate must outlive the call it is passed to; a store never keeps it.
 */
class WriteGateRef {
public:
  /** @brief Refers to `gate`. */
  template <WriteGate T>
    requires(!std::same_as<std::remove_cvref_t<T>, WriteGateRef>)
  constexpr explicit WriteGateRef(const T& gate) noexcept
      : self_(&gate), ops_(&detail::kWriteGateOps<T>) {
    static_assert(WriteGate<T>, "the table and the context are made for the same type");
  }
  /** @brief WriteGate::IsOpen. */
  [[nodiscard]] bool IsOpen() const noexcept {
    return ops_->is_open(self_);
  }

private:
  const void* self_;
  const WriteGateOps* ops_;
};

static_assert(WriteGate<WriteGateRef>, "WriteGateRef satisfies the contract it erases");

/** @brief Records that survive a reset, written all or nothing behind a gate (see the file note).
 */
template <typename S>
concept BlobStore = requires(S& store, const S& cstore, BlobKey key, std::span<uint8_t> out,
                             std::span<const uint8_t> data, WriteGateRef gate) {
  { store.Read(key, out) } noexcept -> std::same_as<kb::Result<std::size_t>>;
  { store.Write(key, data, gate) } noexcept -> std::same_as<kb::Status>;
  { store.Erase(key, gate) } noexcept -> std::same_as<kb::Status>;
  { cstore.Capacity(key) } noexcept -> std::same_as<std::size_t>;
};

} // namespace kb::iface

#endif // KB_INTERFACES_BLOB_STORE_HPP
