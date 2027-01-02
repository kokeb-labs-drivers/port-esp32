# Changelog

All notable changes of port-esp32. The format follows Keep a Changelog; versions follow Semantic Versioning (before
1.0 a minor version may break).

## [Unreleased]

## [0.1.0-rc.3] - 2027-01-01

Release candidate. Nothing new was verified on hardware: no bench run is recorded in
`docs/assurance/bench/runs/`.

### Added

- The mutation testing job gates CI: a run fails below 80 % of the mutants killed (level `standard`; it was report
  only). Mutants that cannot change behaviour are listed with their reason in `_config/mutation-equivalents.yml`. Host
  tests for the survivors: the public defaults and enumeration values, release paths, slot and device limits, the SPI
  and ADC boundary results, and the settings handed to ESP-IDF, which the fake now records. No port code changed.
- Host tests at the limits and on the error paths, found through the mutation report: the inclusive limits of every
  configuration, the SPI call bound at exactly kMaxTimeout, the I2C NACK, ambiguous and timeout bands to the
  microsecond, the UART refill wait, the PWM one-bit frequency limit, the ADC stream lap threshold, the claim tables
  and caller records; the ESP-IDF fake now records the pulls, the SPI bus configuration, the ADC attenuation and the
  UART driver's buffer and interrupt flags. No port code changed.
- CI quality gates: an SPDX SBOM with the vendored kb-core; mutation testing; libFuzzer targets for the
  ADC result decoding and both CAN receive paths (`tests/fuzz`, replayed by CTest); MC/DC gated at 90 %;
  ThreadSanitizer on the host tests (`tools/tsan.sh`); a reproducible-build check of the ESP32-C6 binaries and size,
  stack-frame and no-heap budgets of the port's objects (`tools/idf_checks.sh`, `KB_PORT_ESP32_STACK_USAGE`).
- `gcovr.cfg` with `merge-mode-functions = separate`: coverage over the two test libraries that compile the v5.5 and the
  v6 body of `can.cpp` and `dma.cpp` no longer aborts on a function that sits on two lines. Both bodies are counted
  (`can.cpp`: 314 lines, 30 functions); the floors are unchanged.
- `tools/check_layout.py` refuses a document that claims the port was verified on the bench while
  `docs/assurance/bench/runs/` holds no run record; the docs claimed it for ESP-IDF v5.5 and its CAN path, and no run
  has been recorded (they now say "pinned").
- ESP-IDF v6.1 support next to the pinned v5.5 (builds for ESP32-C6 and ESP32-S3 on v5.5.6 and v6.1.1). Two boundary
  files branch on `ESP_IDF_VERSION` (v6 removed what they called): `src/boundary/dma.cpp` (`esp_dma_utils.h` is gone;
  the DMA memory rule is rebuilt from `esp_ptr_dma_capable` and `esp_cache_get_alignment`) and `src/boundary/can.cpp`
  (`driver/twai.h` is an `#error`; the CAN boundary uses the `esp_twai` node API, with a receive queue, counters and
  the recovering state kept by the port, and one frame at a time handed to the SDK: the v6 SDK keeps queued frames
  through a bus-off and sends them after it, the v5.5 driver dropped them, and no frame queued before a bus-off may go out after it; the turn for the next frame comes from the port's own callbacks, not from the SDK's late idle signal).
  The v6 CAN state is static, in the port's own table (no heap: `xQueueCreateStatic`; an `rx_queue` over 64 is refused on
  v6); the callbacks find their controller by the node handle, not by the SDK's user pointer.
  `CanController` and the platform-free logic do not
  change; every semantic difference is in docs/peripherals/can.md ("ESP-IDF 6") and docs/dma.md. `esp_driver_twai`
  joins the component's requirements. Host tests over an ESP-IDF 6 fake (`KB_FAKE_IDF_V6`: the node API, no
  `esp_dma_utils.h`): `kb_port_esp32_v6_tests`. CI builds `port_selftest` for ESP32-C6 and ESP32-S3 in the
  `espressif/idf:v6.1.1` container (`targets-idf6`). Nothing of the v6 path has run on hardware.
- `NvsBlobStore` (`nvs_blob_store.hpp`, docs/peripherals/nvs-blob-store.md): records that survive a reset in the
  ESP-IDF non-volatile storage, as `kb::iface::BlobStore` (kb-core ADR-0042). One NVS blob per key (NVS key `k` and
  four hex digits) and one marker entry per written key (`m` and the same digits, a u8) in one namespace of one
  partition, the record bytes as given; a static table of keys with their capacities and a static read-back buffer,
  no heap, no exceptions, no wait of its own. `Write` and `Erase` ask the caller's `WriteGate` once, before the NVS
  calls (a shut gate changes nothing; `nvs_commit` writes nothing in v5.5.6 and v6.1.1 and is not asked again),
  read the result back, and leave the old record or the new one after a power cut at any instant (NVS's
  versioned blobs, argued from its source; no second copy of the port's own, and the page says why). The marker
  is set before the first blob write and erased after the blob, so a key whose record was written and is gone
  reads `CrcMismatch`, never `Empty` ("never written"): a HAL refuses to energise on both. Every NVS error code is
  mapped (`MapNvsErr()`): damaged data `CrcMismatch`, no room `Full`, NVS not initialised `NotReady`, a second
  read of a damaged blob `Fault` (`ESP_FAIL`). `nvs_flash_init()` stays the application's call. Host tests over a
  fake of NVS that models its blob versions, its handling of damaged data and power cuts: the state after a cut
  at every flash transition of a write and an erase, the gate ask, size limits, the marker, a damaged blob, NVS
  not initialised, a full partition, every NVS error at every step, and the kb-core `BlobStore` scenario run on
  this store and on `FakeBlobStore`. The self-test example keeps a boot counter in it. `nvs_flash` is a required
  component.
- `Watchdog` (`watchdog.hpp`, docs/peripherals/watchdog-system.md): the ESP-IDF task watchdog as `kb::iface::Watchdog`.
  `Arm()` sets the timeout (panic on a missed kick) and subscribes the calling task, `Kick()` is refused and counted
  before a successful `Arm()` (nothing is called) and from a task the TWDT does not watch; the armed phase and window
  are kept once per chip, so a second object sees them and cannot arm another window (`AlreadyStarted`); no wait
  anywhere. Host tests, including the kb-core `FakeWatchdog` scenario run on both.
- `System` (`system.hpp`): the reset cause (`esp_reset_reason()` mapped to `kb::utils::ResetReason`, read once per
  boot for the whole port), `Restart()` over `esp_restart()` and the die temperature in thousandths of a degree
  Celsius over `temperature_sensor` (`Unsupported` on a chip without it). Not yet compiled against real ESP-IDF
  headers or run on a chip; see "What is not verified" on the page.

### Changed

- **The pinned ESP-IDF is v5.5.7** (was v5.5.6): the CI containers of the ESP32 builds and of the target checks, by
  digest. It has Mbed TLS 3.6.8, which fixes 19 security advisories of 3.6.7, and the compiler GCC 14.4.0 (was
  14.2.0). The SDK sources that this port relies on were compared: no code of the port changes. One thing in
  docs/peripherals/nvs-blob-store.md does: NVS skips an equal write for records of more than one chunk only since v5.5.7.
- kb-core now lives in `kokeb-labs-platform`: `tools/kb_core_snapshot.py` and the docs name that address. The lock
  keeps the old one until the next `--update`; GitHub redirects it.
- The pinned kb-core copy moves from v0.1.0-rc.3 to v0.1.0-rc.4 (the `BlobStore` and `CanController` contracts,
  ADR-0042).

## [0.1.0-rc.2]

Tagged without a changelog section of its own; these entries, written down when v0.1.0-rc.3 was prepared, are those
that the changelog of v0.1.0-rc.2 already listed and that are not in v0.1.0-rc.1.

### Added

- `kb_port_irq_save()` and `kb_port_irq_restore()` (`src/boundary/irq.cpp`): the interrupt-mask pair that kb-core's
  read-modify-write helpers need on a core without atomic instructions (kb-core ADR-0039; ESP32-C3), over
  `portSET_INTERRUPT_MASK_FROM_ISR` and `portCLEAR_INTERRUPT_MASK_FROM_ISR`, in IRAM, defined on every target. Host
  tests over the fake port layer (`tests/test_irq.cpp`); the ESP-IDF build of it waits for CI. The pinned kb-core
  copy gets `atomic_rmw.hpp` with kb-core's release of ADR-0039; until then the pair is declared in the file itself.
- The kb-core smoke apps `kb_utils_smoke` and `kb_rtos_smoke` (`kb::utils` and `kb::rtos` over FreeRTOS on a target,
  logged once), moved here from kb-core's in-tree ESP32 port, which kb-core drops. CI builds them for ESP32-C3 and
  ESP32-C6.
- Figures: a matrix of the bus contracts the port implements (native, adapted, planned, not available) on the home
  page, and a sequence of one transaction through the port on the I2C, SPI, UART and CAN pages, drawn by figkit from
  models in `docs/model/` (light and dark SVG, readable on a phone).
- CI path filter: a pull request that changes only documentation runs only the docs, handbook and DCO checks; the
  gate allows the code jobs to be skipped only then. The docs publish only from main and `v*` tags.
- DMA (docs/dma.md), on kb-core's `kb::dma`: `dma.hpp` (the regions `InternalRam`, `InternalRamL1`, `Psram<L>`, the
  DMA masters, `SpiLimits<Target, Dma, StagingBytes>` as `kb::dma::BusLimits`, the static `SpiStaging<N>`,
  `kInterruptLimits` and `InterruptLevelOf`, `RequireSpiHalfDuplexPhases`, `EspCacheOps` over `esp_cache_msync`);
  `spi_dma.hpp` (`SpiDmaChannel<Region>`: zero-copy SPI DMA of a `kb::dma::Buffer` through a `kb::dma::Lease`, with
  `Start`, `Poll`, `Cancel` and `Recover`); `adc_stream.hpp` (`AdcStream<Frame, Frames>` and `AdcStreamDefault`: ADC
  continuous mode into a `kb::dma::Stream`, the frame copied in the conversion-done interrupt with its time, the pool
  overflow a separate counted signal, a start-time shape check with a reported one-shot fallback, an IRAM-safe
  interrupt path placed by the component's `linker.lf`).
- SPI: `SpiBusConfig::staging` (a board's static staging buffer, checked at start), `interrupt_level` (the ESP-IDF
  level from the board's stream assignment), `dma_fallback` (no free DMA channel: run without DMA, reported);
  `SpiBus::Capabilities()`, `Health()`, `DmaActive()`.
- The kb-core DMA conformance suite, T1 to T18, run against the port's classes linked against kb-core's host
  DMA-and-cache model (`kb_port_esp32_conformance`, `tests/dma_model/`).
- The DMA bench kit: the apps `dma_spi_bench` and `dma_adc_bench` in `tests/target/dma/` (built in CI for esp32c6,
  esp32s3 and esp32), the procedure for an ESP32-C6, an ESP32-S3 and an ESP32 devkit with wiring figures, the evidence
  form and the runs folder (`docs/assurance/bench/`).
- `I2cConfig::stretch_limit_us`, per-call I2C timeouts, `I2cController::AllowNackProbe()` (the probe after a NACK
  is now opt-in per address), a bus reset at `EnsureReady()`.
- Pin claims across every peripheral; `OutputConfig::safe`; `InputConfig::foreign_isr_service_ok`;
  `UartConfig::event_queue`; `AdcConfig::default_vref_mv`; `SpiDevice::ActualClockHz()`; `SpiStats::late`;
  `SpiBusConfig::dma_buffer_bytes`, `SpiBus::MaxFrameBytes()`, `kSpiMaxFrameBytes`, `kSpiMaxDmaFrameBytes`.
- CI calls ci-tools at a commit SHA and names the ESP-IDF image by digest.

### Changed

- The pinned kb-core copy is at kb-core's main at d4d8596 (was 3c42e5f, 31 commits earlier).
- SPI with DMA: every DMA transaction carries `SPI_TRANS_DMA_BUFFER_ALIGN_MANUAL`, so ESP-IDF refuses instead of
  allocating a bounce buffer; nothing is allocated per transfer on any target. Breaking on the ESP32-P4: a DMA
  receive whose length is not a whole number of 64-byte cache lines is refused with `InvalidArgument` (before, ESP-IDF
  bounced it through the heap per transfer).
- SPI with DMA and no free DMA channel: `EnsureReady()` returns `Unsupported` (was `NoDevice`).
- The staging buffer of a host whose transaction never ended stays held until the host is torn down, and is counted
  in `Health().quarantined`.
- The kb-core copy adds the `dma` part and its host model (`components/lib/dma/{CMakeLists.txt,inc,host}`);
  `tools/kb_core_snapshot.py` copies what kb-core's `tools/layout/layout.py vendor` lists.
- The port stands alone: the pcal9555, tmc5160 and bno08x driver submodules, `drivers/drivers.lock.yml`, the pin-hygiene
  workflow and the driver examples are removed; the one example is `port_selftest` (it also brings up the I2C and SPI
  buses). Chip drivers are bound through the port in their own repositories.
- The kb-core copy follows kb-core's `components/` layout (kb-core `main` at 2976aaf: `lib/` -> `components/lib/`,
  the host RTOS backend in `components/ports/host/`, plus `tools/layout/paths.yml`, which kb-core's CMake reads); 65 files
  in the lock.
- Source layout: every public header has a source file of the same name (`src/adc.cpp` for `adc.hpp`, and so
  on; `error.hpp` and `version.hpp` are header-only), and the SDK boundary is one file per SDK component in
  `src/boundary/` (`i2c.cpp`, `spi.cpp`, `uart.cpp`, `gpio.cpp`, `adc.cpp`, `pwm.cpp`, `can.cpp`, `no_can.cpp`,
  `time.cpp`, `log.cpp`, `error.cpp`). The combined files (`adc_pwm.cpp`, `can_time_log.cpp`,
  `esp32_*_boundary.cpp`) are gone; `i2c_controller.cpp` is `i2c.cpp` and `spi_device.cpp` is `spi.cpp`.
  `tools/check_layout.py` (preflight and ctest) fails on a header without its source or a file that matches no
  header. No behaviour change; the MISRA records name the new files.
- **Breaking:** an SPI frame is one transaction: at most `kSpiMaxFrameBytes` (64) without DMA and the host's
  `dma_buffer_bytes` (at most `kSpiMaxDmaFrameBytes`, 4092) with DMA; longer frames are refused with
  `InvalidArgument`. 0.1.0-rc.1 split longer frames into chip-select-held chunks. isf15acp4 (96-byte data
  chunks) needs DMA or chunks of 60 bytes or less; bmp581 and bno08x over SPI need DMA.
- **Breaking:** `SpiStats::rebuilds` is replaced by `SpiStats::late`; SPI clocks below 1 kHz are refused.
- With DMA, an SPI host allocates its DMA buffer (twice `dma_buffer_bytes`) once in `EnsureReady()`.
- The kb-core copy is kb-core `main`; `tools/kb_core_snapshot.py` refuses commits that are neither tagged nor on
  kb-core's main branch.

### Fixed

- SPI: every transfer was refused on ESP-IDF v5.5, which takes only `portMAX_DELAY` in `polling_start`. A frame is
  one polling transaction; the end wait is the frame's wire time plus the timeout, then once more; a transaction
  that never ends marks the host failed instead of hanging a task or the host.
- SPI with DMA: frames go through a port-owned DMA buffer per host, allocated once, so any caller buffer works
  and the DMA's word rounding of receive lengths never writes past a caller's buffer. On chips with a cache in
  front of internal RAM (ESP32-P4) ESP-IDF still bounces a receive not in whole cache lines per transfer; a
  transient lack of heap there is `Busy`. An SPI timeout too long for any frame is refused at `EnsureReady()`.
- I2C: failures are classified in three time bands (ESP-IDF returns one code for NACK and stretch timeout; v6
  another one): faster than the earliest timeout a NACK, slower than the wire time a timeout, between unsplit;
  `ESP_ERR_TIMEOUT` is reported as `Busy`. Millisecond timeouts reach ESP-IDF as whole ticks plus one.
- `LastError()` and `LastFailure()` of shared objects report the calling task's own call; counters are atomic;
  `Release()` and the destructors take the object's lock; CAN `Release()` waits for running calls.
- Every timeout is capped at `kMaxTimeout` (2 s); kb-core's "no limit" never reaches ESP-IDF as a wait for ever.
  An SPI frame whose worst case would exceed it is refused. Each peripheral page gives a call's worst case.
- Controller numbers (I2C, UART, SPI host, TWAI) are claimed before the SDK is called: a second object on the
  same controller is refused and cannot disturb the first.
- PWM: channels share a timer only at one frequency, the duty is clamped to the period, and an idle-high channel
  shows high from the start.
- GPIO: `Release()` and the destructor drive a safe level instead of `gpio_reset_pin` (which enabled the
  pull-up); an ISR service installed by the application takes only IRAM callbacks unless stated otherwise.
- UART: a full event queue is reported as lost events (`Overflow`, `kEventsLost`); `WaitTxDone()` takes the
  writer lock.
- A failed RTOS lock creation fails `EnsureReady()`; `LogSink` refuses a null tag.

## [0.1.0-rc.1]

First release candidate: kb-core's contracts over ESP-IDF v5.5 for the ESP32 family.

### Added

- `I2cController` (`I2cBus`): per-transfer addressing, address and data NACK told apart, stuck-bus detection and
  nine-clock recovery, statistics, a bounded lock.
- `SpiBus` and `SpiDevice` (`SpiDevice`, `SpiClockControl`): frames of any length with chip select held, clock
  changes, re-creation after an SDK timeout, a bounded bus lock.
- `Uart` (`UartPort`, `UartBaudControl`, `UartTxDrain`): a FIFO writer bounded by its timeout, a first-byte reader,
  latched receive errors, RS-485 half duplex, separate reader and writer locks.
- `OutputPin` and `InputPin` (`GpioOutput`, `GpioInput`, `GpioInterrupt`), with pin claims.
- `AdcChannel` (`AdcChannel`) with shared units and eFuse calibration (curve or line fitting).
- `PwmChannel` (`PwmOutput`) on LEDC with the finest resolution the clock allows.
- `CanController` (`CanBus`) on TWAI with bus-off recovery; `Unsupported` on chips without TWAI.
- `Clock` (`MonotonicClock`), `BusyWait` (`BusyWait`), `LogSink` (`LogSink`).
- The `esp_err_t` to `kb::Status` mapping with the vendor code kept in `Detail()`.
- Host tests over fakes of every ESP-IDF call, compile-fail tests, header checks; ESP-IDF examples binding the
  pcal9555, tmc5160 and bno08x drivers for every ESP32 target.
