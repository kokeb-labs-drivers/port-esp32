// clang-format off
// (the table of this note is Markdown for the documentation site; clang-format would reflow it)
/**
 * @file two_copy_blob_store.hpp
 * @brief `kb::iface::TwoCopyBlobStore<Medium>`: a `BlobStore` over raw erasable memory (internal
 * flash, an EEPROM) that keeps two copies of each record with a CRC, so a power cut at any instant
 * leaves the previous record readable (ADR-0042). A port that has a power-safe store of its own
 * (ESP NVS) implements `BlobStore` directly instead.
 *
 * The port supplies a `BlobMedium` (erase, program, read; the program unit, the erase unit and the
 * blank byte) and a layout: for each key, two copies at fixed offsets, each starting on an erase
 * unit and a whole number of erase units long, so that erasing one copy can never touch the other
 * (a copy that shared an erase unit with its twin would lose both in one erase). The store checks
 * the layout once (`Ready()`, `BlobLayoutValid`); a store with a bad layout answers every call with
 * `NotReady`.
 *
 * Each copy holds one record:
 *
 * | Offset | Bytes | Field |
 * | --- | --- | --- |
 * | 0 | 4 | magic `KBLB` (bytes 0x4B 0x42 0x4C 0x42) |
 * | 4 | 4 | sequence, little-endian; the newer copy is the one ahead in serial-number order |
 * | 8 | 4 | payload length in bytes, little-endian |
 * | 12 | 4 | kind, little-endian: 1 data, 2 erased (a tombstone, length 0) |
 * | 16 | 4 | CRC-32C over bytes 0 to 15 and the payload, little-endian |
 * | header region | length | the payload; the header region is 20 bytes rounded up to the program unit |
 *
 * A write never touches the newest intact copy: it erases the other copy, programs the payload,
 * then the header (the commit), asking the gate before each of those steps, and reads the record
 * back. `Erase` writes a tombstone the same way, so an interrupted erase gives the old record,
 * never an older one.
 *
 * A copy is intact when its header and payload were read and match the CRC. A copy whose bytes were
 * read and do not match is not intact. A read that fails (the medium returns a status) is a
 * different thing: the copy may be perfectly good and the newest, so the call stops with the
 * medium's status instead of treating the copy as lost. A copy that does not match is read a second
 * time; if the two reads disagree (a disturbed read) the call stops with `Fault`. `Write` and
 * `Erase` do this before they erase anything; `Read` gives the status too rather than an older
 * record.
 *
 * `Read` gives `Empty` when neither copy holds an intact record and both headers are blank (every
 * byte the medium's blank value), and `CrcMismatch` when a header is not blank (a write was cut
 * before its commit on a store that never held a record, or both copies decayed). When only the
 * newest copy decays (it read fully and does not match), `Read` gives the record before it from the
 * other copy; the next `Write` replaces the decayed copy. The same applies when the payload of the
 * newest copy reads wrong the last time it is copied out and the other copy is intact.
 *
 * Medium results pass through unchanged; a read-back that does not match after a write gives
 * `Fault`.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The kb-core authors
 */
// clang-format on
#ifndef KB_INTERFACES_TWO_COPY_BLOB_STORE_HPP
#define KB_INTERFACES_TWO_COPY_BLOB_STORE_HPP

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>

#include "kb/interfaces/blob_store.hpp"
#include "kb/utils/crc.hpp"
#include "kb/utils/endian.hpp"
#include "kb/utils/result.hpp"
#include "kb/utils/status.hpp"

namespace kb::iface {

/**
 * @brief Erasable, programmable memory under a TwoCopyBlobStore. `Erase` sets every erase unit that
 * the range touches to the blank value (`kBlank`); a store calls it with whole erase units only.
 * `Program` writes bytes into a blank range (offset and length a multiple of `kProgramUnit`);
 * `Read` reads any range. Offsets are from the start of the medium. `kEraseUnit` is the smallest
 * range one erase can change (a multiple of `kProgramUnit`; the sector or page of flash, the
 * program unit of an EEPROM that erases as it writes); `kBlank` is the value of an erased byte
 * (0xFF for NOR flash).
 */
template <typename M>
concept BlobMedium = requires(M& medium, uint32_t offset, uint32_t bytes,
                              std::span<const uint8_t> data, std::span<uint8_t> out) {
  { M::kProgramUnit } -> std::convertible_to<uint32_t>;
  { M::kEraseUnit } -> std::convertible_to<uint32_t>;
  { M::kBlank } -> std::convertible_to<uint8_t>;
  { medium.Erase(offset, bytes) } noexcept -> std::same_as<kb::Status>;
  { medium.Program(offset, data) } noexcept -> std::same_as<kb::Status>;
  { medium.Read(offset, out) } noexcept -> std::same_as<kb::Status>;
};

/** @brief Where one key's two copies are in the medium. */
struct BlobSlot {
  BlobKey key{0U};         ///< The key.
  uint32_t copy_a{0U};     ///< Offset of copy A.
  uint32_t copy_b{0U};     ///< Offset of copy B.
  uint32_t copy_bytes{0U}; ///< Bytes of each copy: header region plus capacity.
};

/** @brief The record format of the file note. */
namespace blob_format {
inline constexpr uint32_t kMagic = 0x424C424BU;  ///< "KBLB" as little-endian bytes.
inline constexpr uint32_t kKindData = 1U;        ///< A record with a payload.
inline constexpr uint32_t kKindTombstone = 2U;   ///< An erased record (length 0).
inline constexpr uint32_t kHeaderBytes = 20U;    ///< Magic, sequence, length, kind, CRC.
inline constexpr uint32_t kCrcCovered = 16U;     ///< The header bytes the CRC covers.
inline constexpr uint32_t kMaxProgramUnit = 32U; ///< The widest program unit supported.
using Crc = kb::utils::Crc32C;                   ///< The record CRC.
} // namespace blob_format

/** @brief True when `unit` is a power of two from 1 to blob_format::kMaxProgramUnit. */
[[nodiscard]] constexpr bool BlobProgramUnitValid(uint32_t unit) noexcept {
  return (unit != 0U) && (unit <= blob_format::kMaxProgramUnit) && ((unit & (unit - 1U)) == 0U);
}

/** @brief True when `erase_unit` is a nonzero whole number of program units `unit`. */
[[nodiscard]] constexpr bool BlobEraseUnitValid(uint32_t erase_unit, uint32_t unit) noexcept {
  return (erase_unit != 0U) && (unit != 0U) && ((erase_unit % unit) == 0U);
}

/** @brief The header region of a copy: kHeaderBytes rounded up to `unit` (a valid unit). */
[[nodiscard]] constexpr uint32_t BlobHeaderRegion(uint32_t unit) noexcept {
  return ((blob_format::kHeaderBytes + unit) - 1U) / unit * unit;
}

/** @brief True when sequence `a` is ahead of `b` in serial-number order (by 1 to 2^31 - 1). */
[[nodiscard]] constexpr bool BlobSequenceNewer(uint32_t a, uint32_t b) noexcept {
  const uint32_t ahead = a - b;
  return (ahead != 0U) && (ahead < 0x80000000U);
}

namespace detail {
/// True when [a, a + a_bytes) and [b, b + b_bytes) share a byte; the caller has checked that
/// neither range wraps.
[[nodiscard]] constexpr bool BlobRangesOverlap(uint32_t a, uint32_t a_bytes, uint32_t b,
                                               uint32_t b_bytes) noexcept {
  return (a < (b + b_bytes)) && (b < (a + a_bytes));
}

/// True when one slot is well formed on its own: each copy starts on an erase unit and is a whole
/// number of erase units long (so the copies share no erase unit), no wrap, room for a header.
[[nodiscard]] constexpr bool BlobSlotShapeValid(const BlobSlot& slot, uint32_t unit,
                                                uint32_t erase_unit) noexcept {
  const uint32_t limit = 0xFFFFFFFFU - slot.copy_bytes;
  return (slot.copy_bytes > BlobHeaderRegion(unit)) && ((slot.copy_bytes % erase_unit) == 0U) &&
         ((slot.copy_a % erase_unit) == 0U) && ((slot.copy_b % erase_unit) == 0U) &&
         (slot.copy_a <= limit) && (slot.copy_b <= limit) &&
         !BlobRangesOverlap(slot.copy_a, slot.copy_bytes, slot.copy_b, slot.copy_bytes);
}

/// True when two well-formed slots have different keys and no copy of one overlaps one of the
/// other.
[[nodiscard]] constexpr bool BlobSlotsApart(const BlobSlot& x, const BlobSlot& y) noexcept {
  return (x.key != y.key) && !BlobRangesOverlap(x.copy_a, x.copy_bytes, y.copy_a, y.copy_bytes) &&
         !BlobRangesOverlap(x.copy_a, x.copy_bytes, y.copy_b, y.copy_bytes) &&
         !BlobRangesOverlap(x.copy_b, x.copy_bytes, y.copy_a, y.copy_bytes) &&
         !BlobRangesOverlap(x.copy_b, x.copy_bytes, y.copy_b, y.copy_bytes);
}

/// What one copy holds, as read from the medium.
struct CopyState {
  uint32_t offset{0U}; ///< Where the copy starts.
  bool marked{false};  ///< The header is not blank (read; not set when the read failed).
  bool intact{false};  ///< A whole record with a matching CRC.
  kb::Status fault{kb::Status::Ok}; ///< A read failed (its status), or two reads disagreed (Fault).
  uint32_t sequence{0U};            ///< The record's sequence.
  uint32_t length{0U};              ///< The record's payload length.
  uint32_t kind{0U};                ///< The record's kind.
  uint32_t crc{0U};                 ///< The record's CRC.
};

/// Both copies of a slot.
struct Copies {
  CopyState a{}; ///< Copy A.
  CopyState b{}; ///< Copy B.
  /// The medium's status of the first read that failed, or Fault for a copy whose two reads
  /// disagreed; Ok when every read of both copies gave bytes.
  [[nodiscard]] kb::Status Fault() const noexcept {
    return (a.fault != kb::Status::Ok) ? a.fault : b.fault;
  }
  /// The intact copy that is not `newest`, or null.
  [[nodiscard]] const CopyState* Other(const CopyState* newest) const noexcept {
    const CopyState* other = (newest == &a) ? &b : &a;
    return other->intact ? other : nullptr;
  }
  /// The newest intact copy, or null. On equal sequences copy A.
  [[nodiscard]] const CopyState* Newest() const noexcept {
    const CopyState* newest = nullptr;
    if (a.intact && b.intact) {
      newest = BlobSequenceNewer(b.sequence, a.sequence) ? &b : &a;
    } else if (a.intact) {
      newest = &a;
    } else if (b.intact) {
      newest = &b;
    } else {
      newest = nullptr;
    }
    return newest;
  }
};
} // namespace detail

/**
 * @brief True when `layout` can serve a TwoCopyBlobStore on a medium with program unit `unit` and
 * erase unit `erase_unit`: at least one slot, unique keys, every copy starting on an erase unit, a
 * whole number of erase units long and larger than the header region, and no two copies
 * overlapping. Because each copy is whole erase units, no two copies share an erase unit, so
 * erasing one never changes another. A port whose flash has sectors of different sizes passes the
 * largest erase unit its copies use and places the copies on its sector map.
 */
[[nodiscard]] constexpr bool BlobLayoutValid(std::span<const BlobSlot> layout, uint32_t unit,
                                             uint32_t erase_unit) noexcept {
  bool ok = BlobProgramUnitValid(unit) && BlobEraseUnitValid(erase_unit, unit) && !layout.empty();
  for (std::size_t i = 0U; ok && (i < layout.size()); ++i) {
    ok = detail::BlobSlotShapeValid(layout[i], unit, erase_unit);
    for (std::size_t j = 0U; ok && (j < i); ++j) {
      ok = detail::BlobSlotsApart(layout[i], layout[j]);
    }
  }
  return ok;
}

/** @brief A BlobStore keeping two CRC-checked copies per key on a BlobMedium (see the file note).
 */
template <BlobMedium M>
class TwoCopyBlobStore {
public:
  /** @brief The medium's program unit. */
  static constexpr uint32_t kUnit = M::kProgramUnit;
  static_assert(BlobProgramUnitValid(kUnit), "a power of two up to blob_format::kMaxProgramUnit");
  /** @brief The medium's erase unit. */
  static constexpr uint32_t kEraseUnit = M::kEraseUnit;
  static_assert(BlobEraseUnitValid(kEraseUnit, kUnit), "a nonzero multiple of the program unit");
  /** @brief The medium's blank byte. */
  static constexpr uint8_t kBlank = M::kBlank;
  /** @brief The header region of every copy. */
  static constexpr uint32_t kHeaderRegion = BlobHeaderRegion(kUnit);

  /** @brief A store on `medium` with `layout`; both must outlive the store. */
  TwoCopyBlobStore(M& medium, std::span<const BlobSlot> layout) noexcept
      : medium_(&medium), layout_(layout), ready_(BlobLayoutValid(layout, kUnit, kEraseUnit)) {}

  /** @brief True when the layout passed BlobLayoutValid. */
  [[nodiscard]] bool Ready() const noexcept {
    return ready_;
  }

  /** @brief BlobStore::Read. */
  [[nodiscard]] kb::Result<std::size_t> Read(BlobKey key, std::span<uint8_t> out) noexcept {
    kb::Result<std::size_t> result = kb::Result<std::size_t>::Failure(kb::Status::NotReady);
    const BlobSlot* slot = find(key);
    if (slot == nullptr) {
      result = kb::Result<std::size_t>::Failure(ready_ ? kb::Status::InvalidArgument
                                                       : kb::Status::NotReady);
    } else {
      const Copies copies = inspectBoth(*slot);
      const CopyState* newest = copies.Newest();
      const kb::Status fault = copies.Fault();
      if (fault != kb::Status::Ok) {
        result = kb::Result<std::size_t>::Failure(fault);
      } else if (newest == nullptr) {
        const bool marked = copies.a.marked || copies.b.marked;
        result =
            kb::Result<std::size_t>::Failure(marked ? kb::Status::CrcMismatch : kb::Status::Empty);
      } else if (newest->kind == blob_format::kKindTombstone) {
        result = kb::Result<std::size_t>::Failure(kb::Status::Empty);
      } else {
        result = copyOut(*newest, out);
        const CopyState* other = copies.Other(newest);
        if ((result.Error() == kb::Status::CrcMismatch) && (other != nullptr) &&
            (other->kind == blob_format::kKindData)) {
          result = copyOut(*other, out);
        }
      }
    }
    return result;
  }

  /** @brief BlobStore::Write. */
  [[nodiscard]] kb::Status Write(BlobKey key, std::span<const uint8_t> data,
                                 WriteGateRef gate) noexcept {
    kb::Status status = kb::Status::InvalidArgument;
    const BlobSlot* slot = find(key);
    if (slot == nullptr) {
      status = ready_ ? kb::Status::InvalidArgument : kb::Status::NotReady;
    } else if (data.size() > capacityOf(*slot)) {
      status = kb::Status::OutOfRange;
    } else {
      status = commit(*slot, inspectBoth(*slot), blob_format::kKindData, data, gate);
    }
    return status;
  }

  /** @brief BlobStore::Erase. Nothing is written when there is no record already. */
  [[nodiscard]] kb::Status Erase(BlobKey key, WriteGateRef gate) noexcept {
    kb::Status status = kb::Status::InvalidArgument;
    const BlobSlot* slot = find(key);
    if (slot == nullptr) {
      status = ready_ ? kb::Status::InvalidArgument : kb::Status::NotReady;
    } else {
      const Copies copies = inspectBoth(*slot);
      const CopyState* newest = copies.Newest();
      const bool gone = (newest != nullptr) ? (newest->kind == blob_format::kKindTombstone)
                                            : (!copies.a.marked && !copies.b.marked);
      status = (copies.Fault() != kb::Status::Ok)
                   ? copies.Fault()
                   : (gone ? kb::Status::Ok
                           : commit(*slot, copies, blob_format::kKindTombstone, {}, gate));
    }
    return status;
  }

  /** @brief BlobStore::Capacity. */
  [[nodiscard]] std::size_t Capacity(BlobKey key) const noexcept {
    const BlobSlot* slot = find(key);
    return (slot == nullptr) ? 0U : capacityOf(*slot);
  }

private:
  using CopyState = detail::CopyState; ///< One copy as read.
  using Copies = detail::Copies;       ///< Both copies of a slot.

  using Header = std::array<uint8_t, blob_format::kHeaderBytes>;
  static constexpr uint32_t kChunk = 32U;

  [[nodiscard]] const BlobSlot* find(BlobKey key) const noexcept {
    const BlobSlot* found = nullptr;
    if (ready_) {
      for (const BlobSlot& slot : layout_) {
        if ((found == nullptr) && (slot.key == key)) {
          found = &slot;
        }
      }
    }
    return found;
  }

  [[nodiscard]] static uint32_t capacityOf(const BlobSlot& slot) noexcept {
    return slot.copy_bytes - kHeaderRegion;
  }

  static void encode(const CopyState& state, Header& header) noexcept {
    const std::span<uint8_t> h{header};
    kb::utils::StoreLe32(blob_format::kMagic, h.subspan<0U, 4U>());
    kb::utils::StoreLe32(state.sequence, h.subspan<4U, 4U>());
    kb::utils::StoreLe32(state.length, h.subspan<8U, 4U>());
    kb::utils::StoreLe32(state.kind, h.subspan<12U, 4U>());
    kb::utils::StoreLe32(state.crc, h.subspan<16U, 4U>());
  }

  /// The CRC of `state`'s covered header bytes followed by `payload`.
  [[nodiscard]] static uint32_t crcOf(const CopyState& state,
                                      std::span<const uint8_t> payload) noexcept {
    Header header{};
    encode(state, header);
    blob_format::Crc crc{};
    crc.Update(std::span<const uint8_t>{header}.first(blob_format::kCrcCovered));
    crc.Update(payload);
    return crc.Value();
  }

  /// Reads the payload of `state` in chunks. The medium's status when a read failed; otherwise Ok
  /// with `match` telling whether the bytes match the CRC.
  [[nodiscard]] kb::Status payloadCheck(const CopyState& state, bool& match) noexcept {
    Header header{};
    encode(state, header);
    blob_format::Crc crc{};
    crc.Update(std::span<const uint8_t>{header}.first(blob_format::kCrcCovered));
    std::array<uint8_t, kChunk> chunk{};
    kb::Status status = kb::Status::Ok;
    uint32_t done = 0U;
    while ((status == kb::Status::Ok) && (done < state.length)) {
      const uint32_t left = state.length - done;
      const std::span<uint8_t> part = std::span<uint8_t>{chunk}.first(std::min(left, kChunk));
      status = medium_->Read(state.offset + kHeaderRegion + done, part);
      crc.Update(part);
      done += static_cast<uint32_t>(part.size());
    }
    match = (status == kb::Status::Ok) && (crc.Value() == state.crc);
    return status;
  }

  /// One look at a copy.
  [[nodiscard]] CopyState inspectOnce(uint32_t offset, uint32_t capacity) noexcept {
    CopyState state{};
    state.offset = offset;
    Header header{};
    state.fault = medium_->Read(offset, header);
    if (state.fault == kb::Status::Ok) {
      const std::span<const uint8_t> h{header};
      for (const uint8_t byte : header) {
        state.marked = state.marked || (byte != kBlank);
      }
      const bool magic_ok = kb::utils::LoadLe32(h.subspan<0U, 4U>()) == blob_format::kMagic;
      state.sequence = kb::utils::LoadLe32(h.subspan<4U, 4U>());
      state.length = kb::utils::LoadLe32(h.subspan<8U, 4U>());
      state.kind = kb::utils::LoadLe32(h.subspan<12U, 4U>());
      state.crc = kb::utils::LoadLe32(h.subspan<16U, 4U>());
      const bool kind_ok = (state.kind == blob_format::kKindData) ||
                           ((state.kind == blob_format::kKindTombstone) && (state.length == 0U));
      if (magic_ok && kind_ok && (state.length <= capacity)) {
        bool match = false;
        state.fault = payloadCheck(state, match);
        state.intact = match;
      }
    }
    return state;
  }

  /// True when two looks at a copy saw the same thing.
  [[nodiscard]] static bool sameLook(const CopyState& x, const CopyState& y) noexcept {
    return (x.fault == y.fault) && (x.marked == y.marked) && (x.intact == y.intact) &&
           (x.sequence == y.sequence) && (x.length == y.length) && (x.kind == y.kind) &&
           (x.crc == y.crc);
  }

  /// A copy that was read and does not match is read once more: a disturbed read must not make a
  /// good copy look lost. Two different answers are a `Fault`.
  [[nodiscard]] CopyState inspect(uint32_t offset, uint32_t capacity) noexcept {
    CopyState state = inspectOnce(offset, capacity);
    if ((state.fault == kb::Status::Ok) && !state.intact && state.marked) {
      const CopyState again = inspectOnce(offset, capacity);
      if (!sameLook(state, again)) {
        state = again;
        state.fault = (again.fault != kb::Status::Ok) ? again.fault : kb::Status::Fault;
        state.intact = false;
      }
    }
    return state;
  }

  /// Copies the payload of the intact copy `from` into `out` and checks its CRC again.
  [[nodiscard]] kb::Result<std::size_t> copyOut(const CopyState& from,
                                                std::span<uint8_t> out) noexcept {
    kb::Result<std::size_t> result = kb::Result<std::size_t>::Failure(kb::Status::OutOfRange);
    if (from.length <= out.size()) {
      const std::span<uint8_t> payload = out.first(from.length);
      const kb::Status status = medium_->Read(from.offset + kHeaderRegion, payload);
      if (status != kb::Status::Ok) {
        result = kb::Result<std::size_t>::Failure(status);
      } else if (crcOf(from, payload) != from.crc) {
        result = kb::Result<std::size_t>::Failure(kb::Status::CrcMismatch);
      } else {
        result = kb::Result<std::size_t>::Success(payload.size());
      }
    }
    return result;
  }

  [[nodiscard]] Copies inspectBoth(const BlobSlot& slot) noexcept {
    Copies copies{};
    copies.a = inspect(slot.copy_a, capacityOf(slot));
    copies.b = inspect(slot.copy_b, capacityOf(slot));
    return copies;
  }

  /// Programs `data` at `offset`: the whole units directly, the tail through a padded unit.
  [[nodiscard]] kb::Status programPayload(uint32_t offset, std::span<const uint8_t> data,
                                          WriteGateRef gate) noexcept {
    const std::size_t whole = (data.size() / kUnit) * kUnit;
    kb::Status status = kb::Status::Ok;
    if (whole != 0U) {
      status =
          gate.IsOpen() ? medium_->Program(offset, data.first(whole)) : kb::Status::NotPermitted;
    }
    if ((status == kb::Status::Ok) && (whole != data.size())) {
      std::array<uint8_t, blob_format::kMaxProgramUnit> tail{};
      tail.fill(kBlank);
      const std::span<const uint8_t> rest = data.subspan(whole);
      for (std::size_t i = 0U; i < rest.size(); ++i) {
        tail[i] = rest[i];
      }
      status = gate.IsOpen() ? medium_->Program(offset + static_cast<uint32_t>(whole),
                                                std::span<const uint8_t>{tail}.first(kUnit))
                             : kb::Status::NotPermitted;
    }
    return status;
  }

  /// Writes a record of `kind` into the copy that is not the newest intact one, then reads it back.
  [[nodiscard]] kb::Status commit(const BlobSlot& slot, const Copies& copies, uint32_t kind,
                                  std::span<const uint8_t> data, WriteGateRef gate) noexcept {
    const CopyState* newest = copies.Newest();
    CopyState next{};
    next.offset = (newest == &copies.a) ? slot.copy_b : slot.copy_a;
    next.sequence = (newest == nullptr) ? 1U : (newest->sequence + 1U);
    next.length = static_cast<uint32_t>(data.size());
    next.kind = kind;
    next.crc = crcOf(next, data);

    kb::Status status = copies.Fault(); // a copy that could not be read stops the call here
    if (status == kb::Status::Ok) {
      status =
          gate.IsOpen() ? medium_->Erase(next.offset, slot.copy_bytes) : kb::Status::NotPermitted;
    }
    if (status == kb::Status::Ok) {
      status = programPayload(next.offset + kHeaderRegion, data, gate);
    }
    if (status == kb::Status::Ok) {
      std::array<uint8_t, blob_format::kMaxProgramUnit> region{};
      region.fill(kBlank);
      Header header{};
      encode(next, header);
      for (std::size_t i = 0U; i < header.size(); ++i) {
        region[i] = header[i];
      }
      status =
          gate.IsOpen()
              ? medium_->Program(next.offset, std::span<const uint8_t>{region}.first(kHeaderRegion))
              : kb::Status::NotPermitted;
    }
    if (status == kb::Status::Ok) {
      const CopyState back = inspect(next.offset, capacityOf(slot));
      const bool same = back.intact && (back.sequence == next.sequence) &&
                        (back.kind == next.kind) && (back.crc == next.crc);
      status =
          (back.fault != kb::Status::Ok) ? back.fault : (same ? kb::Status::Ok : kb::Status::Fault);
    }
    return status;
  }

  M* medium_;
  std::span<const BlobSlot> layout_;
  bool ready_;
};

} // namespace kb::iface

#endif // KB_INTERFACES_TWO_COPY_BLOB_STORE_HPP
