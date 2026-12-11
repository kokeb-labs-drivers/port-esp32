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
| `EnsureReady()` | Refuses `rx_queue` over 64. Makes the receive queue (`rx_queue` frames) and the transmit gate (one token) as static queues in the controller's table entry, `twai_new_node_onchip` (pins, bit rate, mode flags, SDK `tx_queue_depth` 1, interrupt level 1, unlimited retransmission), registers the three callbacks, `twai_node_enable` |
| `Send(frame, timeout)` | Refuses at once with `BusError` if the node is bus-off (as v5.5). Takes the transmit gate (the port's own one-token queue, waited for at most `timeout` rounded up to whole ticks, never shorter than asked), fills the port's one `twai_frame_t`, `twai_node_transmit(node, frame, 0)`. The token comes back from the transmit-done callback, from the state-change callback when a bus-off ends (the SDK forgets the frame in the hardware buffer without a callback), or at once when the SDK refuses the frame. `Timeout` when the frame before is still on the wire (so `Send(frame, 0 ms)` straight after another `Send` is `Timeout`: the controller holds one frame); `BusError` when the node went bus-off during the wait. The SDK's own `twai_node_transmit_wait_all_done` is not used: its idle bit is set late through the timer task (priority 1 by default) and it rounds its timeout down |
| `Receive(frame, timeout)` | Waits at most `timeout` on the port's own receive queue, which the receive callback fills (`twai_node_receive_from_isr`) |
| `Status()` | `twai_node_get_info`: TEC, REC and bus errors from the SDK; `tx_failed` and `rx_missed` counted by the port's callbacks |
| `Recover(timeout)` | `twai_node_recover`, then status reads every millisecond until the node is back (at most `timeout`). No restart: the SDK enables the node again by itself |
| `Release()` | Under the controller lock, as before; then `twai_node_disable` (the SDK refuses it for a node that is bus-off, which is fine), `twai_node_delete`, and the queues are retired |

Differences from v5.5 that a caller can see (the v6 behaviour was read in the ESP-IDF v6.1.1 sources and is exercised
by `tests/test_can_v6.cpp` over a fake of the node API; none of it has run on hardware):

| Area | v5.5 | v6 |
| --- | --- | --- |
| Receive | The driver's queue | The SDK has no receive call, only a callback in the interrupt. The port keeps a queue of `rx_queue` frames. A full queue drops the new frame and counts it (`rx_missed`), as v5.5 did. v5.5 also counted hardware FIFO overruns in `rx_missed`; v6 does not report them, so `rx_missed` is lower in that case |
| Transmit queue depth | `tx_queue` frames in the driver's queue, plus one in the transmit buffer | One frame. `tx_queue` is checked (not 0) and otherwise unused on v6: `Send()` waits (at most its timeout) until the SDK has finished the frame before, so a burst of frames is paced by the bus, not buffered (the previous frame's transmit-done callback gives the turn back). The SDK keeps a pointer to the frame until it is done, so the port owns the one frame's storage. See the next row for why |
| Frames queued at bus-off | Read in the v5.5.6 source (`driver/twai/twai.c`, `twai_initiate_recovery_v2`): the recovery calls `xQueueReset` on the transmit queue and sets `tx_msg_count` to 0, so no frame queued before the bus-off is sent after it | The v6.1.1 SDK (`esp_twai_onchip.c`) keeps its transmit queue through a bus-off and starts the next queued frame when the node is active again, and has no call to empty the queue (read: no flush, no queue reset; `twai_node_disable` refuses a bus-off node). A setpoint or an enable queued before a bus-off would go out after it. The port therefore never lets a frame wait in the SDK (one frame at a time, previous row): at a bus-off the only frame the SDK holds is the one in the hardware buffer, which the SDK drops without a callback (`twai_hal_v1.c`, `esp_twai_onchip.c`), and nothing is queued behind it. Faults other than a bus-off are as on v5.5: a frame nobody acknowledges (bus unplugged, a single node) is retransmitted until the bus returns, and every `Send` meanwhile times out. The cost is the lost buffering; a deeper queue would need a task of the port that feeds the SDK, which this port does not have |
| The frame in the buffer at bus-off | Lost, as the queue is | Lost, with no transmit-done callback and not counted in `tx_failed`; the caller's `Send()` had returned `Ok` for it, as for any frame that was queued and then lost on v5.5 |
| Stopped state | `CanState::Stopped` after a recovery, until a restart | None: the SDK has no stopped state (a node that is not enabled reports bus-off). The port enables the node at open and disables it only at `Release()`, so `Stopped` is never reported on v6 and `Start()` has nothing to start |
| `Recovering` | The SDK says so | The port says so: set before `twai_node_recover`, cleared by the state-change callback |
| `Status::bus_errors` | Cumulative since the install | The SDK's count since the last enable, and it is reset to 0 by `twai_node_recover` |
| `tx_failed` | `tx_failed_count` of the driver | A transmit-done callback with `is_tx_success` false (the SDK gives no total) |
| Controller number | `config.controller` is the hardware controller | The SDK assigns a free hardware controller itself; `config.controller` stays the port's own slot number (claims, tables). On a chip with two controllers (ESP32-C6, ESP32-P4's three) the hardware controller of object 1 may be controller 0 |
| Bit timing | The `TWAI_TIMING_CONFIG_*` presets (sample point 68 to 80 %, depending on the rate and the clock) | The SDK computes it from the bit rate with its own default sample point (87.5 % below 500 kbit/s, 80 % from 500, 75 % from 800). The same eight rates are accepted, anything else is `InvalidArgument` |
| Modes | `TWAI_MODE_NORMAL`, `NO_ACK`, `LISTEN_ONLY` | Normal; `enable_self_test` (no acknowledgement needed); `enable_listen_only` (`twai_node_transmit` returns `ESP_ERR_NOT_SUPPORTED`, `Unsupported`, as v5.5) |
| CAN FD | Not a feature | A chip with CAN FD (hardware filter) could deliver an FD frame; the port drops it in the callback and does not count it |
| Memory | The driver's own | No heap: the receive queue (`rx_queue` x 16 bytes, at most 64 frames, so at most 1 KiB), the one-token transmit gate and the one transmit frame live in the port's static table, one entry per controller (`xQueueCreateStatic`). An `rx_queue` over 64 is refused by `EnsureReady()` with `InvalidArgument` (v6 only). `tx_queue` has no cap: it is unused |
| Refused delete | The handle is dropped | `twai_node_disable` fails on a node that is bus-off (a disabled node is bus-off, and the SDK refuses to disable one), so `Release()` ignores its result and deletes the node, which the SDK accepts in that state and which frees the interrupt. If `twai_node_delete` refuses (it cannot after that), the node and its queues are kept so the callbacks never meet a retired queue; the controller then stays `Busy` until a restart |
| Interrupt | `ESP_INTR_FLAG_LEVEL1` | `intr_priority` 1, the same level. The callbacks are `IRAM_ATTR` (required when `CONFIG_TWAI_ISR_CACHE_SAFE` is set) |

Not verified on hardware: that a frame sent on v6 arrives on a real bus, the bit timing against an analyser (and against the v5.5 timing before v5.5 and v6 nodes share one bus: the sample points differ; check this on the bench first), bus-off
recovery on a real transceiver, the receive queue under load. Neither the v5.5 nor the v6 CAN path has run on hardware (docs/targets.md, docs/testing.md; no record in docs/assurance/bench/runs/).
