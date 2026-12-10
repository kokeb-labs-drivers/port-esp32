/**
 * @file fake_blob_store.hpp
 * @brief The host BlobStore (ADR-0042): `FakeBlobMedium` (flash-like memory with power-cut and
 * error injection), `FakeWriteGate` and `FakeBlobStore` (a TwoCopyBlobStore on a FakeBlobMedium
 * with four keys). Test code, outside the MISRA claim.
 *
 * FakeBlobMedium behaves like NOR flash: erased bytes read as the blank value (0xFF unless the
 * template says otherwise), Program() refuses to write a byte that is not erased, and offsets and
 * lengths of Erase() and Program() must be multiples of the program unit. Erase() changes whole
 * erase units: every unit the range touches is blanked, as a sector erase does, so a test sees the
 * loss when two copies share a unit. Faults:
 *
 * - CutPowerAfter(n): the power fails after `n` more bytes are changed by Erase() or Program();
 *   the byte being changed at that instant is torn (0x5A), the call returns `Fault`, and every
 *   later call fails (`Fault`; reads `NotReady`) until PowerOn().
 * - FailNext(op, status, count, skip): after `skip` more calls of `op`, the next `count` fail with
 *   `status`, changing nothing.
 * - FlipRead(skip): after `skip` more Read() calls, the next one returns its first byte inverted
 *   (a read disturbed in transit; the memory is unchanged).
 * - DropProgram(skip): after `skip` more Program() calls, the next one returns `Ok` and changes
 * nothing (a write the medium lost without saying so).
 * - Corrupt(offset, mask): XORs a stored byte (decay, a stray write).
 *
 * FakeWriteGate: open or shut, or shut after a number of asks (a gate that closes during a write).
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The kb-core authors
 */
#ifndef KB_INTERFACES_HOST_FAKE_BLOB_STORE_HPP
#define KB_INTERFACES_HOST_FAKE_BLOB_STORE_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "kb/interfaces/blob_store.hpp"
#include "kb/interfaces/two_copy_blob_store.hpp"
#include "kb/utils/result.hpp"
#include "kb/utils/status.hpp"

namespace kb::iface::host {

/** @brief An operation of a FakeBlobMedium, for FailNext(). */
enum class MediumOp : uint8_t {
  Erase = 0,   ///< Erase().
  Program = 1, ///< Program().
  Read = 2,    ///< Read().
};

/**
 * @brief Flash-like memory of `Bytes` bytes (a multiple of `EraseUnit`) with program unit `Unit`,
 * erase unit `EraseUnit` and blank byte `Blank` (see the file note).
 */
template <std::size_t Bytes, uint32_t Unit = 8U, uint32_t EraseUnit = 128U, uint8_t Blank = 0xFFU>
class FakeBlobMedium {
  static_assert((EraseUnit != 0U) && ((EraseUnit % Unit) == 0U), "whole program units");
  static_assert((Bytes % EraseUnit) == 0U, "whole erase units");

public:
  /** @brief BlobMedium::kProgramUnit. */
  static constexpr uint32_t kProgramUnit = Unit;
  /** @brief BlobMedium::kEraseUnit. */
  static constexpr uint32_t kEraseUnit = EraseUnit;
  /** @brief BlobMedium::kBlank. */
  static constexpr uint8_t kBlank = Blank;
  /** @brief The value of a byte torn by a power cut. */
  static constexpr uint8_t kTorn = 0x5AU;

  /** @brief Erased memory, powered. */
  FakeBlobMedium() noexcept {
    mem_.fill(kBlank);
  }

  /** @brief BlobMedium::Erase. */
  [[nodiscard]] kb::Status Erase(uint32_t offset, uint32_t bytes) noexcept {
    ++erases_;
    kb::Status status = begin(MediumOp::Erase, offset, bytes, true);
    // Whole erase units: from the unit holding the first byte to the end of the unit holding the
    // last.
    const uint32_t first = offset / EraseUnit * EraseUnit;
    const uint32_t end =
        (bytes == 0U) ? first : ((offset + bytes + EraseUnit - 1U) / EraseUnit * EraseUnit);
    for (uint32_t at = first; (status == kb::Status::Ok) && (at < end); ++at) {
      status = change(at, kBlank);
    }
    return status;
  }
  /** @brief BlobMedium::Program. */
  [[nodiscard]] kb::Status Program(uint32_t offset, std::span<const uint8_t> data) noexcept {
    ++programs_;
    const auto bytes = static_cast<uint32_t>(data.size());
    kb::Status status = begin(MediumOp::Program, offset, bytes, true);
    if (drop_armed_ && (status == kb::Status::Ok)) {
      if (drop_skip_ != 0U) {
        --drop_skip_;
      } else {
        drop_armed_ = false;
        return kb::Status::Ok; // lost without a word
      }
    }
    for (uint32_t i = 0U; (status == kb::Status::Ok) && (i < bytes); ++i) {
      if (mem_[offset + i] != kBlank) {
        status = kb::Status::Fault; // flash cannot program a byte twice without an erase
        ++overwrites_;
      }
    }
    for (uint32_t i = 0U; (status == kb::Status::Ok) && (i < bytes); ++i) {
      status = change(offset + i, data[i]);
    }
    return status;
  }
  /** @brief BlobMedium::Read. */
  [[nodiscard]] kb::Status Read(uint32_t offset, std::span<uint8_t> out) noexcept {
    const auto bytes = static_cast<uint32_t>(out.size());
    kb::Status status =
        powered_ ? begin(MediumOp::Read, offset, bytes, false) : kb::Status::NotReady;
    for (uint32_t i = 0U; (status == kb::Status::Ok) && (i < bytes); ++i) {
      out[i] = mem_[offset + i];
    }
    if (flip_armed_) {
      if (flip_skip_ != 0U) {
        --flip_skip_;
      } else {
        flip_armed_ = false;
        if ((status == kb::Status::Ok) && (bytes != 0U)) {
          out[0] = static_cast<uint8_t>(~out[0]);
        }
      }
    }
    return status;
  }

  /** @brief The power fails after `bytes` more changed bytes (see the file note). */
  void CutPowerAfter(uint32_t bytes) noexcept {
    cut_armed_ = true;
    cut_left_ = bytes;
  }
  /** @brief Power back; any armed cut is cleared. */
  void PowerOn() noexcept {
    powered_ = true;
    cut_armed_ = false;
  }
  /** @brief False after a power cut, until PowerOn(). */
  [[nodiscard]] bool Powered() const noexcept {
    return powered_;
  }
  /** @brief After `skip` calls of `op`, the next `count` fail with `status` (Ok clears). */
  void FailNext(MediumOp op, kb::Status status, uint32_t count = 1U, uint32_t skip = 0U) noexcept {
    const auto index = static_cast<std::size_t>(op);
    fail_status_[index] = status;
    fail_count_[index] = (status == kb::Status::Ok) ? 0U : count;
    fail_skip_[index] = skip;
  }
  /** @brief After `skip` Read() calls, the next returns its first byte inverted. */
  void FlipRead(uint32_t skip = 0U) noexcept {
    flip_armed_ = true;
    flip_skip_ = skip;
  }
  /** @brief After `skip` Program() calls, the next one is lost: it returns Ok and changes nothing.
   */
  void DropProgram(uint32_t skip = 0U) noexcept {
    drop_armed_ = true;
    drop_skip_ = skip;
  }
  /** @brief XORs the byte at `offset` with `mask`. */
  void Corrupt(uint32_t offset, uint8_t mask) noexcept {
    if (offset < Bytes) {
      mem_[offset] = static_cast<uint8_t>(mem_[offset] ^ mask);
    }
  }
  /** @brief The memory. */
  [[nodiscard]] std::span<const uint8_t> Memory() const noexcept {
    return std::span<const uint8_t>{mem_};
  }
  /** @brief Bytes changed by Erase() and Program() since construction. */
  [[nodiscard]] uint32_t BytesChanged() const noexcept {
    return changed_;
  }
  /** @brief Erase() calls since construction. */
  [[nodiscard]] uint32_t Erases() const noexcept {
    return erases_;
  }
  /** @brief Program() calls since construction. */
  [[nodiscard]] uint32_t Programs() const noexcept {
    return programs_;
  }
  /** @brief Program() calls refused because a byte was not erased. */
  [[nodiscard]] uint32_t Overwrites() const noexcept {
    return overwrites_;
  }

private:
  [[nodiscard]] kb::Status begin(MediumOp op, uint32_t offset, uint32_t bytes,
                                 bool aligned) noexcept {
    const auto index = static_cast<std::size_t>(op);
    kb::Status status = kb::Status::Ok;
    if (!powered_) {
      status = kb::Status::Fault;
    } else if ((fail_count_[index] != 0U) && (fail_skip_[index] != 0U)) {
      --fail_skip_[index];
      status = rangeCheck(offset, bytes, aligned);
    } else if (fail_count_[index] != 0U) {
      --fail_count_[index];
      status = fail_status_[index];
    } else {
      status = rangeCheck(offset, bytes, aligned);
    }
    return status;
  }

  [[nodiscard]] static kb::Status rangeCheck(uint32_t offset, uint32_t bytes,
                                             bool aligned) noexcept {
    const bool in_range = (offset <= Bytes) && (bytes <= (Bytes - offset));
    const bool unit_ok = !aligned || (((offset % Unit) == 0U) && ((bytes % Unit) == 0U));
    return (in_range && unit_ok) ? kb::Status::Ok : kb::Status::InvalidArgument;
  }

  [[nodiscard]] kb::Status change(uint32_t at, uint8_t value) noexcept {
    kb::Status status = kb::Status::Ok;
    if (cut_armed_ && (cut_left_ == 0U)) {
      mem_[at] = kTorn;
      powered_ = false;
      cut_armed_ = false;
      status = kb::Status::Fault;
    } else {
      if (cut_armed_) {
        --cut_left_;
      }
      mem_[at] = value;
      ++changed_;
    }
    return status;
  }

  std::array<uint8_t, Bytes> mem_{};
  bool powered_{true};
  bool cut_armed_{false};
  uint32_t cut_left_{0U};
  std::array<kb::Status, 3U> fail_status_{kb::Status::Ok, kb::Status::Ok, kb::Status::Ok};
  std::array<uint32_t, 3U> fail_count_{};
  std::array<uint32_t, 3U> fail_skip_{};
  bool drop_armed_{false};
  uint32_t drop_skip_{0U};
  bool flip_armed_{false};
  uint32_t flip_skip_{0U};
  uint32_t changed_{0U};
  uint32_t erases_{0U};
  uint32_t programs_{0U};
  uint32_t overwrites_{0U};
};

/** @brief A WriteGate a test opens and shuts. */
class FakeWriteGate {
public:
  /** @brief A gate, open or shut. */
  explicit FakeWriteGate(bool open = true) noexcept : open_(open) {}
  /** @brief Opens or shuts the gate (clears ShutAfter). */
  void Set(bool open) noexcept {
    open_ = open;
    shut_armed_ = false;
  }
  /** @brief The gate answers open `asks` more times, then shut. */
  void ShutAfter(uint32_t asks) noexcept {
    open_ = true;
    shut_armed_ = true;
    shut_left_ = asks;
  }
  /** @brief Times the gate was asked. */
  [[nodiscard]] uint32_t Asks() const noexcept {
    return asks_;
  }
  /** @brief WriteGate::IsOpen. */
  [[nodiscard]] bool IsOpen() const noexcept {
    ++asks_;
    if (shut_armed_) {
      if (shut_left_ == 0U) {
        open_ = false;
        shut_armed_ = false;
      } else {
        --shut_left_;
      }
    }
    return open_;
  }

private:
  // A gate is asked through a const reference; the test's counters change behind it.
  mutable bool open_;
  mutable bool shut_armed_{false};
  mutable uint32_t shut_left_{0U};
  mutable uint32_t asks_{0U};
};

static_assert(kb::iface::WriteGate<FakeWriteGate>, "FakeWriteGate satisfies WriteGate");

/**
 * @brief The medium of a FakeBlobStore: 2 KiB, program unit 8 (a G4-like double word), erase unit
 * 256 (each copy of the layout below is one unit).
 */
using FakeBlobStoreMedium = FakeBlobMedium<2048U, 8U, 256U>;

/**
 * @brief A ready BlobStore for HAL tests: keys 1 to 4, each with two 256-byte copies (capacity 232
 * bytes), on a FakeBlobStoreMedium reachable through Medium() for faults.
 */
class FakeBlobStore {
public:
  /** @brief The layout: key k has copies at (k - 1) x 512 and (k - 1) x 512 + 256. */
  static constexpr std::array<BlobSlot, 4U> kLayout{{
      {.key = 1U, .copy_a = 0U, .copy_b = 256U, .copy_bytes = 256U},
      {.key = 2U, .copy_a = 512U, .copy_b = 768U, .copy_bytes = 256U},
      {.key = 3U, .copy_a = 1024U, .copy_b = 1280U, .copy_bytes = 256U},
      {.key = 4U, .copy_a = 1536U, .copy_b = 1792U, .copy_bytes = 256U},
  }};

  FakeBlobStore() noexcept = default;
  FakeBlobStore(const FakeBlobStore&) = delete;
  FakeBlobStore& operator=(const FakeBlobStore&) = delete;
  FakeBlobStore(FakeBlobStore&&) = delete;
  FakeBlobStore& operator=(FakeBlobStore&&) = delete;
  ~FakeBlobStore() = default;

  /** @brief BlobStore::Read. */
  [[nodiscard]] kb::Result<std::size_t> Read(BlobKey key, std::span<uint8_t> out) noexcept {
    return store_.Read(key, out);
  }
  /** @brief BlobStore::Write. */
  [[nodiscard]] kb::Status Write(BlobKey key, std::span<const uint8_t> data,
                                 WriteGateRef gate) noexcept {
    return store_.Write(key, data, gate);
  }
  /** @brief BlobStore::Erase. */
  [[nodiscard]] kb::Status Erase(BlobKey key, WriteGateRef gate) noexcept {
    return store_.Erase(key, gate);
  }
  /** @brief BlobStore::Capacity. */
  [[nodiscard]] std::size_t Capacity(BlobKey key) const noexcept {
    return store_.Capacity(key);
  }
  /** @brief The medium, for power cuts and errors. */
  [[nodiscard]] FakeBlobStoreMedium& Medium() noexcept {
    return medium_;
  }

private:
  FakeBlobStoreMedium medium_{};
  TwoCopyBlobStore<FakeBlobStoreMedium> store_{medium_, kLayout};
};

static_assert(kb::iface::BlobMedium<FakeBlobStoreMedium>, "FakeBlobMedium satisfies BlobMedium");
static_assert(kb::iface::BlobStore<TwoCopyBlobStore<FakeBlobStoreMedium>>,
              "TwoCopyBlobStore satisfies BlobStore");
static_assert(kb::iface::BlobStore<FakeBlobStore>, "FakeBlobStore satisfies BlobStore");

} // namespace kb::iface::host

#endif // KB_INTERFACES_HOST_FAKE_BLOB_STORE_HPP
