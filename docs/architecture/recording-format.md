# LSREC Recording and Validation

The daemon saves blocks per channel. `--storage volts` stores IEEE 754 values of 32 bits and `--storage raw` saves the original ADC USB counts in little-endian words of 16 bits, from 0 to 4095. The raw value can be converted again with another calibration. The simulator provides voltages in volts.

### Opening while hardware is waiting for a trigger

The deadline for `--duration` starts after the acquisition starts. Daemon limits the wait between status updates to the remaining time. Total runtime includes also opening the device, stopping acquisition, draining the queue, and, with `--verify`, reloading the file. In VM Windows, three simulated sessions of 50 ms with verification took 547–582 ms before the setting and 91–123 ms later. A USB capture of CH1 with requested duration of 250 ms recorded 16,000 raw samples in four blocks, all checked.

When reaching `--samples`, the callback signals the control thread after delivering the last block to the queue. Thread can then stop the device and drain the recording. In three simulated sessions of one sample per channel, including verification, the total time dropped from 554–573 ms to 44–56 ms to VM Windows. On Hantek, the 4.000 and 4.001 crude samples of CH1 produced respectively one and two blocks, with the exact counts and all valid CRCs.

CLI creates the output file exclusively, including when using the default name `capture.lsrec`. When two sessions choose the same path, only the one that creates it can save it. To replace an existing recording with CLI, inform `--overwrite`. The IPC service creates a new name for each session.

The writer sends the header of 64 bytes to the operating system before informing that the file is open. Thus, a reader can validate the configuration and the CRC header while the first sample is still pending. The operation occurs once per file. Physical persistence in case of power loss depends on the file system and the storage device.

In Windows, we left Hantek waiting for normal triggering in CH2 for two seconds. Before the change, the file remained with zero bytes in the 41 observations made during the session. In the repetition, an independent reader checked the 64 bytes, the CH2 mask and the CRC in the 41 observations. Both sessions ended with error due to absence of samples. The CH1 control capture produced three valid blocks. Records in `.work/start-header-20261123-084040/`.

### Data sent to the queue in acquisition USB

In the USB recording in volts, the queue receives channel voltages and the words ADC end of the incomplete scan. Full scan counts serve to convert backend. In a five-channel physical session, the queue avoided copying 6,660 bytes of counts already converted per block (666 points × 5 channels × 2 bytes). The 454,440 bytes file passed the 34 bytes check, including four ADC words in each one. In the 32 sequence, 512 points of CH1 sent to the interface and the extremes of 666 points coincided with the tensions of the same block in the file within 10 μV. Data in `.work/volts-only-20261123-101406/`.

In the daemon CLI, `--device usb --storage raw` delivers only the ADC vectors to the recording queue. With eight channels and 500 points per channel, this avoids creating 16,000 bytes of floats per batch and copying them into the queue. The IPC service saves the volt representation used by `latest` and `measurements`, including during raw recordings.

In six alternate Triggered physical sessions on Windows, the two versions recorded and verified 96,000 samples in 24 blocks per session. Total times were between 1,79 and 1.95 s before the change and between 1,78 and 1.81 s after. The time of CPU ranged from 359 to 469 ms before and from 234 to 516 ms after. Dispersion prevents a reduction of CPU to this measurement. In a separate IPC session, the previous returned 512 CH1 points between −0,80 and 1.41 V nominal and the raw file passed the verification with 49 blocks. Local data on `.work/raw-only-20261123-012427/`.

## Compatibilidade

### Failure and replay inspection

`librescope_acqd --scan-gaps sessao.lsrec` runs the recording in recovery mode. Each line JSON `gap` informs the reason, the offsets in bytes (inclusive start and exclusive end), the expected sequence and the resumption. The `previous_block_time_s` and `resumed_block_time_s` fields are host timestamps in the neighboring valid blocks. The `previous_block_time_ns` and `resumed_block_time_ns` fields preserve the original integer in a decimal string, allowing the interval between unrounded deliveries to be calculated. An unknown limit appears as `null`. An absent sequence may have equal offsets, as no byte from the lost window has been recorded. The last record contains the count of regions with loss and legible blocks.

A block marked with acquisition error is omitted from playback. After layout error or CRC, the reader looks for the next block signature and validates dimensions, mask, ADC domain, and CRC before returning data. An incomplete tail appears as a gap without restarting. The inspection returns zero when completing the map, including loss. To require integrity of the entire file, use `--verify-file`. Both commands open the capture for reading.

In the Qt Quick interface, select **Replay** and open a LSREC. The first window is displayed in pause. **Single** advances a readable window and **Start** advances periodically. The display draws each window separately and shows the last gap found with the sequences and position in the file. Reading, searching for the next block and calculating the measurements occur outside the interface thread. In the old ADC files without a registered track, the display identifies the assumed nominal scale of ±20 V.

To view a capture without opening the device, run `librescope_acqd --inspect-file sessao.lsrec`. The command reads the 64 bytes of the header, validates its structure and CRC and displays JSON. It also works while the file waits for the first block. To check samples, sequence and CRCs of all blocks, use `--verify-file`.

In a USB recording, `sample_rate_hz` brings the recorded aggregate rate and `channel_rate_hz` brings the nominal rate per channel when available. `channel_ranges` associates the physical channel numbers to the registered tracks. `null` indicates missing metadata. Timestamp in nanoseconds and the first sequence use decimal strings, preserving integers of 64 bits in JSON clients. The `storage` field informs the effective representation of blocks, including in the V1 files that marked a payload in volts as raw.

In CLI USB, use for example `--channel-mask 129 --range 1=2.5V --range 8=20V` to select CH1 and CH8 with different tracks. Each active channel accepts `400mV`, `2.5V` or `20V`; The default is ±20 V. In the V2 header, the 4 value bit in the 35 bytes indicates that 52 bytes to 59 contain A2 codes from CH1 to CH8. The 1, 2 and 3 codes correspond to ±400 mV, ±2.5 V and ±20 V, respectively. Inactive channels get zero. Absence of bit indicates unknown track in file. The header CRC includes the eight codes.

In VM Windows with reference in CH1, CLI recorded three raw blocks per track holding CH8 in ±20 V. The nine blocks passed the verification. The difference between the 90 and 10 percentiles of CH1 was 2.198–2.199, 1.686–1.687 and 197 counts, respectively. These values check the response for the track exchange. The last session restored CH1 to ±20 V. Recordings and independent reader in `.work/cli-range-20261123-102916/`.

| Campo | V1 | V2 |
| --- | --- | --- |
| Signature of eight bytes | `LSREC01\0` | `LSREC02\0` |
| 8 offset version | 1 | 2 |
| Taxa no offset 24 | Aggregated rate configured | Aggregated rate configured |
| Rate per channel | Absent | `double` in 36 offset if byte 0 bit 35 is active |
| Payload | 32 floats bits produced by the V1 recorder, including when marked as raw | Floats or 16 bit counts according to byte 33 |
| Initial sequence | Absent | 64 bits in 44 offset if byte 1 bit 35 is active |

The current player opens V1 captures of the project. The V1 file does not identify the backend that produced the capture, and its aggregate rate field does not allow the safe reconstruction of the sample range between a USB channel. For V2, the daemon records the channel rate declared by the simulator and the calculated for USB Triggered mode. The USB Roll timing still requires specific validation.

The 64 bytes header ends with the CRC32 IEEE of the first 60 bytes. Each block has a 36 bytes header followed by contiguous samples of each active channel in ascending order. When the USB transfer ends in a partial scan, the 30 byte of the V2 block header records how many ADC words came after the last complete line. Byte 31 records the physical width of this scan. Words are preserved in order of arrival as integers of 16 bits, after channel vectors, including in volt files. Telemetry counts these words separately from the samples per channel. In the blocks without partial scanning, the two bytes are worth zero. In V1 and V2, the CRC32 of the block covers the entire payload. Before copying the samples, the reader checks the mask, dimensions and length calculated in 64 bits. Each block accepts up to 50 MiB payload. The project compiles serialization for little-endian hosts with `float` and `double` IEEE 754.

## LSREC V3

The new recordings use the `LSREC03\0` signature and the 3 version in the 8 offset. File, block and trailer layouts maintain the dimensions of the V2. Track metadata, channel rate and initial sequence remain in the same positions. The reader chooses the CRC rule by the signature and version pair.

In the V3 block, the CRC32 IEEE is calculated on the 0 bytes to the 31 of the little-endian header, immediately followed by the payload, including the ADC words of the partial scan when present. CRC stored in the 32 bytes the 35 is out of the calculation. The CRC of the file header and the trailer keep its coverage. Captures V1/V2 remain readable and retain the original coverage of the CRC. When recovering a legacy capture for a new file, the writer produces V3. CRC32

## Integrity of the sitting

In case of error, the daemon informs how many complete blocks were covered by the last successful flush, how many the stream accepted and how many the queue discarded. The `blocks` field of the IPC status uses the flush-confirmed count. This count is a lower limit for the blocks sent to the operating system. Recovery of a file requires validating its contents.

In 23/11/2026, closing a Windows pipe after receiving only the header produced zero confirmed blocks, four accepted by the stream and E/S. error In three subsequent interruptions, the daemon confirmed 35, 36 and 34 blocks. In each case, an independent reader counted exactly this number of complete blocks with valid sequence and CRC. The stream had accepted four additional blocks in each run. Scripts in `.work/flush-error-20261123-090244/`.

Purchasing delivers copies of batches to a queue limited to eight positions reused by the recorder. The consumer writes on disk outside the mutex of the queue. If the queue fills, the session counts the refused batch, interrupts the acquisition and drains the accepted batches. If the disk fails, the number of discards includes the written batch and accepted batches that have been pending. A failure to download or close the file also results in daemon error.

`--verify` validates one block at a time, checks CRC, sequence, loss flags and total blocks against session telemetry. `CaptureReader::read_all_batches()` recovers the valid prefix from a truncated file and provides `is_truncated()` to the caller. Exact removal of complete blocks at the end of an isolated file can only be confirmed if the expected count is known. Block timetamp represents the clock of the host during recording, while channel rate describes the interval between samples.

The daemon starts the numbering at zero and records that value in the header. The verifier compares the first block with the declared sequence, including if an entire block has been removed and all the remaining CRCs remain valid. For old files without this field, the continuity check starts in the first available block.

When there are acquisition flags, `--verify-file` informs the first marked sequence and how many blocks indicate overrun, truncation and hardware error. A block can enter in more than one count. The totals cover blocks whose structure and payload have passed through validation until the first reading failure. The truncation flag records a condition declared in the block. The incomplete file end error is detected during reading. Sequence discontinuities appear in one own count. The verifier returns 1 even if all payloads have correct CRC and the only failure is an acquisition flag.

To examine an existing recording, including after a disconnect, run `librescope_acqd --verify-file sessao.lsrec`. The command opens the file only for reading, validates one block at a time and informs how many blocks have passed the verification. Structure errors, CRC or sequence result in 1 output code. If there is only one valid header, CLI informs that the file contains zero sample blocks and returns 1. The header alone can result from both a session without firing and removal of all blocks. To require the acquisition log count, use `librescope_acqd --verify-file sessao.lsrec --expect-blocks N`. A divergence returns 1 and informs both counts. In the physical scan trial of 120 s, the original file passed with the 4,171 blocks registered in the log. A copy without the last entire block passed structural verification with 4,170 blocks and returned error when requiring 4.171. The log count covers the engraved blocks; losses prior to writing should be consulted in acquisition diagnoses. In the Scan test interrupted after 122 blocks, the 122 blocks present passed and the SHA-256 remained equal after reading.

After a structural, read or CRC error in one block, `verify_remaining()` reports the first failure observed in this file opening. This is also true when the sample reading detected the error, and when the application moved the reader to another C++ object. Repeating the check preserves the block count until the failure. A new opening starts an independent validation. Recovery of the valid prefix from a broken file remains available in `read_all_batches()`, with the indication of truncation in `is_truncated()`.

## Cost of streaming check

The verifier reads maximum 64 KiB payload at a time and accumulates the CRC until the end of the block. In VM Windows x64, three plays of `--verify-file` on a synthetic block of 48 MiB had median of 53.23 MiB of resident memory peak before the change and 5.40 MiB after (PeakWorkingSetSize of the process). Median execution times were 125 and 116 ms. The trial compares the same local file and includes the process startup. Cutting the last byte produced incomplete block error; change this byte while maintaining the length produced CRC error. The reader also confirmed the expected counts of two previous USB recordings, 96 blocks Roll and 108 Scan. `.work/stream-crc-20261123-084402/` measurement file and script.

The reader verifies CRC and 12 bit domain directly in the reused payload buffer. Only playback that requests a batch creates the vectors per channel. The verifier and replay apply the same tests to the raw ADC words and to the final words of a partial scan in volt files.

### Grouping of Writings on Windows

In 23/11/2026, the virtual disk reported logical and physical sectors of 512 bytes and NTFS informed 4,096 bytes allocation units. A microbenchmark MinGW repeated the blocks of two physical files until writing approximately 16 MiB per run. Played the standard of the writer with initial flush of the file header, two calls to `ofstream::write` per block (head and payload) and final closing. You only varied the buffer requested from libstdc++ with `pubsetbuf` before opening. The table shows the medians of five executions per condition in interspersed order. The rereading confirmed the SHA-256 expected in all.

| Buffer | Process Writing Operations, Scan | Scan Time | Operations, Triggered | Tempo Triggered |
| --- | ---: | ---: | ---: | ---: |
| Default | 7.268 | 42.57 ms | 4.177 | 25.49 ms |
| 4 KiB | 7.268 | 45.09 ms | 4.177 | 26.47 ms |
| 64 KiB | 510 | 11.59 ms | 465 | 8.22 ms |
| 256 KiB | 128 | 9.76 ms | 128 | 5.82 ms |

`GetProcessIoCounters` counts process operations. Time includes opening and closing with Windows cache. The test isolates the sending of bytes to the file and dispenses padding between blocks. In actual acquisition, the interval between blocks also determines how long data can stay in the buffer and how long it takes to detect a write error. The choice of the default depends on a daemon test measuring these delays along with the cost of CPU. Source, referenced entries and results in `.work/write-buffer-20261123-085554/`.

In Windows x64 with MinGW Release, we compare the executable of `42f16b4` and the reader with this change, using the same local files and the expected block count. Each binary made a warmup reading and five measurements per file, alternating the order. The numbers are median of the process time observed by the caller and peak work set recorded by Windows.

| Synthetic capture in volts | Previous Time | Current Time | Pico anterior | Pico atual |
| --- | ---: | ---: | ---: | ---: |
| 244,041,260 bytes, 3,811 blocks | 509 ms | 490 ms | 5.52 MiB | 5.41 MiB |
| A block with payload of 40 MiB | 105 ms | 98 ms | 85.22 MiB | 45.24 MiB |

Memory gain depends on the largest block of the file. The test measures reading with heated cache in VM and includes process startup. Script and reference executable in `.work/verify-study-20261123-012202/`.

## Benchmark do gravador

`recording_cpu_seconds` sums up the time of CPU of all process threads between the start of the acquisition and the end of the closing of the recorder. It includes the simulator, queue and writer, in addition to the drainage. The verification readout occurs after the measurement. After validating the block count and the CRCs, the benchmark publishes `recording_cpu_us_per_block`, the same difference divided by the number of blocks checked and converted into microseconds. `cpu_seconds` also includes the process startup. In Windows, the granularity of the CPU counters can greatly affect short runs.

In Windows, `process_write_operations` and `process_write_bytes` measure the variation of the process counters between the opening and closing of the file, before printing the report or checking the CRCs. In 5,014 s in VM, the simulator produced 158 blocks and Windows counted 159 written and 10,117,752 bytes, exactly the final file size. 158 blocks passed the verification, with zero gaps, overruns and discards. These counters measure logical process operations. The division into physical disk requests depends on the cache, file system and host storage.

`cmake --build build --target benchmark_recording` compiles the load test. To execute it, pass the duration in seconds and a new output path, for example `benchmark_recording 120 sessao.lsrec`. By default, the benchmark uses four synthetic channels with 200 kSa/s configured by channel and Triggered 4,000 blocks samples per channel. Pass the number of channels (1–8) and the mode (triggered, roll or scan) after the file. For example, `benchmark_recording 120 sessao.lsrec 8 roll` uses eight channels in Roll. The report separately informs the configured rate and the rate delivered per channel. At the end it reloads the entire file and checks the CRCs and block count.

The executable measures the time from the acquisition callback entry to the writing return of each block, including waiting in the queue and copying of the data. The P95 and P99 percentiles use the values observed per block. The writing goes through the operating system buffers. CPU, resident memory peak and throughput are measured before the final check. Throughput includes the drainage and closing of the recording.

In VM Windows x86-64 (MinGW-w64 GCC 13.1, `-O2` optimization), a synthetic execution of 120,043 s produced 3,811 blocks and 60,976,000 samples in 244,041,260 bytes. The rereading validated the 3,811 blocks. The rate observed was 1,939 MiB/s, with zero gaps, overruns and discards. The P95 was 0.343 ms and the P99 was 0.440 ms. The process used 1,641 s of CPU and reached 5,033,984 bytes residents. The observed cadence includes the timer and the simulator schedule in this VM. The measurements apply to the synthetic backend with the described load.
### Visibility of blocks in slow Scan on Windows

A second essay played a physical scan recording of 144 blocks, using the intervals between the timestamps of the file. The producer opened a new file, sent the initial header and wrote each block in two parts. Another process consulted the file size for each 5 ms and recorded the instant when the end of each block was visible. Each policy was repeated three times, in varying order. The final files coincided byte to byte with the input. In separate plays, a named pipe player closed the 500 ms connection after reading the header, and the producer measured when the C++ stream indicated failure.

| Buffer and politics | Writing operations | P95 until the block is visible | Failed detected after closing pipe |
| --- | ---: | ---: | ---: |
| Default, flush on close | 8 | 1.362 ms | 271 ms |
| 64 KiB, flush ao fechar | 2 | 4.013 ms | 3.687 ms |
| 64 KiB, flush after 250 ms | 17 | 252 ms | 21 ms |
| 64 KiB, flush after 1.000 ms | 6 | 957 ms | 521 ms |

Values are median by condition. The test checked the time after each block received. With the flow stopped, this strategy can delay the publication of the last block until closing. The error delay also depends on the moment of disconnection within the flush interval. The query size measures visibility in Windows without measuring persistence after lack of power. The candidate for test in daemon is 64 KiB with flush over time, including the case of a shot that ceases to arrive. Sources and results in `.work/paced-buffer-20261123-085730/`.

The recorder requests a 64 KiB buffer with `setvbuf`. In the VM measured, this capacity corresponds to 128 logical sectors or 16 allocation units NTFS. The LSREC format preserves the size of each block without padding. The daemon requests flush 250 ms after the first pending block, including when the buffer is partially full. The recorder thread uses the same time frame if other blocks arrive. It also wakes up within the timeframe if the acquisition stops delivering blocks. After the flush waits data or closes. A flush error arrives at the service by the queue error state. The initial header remains visible before arming the instrument.

In three six-second physical acquisitions Scan on VM Windows, the service recorded 144, 153 and 154 blocks in eight channels. The independent rereading confirmed the count, sequence and CRCs of each file. A process that consulted the size of each 10 ms measured P95 of 269, 266 and 266 ms between the timestamp of the block and the observation of its last byte. The maximums were 284, 273 and 274 ms. The daemon CPU during the full session was 7.10%, 0.73% and 0.98% of a core. Dispersion and absence of an interspersed control prevent attributing a variation of CPU to the new buffer. Data and observer in `.work/flush-live-20261123-090043/`.

### Interruption at end of acquisition

The V2 writer can apply the eight bytes `4c 53 47 41 50 30 31 00` after the final sample block when USB acquisition ends during an interruption. This marker uses no sample sequence or timestamp. Its position identifies the first missing sequence after the last checked block. The number of missing samples and the duration remains unknown. Readers recognize the exact bytes only at a block bondary and at EOF. An older reader reports extra data after the valid prefix. Strict verification reports a sequence gap. Recovering issues a single region with no summarized sequence.

### Replay memory with an exaggerated length

Before growing its sample buffer beyond 64 KiB, the reader checks how much data remains in the open file. A stated payload that extends past EOF triggers the usual search for the next independently valid block. Replaying blocks that fit the current buffer requirements in additional seeks.

A 12,212-byte simulated V2 recording contained four blocks. The second header was edited to declare a structurally plausible 50 MiB payload. Across three Windows runs per build, peak process working set fell from 53.7 MiB to 3.7–3.9 MiB. Both builds recovered sequences 0, 2 and 3 and reported one gap. The regression test also checks all 20,000 float samples of a valid block following the damaged header. Local benchmark inputs and executables are in `.work/replay-length-20261123-115509/`.

During recovering replay, blocks marked with an overrun, truncation or hardware error are verified in 64 KiB chunks. A Windows benchmark used four single-channel float blocks, with the two middle blocks carrying 4 MiB each and marketed as failed. Across three runs per build, the process peak working set decreased from 11.58 MiB to 3.68–3.88 MiB. All runs identified one missing region, retained sequence 0 and resumed at sequence 3. The fixture and binaries are in `.work/replay-flagged-blocks/`.

### Comparing waveforms across a gap

In the Qt Quick LSREC viewer, step to a gap with Single. **Before the gap** shows the last value waveform and its measurements. **After the gap** returns to the summarized block. At a terminal gap the return control reads **End of capture** and the trace area is empty. Single from the preceding block also returns to the far side of the gap. The viewer remains one extra block while looking for this bondary and releases it on the next read or file change.

Windows integration tests compare channel samples and RMS across an interior gap and verify the terminal display. Compact-layout Qt Quick tests send touch events to the boundary control in both directions with Direct3D 11 and software rendering.

### Host time of queued blocks

The daemon stamps a new block with Unix wall time when it takes it into the recording issue. Disk scheduling and flush latency therefore do not move the block timestamps reported by gap inspection. These times describe delivery on the host. ADC sample spacing still comes from the per-channel rate. Wall-clock adjustments can affect comparisons between blocks.

Older daemon recordings stamped blocks during disk writing. Both use the existing nanosecund field. A reader preserves its exact interpreter value, including on resubmission or prefix recording. A direct writer without a supplied host timestamp uses the wall clock at write time. An automated test holders the disk worker for 30 ms after submission and checks that the recordd timestamp lines within the submission interval.

LSREC stores the nominal rate and the host block stamp separately. New writers use bits 4–6 of the CRC-protected block flags in versions 3–5 for clock provenance. Values 1–4 mean hardware clock, host monotonic, inferred, and unknown, respectively. Code zero identifies missing provenance and is interpreted as inferred for older files. The low four loss and error bits keep their original meaning, and the block layout is unchanged.

A timestamp offset derived from the rate is an estimate relative to the host stamp. A single replay block cars its original sample clock classification when present, and a multi-block read does not assert a uniform clock. Constant flags are represented as one attribute run in the replay index.

For a selection containing blocks with explicitly unknown sample timing, use CSV with `--time-ref sample` to export all values. With `--time-ref absolute`, the host stamp is available at the first sample of each such block. Other timestamps in that block are left blank. Relative CSV, legacy TSV and AMR exports require known sample timing.

Absolute CSV preserves the record host-time estimates, including backward steps. Each step appears as a `# HostTimeRegressionAtSampleIndex` comment before the affected row. The index identifies the sample in the capture, including when exporting a selection. The `Gap` column identifies recorded discounts separately. In USB Roll and Scan, timestamp estimates from successive blocks can overlap while their sample sequences remain consecutive. Use `--time-ref sample` for a monotonic Axis in acquisition order.

Replay by block or overview remains available when a session contains unknown sample timing. The session's elapsed-time seek and duration are unavailable because the unknown interval also affects elapsed times after it. The GUI exports these captures with a `SampleIndex` column.

The LSREC play control advances the displayed block on a 100 ms UI timer when reading keeps up. This playback cadence is independent of the rate and timestamps in the file.

In an execution of 20,036 s with the `82ee0ae` code, MinGW-w64 GCC 16.2 in Release, the synthetic benchmark checked 639 blocks and recorded 1,948 MiB/s. The P99 of the callback to return of the writing was 0.322 ms, the P99 of submission was 22,6 μs and the queue reached 1/8. The process used 0.531 s of CPU and had resident peak of 4,980,736 bytes. Telemetry reported zero gaps, overruns and discards. The load of synthetic floats is distinct from the physical capture in crude ADC. The execution shows the ability of the recorder in the VM against the 0.144 MiB/s fence delivered by the Triggered physical acquisition profiled separately. Local file in `.work/standalone-service/recording-a6cf44ff725547768d56566aae1121c3.lsrec`.

A Windows probe in `bac1fa3` injected a failure in the `fwrite` of the first payload and kept the stream error indicator active. The original call, a new attempt to write the block and closing returned `IoError`. The next attempt made zero additional calls to `fwrite`, and no block entered the successful telemetry. The rereading identified the incomplete payload between the 64 and 100 offsets. Source and resulting file in `.work/writer-sticky-a84022aca46b42a0964e319e7196c21f/`.


The index and random reading use the same decoder as the sequential reading. The index rejects structural error, invalid CRC or trailer and preserves the validated prefix ending in the USB `LSGAP01` marker. In this case, the CSV records the logical border on `TerminalGapAtSampleIndex`. When there is a completion trailer, the index also compares the block and sample counts and rejects content after the trailer. The absence of trailer alone is compatible with legacy files and interrupted recordings. CRC block v1/v2 continues to cover only payload.


Recovery saves to a temporary sister area of the destination. It publishes the result after closing the recording and when there are recovered blocks. Publication requires a new path, including if another process creates the destination during recovery. Reading and writing failures and blockless recoveries leave the final destination missing. Windows uses unreplaced drive and POSIX platforms use physical link in the destination file system.

If the process is closed by force during the recording, the temporary area can remain next to the destination. Files in this area belong to the aborted attempt. A new recovery uses another temporary area and can publish in the original destination if the path is still free.

When the recording queue refuses the last blocks and does not receive a later accepted block, the recorder tries to persist the same gap terminal marker used for acquisition losses. CLI distinguishes terminal loss from queue in diagnosis and informs the totals of rejected and abandoned blocks. The marker indicates the absence of data at the end of the file; it does not encode the source of the loss. If destination itself fails, the session also reports write error.

The new recordings of CLI and daemon include standard verifiable trailer when the session closes with data and without fail. CLI accepts `--no-trailer` when it is necessary to produce a stream without a trailer. Acquisition or queue failures leave capture without completion trailer, and a terminal gap continues to use the loss marker.

To compare the closing policy, add "--sync-on-close" after the mode. The benchmark informs the queue drainage time and closing time separately. The two variants record and check the completion trailer.

In Linux rotational writing, `--sync-on-close` synchronizes the closed segment and the data from the temporary manifest, publishes the manifest and syncs the destination directory. If directory synchronization fails, the operation returns E/S. error The manifest may already be visible in this case.

When writing a single LSREC to Linux with `--sync-on-close`, the daemon syncs the file and then the directory containing its input. A failure in the second synchronization returns E/S error even though LSREC can still be read.

In a built Linux without sanitizers, set `LIBRESCOPE_STRACE` with the path of the stroke before running `TestRecordingIoFailure` to test the error injection in the fsync of the directory. The test covers simple and rotating recording.
## LSREC v6 and multipoint curves

The writer selects `LSREC06\0` for Raw16 with an active multipoint curve. The fixed 64 bytes header and the 196 bytes of the affine transformation are followed by the curve block. This block contains eight 76 bytes records, in order of physical channel. Each record contains nine `(delta_adc, volts)` pairs in Float32 and a UInt32 count of points in use. All fields use little-endian. A zero count means a scale in order for the channel. After the records comes a CRC32Uint32 over the 608 bytes. The session identity extension, when present, comes after the CRC32.

The reader applies the curve to the sample centered on the registered zero, and then applies tip, physical offset, and inversion. Replay, indexed and export priors use the same transformation of live data. Similar captures continue in previous formats. Each segment v6 contains all the coefficients necessary for autonomous reading.
