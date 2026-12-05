# RPC Architecture Inventory and Refactoring Plan

Starter revision: `4ea0ed18`, with `cf373313`, `2fac0422` and `62eb47f3` fixes. This
document is short on purpose. The results are in commits, tests and in
[`ipc-benchmarks.md`](ipc-benchmarks.md).

## Inventory

### Responsabilidades concentradas

| File | Linhas | Responsabilidades misturadas |
|---|---:|---|
| `src/presentation/oscilloscope_controller.cpp` | 4.605 | IPC client (QLocalSocket, `pending_`/`deferred_` queue, JSON parse of 350 lines), simulator, LSREC/AMR/DRC/CSV replay, export, calibration, FFT, MATH, X–Y, cursors, references, generator, sessions, reports, local history |
| `src/service/local_server.cpp` | 1.089 | `Session`: configuration validation, worker life cycle, generator, history queries, preview and analysis assembly, serialization JSON and Base64, layout by string `op` |
| `tools/librescope_acqd.cpp` | 1.405 | CLI, inspection and recovery tools, and `run_acquisition` (device, recording, rearm USB, publication). The server calls `run_acquisition` by mounting a `argv` of strings |
| `qml/MainWindow.qml` | 1.483 | Main layout, diagnostic range, channel controls, trigger, acquisition, replay and telemetry |

### Dependencies

```
QML ──► OscilloscopeController ──► (QLocalSocket, JSON) ──► local_server Session ──► run_acquisition(argv)
             │                                                     │                      │
             ├─► SimulatedDevice / replay / DSP (em processo)      └─► Preview, AcquisitionHistory
             └─► AcquisitionHistory local                                 ▲
                                                       RecordingQueue ◄───┘ (gravação independe do preview)
```

The recording is already independent of GUI: `run_acquisition` forwards each
batch to `RecordingQueue` before publishing the preview, and `Preview`
discards frames instead of blocking.

### Uses of JSON

| Local | Finalidade | Decision |
|---|---|---|
| `local_server.cpp` ↔ `oscilloscope_controller.cpp`, `test_local_service.cpp`, `test_generator_backend.cpp`, `test_service_shutdown.py` | RPC internal, preview samples (JSON arrays), analysis windows (float32 in **Base64**), raw16 (JSON arrays) | **Remove**: replace with RPC typed binary |
| `ipc_limits.hpp` | Dimensioned limit for JSON+Base64 | Resize to binary payload |
| `rotating_capture_writer.cpp`, `indexed_capture_reader.cpp`, `librescope_recovery.cpp`, `librescope_export.cpp` | `*.manifest.json` Manifesto of saved sessions, read by humans and audit scripts (`tools/audit_soak_manifest.py`) | **Keep**: Readable persistent file, used by external tools and with existing recordings |
| `session_document.cpp`, `probe_profile.hpp`, `hantek_cli --import-set-vertical` | Session document and probe profiles saved by user (editable) | **Keep**: configuration for human edition |
| `librescope_acqd --inspect/--info`, `result.json`, `librescope_doctor --json` | CLI output for humans and agents | **Keep**: explicitly requested external interface |
| `oscilloscope_controller.cpp` (`get/applyChannelCalibrationProfile`) | Ponte QML↔perfil (json11 → texto → QJsonObject) | Maintain (API QML); secondary conversion out of critical path |
| `report_generator.cpp` (PNG in Base64 in HTML) | Report HTML self-contained | **Maintain**: external interoperability |

### Critical Paths (measured in [`ipc-benchmarks.md`](ipc-benchmarks.md))

- **Copy and allocations on the server:** every `latest`, the server creates a `json11::Json` per sample (8×512 de preview e 8×512 of positions), decomposes again in temporary vectors and encodes up to 8×65.536 floats em Base64.
- **Several sample windows:** are concatenated into `combined` (one copy).
- **Customer:** `QJsonDocument` converts each number and decodes Base64 to a temporary `QByteArray` before `memcpy`.
- **Polling:** the controller timer asks `latest` for each 50 ms (or 150 ms at rest), even without new revision. In continuous mode, empty polling costs about 30% of CPU of the daemon to deliver the same 9 frames/s.
- **Lock:** `Session` global mutex is stuck throughout the serialization of `latest`. A `status` from another client waits for the entire frame.
- **Double State:**
  - `service_config_` (QJsonObject) mirrors the confirmed configuration of `Session`.
  - Acquisition states exist as strings (`state`, `acquisition_state`) and as `Preview::State`.
- **Inner legacy path:**`Session` mounts a `argv` of strings to call `run_acquisition`.

## Plano

1. **Núcleo RPC**`include/hantek/rpc`: codec, framing and dispatch, without Qt.
2. **Contratos tipados** `include/hantek/service/rpc_contracts.hpp`:
   - a `Method` per current operation;
   - `ServiceStatus` tipado;
   - `PreviewFrame` with typed header and adjacent float32/u32 blocks;
   - history pages with raw16 in block.
3. **Servidor**:
   - `Session` starts to receive structs, and validation turns types (enums and masks instead of strings);
   - frame and full-duplex transport: one reader and one writer per client, with limited output queue;
   - preview signature by `Preview` review notification, with "last frame wins" policy and maximum rate per subscriber;
   - commands do not expect large frames, because the preview frame is serialized outside the session mutex from the immutable snapshot.
4. **Customer**: `AcquisitionClient` (Qt) extracted from the controller, with:
   - correlated requests;
   - timeouts;
   - `status` and `preview` events as signals;
   - end of `latest` polling.

   The controller starts consuming structures.
5. **Migrate**`test_local_service`, `test_generator_backend` and `test_service_shutdown.py` (minimum Python codec).
6. **Remove**RPC JSON (no legacy adapter: all customers are internal) and resize `ipc_limits.hpp`.
7. **Comparative benchmark** with the same load.
8. **Extract the controller's responsibilities** following the actual borders (client IPC, replay/exportação, generator) and divide `MainWindow.qml`.

The USB protocol and the LSREC format do not change.

## Result

Commits: `12501386` (nucleus) RPC), `63af3b4e` (contratos), `81f6ba1f` (migration), `ddd73d72` (typed options), `68ebd5d1` e `0cb2430e` (benchmarks), `82bd4b77` (QML), `b5e9b61b` (controller division), `9c8ade4f` (`PatternEditor`), `d07d6ca3` (`SpectrumEngine`), `efa4e5bd` (`replay_frames`), `bf1c31f2` (API of generator no `GeneratorController`), `e875af82` (direct responses in transport), `243a00d1` (`ReplayState`), `306f5c3a` (benchmark with Hantek), `e677a612` (`MathEngine`), `9d1e157d` (`XyEngine`), `df11443b` (`CursorEngine`), `56a33ebc` (`ReferenceStore`) `aa923ad5` (contracts outside the controller: `remote_view` e API command command `ServiceLink`), `7fbaa024` e `dbd8e005` (engines exposed to QML), `d9f3a575` (`GeneratorOutput`), `28b87cdb` (`ReferenceChannel`), `b7e50235` (`InterfacePreferences`), `d1d9f3b4` (`RecordingSettings`), `e29ddd29` (difference of daemon), `054e5669` (division of `MainWindow.qml`), `12f31a3b`, `3c8cc86d` e `4f40bb02` (`ReplaySession`), `1bfc9690` (headless suite in static cross-builds) and `f71b9dfa` (`AutomotiveDiagnostics`) `499fa88d` (full suite under QEMU em ARM64) e `9b6294e6` (session sections per component), `01cf036c` (Sections `AnalysisToolsDialog`) e `37fc4e02` (units of `AcquisitionSession`).

### Arquitetura resultante

```
QML ──► OscilloscopeController ──► ServiceLink ──► AcquisitionClient ══ RPC binário ══► RpcPeer (leitor + escritor por cliente)
          │ (aplica status e frames)    (ordem, assinatura)  (correlação, timeouts)                │
          │                                                                                         ├─► AcquisitionSession ──► run_acquisition(AcquisitionOptions)
          └─► simulador, replay, análise, gerador, sessões (em processo)                            └─► PreviewEncoder ◄── Preview (snapshot imutável, notificação)
                                                              StatusBroadcaster ──► eventos status_changed / preview.frame
```

- **Nucleo RPC**(`include/hantek/rpc` without Qt):
  - `wire.hpp`: explicit little-endian codecs, validated enums, block numerical vectors and unpossessed views (`ArrayView`, `ChunkedView`, `ByteView`);
  - `frame.hpp`: 20 bytes header and partial reading assembly;
  - `rpc.hpp`: `Method`/`Event` with IDs FNV-1a, compilation and bind collisions, and `Dispatcher`;
  - `schema.hpp`: description JSON for external tools.
- **Contracts** (`rpc_contracts.hpp`): 19 methods and 2 events on structures. Strings and decimal numbers have become enums, masks and integers of 64 bits. Samples travel as float32 and uint16 blocks.
- **Servidor**:
  - `AcquisitionSession`: status, typed validation, worker, generator and history, with own mutex;
  - `PreviewEncoder`: encodes from snapshot and retained blocks without intermediate copy;
  - `rpc_server`: a pair of threads per client, subscriptions and events only when there is change;
  - `local_transport`: `Outbox` limited with back pressure. On Windows, an event OVERLAPPED per direction.
- **Daemon:**`run_acquisition(AcquisitionOptions)`. `argv` is restricted to CLI.
- **Cliente:**
  - `AcquisitionClient` and `ServiceLink` concentrate communication;
  - the controller no longer polling or parse;
  - `oscilloscope_controller.cpp` was divided by responsibility (service, replay, analysis, generator, session);
  - components with their own state left the controller:
    - `generator::PatternEditor`: the generator standard, thread-safe and without Qt;
    - `GeneratorController`: the API QML standard editing;
    - `SpectrumEngine`: configuration, asynchronous calculation and FFT result;
    - `MathEngine`, `XyEngine` and `CursorEngine`: configuration, calculation and result of MATH, X–Y and cursors, which receive channel windows by callback (`ChannelWindow`);
    - `ReferenceStore`: the reference curve and its visibility, thread-safe;
    - `GeneratorOutput`: status and output operations of the generator (start, stop, upload, readback) in the simulator or service;
    - `ReferenceChannel`: the REF curve for QML (state, capture, RFC/AMR files, measurements);
    - `InterfacePreferences` and `RecordingSettings`: interface preferences and write options;
    - `ReplaySession`: loads, search and advances captures LSREC, indexed sessions, DRC and CSV from Scope.exe, exports to CSV and publishes position, indexing, overview and progress. It arrives on the screen by a `Display` interface (enter in replay, name the source, active channels, mostrar/limpar/trocar the frame displayed, update analyses), which the controller implements about its display status;
    - `session_sections`: each component saves and restores the session document section itself;
    - `AutomotiveDiagnostics`: Presets and procedures catalogs and ignition, crankshaft, CKP/CMP and injector analyses, on the traces that the controller provides;
  - QML uses the engines directly (`scopeController.spectrum`, `.math`, `.xy`, `.cursors`), each with its own properties. The same goes for `.generator`, `.reference`, `.preferences`, `.recording`, `.replay` and `.automotive`. The controller has ceased to repeat their status and has moved from 122 to 44 properties QML (12 of these objects), and from 4.805 to 2.762 lines;
  - the controller no longer references any type of contract RPC:
    - `remote_view` translates status and frames into `RemoteStatus` and `RemoteFrame`, and QML ↔ `AcquisitionConfig` configurations;
    - the `ServiceLink` offers presentation commands and decides what depends on the contract (do not resend a confirmed configuration, check the exact confirmation of a preset);
    - `read_replay_frame()`: read replay frames in work thread;
    - `ReplayState`: the state of the open recording;
  - `MainWindow.qml` has moved from 1.483 to 294 lines. First `ServiceConfigDialog`, `ChannelPanel` and `ReplayTimeDialog` have left; then `MainToolBar`, `WaveformView`, `CaptureStatusBar`, `ReplayNavigator` and `MeasurementsPanel`. These components receive the status of the window as properties and signally warn what the user has requested; the window keeps the shortcuts and opens the dialogs.
- **Analysis dialogue:**`AnalysisToolsDialog.qml` has gone from 637 to 134 lines; each tab is a component (`FftSection`, `MathSection`, `XySection`, `ReferenceSection`).
- **Acquisition session:**`acquisition_session.cpp` has moved from 627 to 398 lines; the history and generator have remained in `acquisition_session_history.cpp` and `acquisition_session_generator.cpp`.
- **Daemon:**`tools/librescope_acqd.cpp` has gone from 1.467 to 411 lines (downline commands and `main`):
  - `src/service/acquisition_options.cpp`: parser, help and `plan_acquisition`, which validates the combination of options and derives trigger mode, rates and source (`AcquisitionPlan`);
  - `src/service/acquisition_run.cpp`: `run_acquisition`, from 710 to 428 lines, with `open_device`, `UsbRecovery` (rearm USB), `closure_reason` and reports as functions;
  - the `librescope_local_server` library now contains the `run_acquisition` it calls. Before it only existed in the executable, and the state machine test compiled the source of the tool to get it.

### Ownership e buffers

- **Preview snapshot:**`Preview` publishes immutable `shared_ptr<const SampleBatch>` and starts in the 1 (0) revision means "no known".
- **Code:** the frame is encoded outside the mutex of the session. Views point to snapshot and historical blocks, kept alive during encoding.
- **Buffers reuse:**Delimation buffers are reused by connection.
- **Reception:** the client decodes each vector with a single copy from the receiving buffer to the destination `std::vector`.

**There are still copies:** in the upload, the writing in the socket output buffer; at the reception, the copy above. This is not zero-copy.

### JSON

| Usage | Situation |
|---|---|
| RPC between daemon and customers, samples in Base64, `ipc_limits::max_reply_bytes` | **Removido** |
| `librescope_acqd --rpc-schema` | New: description for external tools generated from `WireFields` |
| `*.manifest.json` manifests, session documents, probe profiles | Maintained: persistent files editable or read by audit scripts; existing recordings remain readable |
| `--inspect-usb`, `--describe-rate`, `result.json`, `librescope_doctor --json` | Maintained: explicitly requested CLI output |
| `serviceSettings` e `configureServiceMask(..., settings)` no QML | Maintained as presentation map QML↔C++. It is derived from typed status and converted back before exiting the process |
| HTML report with PNG in Base64 | Maintained: self-contained file for external use |

### Tests

| Ambiente | Result |
|---|---|
| Windows, MinGW 13.1, Qt 6.7 | 61/61 |
| Linux, GCC 13.3, Qt 6 | 61/61 |
| Linux, GCC 14.2 (the version of CI) | 61/61 |
| Linux headless | 41/41 |
| ASan/UBSan, RPC tests, service, generator, FFT, session, arguments and daemon recording | 17/17, no reports |
| TSan (`TestServiceShutdown`: daemon and observer GUI instrumented, multiple customers, client stopped, shutdown; `TestPatternEditor`; `TestRpcWire`) | 0 avisos |
| ARM64 and ARM32 under QEMU (codec and contracts, with golden vectors) | Passed |
| Full headless build for ARM64 and ARM32 (GCC 13.3 crossover, static binaries, libusb 1.0.27 without udev), suite under QEMU | 39/39 in each architecture |
| Full build with GUI Qt Quick for ARM64 and ARM32 (Qt 6.4.2 multiarch, host Qt tools), suite under QEMU, offscreen | 60/60 in each architecture |
| libFuzzer, frames e decodificadores | 385 thousand executions, flawless |
| Core codec also with GCC 16.2 and Clang 23 on Windows | Passed |

Regressions found and corrected:

- **Local history:** restarted each tick.
- **Cancellation:** Before the first block, it ended in `error`.
- **Review 0:** collided with the sentinel "none known".
- **Disconnection:**locked if the endpoint already existed.
- **CI tests on Windows:**`TestQuickSmoke` and `TestUsbReplay`.
- **Runned in reports:** the generation of reports read the generator pattern and the reference curve without the respective mutexes.
- **Lateness on Linux:** the first version of the transport passed each response to another thread, with about 0.3 ms extra per request. The answers now exit the reader thread.

### Limitations

- **Hardware:**
  - no physical ARM measurement (only QEMU);
  - physical handek was measured via USB/IP in WSL2 (benchmarks and end-to-end recording); the native Windows USB path was not measured with the new RPC.
- **TSan:**`TestLocalService` and `TestGeneratorBackend` do not run under TSan GCC 13, which aborts on `fork` via `QProcess`.
- **Controller:** continues exposing to QML the state that is yours (channels, trigger, acquisition, service status and history telemetry), in 43 properties. Replay commands are in `ReplaySession`; the controller only implements the display interface they use, and maintains the AMR replay, which the simulator plays.
- **Raspberry Pi:** out of the scope of this round.
- **ARM:**the headless build (core, recording, USB, RPC service, daemon and tests) passes under QEMU in ARM64 and ARM32; the complete build with GUI Qt Quick in both.
  - With a configured emulator (`CMAKE_CROSSCOMPILING_EMULATOR`), the limit of each test is multiplied by 20: the generation of the PDF report takes about 230 s under QEMU.
  - The build with GUI revealed a `TestReferenceTrace` race: the test injected a batch and captured the reference while the simulator, started by the controller, replaced the batch displayed. The test now for the controller before.
  - With static link, `TestRecoverySyncFailure` is not registered: it injects the failure via `LD_PRELOAD`. It keeps running on dynamic builds.
- **Intermittent tests:** with `ctest -j 4` on Windows, `TestServiceShutdown` failed 2 times and `TestManualSoakWorkflow` 1 time, in about 37 complete executions; in the last 22 (including 4 with `-j 6` and captured failure output) did not fail. Isolated and in repeated subsets, pass. The output of the failure was not captured, and the cause was not identified; the test has 4–8 waits by startup, status, and shutdown.
- **New connection on Windows:**The first call of a binary connection takes 7–11 ms (1–2.5 ms on Linux).After that, the latency is below 1 ms.

### Optional future work

- Shared memory transport to the data plan.
- Measurement in Raspberry Pi.

### Validation with physical Hantek

With the device attached to WSL2 (`usbipd attach`, busid 1-18):

- **`--inspect-usb`:**read firmware ARM 1.9 and calibration temperature 1731.
- **RPC from end to end**(`tests/librescope_rpc.py`):
  - configured USB with CH1 in 400 mV;
  - signed the preview and received 21 frames and 22 status events;
  - recorded with rotation every 2 s, without gaps and without losses;
  - the 3 segments passed in the `--verify-file`;
  - remade after the division of the daemon: 20 frames, 3 verified segments, and direct recordings in roll and triggered (with edge, level and pre-trigger) verified by CRC.
- **Benchmarks:** em `ipc-benchmarks.md`.
- **GUI Qt Quick (offscreen) contra um daemon gravando pela USB:**
  - displayed the CH1 to 200 kSa/s, 34.8 ms after selecting the service (45.3 ms up to the frame verified);
  - the recording continued after the client closed and was checked (3 blocks, without gaps and without losses).
- **Note:** Annex USB/IP falls when VM WSL2 shuts down idle; it is necessary to redo `usbipd attach --wsl --busid 1-18`.
