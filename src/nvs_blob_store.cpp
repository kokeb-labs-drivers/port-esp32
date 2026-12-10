// NvsBlobStore: the BlobStore rules (checks, the gate before each step that can stall the core, the
// read back, the result table) over NVS. Platform-free; every SDK call goes through sdk.hpp
// (src/boundary/nvs_blob_store.cpp). SPDX-License-Identifier: MIT Copyright (c) 2026 The port-esp32
// authors
#include "kb/port/esp32/nvs_blob_store.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "kb/interfaces/blob_store.hpp"
#include "kb/port/esp32/error.hpp"
#include "kb/utils/result.hpp"
#include "kb/utils/status.hpp"
#include "sdk.hpp"

namespace kb::port::esp32 {

namespace {
constexpr std::array<char, 16> kHexDigits{
    {'0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'}};
constexpr uint32_t kNibbleBits = 4U;
constexpr uint32_t kNibbleMask = 0xFU;

// The status of a failed NVS step of a Write or an Erase: Empty and CrcMismatch are answers of
// Read, so a step that reports them (a key that was not there, a value of another type) failed in a
// way the contract names no better than Fault.
kb::Status WriteStatus(int32_t err) noexcept {
  const kb::Status mapped = MapNvsErr(err);
  return ((mapped == kb::Status::Empty) || (mapped == kb::Status::CrcMismatch)) ? kb::Status::Fault
                                                                                : mapped;
}
} // namespace

NvsBlobStore::NvsBlobStore(const NvsBlobStoreConfig& config) noexcept
    : config_(config), ready_(NvsBlobConfigValid(config)) {}

NvsBlobStore::NvsKey NvsBlobStore::KeyName(kb::iface::BlobKey key) noexcept {
  NvsKey name{};
  name[0] = 'k';
  for (uint32_t digit = 0U; digit < 4U; ++digit) {
    const uint32_t shift = (3U - digit) * kNibbleBits;
    name[digit + 1U] = kHexDigits[(static_cast<uint32_t>(key) >> shift) & kNibbleMask];
  }
  name[5] = char{}; // the terminator
  return name;
}

const NvsBlobEntry* NvsBlobStore::find(kb::iface::BlobKey key) const noexcept {
  const NvsBlobEntry* found = nullptr;
  for (const NvsBlobEntry& entry : config_.entries) {
    if (entry.key == key) {
      found = &entry;
    }
  }
  return found;
}

std::size_t NvsBlobStore::Capacity(kb::iface::BlobKey key) const noexcept {
  const NvsBlobEntry* entry = ready_ ? find(key) : nullptr;
  return (entry != nullptr) ? entry->capacity : 0U;
}

const NvsBlobEntry* NvsBlobStore::lookup(kb::iface::BlobKey key,
                                         kb::Status& status) const noexcept {
  const NvsBlobEntry* entry = nullptr;
  status = kb::Status::Ok;
  if (!ready_) {
    status = kb::Status::NotReady;
  } else {
    entry = find(key);
    if (entry == nullptr) {
      status = kb::Status::InvalidArgument;
    }
  }
  return entry;
}

kb::Result<std::size_t> NvsBlobStore::Read(kb::iface::BlobKey key,
                                           std::span<uint8_t> out) noexcept {
  using Result = kb::Result<std::size_t>;
  kb::Status status = kb::Status::Ok;
  const NvsBlobEntry* entry = lookup(key, status);
  int32_t err = esp_err::kOk;
  std::size_t stored = 0U;
  if (entry != nullptr) {
    const NvsKey name = KeyName(key);
    err = sdk::NvsBlobSize(config_.partition, config_.name_space, name.data(), stored);
    if (err != esp_err::kOk) {
      status = MapNvsErr(err); // a missing key or namespace is Empty
    } else if (stored > entry->capacity) {
      status = kb::Status::CrcMismatch; // not a record of this table
    } else if (stored > out.size()) {
      status = kb::Status::OutOfRange;
    } else {
      status = (stored == 0U) ? kb::Status::Ok : readData(name, out.first(stored), err);
    }
  }
  static_cast<void>(error_.Set(status, err));
  return (status == kb::Status::Ok) ? Result::Success(stored)
                                    : Result::Failure(status, VendorCode(err));
}

kb::Status NvsBlobStore::readData(const NvsKey& name, std::span<uint8_t> out,
                                  int32_t& err) const noexcept {
  std::size_t got = 0U;
  err = sdk::NvsBlobRead(config_.partition, config_.name_space, name.data(), out, got);
  kb::Status status = kb::Status::Ok;
  if (err == esp_err::kOk) {
    status = (got == out.size()) ? kb::Status::Ok : kb::Status::CrcMismatch;
  } else if ((err == nvs_err::kNotFound) || (err == nvs_err::kInvalidLength)) {
    // The key was there a moment ago: NVS found its data damaged (it removes the entry when it
    // does).
    status = kb::Status::CrcMismatch;
  } else {
    status = MapNvsErr(err);
  }
  return status;
}

kb::Status NvsBlobStore::readBack(const NvsKey& name, std::span<const uint8_t> data) noexcept {
  kb::Status status = kb::Status::Ok;
  int32_t err = esp_err::kOk;
  if (data.empty()) {
    std::size_t stored = 0U;
    err = sdk::NvsBlobSize(config_.partition, config_.name_space, name.data(), stored);
    if (err != esp_err::kOk) {
      status = MapNvsErr(err);
    } else {
      status = (stored == 0U) ? kb::Status::Ok : kb::Status::Fault;
    }
  } else {
    const std::span<uint8_t> scratch = config_.scratch.first(data.size());
    status = readData(name, scratch, err);
    if (status == kb::Status::Ok) {
      status = std::equal(data.begin(), data.end(), scratch.begin()) ? kb::Status::Ok
                                                                     : kb::Status::Fault;
    }
  }
  // A record that was just stored and is not there, or not whole, is a failed write.
  const bool read_answer = (status == kb::Status::Empty) || (status == kb::Status::CrcMismatch) ||
                           (status == kb::Status::OutOfRange);
  return error_.Set(read_answer ? kb::Status::Fault : status, err);
}

kb::Status NvsBlobStore::readBackGone(const NvsKey& name) noexcept {
  std::size_t stored = 0U;
  const int32_t err = sdk::NvsBlobSize(config_.partition, config_.name_space, name.data(), stored);
  kb::Status status = WriteStatus(err);
  if (err == nvs_err::kNotFound) {
    status = kb::Status::Ok; // gone, as asked
  } else if ((err == esp_err::kOk) || (err == nvs_err::kTypeMismatch)) {
    status = kb::Status::Fault; // still there
  } else {
    // The read back itself failed: its status.
  }
  return error_.Set(status, err);
}

kb::Status NvsBlobStore::step(const NvsKey& name, std::span<const uint8_t> data, bool erase,
                              uint32_t handle, kb::iface::WriteGateRef gate) noexcept {
  int32_t err =
      erase ? sdk::NvsEraseKey(handle, name.data()) : sdk::NvsSetBlob(handle, name.data(), data);
  if (erase && (err == nvs_err::kNotFound)) {
    err = esp_err::kOk; // gone already
  }
  kb::Status status = error_.Set(WriteStatus(err), err);
  if (status == kb::Status::Ok) {
    if (gate.IsOpen()) {
      err = sdk::NvsCommit(handle);
      status = error_.Set(WriteStatus(err), err);
    } else {
      // The entry is stored or removed (NVS does it when the call returns); only the commit is
      // refused.
      status = error_.Set(kb::Status::NotPermitted, esp_err::kOk);
    }
  }
  return status;
}

kb::Status NvsBlobStore::mutate(kb::iface::BlobKey key, std::span<const uint8_t> data, bool erase,
                                kb::iface::WriteGateRef gate) noexcept {
  kb::Status status = kb::Status::Ok;
  const NvsBlobEntry* entry = lookup(key, status);
  if ((entry != nullptr) && (data.size() > entry->capacity)) {
    status = kb::Status::OutOfRange;
  }
  if (status != kb::Status::Ok) {
    return error_.Set(status, esp_err::kOk);
  }
  if (!gate.IsOpen()) {
    return error_.Set(kb::Status::NotPermitted, esp_err::kOk);
  }
  const NvsKey name = KeyName(key);
  if (erase) {
    // Nothing stored: nothing to stall for.
    std::size_t stored = 0U;
    const int32_t err =
        sdk::NvsBlobSize(config_.partition, config_.name_space, name.data(), stored);
    // A key that holds another type is there: erasing it is what was asked.
    if ((err != esp_err::kOk) && (err != nvs_err::kTypeMismatch)) {
      return error_.Set((err == nvs_err::kNotFound) ? kb::Status::Ok : WriteStatus(err), err);
    }
  }
  uint32_t handle = 0U;
  const int32_t open_err = sdk::NvsOpenWrite(config_.partition, config_.name_space, handle);
  status = error_.Set(WriteStatus(open_err), open_err);
  if (status == kb::Status::Ok) {
    status = step(name, data, erase, handle, gate);
    sdk::NvsClose(handle);
  }
  if (status == kb::Status::Ok) {
    status = erase ? readBackGone(name) : readBack(name, data);
  }
  return status;
}

kb::Status NvsBlobStore::Write(kb::iface::BlobKey key, std::span<const uint8_t> data,
                               kb::iface::WriteGateRef gate) noexcept {
  return mutate(key, data, false, gate);
}

kb::Status NvsBlobStore::Erase(kb::iface::BlobKey key, kb::iface::WriteGateRef gate) noexcept {
  return mutate(key, std::span<const uint8_t>{}, true, gate);
}

} // namespace kb::port::esp32
