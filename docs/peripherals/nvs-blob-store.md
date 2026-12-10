# NVS blob store

`kb::port::esp32::NvsBlobStore` keeps small records that survive a reset in the ESP-IDF non-volatile storage
(NVS) and is a `kb::iface::BlobStore` (kb-core ADR-0042): `Read`, `Write` and `Erase` by a 16-bit key, a write gate
the caller supplies, and a power cut at any instant that leaves the old record or the new one.

!!! warning "Not yet run on a chip"
    The logic and the boundary file pass the host tests over a fake of NVS that models ESP-IDF v5.5's
    `nvs_storage.cpp` (see "What is not verified"), and the boundary file compiles against the real `nvs.h` of
    ESP-IDF v5.5.6 and v6.1.1 as part of the example build. A power cut on a chip, and the time of a write on a
    chip, are the integrator's measurements.

## Use

```cpp
#include "kb/port/esp32/port.hpp"
namespace esp = kb::port::esp32;

constexpr std::array<esp::NvsBlobEntry, 1> kEntries{{{.key = 1U, .capacity = 252U}}};
std::array<uint8_t, 252> g_readback{};                      // static: nothing is allocated

nvs_flash_init();                                           // the application's call, not the port's
esp::NvsBlobStore store{{.partition = "nvs", .name_space = "motor", .entries = kEntries, .scratch = g_readback}};

struct DriveIdleGate {                                      // the HAL decides when a flash write is safe
  const Drive* drive;
  bool IsOpen() const noexcept { return !drive->energised; }
};
const kb::Status s = store.Write(1U, record, kb::iface::WriteGateRef{DriveIdleGate{&drive}});  // NotPermitted while energised
```

| Call | What |
| --- | --- |
| `Read(key, out)` | Copies the record of `key` into `out`; the value is its length |
| `Write(key, data, gate)` | Gate, store, gate, commit, read back |
| `Erase(key, gate)` | Gate, then (when the key exists) the same steps with `nvs_erase_key`; a key with no record is `Ok` |
| `Capacity(key)` | The largest record of `key`, from the table; 0 for a key that is not in it |
| `Ready()`, `LastError()` | Whether the configuration passed `NvsBlobConfigValid()`; the last outcome with the `esp_err_t` |

| Result | Read | Write, Erase |
| --- | --- | --- |
| `Ok` | The record is in `out` (it may be 0 bytes) | Stored (or removed) and read back |
| `Empty` | No record: NVS has no such key or no such namespace | - |
| `CrcMismatch` | NVS has the key but could not give its data back intact (see "A lost record") | - |
| `OutOfRange` | `out` is shorter than the record; nothing is copied | `data` is longer than `Capacity(key)`; nothing was done |
| `InvalidArgument` | The table has no `key` | The table has no `key` |
| `NotPermitted` | - | The gate was shut at one of its two asks |
| `NotReady` | The configuration is invalid, or NVS is not initialised | As Read |
| `Full` | - | NVS has no room for the new version; the old record stays |
| other | NVS or the flash driver failed (`LastError().Detail()` is the `esp_err_t`) | As Read; a read back that differs is `Fault` |

One owner context calls the store, as the contract says; it takes no lock of its own (NVS has its own inside each
call). Never from an interrupt or from a real-time context.

## What is stored

| Item | Value |
| --- | --- |
| Partition | `NvsBlobStoreConfig::partition`, default `"nvs"` (1 to 15 characters; an unknown label is `NotReady`, `ESP_ERR_NVS_PART_NOT_FOUND`). A partition of its own keeps the record's wear and the garbage collection apart from Wi-Fi and the application's other NVS users |
| Namespace | `NvsBlobStoreConfig::name_space`, 1 to 15 characters, one namespace per store. It is created by the first write |
| NVS key | `k` and the four lower-case hex digits of the `BlobKey`: key 1 is `k0001`, 0xAB is `k00ab` (5 characters, under NVS's 15) |
| Value | One NVS blob holding the record bytes exactly as given. The port adds no header: NVS checks every item with its own CRC-32, and the HAL's record carries its own layout tag and CRC |
| Largest record | `kNvsRecordMaxBytes` = 4000 bytes, the data area of one NVS page (125 entries of 32 bytes), so a record never spans pages; each key's own limit is its `capacity` |

Everything is static. The table of keys (`NvsBlobEntry`) and the read-back buffer (`scratch`, as long as the largest
capacity) belong to the application and outlive the store; the port allocates nothing, throws nothing and waits for
nothing of its own (the wait in NVS is its internal mutex, and the flash operation itself). Reading needs no buffer
of the port: NVS copies straight into the caller's span.

`NvsBlobConfigValid()` checks the configuration once, in the constructor: a namespace and a partition of 1 to 15
characters, at least one key, no key twice, every capacity 1 to 4000, a read-back buffer at least as long as the
largest capacity. A store with an invalid configuration answers `NotReady` to everything and calls nothing.

## The gate

The contract's promise is that the gate is asked before every step that can stall the core. NVS has two such
points in a write, and the port asks at both:

| Step | Gate asked | What can stall |
| --- | --- | --- |
| 1 | Before `nvs_open_from_partition` (read-write) and `nvs_set_blob` or `nvs_erase_key` | The flash writes of the new entry, the first-time creation of the namespace, and the page erase NVS does when it needs a free page |
| 2 | Before `nvs_commit` | Nothing in ESP-IDF v5.5 (`NVSHandleSimple::commit()` returns `ESP_OK` without I/O), but the API says an implementation may write at commit, and ADR-0042 asks for the second ask |

A shut gate at step 1 changes nothing (no SDK call is made). Reads never ask. `Erase` of a key with no record asks
once (step 1) and stops. The ask count is `Write` 2, `Erase` 2 (1 when there is nothing to erase).

!!! note "A gate that shuts between the two asks"
    On ESP-IDF v5.5 the entry is already in flash when `nvs_set_blob` returns, so a gate that shuts at step 2
    returns `NotPermitted` with the new record stored (or, for `Erase`, the record removed). `Read` then gives the
    new record, never a mix. The contract table says "the record from before stays"; for NVS that holds for a
    gate shut at step 1 only. A caller treats `NotPermitted` as "not saved" and writes again when the gate opens;
    the same bytes again write nothing.

## Power cut: what is relied on, and why there is no second copy

Everything below is read from ESP-IDF v5.5.6 `components/nvs_flash/src` and is what the host model reproduces.

1. `nvs_set_blob` writes a blob in three flash steps (`Storage::writeMultiPageBlob`, `Storage::writeItem`): the data
   chunks of the new version (a chunk range of the other of two versions, `VER_0` or `VER_1`), then the index item
   (`BLOB_IDX`) that names that version, then the removal of the old version's index. A chunk or an item cut short
   fails its CRC; NVS drops it when it starts (`Storage::populateBlobIndices`, `eraseMismatchedBlobIndexes` and
   `eraseOrphanDataBlobs`: an index whose chunks are not all there is erased, chunks without an index are erased,
   and where two indexes of one key exist, the source comment says, the duplicate detection of the page manager
   removes the earlier one).
2. So after a cut at any point a reader sees the old record (before the index item is whole) or the new one (after
   it), never a mix. `nvs_erase_key` is two steps (the index item marked erased, then the chunks): the record or
   nothing.
3. `nvs_commit` does no flash work in v5.5. The port still calls it, behind its own gate ask, because the API
   documents it as the point where changes are certain to be written.

**No second copy.** ADR-0042 specifies NVS directly for this port ("an NVS entry write is power safe"), and the
steps above are a double buffer already: the old version stays in flash until the index of the new one is whole.
A second record per key of the port's own would double the flash used and the wear for a copy that the same NVS
code manages, and would add a format (a sequence number and a CRC of the port's own) to be versioned. The
kb-core `TwoCopyBlobStore` is for raw flash, where nothing below it makes a write atomic; it is not used here.
What a second copy would add is a fallback when NVS itself loses the newest record (below); that is the HAL's
decision (it can keep two keys and a sequence number in its own record format, which the port's table supports) and
is listed under "Open points".

### A lost record

NVS gives no signal for a record that rotted. An item whose header fails its check is removed when NVS starts, and
an item whose data fails its check is removed when it is read (`Page::readVariableLengthItemData` erases the entry
and returns `ESP_ERR_NVS_NOT_FOUND`). The port maps this as follows:

- The first `Read` after the data rotted: the size query succeeds (it reads no data), the data read finds the entry
  gone: `CrcMismatch` with `Detail()` 0x1102.
- Every later `Read`, and a record that was dropped at start-up: `Empty`, the same as "never written".

So the contract's difference between "never written" and "written and lost" holds for the first read only. A HAL
that must report a lost record keeps a marker of its own (for example a write counter in a second key, or a flag in
the application's other storage) and compares. The tests pin this behaviour so it is not mistaken for a bug.

Other failures of NVS never turn into a record: a `Write` whose read back differs is `Fault`; `ESP_ERR_NVS_REMOVE_FAILED`
(the new value is written, the old one could not be removed) is `Fault`, and a `Read` before the next start of NVS
gives the old or the new record, each whole.

## Error mapping

`MapNvsErr()` in `kb/port/esp32/nvs_blob_store.hpp` is the general mapping; the values are checked against `nvs.h`
by `static_assert`s in `src/boundary/nvs_blob_store.cpp`. A code that is not an NVS code goes through the general
`MapEspErr()` ([error mapping](../error-mapping.md)). The columns say where a code is refined: "Read, data" is the
read after a good size query; "Write, Erase" is every step of a write or an erase, where `Empty` and `CrcMismatch`
(answers of `Read`) become `Fault`.

| NVS error | Value | General | Read, data | Write, Erase |
| --- | --- | --- | --- | --- |
| `ESP_ERR_NVS_NOT_INITIALIZED` | 0x1101 | `NotReady` | `NotReady` | `NotReady` |
| `ESP_ERR_NVS_NOT_FOUND` | 0x1102 | `Empty` | `CrcMismatch` | `Fault` |
| `ESP_ERR_NVS_TYPE_MISMATCH` | 0x1103 | `CrcMismatch` | `CrcMismatch` | `Fault` |
| `ESP_ERR_NVS_READ_ONLY` | 0x1104 | `Fault` | `Fault` | `Fault` |
| `ESP_ERR_NVS_NOT_ENOUGH_SPACE` | 0x1105 | `Full` | `Full` | `Full` |
| `ESP_ERR_NVS_INVALID_NAME` (v5.x) | 0x1106 | `InvalidArgument` | `InvalidArgument` | `InvalidArgument` |
| `ESP_ERR_NVS_INVALID_HANDLE` | 0x1107 | `Fault` | `Fault` | `Fault` |
| `ESP_ERR_NVS_REMOVE_FAILED` | 0x1108 | `Fault` | `Fault` | `Fault` |
| `ESP_ERR_NVS_KEY_TOO_LONG` | 0x1109 | `InvalidArgument` | `InvalidArgument` | `InvalidArgument` |
| `ESP_ERR_NVS_PAGE_FULL` (internal) | 0x110A | `Fault` | `Fault` | `Fault` |
| `ESP_ERR_NVS_INVALID_STATE` | 0x110B | `NotReady` | `NotReady` | `NotReady` |
| `ESP_ERR_NVS_INVALID_LENGTH` | 0x110C | `OutOfRange` | `CrcMismatch` | `OutOfRange` |
| `ESP_ERR_NVS_NO_FREE_PAGES` | 0x110D | `Full` | `Full` | `Full` |
| `ESP_ERR_NVS_VALUE_TOO_LONG` | 0x110E | `OutOfRange` | `OutOfRange` | `OutOfRange` |
| `ESP_ERR_NVS_PART_NOT_FOUND` | 0x110F | `NotReady` | `NotReady` | `NotReady` |
| `ESP_ERR_NVS_NEW_VERSION_FOUND` | 0x1110 | `Unsupported` | `Unsupported` | `Unsupported` |
| `ESP_ERR_NVS_XTS_ENCR_FAILED` | 0x1111 | `Fault` | `Fault` | `Fault` |
| `ESP_ERR_NVS_XTS_DECR_FAILED` | 0x1112 | `Fault` | `Fault` | `Fault` |
| `ESP_ERR_NVS_XTS_CFG_FAILED` | 0x1113 | `Fault` | `Fault` | `Fault` |
| `ESP_ERR_NVS_XTS_CFG_NOT_FOUND` | 0x1114 | `NotReady` | `NotReady` | `NotReady` |
| `ESP_ERR_NVS_ENCR_NOT_SUPPORTED` | 0x1115 | `Unsupported` | `Unsupported` | `Unsupported` |
| `ESP_ERR_NVS_KEYS_NOT_INITIALIZED` | 0x1116 | `NotReady` | `NotReady` | `NotReady` |
| `ESP_ERR_NVS_CORRUPT_KEY_PART` | 0x1117 | `Fault` | `Fault` | `Fault` |
| `ESP_ERR_NVS_CONTENT_DIFFERS` (internal) | 0x1118 | `Fault` | `Fault` | `Fault` |
| `ESP_ERR_NVS_WRONG_ENCRYPTION` | 0x1119 | `Fault` | `Fault` | `Fault` |
| any other (`ESP_ERR_NO_MEM`, `ESP_FAIL`, flash driver codes) | | `MapEspErr()` | `MapEspErr()` | `MapEspErr()` |

How the answers arise:

- **A missing key or namespace.** The size query opens the namespace read-only; a missing namespace and a missing
  key are both `ESP_ERR_NVS_NOT_FOUND`: `Empty`. A read never creates the namespace.
- **A record that does not fit.** A stored record longer than the key's capacity is `CrcMismatch` (it is not a record
  of this table), one longer than `out` is `OutOfRange` (nothing copied), found by the size query before any data is
  read.
- **NVS not initialised.** `nvs_flash_init()` is the application's call; the port never calls it (it can erase the
  partition on a new format, which is the application's decision). Before it, every call answers `NotReady` with
  `Detail()` 0x1101, and a `Write` has stored nothing.
- **A full partition.** NVS writes the new version before it removes the old one, so a write needs room for both;
  without it the answer is `Full` and the old record stays readable. NVS reclaims erased space itself, so `Full`
  means the partition is too small for the data it holds plus one more version of this record.
- **Namespace and key rules.** The port builds names that satisfy NVS; `InvalidArgument` from NVS (v5.x
  `INVALID_NAME`, v6 `KEY_TOO_LONG`) would mean a configuration the check let through, and is reported as is.

## Flash wear and time

Estimates from the page layout, not measurements; check them against your flash chip's data sheet.

- An NVS page is one 4096-byte sector: a 32-byte header, a 32-byte entry table and 126 entries of 32 bytes. A blob
  of *n* bytes takes 1 + ceil(*n* / 32) entries and its index one more: a 252-byte record takes 10 entries, so a page
  holds about 12 writes, and about one sector is erased per 12 writes, spread by NVS over the pages of the
  partition. With the default 24 KiB partition (6 pages, one kept free) and the typical endurance of 100,000 erase
  cycles per sector, that is of the order of millions of writes if the record is the only user of the partition,
  far less if Wi-Fi calibration or other keys share it.
- NVS writes nothing when the new value equals the stored one, so a periodic "save the same settings" costs no
  wear. Still, write on change, not on a timer.
- The old version stays in flash until the new index is whole, so a record needs room for two versions.
- A write stalls the cores' access to flash-resident code while the flash is busy: tens of milliseconds when NVS
  erases a sector, shorter for a plain write (see the flash data sheet). That is why the gate exists; the port adds
  no wait of its own, and no call of the port can wait for ever.
- Settings that change often (an hourly counter, a log) do not belong in NVS; settings changed by a person or by
  commissioning do.

## Chips and SDK versions

The code uses `nvs_open_from_partition`, `nvs_get_blob`, `nvs_set_blob`, `nvs_erase_key`, `nvs_commit` and
`nvs_close`, the same in ESP-IDF v5.5 and v6.1. The `nvs_flash` component is a required component of
`kb_port_esp32`. Only the error name differs in the documentation: v6 reports a name or key that is too long as
`ESP_ERR_NVS_KEY_TOO_LONG` where v5.x says `ESP_ERR_NVS_INVALID_NAME`; both are mapped to `InvalidArgument`. NVS
encryption is the application's setup (`nvs_flash_secure_init`); the port neither needs nor changes it.

## What is not verified

- A power cut on a chip. The host model of NVS (`tests/fakes/esp-idf/fake_esp_idf.cpp`) has the transitions above
  and every cut point of them is tested, but the transitions are a reading of ESP-IDF's source, not a measurement.
  The integrator's check: cut the supply during `Write` (a scope on the supply, a relay on a script) many times and
  read the record at each start; each read is the old record or the new one.
- The time of a write and of the stall on a chip, with NVS busy, near full, and when it garbage-collects.
- That ESP-IDF v5.5.6's `NVSHandleSimple::commit()` stays a no-op: the port does not depend on it, but the "gate
  between the two asks" note above does.
- ESP-IDF's NVS behaviours the model leaves out: wear levelling across pages, the garbage collector's timing,
  encrypted partitions, partitions with several namespaces under the entry limit
  (`ESP_ERR_NVS_NOT_ENOUGH_SPACE` also covers the limit on namespaces).

## Open points

- A fallback to an older record when NVS drops the newest (a second key per record, with a sequence number) is not
  implemented; see "No second copy". It would belong in the port only by a decision on ADR-0042.
- The contract says "the record from before stays" for any shut gate; for NVS that is true at the first ask only.
