// clang-format off
/**
 * @file nvs_blob_store.hpp
 * @brief `kb::port::esp32::NvsBlobStore`: records that survive a reset, kept in the ESP-IDF
 * non-volatile storage (NVS), as `kb::iface::BlobStore` (kb-core ADR-0042).
 *
 * | Call | What |
 * | --- | --- |
 * | `Read(key, out)` | The record of `key`: `Empty` when there is none, `CrcMismatch` when NVS holds one it cannot give back intact |
 * | `Write(key, data, gate)` | Gate, `nvs_set_blob`, gate, `nvs_commit`, then a read back; `NotPermitted` while the gate is shut |
 * | `Erase(key, gate)` | The same with `nvs_erase_key`; erasing a record that is not there is `Ok` |
 * | `Capacity(key)` | The largest record of `key` (from the table the application gives); 0 for another key |
 *
 * What is stored: one NVS blob per key, in one namespace of one NVS partition, holding the record bytes
 * as given (no header of the port's own). The NVS key is `k` and the four lower-case hex digits of the
 * `BlobKey` (`k0001`); the namespace and the partition label come from `NvsBlobStoreConfig`. Everything
 * the store uses is static: the table of keys and the read-back buffer belong to the application and
 * must outlive the store; nothing is allocated and nothing waits (NVS takes its own lock inside each
 * call).
 *
 * Power cut at any instant: NVS writes a blob in three steps (the new chunks, then the index item that
 * makes them current, then the removal of the old ones), and a step cut short is dropped when NVS
 * starts again, so `Read` gives the record from before or the new one (ESP-IDF v5.5 `nvs_storage.cpp`,
 * "Write the blob with new version"). The port relies on that and keeps no second copy of its own: the
 * old version NVS leaves in place until the index switches is the second copy, and a second record per
 * key would double the flash used and the wear for a copy the same NVS code would manage. What NVS does
 * not give is a signal for a record it dropped: an entry whose header fails its check is removed when
 * NVS starts, and one whose data fails its check is removed when it is read, so a record lost that way
 * later reads `Empty`, not `CrcMismatch` (`CrcMismatch` is the first read of a record whose data check
 * fails). A record that must not be lost silently carries its own version and CRC (the HAL's record
 * does) and is told apart from "never written" by a marker the HAL keeps elsewhere.
 *
 * The gate is asked before the step that can stall the core (opening the namespace for writing,
 * which may create it, and writing the entry) and again before `nvs_commit`. On ESP-IDF v5.5 the entry
 * is in flash when `nvs_set_blob` returns and `nvs_commit` does no flash work, so a gate that shuts
 * between the two answers `NotPermitted` with the new record already stored: `Read` then gives the new
 * record, never a mix. Treat `NotPermitted` as "not saved" and write again when the gate is open (the
 * same bytes again write nothing). A gate that is shut at the first ask changes nothing.
 *
 * | Result | Read | Write, Erase |
 * | --- | --- | --- |
 * | `Ok` | The record is in `out` (it may be 0 bytes) | Stored (or removed) and read back |
 * | `Empty` | No record (NVS has no such key, or no such namespace) | - |
 * | `CrcMismatch` | NVS has the key but not its data intact (the data check failed, an inconsistent size, another type under the key, or a record longer than `Capacity`) | - |
 * | `OutOfRange` | `out` is shorter than the record; nothing is copied | `data` is longer than `Capacity(key)`; nothing was done |
 * | `InvalidArgument` | The table has no `key` | The table has no `key` |
 * | `NotPermitted` | - | The gate was shut at an ask |
 * | `NotReady` | The configuration is invalid, or NVS is not initialised (`nvs_flash_init` is the application's) | As Read |
 * | `Full` | - | The partition has no room for the new version (the old record stays) |
 * | other | NVS or the flash driver failed; the `esp_err_t` is in `Detail()` | As Read; a read back that differs is `Fault` |
 *
 * Every NVS error is mapped by `MapNvsErr()` (docs/peripherals/nvs-blob-store.md lists them all). One
 * owner context calls the store, as the contract says. Never from an interrupt or a real-time
 * context: a flash write stalls the cache for the length of the write (tens of milliseconds when NVS
 * erases a sector to free a page) and the call itself
 * takes as long as the partition's garbage collection needs.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The port-esp32 authors
 */
// clang-format on
#ifndef KB_PORT_ESP32_NVS_BLOB_STORE_HPP
#define KB_PORT_ESP32_NVS_BLOB_STORE_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "kb/interfaces/blob_store.hpp"
#include "kb/port/esp32/error.hpp"
#include "kb/utils/result.hpp"
#include "kb/utils/status.hpp"

namespace kb::port::esp32 {

/** @brief The `esp_err_t` values of NVS (`nvs.h`) this port names; checked against the SDK in
 * src/boundary/nvs_blob_store.cpp. */
namespace nvs_err {
inline constexpr int32_t kNotInitialized = 0x1101;     ///< ESP_ERR_NVS_NOT_INITIALIZED.
inline constexpr int32_t kNotFound = 0x1102;           ///< ESP_ERR_NVS_NOT_FOUND.
inline constexpr int32_t kTypeMismatch = 0x1103;       ///< ESP_ERR_NVS_TYPE_MISMATCH.
inline constexpr int32_t kReadOnly = 0x1104;           ///< ESP_ERR_NVS_READ_ONLY.
inline constexpr int32_t kNotEnoughSpace = 0x1105;     ///< ESP_ERR_NVS_NOT_ENOUGH_SPACE.
inline constexpr int32_t kInvalidName = 0x1106;        ///< ESP_ERR_NVS_INVALID_NAME (v5.x).
inline constexpr int32_t kInvalidHandle = 0x1107;      ///< ESP_ERR_NVS_INVALID_HANDLE.
inline constexpr int32_t kRemoveFailed = 0x1108;       ///< ESP_ERR_NVS_REMOVE_FAILED.
inline constexpr int32_t kKeyTooLong = 0x1109;         ///< ESP_ERR_NVS_KEY_TOO_LONG.
inline constexpr int32_t kPageFull = 0x110A;           ///< ESP_ERR_NVS_PAGE_FULL.
inline constexpr int32_t kInvalidState = 0x110B;       ///< ESP_ERR_NVS_INVALID_STATE.
inline constexpr int32_t kInvalidLength = 0x110C;      ///< ESP_ERR_NVS_INVALID_LENGTH.
inline constexpr int32_t kNoFreePages = 0x110D;        ///< ESP_ERR_NVS_NO_FREE_PAGES.
inline constexpr int32_t kValueTooLong = 0x110E;       ///< ESP_ERR_NVS_VALUE_TOO_LONG.
inline constexpr int32_t kPartNotFound = 0x110F;       ///< ESP_ERR_NVS_PART_NOT_FOUND.
inline constexpr int32_t kNewVersionFound = 0x1110;    ///< ESP_ERR_NVS_NEW_VERSION_FOUND.
inline constexpr int32_t kXtsEncrFailed = 0x1111;      ///< ESP_ERR_NVS_XTS_ENCR_FAILED.
inline constexpr int32_t kXtsDecrFailed = 0x1112;      ///< ESP_ERR_NVS_XTS_DECR_FAILED.
inline constexpr int32_t kXtsCfgFailed = 0x1113;       ///< ESP_ERR_NVS_XTS_CFG_FAILED.
inline constexpr int32_t kXtsCfgNotFound = 0x1114;     ///< ESP_ERR_NVS_XTS_CFG_NOT_FOUND.
inline constexpr int32_t kEncrNotSupported = 0x1115;   ///< ESP_ERR_NVS_ENCR_NOT_SUPPORTED.
inline constexpr int32_t kKeysNotInitialized = 0x1116; ///< ESP_ERR_NVS_KEYS_NOT_INITIALIZED.
inline constexpr int32_t kCorruptKeyPart = 0x1117;     ///< ESP_ERR_NVS_CORRUPT_KEY_PART.
inline constexpr int32_t kContentDiffers = 0x1118;     ///< ESP_ERR_NVS_CONTENT_DIFFERS.
inline constexpr int32_t kWrongEncryption = 0x1119;    ///< ESP_ERR_NVS_WRONG_ENCRYPTION.
} // namespace nvs_err

/**
 * @brief The general mapping of an NVS `esp_err_t` to kb::Status (a table in
 * docs/peripherals/nvs-blob-store.md); a code that is not an NVS code goes through `MapEspErr()`.
 * `Read` refines three codes by where they occur (a missing key is `Empty`, a missing or short
 * data read is `CrcMismatch`).
 */
[[nodiscard]] constexpr kb::Status MapNvsErr(int32_t err) noexcept {
  kb::Status status = MapEspErr(err);
  switch (err) {
  case nvs_err::kNotInitialized:
  case nvs_err::kInvalidState:
  case nvs_err::kPartNotFound:
  case nvs_err::kXtsCfgNotFound:
  case nvs_err::kKeysNotInitialized:
    status = kb::Status::NotReady;
    break;
  case nvs_err::kNotFound:
    status = kb::Status::Empty;
    break;
  case nvs_err::kTypeMismatch:
    status = kb::Status::CrcMismatch;
    break;
  case nvs_err::kNotEnoughSpace:
  case nvs_err::kNoFreePages:
    status = kb::Status::Full;
    break;
  case nvs_err::kInvalidName:
  case nvs_err::kKeyTooLong:
    status = kb::Status::InvalidArgument;
    break;
  case nvs_err::kInvalidLength:
  case nvs_err::kValueTooLong:
    status = kb::Status::OutOfRange;
    break;
  case nvs_err::kNewVersionFound:
  case nvs_err::kEncrNotSupported:
    status = kb::Status::Unsupported;
    break;
  case nvs_err::kReadOnly:
  case nvs_err::kInvalidHandle:
  case nvs_err::kRemoveFailed:
  case nvs_err::kPageFull:
  case nvs_err::kXtsEncrFailed:
  case nvs_err::kXtsDecrFailed:
  case nvs_err::kXtsCfgFailed:
  case nvs_err::kCorruptKeyPart:
  case nvs_err::kContentDiffers:
  case nvs_err::kWrongEncryption:
    status = kb::Status::Fault;
    break;
  default:
    break; // ESP_OK and the codes of esp_err.h: the general mapping above
  }
  return status;
}

/** @brief The longest namespace or partition label NVS accepts (`NVS_NS_NAME_MAX_SIZE` less the
 * terminator; checked against the SDK). */
inline constexpr std::size_t kNvsNameMaxChars = 15U;

/** @brief The largest record a key can hold: the data area of one NVS page (125 entries of 32
 * bytes), so a record never spans pages (the page layout is in the docs page; the SDK keeps it
 * internal, so it is not checked at build time). */
inline constexpr std::size_t kNvsRecordMaxBytes = 4000U;

/** @brief One key of the store and the largest record it holds. */
struct NvsBlobEntry {
  kb::iface::BlobKey key; ///< The HAL's name of the record.
  uint16_t capacity;      ///< The largest record, 1 to `kNvsRecordMaxBytes`.
};

/** @brief What the store is built on. The table and the buffer belong to the application and
 * outlive the store. */
struct NvsBlobStoreConfig {
  /** @brief The NVS partition label (`"nvs"` is ESP-IDF's default). 1 to 15 characters. */
  const char* partition{"nvs"};
  /** @brief The NVS namespace of this store, 1 to 15 characters; one namespace per store. */
  const char* name_space{nullptr};
  /** @brief The keys the store has, each once. */
  std::span<const NvsBlobEntry> entries;
  /**
   * @brief Memory for the read back after a write, at least as long as the largest capacity. The
   * store writes it with every `Write` and nowhere else.
   */
  std::span<uint8_t> scratch;
};

/**
 * @brief True when `config` can be used: a namespace and a partition of 1 to 15 characters, at
 * least one key, no key twice, every capacity 1 to `kNvsRecordMaxBytes`, and a read-back buffer
 * that holds the largest. Usable in a `static_assert` for a constant table.
 */
[[nodiscard]] constexpr bool NvsBlobConfigValid(const NvsBlobStoreConfig& config) noexcept {
  const auto name_ok = [](const char* name) constexpr noexcept {
    std::size_t length = 0U;
    while ((name != nullptr) && (name[length] != char{}) && (length <= kNvsNameMaxChars)) {
      ++length;
    }
    return (name != nullptr) && (length >= 1U) && (length <= kNvsNameMaxChars);
  };
  bool valid = name_ok(config.partition) && name_ok(config.name_space) && !config.entries.empty();
  std::size_t largest = 0U;
  for (std::size_t i = 0U; valid && (i < config.entries.size()); ++i) {
    const NvsBlobEntry& entry = config.entries[i];
    valid = (entry.capacity >= 1U) && (entry.capacity <= kNvsRecordMaxBytes);
    largest = (entry.capacity > largest) ? entry.capacity : largest;
    for (std::size_t j = 0U; valid && (j < i); ++j) {
      valid = (config.entries[j].key != entry.key);
    }
  }
  return valid && (config.scratch.size() >= largest);
}

/** @brief Records in NVS; satisfies kb::iface::BlobStore. */
class NvsBlobStore {
public:
  /** @brief The NVS key of a record: `k` and four hex digits, then the terminator. */
  static constexpr std::size_t kKeyNameBytes = 6U;
  /** @brief The NVS key as characters. */
  using NvsKey = std::array<char, kKeyNameBytes>;

  /** @brief Keeps `config` and checks it; touches nothing in NVS. An invalid configuration gives a
   * store that answers `NotReady` to everything (`Ready()` is false). */
  explicit NvsBlobStore(const NvsBlobStoreConfig& config) noexcept;
  NvsBlobStore(const NvsBlobStore&) = delete;
  NvsBlobStore& operator=(const NvsBlobStore&) = delete;
  NvsBlobStore(NvsBlobStore&&) = delete;
  NvsBlobStore& operator=(NvsBlobStore&&) = delete;
  /** @brief Does nothing: what is stored stays. */
  ~NvsBlobStore() noexcept = default;

  /** @brief BlobStore::Read (see the table above). */
  [[nodiscard]] kb::Result<std::size_t> Read(kb::iface::BlobKey key,
                                             std::span<uint8_t> out) noexcept;
  /** @brief BlobStore::Write: the gate is asked before the NVS write and before the commit. */
  [[nodiscard]] kb::Status Write(kb::iface::BlobKey key, std::span<const uint8_t> data,
                                 kb::iface::WriteGateRef gate) noexcept;
  /** @brief BlobStore::Erase: the same steps as `Write`; a key with no record is `Ok`. */
  [[nodiscard]] kb::Status Erase(kb::iface::BlobKey key, kb::iface::WriteGateRef gate) noexcept;
  /** @brief BlobStore::Capacity. */
  [[nodiscard]] std::size_t Capacity(kb::iface::BlobKey key) const noexcept;
  /** @brief True when the configuration passed `NvsBlobConfigValid()`. */
  [[nodiscard]] bool Ready() const noexcept {
    return ready_;
  }
  /** @brief The outcome of the last call with the `esp_err_t` behind it (one owner context). */
  [[nodiscard]] kb::Result<void> LastError() const noexcept {
    return error_.Get();
  }
  /** @brief The NVS key of `key`: `k` and four lower-case hex digits (`k00ab`). */
  [[nodiscard]] static NvsKey KeyName(kb::iface::BlobKey key) noexcept;

private:
  [[nodiscard]] const NvsBlobEntry* find(kb::iface::BlobKey key) const noexcept;
  /** @brief The entry of `key`; null with `status` NotReady (invalid configuration) or
   * InvalidArgument (not in the table), else Ok. */
  [[nodiscard]] const NvsBlobEntry* lookup(kb::iface::BlobKey key,
                                           kb::Status& status) const noexcept;
  /** @brief Write and Erase: the checks, the gate, the NVS steps, the read back. */
  [[nodiscard]] kb::Status mutate(kb::iface::BlobKey key, std::span<const uint8_t> data, bool erase,
                                  kb::iface::WriteGateRef gate) noexcept;
  /** @brief The write (or erase) itself, then the gate, then the commit. */
  [[nodiscard]] kb::Status step(const NvsKey& name, std::span<const uint8_t> data, bool erase,
                                uint32_t handle, kb::iface::WriteGateRef gate) noexcept;
  /** @brief Reads `out.size()` bytes of the record; `err` is the SDK's code. */
  [[nodiscard]] kb::Status readData(const NvsKey& name, std::span<uint8_t> out,
                                    int32_t& err) const noexcept;
  [[nodiscard]] kb::Status readBack(const NvsKey& name, std::span<const uint8_t> data) noexcept;
  [[nodiscard]] kb::Status readBackGone(const NvsKey& name) noexcept;

  NvsBlobStoreConfig config_;
  bool ready_;
  LastErrorRecord error_;
};

static_assert(kb::iface::BlobStore<NvsBlobStore>);

} // namespace kb::port::esp32

#endif // KB_PORT_ESP32_NVS_BLOB_STORE_HPP
