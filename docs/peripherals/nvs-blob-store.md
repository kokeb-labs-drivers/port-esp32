# NVS blob store

`kb::port::esp32::NvsBlobStore` keeps small records that survive a reset in the ESP-IDF non-volatile storage
(NVS) and is a `kb::iface::BlobStore` (kb-core ADR-0042): `Read`, `Write` and `Erase` by a 16-bit key, a write gate
the caller supplies, and a record that a reader finds as the old one or the new one after a power cut at any
instant. A key whose record was written and is gone reads `CrcMismatch`, never `Empty`.

!!! warning "Not yet run on a chip; power-cut safety is argued, not tested"
    The logic and the boundary file pass the host tests over a fake of NVS (see "What is not verified"). The fake
    reproduces what the NVS source says happens after a cut; it does not show that NVS does it. That claim rests on
    the reading of ESP-IDF v5.5.6 `components/nvs_flash/src` in "Power cut", and on an on-chip power-cut check that
    is still to be run (the bring-up list under "What is not verified"). The boundary file compiles against the
    real `nvs.h` of ESP-IDF v5.5.6 as part of the example build; v6.1.1 is informational.

!!! danger "Empty and CrcMismatch both mean: refuse to energise, never use defaults"
    A HAL that owns a store must treat both `Empty` (never written) and `CrcMismatch` (written and lost) as "there is
    no valid record": refuse to start the output stage until the record is provisioned again, and never fall back
    to built-in defaults for anything that protects the hardware (limits, currents, motor data). The two answers
    differ only in what to tell the operator: `Empty` is a unit that was never set up, `CrcMismatch` is a unit that
    lost its setup. This is a rule the HAL must honour; the port cannot enforce it.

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
| `Write(key, data, gate)` | Gate (once), marker, blob, commit, read back |
| `Erase(key, gate)` | Gate (once), then (when the blob or the marker exists) blob, marker, commit, read back; a key with neither is `Ok` |
| `Capacity(key)` | The largest record of `key`, from the table; 0 for a key that is not in it |
| `Ready()`, `LastError()` | Whether the configuration passed `NvsBlobConfigValid()`; the last outcome with the `esp_err_t` |

| Result | Read | Write, Erase |
| --- | --- | --- |
| `Ok` | The record is in `out` (it may be 0 bytes) | Stored (or removed) and read back |
| `Empty` | Never written: NVS has neither the blob nor the marker of the key (or no such namespace) | - |
| `CrcMismatch` | Written and lost: the marker is set and the blob is missing, or NVS has the blob but could not give its data back intact (see "A lost record") | - |
| `OutOfRange` | `out` is shorter than the record; nothing is copied | `data` is longer than `Capacity(key)`; nothing was done |
| `InvalidArgument` | The table has no `key` | The table has no `key` |
| `NotPermitted` | - | The gate was shut at its ask; nothing was touched |
| `NotReady` | The configuration is invalid, or NVS is not initialised | As Read |
| `Full` | - | NVS has no room for the new version; the old record stays |
| other | NVS or the flash driver failed (`LastError().Detail()` is the `esp_err_t`) | As Read; a read back that differs is `Fault` |

One owner context calls the store, as the contract says; it takes no lock of its own (NVS has its own inside each
call). That includes two `NvsBlobStore` objects over the same namespace (their markers and blobs would be the same
entries) and over the same `scratch` span (the read back of one would overwrite the other's): give each store its own
namespace and its own buffer, and call them from one context. Never from an interrupt or from a real-time context.

`Read` can write flash: when NVS finds the data of a blob damaged, the read erases the chunk (and a second read
removes the blob). Call `Read` at boot or when the drive is idle, as for a write, not from a path that must not
stall for a flash write.

## What is stored

| Item | Value |
| --- | --- |
| Partition | `NvsBlobStoreConfig::partition`, default `"nvs"` (1 to 15 characters; an unknown label is `NotReady`, `ESP_ERR_NVS_PART_NOT_FOUND`). A partition of its own keeps the record's wear and the garbage collection apart from Wi-Fi and the application's other NVS users |
| Namespace | `NvsBlobStoreConfig::name_space`, 1 to 15 characters, one namespace per store. It is created by the first write |
| NVS key | `k` and the four lower-case hex digits of the `BlobKey`: key 1 is `k0001`, 0xAB is `k00ab` (5 characters, under NVS's 15) |
| Value | One NVS blob holding the record bytes exactly as given. The port adds no header: NVS checks every item with its own CRC-32, and the HAL's record carries its own layout tag and CRC |
| Marker | A second NVS entry per key, `m` and the same four digits (`m0001`), a u8 of value 1 (`nvs_set_u8`), one 32-byte entry. It says "a record was written under this key". Set before the first blob write of the key (a write of a key that already has it writes nothing), erased after the blob by `Erase`. It is the port's, not the application's: do not write the `m...` keys |
| Largest record | `kNvsRecordMaxBytes` = 4000 bytes, the data area of one NVS page (125 entries of 32 bytes); each key's own limit is its `capacity`. NVS may split a record of more than about 400 bytes over two pages (chunks); that costs a little time and changes nothing in what a reader sees |

Everything is static. The table of keys (`NvsBlobEntry`) and the read-back buffer (`scratch`, as long as the largest
capacity) belong to the application and outlive the store; the port allocates nothing, throws nothing and waits for
nothing of its own (the wait in NVS is its internal mutex, and the flash operation itself). Reading needs no buffer
of the port: NVS copies straight into the caller's span.

`NvsBlobConfigValid()` checks the configuration once, in the constructor: a namespace and a partition of 1 to 15
characters, at least one key, no key twice, every capacity 1 to 4000, a read-back buffer at least as long as the
largest capacity. A store with an invalid configuration answers `NotReady` to everything and calls nothing.

## The gate

The contract's promise is that the gate is asked before every step that can stall the core. The port asks **once**,
after its own checks (key in the table, size within the capacity) and before anything is opened or written:

| After the ask | What can stall | Gate asked again |
| --- | --- | --- |
| `nvs_open_from_partition` (read-write), `nvs_set_u8`, `nvs_set_blob` (or `nvs_erase_key` twice) | The flash writes of the marker and of the new entry, the first-time creation of the namespace, and the page erase NVS does when it needs a free page | No |
| `nvs_commit` | Nothing: `NVSHandleSimple::commit()` returns `ESP_OK` without I/O in ESP-IDF v5.5.6 (`nvs_handle_simple.cpp:101`) and in v6.1.1 (`nvs_handle_simple.cpp:109`) | No |

A shut gate changes nothing: no SDK call is made, so the old record and the marker stay, and the answer is
`NotPermitted`. `Read` never asks. `Erase` of a key with no record asks once and stops (it only reads). The ask
count is 1 for `Write` and for `Erase`.

!!! note "ADR-0042 amended: no second ask before the commit"
    ADR-0042 section 4 says `Write` asks the gate before `nvs_set_blob` and again before `nvs_commit`. A second
    ask cannot do what an ask is for: `nvs_commit` writes nothing, and by then the entry is in flash, so a gate that
    shut between the two asks left the new record stored while the call answered `NotPermitted`. The port asks once
    and calls `nvs_commit` unasked; a shut gate then always keeps the old record, as the contract table says. The
    sentence of ADR-0042 section 4 that this changes is listed in the change record for the port, and the ADR is
    amended in kb-core.

## Power cut: what is relied on, and why there is no second copy

Everything below is read from ESP-IDF v5.5.6 `components/nvs_flash/src` (line numbers are of that release) and is
what the host model reproduces. In v5.5.7, the pinned release, one line of that folder differs (`nvs_storage.cpp:757`,
the comparison of a new value with the stored one), so the steps and the line numbers are the same. It is
an argument from the source, not a test result.

1. `nvs_set_blob` writes a blob in three flash steps (`Storage::writeItem`, `nvs_storage.cpp:392`, which calls
   `Storage::writeMultiPageBlob`, `:273`, at `:503` under the comment "Write the blob with new version"): the data
   chunks of the new version (a chunk range of the other of two versions, `VER_0` or `VER_1`), then the index item
   (`BLOB_IDX`) that names that version, then the removal of the old version's index (`:558`). A chunk or an item cut
   short fails its CRC; NVS drops it when it starts: `Storage::init` erases blob indexes whose chunk count or data
   length does not match (`eraseMismatchedBlobIndexes`, `nvs_storage.cpp:235`) and chunks that have no index
   (`eraseOrphanDataBlobs`), and where two indexes of one key exist, the page manager's duplicate detection removes
   the earlier one (`nvs_page.cpp:702-730`).
2. So after a cut at any point a reader sees the old record (before the index item is whole) or the new one (after
   it), never a mix. `nvs_erase_key` is two steps (the index item marked erased, then the chunks): the record or
   nothing. The marker is one item: it is there or not.
3. `nvs_commit` does no flash work (`nvs_handle_simple.cpp:101`, v6.1.1 `:109`). The port calls it so that a future
   NVS that does is covered, and does not depend on it.

**The order of the marker.** `Write` sets the marker before the blob; `Erase` removes the blob before the marker. A
cut between the two steps leaves the marker with the old blob (a write over a record: nothing changes), or the
marker with no blob (a first write, or an erase): the key then reads `CrcMismatch`, "a record was on its way or was
on its way out, and is not there". That is the safe side: a HAL refuses to energise on both `Empty` and
`CrcMismatch`, and an `Erase` that runs again finishes the removal. The opposite order would let a cut leave a
record with no marker, which a later rot would turn into `Empty`.

**No second copy.** ADR-0042 specifies NVS directly for this port ("an NVS entry write is power safe"), and the
steps above are a double buffer already: the old version stays in flash until the index of the new one is whole.
A second record per key of the port's own would double the flash used and the wear for a copy that the same NVS
code manages, and would add a format (a sequence number and a CRC of the port's own) to be versioned. The
kb-core `TwoCopyBlobStore` is for raw flash, where nothing below it makes a write atomic; it is not used here.
What a second copy would add is a fallback when NVS itself loses the newest record (below). That is a future
decision, listed under "Open points": an alternate-key scheme (A/B keys, `k0001` and an alternate, with a sequence
number in the record, `Write` alternating and `Read` taking the newer valid one) would give a fallback, at the cost
of twice the flash and a record format.

### A lost record

NVS gives no signal for a record that rotted. An item whose header fails its check is removed when NVS starts, and
an item whose data fails its check is erased when it is read. In ESP-IDF v5.5.6 the sequence is:

1. The first data read of a blob with a damaged chunk: `Page::readVariableLengthItemData` (`nvs_page.cpp:281`) erases
   the chunk and `nvs_get_blob` returns `ESP_ERR_NVS_NOT_FOUND`. The index item stays, so a size query still
   succeeds. The port: `CrcMismatch`, `Detail()` 0x1102.
2. A second data read in the same boot: `Storage::readMultiPageBlob` (`nvs_storage.cpp:663`) finds the index without
   its chunk, erases the whole blob, and its length check (`:714`) returns `ESP_FAIL`. The port: `Fault`,
   `Detail()` is `ESP_FAIL` (-1). **With `CONFIG_NVS_ASSERT_ERROR_CHECK=y` that check is an `assert`
   and the system aborts** (`nvs_internal.h`); leave the option at its default (off) if a read after a loss must
   not reset the chip, or read once per boot.
3. After that, or after the next start of NVS (`Storage::init` removes the index without data), the blob is
   gone.

What the reader sees, with the marker:

| Situation | `Read` |
| --- | --- |
| Never written | `Empty` |
| Written, intact | `Ok` |
| Written, blob missing or its data lost (first read) | `CrcMismatch` |
| Written, second read of a damaged blob in one boot | `Fault` (`ESP_FAIL`) |
| Written, blob gone (every later read, and after a restart) | `CrcMismatch` (the marker stays until a `Write` or an `Erase`) |
| A first `Write` that was cut short or did not fit (`Full`), before the blob was current | `CrcMismatch` |
| Torn `Erase` (the blob gone, the marker left) | `CrcMismatch`; running `Erase` again makes it `Empty` |

A record with no marker (stored by something else under the key) that goes bad is still lost without a trace: the
first read says `CrcMismatch` and the rest `Empty`. The tests pin this so it is not mistaken for a bug; every
record written through the port has a marker.

Other failures of NVS never turn into a record: a `Write` whose read back differs is `Fault`;
`ESP_ERR_NVS_REMOVE_FAILED` (the new value is written, the old one could not be removed) is `Fault`, and a `Read`
before the next start of NVS gives the old or the new record, each whole.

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
  key are both `ESP_ERR_NVS_NOT_FOUND`. The port then reads the marker (`nvs_get_u8`): not found is `Empty`, found
  (or a marker of another type) is `CrcMismatch`, and any other error of that read is mapped by the general column
  (its `esp_err_t` is `Detail()`). A read never creates the namespace.
- **A marker that cannot be stored.** The marker is the first entry a `Write` stores. If the partition has no room
  for it the answer is `Full` and nothing changed; if the blob then does not fit, the marker stays and the key reads
  `CrcMismatch` until it is written or erased.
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
  partition. The marker is one more entry per key, written once (the first write of the key) and again only after
  an erase: it adds no wear to the writes of a record that is overwritten. With the default 24 KiB partition (6 pages, one kept free) and the typical endurance of 100,000 erase
  cycles per sector, that is of the order of millions of writes if the record is the only user of the partition,
  far less if Wi-Fi calibration or other keys share it.
- NVS writes nothing when the new value equals the stored one, so a periodic "save the same settings" costs no
  wear. Up to ESP-IDF v5.5.6 this is not so for a record that NVS stored in more than one chunk: it is written again
  each time (fixed in v5.5.7). Still, write on change, not on a timer.
- The old version stays in flash until the new index is whole, so a record needs room for two versions.
- A write stalls the cores' access to flash-resident code while the flash is busy: tens of milliseconds when NVS
  erases a sector, shorter for a plain write (see the flash data sheet). That is why the gate exists; the port adds
  no wait of its own, and no call of the port can wait for ever.
- Settings that change often (an hourly counter, a log) do not belong in NVS; settings changed by a person or by
  commissioning do.

## Chips and SDK versions

The code uses `nvs_open_from_partition`, `nvs_get_blob`, `nvs_set_blob`, `nvs_get_u8`, `nvs_set_u8`,
`nvs_erase_key`, `nvs_commit` and `nvs_close`, the same in ESP-IDF v5.5 and v6.1. The `nvs_flash` component is a required component of
`kb_port_esp32`. Only the error name differs in the documentation: v6 reports a name or key that is too long as
`ESP_ERR_NVS_KEY_TOO_LONG` where v5.x says `ESP_ERR_NVS_INVALID_NAME`; both are mapped to `InvalidArgument`. NVS
encryption is the application's setup (`nvs_flash_secure_init`); the port neither needs nor changes it.

## What is not verified

- **Power-cut safety is argued from the NVS source, not tested.** The host model of NVS
  (`tests/fakes/esp-idf/fake_esp_idf.cpp`) has the flash transitions of "Power cut" and the tests cut at every one
  of them, but the transitions are a reading of ESP-IDF v5.5.6's source, so the tests check the port's logic against
  that reading, not NVS. The model also follows the reading for a damaged blob (first read `NOT_FOUND`, second
  `ESP_FAIL`, gone after a restart).
- **On-chip power-cut check (bring-up list).** Before the store holds a record that protects hardware: cut the
  supply during `Write` (a relay on a script, a scope on the supply) a few hundred times at different instants,
  including during the first write of a key, and read the record at each start. Each read must be the old record or
  the new one (or, for a first write or an erase, `Empty` or `CrcMismatch`), never a mix and never an `Ok` with
  other bytes. Repeat with an erase. Also read a record whose flash was damaged on purpose, on a build with
  `CONFIG_NVS_ASSERT_ERROR_CHECK` off and on, to see the `ESP_FAIL` of the second read (and the abort).
- The time of a write and of the stall on a chip, with NVS busy, near full, and when it garbage-collects.
- That `NVSHandleSimple::commit()` stays a no-op in later ESP-IDF releases: the port does not depend on it (it calls
  `nvs_commit` without a gate ask because it writes nothing in v5.5.6 and v6.1.1; a release where it writes would
  need the ask back, which is why the point is listed).
- ESP-IDF's NVS behaviours the model leaves out: wear levelling across pages, the garbage collector's timing,
  encrypted partitions, partitions with several namespaces under the entry limit
  (`ESP_ERR_NVS_NOT_ENOUGH_SPACE` also covers the limit on namespaces).

## Open points

- A fallback to an older record when NVS drops the newest is not implemented. The option is an alternate-key scheme
  (two keys per record, a sequence number in the record, `Write` alternating, `Read` taking the newer valid one),
  at the cost of twice the flash and a record format; see "No second copy". It would belong in the port only by a
  decision on ADR-0042.
- ADR-0042 section 4 (the second gate ask) is amended by this port's single ask; see "The gate".
- A first `Write` that does not fit leaves the marker, so the key reads `CrcMismatch` rather than `Empty`. Clearing
  it again would be a flash write after a failure; the safe answer was kept.
