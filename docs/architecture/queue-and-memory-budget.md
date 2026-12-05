# Queue Control, Losses and Memory Budget (G15)

## 1. Overview and Motivation

During the continuous high-rate acquisition of the Handek 1008C (up to 2.4 MSa/s added scanning or continuous rates of 440 Sa/s to dozens of kSa/s per channel), persistent disk writing (`.lsrec` format) and consumption for graphical rendering (`Preview` to 10–60 Hz) have substantially different temporal characteristics and latency constraints:

1. **Disk Writing:** Subjects to system file system latency variations (I/O burst, disk cache flush, pendrive writing USB or SSD saturated).
2. **Graphic Interface / View:** The rendering of waveforms in the GPU/Scene Graph or in the CPU may undergo temporary freezes by modal windows, resize or heavy load of the operating system.
3. **USB / ADC:**The internal buffer of the Handek 1008C microcontroller and the USB isócrono/bulk endpoint do not tolerate undrained stops, generating immediate loss of packages and hardware buffer burst (`Flag_BufferOverrun`).

The task **G15** implements strict queue control, configurable descarte/bloqueio policies, explicit byte accounting in transit and deterministic RAM consumption ceiling, ensuring that slow I/O or interface never degrade data integrity nor break application memory limits.

---

## 2. Uncoupled Pipeline Architecture

```
                     +----------------------------+
                     |    USB / ADC Acquisition   |
                     |  (Thread de Hardware USB)  |
                     +--------------+-------------+
                                    |
                    Batch de Amostras (raw16 + volts)
                                    |
          +-------------------------+-------------------------+
          |                                                   |
          v                                                   v
+-------------------+                               +--------------------+
|   Preview Queue   |                               |   RecordingQueue   |
| (Desacoplada UI)  |                               | (Buffer Circular)  |
| - mutex trylock   |                               | - 4.096 slots     |
| - rate limit 10Hz |                               | - política overflow|
| - drop accounting |                               | - in-flight bytes  |
+---------+---------+                               +---------+----------+
          |                                                   |
          v                                                   v
+-------------------+                               +--------------------+
|  GUI / Controller |                               |    Disk Worker     |
| (QML Scene Graph) |                               | (CaptureWriter I/O)|
+-------------------+                               +--------------------+
```

### 2.1 Decoupling between Recording and Preview
- `Preview` operates through `publish()` with non-blocking lock (`std::try_to_lock`) and rate limitation (minimum 100 ms between screen posts).
- If the graphical interface is busy processing a frame, the `Preview` atomically increases the `preview_drops_` counter without blocking the producer thread.
- The disk recording (`RecordingQueue`) operates completely independently and isolatedly, ensuring that slowness in UI never causes drop in disk recording.

---

## 3. Overflow Policies (`QueueOverflowPolicy`)

`RecordingQueue` supports three explicit and configurable policies for when the disk cannot track the acquisition rate (`size_ == capacity`):

| Policy | Identificador | Behaviour under Full Row | Treatment in LSREC Format | Recommended Use Case |
|---|---|---|---|---|
| **StopOnOverflow** | `0` | Rejects excess block, defines fatal error `DeviceError::BufferOverflow` and closes the recording. | Recording completed immediately, preserving integrity of the accepted blocks before error. | Certification tests, recordings that don't tolerate any point loss of samples. |
| **DropAndRecordGap** | `1` | Discard the excess block, increase statistics of descarte/gap (`rejected`, `gaps_detected`) and do not abort. | The next accepted block receives the `BlockFlags::Flag_GapDetected` flag (0x01) in the binary header of the `.lsrec` block. | Long-lasting datalogging (multi-hour automotive diagnostic sessions on slow pendrive). |
| **BlockProducer** | `2` | Block the producer thread through `condition_variable::wait_for` until vacancy or timeout is set. | Preserves all sequential blocks without loss while drainage occurs before the timeout. | Controlled benchmarks, synchronous sinks and batch processing. |

### 3.1 Gap Signal (`Flag_GapDetected`)
When the `DropAndRecordGap` policy discards blocks:
- The queue marks `pending_gap_ = true`.
- When a vacancy is released and the next batch is accepted in the queue, the `sequence_id` jump ensures that `CaptureWriter::write_batch` detects `batch.sequence_id != expected_seq_` and applies `Flag_GapDetected = 0x01` to the 36 bytes block header.
- When reading by `CaptureReader`, the `gaps_detected()` function accounts for exactly the discontinuities introduced by the discards.

---

## 4. Budget and Memory Ceiling RAM

To avoid repeated dynamic allocations and heap fragmentation during long datalogging sessions:

1. **Pre-allocated slots:** Capacity is fixed during the session, between 2 and 4,096 blocks, with 4.096 pattern from 01/12/2026 (64 to 29/11/2026; 1.024 between these dates). CLI accepts `--queue-blocks N` and the service accepts `queue_blocks` when starting the recording. Sample vectors grow as batches occupy each slot.
2. **Preservation of `raw16`:**
   - The raw samples of 12 bits (`RawSample`, 16 integers bits `0..4095`) are preserved directly in `raw_channels` without floating point recalculation or conversion to Volts in the queue.
   - When writing is set to `--storage raw`, `CaptureWriter` records directly from the raw memory of 16 bits to the binary payload of the file.
3. **Occupation Metrics:**
   - `in_flight_bytes()` accounts for the capacity of busy slots, including the writing block.
   - `allocated_memory_bytes()` includes the reserve of empty slots. After draining, the reserve remains available for reuse until the queue is destroyed.
4. **Dimensionation:** The queue limits the amount of blocks. To estimate the sample reserve, multiply the block capacity by the points per channel, channels present and bytes per representation maintained. Add the slot structure and the excess vector capacity. In a locked consumer test, 64 blocks of eight channels Float32 with 4,000 points per channel retained approximately 8.25 MB in the queue. With 1,024 blocks, the reserve reached 132.07 MB. These values describe the measured scenario. See [the evidence of consolidation](../goal/consolidation-evidence.md).

   Since 29/11/2026 the queue returns to the 0 slot whenever it empties. Thus, only the slots used by the larger session accumulation grow, and the ability stops determining the retained memory. In the Raspberry Pi 4, with the eight-channel Float32 simulator (about 33 KB per block) and rotation with each 10 s synchronised, the peak RSS was 30 MB with 4,096 blocks (before, 321 MB) and 40 MB with 1.024 (before, 134 MB). The pattern has passed from 64 to 1,024 blocks. With 64, the two long physical captures recorded stopped by full queue: 5 h 25 min in WSL2 and 42 min in Pi, where a `fflush` took 1.59 s while another process wrote in the same volume. In eight-channel Roll (44 blocos/s in Pi), 1,024 blocks cover about 23 s of stopped writing; in eight-channel Triggered (28 blocos/s), about 36 s. The worst case remains capacity × block size, reached only if the disk stops all this time.

### 4.1 RAM ceiling, time capacity and fsync out of writing thread (01/12/2026)

The block capacity gives very different clearances according to the mode: with 1,024 blocks were ~34 s in 8 channels (30 blocos/s), but only ~11 s in 1 channel Roll (93 blocos/s), precisely the way that almost does not use memory. Therefore the limit has come to be measured in bytes:

- **RAM web of the queue**(`RecordingQueue::set_memory_budget`, CLI `--queue-memory-bytes N`).When reaching the ceiling, the overflow policy applies, as in a full queue. By default `librescope_acqd` uses 5% `MemAvailable` at the opening, between 16 MiB and 512 MiB (~350 MiB in Pi 4 with free 7 GiB; ~30 MiB in Pi 3B+).`0` shuts off the ceiling. A block always enters an empty queue, even if it alone passes from the ceiling.
- **Standard 4.096 capacity blocks**(before 1.024).With the ceiling in bytes, the block count is no longer the memory limit and will set the time off in many small block modes (Roll 1ch: ~44 s).The empty slot vector costs ~4 MB.
- **Memory return after peaks.**When the queue empties and the reserve goes from 1⁄4 of the ceiling (16 MiB without a roof), slots beyond the first 64 release their vectors. Without this, a single stall left the memory of the peak retained until the end of the session.
- **New counters:**`memory_rejections` (overflows caused by the ceiling),`trimmed_bytes` and `memory_budget_bytes`, displayed in the status line.
- **Fsync of the rotation in the background.**With `--sync-on-close`, the rotation was fsync of the closed segment and checkpoint of the manifesto in the writing thread, holding the mutex. Now the `RotatingCaptureWriter` only closes the segment (`fflush`) and delivers to a thread of its own, in order: fsync of the segment → manifesto → fsync of the manifesto → publication → fsync of the directory. A published manifesto continues to list only synchronised segments. Faults appear in the next `write_batch`/`flush` and in the `close()`, which awaits pending syncs. `RotationPolicy::background_sync = false` returns to previous behavior. The status line shows `Sync segmento max ns`.
- **Unit `librescope-record@`:** goes on to use `--queue-policy drop` (an overflow in a session without operator turns marked gap, not the end of the recording) and `OOMScoreAdjust=-500` (with the RAM of the limited queue, the recorder is the last process that the OOM killer must choose).

Measurement in Pi 4 (simulator, 4 channels Float32, ~3.2 MB/s, rotation every 10 s with `--sync-on-close`, 75 s, another process recording 256 MB with fsync in loop on the same pendrive): see [`lsrec-compression-realtime-policy.md`](../benchmarks/lsrec-compression-realtime-policy.md#9-production-spin-fsync-out-of-write-thread).

---

## 5. Emergency Abort (`emergency_abort`)

For forced session closure situations (user-cancellation, USB connection loss or irrecoverable hardware error):

- Method: `queue.emergency_abort(std::optional<core::DeviceError> error)`
- It marks abortion under the mutex and wakes producers and consumers. The producer who waits for capacity receives rejection.
- Abortion waits for writing or flushing already running and then discards the remaining blocks. A script that has already returned success is out of the count of abandoned ones. Return time depends on the operation of E/S in progress.

---

## 6. CLI and Local Service Telemetry

### 6.1 Command Line Option in `librescope_acqd`
```bash
librescope_acqd --device usb --output sessao.lsrec --queue-policy <stop|drop|block>
```
- `--queue-policy stop`: Interrupt recording with error in case of full queue (default).
- `--queue-policy drop`: Discard surplus blocks by registering `Flag_GapDetected`.
- `--queue-policy block`: Blocks the producer waiting to queue (standard timeout of 1000 ms).
- `--queue-memory-bytes N`: Ceiling of RAM row (0 = No ceiling; standard 5% da RAM available, between 16 MiB e 512 MiB).

### 6.2 Telemetry in Local Service (RPC `recording.report`)
The `RecordingReport` of the binary RPC brings, among others, the fields:
- `preview_dropped_frames`: Accumulated counting of screen frames discarded by Preview due to UI overload.
- `in_flight_bytes`: Bytes of data currently retained in the queue of recording in transit to the disk.
- `queue_capacity`: Total queue block capacity in session.
- `retained_queue_bytes`: Reserve accounted for at the last reading of the active queue.
- `last_retained_queue_bytes`: Last session measurement after releasing the queue.
- `overflow_policy`: Active policy (`"stop"`, `"drop"` or `"block"`).

---

## 7. Test Coverage

The criteria are validated by the Google Test `RecordingQueueControlTest` suite (`tests/recording/recording_queue_control_test.cpp`, `librescope_tests` executable, registered in the CTest via `gtest_discover_tests` as `core.RecordingQueueControlTest.*`):

| Test Case | Validation |
|---|---|
| `PolicyStopOnOverflow` | Slow Sink with StopOnOverflow rejects the excess block, defines `BufferOverflow` and drains the valid blocks. |
| `PolicyDropAndRecordGapWithCaptureFile` | Slow Sink with DropAndRecordGap generates `.lsrec` with `Flag_GapDetected` checked by `CaptureReader`. |
| `PolicyBlockProducer` / `PolicyBlockProducerTimeout` | Backpressure sem perda; timeout dispara `BufferOverflow`. |
| `EmergencyAbortDeterministicTime` / `EmergencyAbortWakesBlockedProducer` / `SinkFailureWakesBlockedProducer` | Abortion and writing failure wake up the producer and preserve the error. |
| `MemoryAndInFlightAccounting` / `LargeCapacityRetainsOnlyPeakBacklog` | Byte accounting; only peak slots grow. |
| `MemoryBudgetCapsBacklogAndReleasesItAfterDrain` | RAM ceiling refuses with free slots; block larger than the ceiling goes in empty queue; memory returned after draining. |
| `RepeatedBudgetSaturationAndDrainCycles` (rod 2) | Five cycles of byte saturation and drainage: no memory turnstile, each cycle marks exactly one gap, `rejected == memory_rejections == gaps_detected`. |
| `FinishDuringBacklogDrainsAcceptedBlocks` (rod 2) | Stop with 200 pending blocks records everyone, in order, without abandons. |
| `BlockProducerWaitsOnMemoryBudget` (rod 2) | In `block`, the byte ceiling also applies backpressure, without refusal. |
| `PendingProbeKeepsFlushingWhileSinkHoldsData` | Periodic flush continues without new writings while the sink stores data. |
| `Raw16PreservationInQueue` / `PreviewDecouplingUnderHeavyLoad` | Raw16 preserved; UI slow does not cause loss in recording. |

### 7.1 Round remarks 2 (02/12/2026, Pi 4)

- **Telemetry in service:**`RecordingReport` does not bring `memory_rejections`, `trimmed_bytes` or `memory_budget_bytes`; the `--serve` path always uses the automatic roof (no option in RPC).`rejected_blocks` includes memory refusals. It has not been changed because the codec of RPC is positional and a new field would break customers of another version.
- **Fixed cost:** with 4.096 empty slots the queue retains ~3.9 MiB (~990 B per slot) before any backlog.
- **Closing = drainage:** the stop saves all the accepted backlog. With rotation to each block and other process recording 256 MB with fsync on the same pendrive, a segment creation led 2.4 s, the queue waiting reached 9.2 s and the closure went from 3.0 s to 11.2 s, without loss. Dimensione `TimeoutStopSec` by the drainage time and synchronization, not by the duration of the block.
