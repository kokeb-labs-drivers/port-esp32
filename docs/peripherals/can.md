# CAN (TWAI)

`kb::port::esp32::CanController` satisfies `kb::iface::CanBus` over ESP-IDF's TWAI driver, handle API
(`twai_driver_install_v2` and the `_v2` calls) on ESP-IDF v5.5, and over the node API (`esp_twai.h`) on ESP-IDF v6, so
every controller of the chip can be used. Classic CAN 2.0A/B. The tables below describe v5.5; "ESP-IDF 6" at the end
says what the boundary does on v6 and every difference.

## How it works

| Member | SDK call |
| --- | --- |
| `EnsureReady()` | Claims TX and RX, `twai_driver_install_v2` (mode, pins, queues, timing, accept-all filter), `twai_start_v2` |
| `Send(frame, timeout)` | `twai_transmit_v2`, waiting at most `timeout` for a queue slot |
| `Receive(frame, timeout)` | `twai_receive_v2`, waiting at most `timeout` |
| `Status()` | `twai_get_status_info_v2`: state, TEC, REC, failed, missed, bus errors |
| `Recover(timeout)` | Bus-off: `twai_initiate_recovery_v2`, then status reads every millisecond until stopped (at most `timeout`), then `twai_start_v2`. Stopped: `twai_start_v2`. Running: nothing |
| `Release()` | Under the controller lock: new calls refused, running `Send`/`Receive`/`Status` calls waited for (at most `kMaxTimeout` plus 100 ms; else `Busy` and the controller stays up), then `twai_stop_v2`, `twai_driver_uninstall_v2` |

<!-- figure: can-send-receive -->
<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../diagrams/can-send-receive.dark.svg">
  <img src="../diagrams/can-send-receive.svg"
    alt="Sequence of a CAN Send and a Receive on the ESP32 port, in which Send returns once the TWAI driver
    has queued the frame, the controller sends it on the bus by interrupt, and Receive takes a frame
    another node sent.">
</picture>
<!-- /figure -->

## Pins and bit timing

| Item | Note |
| --- | --- |
| TX, RX | Any GPIO to a CAN transceiver's TXD and RXD (the TWAI needs a transceiver on the bus) |
| Bit rates | 25k, 50k, 100k, 125k, 250k, 500k, 800k and 1M bit/s from ESP-IDF's `TWAI_TIMING_CONFIG_*` (sample point about 80 %); others are `InvalidArgument` |
| Modes | `Normal`; `NoAck` (sends without an acknowledgement: a node alone on the bus); `ListenOnly` (never drives the bus) |
| Controllers | `SOC_TWAI_CONTROLLER_NUM`: 2 on ESP32-C6, 3 on ESP32-P4, 1 elsewhere |

## Timing limits

| Wait | Bound |
| --- | --- |
| `Send` | The call's `timeout` for a transmit queue slot (the frame is then sent by the SDK's interrupt) |
| `Receive` | The call's `timeout` |
| `Recover` | The call's `timeout`; bus-off recovery takes 128 x 11 recessive bits (1.4 ms at 1 Mbit/s, 56 ms at 25 kbit/s) |

Every timeout is capped at `kMaxTimeout` (2 s), so kb-core's `kMaxMilliseconds` never becomes `portMAX_DELAY`. The
SDK queues are safe from several tasks; `Send()` and `Receive()` take no lock of their own but are counted, so
`Release()` never uninstalls the driver under a running call. `Recover()` holds the controller's lock.

## Results

| Result | When |
| --- | --- |
| `Ok` | Queued, or taken |
| `Timeout` | No slot or no frame in time (`ESP_ERR_TIMEOUT`) |
| `BusError` | The controller is not running: bus-off or recovering (`ESP_ERR_INVALID_STATE`), or the SDK refused the frame (`ESP_FAIL`) |
| `InvalidArgument` | dlc above 8, an identifier wider than 11 (or 29) bits, a bit rate without timing, a bad pin or controller |
| `Unsupported` | A chip without TWAI (`ESP_ERR_NOT_SUPPORTED`) |
| `Busy` | Another object has the controller; `Recover()` while another `Recover()` runs |
| `NotReady` | Before `EnsureReady()` |

## ESP-IDF 6

ESP-IDF v6 removed the driver the port was written against: `driver/twai.h` is now an `#error`, and the replacement,
`esp_twai.h` with `esp_twai_onchip.h` (`twai_new_node_onchip`, `twai_node_*`), is a different model. The public API,
`CanController`, the claims and the platform-free logic (`src/can.cpp`) do not change; only `src/boundary/can.cpp`
does, in two bodies chosen by `ESP_IDF_VERSION` (the one place a version macro is read; layering rules allow `ESP_IDF_*`
in boundary files only). The diagram above shows the v5.5 calls.

| Port call | ESP-IDF 6 |
| --- | --- |
| `EnsureReady()` | Allocates the receive queue (`rx_queue` frames), the transmit slots (`tx_queue` frames) and their free list (FreeRTOS queues and one block of internal RAM, once, until `Release()`), `twai_new_node_onchip` (pins, bit rate, mode flags, `tx_queue_depth`, interrupt level 1, unlimited retransmission), registers the three callbacks, `twai_node_enable` |
| `Send(frame, timeout)` | Refuses at once with `BusError` if the node is bus-off or stopped (as v5.5). Takes a free slot (waits at most `timeout`; `Timeout` when none), fills the slot's `twai_frame_t`, `twai_node_transmit(node, frame, 0)`. The transmit-done callback gives the slot back |
| `Receive(frame, timeout)` | Waits at most `timeout` on the port's own receive queue, which the receive callback fills (`twai_node_receive_from_isr`) |
| `Status()` | `twai_node_get_info`: TEC, REC and bus errors from the SDK; `tx_failed` and `rx_missed` counted by the port's callbacks |
| `Recover(timeout)` | `twai_node_recover`, then status reads every millisecond until the node is back (at most `timeout`). No restart: the SDK enables the node again by itself |
| `Release()` | Under the controller lock, as before; then `twai_node_disable`, `twai_node_delete`, and the queues and slots are freed |

Differences from v5.5 that a caller can see (the v6 behaviour was read in the ESP-IDF v6.1.1 sources and is exercised
by `tests/test_can_v6.cpp` over a fake of the node API; none of it has run on hardware):

| Area | v5.5 | v6 |
| --- | --- | --- |
| Receive | The driver's queue | The SDK has no receive call, only a callback in the interrupt. The port keeps a queue of `rx_queue` frames. A full queue drops the new frame and counts it (`rx_missed`), as v5.5 did. v5.5 also counted hardware FIFO overruns in `rx_missed`; v6 does not report them, so `rx_missed` is lower in that case |
| Transmit queue depth | `tx_queue` frames in the driver's queue, plus one in the transmit buffer | `tx_queue` frames in all, the one on the wire included: one fewer frame can be pending. `Send()` waits for a slot, the SDK keeps a pointer to the frame until it is sent, so the port owns the frame storage |
| Frames held at bus-off | The driver's behaviour (not re-read for this change) | The SDK keeps the pending frames and sends them after the recovery. While the node is bus-off every slot may stay taken, which is why `Send()` checks the state before it waits for a slot |
| Stopped state | `CanState::Stopped` after a recovery, until a restart | The SDK has none (a disabled node reports bus-off). The port tracks it: `Stopped` only between a failed enable and the next one. After a bus-off recovery the node is running: `Recover()` never calls a start |
| `Recovering` | The SDK says so | The port says so: set before `twai_node_recover`, cleared by the state-change callback |
| `Status::bus_errors` | Cumulative since the install | The SDK's count since the last enable, and it is reset to 0 by `twai_node_recover` |
| `tx_failed` | `tx_failed_count` of the driver | A transmit-done callback with `is_tx_success` false (the SDK gives no total) |
| Controller number | `config.controller` is the hardware controller | The SDK assigns a free hardware controller itself; `config.controller` stays the port's own slot number (claims, tables). On a chip with two controllers (ESP32-C6, ESP32-P4's three) the hardware controller of object 1 may be controller 0 |
| Bit timing | The `TWAI_TIMING_CONFIG_*` presets (sample point 68 to 80 %, depending on the rate and the clock) | The SDK computes it from the bit rate with its own default sample point (87.5 % below 500 kbit/s, 80 % from 500, 75 % from 800). The same eight rates are accepted, anything else is `InvalidArgument` |
| Modes | `TWAI_MODE_NORMAL`, `NO_ACK`, `LISTEN_ONLY` | Normal; `enable_self_test` (no acknowledgement needed); `enable_listen_only` (`twai_node_transmit` returns `ESP_ERR_NOT_SUPPORTED`, `Unsupported`, as v5.5) |
| CAN FD | Not a feature | A chip with CAN FD (hardware filter) could deliver an FD frame; the port drops it in the callback and does not count it |
| Memory | The driver's own | Besides the SDK's: `rx_queue` x 16 bytes of FreeRTOS queue, `tx_queue` x about 48 bytes of slots, a `tx_queue`-byte free list, allocated at `EnsureReady()` and freed at `Release()` (the one place the CAN boundary allocates; v5.5 allocated the same inside the driver) |
| Refused delete | The handle is dropped | If `twai_node_delete` refuses (it cannot after the disable), the node, its queues and slots are kept so the callbacks never meet freed memory; the controller then stays `Busy` until a restart |
| Interrupt | `ESP_INTR_FLAG_LEVEL1` | `intr_priority` 1, the same level. The callbacks are `IRAM_ATTR` (required when `CONFIG_TWAI_ISR_CACHE_SAFE` is set) |

Not verified on hardware: that a frame sent on v6 arrives on a real bus, the bit timing against an analyser, bus-off
recovery on a real transceiver, the receive queue under load. The v5.5 CAN path has run on hardware; the v6 path has not.
