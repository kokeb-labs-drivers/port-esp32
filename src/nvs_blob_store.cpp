// NvsBlobStore: the BlobStore rules (checks, the gate before the steps that can stall the core, the
// marker of a written key, the read back, the result table) over NVS. Platform-free; every SDK call
// goes through sdk.hpp (src/boundary/nvs_blob_store.cpp). SPDX-License-Identifier: MIT Copyright
// (c) 2026 The port-esp32 authors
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
// The value of a marker: its presence is what counts.
constexpr uint8_t kMarkerSet = 1U;

// The status of a failed NVS step of a Write or an Erase: Empty and CrcMismatch are answers of
// Read, so a step that reports them (a key that was not there, a value of another type) failed in a
// way the contract names no better than Fault.
kb::Status WriteStatus(int32_t err) noexcept {
  const kb::Status mapped = MapNvsErr(err);
  return ((mapped == kb::Status::Empty) || (mapped == kb::Status::CrcMismatch)) ? kb::Status::Fault
                                                                                : mapped;
}

// nvs_erase_key of any type; a key that is not there is as good as erased.
int32_t EraseGone(uint32_t handle, const char* key) noexcept {
  const int32_t err = sdk::NvsEraseKey(handle, key);
  return (err == nvs_err::kNotFound) ? esp_err::kOk : err;
}

// The blob first, the marker after it: a cut in between leaves "written and lost".
int32_t EraseBoth(uint32_t handle, const NvsBlobStore::NvsKey& name,
                  const NvsBlobStore::NvsKey& marker) noexcept {
  const int32_t blob_err = EraseGone(handle, name.data());
  return (blob_err == esp_err::kOk) ? EraseGone(handle, marker.data()) : blob_err;
}

// The marker first: a key whose blob is lost then never reads as "never written".
int32_t SetBoth(uint32_t handle, const NvsBlobStore::NvsKey& name,
                const NvsBlobStore::NvsKey& marker, std::span<const uint8_t> data) noexcept {
  const int32_t marker_err = sdk::NvsSetMarker(handle, marker.data(), kMarkerSet);
  return (marker_err == esp_err::kOk) ? sdk::NvsSetBlob(handle, name.data(), data) : marker_err;
}
} // namespace

NvsBlobStore::NvsBlobStore(const NvsBlobStoreConfig& config) noexcept
    : config_(config), ready_(NvsBlobConfigValid(config)) {}

NvsBlobStore::NvsKey NvsBlobStore::makeName(char prefix, kb::iface::BlobKey key) noexcept {
  NvsKey name{};
  name[0] = prefix;
  for (uint32_t digit = 0U; digit < 4U; ++digit) {
    const uint32_t shift = (3U - digit) * kNibbleBits;
    name[digit + 1U] = kHexDigits[(static_cast<uint32_t>(key) >> shift) & kNibbleMask];
  }
  name[5] = char{}; // the terminator
  return name;
}

NvsBlobStore::NvsKey NvsBlobStore::KeyName(kb::iface::BlobKey key) noexcept {
  return makeName('k', key);
}

NvsBlobStore::NvsKey NvsBlobStore::MarkerName(kb::iface::BlobKey key) noexcept {
  return makeName('m', key);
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

kb::Status NvsBlobStore::missing(const NvsKey& marker, int32_t& err) const noexcept {
  uint8_t value = 0U;
  const int32_t marker_err =
      sdk::NvsMarkerGet(config_.partition, config_.name_space, marker.data(), value);
  kb::Status status =
      kb::Status::CrcMismatch; // the marker is set: a record was written and is gone
  if (marker_err != esp_err::kOk) {
    err = marker_err;
    status = MapNvsErr(marker_err); // NOT_FOUND (no marker, no namespace) is Empty
  }
  return status;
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
    if (err == nvs_err::kNotFound) {
      // No blob: never written (no marker) or written and lost (the marker is set).
      status = missing(MarkerName(key), err);
    } else if (err != esp_err::kOk) {
      status = MapNvsErr(err);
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
  kb::Status status = MapNvsErr(err);
  if (err == esp_err::kOk) {
    status = (got == out.size()) ? kb::Status::Ok : kb::Status::CrcMismatch;
  } else if ((err == nvs_err::kNotFound) || (err == nvs_err::kInvalidLength)) {
    // The key was there a moment ago: NVS found its data damaged (and erased the data).
    status = kb::Status::CrcMismatch;
  } else {
    // Any other code: its mapping.
  }
  return status;
}

kb::Status NvsBlobStore::verify(const NvsKey& name, std::span<const uint8_t> data,
                                int32_t& err) const noexcept {
  if (data.empty()) {
    std::size_t stored = 0U;
    err = sdk::NvsBlobSize(config_.partition, config_.name_space, name.data(), stored);
    const kb::Status size_status = MapNvsErr(err);
    return ((err == esp_err::kOk) && (stored != 0U)) ? kb::Status::Fault : size_status;
  }
  const std::span<uint8_t> scratch = config_.scratch.first(data.size());
  const kb::Status read_status = readData(name, scratch, err);
  return ((read_status == kb::Status::Ok) && !std::equal(data.begin(), data.end(), scratch.begin()))
             ? kb::Status::Fault
             : read_status;
}

kb::Status NvsBlobStore::readBack(const NvsKey& name, std::span<const uint8_t> data) noexcept {
  int32_t err = esp_err::kOk;
  const kb::Status status = verify(name, data, err);
  // A record that was just stored and is not there, or not whole, is a failed write.
  const bool read_answer = (status == kb::Status::Empty) || (status == kb::Status::CrcMismatch) ||
                           (status == kb::Status::OutOfRange);
  return error_.Set(read_answer ? kb::Status::Fault : status, err);
}

kb::Status NvsBlobStore::readBackGone(const NvsKey& name, const NvsKey& marker) noexcept {
  std::size_t stored = 0U;
  int32_t err = sdk::NvsBlobSize(config_.partition, config_.name_space, name.data(), stored);
  kb::Status status = WriteStatus(err);
  if (err == nvs_err::kNotFound) {
    // The blob is gone; the marker must be gone too (a set marker would read as CrcMismatch).
    const kb::Status marked = missing(marker, err);
    if (marked == kb::Status::Empty) {
      status = kb::Status::Ok;
    } else if (marked == kb::Status::CrcMismatch) {
      status = kb::Status::Fault; // still marked
    } else {
      status = marked; // the check of the marker failed: its status
    }
  } else if (err == esp_err::kOk) {
    status = kb::Status::Fault; // still there
  } else {
    // The read back itself failed: its status.
  }
  return error_.Set(status, err);
}

bool NvsBlobStore::eraseNeeded(const NvsKey& name, const NvsKey& marker, kb::Status& status,
                               int32_t& err) noexcept {
  std::size_t stored = 0U;
  err = sdk::NvsBlobSize(config_.partition, config_.name_space, name.data(), stored);
  bool needed = true;
  status = kb::Status::Ok;
  if (err == nvs_err::kNotFound) {
    // No blob: a set marker (a record written and lost) still has to go.
    const kb::Status marked = missing(marker, err);
    needed = (marked == kb::Status::CrcMismatch);
    if (!needed && (marked != kb::Status::Empty)) {
      status = marked; // the check of the marker failed: its status
    }
  } else if ((err != esp_err::kOk) && (err != nvs_err::kTypeMismatch)) {
    // A key that holds another type is there (erasing it is what was asked); any other error stops.
    needed = false;
    status = WriteStatus(err);
  } else {
    // The blob is there.
  }
  return needed;
}

kb::Status NvsBlobStore::step(const NvsKey& name, const NvsKey& marker,
                              std::span<const uint8_t> data, bool erase, uint32_t handle) noexcept {
  int32_t err = erase ? EraseBoth(handle, name, marker) : SetBoth(handle, name, marker, data);
  kb::Status status = error_.Set(WriteStatus(err), err);
  if (status == kb::Status::Ok) {
    // No second gate ask: nvs_commit does no flash work (nvs_handle_simple.cpp,
    // NVSHandleSimple::commit).
    err = sdk::NvsCommit(handle);
    status = error_.Set(WriteStatus(err), err);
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
  // The one ask: after it nothing in the call stops short of the end, and a shut gate changed
  // nothing.
  if (!gate.IsOpen()) {
    return error_.Set(kb::Status::NotPermitted, esp_err::kOk);
  }
  const NvsKey name = KeyName(key);
  const NvsKey marker = MarkerName(key);
  int32_t check_err = esp_err::kOk;
  if (erase && !eraseNeeded(name, marker, status, check_err)) {
    // Nothing stored (or the check failed): nothing to stall for.
    return error_.Set(status, check_err);
  }
  uint32_t handle = 0U;
  const int32_t open_err = sdk::NvsOpenWrite(config_.partition, config_.name_space, handle);
  status = error_.Set(WriteStatus(open_err), open_err);
  if (status == kb::Status::Ok) {
    status = step(name, marker, data, erase, handle);
    sdk::NvsClose(handle);
  }
  if (status == kb::Status::Ok) {
    status = erase ? readBackGone(name, marker) : readBack(name, data);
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
