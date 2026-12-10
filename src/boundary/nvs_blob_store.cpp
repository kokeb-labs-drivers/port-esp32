// Boundary file (deviations/boundary-files.yml): the NVS calls of ESP-IDF v5.5 (nvs_flash
// component) behind sdk.hpp. SPDX-License-Identifier: MIT Copyright (c) 2026 The port-esp32 authors
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

#include "esp_err.h"
#include "kb/port/esp32/nvs_blob_store.hpp"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdk.hpp"

namespace kb::port::esp32::sdk {

// The NVS error codes the mapping names, and the limits the port assumes, against the SDK.
static_assert(nvs_err::kNotInitialized == ESP_ERR_NVS_NOT_INITIALIZED);
static_assert(nvs_err::kNotFound == ESP_ERR_NVS_NOT_FOUND);
static_assert(nvs_err::kTypeMismatch == ESP_ERR_NVS_TYPE_MISMATCH);
static_assert(nvs_err::kReadOnly == ESP_ERR_NVS_READ_ONLY);
static_assert(nvs_err::kNotEnoughSpace == ESP_ERR_NVS_NOT_ENOUGH_SPACE);
static_assert(nvs_err::kInvalidName == ESP_ERR_NVS_INVALID_NAME);
static_assert(nvs_err::kInvalidHandle == ESP_ERR_NVS_INVALID_HANDLE);
static_assert(nvs_err::kRemoveFailed == ESP_ERR_NVS_REMOVE_FAILED);
static_assert(nvs_err::kKeyTooLong == ESP_ERR_NVS_KEY_TOO_LONG);
static_assert(nvs_err::kPageFull == ESP_ERR_NVS_PAGE_FULL);
static_assert(nvs_err::kInvalidState == ESP_ERR_NVS_INVALID_STATE);
static_assert(nvs_err::kInvalidLength == ESP_ERR_NVS_INVALID_LENGTH);
static_assert(nvs_err::kNoFreePages == ESP_ERR_NVS_NO_FREE_PAGES);
static_assert(nvs_err::kValueTooLong == ESP_ERR_NVS_VALUE_TOO_LONG);
static_assert(nvs_err::kPartNotFound == ESP_ERR_NVS_PART_NOT_FOUND);
static_assert(nvs_err::kNewVersionFound == ESP_ERR_NVS_NEW_VERSION_FOUND);
static_assert(nvs_err::kXtsEncrFailed == ESP_ERR_NVS_XTS_ENCR_FAILED);
static_assert(nvs_err::kXtsDecrFailed == ESP_ERR_NVS_XTS_DECR_FAILED);
static_assert(nvs_err::kXtsCfgFailed == ESP_ERR_NVS_XTS_CFG_FAILED);
static_assert(nvs_err::kXtsCfgNotFound == ESP_ERR_NVS_XTS_CFG_NOT_FOUND);
static_assert(nvs_err::kEncrNotSupported == ESP_ERR_NVS_ENCR_NOT_SUPPORTED);
static_assert(nvs_err::kKeysNotInitialized == ESP_ERR_NVS_KEYS_NOT_INITIALIZED);
static_assert(nvs_err::kCorruptKeyPart == ESP_ERR_NVS_CORRUPT_KEY_PART);
static_assert(nvs_err::kContentDiffers == ESP_ERR_NVS_CONTENT_DIFFERS);
static_assert(nvs_err::kWrongEncryption == ESP_ERR_NVS_WRONG_ENCRYPTION);
static_assert(kNvsNameMaxChars == (NVS_NS_NAME_MAX_SIZE - 1));
static_assert(NvsBlobStore::kKeyNameBytes <= NVS_KEY_NAME_MAX_SIZE);
static_assert(std::is_same_v<NvsHandle, nvs_handle_t>);
static_assert(sizeof(NVS_DEFAULT_PART_NAME) ==
              sizeof("nvs")); // the port's default label is ESP-IDF's

namespace {
// nvs_set_blob and nvs_get_blob take a pointer even for an empty record.
constexpr uint8_t kNoBytes = 0U;
} // namespace

int32_t NvsBlobSize(const char* partition, const char* name_space, const char* key,
                    std::size_t& bytes) noexcept {
  nvs_handle_t handle = 0U;
  auto err =
      static_cast<int32_t>(nvs_open_from_partition(partition, name_space, NVS_READONLY, &handle));
  if (err == ESP_OK) {
    std::size_t length = 0U;
    err = static_cast<int32_t>(nvs_get_blob(handle, key, nullptr, &length));
    nvs_close(handle);
    bytes = length;
  }
  return err;
}

int32_t NvsBlobRead(const char* partition, const char* name_space, const char* key,
                    std::span<uint8_t> out, std::size_t& bytes) noexcept {
  nvs_handle_t handle = 0U;
  auto err =
      static_cast<int32_t>(nvs_open_from_partition(partition, name_space, NVS_READONLY, &handle));
  if (err == ESP_OK) {
    std::size_t length = out.size();
    err = static_cast<int32_t>(nvs_get_blob(handle, key, out.data(), &length));
    nvs_close(handle);
    bytes = length;
  }
  return err;
}

int32_t NvsOpenWrite(const char* partition, const char* name_space, NvsHandle& handle) noexcept {
  nvs_handle_t opened = 0U;
  const auto err =
      static_cast<int32_t>(nvs_open_from_partition(partition, name_space, NVS_READWRITE, &opened));
  handle = opened;
  return err;
}

int32_t NvsMarkerGet(const char* partition, const char* name_space, const char* key,
                     uint8_t& value) noexcept {
  nvs_handle_t handle = 0U;
  auto err =
      static_cast<int32_t>(nvs_open_from_partition(partition, name_space, NVS_READONLY, &handle));
  if (err == ESP_OK) {
    uint8_t stored = 0U;
    err = static_cast<int32_t>(nvs_get_u8(handle, key, &stored));
    nvs_close(handle);
    value = stored;
  }
  return err;
}

int32_t NvsSetMarker(NvsHandle handle, const char* key, uint8_t value) noexcept {
  return static_cast<int32_t>(nvs_set_u8(handle, key, value));
}

int32_t NvsSetBlob(NvsHandle handle, const char* key, std::span<const uint8_t> data) noexcept {
  const uint8_t* bytes = data.empty() ? &kNoBytes : data.data();
  return static_cast<int32_t>(nvs_set_blob(handle, key, bytes, data.size()));
}

int32_t NvsEraseKey(NvsHandle handle, const char* key) noexcept {
  return static_cast<int32_t>(nvs_erase_key(handle, key));
}

int32_t NvsCommit(NvsHandle handle) noexcept {
  return static_cast<int32_t>(nvs_commit(handle));
}

void NvsClose(NvsHandle handle) noexcept {
  nvs_close(handle);
}

} // namespace kb::port::esp32::sdk
