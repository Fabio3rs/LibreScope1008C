# Semantic Review of Numeric Constants

## Initial Inventory

The first round and the directed collection with LLVM 23.1.3 recorded 5.794
unique diagnoses of numerical literals. The directed collection covered 135
Windows translation units and registered 27.945 warnings, of which 22.151
were repeaters in headers. The aliases count once per occurrence. The
`before.log` and `before-unique.tsv` files are in `.work/tidy/numeric/`,
generated with the runner and the summarizer of the
[infraestrutura validada](clang-tidy-windows.md).

| Place of occurrence | Initial unique diagnostics |
| --- | ---: |
| `include/` | 470 |
| `src/` | 628 |
| `qml/` | 87 |
| `ui/` | 85 |
| `tools/` | 115 |
| `benchmarks/` | 310 |
| `tests/` | 4.099 |
| Total | 5.794 |

## Balance sheet after changes

| Metric | Inicial | Current measurement |
| --- | ---: | ---: |
| Windows Translation Units | 135 | 135 |
| Parse errors | 0 | 0 |
| Emissions | 27.945 | 9.670 |
| Repeated emissions in headers | 22.151 | 6.893 |
| Unique diagnostics | 5.794 | 2.777 |

The balance sheet uses the same 135 units and the same diagnostic filter, with
duplicated aliases and warnings. The two checks pointed out the same 2.777 unique
occurrences in the final collection. The `after-final-semantic-review.log` log, the
`after-final-semantic-review-unique.tsv` list, the `by-file.tsv` comparison and the
inventory by line `after-final-semantic-review-context.tsv` are in
`.work/tidy/numeric/`. The previous checkpoint had 2.789 occurrences, 12 plus in the
writing tests, local history and locale. The new unit
`src/service/usb_calibration.cpp` is outside the 135 units of the original
inventory.

| Responsible component | Inicial | Current measurement |
| --- | ---: | ---: |
| USB, calibration and generator | 359 | 73 |
| LSREC and recording | 135 | 30 |
| RPC and serialization | 24 | 2 |
| Acquisition and timing | 94 | 17 |
| Queues and memory | 5 | 0 |
| Compression and recovery | 315 | 84 |
| DSP and automotive analysis | 171 | 21 |
| Rendering and interface | 329 | 44 |
| Benchmarks off compression | 206 | 9 |
| Testes e fixtures | 3.937 | 2.472 |
| Other formats and utilities | 219 | 25 |
| Total | 5.794 | 2.777 |

## Protocol USB

| Contrato | Constants and Evidence |
| --- | --- |
| Pacote bulk | `USB_BULK_PACKET_BYTES` represents the 64 bytes of the instrument endpoints. The backend uses the same buffer size to receive acquisition packages, short responses and generator blocks. [Descriptor and physical capture](../reverse-engineering/usb-physical-capture-analysis.md) |
| Gerador B8 e BA | `DigitalPatternPackets::CHUNK_HEADER_BYTES` counts opcode and B8 index. The existing constant `positions_per_chunk` continues to represent the 62 payload states. `GENERATOR_READBACK_COUNT_BYTES` counts the two bytes length in BA. `GENERATOR_FIRST_REPLY_POSITIONS` represents the 62 states of the first response. Equality of the two capabilities results from fields with independent functions. [Generator format](../reverse-engineering/generator.md) |
| Poll A5 | `CAPTURE_POLL_REPLY_BYTES` represents the length of the response. `CAPTURE_READY_STATE` gives the name of the state that releases the reading of the banks. Echo checks reuse `CommandOpcode::PollCapture`. [Triggered sequence](../reverse-engineering/usb-protocol.md) |
| Temperatura E6 | `TEMPERATURE_ADC_READINGS` counts the five words of 16 bits and `TEMPERATURE_REPLY_BYTES` represents the length of 10 bytes. The conversion maintains the entire division of the sum and the coefficients of the formula. |
| Factory Calibration | `ZERO_CALIBRATION_BYTES` covers B5/B6. `AMPLITUDE_CALIBRATION_BYTES` covers F7/F8 and `AMPLITUDE_TAIL_READ_BYTES` covers FA. Decoders advance by `CALIBRATION_WORD_BYTES` in little-endian. Writing distinguishes `ZERO_WRITE_PAYLOAD_BYTES`, `AMPLITUDE_FULL_WRITE_PAYLOAD_BYTES` and `AMPLITUDE_TAIL_WRITE_PAYLOAD_BYTES`. Sequence reuses the five existing values of `CommandOpcode`. [Capture and routines of EEPROM](../reverse-engineering/evidence-log.md) |
| Acquisition | `KEEPALIVE_INTERVAL` represents the nominal range of 30 ms of F3. The 30 ms wait of the poll Roll has an independent purpose. `MAX_SCAN_WINDOW_BYTES` represents the limit of 8,000 bytes announced by C9, documented in the routine of DLL. [Keepalive, Roll e Scan](../reverse-engineering/usb-protocol.md) |

The `0x0BB0` value remains literal to facilitate comparison with the start
capture. A C9 query announced 2,992 bytes, a CA delivered 64 bytes and the
following query returned zero. The meaning of the initial payload remains
pending, as well as the watchdog expiration time on the firmware. The bytes of
the replay fixtures and the short field indexes have been preserved. [Protocol
USB](../reverse-engineering/usb-protocol.md)

The collection after the USB group registered 5.772 unique diagnoses and
27.656 warnings in the same 135 units, with zero errors. The build Qt
concluded. In CTest, 86 of 87 cases passed. `UsbReplayTest.RangeTiming`
checked 807.000 ns against the expected minimum of 3.000.000 ns. In isolated
execution, passed once and failed in the next attempt. The same assertion
already failed in the log of the previous round
`.work/tidy/round-2/ctest-qt-final-isolated.log`.

## Formato LSREC

- The four `BLOCK_TIME_*` codes name the bits of temporal quality
  entering the CRC of the block header. Zero code continues
  representing legacy files.
- `CAPTURE_SESSION_UUID_BYTES` e `CAPTURE_SESSION_UUID_TEXT_LENGTH`
  link binary size and textual size to their respective
  Consumers. `SEGMENT_*` sizes and offsets describe the extension
  v5, com 16 bytes de UUID, four index and four index CRC. O CRC
  continues covering the first 20 bytes. [Extension format](capture-rotation-and-manifest.md)
- `CRC32_TABLE_ENTRIES`, `CRC32_SLICE_BYTES`, `BITS_PER_BYTE`,
  `REFLECTED_IEEE_POLYNOMIAL` e `Crc32::INITIAL_REMAINDER` descrevem
  the IEEE table and its implementation.
  slicing-by-8, the indices of each slice and the hexadecimal masks
  They're explicit. [Block CRC Coverage](recording-format.md)
- The sizes of the layout assertions, the points of the layout statements remain literal.
  hyphen in UUID and the bytes expected in the format tests.
  doubling maintains the independent verifications of the code that
  Serializes the data.

In the same 16 recording units, the unique diagnoses have gone from 966 to
937 and 2,886 emissions to 2.476. Build Qt has completed. All 47 cases have
passed from recording, recovery and rotation selection. The LSREC integrity
selection, recording and compression has passed into 61 cases, including the
independent vector of CRC, identity encoding, and the bounds of v3 to v5
bytes. The two selections have common tests.

## RPC e transporte local

- `FRAME_PAYLOAD_SIZE_OFFSET_BYTES` identifies the u32 field in the 16 offset.
  The decoder uses the size of `frame_magic` to advance after
  signature. `WIRE_BITS_PER_BYTE` preserves the displacements of
  little-endian serialization. Sizes in `WireArithmetic` continue
  directly expressing the four widths accepted.
- `FNV1A_OFFSET_BASIS` and `FNV1A_PRIME` name 32 bits parameters
  used to calculate IDs methods and events. Results
  expected in `StableIdentifiers` and bytes of `GoldenVector`
  permanecem independentes. [Arquitetura RPC](rpc-refactoring.md)
- `DEFAULT_PREVIEW_RATE_HZ` and `MAX_PREVIEW_RATE_HZ` distinguish the value
  20 Hz start of maximum accepted 1.000 Hz. `MAX_SERVICE_NAME_BYTES`
  limits name to 64 bytes. `STATUS_RECHECK_INTERVAL` sets wait
  maximum of 100 ms of the publisher and `PEER_READ_BUFFER_BYTES` sets the buffer
  64 KiB reading buffer. The read buffer is independent of the limit of
  payload RPC. [Local service](local-service.md)

In the changed files, the selection of five units registered 17 unique
diagnoses before and 5 after. Build Qt and 16 contract tests, serialization
and service passed.

## Acquisition, timing and queues

- `AcquisitionOptions::MAX_RECORDING_FLUSH_MS` unifies validation of
  60.000 ms in CLI and RPC. The default value continues to come from
  `RecordingQueue::default_flush_interval`. `DEFAULT_DURATION_S` is
  starting value of CLI and `MAX_STATUS_INTERVAL_S` limits lines
  periodic at a range of up to 86.400 s.
- `ACQUISITION_MONITOR_INTERVAL` is waiting for 500 ms of monitoring
  Session. `PREVIEW_PUBLISH_INTERVAL` is the 100 ms window that
  limits the production of the previous and has independent function of
  `STATUS_RECHECK_INTERVAL` in the RPC publisher.
- `MAX_HISTORY_BYTES` is the roof of 512 MiB for history, shared
  by the two configuration routes. `AUTO_QUEUE_MEMORY_DIVISOR`,
  `AUTO_QUEUE_MIN_BYTES` and `AUTO_QUEUE_MAX_BYTES` form the rule of
  5% of the available memory between 16 and 512 MiB for the CLI queue.
  `AVAILABLE_MEMORY_FIELD` and `BYTES_PER_KIB` describe the field and
  conversion on platforms providing `/proc/meminfo`.
- `RETAINED_SLOTS_AFTER_BACKLOG`, `TRIM_BUDGET_DIVISOR` e
  `UNBUDGETED_TRIM_THRESHOLD_BYTES` describe the memory return.
  `DEFAULT_BLOCK_TIMEOUT` is the wait for a second in the mode of
  back pressure. [Queue Policy](queue-and-memory-budget.md)
- `SampleBatchPool` compartilha `DEFAULT_SPARE_BATCHES` e
  `DEFAULT_CHANNEL_CAPACITY_SAMPLES` between the two sites of
  startup. The 4.000 capability is the parameter default
  existing. The member that stores it is not yet consulted for
  reserve memory.

In the eight selected units, the changed files went from 44 to 20 unique
diagnoses. Build Qt and 51 acquisition tests, history, pool, queue and
service passed.

## Compression and recovery

- `ZSTD_FRAME_MAGIC`, `ZSTD_SKIPPABLE_FIRST_MAGIC` e
  `ZSTD_SKIPPABLE_LAST_MAGIC` unify frame identification
  Zstd on the inspector and readers. The metadata values themselves
  the container remains defined separately.
  `SKIPPABLE_FRAME_HEADER_BYTES` names the eight-byte prefix.
- `MAX_EMBEDDED_LSREC_HEADER_BYTES` identifies the reading limit
  4,096 bytes of experimental readers. `INITIAL_FRAME_PROBE_BYTES`
  and `DECODE_PROBE_BUFFER_BYTES` describe the allocations of 256 KiB and
  64 KiB in search of frames without table.
- The CRC of the group table reuses `Crc32::INITIAL_REMAINDER`.
  `CHECKSUM_READ_BUFFER_BYTES` identifies the batch of 64 KiB used in
  reading for segment checksum. Filter masks
  reversible remains literal to show bit division.
  [Sweeping and frame recovery](../benchmarks/lsrec-compression.md)

In the nine selected units, the changed files went from 197 to 182 unique
diagnostics. Build Qt and 79 compression tests, integrity, indexed replay
and rotation passed.

## DSP and automotive analysis

- FFT distinguishes `MIN_INPUT_SAMPLES` from
  `MIN_REQUESTED_FFT_SAMPLES`, both with 16 samples.
  `MIN_AUTO_FFT_SAMPLES` and `MIN_CONFIGURED_FFT_SAMPLES` are
  256 floors in two distinct paths. `MAX_FFT_SAMPLES`
  preserves the roof of 65.536. The default size
  `DEFAULT_FFT_SAMPLES` of 1.024 is shared with the presentation.
- `NEAR_ZERO_MAGNITUDE_V` and `NEAR_ZERO_DISPLAY_DB` name branch
  The Hann coefficients, Hamming,
  Blackman, Bartlett and flat-top remain next to the formulas.
  [FFT](fft-integration.md)
- The analysis CKP names `MISSING_TOOTH_MIN_PERIOD_RATIO`,
  `TWO_MISSING_TEETH_MIN_PERIOD_RATIO`, `MIN_VALID_CKP_RPM` e
  `MAX_VALID_CKP_RPM`. Injection analysis names
  `MIN_INJECTOR_SAMPLES`, `BASELINE_WINDOW_SAMPLES`,
  `SWITCH_ON_THRESHOLD_V`, `POST_FLYBACK_SKIP_SAMPLES`,
  `MIN_INJECTION_TIME_MS`, `MAX_INJECTION_TIME_MS`,
  `MIN_FLYBACK_V` and `LOW_FLYBACK_THRESHOLD_V`.
  algorithm, with the same types `float` and `double` and the same
  strict comparisons.
  [Automotive analysis](automotive-analysis-pipeline.md)

The changed files have gone from 104 to 73 unique diagnostics in the DSP
selection. Build Qt has passed. CTest has approved 46 cases and has skipped
the two optional cases that require `LIBRESCOPE_VENDOR_WFM_DIR`.

## Rendering, benchmarks and testing

- Qt Quick and Widgets share the ten horizontal divisions and eight
  The grid generates lines on both edges.
  `DASHES_PER_GRID_LINE` and `TICK_INTERVALS_PER_DIVISION` are decisions
  drawing of the respective renderers.
  pixel spacing of the generator lanes have their own constants.
  The palette continues in RGB hexadecimal. [Scene Graph](scene-graph-renderer.md)
- The render benchmark uses `FRAMES_PER_RENDERER` to compare
  40 frames on each path. The sample rate and period, width and
  Pulse height only names the synthetic charge.
  size and count constants describe the repetitions of FFT and
  Physical measurements. Matrix sizes, synthetic models and
  percentiles remain explicit.
  [Benchmark do pipeline](performance-baseline-and-profiling.md)
- `SampleBatchPoolBasic` distinguishes the reserved capacity from the number
  of filled samples. Expectation uses the value of its own
  fixture. Replay Bytes and byte vectors expected for RPC and
  LSREC remain independent of production constants.

The modified rendering files have gone from 144 to 129 unique diagnostics.
They have passed 35 tests, including Qt Quick and Widgets interface cases.
The two benchmark files have gone from 162 to 156 unique diagnoses. They
have passed the three CTest benchmarks.

## Validation after calibration

| Build Windows | First execution after calibration | Re-execution alone |
| --- | --- | --- |
| Qt Quick e Widgets, GCC 13.1 | 485 approved, two optional AMR jumped and one `RangeTiming` failure | `RangeTiming` passed in the second attempt |
| Headless, GCC 16.2 | 343 approved, a `GracefulShutdownSavesVerifiedRecording` failure and a `V5IntegrityAcrossByteBoundaries` timeout | Both passed on the first attempt. |

The two builds completed. They passed the conversion tests and calibration
commands, including `WriteCalibrationEncoders` and `ShortFactoryCalibrationReply`.
With the AMR vendor enabled in separate execution, `IgnitionSecondaryRealAmr`
passed and `InjectorRealAmr` again failed the `diag_real.valid` assertion. The
first round reproduced this failure before the changes. The USB validation used
replay and fixtures. [First round](clang-tidy-windows.md)

The corresponding logs are `build-verified-*.log`, `ctest-verified-*.log`,
`ctest-verified-*-retry.log` and `ctest-vendor-amr.log`.

## Literaries maintained and pending

| Family | Decision |
| --- | --- |
| USB codes and catches | The sequences reproduced in tests, such as `A5 5A → A5 02` and EEPROM responses, continue in hexadecimal. The body of the first package following `C9 = 0x0BB0` and the firmware expiration period remain unexplained. |
| Poll e janela Triggered | Catches confirm the second byte `0x5A` of the A5 query. Its firmware function and the physical significance of the 3 state remain unknown. The AC depth and the sample clock dividers belong to different contracts. The `17875` literal divider of the AC calculation has been preserved even with the proximity of `1e6 / 56` at the measured rate. [Triggering and timing](../reverse-engineering/usb-protocol.md) |
| Reverse Engineering Fees and Corrections | The rate tables per mode and track are close to the selectors who give them unity and meaning. The B9 coefficients continue in the expression that reproduces DLL. The electric effect of the B9 argument remains pending measurement. [Gerador](../reverse-engineering/generator.md) |
| Calibration | The nominal values in `ZeroCalibrationTable::words` represent data per track and channel. Comments already identify the groups. The experimental justification of the acceptance and fallback limits of zero and gain remains pending. |
| Layout e bits | Assertions with LSREC sizes and experimental containers preserve the check against independent numbers of the compiled type. ADC masks and reversible filters directly represent the bits that are maintained. |
| Formulas and data | Window coefficients and scale formulas maintain direct correspondence with the original expressions. Obvious element indices, RGB colors, load matrices and expected fixture values remain close to use. |

No deletion has been introduced. The inventory keeps visible the preserved
literals and candidates still without specific decision.

## Formatos legados

- SQU shares `MAGIC_BYTES` and microsecond offsets per
  position, track count, position count and initial levels
  between reading and writing. `POSITION_OUTPUT_BITS`,
  `INITIAL_LEVEL_WORDS` e `MAX_FILE_TRACK_COUNT` identificam,
  respectively, the eight usable bits per position, the eight
  Metadata words and the 16 limit accepted in the track field.
  The electrical effect of the initial levels remains pending.
  [Evidence SQU](../reverse-engineering/generator.md)
- RFC names the high word count offsets of the V/div code
  and zero ADC. The reference bytes used in tests remain
  independentes. [Layout RFC](reference-trace-rfc.md)
- DRC names the trigger mode per channel, the lengths of its
  common fields, lengths around the FFT section, offsets and
  range and time base limits and batch of 8,192 samples.
  2.934 end bytes continue to be treated together. 3 and
  the FFT section has evidence from the original reader and synthetic fixtures.
  [Metadados Scope](../reverse-engineering/legacy-formats.md)

The Qt and headless builds passed. CTest clippings passed on 47 and 14
cases, respectively. The re-recording of five SQU fixtures produced the same
SHA-256 for each original file.

After these adjustments, the full CTest approved 486 cases in the Qt and 345
build on the headless. The Qt jumped the two optional AMR. The suites were
executed separately with `--repeat until-pass:3 --parallel 4`. The results
are in `ctest-complete-qt.log` and `ctest-complete-headless.log`.

## Second passage through contracts

| Recorte | Units | Diagnostics in group files | CTest Qt |
| --- | ---: | ---: | ---: |
| USB and acquisition geometry | 7 | 117 → 79 | 63 aprovados |
| LSREC, manifest and index | 16 | 102 → 83 | 120 aprovados |
| Acquisition, history and pipe Windows | 11 | 15 → 8 | 46 aprovados |
| Ignition and smoke Qt Quick | 3 | 476 → 437 | 8 approved and 2 AMR optional skips |

- USB shares `ANALOG_INPUT_CHANNELS` between A2, AA, the backend and the
  deinterlacing. `CHANNEL_SETTINGS_COMMAND_BYTES` counts
  option followed by one byte per input. The length of AC was named
  separately in `HORIZONTAL_TRIGGER_COMMAND_BYTES`, including type
  of the last confirmed package. `PEAK_RATE_PRE_TRIGGER_PERCENT` fixes
  50% of AC in 2.4 MSa/s and serves to validate the backend, CLI and RPC.
- `TRIGGERED_WINDOW_BYTES` is the observed total length of 8,000 bytes
  for treatment of the last lines. `DEFAULT_TRIGGER_POSITION_REFERENCE_WORDS`
  is the reference depth of AC in words and has exceptions by
  Timebase. `PRE_TRIGGER_BACKOFF_BYTES` preserves the correction of
  four bytes proven for the case of full initial bank.
  [Window and firing position](../reverse-engineering/usb-protocol.md)
- `AUTO_TRIGGER_DELAY`, `TRIGGER_POLL_INTERVAL` e
  `TRIGGER_POLL_TIMEOUT_MS` nominate the wait to force fire, the
  query cadence and transfer timeout. The Win32 timer
  keeps `RELATIVE_FIRST_POLL_DUE_100NS`. `ROLL_STARTUP_SETTLE`,
  `SCAN_FORCE_TRIGGER_DELAY` and `SCAN_STARTUP_POLL_INTERVAL` are
  `CONTINUOUS_TRANSFER_TIMEOUT_MS`,
  `SCAN_OR_EMPTY_STREAM_POLL_INTERVAL` e
  `ROLL_LOW_BACKLOG_POLL_INTERVAL` are active session parameters.
  The 30 ms of Roll and keepalive are independent policies.
- LSREC uses `CAPTURE_SIGNATURE_BYTES` for the eight bytes of signatures
  and `CAPTURE_CHANNEL_SLOTS` for the eight representative slots.
  layout independent assertions and the indices of the CRC table
  The manifesto shares `MANIFEST_CRC32_PREFIX`,
  `MANIFEST_CRC32_HEX_DIGITS` and `MANIFEST_CRC32_BASE` between writing and
  reading and preserving syntax with eight digits.
  timestamp keeps `NANOSECONDS_PER_SECOND` and the exclusive limit
  `UINT64_UPPER_BOUND_EXCLUSIVE` in `long double`.
- `DEFAULT_DISK_RESERVE_BYTES` explains the 100 MiB reservation.
  `DENSE_ATTRIBUTES_MIN_BLOCKS` identifies minimum 4,096 blocks
  before considering the dense index. `MARKER_SEARCH_BUFFER_BYTES` is
  the batch of 64 KiB marker search in recovery.
  [LSREC](recording-format.md) [Manifesto](capture-rotation-and-manifest.md)
- `CONTINUITY_TOLERANCE_SAMPLES` appoints the strict limit of a quarter
  sample when joining blocks, regardless of allocation margin.
  `CAPACITY_SLACK_DIVISOR` and `CAPACITY_SLACK_ELEMENTS` preserve the
  margin of recycled history. The second applies to elements of the
  container, including `session_id` characters. On Windows,
  `PIPE_OUTBOUND_BUFFER_BYTES` and `PIPE_INBOUND_BUFFER_BYTES` are the
  bytes sizes provided to the system in pipe creation.
  `CONNECT_POLL_INTERVAL_MS` only applies when waiting for connection.
- In the ignition, `MIN_IGNITION_SAMPLES`, `CLIP_SAMPLE_DISTANCE`,
  `CLIP_COUNT_THRESHOLD`, `CLIP_PEAK_THRESHOLD` e
  `NEGATIVE_PEAK_DOMINANCE_RATIO` describe the input checks,
  saturation and polarity. `FIRING_BASE_PEAK_FRACTION`
  `DWELL_MIN_PEAK_INDEX`, `DWELL_SEARCH_FLOOR_INDEX` e
  `DWELL_MAX_STEP` describe the search before the peak.
  `POST_PEAK_SKIP_SAMPLES`, `BURN_PLATEAU_PEAK_FRACTION`,
  `BURN_SEARCH_TAIL_SAMPLES`, `BURN_BREAK_RATIO` e
  `BURN_BREAK_MARGIN` delimit the next level.
- `MIN_OSCILLATION_TAIL_SAMPLES`, `OSCILLATION_SEARCH_SAMPLES` e
  `OSCILLATION_MIN_STEP` describe the oscillations after burning.
  `SECOND_SPARK_MIN_PEAK_FRACTION`, `SECOND_SPARK_SKIP_SAMPLES` e
  `MIN_SPARK_PERIOD_S` delimit the second shot to estimate RPM.
  `MIN_FIRE_PEAK_KV` and `MIN_FIRE_PEAK_V` follow the branches of the unit
  Input `SHORT_BURN_THRESHOLD_MS` and `LONG_BURN_THRESHOLD_MS`
  name the qualitative evaluation.
  They're in the unit of the samples received.
  Local heuristics. Experimental origin of thresholds remains
  pendente. [Automotive analysis](automotive-analysis-pipeline.md)
- `EVENT_PUMP_INTERVAL` is the cadence of 25 ms of the smoke test waits
  Qt Quick that yield to the event loop. Iteration counts and
  the input and output values remain specific for each scenario.
  In `UsbReplayTest`, bytes of transactions, frame numbers and
  truncated lengths remain explicit to check the capture.
  In `LsrecCompressionTest`, byte cuts, indexes and vectors
  exercise recovery and compatibility independently of the
  limits of implementation. In `TwentyMeasurementsTest`, amplitudes,
  frequency, tolerances and expected results describe the form
  synthetic wave and its expected response.

Qt and headless Windows builds completed after this pass. The full CTest
approved **486 in Qt** and **345 in headless**. The Qt jumped the two
optional AMR and `UsbReplayTest.RangeTiming` passed the second attempt. With
the AMR fixtures enabled in separate execution, ignition passed and the
injector repeated the failure already registered in `diag_real.valid`. The
logs are `ctest-semantic-qt.log`, `ctest-semantic-headless.log` and
`ctest-semantic-vendor-amr.log`.

## Directory bits, export and test scenarios

| Recorte | Units | Diagnostics in group files | CTest Qt |
| --- | ---: | ---: | ---: |
| Experimental column directory | 2 | 40 → 19 | 22 aprovados |
| Flow export and reports | 4 | 90 → 52 | 41 aprovados |
| Generator timing | 5 | 57 → 53 | 66 aprovados |
| Measurement and compression fixtures | 2 | 384 → 367 | 35 aprovados |
| Bit plans and manifest reconstruction | 2 | 45 → 29 | 24 aprovados |

- AoS and SoA share `HEADER_KEEP_BLOCK_CRC` and
  `HEADER_SPLIT_STATES`. Only AoS accepts `AOS_SEPARATE_CRC_COLUMN`.
  Filtered layouts use `FILTERED_*` bits for sequence
  consecutive, constant columns, words ADC final, CRCs and states
  The validation masks are the union of the bits
  accepted in each layout. Bit types continue `unsigned`.
  [Layouts and strategies of CRC](../benchmarks/lsrec-compression-advanced.md)
- `VARINT_PAYLOAD_BITS`, `VARINT_CONTINUATION_BIT` e
  `VARINT_PAYLOAD_MASK` are shared between writing and reading.
  `MAX_U64_VARINT_BYTES` and `LAST_U64_VARINT_SHIFT` delimit reading
  in ten bytes. The `0x7EU` mask remains explicit to show
  which bits of the last byte cause overflow.
  little-endian integers and byte masks remain literal.
  `MAX_DIRECTORY_BLOCKS` is the decoder allocation limit
  directory. The container index entry limit is independent.
  A comparator compiled the `HEAD` encoder and the current one and obtained
  identical bytes in 24 layout combinations, CRC strategy and
  The sets cover constant columns,
  fragments, words ADC final and time regression.
- Export uses `DEFAULT_CHUNK_SAMPLES`,
  `MIN_EXPORT_CHUNK_SAMPLES`, `DEFAULT_VOLTAGE_DECIMALS`,
  `FIXED_DECIMAL_BUFFER_BYTES` e `CSV_OUTPUT_BUFFER_BYTES`. Reutiliza
  `CAPTURE_CHANNEL_SLOTS` for LSREC slots. The nine houses
  fee per span, relative time, absolute stamp and clock
  legacy have their own names. The absolute stamp keeps the division
  and the rest whole by `NANOSECONDS_PER_SECOND`. AMR writes to
  existing signature by the size of your array.
  [Flow export](streaming-export.md)
- Reports reuse `WAVEFORM_HORIZONTAL_DIVISIONS` and
  `WAVEFORM_VERTICAL_DIVISIONS`. `MIN_CHART_WIDTH_PX` e
  `MIN_CHART_HEIGHT_PX` are the limits of the image. Constants
  `BADGE_*` identify the height, horizontal filling and the
  reserve at the end of the label line.
  `PDF_PAGE_MARGIN_MM` and `PDF_RESOLUTION_DPI` name the page.
  `TABLE_VOLTAGE_DECIMALS` and `TABLE_TIME_DECIMALS` are precision
  Report table itself. RGB palettes and point measurements
  style remain visible in the drawing code.
  [Reports and exports](reporting-and-export.md)
- `B9_LONG_INTERVAL_MIN_US` binds the branch of 20 μs of the encoder to
  exclusive B9 update. 30.000.000 μs limit per position
  is shared with `kMaxSpeedUs` and the editor reuses limits
  from model before conversion to USB. `STREAMED_READBACK_TIMEOUT_MS`
  applies to the wait for continuation without additional request.
  The DLL coefficients remain close to the formula and duration
  electric still requires measurement. [Gerador](../reverse-engineering/generator.md)
- Nas fixtures, `HIGH_PHASE_SAMPLES`, `OVERSHOOT_SAMPLES` e
  `PRESHOOT_SAMPLES` identify distinct portions of the square wave.
  Expected measurement values remain literal.
  compression, fixture period in nanoseconds, sample rate
  and the fsync interval remains independent of the defaults of
  production. `FSYNC_TEST_WAIT` is the waiting test between checks.
- `after-export-recovery-merged-assertions.tsv` index records 70 operating
  numerical and 160 independent tolerances in six test files
  measures, maths, cursors, FFT, XY and corrections.
  consists of a numerical literal recognized by the position of the
  diagnosis in argument. Compound expressions and comparisons
  outside the recognised macros continue in the general inventory.
- `RAW16_BIT_PLANES` and `FLOAT32_BIT_PLANES` connect filtered size
  the writing and reading links. `SAMPLES_PER_PLANE_BYTE` and
  `PLANE_BYTE_ROUNDING_SAMPLES` preserves rounding to bytes
  whole with the same arithmetic order. Masks and displacements
  which show the physical position of the bit have been preserved.
  of manifest re-use `CAPTURE_SESSION_UUID_BYTES`,
  `MANIFEST_CRC32_PREFIX` and `MANIFEST_CRC32_HEX_DIGITS` of the format.

The full suite approved 486 cases in Qt and 345 in the headless, with two
optional AMR skipped in Qt. After adjusting the bit plans and manifest, the
affected targets recompiled and the 24 compression and recovery cases passed
in each build. The logs are in `ctest-export-columnar-*.log` and
`ctest-inverse-recovery-*.log`.

## Experimental container layout, replay and fixtures USB

| Recorte | Diagnostics in group files | Validation |
| --- | ---: | --- |
| `experimental_containers.cpp` e `arch_e_v2.cpp/.hpp` | 121 → 51 | 22 compression tests on each build and 16 binary comparisons |
| Budgets on the replay of DRC and LSREC | 5 → 1 | Qt Suite |
| `usb_replay_test.cpp` timing | 672 → 671 | Qt and headless suites |

- `SKIPPABLE_HEADER_BYTES` e `SKIPPABLE_PAYLOAD_SIZE_OFFSET_BYTES`
  link metadata writing to reader advancement. The Seekable table
  uses the same offsets and input sizes in both directions.
  checksum determines whether there is a third word per entry and
  `SEEK_DESCRIPTOR_UNSUPPORTED_MASK` maintains the existing rejection of
  seven bits lower. [Zstandard Seekable Specification](https://github.com/meta/zstd/blob/dev/contrib/seekable_format/zstd_seekable_compression_format.md)
- Em Arch D, `ARCH_D_CHECKPOINT_COUNT_BYTES` e
  `ARCH_D_CHECKPOINT_CRC_BYTES` distinguishes the initial CRC count
  final. The position of CRC and the bytes covered by the calculation remain
  Equal. Arch E and Arch E v2 readers maintain local limits for
  built-in trailers and v2 recorder distinguishes the compression thresholds
  directory and index. `CAPTURE_CHANNEL_SLOTS`
  `CAPTURE_SESSION_UUID_BYTES` and the constants of CRC in the manifesto are
  reused from LSREC format. Disk size assertions,
  little-endian operations, UUID masks and the mask
  hexadecimal integral channel selection remains explicit.
- Opening and browsing the DRC replay use
  `DRC_DISPLAY_FRAME_MAX_SAMPLES`. The LSREC overview has the ceiling
  `REPLAY_OVERVIEW_MAX_BINS`. The batch of the entire CSV session uses
  `FULL_REPLAY_EXPORT_CHUNK_SAMPLES`, with separate own size from
  exporter default. The progress interval remains close to
  Qt's call.
- The waits for exit of the worker, release of the bank and completion of the
  streaming represents different conditions.
  track and reading of your ACK belong to fixture. The expected limits
  in nanoseconds continue in the assertions.
  `after-layout-replay-merged-usb-bytes.tsv` mark per position
  251 diagnostics in bytes TX and 188 in bytes RX of lists purely
  literal in USB transactions. These bytes remain independent of
  options and the implementation states.

The containers C, D, E and E v2 produced with the two original `.cpp` files
from Git and the revised were identical for the same LSREC input in 16
cases. The comparison included Float32 and ADC raw, four channels with
non-continuous mask, ADC residual words in the raw signal and two target
chunk sizes. Hashes are in `experimental-layout-byte-check.log`. The
complete suites approved 486 cases in Qt, with two optional AMR skipped, and
345 in the headless. The logs are in `ctest-layout-replay-*.log`.

## Geometry and cadence of the compression corpus

The `lsrec_corpus.cpp` file has gone from 72 to 53 diagnostics in this
cutout. The dwell start, spark and oscillation indices determine parts of
the synthetic ignition waveform. The spark duration is the difference of the
limits in samples converted to `double` before division. The CKP maintains
60 positions around and 58 teeth, and the CMP has its own pulse limits. The
Roll cadence inserts an additional sample every three blocks. The two values
of 500 samples designate the block size of the medium Triggered scenario and
the full set floor respectively. The waveform coefficients, the UUID of the
fixture and the SplitMix64 parameters remain close to the corresponding
code.
[Synthetic corpus](../benchmarks/lsrec-compression.md#32-synthetic-deterministic-corpus)

In comparison with Git code, 72 LSREC covered 12 signals, two sample formats
and three cadences. The comparison confirmed bytes equality after
normalizing the opening and closing wall times of the recorder and
recalculating its CRCs. The original CRCs header and trailer were checked
separately. 24 compression and recovery tests passed both builds. The logs
are in `synthetic-corpus-byte-check.log` and `ctest-corpus-*.log`.

## Presentation scales and analytical corpus

| Group Files | Diagnostics before → later |
| --- | ---: |
| `oscilloscope_controller.cpp` e `acquisition_session.cpp` | 56 → 40 |
| `corpus_signals.hpp` | 59 → 35 |

- `MAX_HISTORY_BYTES` is the roof shared between the two validations
  service history and interface. The comparison in Qt continues
  signed and the acquisition validation maintains the type of each argument.
  The USB rate list reuses `PEAK_RATE_PRE_TRIGGER_PERCENT`
  for 2,4 rate MSa/s. The filter uses the rate code, which is the
  first of the current list. [Service and history](local-service.md)
- `REPLAY_ADVANCE_INTERVAL_MS` e `SIMULATION_REFRESH_INTERVAL_MS`
  distinguish the timers. Factors and thresholds of the time scales
  and frequency continue in `float`.
  time in s, ms and μs remains separate from the accuracy of frequencies
  in kHz and MHz.
- The analytical corpus brings together the quantization of six generators in
  `fixture_adc_code`. `FULL_SCALE_V`, `MIN_SIGNED_ADC_CODE` e
  `MAX_SIGNED_ADC_CODE` belong to the synthetic model of the test.
  The helper maintains `float` or `double` according to the generator and the
  analytical formulas and expected values remain independent.
  Voltage vectors and ADC and expected values of seven
  scenarios coincided byte to byte. Hash is in
  `analytical-fixture-byte-check.log`.

In the corpus review, the seven `BehaviorCorpusTest` tests passed each
build. The complete suites in the updated binaries approved 486 cases in Qt,
with two optional AMR skips, and 345 on the headless. The logs are in
`ctest-analytical-fixture-*.log` and `ctest-presentation-fixture-all-*.log`.

## Extrusions, levels and validity of measurements

The five files in this clip went from 53 to 30 diagnostics.

- `RETAINED_EXTREMA_PER_SIDE` gives the size of the two lists of five
  extremes of PreMeas. Sentinels are the limits of `int16_t`.
  The insertion keeps the indexes explicit and the filling of
  short series uses vector dimension. The formula and argument
  CalVpp pattern remains next to the evidence.
  receive another divider, such as in the DLL probe.
  [DLL Structures](../reverse-engineering/data-structures.md)
  [Behavioral corpus](../reverse-engineering/behavior-corpus.md)
- `HISTOGRAM_BINS` joins matrices, bin width and the last
  Vtop/Vbase. index The histogram tour threshold maintains
  `float` type. The time threshold in `SampleBatch` is `double`
  and compares Vtop − Vbase in a continuous stretch. `SignalProcessor`,
  the limit for ascent, descent and pulse operates on Vmax − Vmin
  and preserves acceptance on the threshold.
  They use extremes and histograms keep their own values.
- `SAMPLE_SNAP_FRACTION` belongs to the cursor interpolation.
  1/Δt calculation uses `MIN_RECIPROCAL_DELTA_SECONDS`. In XY mode,
  `MIN_PHASE_CONTIGUOUS_POINTS` requires a valid sequence and
  `MIN_PHASE_CENTERED_SUM_OF_SQUARES` protects correlation with
  centered sums without normalization. `MIN_DIVISOR_MAGNITUDE`
  represents the absolute tolerance of the denominator in the channel
  The experimental criterion for the choice of these
  Tolerances still have no localized evidence.
  [Cursores](cursor-system.md)
  [XY mode](xy-mode.md)

The probe compared with Git the extreme lists for 0 series to 10 samples and
the voltage outputs, temporization, cursor, XY and division around the
thresholds. Serialized validity values and indicators coincided byte to
byte. Hash is in `dsp-measurement-byte-check.log`.

The complete suites approved 486 cases in Qt, with two optional AMR skips,
and 345 headless. In the headless,
`RecordingStallTest.StallDropsTerminalGap` reached the timeout on the first
run and passed the rerun. The logs are in `ctest-dsp-measurement-*.log`.

## Timer and recording benchmarks units and IPC

The two executables have gone from 44 to 12 diagnostics in the main files.
`FILETIME_HIGH_WORD_BITS` describes the composition of the Windows counter.
`FILETIME_TICKS_PER_SECOND` converts 100 drives ns. `BYTES_PER_MIB` unifies
the flow and memory scale.
[GetProcessTimes](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getprocesstimes#remarks)

The recording benchmark reuses `CAPTURE_CHANNEL_SLOTS` and calculates the
rate in Hz with `aggregate_sample_rate_hz` and the same code delivered to
the simulator. The 60 reserve measurements per second is an estimate of the
capacity for the latency vectors. The IPC benchmark maintains separate
limits for process creation and connection to the socket and names the
heating wait and the polling and push cadences. The P50, P95 and P99
fractions are next to the label and percentile calculations. The argument
indexes remain in the order of documented use.

Simulated sync recording on closing checked the integrity of 51 blocks in Qt
and 52 on the headless. The IPC executable on Windows produced 20 frames in
polling and 11 in push, with four channels and one second per run. The logs
are in `bench-units-smoke-*.log`.

## Persistent sources of cursors and curves RFC

- `CursorEngine::MATH_SOURCE_INDEX` e `REFERENCE_SOURCE_INDEX`
  represent the persisted values of MATH and REF.
  loading of the session and updating of a reference
  observe the same indexes. The channel identifier of the report
  is an independent field. The three implementation files of
  cursors and session went from 30 to 24 diagnostics in this cutout.
  The 32 cursor, session, math and smoke tests have passed.
  [Cursors and fonts](cursor-system.md)
- RFC export uses the same `zero_pos` header to quantify
  each sample.
  `core::VoltageRange` including fallback for code
  mV and kV conversions preserve accuracy
  `double` and rounding before conversion to `int16_t`.
  The five diagnoses of `reference_trace.cpp` have been resolved.
  The nine files exported to the three tracks and three drives
  tension coincided byte to byte, including samples at the limits.
  [RFC Exchange](reference-trace-rfc.md)
- The index `after-reference-rfc-merged-reviewed-assertions.tsv`
  confirms 70 operating, 161 tolerances and four explicit limits
  The scan uses the positions of the
  diagnostics and recognizes C++ digit separators.
  preserved the expected independent values found
  In these six files.

After the RFC review, the suites approved 486 cases in Qt, with two optional
AMR jumped, and 345 on the headless. The headless
`RecoveryInterruptionTest.StagingKillAndSafeRetry` test stopped intercepting
the staging in the first attempt and passed the reexecution. The outputs are
in `reference-rfc-byte-check.log`, `ctest-cursor-sources-qt.log` and
`ctest-reference-rfc-*.log`.

## Rendering geometry, chunk borders and USB codes

| Group Files | Diagnostics before → later |
| --- | ---: |
| `waveform_scenegraph_item.cpp` e `waveform_view.cpp` | 120 → 60 |
| `lsrec_compression_test.cpp` | 196 → 190 |
| `packets.hpp` | 59 → 55 |
| `benchmark_pipeline.cpp` | 110 → 94 |

- In Qt Quick, the indices of REF, MATH and XY are derived from the position
  initial and the amount of channel nodes. The paths with and without
  gaps and XY mode use the same width as the curve.
  earthmarks, their dimensions and the three zoom constants
  have their own functions. The RGB palette and fractions that draw the
  centre axes remain visible in the drawing code.
  [Render Tree](qt-quick-migration.md)
- In Widgets, the pentagonal markers of earth and trigger are
  mirrored with the same dimensions.
  color rotation uses the size of the respective containers.
  `TRACE_CLIPPING_MARGIN_PX` represents the vertical margin beyond
  viewport. Probe with Git compared three full images
  from Widgets and found the same bytes of pixels.
  Seven rendering tests, Quick, Widgets and report.
- Compression fixtures share the target size of chunk
  in the architectures C, D and E of the same essay.
  bytes is calculated in relation to the border to cross.
  The length assertion continues with the explicit expected value.
  The big block used to force the division has its own
  sample count per channel. 22 compression tests
  They went through every build.
- For the AB command, `MAX_TRIGGER_DAC_CODE` joins the limit of
  Nominal conversion to calibrated conversion with types
  originals in comparisons. In E6, `TEMPERATURE_ADC_WORD_BYTES`
  alloy size and decoding, and the internal ADC maintains scale and
  reference voltage of its own. The average still uses division
  whole. The coefficients of the second stage remain close to the
  temperature formula registered in DLL. Probe compared
  AB packages and E6 results with those produced by Git.
  bytes coincided for 65.536 temperature response patterns
  and a level scan at the limits of the three tracks of the DAC.
  [Protocol USB](../reverse-engineering/usb-protocol.md)
- In the pipeline benchmark, the polling step, the end reserve
  recording, sample length and display width
  describe different parameters of the search.
  is per channel, while byte accounting measures two vectors
  recycled. The history rate determines both metadata
  In the Float32 and Raw16 profiles, the comparison was
  with Git confirmed the same iteration counters, operations,
  Bytes and samples on both search passes, pool and intake.
  Both profiles passed Qt and headless.
  [Benchmark de pipeline](performance-baseline-and-profiling.md)

The complete suites passed 486 tests on Qt, with two optional AMR skipped,
and 345 on the headless. `RecordingStallTest.StallDropsTerminalGap` reached
the timeout, failed in the next attempt and passed on the third. In isolated
execution, passed three consecutive times. The logs are in
`ctest-waveform-fixtures-usb-*.log` and
`ctest-waveform-fixtures-stall-isolated.log`. The probes recorded
`waveform-render-byte-check.log`, `usb-dac-temperature-byte-check.log` and
`pipeline-workload-comparison.json`.

## Preferences, sessions and interface scenarios

- `MIN_GRID_INTENSITY`, `MAX_GRID_INTENSITY` e
  `DEFAULT_GRID_INTENSITY` describe the same control in the session,
  in preferences and renderer. The alpha component ceiling and
  the control update tolerance has different roles.
- The session default mask establishes which channels are active
  in the document, how the invalid mask is restored and how the service
  gets reset. The default time base index and its track
  They belong to the persisted field.
  table size that actually indexes. Session reuses
  200 kSa/s main code and the default limits and values of
  `FftProcessor`. JSON number remains validated as `double`
  before conversion to `int`.
- The initial geometry of the window remains explicit in the configuration.
  The minimum dimensions apply only to restored values.
  The factory document maintains the digital standard of D0 and uses the
  The count persisted to reserve and fill your positions.
  editor reset uses the existing pattern of `make_square_wave()`,
  which also generates the complement in D1.
  [Persistence and migration](session-persistence-and-migration.md)
- In the test of the local service, the condition period, the interval of
  polling and waiting for detection of undue requisition are measures
  separate. The daemon startup window and each attempt
  Customer connection also remains distinct.
  the test request reappears in the simulated response, and the limit
  expected remains explicit in the verification. The file has gone from
  179 for diagnostic 169.
- Quick smoke reuses 800×480 viewport sizes and
  1024×600 within scenarios that share the same geometry.
  Waiting for `frameSwapped` and waiting for window dimensions
  represent different layout steps. The file has gone from
  416 for 390 diagnostics.
  `after-session-fixtures-merged-reviewed-color-components.tsv`
  records 63 palette components preserved in calls
  `QColor` with purely literal arguments.

In comparison with Git, 446 results JSON coincided, including the standard
document with fixed timestamp, the validations on the limits and warning
texts. The complete suites passed 486 tests on Qt, with two optional AMR
skipped, and 345 on the headless. The headless test
`CaptureRecordingTest.IdleQueueFlush` passed the reexecution and three
consecutive isolated executions. After the revision of the fixtures, they
passed 16 Qt tests, including session, local service and the two smoke
paths. The evidence is in `session-preferences-byte-check.log`,
`ctest-session-preferences-*.log` and `ctest-qt-session-fixtures.log`.

## Service Channels and Integrity and Queue Fixtures

- `ANALOG_CHANNEL_SLOTS` maintains eight analog positions
  in binary configuration, in the previous and in the adaptation to the
  interface. Input validation uses the range of its own
  fields of a byte. The mask range remains 1–255.
  The source 0 means first active channel and the indices 1–8
  design explicit inputs. Interface and service use
  `TriggerSettings::MAX_PRE_TRIGGER_PERCENT`. Fixed 50% rule
  for the peak rate remains linked to the USB protocol.
  [Service contract](local-service.md)
- The comparison with Git covered 3.600 mask combinations,
  rate, font, pre-trigger and channel configuration keys.
  There were 216 settings accepted in the adaptation for RPC.
  Acceptance results, encoded bytes, JSON of
  return and the two priors (with and without analysis) coincided.
  The hash is in `rpc-channel-contract-byte-check.log`.
- As fixtures LSREC calculam onde adulterar um payload, inverter
  the timestamp of the second block and remove the third block
  from independent file header sizes
  and block sizes. 64 and 36 bytes and the prefix
  60 bytes of CRC are checked by build assertions.
  Reference CRC preserves explicit polynomial. Bytes
  corruption and rejected version remain as data
  from fixture. The file has gone from 65 to 48 diagnostics.
  [Layout LSREC](recording-format.md)
- Line fixtures distinguish the range of the synthetic lot,
  the polling of the blocked sink, the delay of the previous one, waiting for the
  The expected values
  in order assertions, time and disposal remain independent.
  The file has gone from 55 to 43 diagnostics.

The complete suites after updating the contracts approved 486 tests in Qt,
with two optional AMR skips, and 345 headless. In each build, 21 integrity
tests LSREC and 19 queue tests have passed. The outputs are in
`ctest-rpc-channel-contract-*.log`, `ctest-lsrec-layout-fixture-*.log` and
`ctest-queue-timing-fixture-*.log`.

## Layout AMR, ADC track and digital pattern geometry

- The AMR player, the memory recorder and the exporter in flow
  reuse the Float32 signature, the position of the two fields
  the countdown and the start of the scale pairs.
  Gross signature and own AMR splitter. Checks
  size confirm 20 bytes signatures and widths
  Float32 and Float64 used by the format. Diagnostic 12
  in the old headers were replaced by three diagnoses.
  The comparison with Git confirmed
  equivalence in 16 Float32 files, ADC conversions and in
  all truncated prefixes exercised.
  12 exports in flow with distinct selections of channels.
  [Formato AMR](../reverse-engineering/waveform-formats.md)
- Parser tests assemble manual examples with offsets in
  bytes, signatures and field widths in the file itself
  test. The fixture RawAdc includes 0, 2.047 and 4.095 codes with
  results in independent volts. Cases for files of
  supplier preserves the scores of read points of the samples.
  These values remain independent of layout constants
  shared between the parser and the recorders.
- `core::MAX_RAW_ADC_CODE` represents the 12 bits roof of
  raw sample. Inverse transformation, validation of the
  extremes and the recording paths LSREC and Arch E v2
  The LSREC player derives from it.
  the largest high byte allowed, both for Raw16 and
  for residual ADC words. The bit mask and the
  Byte order remains explicit.
  [Catch format](recording-format.md)
- In the generator, the eight slots derive from the byte width of
  positions. Model validation centralizes settings
  three, five and eight tracks allowed. CKP wheels
  distinguish positions around missing teeth.
  Angular geometry and conversion RPM re-use count
  of turns, and the number of steps of the engine follows the tables
  of states. Editor presets use existing defaults
  when they correspond exactly to the canonical configuration.
  The two files went from 49 to eight diagnostics.
  The comparison of 2.956 patterns confirmed the same states,
  times, validity decisions and bytes of timing.
  [Gerador digital](digital-pattern-generator.md)
- The index `after-amr-adc-generator-merged-reviewed-layout-assertions.tsv`
  records 22 diagnostics of sizes and a field position
  preserved in direct build assertions. Values
  expected remain independent of the verified types.

The full suites of the AMR and ADC review passed 486 tests in Qt, with two
optional AMR skipped, and 345 on the headless. The
`BlockPoolTest.AcquisitionHistoryConcurrency` test passed the re-execution
and three consecutive isolated executions. After the generator review, 21
tests passed on Qt and two on the headless. The evidence is in
`amr-layout-byte-check.log`, `amr-stream-byte-check.log`,
`generator-geometry-byte-check.log`, `ctest-amr-raw-adc-*.log` and
`ctest-generator-geometry-*.log`.

## CLI e backend simulado

- CLI reuses `protocol::ANALOG_INPUT_CHANNELS` in the selection of
  channels and `DigitalPatternModel::kDefaultSpeedUs` in the generator test.
  The acquisition routes and CSV use the extension of the respective routes
  buffers. CLI preset values remain explicit in
  local constants, often at Hz and rotation at RPM.
- The catch duration limits, the standard duration of the test and the
  Tolerance on sparkline volts gained local names. Widths
  column separators also define the 68 and 94 characters.
  The executable query capability preserves 32.768 drives
  `wchar_t` reserved by CLI.
  [Extended Paths on Windows](https://learn.microsoft.com/en-us/windows/win32/fileio/maximum-file-path-limitation)
- The simulator uses the buffer extension to scroll or validate
  channels, the digital editor position limit also used in
  USB backend and default `DeviceInfo` identifiers. Name
  also the frequency and amplitude steps per channel, the seed
  The Win32 wait keeps count.
  signed in units of 100 ns, rounding up and
  stop signaling. The coefficients of the triangular wave and the
  saw tooth remain close to the equations.
  [SetWaitableTimer](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-setwaitabletimer)
- Diagnostics in both files have gone from 62 to three.
  Qt and headless compilations passed and CTest passed 43 and 21
  tests, respectively. Thirteen comparisons before and after
  They covered five invalid entries, five readback presets,
  The catch has been checked by
  channel limits and duration, columns and separators and
  first 64 lines of each CSV. Total batch count depends
  the capture schedule. Evidence in `ctest-cli-sim-*.log`,
  `after-cli-sim-targeted.log` e `cli-sim-comparison.log`.
- The simulator tests maintain the independent values of the VID and the
  PID exposed, the 4.000 single-shot points and the 16 points of the
  `triangle.amr` file. The FFT test saves the tone of 1 kHz
  and the 4.096 transform points as test parameters.
  4 window to 6 Vpp check the default synthetic output. 120 ms
  streaming observation and five spaced resets
  by 20 ms belong to the test scenarios. Roll test continues
  with independent limits for cadence and stop latency.

## Lots of samples and statistics

- `SampleBatch::CHANNEL_SLOTS` is the common extension of fields in
  memory for raw samples, volt values, transformations and
  The conversion runs through the extension of the input array.
  The comparison test verifies the four original types of
  `std::array` with independent build assertions.
- `ADC_SATURATION_MARGIN_CODES` records the symmetric margin of
  ten codes around 0 and 12 bits limit already represented
  by `MAX_RAW_ADC_CODE`. The criterion remains inclusive in 10
  and 4.085. The experimental justification for choosing ten codes
  permanece desconhecida.
- Cross vectors share the same estimate for
  The terms represent ten samples per edge,
  a clearance of 16 inputs and an initial ceiling of 512 inputs.
  historical choice of these parameters remains unknown.
  The division by three remains explicit in quadratic integration
  from the linear segment to the cycle RMS.
  remaining on `samples.hpp`, which had 15 before this round.
- The comparison before and after confirmed all 65.536 values
  representable by the type of sample for saturation criterion
  and the twenty measurement results and flags in 720 signals
  and conditions, including windows around the reserve ceiling,
  gaps and unknown time base. Hexadecimal output
  Floating point coincided fully.
  have passed 486 tests on Qt, with two optional AMR skipped, and
  345 on the headless. Final check of channel comparisons
  the simulator preserved the promotion for `int` and passed ten
  Qt tests and nine on the headless. Evidence in
  `sample-statistics-comparison.log`, `ctest-sample-statistics-*.log`
  e `ctest-cli-sim-integral-*.log`.

## Export and leading profiles DRC

- `ScopeDrcWaveform::CHANNEL_SLOTS` represents the eight slots of
  table of tips and trigger records per channel.
  vertical and time-based indices limits
  acompanham `scope_vertical_factors` e `scope_seconds_per_division`,
  with the same types used before in comparison.
- `FIRST_CURRENT_PROBE_INDEX` separates the profiles in volts (0–5)
  of the amperes profiles (6–11). `CONFIRMED_PROBE_COUNT` limita
  both the reading for display and export.
  12 and 13 have factors in the original Scope table without unit
  confirmed for DRC and continue to be refused.
  published nominal kept its explicit coefficients in this step.
  [Formatos legados](../reverse-engineering/legacy-formats.md)
- Export names 64 KiB write buffer, the line
  of 256 bytes and the seven bytes reserved after numbers.
  reserve covers the unit, separators, two indicators
  the session export gap and the line break in both
  modes. The displacements of 8 and 16 bits remain explicit
  in both little-endian decoding expressions.
  remaining diagnostics in the files of the DRC player, which added
  eleven occurrences before this round.
- `ScopeDrcAcquisitionVariants` maintains the construction of the eight cases
  Trigger and FFT independent reader. `ScopeDrcStream` maintains
  the binary fixture positions and the exercised 8.193 limit
  samples, which crosses the division into lots and reaches the channel 8.
  Recovery tests preserve frames, gaps and checks
  publication as expected results typical of fixture.
- Qt and headless compilations passed eleven tests each.
  comparison of three reference recordings and fourteen fixtures
  synthetic, in segment and session mode, confirmed 30 CSVs with
  the same SHA-256. The four exports of profiles without unit
  confirmed failed in the same way and without publishing file.
  The accepted fixtures run through the nine vertical indexes, the
  4.096 codes ADC signed and the extremes of `int16_t`.
  Evidence in `ctest-drc-contract-*.log`,
  `after-drc-contract-targeted.log` e `drc-contract-comparison.log`.

## Diagnosis USB and ARM version response

- `ARM_VERSION_REPLY_BYTES` is the size of the `E9` response in
  bytes and is shared by the decoder, the backend and the
  diagnostic. Reading capacity remains that of bulk package
  instrument (`USB_BULK_PACKET_BYTES`). The timeout of 500 ms
  The USB tests maintain the sequence
  `E9` and the value received from version as independent expectations.
  [Physical capture USB](../reverse-engineering/usb-physical-capture-analysis.md)
- The enumeration filter reuses `UsbTransport::VENDOR_ID` and
  `UsbTransport::PRODUCT_ID`. Additional acceptance of `0x1008`
  continues in the diagnosis, in the INF project and in the udev rule.
  origin of this PID remains unconfirmed and the PnP prefixes
  and text messages preserve the original spelling.
  [Source Log](../licenses/provenance.md)
- PnP property and service buffers maintain 512 units
  `wchar_t` and 256 bytes, respectively. There is no evidence that
  represent limits of Windows APIs. Report widths
  in text, they are named and the retreat follows the two columns.
  The hexadecimal mask `0x07ff` remains visible where they are extracted
  10 bits to 0 of package size in the USB descriptor. It is the only
  diagnosis remaining in `librescope_doctor.cpp`, front 13 before
  This round.
  [Descritor de endpoint USB](https://learn.microsoft.com/windows-hardware/drivers/usbcon/transfer-data-to-isochronous-endpoints)
- They passed 52 tests directed at Qt and 52 on the headless.
  Windows, a variant linked to the repository mock compared
  21 scenarios in JSON outputs and text. It covered the additional PID,
  a foreign PID, upper descriptor bits and answers
  The 42 pairs coincided in code
  output, stdout and stderr.
  production also coincided, including passive diagnosis in
  text and JSON and invalid option. Full suites passed
  486 tests in Qt, with two optional AMR skips, and 345 in
  headless. The mock suite based on
  `LD_PRELOAD` is Linux and the attempt to consult WSL in this session
  Evidence on `ctest-doctor-numeric-*.log`,
  `doctor-numeric-comparison.log` e `doctor-numeric-passive.log`.

## USB transport and hardware configuration

- `ITransport::DEFAULT_BULK_TIMEOUT_MS` records 1.000 ms
  of the so-called unexplicitly termed bulk, including when called
  by the concrete type of physical transport, mock or replay.
  `UsbDevice::DEFAULT_COMMAND_TIMEOUT_MS` registra separadamente
  500 ms of operation comando/resposta. Calls with deadline
  explicit continue to use the caller's value.
- `FAILED_EXCHANGE_OUT_FLAG` e `FAILED_EXCHANGE_IN_FLAG` nomeiam
  the internal error state direction bits.
  low byte of the same atomic word. `UsbReplayTest` checks
  faults in `C7` writing, drainage response and reading `A6`,
  in addition to the state cleaning when reopening the backend.
- The configuration confirmed by the backend uses
  `protocol::CHANNEL_SETTINGS_COMMAND_BYTES`, same size
  that the A2 and AA encoders obtain from the opcode and the eight channels.
  Trigger validation names the limit in percentage.
  timer and generator activation and stop commands
  They keep sending eight tracks, one byte bit of positions.
  The replay tests and the generator check those commands.
- `SERIAL_DESCRIPTOR_BUFFER_BYTES` is the query capability of
  256 bytes. Validation maintains both ASCII borders in
  hexadecimal, from `0x20` to `0x7e`. The comparison before and after,
  with simulated libusb, verified the default timeframes of calls via
  interface and via concrete type, an explicit deadline, all
  256 byte values and a descriptor with full capacity.
  Evidence in `usb-transport-contract-before.log` and
  `usb-transport-contract-after.log`.
- The `0xf0` and `0x0fff` masks remain visible in the validation
  high nibble and tail extraction ADC. The condition of six
  lanes at peak rate has independent evidence of the mask.
  `0x0BB0` remains explicit on the quarantine path due to
  incomplete interpretation of the observed package.
  of 50 μs of the stored period remains in the private field.
  comparisons with this field only occur after confirming a
  configuration, when the value has already been replaced by the requested.
  Targeted analysis of these five files has gone from 28 to
  eight diagnostics.
  [Physical capture USB](../reverse-engineering/usb-physical-capture-analysis.md)
- The complete compilations and suites passed in both
  Windows settings. 486 tests with Qt, with two
  AMR optional jumps, and 345 headless. Evidence in
  `ctest-usb-transport-numeric-*.log` e
  `after-usb-transport-numeric-targeted.log`.

## Reports and formatting of the mathematical channel

- Formatters name the unit selection thresholds and
  conversion factors. The report preserves `double`, a
  abbreviation `µs` and two houses in nanoseconds and hertz. The channel
  mathematician saves `float`, `us` and a house for these two
  units. The threshold to display zero in the report applies to
  value in the received drive. The pass to mV remains limited
  at volt values with a magnitude lower than 0.1 V.
- The rendering names the useful area backgrounds, the colors of
  reference and trace widths. Color components
  continue expressed as hexadecimal.
  the same rule for the trace and the caption.
  The transparency of the caption and its
  pixel distances remain graph-specific.
- `MathEngine` reuses `SampleBatch::CHANNEL_SLOTS` in validation
  The table of measurements of the report derives from the input indexes.
  its extension of the channel array of the report itself.
  units have gone from 62 diagnostics to zero.
  the expected values and fixtures of the rendering tests.
- The comparison covered 32 raster and 32 reports HTML
  full, including built-in PNG. Content coincided with
  dark and print variants at unit borders and
  with long signals, gaps, reference and clipping.
  mathematician, eight channel selection entries and 30 lines
  The Qt suite has passed 486 tests and
  jumped two optional cases with AMR files. Evidence in
  `report-palette-comparison.log`, `math-display-comparison.log` e
  `ctest-report-math-display.log`.

## Binary Fixtures AMR, RFC and DRC

- The AMR tests share the offsets of the count fields and
  the two handwritten signatures. Each fixture preserves the
  layout defined in the test itself, with maximum and minimum followed
  the samples per channel. Local arrays define the amount
  Bytes copied. The assertions continue with the tensions, the
  converted ADC codes and independent expected counts.
- The fixture RFC uses the count and zero point of the scenario for
  scale and generate samples. The expected binary header
  and the expression that specifies the size in bytes continues in the
  test. DRC fixtures name metadata regions and metadata regions
  Extreme channel positions. Wave logs continue
  as bytes written by hand, including the length that forces
  the reading of a second batch and the altered sample in the segment 10.
- The 66 diagnostics kept in these files correspond to
  fixtures content. Includes malformed sizes and bytes in
  AMR and RFC, sinusoidal signal parameters, track patterns
  and SQU hexadecimal words, TSV input values,
  SET positions and bytes, session settings deliberately
  distinct and values of trigger cases, FFT and DRC recovery.
  The indices and tolerances used in the assertions also remained
  independent of readers and recorders.
- In 11 instrumented tests, 19 inputs AMR, RFC and DRC
  Byte to byte coincided before and after. Qt and
  headless passed 26 tests directed each, including the
  AMR supplier samples available. Targeted analysis
  of the two files dropped from 135 to 66 diagnostics. Evidence
  `legacy-fixtures-comparison.log`, `ctest-legacy-fixtures-*.log`
  e `after-legacy-fixtures-targeted.log`.

## Fixtures de replay indexado LSREC

- The test batch generator names the standard count, the rate of
  sampling, the start of the host clock and the time steps.
  The gap window reuses the synthetic host cadence.
  Your input parameters identify the beginning and size of the
  window, block size and cut-off point of CSV. Positions
  expected of gaps and timestamps calculated in assertions
  They're still explicit.
- Search, cache, envelope and rotation scenarios name the load
  work, deterministic steps of the searches, the limits of
  bytes and decimation. Offsets, extremes, gaps and counts of
  expected cache remain independent of the reader code.
  The memory test comment now describes the cache ceiling
  from 32 MiB that the test checks.
- The remaining 35 diagnostics include the wave coefficient
  synthetic, the amplitudes and positions of peaks,
  cross blocks borders, the ADC parameters and the transformation
  by channel, the ADC tail of the partial cache case and invalid byte
  the manifesto. The small budget of 4,096 bytes of the test
  extremes is an isolated condition of the scenario.
- 56 directed tests were passed on each Windows configuration.
  The 20 replay tests also passed the two versions of one
  instrumented compilation. Comparison of 3,306,580 bytes
  confirmed the data sent to the recorders, window parameters,
  search targets and cache limits monitored. Targeted analysis
  has gone from 85 to 35 diagnostics.
  `indexed-fixtures-comparison.log`, `ctest-indexed-fixtures-*.log`
  e `after-indexed-fixtures-targeted.log`.

## Catch and rotation Fixtures LSREC

- The parameters of the back and forth recording name the fee, the
  timestamp increase and separation of values per block.
  The expected values remain explicit in the assertions.
  recovery scenarios name the size of the truncated tail, the
  number of samples from the recovered block and the valid width
  Physical scan. Sample vectors, the extremes of ADC
  and the bytes of corruption continue as fixture data.
- The raw preview directly configures the 8 channel.
  USB recovery, fixture names the last sequence before
  loss, missing sequence and first sequence received
  after recovery. The assertions continue to check 5, 6 and
  7 and the `C7` option independently. Timestamps and timestamps
  gap durations remain as explicit entries.
- The rotation tests name the cadence of the synthetic batch, the
  disk reserve, budgets per segment, deadlines and
  limits of attempts to observe failures in the background.
  The case of insufficient space in the segment exchange maintains the
  fourth space query as a transition point.
  preserve the counting of polls, the order of segments, the
  stopping grounds and the hexadecimal width of CRC32.
- They passed 54 tests directed with Qt and 54 in headless.
  directed analysis of the two files went from 127 to 60
  The rest include synthetic signs, the
  ADC 4.096 module codes, calibration values and modes of
  invalid bytes and scenarios metadata.
  In the 18 instrumented deterministic scenarios, the 1.795.215
  bytes recorded coincided in both versions.
  covered samples and input metadata, rotational and space limits,
  call the preview and the duration of the rotation scenario.
  Evidence in `recording-rotation-fixtures-comparison.log`,
  `ctest-recording-rotation-fixtures-*.log` e
  `after-recording-rotation-fixtures-targeted.log`.

## Codecs Fixtures and fragmentation LSREC

- Three fragmentation scenarios share the same fixture
  four-channel sinoidal, 16,384 samples per channel and seed 77.
  The test parameters name the rate and target of 16 KiB.
  the tail ADC and the corruptions remain specific to each scenario.
  The expected count of samples from the intact block remains as
  independent reference in the corrupted reconstruction test.
- The two high entropy data generators use the same operation
  xorshift64, maintaining seeds, displacements and mask.
  The fixture Float32 comment records that the mask also
  allows non-finite values.
  Chunk's target has their own names.
  Same ignition geometry to generate and compress the samples.
- Timeout tests distinguish the clock from the host and the timestamp
  the lot, naming the waiting windows, the queue capacity and
  The expected limits, Float32 patterns,
  CRCs, channel masks and bytes used to corrupt files
  They're still explicit.
- Targeted file analysis has gone from 190 to 147
  diagnostics. 22 compression tests passed on both
  Windows settings. The compilation used has FLAC, zlib and
  LZMA optional disabled. In the six instrumented tests,
  the registered 1,685,832 bytes coincided before and after,
  including samples, high entropy buffers and Chunk targets.
  Evidence in `ctest-codec-fixtures-*.log`,
  `after-codec-fixtures-targeted.log` e `codec-fixtures-comparison.log`.

## Flow & Preview Export Fixtures

- The streaming fixtures name the cadence of the blocks
  synthetics, the export position, the quantity of samples
  And the chunk limits. The case of gaps exercises the same
  second gap inside a chunk and at the beginning of the next.
  Expected timestamps, CSV lines and channel masks
  The legacy export begins a point
  after the gap in the scenario that verifies this limit.
- The two branches of the cancel test share callback
  which interrupts export on 3,000 samples.
  continues in 500 samples and the two branches check separately
  the preservation and removal of the partial file.
- Preview tests name the input extensions, the
  display budgets, sequences and new range
  The assertions maintain the expected position of the trigger,
  the peaks and the window duration.
  non-finite values, cutting edge settings and conversion data
  remain explicit in the appropriate fixtures.
- The directed analysis of these two units went from 90 to
  46 diagnostics. Qt and headless compilations passed 48 tests
  directed each, including export suites, preview and
  indexed replay. 690,668 bytes registered in ten scenarios
  instruments coincided before and after, including results
  CSV, AMR and TSV, publication status and preview windows.
  Evidence in `ctest-export-preview-fixtures-*.log`,
  `after-export-preview-fixtures-targeted.log` e
  `export-preview-fixtures-comparison.log`.

## Fixtures de FFT e cursores

- The FFT tests name the dimensions of the archived fixture, the
  selected region, window sizes and sampling rates.
  16 bytes step and 250 bank full scans
  4,000 bytes are defined in fixture. The signal coefficients,
  harmonic relations and tolerances remain explicit.
- Cursor tests name frequency, amplitude, moments of
  scan, gap position and conditions of the controller fixture.
  The assertions retain the expected analytical values and their tolerances.
- Clang-tidy has gone from 170 to 123 diagnostics in both units.
  The compilation Qt and 35 directed tests of FFT, cursors and DSP
  Evidence in `after-fft-cursor-fixtures-targeted.log` and
  `ctest-fft-cursor-fixtures.log`.

## DSP Fixtures and Mathematical Channels

- Pulse tests name the number of cycles and the amount
  of samples at high and low levels.
  space, the capacity of 300 samples comes from the very extension of the
  fixture. The expected work cycle remains explicit in assertions.
  The fixture of partial periods distinguishes the size of the capture and the
  period, duration of high level and signal levels.
  short for gaps, edges and unavailable frequencies remain visible.
- In mathematical channels, the tones and amplitudes describe the inputs
  the operations, and the reference and origin rates distinguish
  insufficient coverage interpolation. Overflow test uses the
  The results in watts, the indexes
  expected and the entire Qt interface codes remain explicit.
  [Mathematical Channels](math-channels.md)
- The directed analysis went from 151 to 118 diagnostics in both
  units. 41 Qt and 14 tests were passed headless. The comparison with `HEAD`
  expanded the new 34 constants after checking the literal types,
  confirmed the calculated capacity and verified the correspondence of the
  fixtures code tokens. Evidence in
  `after-dsp-math-fixtures-targeted.log`,
  `ctest-dsp-math-fixtures-*.log` e `dsp-math-fixtures-source-comparison.log`.

## acquisition standards, identification USB and simulator

- `DeviceInfo` defines Hantek 1008C identifiers and USB transport
  reuses the same values in `VENDOR_ID` and `PRODUCT_ID`.
  identification continues with the expected independent values.
  [Identification USB](../reverse-engineering/usb-protocol.md)
- `TriggerConfig::DEFAULT_PRE_TRIGGER_PERCENT` meets 50% standard
  device configuration, DTO de RPC and consultation of fees of the
  interface. `PEAK_RATE_PRE_TRIGGER_PERCENT` continues to express
  50% requirement for hardware peak mode.
- Track and rate tables keep explicit code pairs and
  value. The conversion and nominal excursion of the 20 V range share,
  Each one, its own value between the known case and the fallback.
  5,118 V of the 2.5 V range is the existing nominal value, while the
  multiplication by 4.095 codes results in 5,11875 V.
  100.000 Hz for unknown rate code has its own name.
- The simulator measures its configuration arrays by the number of
  `SampleBatch` positions and name the amplitude of a configuration
  standard synthetic and the initial period of the simulated generator.
- The comparison before and after covered all 256 values of type of
  each selector in the three conversion functions. 15,665 bytes of output
  coincided, including standard values, sizes and alignments.
  Compilation checked the field types. A second
  comparison confirmed the VID/PID and the 12 serialized bytes of the
  default trigger configuration. Evidence in
  `core-defaults-comparison.log` e `core-defaults-identity-wire-comparison.log`.
- Qt and headless compilations have passed. CTest has passed 81 Qt tests
  and 76 headless in the affected suites. Full collection registered 15
  unique diagnostics unless the previous measurement, eight of them in
  `core/types.hpp`. Evidence in `build-core-defaults-*.log`,
  `ctest-core-defaults-*.log` e `after-core-defaults.log`.

## History channels and preview buffers

- `history.block` and `history.range` validate the numbering of 1 to 8
  by `api::ANALOG_CHANNEL_SLOTS` before converting the number to
  index. Display buffers, offsets and encoder positions use
  the limit of RPC, with a build assertion because the loop
  fills through the positions of the batch of samples.
- History point limit keeps 1,024 bytes reserve
  by span for metadata and the set cost of six bytes of each
  The order of calculation and the global ceiling of the RPC
  permanecem iguais.
  [Service contract](local-service.md)
- The targeted analysis eliminated five unique diagnoses in the
  files changed. They passed 25 Qt and 23 tests headless.
  before and after registered 165,355 bytes identical to the 256 codes
  channel in both historical methods, four border cases
  and three preview formats. Evidence in
  `after-history-preview-limits-targeted.log`,
  `ctest-history-preview-limits-*.log` e `history-preview-limits-comparison.log`.

## ADC conversion of probe profiles

- `CalibrationProfile` reuses `core::MAX_RAW_ADC_CODE` to saturated
  the inverse conversion and detect thresholds outside the range.
  reverse continues to limit in `float` before truncation.
  trigger checks the track on `float` and applies the limit on `long`
  the result of `std::lround`.
- `NOMINAL_ZERO_ADC_CODE` brings the nominal zero of 2,048 counts in
  default profile and `make_nominal`. Factory coefficients
  continue coming from the EEPROM table and the format of the table continues
  explicit. The first allowed code remains `0` in both
  Sats are in place.
  [Calibration and probes](traceable-calibration-and-probes.md)
- The comparison before and after covered 295.214 finite inputs,
  including limits, values between codes, three tracks, inversion,
  both edges and zero gain with different offsets.
  5,313,928 bytes of codes, borders, saturation indicators and
  Evidence in `probe-adc-limits-comparison.log`.
- The Qt and headless compilations passed, and the CTest passed 82 tests
  Qt and 65 headless, including probe profiles, calibration and replay
  USB. Full collection recorded the removal of the five diagnoses
  Header, with 290 emissions less. Evidence in
  `build-probe-adc-limits-*.log`, `ctest-probe-adc-limits-*.log` e
  `after-probe-adc-limits.log`.

## Layout SET and telemetry units

- Reader names `0x24` bytes prefix, channel reference
  in `0x22` and the offsets of the checked fields in the payload of
  26 bytes. The fixed count of eight records integrates the SET layout.
  Import checks on compilation that the session may represent
  all of them. The signature and displacements of the little-endian
  they remain explicit, and the bytes after the section stay in the stream.
  [Layout SET](../reverse-engineering/legacy-formats.md)
- Telemetry names the minimum range of 1 ms and the splitters
  1,048,576 bytes by MiB and 1,000 samples by kSa. Calculation
  continues on `double`, including inclusive time comparison.
  The historical labels `MB` and `MB/s` continue on the lines of CLI.
- They passed 47 tests Qt and 46 headless.
  reduced 13 unique diagnoses. The comparison registered 28.182
  identical bytes in 494 cases SET and 21 telemetry cases, with
  Fixed session date and test times below, limit and above
  of 1 ms. Evidence in `after-set-telemetry-targeted.log`,
  `ctest-set-telemetry-*.log` e `set-telemetry-comparison.log`.

## LSREC index words and session identity

- Index uses `uint32_t` width when separating and recomposing
  timestamps, file offsets and sample offsets.
  displacements continue to operate `uint64_t` and the assertion of
  20 bytes of `StoredBlock` remains explicit and independent.
- Sequential and indexed readings name the divider in nanoseconds
  per second with the `double` type already used in conversions.
- Rotation names version and variant offsets on the identifier
  The hexadecimal masks remain explicit in both
  Bytes, preserving random bits outside these fields.
  [Formato LSREC](recording-format.md)
- They passed 95 Qt and 95 tests headless, including the search for timestamp
  with regression when crossing the border of 32 bits.
  and then produced 870 identical metadata bytes for 18 windows
  and verified version, variant and shared identity in both
  segments of each execution. The UUIDs of the two executions were
  independently generated. Evidence in `ctest-index-uuid-*.log`
  e `index-uuid-comparison.log`.
- Full collection of the 135 units recorded nine diagnoses
  Evidence in `after-index-uuid.log`.

## Export CLI Arguments

- The two DRC modes name the input positions, output option
  and destination. Verification requires five arguments, counting the
  executable. LSREC channel selection reuses
  `CAPTURE_CHANNEL_SLOTS`, compared to `unsigned` and
  external numbering from 1 to 8. The cache maintains conversion to `size_t`
  and the progress bar keeps 40 columns.
  [Reports and exports](reporting-and-export.md)
- The comparison between the two executables verified
  output, messages, progress and 13 files exported in 36 cases.
  Includes both DRC destination options, channel limits and the
  higher value of MiB represented by the cache and its successor.
  They passed 23 tests Qt and 23 headless, including the installation test.
  Both unit diagnostics have been eliminated.
  `export-cli-contract-comparison.log`, `ctest-export-cli-*.log` e
  `after-export-cli-targeted.log`.

## Convert Scope CSV and TSV legacy headers

- The nominal conversion of the Scope.exe and the verification of
  representability use the same `double` coefficients, in the same
  order of operations. The conversion return remains rounded
  for `float` and reverse verification continues to truncate.
  coefficients are of the observed export formula.
  Nominal conversion electrical remains open.
  [Nominal conversion](../reverse-engineering/legacy-formats.md)
- Exporter TSV names standard range of 1 μs and nine
  decimal places used when writing `#CLOCK`. Sample accuracy
  and the filling of short channels remain explicit.
- Byte a byte comparison confirmed 8.257.536 conversions, covering
  each `int16_t` code in all 14 leading positions and the nine
  scales, besides 8.259.426 representativeness checks.
  The 463 bytes of the text outputs also coincided.
- They passed 33 Qt and 33 tests headless.
  in parallel, lost the break window of the recovery test
  `StagingKillAndSafeRetry`. Serial repetition has passed the entire selection.
  The directed analysis recorded four unique diagnoses less.
  Evidence in `after-legacy-text-targeted.log`,
  `legacy-text-byte-comparison.log` e `ctest-legacy-text-*.log`.

## Search for recovery and buffers of containers C, D and E

- The search for synchronization of the D and E containers uses the same buffer
  from 64 KiB. Sequential search for frames from container C names the
  six minimum bytes of input to try to figure out the length
  from a frame. The D container names the 4,096 bytes off the reservation
  from the write buffer. The container And name the 64 bytes threshold
  to try to compress the directory and read the signature by its size.
- Reading and rebuilding batches reuse channel limit
  LSREC. Timestamp conversion maintains `double` splitter
  shared by the common decoder and the E. As reader
  masks and displacements of the two little-endian routines continue
  explicit and are the remaining ten diagnoses of the unit.
  [Advanced compression](../benchmarks/lsrec-compression-advanced.md)
- The directed analysis went from 21 to 10 diagnostics in the unit.
  43 tests Qt and 43 headless compression and integrity were passed.
  The comparison before and after confirmed 1,375,747 bytes identical,
  including containers generated, C decompression without table
  search and replay of D and E after inserting 70,000 bytes between chunks.
  Evidence in `after-compression-recovery-limits-targeted.log`,
  `ctest-compression-recovery-limits-*.log` e
  `compression-recovery-limits-comparison.log`.

## Chunk patterns, selection and cache in Arch E v2

- `ArchEV2Options` names the 64 KiB target patterns
  Chunk, 8 MiB for the limit and 256 KiB for the `stdio` buffer.
  The header layout names seven bytes reserved and maintains the
  96 bytes independent assertion.
- `ALL_ACTIVE_CHANNELS_MASK` identifies the `0xFF` selector in
  Standard readings, auditing and reconstruction.
  caching documents in the name that the inline capacity of 15 characters
  ID is a calculation hypothesis, dependent on string implementation.
  UUID version and variant offsets gain names and masks
  they remain explicit.
  [Advanced compression](../benchmarks/lsrec-compression-advanced.md)
- The comparison before and after confirmed 91,306,840 bytes identical
  in the container, in the reconstructed LSREC and in the results of readings with
  the default option and all 256 explicit masks passed 43
  Qt and 43 tests headless. Targeted analysis reduced 17
  unique diagnostics. Evidence in `arch-e-v2-defaults-comparison.log`,
  `ctest-arch-e-v2-defaults-*.log` e `after-arch-e-v2-defaults-targeted.log`.

## Zstd field widths and Pack12 filter limit

- The Zstd inspection names the signature widths of the field
  length in unknown frames, block header and block header
  optional checksum. The content size table keeps the
  Except for a byte for flag zero with single segment.
  dictionary keeps the local limit of 256 bytes and the output remains intact
  when entry is rejected by that limit.
- The Pack12 and Delta1Mod12Pack12 filters reuse the ADC limit of
  4.095 compared to `unsigned`. Nibbles, masks and
  displacements remain explicit in coding operations.
  The inclusion of the contract ADC added 17 duplicate emissions of
  The clipping eliminated three unique diagnoses.
  [LSREC Compression](../benchmarks/lsrec-compression.md)
- They passed 43 Qt and 43 tests headless. The comparison confirmed
  203.473 identical bytes in 16 header combinations and their
  prefixes, five dictionary capabilities and 131,072 entries
  two filters, covering the entire range of `uint16_t` in each.
  Evidence in `codec-wire-limits-comparison.log`,
  `ctest-codec-wire-limits-*.log` e `after-codec-wire-limits-targeted.log`.

## Signal parameters in the compression corpus

- The corpus names the reference rate of 200 kHz used for
  build waveforms. Rate recorded in metadata continues
  coming from the configuration. The mixture uses eight signal types and names
  the parameters of level, amplitude, noise and decay within the
  scenarios to which they belong.
- The nominal transformation of synthetic ADC shares zero and the
  scale in both directions.
  `core::MAX_RAW_ADC_CODE` with explicit conversion to `float`.
  Common seed multipliers continue to `unsigned long long`,
  and the displacements and multipliers of the SplitMix64 remain in
  The approximate Gaussian continues to consume six
  Uniform samples by call. Both crude noise tracks
  keep their own sequences.
- The corpus standard values identify the initial mask,
  the rate in the metadata, the block count and the seed.
  [Synthetic corpus](../benchmarks/lsrec-compression.md#32-synthetic-deterministic-corpus)
- The remaining 14 diagnostics of the implementation file cover
  the coefficients and displacements of the SplitMix64, the selection indexes
  in the mixture, the linear transformation from `[0, 1)` to `[-1, 1)`,
  the 12 bit mask, the seed mixers themselves
  `RandomNoise` crude and the fractions of the p95 and p99 percentiles.
- They passed 43 Qt and 43 tests headless. Targeted analysis reduced
  43 unique diagnostics. The comparison covered 73 recordings with 72
  combinations of 12 signals, two formats and three cadences using
  all eight channels, plus one recording with the default setting.
  Coincided 11,268,932 bytes after normalizing wall times.
  The original 292 CRCs of the headers and trailers were checked
  Evidence in `corpus-signals-comparison.log`,
  `ctest-corpus-signals-*.log` e `after-corpus-signals-targeted.log`.

## Widths of the column and recovery directory

- Readers and directory writers share widths
  2, 4 and 8 bytes field operations. Little-endian operations, bit of
  ZigZag signal and the last octete ULEB128 protective mask
  a comparison of 60 layout combinations,
  CRC policy and geometry confirmed 10,602 bytes identical,
  including encrypted directories and decisions for truncated entries.
- Arch D reuses the width of UUID LSREC. Arch E footer uses
  the signature size and options name the target of 64 KiB
  your own container. Layout assertions keep sizes
  The recovery report appoints the
  nanosecond divider and keeps the entire subtraction before
  conversion to `double`.
- Targeted analysis reduced ten unique diagnoses.
  45 tests Qt and 45 headless compression, integrity and recovery.
  Evidence in `after-columnar-widths-targeted.log`,
  `ctest-columnar-widths-*.log` e `columnar-widths-comparison.log`.
- of the remaining 88 warnings in the compression and recovery component,
  63 are in the bit operations of `arch_e_v2.cpp`, `codecs.cpp`,
  `columnar_meta.cpp`, `experimental_containers.cpp` e
  `reversible_filters.cpp`. Other 11 are in size assertions
  expected and 14 correspond to the explicit parameters and indices of the
  corpus documented above. These occurrences were maintained.

## Automotive detector thresholds

- CKP and CKP/CMP share the minimum of 200 detector samples.
  The analysis appoints the Hall classification limits, the tour
  minimum, tolerance and counting of repeated extremes to indicate
  Clipping. Phase calculation keeps the 720° of the cycle and the reference
  fixed 60 positions around for the result in tooth units,
  including on a 36-1 wheel. The average of the extremes of CMP maintains
  `0.5F` explicit. The guide records the relation thresholds between
  periods already applied by code (1,75 and 2,5).
  [Automotive analysis](automotive-analysis-pipeline.md)
- The legacy secondary ignition detector names the search window,
  minimum voltage and scale of eight divisions. Reutilizes the ceiling
  ADC in the calculation in `double` and at the limit of the results in counts.
  The analysis also appoints the time dividers and the hypothesis of
  two turns per spark interval when estimating RPM.
- The comparison before and after confirmed 28,826 bytes identical
  on diagnostic 183, including 60-2 and 36-1 wheels, the limits of
  input, the two polarities and conversion ADC legada.
  registered 27 unique diagnoses less.
- They passed 11 headless tests. With the manufacturer’s AMR enabled,
  27 Qt tests passed, including the real ignition. The test
  `InjectorRealAmr` reproduced the already documented error in
  `diag_real.valid`. Independent execution with Git and
  the current returned the same invalid report and 152.66 ms.
  Evidence in `automotive-detectors-comparison.log`,
  `automotive-vendor-injector-comparison.log`,
  `ctest-automotive-detectors-*.log` e
  `after-automotive-detectors-targeted.log`.
  [Previous execution with manufacturer AMR](clang-tidy-windows.md)

## Categories and channels of automotive diagnostics

- The presentation uses the same sorted list to display labels
  and filter the presets. The initial index continues to select all
  categories and indexes outside the list return empty.
  from the list is the interface contract and is independent of the values
  `DiagnosticCategory` numeric.
- Channel validation uses sample batch positions and maintains
  the indexes signed from 0 to 7.
  injector continues to be sent as `-1` when missing or
  out of the range. Preset limits the path to the bits of the
  mask and keeps fallback for CH1 when no bit is marked.
- The search for the catalog preserves the normalization of the ASCII range and
  of the UTF-8 sequences that begin in `0xC3` and are listed in the local table.
  The initial capacity of 50 procedures remains a reserve
  for the catalog vector.
  [Automotive Catalogue](automotive-catalog-guide.md)
- Byte a byte comparison confirmed 103,230 bytes identical
  12 category indexes, nine catalog queries, 312 calls
  diagnostic with verification of reading arguments and 1.024
  preset masks. Evidence in
  `automotive-presentation-comparison.log`.
- They passed 36 Qt tests, including the Qt Quick smoke test with
  software rendering, and five headless. Default execution
  jumped the two optional tests with AMR from the manufacturer, whose execution
  separate is registered in the previous section.
  reduced 11 unique diagnostics. Evidence in
  `after-automotive-presentation.log`, `ctest-automotive-presentation-qt-full.log` e
  `ctest-automotive-presentation-headless.log`.

## Input limits and units of DSP in presentation

- `FftProcessor::MIN_INPUT_SAMPLES` gathers minimum of 16 samples
  used by the processor, by scheduling the FFT, by the consultation of
  status and data source of controller. Floor size
  requested from the transform and the minimum configurable remain
  separated. The translateable message continues with the same text.
- The XY spectrum and analysis validate the channel by the number of positions
  `SampleBatch`. Window boundaries and spectrum scales
  follow the enums that already define the values received from the interface.
- FFT shares the 20 dB factor in amplitude formulas
  of peak and RMS and names the initial magnitude of the search for peak.
  Window coefficients and Nyquist's formula remain
  The cursors name the conversion factors and the
  limits of the units used in formatting.
  store the SI prefix factors in `float`.
- Comparison with `HEAD` confirmed 464,983 bytes identical
  288 cases of FFT, including the limit of 16 samples, null bin and
  almost null magnitudes, besides 23 cursor formats and 12 cases
  conversion of mathematical channel units. Evidence in
  `dsp-shared-limits-comparison.log`.
- Comparisons of 12 configurations in the spectrum and 12 in XY
  produced 1.640 identical bytes of source calls, states
  and messages, including attempts to select channels and options
  Evidence on `dsp-shared-limits-ui-comparison.log`.
- They passed 72 tests Qt and 22 headless, including the smoke test
  Qt Quick, FFT status unavailable and window reconfiguration.
  Full collection reduced 21 unique diagnoses. Inclusions
  Direct batch contract added 19 duplicate emissions
  of headers already inventoried. Evidence in
  `ctest-dsp-shared-limits-*.log` e `after-dsp-shared-limits.log`.

## Cursor patterns, reference color and Vpp scale

- The second cursor starts at 1 ms in the presentation engine and in
  new or no field persisted sessions.
  Now they use the same pattern, a recorded position, including zero,
  It continues to prevail in the reading of the sitting.
- The initial colour of the reference names the opaque white on its own
  RGBA format. `calculate_calibrated_vpp()` uses ADC limit
  12 bits as standard `int16_t` splitter and name the extension of
  eight divisions of the legacy calculation.
  by the caller keeps precedence, including in the invalid case.
  [Evidence of measurement](../reverse-engineering/behavior-corpus.md)
- The comparison before and after recorded identical 15,607 bytes,
  including 1.029 Vpp calculations, four session variations and
  default values of cursor and reference. Evidence in
  `dsp-scale-defaults-comparison.log`.
- They passed 57 Qt and 23 tests headless, including persistence,
  references replay and Qt Quick's smoke test. Evidence in
  `ctest-dsp-scale-defaults-*.log`. Full collection reduced five
  unique diagnoses, according to `after-dsp-scale-defaults.log`.
- The remaining 21 diagnostics in DSP code and automotive analysis
  are 19 coefficients, harmonics and window tilt factors
  of the FFT, the Nyquist factor and the average of the extremes used to calculate
  the threshold of the CMP. The values remain in the formulas so that they can
  to be compared with your definitions.

## Channel limits and pre-fire on acquisition

- `TriggerConfig::MAX_PRE_TRIGGER_PERCENT` centralizes 100% limit
  used by CLI, the USB backend and the RPC contract.
  50% required by Triggered mode at the 0 rate follows as a specific rule.
- `SampleBatch::CHANNEL_SLOTS` is the reference for the eight channels in
  history and `AcquisitionOptions`. The session checks, in compilation,
  the matching with the size of the vectors of tracks and probes of API.
- `REFERENCE_TONE_PEAK_V` gives name to the peak amplitude of 2.5 V from
  optional simulator reference. `BYTES_PER_MIB` and `MIB_SHIFT`
  explain the conversions used in the recording summary and indicator
  from the queue, preserving the text of CLI and the limit policy in bytes.
- Of the remaining 17 diagnostics, 15 are explicit entries of the tables
  The two factors `3.0` integrates the following:
  the square of a linear segment in the calculation RMS.

The new collection analyzed 135 units without errors. The comparison before
and after produced the same output codes and the same text in 81 cases of
CLI, of which 13 accepted and 68 rejected. Continuous reading returned the
same results in 56 border cases, covering the extreme channels, the
tolerance of a quarter sample and lots with gap. Windows builts passed and
the selected CTest passed on 59 cases with Qt and 58 headless. Four
simulated recordings also produced identical CSVs before and after, with
reference in CH1 or only active CH8 with limits of the 1.048.575 and
1,048,576 bytes queue. The queue summary showed the same 0 and 1 MiB at
their respective borders.

## USB Package Literals

52 diagnostics of `packets.hpp` remain at the points where the value can be
checked directly with the layout, table or corresponding formula.

| Events | Contrato |
| --- | --- |
| 11 | Measured rates of words per second and Triggered watch dividers, kept in the tables in each mode. |
| 15 | Reference depth in words and time factors of the AC command, according to the selected base. |
| 21 | Bit offsets and byte masks. The order of each field remains visible in packing. |
| 3 | Coefficients of the temperature sensor formula in volts, volts per degree Celsius and degrees Celsius. |
| 1 | Six-way physical width in the disposal of final scans into two Triggered bases. The condition preserves the observed width table. |
| 1 | According to byte `0x5A` poll A5, confirmed in catches. Byte function within firmware remains unknown. |

[Protocol and catch USB](../reverse-engineering/usb-protocol.md)

## Layout and calibration reading criteria USB

- The zero table uses `ANALOG_INPUT_CHANNELS`, the same geometry
  eight messages entries A2 and AA. Four offset groups
  precede the scale dividers from the word 32.
  amplitude has four groups of its own and begins the set of words
  high also in the word 32. Both offsets derive from the layout
  of the respective table. [Calibration tables](../reverse-engineering/usb-protocol.md)
- ADC offset ranges are inclusive. Zero reading
  accepts 1.500–2.600 and returns 2.048 outside that range.
  validity accepted 1.700–2.400. The ±20 V range has a gain filter
  own, from 0,8 to 1,25 in `float`. These limits describe criteria
  LibreScope. Its experimental origin continues without confirmation.
- Zero gain `float` numerators were named by track.
  amplitude routine numerators remain close to the formula and the
  group condition. The nominal table data remains in groups
  eight-word explicits. The two 8 bit displacements of
  Decoders are still at the side of little-endian operations.
- The analysis directed at four units recorded two diagnoses.
  in `calibration.hpp`, corresponding to these displacements.
  same four units produced 810 unique diagnostics both with
  `readability-magic-numbers` isolated with both check names
  enabled. The comparison before and after went through the 65.536 input codes of the
  table, alternated the channels, exercised the invalid groups and channels and
  produced 7.143.751 identical bytes of results.
  passed 66 cases with Qt and 55 headless, including replay and profiles
  Calibration.

## Editor Patterns and Generator Timer

- The B9 model and encoder use the same validation for three, five
  or eight tracks. `DigitalPattern::TRACK_SLOTS` records the eight bits
  available in the USB position and the backend uses all of them to activate
  or stop output. `GENERATOR_TIME_COMMAND_BYTES` identifies the six
  bytes of B9. Little-endian offsets and coefficients of
  The electrical effect of the
  argument B9 remains pending measurement.
  [Format and catch of the generator](../reverse-engineering/generator.md)
- Template reuses 1.440 limit editor positions in protocol
  and the vector length of initial `SquPattern` levels.
  `0xFF` masks remain explicit in the points that select the byte
  output of each word SQU.
- The square wave begins at 1 kHz, 40 positions and 50% active cycle.
  The preset generator limits the active cycle to 5–95%. The presets CKP
  share 1.000 RPM, 720 positions and an initial CMP phase of 90°.
  The pulse of a tooth occupies half the tooth itself, according to the
  `CKP_TOOTH_HIGH_DUTY_CYCLE`. The whole step and wave sequences
  use the standard rate of 200 Hz, while the half step rate in the editor
  usa 400 All three of them use ten cycles by default.
- The comparison before and after produced identical 657,950 bytes.
  the names and aliases of the presets, the active cycle limits, wheels of
  360° and 720°, the 65.536 template track validation entries
  and the 256 track values of B9 in time limits.
  also covered the SQU data, the division into packages and the calculation of the
  frequency. The CTest directed passed in 73 cases with Qt and 46 in
  Headless analysis in five units recorded seven
  occurrences in the model and protocol of the generator.
  the position masks and displacements of serialized fields.

This group completes the intentional occurrences of packages and calibration
described above, the nine literals in the backend and diagnosis USB, and the
three factors of the simulator's triangular equations and saw tooth. Among
the occurrences USB are the six-way width of the inspection ADC, the
representations of fields in bits, the ASCII borders, the `0x0BB0` count
observed at the start of the Scan and the initial period replaced when
confirming the configuration.

## LSREC default values and RPC client limits

- `CaptureChannelTransform` names the initial scale of 0.010 V by
  count and the initial zero of 2,048 counts.
  `float` and are part of the bytes of the v4 extension, including in
  positions that the recorder leaves with the initial values.
  indexed and exporter reader pattern uses
  `ALL_CAPTURE_CHANNELS_MASK`, derived from the eight channels of the format.
  [Write format](recording-format.md)
- `LSREC_BITS_PER_BYTE` also defines the displacement step of the
  Index little-endian and CRC fields in extension v5. The literal 32
  remaining in group LSREC cover eight independent checks of
  layout, 16 CRC IEEE, four
  positions and masks of the textual representation of the UUID and four
  binary version and variant masks in the creation of UUID.
  [Extension format](capture-rotation-and-manifest.md)
- The initial RPC configuration declares the `0x0f` mask for CH1–CH4.
  The initial wait for synchronous and asynchronous response is 5.000 ms.
  The verification cadence of asynchronous requests is 250 ms.
  The client reads up to 64 KiB per socket operation. The deadline change
  asynchronous via `set_timeout` and the explicit wait for `call_sync`
  The two remaining literals in the group remain independent.
  express the width of eight bytes accepted in the wire and the mask of the
  low nibble used when displaying a hexadecimal byte.
  [Local service](local-service.md)
- The comparison produced identical 810 bytes, covering the extension of
  standard transformation, segment identities with indices in the
  byte borders and the RPC default configuration request.
  The two versions rejected the corruption of each byte in the nine
  Exercised segment extensions. A local server without response
  verified the connection closure, the request cleaning
  pending and the standard and explicit deadlines on both customer routes.
- The analysis directed at seven units recorded 144 diagnoses
  unique with the two aliases enabled. The selected 130 tests
  with Qt passed. In headless, 127 of 128 passed in the first
  execution. `V5IntegrityAcrossByteBoundaries` reached the limit of
  30 seconds already observed in the previous round. The test passed in
  12,19 seconds when run alone in the same build.

## Grid centre and display strokes

- `WAVEFORM_CENTER_FRACTION` records the standard center used in
  zoom, pan and alignment of strokes with grid. Qt Quick
  holds `float` for the centreline vertices and `double` for
  viewport operations and XY mode. Widgets continue to use
  `double` in vertical positioning of traces and markers.
  Reuse the eight channels of `SampleBatch`.
- The fractions of the dashed segments of the grid and the firing line
  the shooting keeps 20 segments and the
  generator keeps widths of 1,5 px for tracks and for cursors.
  The default colour of the Quick grid is reused when applying opacity
  theme. In Widgets, the same shooting color is used in the line and in the
  marker. The 40 warnings remaining in these renderers are
  RGB components and opacity of local palettes.
- The selected 16 Qt tests passed, including Quick, Widgets and
  the generator. The directed analysis used the two aliases in four
  The comparison of geometry, materials and viewport Qt Quick
  produced 918,012 bytes identical in four grid styles, three
  themes, three intensities, two levels of firing and three presets of
  generator. Three Widgets captures produced 2,959,604 bytes of
  Identical pixels. Quick geometry was compared with a REF signal
  fixed, without depending on the lots issued by the simulator in real time.
  [Render Tree](qt-quick-migration.md)

## Geometry and initial controller values

- `ANALOG_CHANNEL_COUNT` derives from `SampleBatch` slots. Validation
  index, the limit of the mask USB, the palettes, the vectors
  service, replay loops and export start using this
  geometry or the size of the container itself. Interface continues
  presenting CH1–CH8, with internal indices of 0 to 7.
- `DEFAULT_HISTORY_BUDGET_BYTES` binds 32 MiB announced by
  interface to the initial local history budget. 512 points
  initials of the analysis window are updated when the
  acquisition data. Session configuration uses the default
  Trigger contract pre-fire. The probe scale, digits
  significant of the fee labels and the probe information band
  personalised keep their types and values.
- The standard image export values are 1.280 × 720 px.
  Reports have their own identifier for REF and maintain
  1 ms/div as metadata fallback. The base table remains
  expressed directly in seconds per division.
- The comparison before and after produced identical 70,806 bytes of
  initial values, channel settings, rate options and
  results of 12.384 mode, rate and mask combinations USB. The image
  exported by the Qt call with the standard arguments produced
  3,686,400 bytes of identical pixels.
- The selected 51 Qt tests passed, including interface, replay,
  historical, service, presets, sessions and reports.
  directed in six units left two diagnostics in the archives
  revised controller, both in initial color RGB components
  Channel.

## Table and cadence of Widgets window

- The table uses common identifiers for the seven headers and
  for the writing of measurements. The counting of batch channels also
  determines the lines, controls and position of the expansion line
  on the channel panel. The five voltage scales and six options
  of automotive categories keep the label next to the value or
  filtro aplicado.
- The window starts at 1.200 × 750 px and reserves 180 px for the table.
  The repaint timer keeps 33 ms and Single mode of the
  Widgets maintains the 150 ms window. The Ignition Legacy Routine
  keeps 100 counts synthesized by volt and calibration of
  10 V/div. 100 kSa/s is the fallback applied when the
  batch report invalid fee. The experimental origin of this
  Fallback remains unconfirmed.
- The comparison before and after produced identical 2,785 bytes of
  dimensions, headers, preset lists and replay measurements
  AMR controlled eight channels. Seven screenshots of the display covered the
  five scales and two invalid indexes, with 6,959,732 bytes of
  Identical pixels. The comparison also checked the mode stop
  Single in both versions.
- They passed 21 Qt tests of Widgets selection, presets and ignition.
  `IgnitionSecondaryRealAmr` was jumped due to lack of
  `LIBRESCOPE_VENDOR_WFM_DIR`. The targeted analysis in two units
  left zero diagnostics in the main window files.

## REF measurements, replay frames and recording options

- REF formatting names the unit limits and factors of
  conversion to `float`. Reading maintains abbreviations `s`, `ms`,
  `µs`, `ns`, `Hz`, `kHz` and `MHz`, with specific decimal places
  of each unit and the same measurement indicators not available.
- `BYTES_PER_MIB` is the integer factor used both in rotation by
  size as in disk reserve. Zero continues to disable the
  rotation by size and allowing an explicit zero reserve.
  A negative reserve continues to delegate the choice to the service.
  [Write options](local-service.md)
- Replay frames and display contract use the same vector
  statistics, sized by `SampleBatch` slots.
  conversion covers the eight channels and is done when the channel contains
  samples ADC and still has no samples in physical units.
  progress DRC and LSREC use the same nominal limit of 100% and save
  the arithmetic of each route.
- The comparison before and after produced identical 40,876 bytes.
  Covered 144 measurement settings REF at drive limits and
  validity, 450 combinations of write options and three frames
  eight channels with ADC data, physical data and empty channels.
- They've passed the 71 selected Qt tests, including replay after
  gaps, export, history, local service and references.
  The analysis in five units with both aliases left zero
  diagnostics in the archives of this stage.

## Generator cursors, Qt Quick and benchmark latency

- Generator cursors start at 20% and 80% of the default. Reading
  uses the 720° axis, with distinct conversions of time and frequency.
  Windows Segoe UI and Arial fonts use the same standard size as
  nine points in Qt Quick. Remain 42 components of color and opacity
  renderers and controller. The 16 base is explicit in the
  call that displays a hexadecimal USB option.
- The generator comparison produced 41.306 identical read bytes
  in six presets and 216 pairs of positions. It included positions above
  and below the cursor limits.
  Qt Quick was also identical before and after. They passed 23 tests
  Selected with Qt, including replay and generator service,
  and the 40 cases selected in headless.
- Recording benchmarks and IPC name the fractions p50, p95 and p99.
  The first selects `ceil(p × n) − 1` after sorting the samples.
  The second selects the closest integer to `p × (n − 1)`.
  The recording benchmark also identifies the argument position
  `--sync-on-close`. IPC uses the channel dimension of the RPC contract.
- Fourteen rejected invocations produced the same output code
  and the same messages before and after. The six LSREC files
  generated with Triggered, Roll and Scan passed the audit of CRC,
  The IPC tests by
  consultation and signature produced coherent tables and percentiles
  in both versions. Counts varied between some executions
  cronometradas.

## Pipeline and rendering benchmark loads

- The pipeline names the transients of the synthetic signals by height,
  period and width, the rate of 200 kSa/s for the steps of DSP and
  50 μs sketch in the XY chart. Recording and history provide
  your own rates to the sample generator. The signal to FFT
  uses the largest load list size, and the summary selects the
  first and last results of the same set of FFT.
- The Float32 and Raw16 profiles produced the same counters
  operations, bytes and samples in 26 loads per profile.
  excludes from these counts the timed observation of the simulator.
  The four LSREC files passed integrity check
  with 1,000 blocks each. Compared before and after, they were identical
  all bytes outside the opening and closing timestamps and
  CRCs that cover these timestamps.
- The render benchmark names the divisions and scale of
  Simulated display voltage. The Min/Max path uses two vertices
  by column of pixels, and both paths account for two
  The factors and fractions of percentiles
  keep the original types. The nine sample combinations and
  channels produced the same vertices counts.
- Diagnostic 24 remain in the pipeline and 27 remain in the rendering.
  They cover formatting of the report columns, entries
  of the load matrix, the ordering of the summarized results, the
  pool fixture fillout values and coefficients
  The three benchmark tests
  with Qt and the two headless passed.

## Initial values and session migration, RFC and SQU

- Channel vectors and session measurements and font validation
  analogs derive from `SampleBatch` slots. The source code 9
  the reference is still reserved for the document.
  pre-fired use the standard and limit of the trigger contract.
- Session names the initial geometry of the window and the values of the
  The digital positions occupy a byte by mask.
  Initial levels preserve the 16 word vector bits of
  SQU format. Validation maintains inclusive limits and requirement
  of integer numbers, with the selection of 3, 5 or 8 explicit tracks.
- A newly created RFC structure preserves 4,000 samples and zero
  2.048 nominal ADC counts. The SQU pattern continues to start with
  40 50 positions μs and eight tracks. Little-endian operations
  they remain visible in the encoders and decoders.
- The comparison before and after produced identical 5,218,484 bytes.
  Included the default document, 280 migration and validation entries,
  the compact and formatted JSON, the restored warnings and sections,
  in addition to RFC and SQU files at sample count borders
  or positions.
- The 49 tests selected with Qt and the 23 in headless passed.
  The targeted analysis in five units left, in the archives
  reviewed, two diagnoses in the list of track counts,
  four in the RFC offsets and six in the SQU bit operations.

## Standard values of reports and utility limits

- The default graph of the report uses 1.200 × 600 px. Data
  initials keep 100 kSa/s and 1 ms/div, and the channel grid drifts
  `SampleBatch` slots. The controller uses the same value
  initial time per division when a selectable base is missing.
  The raster image, CSV and the options map coincided before and
  then, including the export of eight channels.
- Publication of files tries up to eight directory names
  temporary. CLI differentiates the form of recovery
  verification with expected block count.
  of gaps converts timestamps from nanoseconds to seconds
  with the same factor in `double`. The comparison confirmed eleven
  rejected calls, two full session checks
  and the recovery of a session with a sequence gap.
- Driver validation calculates the numerical stretch by length
  of the prefix `oem` and the extension `.inf`. Eight names were compared
  in selection simulation, without installing the driver. IPC benchmark
  nominates the connection wait, the preview response deadline, the
  reading interval and the age factor of the frame. Versions
  previous and current delivered tables per consultation and signature.
- The remaining literal 22 of formats and utilities covers three
  independent layout checks AMR, 14 little-endian operations
  from RFC, SQU, SET and DRC, two entries in the session track list,
  two column widths in `amr_validator` and one part mask
  low byte in the diagnostic hexadecimal output USB.
- They passed the selected 71 tests with Qt and the 50 in headless,
  including driver selection validation, recovery, export
  and reports.

## Replay scenarios USB

- Fixtures name the size of 64 bytes of the package, the eight slots
  channel and temporal parameters used to assemble the scenarios.
  The generation of banks keeps the little-endian order and the filling
  specific to each scenario. The partial window specifies the width
  Six-channel physics, even when the application qualifies five.
- Expected bytes of commands and responses remain explicit.
  In lot 47, the reference tables come from the capture and the banks
  retain captured ADC values. Counts and tolerances
  the verifications remain independent of the backend code.
- Comparison of 24 scenarios played 2.181 transactions and 104.416
  identical bytes USB, including order and registered metadata.
  The scenario `RangeTiming` He's in the normal suite. 56 tests
  selected with Qt and 56 headless.
  `.work/tidy/numeric/usb-replay-scenarios-comparison/` e nos logs
  `ctest-usb-replay-scenarios-*.log`.
- The analysis with both checks reduced from 671 to 615
  the unique diagnoses in `tests/usb/usb_replay_test.cpp`.
  inventory is in `after-usb-replay-scenarios-targeted-unique.tsv`.

## Service and interaction flows in the Qt Quick smoke

- The configuration, transition and completion deadlines are local to
  boot scenarios, maintenance, generator reading, replay,
  Prior, single shot and recording. The preview keeps your range
  10 polling ms. The recording test continues applying 175 ms
  by the interface and checking the value in the controller.
- Touch checks preserve 44 px as the minimum size of
  controls and 48 px for session dialog actions. Both are
  measured at the coordinates of the Qt layout. The generator reading test
  uses 1.440 positions and eight tracks as independent reference.
  The SQU case keeps 25 μs in the input, 50 μs after editing and testing
  the rejection of position beyond the limit.
  synthetic and neighboring position checks remain visible.
  [Touch dimensions](consolidated-instrument-ui.md) · [Editor digital](digital-pattern-generator.md)
- Replay benchmark identifies the seed 42, the 128 attempts to
  search and the separate opening, search and export deadlines.
  measurement of frames keeps the heating of 1 s, the percentiles,
  the reserve of 120 records per second of test and, when activated,
  12 touches with 400 ms range.
- The comparison ran frames and tap 800×480 with a channel and
  1024×600 with eight. The two versions completed 12 touches by
  resolution and rejected durations of 0 and 121 s. Replay of six
  blocks made 108 effective searches in each version and exported the same
  2,340 bytes of CSV, with 159 sample lines.
  source expanded the constant 42 and checked the sequence of tokens.
  The logs are in `.work/tidy/numeric/quick-workflows-comparison/`.
- The analysis directed with the two checks went from 390 to 300
  unique diagnostics in the file. The inventory is in
  `after-quick-workflows-targeted-unique.tsv`. The five tests
  selected from Qt Quick, service and software rendering
  passed. Data fixtures
  legacy and LSREC, rendering tolerances and assertions of
  cursor conversion continue in the revision queue of this file.

## Contracts exercised by the local service test

- The scenario masks name the enabled channels.
  local shooting keeps its base index zero and remote firing
  keeps the voltage, the percentage prior to shooting and numbering
  channel used in RPC. IDs and USB table rates, selections
  invalids and the tolerances of comparisons remain explicit.
- The budget of 256 KiB is the same in the configuration, in Qt reading
  The test also distinguishes the request.
  invalid 513 MiB, waiting for budget update, a
  observation of an idle service and the configuration deadline. The page
  partial keeps the displacement of 17 samples. The case of CRC names
  the lengths of 64 and 36 bytes of the headers and the offset of 24
  bytes of the payload size field. Fixture still inverts a
  first byte bit of the second payload and save signature
  `LSGAP01` explicitly in the case of terminal gap.
  [RPC history and preview](local-service.md) · [Layout LSREC](lsrec-v2-integrity.md)
- The waveform reference preserves 512 preview points and
  distinguishes Triggered block from 4,000 samples from Roll window with
  four blocks of 1.000. The Roll case uses a tone of 1 kHz, separates the
  FFT size of the effective window and still checks bit by bit
  analysis data against the saved file. Tolerance at Hz and
  expected amount of bins remain explicit.
- The test distinguishes the standard flush from 250 ms, 175 ms overrids
  in Single and reserve scenarios and the 200 ms flush in case of
  queue discard. The disk reserve value remains large
  enough to exercise rejection without publishing files.
- Targeted analysis reduced from 169 to 80 unique diagnoses
  in the file. The remaining literals include data and markers of
  Fixtures, dimensions and verification tolerances, IDs of fees,
  channel indexes and unique scenarios parameters. Comparison
  expandiu 32 constant and checked 14.669 Tokens, they've passed the 25
  selected tests of protocol, Quick integration and local service.
  The context of each remaining occurrence is in
  `after-local-service-fixtures-remaining.tsv`. Targeted inventory,
  the source comparison and the test log are in `.work/tidy/numeric/`.

## Measurement signals and compression corpus in the tests

- Measurement fixtures identify the sampling rate, position
  the transitions, the extension of each window and the slope of the ramps.
  The linear ramp preserves 0.4 V per sample. The pulse width case
  maintains asymmetric ups and downs and the triangular case maintains the
  invalid sample after the DC snippet. RMS references, width,
  useful cycle, period and tolerances remain explicit in the
  assertions. Small vectors and saturation ADC values
  remain as fixture data.
- The compression cases identify the contiguous and sparse masks,
  the blocks and samples by corpus channel, the targets in bytes of
  each architecture and budget of 8 KiB of rotation.
  reuse the already declared rate and width for your fixture.
  cases of entropy, corruption and metadata keep the seeds, masks
  bits, bytes of mutation, synthetic vectors and CRC checks.
  Comparer test names the length of 200,000 bytes and the
  index of difference, preserving the filling formula.
- The analysis directed with the two checks went from 171 to 134
  occurrences in measurements and 147 for 99 in compression.
  source reexpanded constant 36 in each file and checked
  3.839 and 15.033 tokens respectively. They passed 65 Qt and 43 tests
  headless, including measurements, compression and integrity.
- Ten compression cases passed with each of the executables before
  And then three artifacts added 200,103 bytes identical.
  Input LSREC files coincided after fixing timestamps
  opening and closing and recalculating the two corresponding CRCs.
  The original CRCs have been validated before normalization.
  Crude recorded 78 differences between executions.
  Standard files cover verified entries. Results
  per file stay in `.work/tidy/numeric/measurement-compression-fixtures/`.

## Fixtures do gerador digital

- In the USB upload, `TWO_CHUNK_PATTERN_POINTS` identifies the input of
  63 positions crossing the border of 62 states by B8.
  `INITIAL_PERIOD_US` and `UPDATED_PERIOD_US` identify arguments
  of 50 and 100 μs of the scenario that requires the second upload to send only
  B9. The expected bytes, including the little-endian B9 counter,
  remain explicit. [Generator protocol](../reverse-engineering/generator.md)
- The BA read fixture distinguishes the 64 bytes response size,
  the two byte count on the header and the 62 positions of the first
  Package. Entries with 40 and 127 positions exercise reading of a
  and from various packages. Truncated continuation has 63 bytes.
  have been declared locally, independent of the decoder.
- In the editor, the named parameters distinguish the track, the point of
  beginning and width of the pulse.
  Expected counts of 58 and 35 pulses remain explicit.
  SQU uses the module of the number of states of a byte and maintains the
  2,926 bytes independent assertion. Test waits continue
  in 6.000 ms for condition and 20 ms between queries.
- Targeted analysis with LLVM 23.1.3 issued 130 and 92 diagnostics
  unique in both files before the change, and 108 and 81 after.
  Both checks were enabled. Each occurrence was counted one
  Once, even when the diagnosis named the two checks.
  the deduplicated total dropped from 348 to 315, with 119 repetitions in both
  the collections. This measurement uses two files of the current build Qt, with the
  calibration in progress, and is separated from the previous integral balance.
  Build Qt completed and 17 generator tests and digital patterns
  The logs are `generator-tests-before.log`,
  `generator-tests-after.log` e `ctest-generator-tests-qt.log`.

## Fixtures of USB packages and calibration tables

- The vectors of the B5/B6 and F7/F8/FA readings continue byte to byte.
  The test site constants name the length, the seat
  complete and to the displacement of the last bank of amplitude.
  zero banks total 128 bytes. In the amplitude table, 128 bytes
  mark the start of the response of FA and 184 bytes are the total extension.
  The zero captured from CH1 in the range of 20 V continues on 2,005 counts.
  The scenario applies 100 difference counts and a 10× tip,
  maintaining the expected stresses in the assertions.
  [EEPROM Readings](../reverse-engineering/evidence-log.md#evidence-ev-013-reading-eeprom-calibration-tables-0xb50xb6-and-0xf70xf80xfa)
- The fixtures of Roll and Scan distinguish the word that completes a
  odd width and the Roll's unique auxiliary word. References
  independent of 4.012 palavras/s in Roll and 800 palavras/s in Scan
  come from the description of the protocol. Filling and line bytes
  truncated are next to vectors. [Continuous modes](../reverse-engineering/usb-protocol.md)
- B8 payload of 62 positions and 62 first response positions
  BA have separate local statements. In BA, the capacity results
  64 bytes of response minus the two bytes of length.
  border cases, hexadecimal vectors of capture, counting
  expected samples and the bytes of ACKs remain explicit.
  [Generator protocol](../reverse-engineering/generator.md)
- Targeted analysis with LLVM 23.1.3 dropped from 78 to 66 occurrences
  `protocol_test.cpp` and 42 for 17 in `calibration_test.cpp`.
  With headers, are 198 for 161 unique occurrences, with 72
  repeats in both collections. The two checks issue a single warning
  by occurrence in this cut. The remaining occurrences include
  saturation and corruption values, package bytes, ADC codes
  synthetics, lengths and index of border fixtures.
  The 28 directed tests passed on build Qt Windows and Linux
  via WSL2. The logs are `protocol-fixture-review-before.log`,
  `protocol-fixture-review-after.log`,
  `ctest-protocol-fixture-review-qt.log` e
  `ctest-protocol-fixture-review-linux.log`.

## RPC Fixtures and History View

- In the RPC codec tests, the 1.234 seed, the 20.000 inputs and the
  96 bytes limit identify the data deterministic scenario
  The invalid frame keeps the version byte in the 4 offset,
  the type in the 5 offset and fills the four bytes length to
  from the 16 offset. Fixture declares these offsets separately
  parser. The limit of 2 bytes exercises the rejection of payload from
  4 bytes by mount. [Binary framework](rpc-refactoring.md)
- The preview test uses a 4.000 sample window divided into
  1.000 and 3.000. The size limit is expressed in bytes of samples
  float32, bytes of u32 indexes and a budget of 1,024 bytes for
  fixture metadata. The equality of size between a float and a
  index belongs to independent fields. In history, the same
  sequence associates the available page to its entry in the range.
- The little-endian reference vectors, the expected IDs, the bytes
  malformed and synthetic return values continue
  explicit. LLVM 23.1.3 registered 35 for 24 occurrences in
  `rpc_wire_test.cpp` and 36 for 28 in `rpc_contracts_test.cpp`.
  With the headers, are 91 for 72 duplicated occurrences and a
  repeat in each collection. 11 tests passed on Windows build and
  on Linux via WSL2. The logs are `rpc-fixture-review-before.log`,
  `rpc-fixture-review-after.log`, `ctest-rpc-fixture-review-qt.log` e
  `ctest-rpc-fixture-review-linux.log`.

## Memory Fixtures and Competition in History

- The budget scenario of 512 KiB identifies the rate of 100 kSa/s,
  the cadence of 10 ms blocks, the eight channels of 1,000 samples
  and the query limited to 16 blocks. The competition test uses
  200 kSa/s and 500 blocks samples spaced by 5 ms. The cadence
  publication is a parameter separated from the duration of the samples.
  Also appear named the 3.000 produced blocks, the yield
  each 100 blocks and the reading sizes of the two consumers.
- Recycling scenario distinguishes 64 eight channel blocks with
  4,000 samples per channel of the following blocks of a channel with
  1,000 samples. The assertions maintain the last expected sequence
  of 163 and the lower limit of 90% of the estimated capacity.
  scenarios with blocks retained by readers maintain the budget of
  1 MiB and name the sizes of each publication.
  Minimum cost of 1,000,000 bytes for the highlighted block continues
  explicit. [History accounting](local-service.md)
- LLVM 23.1.3 registered 81 for 58 occurrences in
  `tests/acquisition/block_pool_test.cpp`. With the headers, they are
  153 for 130 occurrences, without repetitions in both collections.
  The 13 tests passed on Windows build and Linux via WSL2.
  The logs are `history-fixture-review-before.log`,
  `history-fixture-review-after.log`, `ctest-history-fixture-review-qt.log`
  e `ctest-history-fixture-review-linux.log`.

## Acquisition, cancellation and replay Fixtures AMR

- The wait for a change of state has a five-second deadline and
  The waiting for the first poll
  Shooting is two seconds out.
  your simulated clock in 100 ms per poll. These ranges belong
  to the test scenario and remain independent of the backend times.
- Synthetic Flow Recovery Uses Six Byte Lines in Roll
  and four in Scan, ten samples per channel before and after the gap
  and a reading starting in the last sample prior to the gap.
  The opcodes, the expected ADC words, the sequence numbers
  confirmed and the CSV markers remain explicit.
- The Triggered PCAP window has eight channels, 16 bytes per line
  and 250 samples from each channel per seat.
  reconstituting each little-endian word and checking 500
  channel samples. The simulator distinguishes the batch Roll from 1.000
  samples and the 16 samples of the file AMR triangular.
  stop, 750 ms is the stop latency limit and 900 ms is the
  lower limit of range between Roll batches.
  [Window geometry USB](../reverse-engineering/usb-protocol.md)
- LLVM 23.1.3 registered 35 for 25 occurrences in the machine test
  of states and 6 for 2 in the simulator test.
  are 148 for 134 unique occurrences, with 20 repetitions in
  each collection. 22 tests passed on Windows build and Linux
  via WSL2. Logs are
  `acquisition-fixture-review-before.log` e
  `acquisition-fixture-review-after.log`,
  `ctest-acquisition-fixture-review-qt.log` e
  `ctest-acquisition-fixture-review-linux.log`.

## Fixtures of durability, recovery and queue memory

- The test files have eight channels, 100 float32 samples by
  channel, rate of 50 kSa/s and timestamps spaced by 20 ms.
  Independent offsets use 64 bytes file header
  and 3,236 bytes blocks (36 header and 3.200 payload).
  The CRC block is in the 32 offset and the host timestamp in the
  12 offset. Mutations maintain the same bytes and positions.
  [Formato LSREC](recording-format.md)
- The historical case `FaultTruncationMidBlockHeader` cuts 15 bytes
  At the end of the last payload, this case covers a truncated payload.
  The other cut removes 500 bytes. The case that zeros the timestamp
  also invalidates the CRC of the block as the header enters the CRC
  since V3. Its assertion confirms that recovery returns blocks
  valid, without isolating the time validation.
- In the queue tests, the load dimensions separate the blocks into
  Wait, active channels and channel samples. Checks
  follow the bytes in transit and the bytes retained after
  drainage. In the test with slow preview, the 512 points window
  is independent of the 500 points per channel produced in each
  block. In the repeated budget test, each cycle waits ten
  refusals before drainage and uses 4,000 points per channel.
- LLVM 23.1.3 registered 31 for 12 occurrences in
  `capture_durability_and_faults_test.cpp` and 43 for 37 in
  `recording_queue_control_test.cpp`. With the headers, they are 177
  for 152 unique occurrences, with 48 repetitions in each collection.
  The 30 tests passed on Windows build and Linux via WSL2.
  The logs are `durability-fixture-review-before.log`,
  `durability-fixture-review-after.log`,
  `ctest-durability-fixture-review-qt.log` e
  `ctest-durability-fixture-review-linux.log`.

## Automotive and Plan Analysis Fixtures XY

- The synthetic secondary ignition uses 100 kSa/s. The charge starts in
  200 index, shooting occurs in 500, burning ends before
  650 index and the oscillatory stretch goes to the exclusive 750.
  The CKP wheels distinguish positions around and teeth present.
  The 60-2 wheel has 60 positions and 58 teeth, while the 36-1 has
  36 positions and 35 teeth. RPM conversion uses 60 seconds
  per minute. RPM acceptance limits, voltage and time
  continue as independent references in the assertions.
  [Automotive analysis](automotive-analysis-pipeline.md)
- Injector fixture uses 50 kSa/s, 13.8 V power supply and
  injection between the 250 and 400 indices. The first value
  The three values of the peak and
  the expected limits remain explicit.
- In the XY plane, the cases of Lissajous use a tone of 50 Hz.
  Tests identify the common amplitude of signals and angle
  intermediate in radians. In integration, amplitudes of
  voltage and current are constants with different units.
  Expected phases in degrees, tolerances, point values
  in the gaps and test samples remain independent.
  [Plano XY](xy-mode.md)
- The collection LLVM 23.1.3 has gone from 79 to 57 occurrences in
  `automotive_analyzer_test.cpp` and 75 for 50 in
  `xy_plot_test.cpp`. With the headers, are 273 for 226
  unique occurrences, with 119 repetitions in each collection.
  In build Qt Windows, passed the 18 standard cases that they executed
  the assertions. The two optional AMR were executed separately:
  ignition passed and injection failed `diag_real.valid` assertion
  before and after. XY auxiliary macros write log failures,
  then the verification included the detailed output and confirmed the
  no such messages. Logs stay in
  `analysis-fixture-review-{before,after}.log`,
  `ctest-analysis-fixture-review-qt.log` e
  `ctest-analysis-fixture-vendor-{before,after}.log`.

## Sessions and reports persistence settings

- In the session, the 720 positions CKP determine both the count
  serialized as the length of the pattern. Fixture reuses
  the initial level vector already used in the session with import SQU.
  The reference preserves the gap index and the extent of
  40,000 samples, with independent rate checks, of the
  the final sample and output of the generator switched off.
  3.000 and 8.000 ms belong to the beginning and end of the process
  son. The timestamp of 9.007.199.254.740.993 ns is above
  `2^53`, so the test checks its exact preservation
  after serialization and restoration.
  [Session persistence](session-persistence-and-migration.md)
- In the report, the default set has 2,000 points to 100 kSa/s.
  1 kHz and 500 Hz square wave have amplitudes
  and own geometry. The pixel inspection window distinguishes
  the margins of the graph, the indentation of the edge and the margin of eight pixels
  around the midpoint. CSV fixture identifies limits
  time between samples and the rate of 2.4 MSa/s, preserving the
  timestamps expected as text to check rounding.
  [Reports and exports](reporting-and-export.md)
- LLVM 23.1.3 registered 98 for 88 occurrences in
  `session_document_test.cpp` and 97 for 72 in
  `report_generator_test.cpp`. With the headers, are 314 for
  279 unique occurrences and 119 repetitions in each collection.
  The 21 tests passed on build Qt Windows. Logs are
  `presentation-fixture-review-before.log`,
  `presentation-fixture-review-after.log` e
  `ctest-presentation-fixture-review-qt.log`. Joint rerun
  of the six presentation groups already reviewed obtained 56 cases
  approved and two optional AMR jumped. Detailed output was
  in `ctest-presentation-checkpoint-qt.log`, no messages from
  XY auxiliary assertion failure.

## Reference fixedtures and measurement corrections

- The captured reference uses 2,000 samples to 100 kSa/s, tone
  1 kHz and 2 V amplitude. The host timestamp above
  of `2^53` and the duration of the gap are identified in
  nanoseconds. Frequency assertions, Vpp and extremes
  keep explicit reference values.
- The RFC recording test distinguishes the gap index, the
  amount of points and the ramp tour in volts.
  independent verification continues requiring 2,008 bytes,
  including eight header and two per sample.
  reuse `CursorEngine::REFERENCE_SOURCE_INDEX` for
  select the reference and maintain the assertion of the 9 index.
  [RFC format and reference cursors](reference-trace-rfc.md)
- In the measurement tests, the sinusoid after the initial minimum uses
  period of 100 samples and amplitude of 500 counts.
  The ignition distinguishes the start of the ramp, the 150 samples
  of the burning line and the 100 of the final oscillation.
  V/div display scales and result tolerances
  physical remains explicit in the verifications.
- LLVM 23.1.3 registered 62 for 36 occurrences in
  `reference_trace_test.cpp` and 52 for 28 in
  `measurement_corrections_test.cpp`. With the headers, they are
  237 for 187 unique occurrences, with 119 repetitions in each
  collection. The 22 reference tests, measurement corrections and
  cursors passed in Qt Windows. In the rerun of the set
  headless on WSL2, 328 tests passed and locality test
  with decimal comma was skipped. Logs are
  `reference-fixture-review-before.log`,
  `reference-fixture-review-after.log` e
  `ctest-reference-fixture-review-qt.log`. Headless suite
  is in `ctest-reference-checkpoint-linux.log`.

## Break Replay in Roll, Scan and Triggered

- In the interrupted reading of Roll and Scan, the query announces
  128 bytes and the second drainage returns only 32. The test
  check the complete lines of the first drainage and the bytes
  Not yet published. In the two-channel roll, each sum line
  six bytes, with an auxiliary field after the two samples.
- The Roll Stop Test compares a 64 bytes package with
  72 bytes aligned to the end of a line after the second drainage.
  In Scan, the query announces 62 bytes to exercise a line
  Partial. In shooting, the replay distinguishes the short response from
  second full package bank and name the first sequence
  The table numbers and the expected ADC values
  They're still explicit. [Acquisition protocol](../reverse-engineering/usb-protocol.md)
- In the targeted analysis with LLVM 23.1.3 and the two checks,
  `usb_replay_test.cpp` has gone from 697 to 690 occurrences.
  With the headers, are 772 for 765 unique occurrences.
  collection part of the tree that already includes calibration tests
  Manual. Logs are `usb-stream-fixture-review-before.log`
  and `usb-stream-fixture-review-after.log`. 28 replay tests
  passed on Windows and Linux via WSL2. The comparison
  instrumented of the five modified cases confirmed equality
  of 152 transactions and 1,305 bytes USB, with frame numbers,
  The records and comparator are
  `.work/tidy/numeric/usb-stream-fixture-comparison/`.
  tests are in `ctest-usb-stream-fixture-review-{qt,linux}.log`.

## Fixtures Qt Quick cursors, export and recovery

- The CSV clipping uses five samples to 1 kSa/s. The selection of
  1,5 to 3.5 ms requires the corresponding lines to 2 and 3 ms.
  The selection of 20 to 30 ms exercises interval error without
  samples and preservation of the previous CSV.
  corresponds to the CSV item in the QML selector, and the expected CSV
  remains explicit in the verification.
- Conversion of cursors checks round trip to coordinates
  Standardized with `1e-4` tolerance.
  voltage continues in 0.01 V and expected values in volts
  The forceps gesture identifies
  at the initial half distance of 24 px, the step of 10 px and
  20 ms between events.
- Integration with the service separates the time limits for prior notification,
  recording, maintenance, single firing and shutdown.
  Session recovery uses a cut header in 32 bytes.
  The binary LSREC replay fixture keeps the header, the
  two blocks of 4,000 samples and incomplete tail.
  lengths of 60 and 32 bytes correspond to prefixes
  the file header and block used by CRC.
  [Formato LSREC](recording-format.md)
- LLVM 23.1.3 registered 300 for 281 occurrences in
  `quick_smoke_test.cpp` and 27 for 6 in
  `quick_service_integration_test.cpp`. With the headers, they are
  455 for 415 unique occurrences, with 47 repetitions
  in each collection. The five tests passed in the built Qt Windows,
  including software rendering smoke and all three
  The logs are `quick-fixture-review-before.log`,
  `quick-fixture-review-after.log` e
  `ctest-quick-fixture-review-qt.log`.

## Asynchronous FFT Fixtures and Math Channel Inputs

- In FFT, the test places the tone in the coherent bin 20 and
  requests envelopes of 16 and 32 columns.
  of magnitude, Nyquist and density of the envelope follow as
  explicit references. The case of spectral leakage measures
  the 15 peak bins. The unavailable rate test has a window
  1,024 samples, 0,1 rad phase advance per sample and
  Wait up to ten seconds for the pending calculation.
- The Nyquist window distinguishes the 256 input samples,
  the 512 points transform and the gap in the 128 index.
  Frequency, duration and number of bins
  expected keep the expressions independent.
  reconfiguration, the tone has period of 64 samples.
- The mathematical channels identify the inputs in V, mV and A,
  the denominator almost null, the displacement of the ramp and the operating
  finite that causes overflow in multiplication.
  infinite, zeros with signal and expected outputs remain
  visible in fixture. [Mathematical Channels](math-channels.md)
- LLVM 23.1.3 registered 68 for 60 occurrences in
  `fft_integration_test.cpp` and 77 for 68 in
  `math_channels_test.cpp`. With the headers, are 264 for
  247 unique occurrences, with 119 repetitions in each collection.
  The comparison with `HEAD` re-expanded constant 20 and checked
  10.014 tokens from C++. 42 registered tests from FFT, channels
  mathematicians and DSP passed on Windows. The function
  `test_division_does_not_count_missing_numerator_as_zero_division`
  It lacks registration on GTest and stays off count.
  The logs are `dsp-fixture-review-{before,after}.log`,
  `dsp-fixture-review-token-comparison.log` e
  `ctest-dsp-fixture-review-qt.log`.

## Summary of pipeline and rendering benchmarks

- The pipeline summary begins to locate the medians of A−B
  and XY by the index captured at the beginning of each load.
  continues to select the same four loads, including
  A−B with 50.000 and 250,000 samples.
  and the character limits of the numbers were named.
  Existing widths remain identical, including
  the different title widths and value in the renderer.
- Comparison of torques confirmed 26 loads in Float32
  from a channel and eight-channel 26 in Raw16, with counters
  The four LSREC passed the 1.000 check
  blocks. Binary comparison ignored opening timestamps
  and closing and the respective CRCs. The nine renderer loads
  They kept the same vertices counts.
  it also confirmed the offsets of the securities and the positions of the
  medians in the pipeline summary against JSON of the same execution.
- LLVM 23.1.3 registered 24 for four occurrences in the pipeline
  and 27 for five in the renderer. With the headers, are 158 for
  116 unique occurrences, with 17 repetitions in each collection.
  The remaining occurrences include the explicit matrix of loads,
  the elementary coefficients of the senoid and median and
  buffer fill values.
  benchmark passed on Windows, and both pipeline profiles
  passed on Linux via WSL2. Logs are
  `bench-fixture-review-{before,after}.log`,
  `benchmark-summary-comparison.log` e
  `ctest-bench-fixture-review-qt.log` e
  `ctest-bench-fixture-review-linux.log`.

## SQU, RFC binary fixtures and LSREC integrity

- The SQU round trip identifies the 125,5 μs step, the extension
  from 60 positions, the alternate track to the exclusive 58 position
  and the high level track in the first 30 positions.
  RFC, 512 is the amount of samples, 2.048 is the zero ADC, and
  the senoid has 500 counts amplitude and 64 period
  samples. Little-endian bytes of headers and their
  Expected sizes remain explicit.
  [Formatos legados](../reverse-engineering/legacy-formats.md)
- In LSREC, four-channel fixtures distinguish the rate
  aggregate 100 kSa/s and 25 rate kSa/s per channel.
  timestamps have 10 ms step, regardless of the calculated duration
  payload. The inversion case inserts a lower timestamp and
  recalculate the CRC to exercise the order check.
  The truncation fixture removes 100 bytes from the end of the file,
  including the trailer. CRC validation uses offsets
  de 0 to 7 bytes and loads of 0 to 64 bytes. The polynomial IEEE
  remains written in the independent reference calculation.
  [Formato LSREC](recording-format.md)
- In the production code, the remaining literals audited in
  AMR, RFC, SQU, DRC and SET express the sizes of the assertions
  layout, little-endian displacements of 8 and 16 bits, or
  the mask of a byte. The three sized generator accepted
  in sessions (3, 5 and 8 trails) continue to be grouped in their own
  Predicated. The two widths in the AMR validator belong to
  presentation of the output text.
- LLVM 23.1.3 registered 54 for 46 occurrences in
  `legacy_formats_test.cpp` and 48 for 26 in
  `lsrec_integrity_test.cpp`. With the headers, are 168 for
  138 unique occurrences, with 21 repetitions in both collections.
  Reexpansion checked the type of literals and 17.745 tokens
  C++ after expanding constant 24. 31 tests passed
  on Windows and Linux via WSL2. Logs are
  `binary-fixture-review-{before,after}.log`,
  `binary-fixture-review-token-comparison.log` e
  `ctest-binary-fixture-review-{qt,linux}.log`.

## Indexed recording and replay borders

- The fixture Raw16 distinguishes 1.000 palavras/s aggregate from
  500 amostras/s per channel. It uses the `0x81` mask for
  CH1 and CH8, the last valid ADC count (4.095), one
  count out of range (4.096) and central count (2.048).
  In advance, the 10× attenuation and the display offset are
  independent of the ADC codes used as input.
- In the pre-resumption, the host timestamp, the instant of
  arrival and the duration of the gap are named in nanoseconds.
  The number of blocks, sequence indices and values
  the expected voltage remains explicit in the verifications.
- The index extremes test places the peaks in the samples
  16.383 and 16.384 on opposite sides of a reading border
  from 64 KiB to Float32. The window uses a cache budget from
  4,096 bytes. In the partial scan fixture, the blocks have 64
  samples per channel and only the second includes tail ADC.
  peak indices in multisegment replay and size of
  first block in the timestamps test are also named.
  [Reading and integrity LSREC](recording-format.md)
- LLVM 23.1.3 registered 51 for 36 occurrences in
  `capture_recording_test.cpp` and 35 for 27 in
  `indexed_capture_replay_test.cpp`. With the headers, they are 193
  for 170 unique occurrences, with 49 repetitions in the two
  collections. Reexpansion of the constant 22 confirmed 21.484
  equivalent tokens. 38 tests passed on Windows and
  Linux via WSL2. Logs are
  `capture-replay-fixture-review-{before,after}.log`,
  `capture-replay-fixture-token-comparison.log` e
  `ctest-capture-replay-fixture-review-{qt,linux}.log`.

## Pack12 groups, bit plans and column varint limit

- `PACK12_SAMPLES_PER_PAIR` e `PACK12_BYTES_PER_PAIR` descrevem
  the two samples stored in three bytes.
  the buffer and the advancement of the two cursors.
  explicit show where each nibble falls and which fill bits
  must be zero when the count is odd.
- Raw16 and Float32 filters reuse `SAMPLES_PER_PLANE_BYTE`
  in the division that locates byte and the rest that locates bit.
  division and the rest by eight operate on the same index without signal
  the previous displacements and masks.
- In the column directory, `SIGN_BIT_SHIFT` follows the magnitude width
  of `int64_t` in ZigZag. Varit derives the last displacement and the
  `uint64_t` and `VARINT_PAYLOAD_BITS` width bytes limit.
  `LAST_U64_VARINT_OVERFLOW_MASK` deletes the single payload bit that
  The rule of continuation remains expressed by
  `VARINT_CONTINUATION_BIT`. Explicit little-endian offsets
  indicate the selected byte in each operation.
- LLVM 23.1.3 registered 28 for 26 occurrences in
  `reversible_filters.cpp` and 14 for 12 in `columnar_meta.cpp`.
  With the headers, were 86 for 82 unique diagnostics, with 17
  repeats in each collection. 22 compression tests passed in the
  Windows and Linux via WSL2. Three instrumented fixtures produced
  the same 123,396 bytes encoded, covering Raw16 filters, Float32
  and the directory in four layouts and three strategies of CRC.
  of the 256 possible values for the tenth byte of the varint also confirmed
  the same acceptance decisions and the same output values.
  The evidence is in the `compression-layout-review-{before,after}.log` logs,
  `ctest-compression-layout-review-{windows,linux}.log` e
  `compression-layout-byte-comparison.log`.

## DSP Fixtures and differential measurement corpus

- The pulse tests and FFT name the sampling rates, the levels of
  voltage and climb test range. The call ADC scale
  Vpp is explicit in `ADC_FULL_SCALE_CODE`. Small samples,
  the expected indices, the coefficients of the formulas and tolerances
  direct checks remain readable as literal.
- The analytical corpus explains the capture size, rates and levels
  ramps and signals with clipping. Duty cycle values of 20%
  and 80% remain visible in calls and independent checks.
  Expected calculation of amplitude in counts uses the same literal
  of range and range, independent of signal generator.
- In the differential corpus, `INPUT_VOLTS_PER_COUNT` maintains the type `float`
  used to generate the input vector of 1 mV per count.
  `EXPECTED_VOLTS_PER_COUNT` maintains arithmetic in `double` for the
  expected values. `FREQUENCY_RELATIVE_TOLERANCE` expresses margin
  0.1% frequency. The header shared with the manufacturer's probe
  it names the standard rate, the size of the catches, the amplitudes of
  senoids in counts and the half-period of the square wave, preserving
  expected levels, extreme data and the list of periods.
  [Behavioral corpus](../reverse-engineering/behavior-corpus.md)
- LLVM 23.1.3 registered 41 for 28 occurrences in `dsp_test.cpp`,
  32 for 4 in `behavior_corpus_test.cpp` and 33 for 19 in the header
  `vendor_measurement_signals.hpp`. With the other heads, they are
  158 for 103 unique diagnostics and 17 repetitions in both collections.
  The re-expansion of 44 statements confirmed 4.817 equivalent tokens.
  The seven cases shared with the probe produced the same
  44,353 bytes of samples and serialized metadata for comparison.
  The JSONL resulting from the historical execution maintained its registered SHA-256.
  The 21 tests of DSP and corpus passed on Windows and Linux via WSL2.
  The evidence is in `dsp-corpus-fixture-review-{before,after}.log`,
  `dsp-corpus-fixture-comparison.log` e
  `ctest-dsp-corpus-fixture-review-{windows,linux}.log`.

## Prior and export envelope in flow

- The fixtures of the previous name the background level, the impulses that
  they need to survive the decimation, rate and timestamp of the lot and the
  Budget of exit points with gaps.
  and the gaps remain explicit to show which positions of
  window are exercised.
- Raw16 preset distinguishes nominal resolution from ADC in volts by
  count, gain, zero in counts, tare in output unit and
  probe attenuation. Input codes and two currents
  expected after conversion and inversion remain literal.
- Exporting explains the timestamps of blocks and segments, the
  stage advancement of the senoid, the increase of the level between channels and the
  the mask of CH1 and CH3. The locality test uses 150 homes for
  trigger stream formatting above the buffer range used
  by `to_chars`. Scope CSV distinguishes 500 µs/div accepted from
  550 µs/div rejected. Small samples and expected values
  of metadata and content CSV remain explicit.
- LLVM 23.1.3 registered 25 for 10 occurrences in
  `preview_envelope_test.cpp` and 21 for 5 in `streaming_export_test.cpp`.
  With the headers, were 153 for 122 unique diagnostics, with 17
  repeats in each collection. The 28 tests passed on Windows and
  Linux via WSL2. Twenty instrumented cases produced the same
  797,143 bytes registered, including exported files, samples
  prior, positions and results of operations.
  The evidence is in `preview-streaming-fixture-review-{before,after}.log`,
  `preview-streaming-fixture-review-comparison.log` e
  `ctest-preview-streaming-fixture-review-{windows,linux}.log`.

## Tolerances and windows of the twenty measurements

- The senoid groups the voltage tolerances, the envelope, the
  period and width times, and duty cycle in points
  percentage. The expected amplitudes, analytical formulas
  of RMS and frequency checks remain explicit.
- The linear ramp and triangle name the time tolerances of
  transition. In the triangle, the tolerance of batch measurements is
  `float` and direct calls is `double`, according to the
  original literals. The amplitude after the gap and tolerance
  of RMS per cycle have different roles.
- In the gaped statistics window, infinity remains in the
  sample 39 and negative level in the following sample.
  ADC of saturation fixture and output checks of
  controller continue as explicit references.
- LLVM 23.1.3 registered 134 for 103 occurrences in the source and
  253 for 222 unique diagnostics with headers. Reexpansion
  of the 15 constants confirmed 3.634 equivalent tokens.
  Of the remaining 103 occurrences, 82 are operating or tolerances
  The other 21 belong to analytical formulas and the
  Short input vectors.
  13 tests passed on Windows with Qt 6.7.0 and Linux via
  WSL2 com Qt 6.4.2.
  The evidence is in `twenty-measurements-fixture-review-{before,after}.log`
  and `twenty-measurements-fixture-token-comparison.log`, with decisions
  `twenty-measurements-fixture-review-after-literal-decisions.tsv`
  and the results in `ctest-twenty-measurements-fixture-review-{windows,linux}.log`.

## Positions and units in cursor fixtures

- Vertical and horizontal modes name entry positions in
  seconds and volts. Cross mode uses amps to check the
  display drive. Deltas, frequencies and expected strings
  They remain independent of these entrances.
- Inverse zero protection uses the same position for both
  cursors. The hole fixture distinguishes positions before and after
  from buffer and valid position to 1 ms. The values of the five samples
  and the senoid formula used to check interpolation continue
  Explicit.
- Voltage tolerances in monitoring and time in integration
  the controller groups the comparisons of the same magnitude. LLVM
  23.1.3 registered 55 for 33 occurrences in source and 174 for 152
  unique diagnostics with headers. Among the 33 occurrences
  preserved, 27 are assertion inputs, three belong to formulas
  and three to a short vector of samples. The reexpansion of the constant 15
  confirmed 2.141 equivalent tokens.
  Windows e no Linux via WSL2.
- The Linux presentation suite registered 133 approved tests,
  two optional AMR fixtures jumped and a failure of
  `LocalServiceTest.RoundTripAndLimits`, reproduzida isoladamente.
  O handshake anuncia `acquisition.usb_calibration` e
  `acquisition.prepare_usb_calibration` calibration changes
  workspace, and assertion still compares with the previous list.
  The evidence is in `cursor-system-fixture-review-{before,after}.log`,
  `cursor-system-fixture-token-comparison.log`,
  `ctest-cursor-system-fixture-review-{windows,linux}.log` e
  `ctest-cursor-checkpoint-linux-{presentation,service-retry}.log`.

## Rates, retention and times in local service fixtures

- Scan and Roll Rate IDs reappear in settings
  accepted in the rejected combinations and in the editing commands of the
  interface. The assertions that confer the announced IDs and the
  channel fees continue with explicit values.
- Fixture names the 300 ms observation window of a peer
  idle, the 1,000 samples from the sketch, the FFT live from 4.096
  samples, the historical budget of 1 MiB and the 125 ms of
  USB recovery stored in nanoseconds.
- Terminal gap recording keeps signature explicit
  and name your eight bytes. The three segments of the session use
  50 kSa/s. The empty segment reuses `CH2_CH8_MASK` of
  channel selection scenario.
- The list expected by the handshake test includes both methods
  USB calibration already announced by the service.
  exact set of methods and events remains valid.
- LLVM 23.1.3 registered 80 for 59 occurrences in the source and
  199 for 178 unique diagnostics with headers.
  nine constants, apart from the two methods of the
  handshake and mask reused, confirmed 13.608 tokens
  equivalent. Analysis and equivalence logs are
  `local-service-fixture-followup-{before,after}.log` e
  `local-service-fixture-followup-token-comparison.log`.
- Windows has approved the two selected local service tests.
  On Linux via WSL2, the presentation suite approved 134 of 136
  cases, with two fixed AMR optional jumps and zero failures.
  Reexecution approved `LocalServiceTest.RoundTripAndLimits` in
  both platforms. Logs are
  `ctest-local-service-fixture-followup-{windows,linux}.log`.

## Samples, probe profiles and calibration in ADC counts

- The batch tests name samples by window and phase,
  sampling rates, stress levels, gap duration and
  temporal displacement between channels in nanoseconds.
  keeps explicit the eight channels and the expected positions.
- Physical transformation uses distinct names for volts by
  ADC count, zero in counts, attenuation and gain of
  transducer in amps per volt. Presentation parameters
  They use divisions, volts per division and seconds, according to the field.
- Shooting inputs distinguish volts, amps and orders
  above or below the track. EEPROM fixture names the indexes
  24 and 56 from zero and 20 V range splitter in CH1.
  Test 1.980 and 505 are explicit, as are the codes
  The serialized profile names zero, gain.
  and tare in amps and confers the preservation of bits of gain and
  tara. The reprocessing ADC sample vector remains
  legible as fixture.
  [Calibration table B5/B6](../reverse-engineering/usb-protocol.md)
- LLVM 23.1.3 registered 24 for 4 occurrences in
  `sample_contract_test.cpp` and 24 for 10 in
  `probe_and_calibration_profiles_test.cpp`.
  were 122 for 88 unique diagnostics, with 17 repetitions in each
  collection. Reexpansion of constant 32 confirmed 3.105 tokens
  The 19 sample tests, probes and protocol of
  calibration passed on Windows and Linux via WSL2. Evidence
  They're in
  `samples-probes-fixture-review-{before,after}.log` e
  `samples-probes-fixture-token-comparison.log` with results
  in `ctest-samples-probes-fixture-review-{windows,linux}.log`.

## USB replies and aborted recovery fixtures

- The simulated response E6 names its five ADC readings of
  temperature. Confirmation bytes, little-endian values
  and the size and content of valid and malformed ARM responses
  remain explicit to check the protocol.
  [Temperature and version ARM](../reverse-engineering/usb-protocol.md)
- Recovery recording uses 256 blocks of 256 KiB, a
  100 kSa/s, with stamps spaced by 700 ms. The header
  legacy covers 60 bytes in CRC and has 64 bytes before the first
  block. Poll watches the temporary file every 5 ms until
  find data beyond this header. 64 bytes cut from
  tail of the damaged segment has a constant of its own.
- The test distinguishes the recovery executable deadlines and
  the commands for reconstruction and export of the manifest.
  signature of the terminal gap, the arguments of the executables
  and the expected results remain visible in fixture.
- LLVM 23.1.3 registered 23 for 22 occurrences in
  `usb_device_test.cpp` and 17 for 1 in
  `recovery_interruption_test.cpp`. With the heads, they were
  147 for 130 unique diagnostics with 17 repetitions in each
  collection. Reexpansion of constant 13 confirmed 5.101 tokens
  equivalent. The five directed tests passed on Windows
  and Linux via WSL2. The evidence is in
  `usb-recovery-fixture-review-{before,after}.log` e
  `usb-recovery-fixture-token-comparison.log` with results
  in `ctest-usb-recovery-fixture-review-{windows,linux}.log`.
- Reimplementation of headless groups `core` and `compression` in
  Linux via WSL2 approved 348 cases, with zero failures and one case
  Jumped for lack of locale with decimal comma.
  The log is `ctest-usb-recovery-checkpoint-linux.log`.

## Synthetic ignition, AMR limits and application of presets

- The ignition fixture names the rate of 100 kSa/s, the scale
  used without reference, the beginning and length of the ramp
  firing, burn duration and oscillations parameters
  The durations are in samples and the levels in
  volts, keeping expressions and positions in the buffer.
- The AMR tests distinguish the incomplete header, the signature
  invalid and file ending in the first calibration pair.
  In synthetic serialization, sample count, limits
  calibration and parameters of waveforms are named.
  The fill bytes and the little-endian sequence of
  invalid header remains explicit.
  [Formato AMR](../reverse-engineering/waveform-formats.md)
- Qt tests name tolerances for the firing level, the
  Voltage scale by split and offset. The rejection test
  preset defines the initial state of the time base, the
  The state assertions after rejection
  continue with the expected explicit results.
- LLVM 23.1.3 registered 21 for zero occurrences in
  `automotive_presets_test.cpp`, 12 for 2 in `amr_parser_test.cpp`
  and 9 for 2 in `preset_application_test.cpp`.
  were 165 for 127 unique diagnostics, with 25 repetitions in
  each collection. The reexpansion of the constant 34 confirmed 5.236
  equivalent tokens. The selected 23 tests passed in
  Windows and Linux via WSL2. The evidence is in
  `automotive-amr-fixture-review-{before,after}.log`,
  `automotive-amr-fixture-token-comparison.log` e
  `ctest-automotive-amr-fixture-review-{windows,linux}-{core,qt}.log`.
  Directory execution without original references confirmed
  the same 2,400 bytes of synthetic ignition vector and 8.058
  bytes of AMR serialized before and after. The log is
  `automotive-amr-fixture-comparison.log`.

## Deadlines and loads of unsubscribe disconnection and termination of daemon

- The fixing of subscribers distinguishes the time limits for opening proceedings,
  client connection and daemon closure. Waiting after
  registration and re-registration are in milliseconds.
  stop, the two prior requests share the deadline of 3 s and the
  wait until 50 ms per attempt. The mask selects CH1 to CH4 and
  the 1.000 Hz are the rate requested by the customer.
- The shutdown fixture uses a 6 s status deadline and a
  40 ms query range, expressed as `std::chrono`.
  It requests 128 history blocks, up to 4,000 points per page
  and sends 96 consecutive pre-order requests from ID 1.000
  by the connection that is left unread. The expected history count
  it's explicit.
- Linux test applies the same limit of 40,000 bytes in fields
  `RLIMIT_FSIZE` soft and hard. File size checking
  truncated keeps the expected value explicit.
  of rejected channels and the permission modes of sockets as well
  remain as direct references.
- LLVM 23.1.3 registered 12 for zero occurrences in
  `service_peer_churn_test.cpp` and 8 to zero at
  `service_shutdown_test.cpp`. With the headers, were 49 for 29
  unique diagnoses, with 20 repetitions in each collection.
  of the 19 constants confirmed 4.678 equivalent tokens, including
  the compiled snippet only on Linux. Three tests were passed in the
  Windows and five on Linux via WSL2, where they are also exercised
  private socket and file size limit.
  The evidence is in
  `service-lifecycle-fixture-review-{before,after}.log`
  and `service-lifecycle-fixture-token-comparison.log`, with
  Results at
  `ctest-service-lifecycle-fixture-review-{windows,linux}-{core,qt}.log`.

## Multiple instances and test utilities

- The fixture of two instances names the Roll and Triggered tones, the
  relative tolerance of 5%, recorded block milestones and
  Query intervals. The expected frequency values
  continue to be explicit. Calibration snapshot test names
  1.977 and 2.110 zero counts and the firing of 21 V that
  distinguishes the profiles.
- Daemon wrapper reuses the connection time of 8 s of the
  RPC test client. Closing and observation times
  The client appoints the cadence
  Reconnect and read buffer of 16 KiB.
  processes name the default 15 s term and reuse the buffer
  from 8 KiB to drain the output on both systems. Windows
  waits until 5 s after forcing the process to close.
- Temporary directory names maximum of 16 attempts and drifts
  the 32 hexadecimal digits of two words with 16 digits each.
  The IPC sandbox distinguishes the hexadecimal width from the suffixes of
  clock and counter. Hexadecimal masks remain explicit
  to show the selected bits.
- O LLVM 23.1.3 registrou 12 for zero occurrences in the test of
  multiple instances and 14 for 3 in utilities.
  three units, including the other headers, went from 46 to
  23 unique and three diagnostics for one repetition. Reexpansion
  24 statements confirmed 11.378 equivalent tokens using the
  copy of the worktree taken before this step.
  The evidence is in `multi-instance-fixture-review-{before,after}.log`
  e `multi-instance-fixture-token-comparison.log`.
- On Windows passed 14 integration tests and three of Qt Quick.
  On Linux via WSL2, the `core` and `compression` groups had 348
  approvals, zero faults and a case skipped for lack of location and with
  Decimal comma. Results are in
  `ctest-multi-instance-fixture-review-{windows,linux,quick}.log`.

## Rendering Widgets and competing editing of patterns

- The smoke test Widgets uses 9 en fonts when available,
  1.200 × 750 px window and five spaced event cycles
  by 30 ms. Fixture still opens AMR, applies preset, renders
  and checks the dimensions and the image recording.
- Editor fixture uses eight positions to check an edit
  valid, upper limit and pattern cleaning. Readers
  competitors run the snapshot in steps of 97 positions
  while the editor performs 200 updates. The mask bytes
  and the expected upload period remains explicit.
- The 40 warnings on the three renderers correspond to components
  RGB and opacity. The conference at the source associated each literal
  their role in the palette, including grid, bottom, axles, cursors
  and special signals. Components continue close to calls
  `QColor`. The inventory is `render-palette-reviewed-literals.tsv`.
- LLVM 23.1.3 registered 6 for zero occurrences in
  `widgets_smoke_test.cpp` and 5 for 2 in `pattern_editor_test.cpp`.
  With the headers, it was 45 for 36 unique diagnostics.
  of the eight constants confirmed 1.205 equivalent tokens.
  The four selected tests passed on Windows and Linux
  via WSL2. The concurrent snapshots reading has gone through more
  20 executions in each environment. Evidence is in
  `widgets-pattern-fixture-review-{before,after}.log`,
  `widgets-pattern-fixture-token-comparison.log`,
  `ctest-widgets-pattern-fixture-review-{windows,linux}-{core,widgets}.log`
  e `ctest-pattern-snapshot-repeat-{windows,linux}.log`.

## LSREC offsets in argument fixtures and rotation

- CLI fixture names legacy header lengths
  and block. The stamp offsets, payload size, flags,
  track and CRC spell out the layout used to build files
  legacy, truncated or with error entries. Offsets continue
  defined in fixture, independently of the structures of the
  reader. The hexadecimal values `0x0a` and `0x06` preserve
  explicit the two combinations of flags used in the verification.
  [LSREC Integrity](lsrec-v2-integrity.md)
- The inversion check capture names the 16 samples and
  keeps the explicit count passed on to CLI. The test of dispute
  for a file uses the same deadline for both processes.
  synthetic profile identifies your zero of 1,977 counts,
  preserving the firing levels provided on the command line.
- In rotation, the sample generator names the phase step,
  the ADC step between blocks and the amount of ADC codes.
  The scenarios name the attenuation of 10×, the block of 100 points
  and the fees for checkpoint and disk booking tests.
- LLVM 23.1.3 registered 27 for 2 occurrences in
  `acqd_arguments_test.cpp` and 9 to zero at
  `capture_rotation_test.cpp`. With the headers, they were 82 for
  48 unique diagnoses, with 45 repetitions per collection.
  Reexpansion of the constant 20 confirmed 15.547 tokens
  equivalent in relation to the worktree prior to this step.
  Five instrumented rotation tests recorded the same
  154,348 bytes of entries. They passed 22 tests on Windows and
  21 on Linux via WSL2. Windows includes the replacement case
  The evidence is in
  `acqd-rotation-fixture-review-{before,after}.log`,
  `acqd-rotation-fixture-token-comparison.log` e
  `acqd-rotation-fixture-bytes-comparison.log` with results
  in `ctest-acqd-rotation-fixture-review-{windows,linux}.log`.

## CRC32 step, FFT normalization and nominal tables

- Construction of CRC32 slices and byte processing
  remaining reuse `LSREC_BITS_PER_BYTE`.
  unresolved preserves slice indices and masks
  explicit to show the association with each entry byte.
  Representation and layout assertions continue to check
  fixed widths independently of serialized types.
- FFT names the weight of 0,5 applied to the sum of the window in
  Standardization of internal unispectrum bins.
  coefficients and harmonics of the windows, the frequency formula
  Nyquist and the amplitude calculation in DC and Nyquist continue
  explicit. [Corpus de FFT](../reverse-engineering/behavior-corpus.md)
- Track tables and aggregate rates in `core/types.hpp`
  show each nominal value next to your code.
  5,118 V of the 2.5 V range remains the nominal value
  documented. The remaining literal 60 in the three files
  were checked at the source and registered in
  `crc-fft-rates-retained-literals.tsv`.
- LLVM 23.1.3 registered 27 for 25 occurrences in
  `capture_format.hpp`; `fft_processor.cpp` maintained 20.
  collection of the two units went from 92 to 90 diagnostics
  unique. The 8.200 vectors of CRC tested coincided with a
  bit-to-bit implementation in three vector-by-vector split points.
  The comparison before and after confirmed 98,400 bytes of results
  CRC and 464,983 bytes in the verifier that includes 288 cases of FFT.
  The 57 selected integrity, compression and DSP tests
  they passed on Windows and Linux via WSL2.
  The evidence is in `crc-fft-contract-review-{before,after}.log`
  and `crc-fft-contract-comparison.log`, with results in
  `ctest-crc-fft-contract-review-{windows,linux}.log`.

## Width and mask of acquisition words USB

- `ADC_SAMPLE_WORD_BYTES` names the size of two bytes of the word
  Little-endian acquisition. Triggered decoders, Roll
  and Scan use this width to validate sizes and navigate through
  buffer. Triggered backend reuses it to calculate scans
  complete and preserve the words of the tail.
- `ADC_SAMPLE_WORD_MASK` selects the 12 bits of the ADC count in
  deinterlacing and Triggered's tail.
  high bits in the six-way scenario at peak rate remains
  explicit. Little-endian displacements and widths of
  temperature reading and EEPROM have their own contexts.
  [Protocol and catch USB](../reverse-engineering/usb-protocol.md)
- LLVM 23.1.3 registered 55 for 52 occurrences in
  `packets.hpp` and 6 for 5 in `usb_device.cpp`.
  In both units, were 151 for 147 unique diagnoses and
  76 for 73 repeated emissions. Reexpansion in the backend
  confirmed 11.014 equivalent tokens, including conversion
  original for `unsigned` at minimum scan size.
- 175 deinterlacing cases included all 65.536
  16 bits words, odd inputs and sparse masks.
  The comparison produced identical 4.581.690 output bytes.
  The 52 protocol tests, simulated backend and replay passed
  on Windows and Linux via WSL2.
  The evidence is in `usb-adc-contract-review-{before,after}.log`,
  `usb-adc-contract-comparison.log` e
  `usb-adc-backend-token-comparison.log`, with results at
  `ctest-usb-adc-contract-review-{windows,linux}.log`.

## Accumulated verification after revision USB

- The verifier compared the list of units of this collection with the
  base line and found the same 135, with zero faults,
  surplus or analysis errors. The two check spellings
  They've identified the same occurrences.
  these checks have been introduced.
- The headless suite `core` and `compression` on Linux via WSL2,
  with the reconstructed torques after the USB step, we found that
  348 approvals, zero faults and one case skipped due to absence of
  locale with decimal comma. Locale case passed on Windows
  along with four RPC contract tests. Logs are
  `ctest-usb-adc-checkpoint-linux-headless.log` e
  `ctest-usb-adc-checkpoint-windows-rpc-locale.log`.

## Write faults, local history and locale selection

- Writing interruption in Windows sets buffers from
  4 KiB pipe and reading the eight bytes of the LSREC signature.
  The waiting scenario uses pipe and read buffers of 64 KiB
  with own responsibilities. On Linux, file limits
  of 64 and 40,000 bytes represent, respectively, the header
  without blocks and a partial block. The expected content and sizes
  Checks remain explicit.
- Local history names the period of 200 ms in which capture
  stop must store the blocks. The two processing phases
  events use the same range of 10 ms.
  name your 16 buffer bytes and the value 1,5, keeping string
  expected and independent JSON values.
- LLVM 23.1.3 registered 4 for zero occurrences in
  `recording_io_failure_test.cpp`, 3 to zero at
  `recording_stall_test.cpp`, 3 to zero at
  `local_history_test.cpp` and 2 to zero in `json_locale_test.cpp`.
  With the headers were 127 for 115 unique diagnostics, with a
  repeat in both collections. Reexpansion of constant 14
  confirmed 4.541 equivalent tokens.
  run on each platform passed. Windows ran the
  decimal comma test, skipped on Linux via WSL2 for missing
  The evidence is in
  `io-history-locale-fixture-review-{before,after}.log` e
  `io-history-locale-fixture-token-comparison.log` with results
  in `ctest-io-history-locale-fixture-review-{windows,linux}-{core,qt}.log`.
- Reexecution of the presentation suite registered 136 approvals
  on Windows and 134 on Linux via WSL2, with two optional AMR tests
  jumps on Linux and zero failures in both environments. Logs are
  `ctest-io-history-locale-checkpoint-{windows,linux}-presentation.log`.
- In the previous inventory, two occurrences in `amr_validator.cpp`
  were column widths and one in `rpc/schema.hpp` was the mask
  The Qt helper newly added to
  calibration has an occurrence that specifies 15 digits in
  pass from voltage to CLI. These values remain close to
  calls documenting the output format.

## Final conference

The final collection with LLVM 23.1.3 confirmed the 135 units of the initial
inventory, with zero errors. The two check spellings indicated the same set
of occurrences. The drop was of 3.017 unique diagnoses (52.1%) and of 15.258
repeated emissions in headers. The diagnoses that remain available in the
deduplicated inventory.

| Grupo | Preserved reference and verification |
| --- | --- |
| USB and calibration | Opcodes, replay bytes, measured rates, splitters, and high bit checking remain reliable in the source and capture. The deinterlacing comparator covers the 65.536 word values in the bus and the replay covers the backend paths. |
| LSREC, compression and recovery | Size assertions remain independent of the serializing code. Comparisons cover bytes of samples, incremental CRC, containers and reconstructed metadata. v1 to v5 checks exercise existing recordings and truncation limits. |
| RPC, acquisition, timing and queues | Message formats, default options, deadlines, and retention limits have comparisons of representations, service tests, and interruption tests. Tracks, fees, and timeless sessions maintain independent expectations in fixtures. |
| DSP, automotive analysis and interface | The window coefficients, the scale and the corpus units, the palette colors and the expected results of the measurements remain comparable directly. There is comparison of 288 cases of FFT, synthetic traces, geometry and pixels, in addition to the presentation tests. |
| Benchmarks e testes | Expected counters, masks, editing positions, quantities of export lines and sample values remain explicit where they define the scenario. In the Quick smoke, the scenario reading distinguishes the touch pauses from the visual change waiting limits and the fixture sizes. Benchmark reports were compared by load and counters. |

The context inventory separates the occurrences by the source snippet. The
`after-final-semantic-review-reviewed-assertions.tsv` file locates literal
201 comparisons and direct tolerances. The
`render-palette-reviewed-literals.tsv` and
`crc-fft-rates-retained-literals.tsv` files record decisions in production
groups. Reverse engineering ambiguities are described in **Literals
maintained and pending**. The review introduced zero deletions for both
checks.

In reconstructed headless binaries, 345 tests passed on Windows and 348 on
Linux via WSL2. The decimal comma case was skipped on Linux and passed on
Windows. The optional
`ctest-final-semantic-review-{windows,linux}-headless.log` logs were passed
on Linux. The presentation passed 136 tests on Windows and 134 on Linux via
WSL2, with two optional AMR fixtures skipped on Linux. The six Widgets and
Quick rendering tests passed on Windows after rebuilding targets. The
evidences are
`ctest-io-history-locale-checkpoint-{windows,linux}-presentation.log` and
`ctest-final-semantic-review-windows-render.log`.

## Reproduction

The configuration and build base are from
[first round](clang-tidy-windows.md). On this machine, the launcher
`py` pointed to an installation without execution permission. The official
LLVM 23.1.3 runner was executed with `python` 3.12.10. The PowerShell of the
session recorded the output redirected to UTF-16, converted to UTF-8 before
calling `.work/tidy/summarize.py`.

```powershell
$root = (Get-Location).Path
$llvm = 'C:/winlibsmingw64/bin'
$gcc = 'C:/Qt6/Tools/mingw1310_64'
$env:PATH = "$gcc/bin;C:/Qt6/6.7.0/mingw_64/bin;$llvm;$env:PATH"
$env:PYTHONIOENCODING = 'utf-8'
$filter = '(?i)^' + [regex]::Escape($root) +
    '[\\/](src|include|qml|ui|tools|tests|benchmarks)[\\/].*\.(c|cc|cpp|cxx)$'
python "$llvm/run-clang-tidy" -p build-tidy -j 5 `
    -clang-tidy-binary "$llvm/clang-tidy.exe" "-extra-arg=--sysroot=$gcc" `
    -use-color=false -source-filter $filter '-checks=-*,readability-magic-numbers'
```
