# Raspberry Pi 4: validation for production, round 2

Physical validation, stabilization and preparation for production of the LibreScope1008C in the Raspberry Pi 4 with the Hantek 1008C and the 1024×600 screen. Continues the [round record 1](raspberry-pi4-validation.md) and compression studies ([round 3](../benchmarks/lsrec-compression-realtime-policy.md)). Logs, captures, CSVs and recordings are outside the Git, in `~/librescope-pi4-evidence/round2-2026-12-02-71db6567/` in the Pi; the folder names in parentheses below are related to that directory.

Classes: **physician** (real Hantek), **simulator** (`--device sim`), **automated** (CTest/Google Test in Pi), **operator** (requires physical intervention) and **unavailable** (requires another platform or access).

## 1. Resumo

The current review works with physical Handek in Pi 4. Triggered, Roll, Scan and Single recorded without loss in a 15 matrix cases. The physical Soak of 1 h in eight-channel Roll ended with 0 gaps and final manifest accepted by the auditor. The recording continues with the GUI closed, and the GUI reconnects to the session, both with the simulator and with Hantek.

Defects found and corrected:

| Prioridade | Defeito | Correction |
|---|---|---|
| P0 | The manifesto published `final: true`/`Normal` even when the background synchronization of a segment failed | Publica `final: false`/`IoError` (§5.1) |
| P0 (experimental) | The compressed container audited an already corrupted source (`ByteExactComplete`) | Checks the stored CRCs and classifies as `SourceCrcMismatchPreserved` (§9.2) |
| P1 (experimental) | Arch P could overwrite a destination and publish without comparing it to the source | Refuse existing and published destination only after similar reconstruction (§9.1) |
| P1 (experimental) | Reader cache budget underestimated heap up to 22× in Roll | Measure the input heap (§9.3) |
| P1 | The `record.conf` example returned to `stop` policy and the soak script forced 1.024 queue | Corrigidos (§5.3) |
| P2 | The toolbar hid the device to 1024 px; `sim` was confused with hardware | `ElideRight` and label **simulated** (§10) |

What remains open: eight-hour soak, real touch and clamp, cable removal reconnection, absolute calibration and Windows CI log (§11). Post-rotation compression can advance to isolated conversion; live compression should not yet be adopted (§9.6).

Responses to the criteria of the plan: hardware e modos (§4); memory and return budget after drainage (§5.2); background synchronization and failure propagation (§5.1, §6); consistent manifesto and long session audited (§6, §7); GUI closed and reconnect (§8.1); 1024×600 e responsividade (§10); Royal neck in Pi: pendrive writing locks under dispute, from 2.5 s to 11 s, absorbed by queue (§3.1, §6); compression (§9); installation, DEB package and route of use (§8.2, §8.3); hardware independent testing (§3).

## 2. Ambiente

| Item | Valor |
|---|---|
| Initial revision | `71db6567` (`dev`) |
| Final revision | The accompanying commits to this report on `71db6567` (see `git log`) |
| Placa | Raspberry Pi 4 Model B Rev 1.5, 8 GB |
| System | Raspberry Pi OS Bookworm ARM64, kernel `6.12.115+rpt-rpi-v8` |
| Armazenamento | Pendrive USB 3 in `/dev/sda2`, ext4 `noatime`, 56 GB (24 GB free); the system runs on the same device |
| Compiladores | Clang 22.1.8 + LLD (Release), GCC 12.2 (ASan/UBSan), CMake 3.25.1, Ninja 1.11.1 |
| Bibliotecas | Qt 6.4.2, libusb 1.0.26, zstd 1.5.4, lz4 1.9.4 |
| Hantek | `0783:5725`, firmware 1.9, full-speed (12 Mb/s) behind a hub USB 2 |
| Bench testing | CH1 and CH8 at compensation output (framework of ~1 kHz); CH2–CH7 with loose cables (noise) |
| Tela | wayfire (Wayland, `wayland-1`), 1024×600; `1a86:e2e3` (hid-multitouch) tap directly connected to the hub, without adapter |

Builds: headless Release on 1.120 s; bench (`-DLIBRESCOPE_REQUIRE_COMPRESSION_EXP=ON`) +38 s; GUI up to 1.842 s (`build.sh`, `01-build.log`).

## 3. Automated tests

| Tree | Result |
|---|---|
| `build-pi-headless` (Clang Release) | 320/320 at the beginning (an intermittent failure in the first execution, §3.1) and 320/320 with the final code |
| `build-pi-bench` (benchmarks and experimental compression) | 334/334 at the beginning; 336/336 twice followed (`-j4`) with the final code |
| `build-pi-gui` (offscreen) | 462/462 at start and end code |
| Quick after QML changes | 5/5 |
| `test_lsrec_compression` | 14/14 (12 at the beginning, plus 2 new cases) |
| GCC 12 ASan + UBSan (`build-pi-asan-gcc`, headless, `detect_leaks=1`, `halt_on_error=1`) | 316/318 in CTest, 0 reports from ASan, UBSan or LSan. The remaining two (`AcqdArgumentsTest.DescribeRateAndInvalidArguments`, `TestDoctorPassive`) burst the time limit because LSan spends ~3,8 on output of each process in this Pi (`--help`: 3.82 s with LSan, 0.03 s without). Without the limit, with LSan, pass on 346 s and 15 s, without reports |
| Clang 22 TSan (`build-pi-tsan`) | `librescope_tests` completo: 308/308 (15 ignored), `test_lsrec_compression` 14/14, 0 warnings after fixing a harness run from a test (below). Three tests using `RLIMIT_FSIZE` were left out: with this limit, the runtime of TSan receives SIGBUS when writing in the shadow memory itself, already at the iostream startup (even in `--help`); They pass the Release and ASan. Competing container reading: §9.4 |
| libFuzzer + UBSan (`tests/fuzz/fuzz_lsrec_compression.cpp`, hand-compiled) | 300 s, 537.829 plays, 0 Fails, 0 UB, 0 Memory pop; seeds: six physical captures of this round and its `.lsrecx` (`32-fuzz/`) versions |

Tests remain hardware independent: no suite case requires Hantek on.

TSan found a race in `AcquisitionStateMachineTest`: the test redirects `std::cout` to the buffer of a `ostringstream`, and the acquisition thread (`[LACUNA]` message) and the main one writes on it at the same time. The actual `std::cout`, synchronized with studio, is safe with each operation, so the product does not change; the test has started using a mutex protected buffer.

CI did not perform compression tests: the `headless-linux` job turns on benchmarks, but did not install zstd or lz4, and CMake only warned and jumped `test_lsrec_compression`. The job now installs `pkg-config libzstd-dev liblz4-dev` and sets up with `-DLIBRESCOPE_REQUIRE_COMPRESSION_EXP=ON`, which fails if the dependencies are missing.

A new test of this round, `RepeatedBudgetSaturationAndDrainCycles`, failed once in the parallel suite. The failure was in the test: soon after opening the valve, the writer still retained the backlog inside the RAM ceiling, and the next shipment could be refused with good reason. The test started to wait for drainage before this shipment, with the same assertions; after that, 30 repeats under load of CPU and two complete suites passed.

### 3.1 Intermittent failure under disk pressure

`ServiceShutdownTest.DaemonRecoversFromFileSizeLimitIntoRotatedCapture` failed once in the full suite. Isolated, it passes on 0.64 s. With a competing `dd ... conv=fsync` on the same pendrive, 9 failed 20 times: `Stopping` state has passed the 5 s. Played on CLI with `--rotate-bytes 1`: the stop takes 3.0 s without pressure and 11.2 s with pressure; create a segment has reached 2.4 s and waits in the queue to 9.2 s, without block loss. It is pendrive lock, non-regression; the test limit has not been relaxed (`05-fsize-under-pressure.log`, `06-rot1-*.log`).

### 3.2 CI Failed on Windows

`QuickServiceIntegrationTest.ObserveServiceRecordingAndSingleShot` fails on Windows. In Pi passed 15/15 without load and 10/10 under disk pressure (`07-observe-*.log`), then the cause is not shared with Linux. Windows log could not be read from here: `gh` is not installed, checkout has no remote and API public GitHub responds 404 to the repository (not public). **Unavailable**.

## 4. USB physical

`librescope_doctor` and `--protocol`: 0 errors, claimed interface, firmware 1.9 (`08-doctor*.json/txt`).

Reduced matrix (`usb-matrix.sh`, `09-usb-matrix/summary.tsv`), each case with `--verify`, `--scan-gaps`, `--verify-file` and `--inspect-file`:

| Caso | Blocks | Rate saved by channel | RSS max. |
|---|---:|---:|---:|
| Triggered Auto 1 / 4 / 8 canais | 100 / 99 / 101 | 80,0 / 19,8 / 10.0 kSa/s | 8.6 MB |
| Triggered Normal CH1, 1 V | 100 | 80.0 kSa/s | 8.6 MB |
| Single, 0x81 mask | 1 | 2,000 samples | 8.6 MB |
| Roll 1 channel r10 / 8 channels r10 / 8 channels r8 | 260 / 260 / 712 | 397 / 88 / 441 Sa/s | 8.6 MB |
| Scan 1 / 8 channels | 571 / 302 | 797 / 95 Sa/s | 8.6 MB |
| 0x81, 0x55 (Triggered) and 0xA0 (Roll) masks | 101 / 101 / 260 | 40,4 / 20.2 kSa/s / 265 Sa/s | 8.8 MB |
| Reconfiguration following: Roll 0x81 → Triggered 0x81 | 130 → 115 | 264 Sa/s → 57.4 kSa/s | 8.7 MB |

All 15 cases returned exit status 0 and verification status 0, with zero gaps, overruns, or refused blocks and a queue peak of 1/4096. In Triggered mode, the 4,000-word window spans 20 ms and the host receives about 20 windows/s. The export from capture 0x81 showed 2.20 Vpp on CH1 and 2.01 Vpp on CH8, with 2,020 rising edges in 2.02 s (1 kHz). CH2–CH7 showed noise, as expected with the cables disconnected.

Absolute calibration, signal generator and cable-removal reconnection take the **operator**: the generator has not been switched on, and no cable has been played in this round.

## 5. Background recording and synchronization queue

### 5.1 Integrity Correction (P0)

If the background synchronization of a segment failed and the session was closed then `RotatingCaptureWriter::write_manifest` published `final: true` and `closure_reason: "Normal"`: the manifesto claimed a durable closing that did not happen. Now, when `drain_background_sync()` reports failure, the manifesto exits with `final: false` and `IoError`. The case entered `CaptureRotationTest.BackgroundSegmentSyncKeepsManifestOrderAndReportsFailure` (real rotation with 8 KiB segments; failed with `"Normal"` before correction).

### 5.2 New queue tests

| Test | What does it prove? |
|---|---|
| `RepeatedBudgetSaturationAndDrainCycles` | Five cycles of saturating the ceiling of RAM (2 MiB, `drop` policy) and draining: the retained memory does not grow between cycles; refused = memory refusals = detected gaps; a cycle discontinuity |
| `FinishDuringBacklogDrainsAcceptedBlocks` | Close with backlog saves all the blocks already accepted |
| `BlockProducerWaitsOnMemoryBudget` | With `block`, the producer waits for the roof of RAM instead of passing it |

`PendingProbe` (time with idle input, `15-idle-deadline.*`): with the probe, idle data reached the 1.0 s disk after the stop (2 s time) and 2.0 s (5 s time); without it, never before closing.

### 5.3 Remarks

- The fixed cost of 4.096 empty slots is ~3.9 MiB (~990 B per slot).
- The RPC `recording.report` report does not bring `memory_rejections`, `trimmed_bytes` or `memory_budget_bytes`. The codec RPC is positional and adding fields would break clients, so the protocol did not change; `rejected_blocks` already includes memory refusals. The fields are in the daemon log.
- `tools/run_manual_soak.py` was forcing `--queue-blocks 1024` and hiding the 4.096 pattern and the RAM ceiling; now it only goes over the option when it is given.
- `installer/linux/systemd/record.conf.example` did not include `--queue-policy drop` and, as the line replaces all standard unit arguments, whoever copied it returned to `stop`. Corrected, with comment.

## 6. Prolonged recordings

Physical Soak of 1 h (`10-soak-1h/`, `tools/run_manual_soak.py capture --seconds 3610 --rotate-seconds 300 --usb-timing`): Eight-channel Roll, Raw16, 10 rate index, standard queue (4,096 blocks, RAM roof of 349 MiB), 5 min segments with `--sync-on-close`. During capture they ran, at the same time, builds, the GUI profile and simulator tests on the same pendrive.

| Metric | Valor |
|---|---|
| Blocks/samples per channel | 117.015 / 320.644 (88.82 Sa/s per channel) |
| Gaps, overruns, recusas, abandonos | 0 / 0 / 0 / 0 |
| Queue Peak | 82/4096 blocks, 84 KB |
| Larger writing/rotating in writing thread | 4.8 ms / 4.8 ms |
| Largest segment sync (in the background) | 956 ms |
| Largest waiting in line and largest flush | 2.52 s / 2.55 s at a time when another test recorded 3 MB/s on the same pendrive; absorbed by the queue |
| Largest consultation/drainage USB | 10.4 ms / 8.6 ms |
| Output code | 0 |

`run_manual_soak.py validate --min-span-seconds 3600`: Accepted, `final: true`, 13 segments, 3,609.94 s between the first and last block, longer interval between 56 ms blocks (31 ms between segments), 0 block stamp regressions. The auditor also counts 445 overlays of the host time estimate (up to 22.9 ms), documented behavior of the Roll USB ([`recording-format.md`](../architecture/recording-format.md)). The 13 segments are `Complete` and pass on `--verify-file`.

The eight-hour soak remains pending; the plan treats it as a later manual test.

Step with the simulator (`stage-a.sh`, `31-stage-a/`): Four channels (1.5 MB/s), rotation with each 60 s, `--sync-on-close`, a `dd` 64 MB with `conv=fsync` each 10 s on the same pendrive and at the same time build TSan (stress scenario).

| Duration | Auditoria | Segments / blocks | Gaps / recusas | Queue Peak | Maior espera | CPU / RSS |
|---|---|---|---|---|---|---|
| 1 min | aceita, `final: true` | 2 / 5.999 | 0 / 0 | 95/4096 | 0.93 s | 4% / 9.8 MB |
| 5 min | aceita, `final: true` | 5 / 29.998 | 0 / 0 | 230/4096 | 2.28 s | 4% / 11.9 MB |
| 15 min | aceita, `final: true` | 15 / 89.994 | 0 / 0 | 288/4096 | 2.87 s | 4% / 13.0 MB |

### 6.1 Stop by SIGINT and `TimeoutStopSec`

`stop-latency.sh` (`22-stop-latency/`): four-channel simulator (1.5 MB/s), rotation every 10 s with `--sync-on-close`, SIGINT to 35 s.

| Condition | Time until the process comes out |
|---|---|
| No pressure (2 plays) | 0.28 s / 0.26 s |
| With `dd ... conv=fsync` loop on the same drive (3 plays) | 8.28 s / 4.46 s / 8.55 s |

All finished with `final: true`, `Normal`, 0 gaps and 0 refusals. The largest times measured in this round and the previous were 11.2 s of stoppage (§3.1) and 15 s of second-plan segment sync (study r4). `TimeoutStopSec=60` maintains clearance of about 4× and has not been changed. If a longer lock leads the systemd to send SIGKILL, the session drops in the case of final tear described in §7, which is recoverable.

## 7. Audit, recovery and export

Export of the soak by the manifest through the 13 segments (`24-soak-export/`):

| Export | Result |
|---|---|
| CSV complete, eight channels | 320.645 lines, 28 MB, 1.94 s, 6.5 MB RSS |
| TSV of CH1 and CH8 | 0.93 s |
| CH1 and CH8, samples 26.000–28.000, absolute time | Cross the end of the 1 segment (sample 26.642); the 2.000 lines are identical to the direct reading of the two segments |
| CH1 with `--time-ref sample` | Monotonic axis |
| AMR of CH1 and CH8, same stretch | Code 0 |

Abrupt interruption (`systemd-run --user`, `18-systemd-user/`): `librescope_acqd` under `Restart=on-failure` was killed with SIGKILL during rotation. Systemd restarted the process, which opened a new session without overwriting the previous one. The dead session was left with the checkpoint manifest (`final: false`, `Interrupted`, 1 segment), two segments `Complete` and the third `Corrupted` (`Incomplete final block`, 34 valid blocks). The documented flow worked: `--rebuild-manifest --skip-damaged` generated an exportable manifest (4,000,000 samples per channel and `TerminalGapAtSampleIndex` on CSV), the auditor with `--checkpoint --allow-interrupted-tail` accepted and listed `omitted_torn_tail` with 34 blocks, and `librescope_recovery SEGMENTO NOVO` recovered the 34 blocks.

UX problems found (P4, not corrected):

- `librescope_recovery --audit` and `librescope_acqd --scan-gaps` receive only segments. With a manifesto, respond `Invalid file signature` without suggesting the right path.
- `librescope_export` with a reconstructed manifesto**without** `--skip-damaged` (which lists the broken segment) fails with `Device not found` or `I/O error`. The following message points to `--skip-damaged`, but the main error does not tell which segment prevents the opening.

## 8. Service, RPC, GUI and systemd

### 8.1 Independence between GUI and recording

On the physical screen, with the `librescope_acqd --serve` service and the simulator (`12-gui-service-flow/`):

1. Recording initiated by RPC; GUI (`hantek_quick --service`) connected and showed the state.
2. GUI closed: the recording continued (64 → 118 blocks).
3. GUI reopened: reconnected to the ongoing session.
4. Stopped by RPC: GUI showed `simulado · finished`.
5. Manifesto `final: true`, `Normal`, 2 segments, 248 blocks, both `Complete`, 0 gaps.

Captures: `GuiFlow-recording-*.png`, `GuiFlow-reconnected-*.png`, `GuiFlow-finished-*.png`.

The same workflow was repeated with the **Hantek hardware** after the soak (`25-gui-service-usb/`). RPC started a Triggered recording on CH1 and CH8 (mask 0x81) with 20 s rotation. The GUI connected and displayed both 1 kHz square waves (CH1 at 2.15 Vpp and CH8 at 1.98 Vpp). Recording continued with the GUI closed (563 → 809 blocks), and reopening the GUI reconnected it. After stopping by RPC, it displayed `usb · …`. The manifest was `final: true`, `Normal`, with three `Complete` segments, 1,001 blocks, zero gaps or refusals, and a queue peak of one block.

Note: Launched from a shell without `DESKTOP_SESSION`, GUI does not detect the wayfire and shows two title bars. Opened from the desktop menu, the variable exists and the Qt decoration is turned off (`qml/main.cpp`). A selfstart or systemd launch needs to set `DESKTOP_SESSION` or `QT_WAYLAND_DISABLE_WINDOWDECORATION=1`.

A previous subscriber who subscribes to 20 Hz and never reads the socket (`17-slow-client/`) made the daemon's RSS go up from 26 to 33 MB in the first 10 s and stop there; the recording followed without gaps or refusals, and the memory did not return after disconnect (33 MB). The server only encodes a frame when the connection can receive it, so a stopped client does not accumulate frames.

### 8.2 systemd

Installation in stage (`DESTDIR=/var/tmp/r2-stage.LpO6`, `11-install-stage.log`): Headless binaries do not depend on Qt; `systemd-analyze verify` accepts the two units; `systemd-analyze security` gives exposure 5,6 (MEDIUM). No unit has been installed or enabled on the system.

Emulation with unit `systemd-run --user` (same `KillSignal=SIGINT`, `Restart=on-failure` and `TimeoutStopSec=60`): status lines in the journal every 5 s; restart after SIGKILL; clean stop on 0.72 s without disk pressure.

### 8.3 Package and installation route

The built GUI installed in stage (`DESTDIR`, `34-gui-install.log`) and the DEB generated in the Pi itself with `cpack -G DEB` (`35-cpack*.log`) contain the six binaries, the units, the udev rule, the licenses and the soak tools. DEB (arm64, 1.7 MB) declares the modules QML, `qt6-qpa-plugins`, `fonts-symbola` and recommends `qt6-wayland`; `apt-get install --simulate` accepted it in the Bookworm without dependencies missing (`35-apt-simulate.log`), and the binaries require maximum `GLIBC_2.34` and `GLIBCXX_3.4.30` (the system has glibc 2.36).

A menu shortcut was missing: in a touch-only Pi, opening the GUI required a terminal, and shell launch it shows the double-title bar (§8.1). The package now installs `librescope-quick.desktop` (accepted by `desktop-file-validate`) with the actions **Connect to local service** and **Full screen (touch)**. Session processes (`wayfire`, `wf-panel-pi`) have `DESKTOP_SESSION=LXDE-pi-wayfire`, which the applications opened by the menu inherit. Open the shortcut by the menu requires an operator touch and was not done.

The torques extracted from DEB executed the documented path in the [pi guide §4.1](../architecture/raspberry-pi-compatibility.md#41-end-to-end-workflow-on-pi-4) with the simulator (`36-install-path.log`): recording with rotation → manifesto audit (`final: true`, 3 segments, 0 gaps) → export crossing segments → interrupted session (final deleted manifesto, last truncated segment) → manifesto reconstructed with the segment ruptured in `omitted_segments` → recovered valid blocks (`RecordedGaps`) → export of the reconstructed manifesto. The `librescope_doctor` of the package reported 0 errors. `hantek_quick` of the package opened in `offscreen` without module error QML.

## 9. Experimental compression

`.lsrecx` v2 is still experimental, restricted to `benchmarks/compression/`; the production format does not change and `LSREC06` has not been created. Details in [`lsrec-compression-realtime-policy.md` §8.1](../benchmarks/lsrec-compression-realtime-policy.md#81-pi-validation-4-in-02122026).

### 9.1 Post-Rotation Compression (Arch P)

`AsyncPostRotationCompressor` has been hardened: existing destination refusal; prepares output in a temporary file; before publishing, rebuilds `.lsrec` from it and compares byte to byte to source; a sync failure in the directory counts as failure. The option to remove the original has been removed from the code (automatic removal is still off as requested by this round). `segments_verified` now means identical reconstruction.

### 9.2 CRC of corrupted origin

With `KeepInline`, an already corrupted origin was audited as `ByteExactComplete` with `original_crcs_verified = true`: `audit_integrity` would not check the CRC stored with the payload, and `reconstruct_lsrec` marked the check as true always. The bytes returned damaged without repair, but the label said "verified". Now the two functions check each CRC stored (also in split blocks), count `source_crc_mismatches` and classify as `SourceCrcMismatchPreserved`; Arch P rejects that origin.

### 9.3 Reader Cache

The budget was only the bytes of sample. In a real segment of Roll 8ch (9,767 blocks in 7 chunks), the heat held was 14,4× the count in `DecompressedChunk` and 21,7× in `SampleWindow`, because each small block turns a `SampleBatch` of 944 B with up to 16 own vectors. `put_cache` now measures the input; the heap/contado ratio was between 0,8× and 1,3× in all units, in Roll and Triggered (`20-cache/units.txt`).

### 9.4 Split blocks, indices and competition

- Corrupt central fragment: the block never returns as valid (new test).
- Index: 128 B per chunk with 8 channels and envelopes, then the 64 MiB limit of the index fits 524.288 chunks, about 36 h of Triggered 8ch in a single file. Above that the reader ignores the footer and scans the file without losing data. The rotation resolves; no hierarchical index has been created.
- Competing reading: a `ArchEV2Reader` per consumer, on the same file, on 4 threads and with TSan: 0 divergences and 0 warnings (`21-reader-concurrency/`). A shared instance remains unsupported.

### 9.5 Measurement with the catches of this round

`deadline_policy` on physical captures of the current revision (`19-deadline-policy.log`): 196/196 identical reconstructions byte to byte.

| Capture | Prazo 1 s | Prazo 30 s | No deadline |
|---|---:|---:|---:|
| Segmento do soak, Roll 8ch r10 (5 min) | 2,12× | 4,93× | 5,05× |
| Roll 8ch r8 | 3,28× | 4,45× | 4,45× |
| Scan 1ch | 3,32× | 4,13× | 4,13× |
| Triggered Auto 8ch | 2,08× | 2,08× | 2,08× |
| Triggered 0x55 Mask | 2,36× | 2,36× | 2,36× |

Reasons with CRC omitted and target of 64 KiB. The signals are the square calibration and noise of loose cables and do not estimate automotive signals.

A capture with real gap (simulator, 8 queue blocks with `drop` and disk pressure: 95 refusals, 1 gap, `RecordedGaps` audit) also passed: 28/28 identical reconstructions (`26-gapped/`).

### 9.6 Recommendation

- **Post-rotation (Arch P): You can go to Marco B** (insulated conversion and reading, out of the recording path), with the original still unplugged. The output is only published after reconstructed and compared byte to byte with the origin, and the damaged origins are refused. The compressor interference is still to be measured, with `nice`/`ioprio`, on a live recording on the same pendrive.
- **Native live compression: not yet.**With 1 s deadline, the real Roll 8ch ratio drops to ~2×; the display does not see the chunk open; the reader only works as an instance per consumer; and the cache budget only began to reflect the actual heat in this round. The `.lsrecx` v2 format should not be officialized.
- Segment rotation solves the index limit; there is no reason for hierarchical index now.

## 10. Interface on the 1024×600 screen

| Change | Motivo |
|---|---|
| `sim` device appears as **simulated** in the acquisition dialog and toolbar (internal identifiers have not changed) | The operator confused the simulator with hardware when viewing CH2 with a square |
| The service status text in the bar cuts to the right (`ElideRight`) and the spacer only takes place when the text is hidden | The 1024 px, with the recording seal, the cut on the left hid the device (`...inished`) |

Physical screen rendering profile, 30 s, internal simulator, with the USB soak and a built ASan (`nice 19`) running at the same time (`16-gui-profile/`):

| Backend | Quadros/s | Range p50 / p95 / p99 / max. | Render p50 / p99 / max. | CPU | RSS / PSS |
|---|---:|---|---|---:|---|
| OpenGL (QRhi, GLES 3.1) | 31,5 | 31 / 35 / 41 / 48 ms | 7 / 15 / 21 ms | 41% of a core | 176 / 130 MB |
| Vulkan | 31,5 | 31 / 36 / 41 / 54 ms | 5 / 17 / 45 ms | 39% | 170 / 128 MB |
| Software | 57,4 | 20 / 33 / 37 / 45 ms | 3 / 10 / 15 ms | 37% | 157 / 113 MB |

The backend software draws more frames, but 501 of the 1.630 arrive at less than 10 ms of the previous: they are redesigns without new data. The useful pace remains the cadence of the data (~31/s). The 1 round measured 31,3 quadros/s and 46% of CPU without the concurrent load.

Touch with your finger (including tweezers) gets the **operator**: Synthetic touch by `uinput` requires `sudo`, which this session did not have.

## 11. Operator's pendencies

- Real touch the panel, including tweezers.
- Reconnection of USB cable.
- Absolute calibration against external reference and generator test.
- Windows CI (`ObserveServiceRecordingAndSingleShot`) log: requires access to the repository in GitHub.
- Physical Soak of eight hours (manual, outside the criterion of completion of the plan).
- Assinar e publicar os commits.

## 12. Comandos

```bash
E=~/librescope-pi4-evidence/round2-2026-12-02-71db6567
# matriz USB física
$E/usb-matrix.sh ./build-pi-headless/librescope_acqd $E/09-usb-matrix
# soak físico de 1 h
python3 -I tools/run_manual_soak.py capture ./build-pi-headless/librescope_acqd $E/10-soak-1h \
  --seconds 3610 --rotate-seconds 300 --usb-timing
python3 -I tools/run_manual_soak.py validate ./build-pi-headless/librescope_acqd $E/10-soak-1h --min-span-seconds 3600
# latência de parada (rótulo, pressão 0/1, segundos)
$E/stop-latency.sh press-1 1 35
# perfil da GUI na tela (rótulo, segundos, ambiente)
$E/gui-profile.sh vulkan 30 QSG_RHI_BACKEND=vulkan
# compressão
./build-pi-bench/test_lsrec_compression
./build-pi-bench/benchmark_lsrec_compression --suite deadline_policy --work-dir /var/tmp/w \
  --input $E/10-soak-1h/roll_part0001.lsrec --input $E/09-usb-matrix/trig-auto-8ch.lsrec
```
