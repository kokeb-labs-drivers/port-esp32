// NvsBlobStore over the fake NVS (a model of nvs_storage.cpp with power cuts): the contract's
// result table, the gate asks, a power cut at every flash transition of a write and an erase, size
// limits, a damaged blob, NVS not initialised, a full partition, every NVS error code, and the
// kb-core BlobStore scenario run on this store and on the host FakeBlobStore. Test code.
// SPDX-License-Identifier: MIT Copyright (c) 2026 The port-esp32 authors
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

#include "kb/interfaces/host/fake_blob_store.hpp"
#include "kb/interfaces/interfaces.hpp"
#include "support.hpp"

namespace {
using kb::iface::host::FakeBlobStore;
using kb::iface::host::FakeWriteGate;

constexpr const char* kSpace = "settings";
constexpr uint16_t kBig = 4000U;

constexpr std::array<esp::NvsBlobEntry, 3> kEntries{{{1U, 252U}, {2U, 16U}, {0x00ABU, kBig}}};

// A store over the table above with its own read-back buffer.
struct Rig {
  std::array<uint8_t, kBig> scratch{};
  esp::NvsBlobStore store;
  Rig()
      : store{esp::NvsBlobStoreConfig{
            .partition = "nvs", .name_space = kSpace, .entries = kEntries, .scratch = scratch}} {}
};

// n bytes of `value`, as a record.
template <std::size_t N>
std::array<uint8_t, N> Record(uint8_t value) {
  std::array<uint8_t, N> data{};
  data.fill(value);
  return data;
}

template <typename Store>
bool ReadIs(Store& store, kb::iface::BlobKey key, std::span<const uint8_t> expected) {
  std::array<uint8_t, kBig> out{};
  const kb::Result<std::size_t> r = store.Read(key, out);
  return r.IsOk() && (r.Value() == expected.size()) &&
         (std::memcmp(out.data(), expected.data(), expected.size()) == 0);
}

template <typename Store>
Status ReadStatus(Store& store, kb::iface::BlobKey key) {
  std::array<uint8_t, kBig> out{};
  return kb::ToStatus(store.Read(key, out));
}

// The statuses of the kb-core BlobStore contract's table, in order, for any BlobStore with key 1
// and a capacity between 20 and 299 bytes.
template <typename S>
std::array<Status, 12> ContractScenario(S& store) {
  const FakeWriteGate open{true};
  const FakeWriteGate shut{false};
  const std::array<uint8_t, 20> data = Record<20>(0x3C);
  const std::array<uint8_t, 300> too_big = Record<300>(0x11);
  std::array<uint8_t, 64> out{};
  std::array<uint8_t, 10> small{};
  std::array<Status, 12> seen{};
  seen[0] = kb::ToStatus(store.Read(1U, out));
  seen[1] = store.Write(1U, data, kb::iface::WriteGateRef{open});
  const kb::Result<std::size_t> r = store.Read(1U, out);
  seen[2] =
      (r.IsOk() && (r.Value() == data.size()) && (std::memcmp(out.data(), data.data(), 20U) == 0))
          ? Status::Ok
          : Status::Fault;
  seen[3] = kb::ToStatus(store.Read(1U, small));
  seen[4] = store.Write(1U, too_big, kb::iface::WriteGateRef{open});
  seen[5] = store.Write(1U, Record<20>(0x4D), kb::iface::WriteGateRef{shut});
  seen[6] = ReadIs(store, 1U, data) ? Status::Ok : Status::Fault;
  seen[7] = store.Write(99U, data, kb::iface::WriteGateRef{open});
  seen[8] = store.Erase(99U, kb::iface::WriteGateRef{open});
  seen[9] = store.Erase(1U, kb::iface::WriteGateRef{open});
  seen[10] = kb::ToStatus(store.Read(1U, out));
  seen[11] = (store.Capacity(99U) == 0U) ? Status::Ok : Status::Fault;
  return seen;
}

// Calls of the fake that change flash or open a namespace for writing.
uint32_t Writes() {
  return fake::Calls("nvs_set_blob") + fake::Calls("nvs_erase_key") + fake::Calls("nvs_commit");
}
} // namespace

static_assert(kb::iface::BlobStore<esp::NvsBlobStore>);
static_assert(std::is_constructible_v<kb::iface::BlobStoreRef, esp::NvsBlobStore&>);
static_assert(!std::is_copy_constructible_v<esp::NvsBlobStore>);
static_assert(!std::is_move_constructible_v<esp::NvsBlobStore>);

KB_TEST("nvs blob store: a record round trips under the key name and the namespace") {
  Fresh();
  Rig rig;
  const FakeWriteGate gate{true};
  const auto record = Record<252>(0xA1);
  KB_CHECK(rig.store.Ready());
  KB_CHECK_EQ(rig.store.Capacity(1U), static_cast<std::size_t>(252U));
  KB_CHECK_EQ(rig.store.Capacity(0x00ABU), static_cast<std::size_t>(kBig));
  KB_CHECK_EQ(rig.store.Capacity(7U), static_cast<std::size_t>(0U));
  KB_CHECK_EQ(ReadStatus(rig.store, 1U), Status::Empty); // never written
  KB_CHECK(!fake::NvsNamespaceExists(kSpace));           // a read creates nothing
  KB_CHECK_EQ(fake::NvsTransitions(), 0U);
  KB_CHECK_EQ(rig.store.Write(1U, record, kb::iface::WriteGateRef{gate}), Status::Ok);
  KB_CHECK(rig.store.LastError().IsOk());
  KB_CHECK(fake::NvsHas(kSpace, "k0001"));
  KB_CHECK(fake::NvsGet(kSpace, "k0001") ==
           std::vector<uint8_t>(record.begin(), record.end())); // the bytes as given, no header
  KB_CHECK(ReadIs(rig.store, 1U, record));
  const auto bigger = Record<kBig>(0x5C);
  KB_CHECK_EQ(rig.store.Write(0x00ABU, bigger, kb::iface::WriteGateRef{gate}), Status::Ok);
  KB_CHECK(fake::NvsHas(kSpace, "k00ab"));
  KB_CHECK(ReadIs(rig.store, 0x00ABU, bigger));
  KB_CHECK(ReadIs(rig.store, 1U, record)); // the other key is untouched
  const auto replaced = Record<100>(0x07);
  KB_CHECK_EQ(rig.store.Write(1U, replaced, kb::iface::WriteGateRef{gate}), Status::Ok);
  KB_CHECK(ReadIs(rig.store, 1U, replaced));
  KB_CHECK_EQ(fake::NvsHandlesOpen(), 0);
  KB_CHECK_EQ(rig.store.Erase(1U, kb::iface::WriteGateRef{gate}), Status::Ok);
  KB_CHECK_EQ(ReadStatus(rig.store, 1U), Status::Empty);
  KB_CHECK(!fake::NvsHas(kSpace, "k0001"));
  KB_CHECK(ReadIs(rig.store, 0x00ABU, bigger));
  const uint32_t before = Writes();
  KB_CHECK_EQ(rig.store.Erase(1U, kb::iface::WriteGateRef{gate}), Status::Ok); // nothing there
  KB_CHECK_EQ(Writes(), before); // and nothing written
  KB_CHECK_EQ(fake::NvsHandlesOpen(), 0);
}

KB_TEST("nvs blob store: key names are k and four lower-case hex digits") {
  KB_CHECK_EQ(std::strcmp(esp::NvsBlobStore::KeyName(0U).data(), "k0000"), 0);
  KB_CHECK_EQ(std::strcmp(esp::NvsBlobStore::KeyName(1U).data(), "k0001"), 0);
  KB_CHECK_EQ(std::strcmp(esp::NvsBlobStore::KeyName(0xABCDU).data(), "kabcd"), 0);
  KB_CHECK_EQ(std::strcmp(esp::NvsBlobStore::KeyName(0xFFFFU).data(), "kffff"), 0);
  KB_CHECK_EQ(std::strlen(esp::NvsBlobStore::KeyName(0xFFFFU).data()),
              static_cast<std::size_t>(5U)); // under NVS_KEY_NAME_MAX_SIZE
}

KB_TEST("nvs blob store: a zero-length record, and the size limits") {
  Fresh();
  Rig rig;
  const FakeWriteGate gate{true};
  KB_CHECK_EQ(rig.store.Write(1U, std::span<const uint8_t>{}, kb::iface::WriteGateRef{gate}),
              Status::Ok);
  KB_CHECK(fake::NvsHas(kSpace, "k0001"));
  std::array<uint8_t, 4> out{9U, 9U, 9U, 9U};
  const kb::Result<std::size_t> r = rig.store.Read(1U, out);
  KB_REQUIRE(r.IsOk());
  KB_CHECK_EQ(r.Value(), static_cast<std::size_t>(0U));
  KB_CHECK_EQ(out[0], static_cast<uint8_t>(9U)); // nothing copied
  // The largest record fits, one byte more is refused before anything is touched.
  KB_CHECK_EQ(rig.store.Write(2U, Record<16>(0x21), kb::iface::WriteGateRef{gate}), Status::Ok);
  const uint32_t opens = fake::Calls("nvs_open_from_partition");
  const FakeWriteGate counted{true};
  KB_CHECK_EQ(rig.store.Write(2U, Record<17>(0x22), kb::iface::WriteGateRef{counted}),
              Status::OutOfRange);
  KB_CHECK_EQ(rig.store.Erase(7U, kb::iface::WriteGateRef{counted}), Status::InvalidArgument);
  KB_CHECK_EQ(rig.store.Write(7U, Record<2>(0x22), kb::iface::WriteGateRef{counted}),
              Status::InvalidArgument);
  KB_CHECK_EQ(counted.Asks(), 0U);                            // not even the gate
  KB_CHECK_EQ(fake::Calls("nvs_open_from_partition"), opens); // no SDK call
  KB_CHECK(ReadIs(rig.store, 2U, Record<16>(0x21)));          // the old record stays
  // Read: a buffer shorter than the record, and a buffer longer than it.
  std::array<uint8_t, 8> small{};
  small.fill(0x77U);
  KB_CHECK_EQ(kb::ToStatus(rig.store.Read(2U, small)), Status::OutOfRange);
  KB_CHECK_EQ(small[0], static_cast<uint8_t>(0x77U)); // nothing copied
  std::array<uint8_t, 32> big{};
  const kb::Result<std::size_t> full = rig.store.Read(2U, big);
  KB_REQUIRE(full.IsOk());
  KB_CHECK_EQ(full.Value(), static_cast<std::size_t>(16U));
  KB_CHECK_EQ(big[16], static_cast<uint8_t>(0U));
  KB_CHECK_EQ(kb::ToStatus(rig.store.Read(7U, big)), Status::InvalidArgument);
  // A record in NVS longer than the table allows is not a record of this table.
  const auto stray = Record<300>(0x44);
  fake::NvsPut(kSpace, "k0001", stray);
  KB_CHECK_EQ(ReadStatus(rig.store, 1U), Status::CrcMismatch);
}

KB_TEST("nvs blob store: an invalid configuration answers NotReady and calls nothing") {
  Fresh();
  std::array<uint8_t, 300> scratch{};
  const std::array<esp::NvsBlobEntry, 1> one{{{1U, 252U}}};
  const std::array<esp::NvsBlobEntry, 2> twice{{{1U, 8U}, {1U, 9U}}};
  const std::array<esp::NvsBlobEntry, 1> zero{{{1U, 0U}}};
  const std::array<esp::NvsBlobEntry, 1> huge{{{1U, kBig + 1U}}};
  const std::span<const esp::NvsBlobEntry> none{};
  const esp::NvsBlobStoreConfig good{
      .partition = "nvs", .name_space = kSpace, .entries = one, .scratch = scratch};
  KB_CHECK(esp::NvsBlobConfigValid(good));
  const std::array<esp::NvsBlobStoreConfig, 9> bad{{
      {.partition = "nvs", .name_space = nullptr, .entries = one, .scratch = scratch},
      {.partition = "nvs", .name_space = "", .entries = one, .scratch = scratch},
      {.partition = "nvs", .name_space = "sixteen_chars_ns", .entries = one, .scratch = scratch},
      {.partition = nullptr, .name_space = kSpace, .entries = one, .scratch = scratch},
      {.partition = "", .name_space = kSpace, .entries = one, .scratch = scratch},
      {.partition = "nvs", .name_space = kSpace, .entries = none, .scratch = scratch},
      {.partition = "nvs", .name_space = kSpace, .entries = twice, .scratch = scratch},
      {.partition = "nvs", .name_space = kSpace, .entries = zero, .scratch = scratch},
      {.partition = "nvs", .name_space = kSpace, .entries = huge, .scratch = scratch},
  }};
  const FakeWriteGate gate{true};
  for (const esp::NvsBlobStoreConfig& config : bad) {
    KB_CHECK(!esp::NvsBlobConfigValid(config));
    esp::NvsBlobStore store{config};
    KB_CHECK(!store.Ready());
    KB_CHECK_EQ(store.Capacity(1U), static_cast<std::size_t>(0U));
    KB_CHECK_EQ(ReadStatus(store, 1U), Status::NotReady);
    KB_CHECK_EQ(store.Write(1U, Record<4>(1U), kb::iface::WriteGateRef{gate}), Status::NotReady);
    KB_CHECK_EQ(store.Erase(1U, kb::iface::WriteGateRef{gate}), Status::NotReady);
  }
  // A read-back buffer that is too short is invalid, one that fits is not.
  KB_CHECK(!esp::NvsBlobConfigValid({.partition = "nvs",
                                     .name_space = kSpace,
                                     .entries = one,
                                     .scratch = std::span<uint8_t>{scratch}.first(251U)}));
  KB_CHECK(esp::NvsBlobConfigValid({.partition = "nvs",
                                    .name_space = kSpace,
                                    .entries = one,
                                    .scratch = std::span<uint8_t>{scratch}.first(252U)}));
  KB_CHECK_EQ(gate.Asks(), 0U);
  KB_CHECK_EQ(fake::Calls("nvs_open_from_partition"), 0U);
}

KB_TEST("nvs blob store: the gate is asked before the write and before the commit") {
  Fresh();
  Rig rig;
  const auto first = Record<40>(0x10);
  const auto second = Record<60>(0x20);
  const FakeWriteGate gate{true};
  KB_CHECK_EQ(rig.store.Write(1U, first, kb::iface::WriteGateRef{gate}), Status::Ok);
  KB_CHECK_EQ(gate.Asks(), 2U); // before nvs_set_blob, before nvs_commit
  const FakeWriteGate erase_gate{true};
  KB_CHECK_EQ(rig.store.Erase(1U, kb::iface::WriteGateRef{erase_gate}), Status::Ok);
  KB_CHECK_EQ(erase_gate.Asks(), 2U);
  const FakeWriteGate absent_gate{true};
  KB_CHECK_EQ(rig.store.Erase(1U, kb::iface::WriteGateRef{absent_gate}), Status::Ok);
  KB_CHECK_EQ(absent_gate.Asks(), 1U); // nothing to stall for after the first ask
  KB_CHECK_EQ(rig.store.Write(1U, first, kb::iface::WriteGateRef{gate}), Status::Ok);

  // Shut at the first ask: nothing is called, the old record stays.
  const FakeWriteGate shut{false};
  const uint32_t opens = fake::Calls("nvs_open_from_partition");
  KB_CHECK_EQ(rig.store.Write(1U, second, kb::iface::WriteGateRef{shut}), Status::NotPermitted);
  KB_CHECK_EQ(rig.store.Erase(1U, kb::iface::WriteGateRef{shut}), Status::NotPermitted);
  KB_CHECK_EQ(shut.Asks(), 2U);
  KB_CHECK_EQ(fake::Calls("nvs_open_from_partition"), opens);
  KB_CHECK(ReadIs(rig.store, 1U, first));

  // Shut between the write and the commit: NotPermitted, nvs_commit is not called, the handle is
  // closed, and the record is the new one (NVS has it in flash already), never a mix.
  FakeWriteGate closing{true};
  closing.ShutAfter(1U);
  const uint32_t commits = fake::Calls("nvs_commit");
  KB_CHECK_EQ(rig.store.Write(1U, second, kb::iface::WriteGateRef{closing}), Status::NotPermitted);
  KB_CHECK_EQ(fake::Calls("nvs_commit"), commits);
  KB_CHECK_EQ(fake::NvsHandlesOpen(), 0);
  KB_CHECK(ReadIs(rig.store, 1U, second));
  // The same for an erase: the key is gone, the commit is refused.
  FakeWriteGate closing_erase{true};
  closing_erase.ShutAfter(1U);
  KB_CHECK_EQ(rig.store.Erase(1U, kb::iface::WriteGateRef{closing_erase}), Status::NotPermitted);
  KB_CHECK_EQ(fake::Calls("nvs_commit"), commits);
  KB_CHECK_EQ(fake::NvsHandlesOpen(), 0);
  KB_CHECK_EQ(ReadStatus(rig.store, 1U), Status::Empty);
  // Writing again once the gate is open works.
  KB_CHECK_EQ(rig.store.Write(1U, second, kb::iface::WriteGateRef{gate}), Status::Ok);
  KB_CHECK(ReadIs(rig.store, 1U, second));
}

KB_TEST("nvs blob store: a power cut at every flash transition of a write leaves the old record or "
        "the new") {
  const auto old_record = Record<252>(0xA1);
  const auto new_record = Record<100>(0xB2);
  bool seen_old = false;
  bool seen_new = false;
  bool new_from_here = false; // once the new record is current, every later cut point agrees
  uint32_t cuts = 0U;
  for (uint32_t n = 0U; n < 16U; ++n) {
    Fresh();
    Rig rig;
    const FakeWriteGate gate{true};
    KB_REQUIRE(rig.store.Write(1U, old_record, kb::iface::WriteGateRef{gate}) == Status::Ok);
    const uint32_t base = fake::NvsTransitions();
    fake::NvsCutAfter(n);
    const Status written = rig.store.Write(1U, new_record, kb::iface::WriteGateRef{gate});
    if (!fake::NvsPowerLost()) {
      KB_CHECK_EQ(written, Status::Ok); // the write needed fewer than n transitions
      KB_CHECK_EQ(fake::NvsTransitions() - base, 3U);
      KB_CHECK(ReadIs(rig.store, 1U, new_record));
      KB_CHECK(cuts == 3U); // new chunks, index switch, removal of the old
      break;
    }
    ++cuts;
    KB_CHECK_EQ(written, Status::Fault);
    KB_CHECK(rig.store.LastError().Detail() == static_cast<uint32_t>(ESP_FAIL));
    KB_CHECK_EQ(fake::NvsHandlesOpen(), 0); // the port closed what it opened
    fake::NvsReboot();
    Rig after; // a new boot: nothing of the port survives
    const bool is_old = ReadIs(after.store, 1U, old_record);
    const bool is_new = ReadIs(after.store, 1U, new_record);
    KB_CHECK(is_old != is_new); // exactly one of the two, never a mix and never nothing
    seen_old = seen_old || is_old;
    seen_new = seen_new || is_new;
    KB_CHECK(!new_from_here || is_new);
    new_from_here = new_from_here || is_new;
    KB_CHECK_EQ(is_new, n >= 2U); // the index switch is the commit point
    // And the store works after the cut.
    KB_CHECK_EQ(after.store.Write(1U, new_record, kb::iface::WriteGateRef{gate}), Status::Ok);
    KB_CHECK(ReadIs(after.store, 1U, new_record));
  }
  KB_CHECK(seen_old);
  KB_CHECK(seen_new);
}

KB_TEST(
    "nvs blob store: a power cut during the first write of a key leaves nothing or the record") {
  const auto record = Record<252>(0xC3);
  uint32_t cuts = 0U;
  for (uint32_t n = 0U; n < 16U; ++n) {
    Fresh();
    Rig rig;
    const FakeWriteGate gate{true};
    fake::NvsCutAfter(n);
    const Status written = rig.store.Write(1U, record, kb::iface::WriteGateRef{gate});
    if (!fake::NvsPowerLost()) {
      KB_CHECK_EQ(written, Status::Ok);
      KB_CHECK(cuts == 4U); // the namespace, the new chunks, the index switch, (no old to remove)
      break;
    }
    ++cuts;
    KB_CHECK_EQ(written, Status::Fault);
    fake::NvsReboot();
    Rig after;
    const bool is_new = ReadIs(after.store, 1U, record);
    KB_CHECK(is_new || (ReadStatus(after.store, 1U) == Status::Empty));
    KB_CHECK_EQ(is_new, n >= 3U);
  }
  KB_CHECK(cuts >= 3U);
}

KB_TEST(
    "nvs blob store: a power cut at every flash transition of an erase leaves the record or none") {
  const auto record = Record<252>(0xD4);
  uint32_t cuts = 0U;
  for (uint32_t n = 0U; n < 16U; ++n) {
    Fresh();
    Rig rig;
    const FakeWriteGate gate{true};
    KB_REQUIRE(rig.store.Write(1U, record, kb::iface::WriteGateRef{gate}) == Status::Ok);
    fake::NvsCutAfter(n);
    const Status erased = rig.store.Erase(1U, kb::iface::WriteGateRef{gate});
    if (!fake::NvsPowerLost()) {
      KB_CHECK_EQ(erased, Status::Ok);
      KB_CHECK(cuts == 2U); // the index item, the chunks
      break;
    }
    ++cuts;
    KB_CHECK_EQ(erased, Status::Fault);
    fake::NvsReboot();
    Rig after;
    const bool is_old = ReadIs(after.store, 1U, record);
    KB_CHECK(is_old || (ReadStatus(after.store, 1U) == Status::Empty));
    KB_CHECK_EQ(is_old, n < 1U);
  }
  KB_CHECK_EQ(cuts, 2U);
}

KB_TEST(
    "nvs blob store: a damaged blob reads CrcMismatch once, then Empty, and can be written again") {
  Fresh();
  Rig rig;
  const FakeWriteGate gate{true};
  KB_REQUIRE(rig.store.Write(1U, Record<64>(0xE5), kb::iface::WriteGateRef{gate}) == Status::Ok);
  fake::NvsDamage(kSpace, "k0001");
  std::array<uint8_t, 252> out{};
  const kb::Result<std::size_t> lost = rig.store.Read(1U, out);
  KB_CHECK(FailedWith(lost, Status::CrcMismatch, ESP_ERR_NVS_NOT_FOUND)); // the data check failed
  KB_CHECK(rig.store.LastError().Error() == Status::CrcMismatch);
  // NVS removed the entry when it found it damaged: the loss is not repeated (docs: what NVS
  // gives).
  KB_CHECK_EQ(ReadStatus(rig.store, 1U), Status::Empty);
  KB_CHECK_EQ(rig.store.Write(1U, Record<64>(0xE6), kb::iface::WriteGateRef{gate}), Status::Ok);
  KB_CHECK(ReadIs(rig.store, 1U, Record<64>(0xE6)));
  // A value of another type under the key is a record that is not ours.
  fake::Fail("nvs_get_blob", ESP_ERR_NVS_TYPE_MISMATCH);
  KB_CHECK(FailedWith(rig.store.Read(1U, out), Status::CrcMismatch, ESP_ERR_NVS_TYPE_MISMATCH));
  // Erase removes a key that holds another type: the size check says so, and the erase goes ahead.
  fake::Fail("nvs_get_blob", ESP_ERR_NVS_TYPE_MISMATCH);
  KB_CHECK_EQ(rig.store.Erase(1U, kb::iface::WriteGateRef{gate}), Status::Ok);
  KB_CHECK(!fake::NvsHas(kSpace, "k0001"));
  KB_CHECK_EQ(fake::NvsHandlesOpen(), 0);
}

KB_TEST("nvs blob store: NVS not initialised, and a partition that is not in the table") {
  Fresh();
  Rig rig;
  const FakeWriteGate gate{true};
  fake::NvsInitialised(false);
  std::array<uint8_t, 8> out{};
  KB_CHECK(FailedWith(rig.store.Read(1U, out), Status::NotReady, ESP_ERR_NVS_NOT_INITIALIZED));
  KB_CHECK_EQ(rig.store.Write(1U, Record<8>(1U), kb::iface::WriteGateRef{gate}), Status::NotReady);
  KB_CHECK(FailedWith(rig.store.LastError(), Status::NotReady, ESP_ERR_NVS_NOT_INITIALIZED));
  KB_CHECK_EQ(rig.store.Erase(1U, kb::iface::WriteGateRef{gate}), Status::NotReady);
  KB_CHECK_EQ(fake::NvsHandlesOpen(), 0);
  KB_CHECK_EQ(Writes(), 0U);
  fake::NvsInitialised(true);
  KB_CHECK_EQ(rig.store.Write(1U, Record<8>(1U), kb::iface::WriteGateRef{gate}), Status::Ok);
  KB_CHECK(ReadIs(rig.store, 1U, Record<8>(1U)));
  // A partition label the partition table does not have.
  std::array<uint8_t, 252> scratch{};
  esp::NvsBlobStore other{esp::NvsBlobStoreConfig{.partition = "settings",
                                                  .name_space = kSpace,
                                                  .entries = std::span{kEntries}.first(1U),
                                                  .scratch = scratch}};
  KB_CHECK(FailedWith(other.Read(1U, out), Status::NotReady, ESP_ERR_NVS_PART_NOT_FOUND));
  KB_CHECK_EQ(other.Write(1U, Record<8>(2U), kb::iface::WriteGateRef{gate}), Status::NotReady);
  fake::NvsAddPartition("settings");
  KB_CHECK_EQ(other.Write(1U, Record<8>(2U), kb::iface::WriteGateRef{gate}), Status::Ok);
  KB_CHECK(ReadIs(other, 1U, Record<8>(2U)));
  KB_CHECK(ReadIs(rig.store, 1U, Record<8>(1U))); // the two partitions are separate
}

KB_TEST("nvs blob store: a full partition refuses the write and keeps the old record") {
  Fresh();
  Rig rig;
  const FakeWriteGate gate{true};
  fake::NvsCapacityBytes(300U);
  const auto first = Record<252>(0x61);
  KB_REQUIRE(rig.store.Write(1U, first, kb::iface::WriteGateRef{gate}) == Status::Ok);
  KB_REQUIRE(rig.store.Write(2U, Record<16>(0x63), kb::iface::WriteGateRef{gate}) == Status::Ok);
  // The new version is written before the old one goes: both need room.
  KB_CHECK_EQ(rig.store.Write(1U, Record<252>(0x62), kb::iface::WriteGateRef{gate}), Status::Full);
  KB_CHECK(FailedWith(rig.store.LastError(), Status::Full, ESP_ERR_NVS_NOT_ENOUGH_SPACE));
  KB_CHECK(ReadIs(rig.store, 1U, first)); // the old record is whole
  KB_CHECK(ReadIs(rig.store, 2U, Record<16>(0x63)));
  KB_CHECK_EQ(rig.store.Write(0x00ABU, Record<100>(0x64), kb::iface::WriteGateRef{gate}),
              Status::Full);
  KB_CHECK_EQ(ReadStatus(rig.store, 0x00ABU), Status::Empty);
  KB_CHECK_EQ(fake::NvsHandlesOpen(), 0);
  // Room comes back when a record goes.
  KB_CHECK_EQ(rig.store.Erase(1U, kb::iface::WriteGateRef{gate}), Status::Ok);
  KB_CHECK_EQ(rig.store.Write(0x00ABU, Record<100>(0x64), kb::iface::WriteGateRef{gate}),
              Status::Ok);
  // A partition with no free page is the same answer.
  fake::Fail("nvs_set_blob", ESP_ERR_NVS_NO_FREE_PAGES);
  KB_CHECK_EQ(rig.store.Write(2U, Record<5>(0x65), kb::iface::WriteGateRef{gate}), Status::Full);
  KB_CHECK(ReadIs(rig.store, 2U, Record<16>(0x63)));
}

KB_TEST("nvs blob store: a write the flash lost, or a read back that fails, is a Fault") {
  Fresh();
  Rig rig;
  const FakeWriteGate gate{true};
  fake::NvsFlipNextSet();
  KB_CHECK_EQ(rig.store.Write(1U, Record<32>(0x71), kb::iface::WriteGateRef{gate}), Status::Fault);
  KB_CHECK_EQ(fake::NvsHandlesOpen(), 0);
  // The read back is the first nvs_get_blob of a Write.
  fake::Fail("nvs_get_blob", ESP_ERR_NVS_NOT_FOUND);
  KB_CHECK_EQ(rig.store.Write(1U, Record<32>(0x72), kb::iface::WriteGateRef{gate}), Status::Fault);
  fake::Fail("nvs_get_blob", ESP_ERR_NVS_INVALID_LENGTH);
  KB_CHECK_EQ(rig.store.Write(1U, Record<32>(0x73), kb::iface::WriteGateRef{gate}), Status::Fault);
  fake::Fail("nvs_get_blob", ESP_ERR_NVS_XTS_DECR_FAILED);
  KB_CHECK_EQ(rig.store.Write(1U, Record<32>(0x74), kb::iface::WriteGateRef{gate}), Status::Fault);
  KB_CHECK(FailedWith(rig.store.LastError(), Status::Fault, ESP_ERR_NVS_XTS_DECR_FAILED));
  // An erase that is not confirmed gone is a Fault as well.
  KB_REQUIRE(rig.store.Write(2U, Record<8>(0x75), kb::iface::WriteGateRef{gate}) == Status::Ok);
  fake::Fail("nvs_erase_key", ESP_ERR_NVS_NOT_FOUND); // reported gone, and the read back finds it
  KB_CHECK_EQ(rig.store.Erase(2U, kb::iface::WriteGateRef{gate}), Status::Fault);
}

// ---- every NVS error code: the mapping, per step
// ------------------------------------------------------

namespace {
struct CodeCase {
  int code;
  Status general;   // size query, open, commit of a step: MapNvsErr
  Status read_data; // the read of the data after a good size query
  Status write;     // a step of a Write or an Erase
};

// Written out by hand from docs/peripherals/nvs-blob-store.md, not from the code under test.
constexpr std::array<CodeCase, 28> kCodes{{
    {ESP_ERR_NVS_NOT_INITIALIZED, Status::NotReady, Status::NotReady, Status::NotReady},
    {ESP_ERR_NVS_NOT_FOUND, Status::Empty, Status::CrcMismatch, Status::Fault},
    {ESP_ERR_NVS_TYPE_MISMATCH, Status::CrcMismatch, Status::CrcMismatch, Status::Fault},
    {ESP_ERR_NVS_READ_ONLY, Status::Fault, Status::Fault, Status::Fault},
    {ESP_ERR_NVS_NOT_ENOUGH_SPACE, Status::Full, Status::Full, Status::Full},
    {ESP_ERR_NVS_INVALID_NAME, Status::InvalidArgument, Status::InvalidArgument,
     Status::InvalidArgument},
    {ESP_ERR_NVS_INVALID_HANDLE, Status::Fault, Status::Fault, Status::Fault},
    {ESP_ERR_NVS_REMOVE_FAILED, Status::Fault, Status::Fault, Status::Fault},
    {ESP_ERR_NVS_KEY_TOO_LONG, Status::InvalidArgument, Status::InvalidArgument,
     Status::InvalidArgument},
    {ESP_ERR_NVS_PAGE_FULL, Status::Fault, Status::Fault, Status::Fault},
    {ESP_ERR_NVS_INVALID_STATE, Status::NotReady, Status::NotReady, Status::NotReady},
    {ESP_ERR_NVS_INVALID_LENGTH, Status::OutOfRange, Status::CrcMismatch, Status::OutOfRange},
    {ESP_ERR_NVS_NO_FREE_PAGES, Status::Full, Status::Full, Status::Full},
    {ESP_ERR_NVS_VALUE_TOO_LONG, Status::OutOfRange, Status::OutOfRange, Status::OutOfRange},
    {ESP_ERR_NVS_PART_NOT_FOUND, Status::NotReady, Status::NotReady, Status::NotReady},
    {ESP_ERR_NVS_NEW_VERSION_FOUND, Status::Unsupported, Status::Unsupported, Status::Unsupported},
    {ESP_ERR_NVS_XTS_ENCR_FAILED, Status::Fault, Status::Fault, Status::Fault},
    {ESP_ERR_NVS_XTS_DECR_FAILED, Status::Fault, Status::Fault, Status::Fault},
    {ESP_ERR_NVS_XTS_CFG_FAILED, Status::Fault, Status::Fault, Status::Fault},
    {ESP_ERR_NVS_XTS_CFG_NOT_FOUND, Status::NotReady, Status::NotReady, Status::NotReady},
    {ESP_ERR_NVS_ENCR_NOT_SUPPORTED, Status::Unsupported, Status::Unsupported, Status::Unsupported},
    {ESP_ERR_NVS_KEYS_NOT_INITIALIZED, Status::NotReady, Status::NotReady, Status::NotReady},
    {ESP_ERR_NVS_CORRUPT_KEY_PART, Status::Fault, Status::Fault, Status::Fault},
    {ESP_ERR_NVS_CONTENT_DIFFERS, Status::Fault, Status::Fault, Status::Fault},
    {ESP_ERR_NVS_WRONG_ENCRYPTION, Status::Fault, Status::Fault, Status::Fault},
    // Codes of esp_err.h that a flash driver or the allocator can return through NVS.
    {ESP_ERR_NO_MEM, Status::Fault, Status::Fault, Status::Fault},
    {ESP_FAIL, Status::Fault, Status::Fault, Status::Fault},
    {ESP_ERR_TIMEOUT, Status::Timeout, Status::Timeout, Status::Timeout},
}};

// The second nvs_get_blob of a call fails with `code`: the first call's hook arms a second hook.
int g_second_code = 0;
void FailNextGet(void*) {
  fake::Fail("nvs_get_blob", static_cast<esp_err_t>(g_second_code));
}
void ArmSecondGet(void*) {
  fake::Hook("nvs_get_blob", FailNextGet, nullptr);
}
} // namespace

KB_TEST("nvs blob store: every NVS error code maps as the table says, at every step") {
  const auto record = Record<24>(0x42);
  const auto replacement = Record<24>(0x43);
  for (const CodeCase& c : kCodes) {
    const auto code = static_cast<uint32_t>(c.code);
    const FakeWriteGate gate{true};
    std::array<uint8_t, 64> out{};
    // Read: the size query (the first SDK call after the open), the open itself, and the data read.
    for (const char* function : {"nvs_open_from_partition", "nvs_get_blob"}) {
      Fresh();
      Rig rig;
      KB_REQUIRE(rig.store.Write(1U, record, kb::iface::WriteGateRef{gate}) == Status::Ok);
      fake::Fail(function, c.code);
      const kb::Result<std::size_t> r = rig.store.Read(1U, out);
      KB_CHECK(!r.IsOk());
      KB_CHECK_EQ(r.Error(), c.general);
      KB_CHECK_EQ(r.Detail(), code);
      KB_CHECK_EQ(fake::NvsHandlesOpen(), 0);
    }
    {
      Fresh();
      Rig rig;
      KB_REQUIRE(rig.store.Write(1U, record, kb::iface::WriteGateRef{gate}) == Status::Ok);
      g_second_code = c.code;
      fake::Hook("nvs_get_blob", ArmSecondGet, nullptr);
      const kb::Result<std::size_t> r = rig.store.Read(1U, out);
      KB_CHECK(!r.IsOk());
      KB_CHECK_EQ(r.Error(), c.read_data);
      KB_CHECK_EQ(r.Detail(), code);
    }
    // Write and Erase: every SDK call of a step, in the order the port makes them.
    for (const char* function : {"nvs_open_from_partition", "nvs_set_blob", "nvs_commit"}) {
      Fresh();
      Rig rig;
      KB_REQUIRE(rig.store.Write(1U, record, kb::iface::WriteGateRef{gate}) == Status::Ok);
      fake::Fail(function, c.code);
      const Status st = rig.store.Write(1U, replacement, kb::iface::WriteGateRef{gate});
      KB_CHECK_EQ(st, c.write);
      KB_CHECK(FailedWith(rig.store.LastError(), c.write, c.code));
      KB_CHECK_EQ(fake::NvsHandlesOpen(), 0);
      // Before the write step nothing changed; after it the record is the new one (commit).
      const bool changed = std::strcmp(function, "nvs_commit") == 0;
      KB_CHECK(ReadIs(
          rig.store, 1U,
          changed ? std::span<const uint8_t>{replacement} : std::span<const uint8_t>{record}));
    }
    for (const char* function : {"nvs_erase_key", "nvs_commit"}) {
      Fresh();
      Rig rig;
      KB_REQUIRE(rig.store.Write(1U, record, kb::iface::WriteGateRef{gate}) == Status::Ok);
      fake::Fail(function, c.code);
      const Status st = rig.store.Erase(1U, kb::iface::WriteGateRef{gate});
      // NOT_FOUND from nvs_erase_key says "gone already", and the read back finds the key: a Fault.
      KB_CHECK_EQ(st, c.write);
      KB_CHECK_EQ(fake::NvsHandlesOpen(), 0);
    }
  }
}

KB_TEST("nvs blob store: the kb-core BlobStore scenario gives the same answers as the host store") {
  Fresh();
  FakeBlobStore host;
  Rig rig;
  const std::array<Status, 12> expected = ContractScenario(host);
  const std::array<Status, 12> seen = ContractScenario(rig.store);
  KB_CHECK_EQ(expected[0], Status::Empty);
  KB_CHECK_EQ(expected[4], Status::OutOfRange);
  KB_CHECK_EQ(expected[5], Status::NotPermitted);
  KB_CHECK_EQ(expected[7], Status::InvalidArgument);
  for (std::size_t i = 0U; i < seen.size(); ++i) {
    KB_CHECK_EQ(seen[i], expected[i]);
  }
  // Through the type-erased reference, as a HAL holds it.
  Rig second;
  kb::iface::BlobStoreRef ref{second.store};
  const FakeWriteGate gate{true};
  KB_CHECK_EQ(ref.Write(2U, Record<8>(9U), kb::iface::WriteGateRef{gate}), Status::Ok);
  KB_CHECK_EQ(ref.Capacity(2U), static_cast<std::size_t>(16U));
}
