# LibreScope1008C Performance Study

## Reference revision and environment

The study starts from the `6510aeb7` checkout, whose Git
`d99b47d214185b6ba2ccb339831e69916f426b35` tree is identical to that of the
`main` signed `e4f79bac` checkout. The checkout was clean. The final code
revision is `eb63f4a7` in the `dev`. The full round of the suite was made in
`67ff4265` before the diagnostic adjustments and instrumentation changes in
the benchmark.

| Ambiente | Observed Settings |
|---|---|
| VM native Windows | Windows 10 Pro 22H2, built 19045, QEMU Q35/ICH9, 12 exposed logic processors, AMD Ryzen 9 5900X presented to VM, 32 GiB, QEMU SATA virtual disk of 380 GiB |
| Toolchain Windows | MinGW GCC 13.1.0 x86-64, Qt 6.7.0, CMake 4.4.4 and Ninja 1.13.2 used. GCC 16.2.0 x86-64 available. LLVM and clang-tidy 23.1.3 available in x64, with a Clang i686 also in PATH |
| WSL2 | Ubuntu 24.04.3 x86-64, kernel 6.18.58.1, 12 logical processors, 15 GiB visible, virtual Linux disk with free 910 GiB in the initial configuration |
| Toolchain WSL2 | GCC 14.2.0, Clang 18.1.3, CMake 3.28.3, Ninja 1.11.1, Qt 6.4.2, libusb 1.0.27, Zstd 1.5.5 e LZ4 1.9.4 |
| WSL1 | `librescope-dev` and `llvmup-test` distributions installed. In `librescope-dev`, the kernel is 4.4.0-19041-Microsoft and `perf` is not in PATH |
| Hantek | VID:PID `0783:5725` enumerated in Windows, shared by USB/IP. `usbipd` registered a USBPcap filter present |

The Pi 4 ARM64 is the priority platform. The latencies and flows of VM and
WSL2 characterize only these environments.
[second round physics in Pi 4](../goal/raspberry-pi4-production-validation-round2.md)
records the previous one-hour test, the storage device, the 1024×600 screen
and simultaneous load conditions.

## Procedimento

In WSL2, place the build directory on the Linux file system. Use
`RelWithDebInfo` and frame pointers for the profile. Compile and run the
suite before collection. Run benchmarks with the completed build.

```bash
cmake -S . -B ~/ls-perf-6510 -G Ninja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_CXX_COMPILER=g++-14 \
  -DCMAKE_CXX_FLAGS=-fno-omit-frame-pointer \
  -DLIBRESCOPE_BUILD_BENCHMARKS=ON -DLIBRESCOPE_REQUIRE_COMPRESSION_EXP=ON \
  -DLIBRESCOPE_TEST_PYTHON_TOOLS=ON
cmake --build ~/ls-perf-6510 -j 6
xvfb-run -a ctest --test-dir ~/ls-perf-6510 -j 4 --output-on-failure
```

The `/usr/bin/perf` wrapper of Ubuntu asks for a version with the
identification of the WSL kernel. The binary in
`/usr/lib/linux-tools/6.8.0-151-generic/perf` ran `stat -e cpu-clock --
true`. The coverage of samples, batteries and events of each capture must be
registered before interpreting the profile. The kernel exposed context
exchanges and page defaults in the `perf stat` test. The PMU `cycles` and
`instructions` events returned `not supported`.

For each code comparison, keep the work volume and synchronization options
fixed. Run a heating run and five or more repetitions when feasible. Change the
order of versions when there is a risk of influence of the cache or temperature.
Register the population of each percentile and keep the captures, symbols and
logs in local directories ignored by Git.

## Historical evidence USB on Windows

The MCP etl2md opened the ETLs with the verified indexes. The catch below
serves as a context for the current baseline. The ETLs USB observes the wait
between dispatch and completion in the UCX, with CPU coverage and missing
staggering.

| Scene | ETL Window | Paired operations | P99 | Catch Review |
|---|---:|---:|---:|---|
| Physical Preview | 8,046 s | 3.568 | 355.6 µs | `948611c39ff3d1cf` |
| Preview with physical recording | 8,270 s | 3.543 | 409.1 µs | `d968d614aed37c93` |

Comparison with `compare`, `usb.transfer.ns` metric, P99 of each window.
There were zero events and buffers lost in both ETLs. The first had zero
shipments without pair and the second had one. The difference observed comes
from one window by scenario and does not estimate the causal effect of the
recording. Evidence `E1834/E1835` and `E4488/E4489`, respectively. 23.834
bytes transferred in the first ETL include protocol traffic.

In the historical capture `375296a092873395`, `usb.io` ordered by duration
located an initial reading of 213,0695 ms, with 64 bytes requested and 1
received (`E36/E37`). The next maximum was 9,8089 ms. The evidence of the
previous case associates the waiting to apply the tracks by means of markers
around `read_bulk`. Preserve the sequence USB and query frequencies until a
new measurement identifies a verifiable change.
[Case study in etl2md](https://github.com/Fabio3rs/etl2md-mcp/blob/main/docs/case-studies/hantek-usb-latency.md)

The passive diagnosis of this round enumerated the WinUSB interface. The
protocol test returned `LIBUSB_ERROR_ACCESS` in the opening. Current trials
use the simulator, replay and historical captures to characterize the paths.
The new WPR collection failed with `0xc5585011` while trying to enable the
CPU profile in the context of this session.

In the ETL historical system `7a55fa85bd1caa61`, the PID 11680 was
identified as `librescope_acqd.exe`. The `diagnose` calculated a P99 281,2
μs between 3.188 waiting pairs by CPU. The address ranking selected 1.849
samples, with the cells indisposable after exceeding the StackWalk budget.
The counter file of the same trial registered 0,1875 s of CPU in 25,83 wall
s, with the resident peak observed 11.63 MiB and private memory peak of 5,75
MiB.

| ETL history, PID 11680 | Paired operations | Bytes transferidos | P50 | P95 | P99 | Maximum |
|---|---:|---:|---:|---:|---:|---:|
| Logic Writing in LSREC | 101 | 63.188 | 36.5 µs | 128.4 µs | 247.1 µs | 726.1 µs |
| Logic Writing in stdout | 149 | 144.777 | 658.8 µs | 2,101.3 µs | 3,367.3 µs | 3,589.4 µs |
| Writing on disk, all paths assigned to PID | 112 | 835.584 | 469.3 µs | 699.1 µs | 1,005.4 µs | 1,610.4 µs |

The `file.io` view groups by path and the `disk.io` by device. Total disk
writing includes unattributed operations to the LSREC path. The PID
selection had 37 unresolved identities in I/O and 285 File in Disk I/O.
Evidence `E1679945` for LSREC, `E1701701` for stdout and `E716886` for disk.
Trace does not retain pairs of file synchronization for PID. Writing times
do not prove persistence.

## Functional baseline

The built WSL2 with Qt Quick, Widgets, headless and experimental compression
took 4 min 24 s in wall time with six jobs. The suite registered 501 tests.
494 passed, three were ignored for lack of locale or fixedures AMR optional
and failed four of Arch E v2 compression. The experimental readers used the
size of the structure in memory to determine the layout in order to
LSREC04/05. The structure won 608 bytes with the multipoint data, but the
affin disk extension continued with 196 bytes.

The `abeac828` commit uses the size serialized and valid size, version,
signature, CRC extension and identity. Experimental window readers retain
the multipoint curve. After the change, the 23 compression tests have
passed. Regression generates four layouts with the product writer, LSREC04
affine, LSREC05 affine rotated and LSREC06 multipoint with and without
identity. Checks CRCs, samples, converted voltage and identity.
Reconstruction in the original Arch E and v2 is compared byte to byte. The
standard recording file maintains the format of this review.

The same commit restores the forwarding of `--benchmark-frames` and
`--benchmark-replay` in the Qt Quick test executable. Before the change,
`--benchmark-frames --gtest_filter=Unused` was consumed by Google Test and
ran zero tests.

Two additional files were produced by the writer of `a55bc233`, prior to
multipoint calibration. The LSREC04 affine and the LSREC05 affine with identity
contain 128 blocks and mask 0x81, with different transformations in the CH1 and
CH8. The current reader approved structure, sequence and CRCs in
`--verify-file`. Selective export to CSV and the experimental trial `--suite
single --arch E` ended successfully for both.

| Build & Suite | Aprovados | Falhas | Pulados | CTest Wall |
|---|---:|---:|---:|---:|
| WSL2, reference with codecs and Qt | 494 | 4 | 3 | 41.57 s |
| WSL2, Qt Quick, Widgets, Headless and Codecs, before replay adjustment | 499 | 0 | 3 | 39.73 s |
| Windows x86-64, MinGW 13.1, Qt 6.7 and codecs before replay adjustment | 495 | 0 | 2 | 47.50 s |
| WSL2, Qt Quick compression and integration after benchmark refinement | 27 | 0 | 0 | 11.06 s |
| Windows, compression and Qt Quick integration after extension read correction | 27 | 0 | 0 | 12.29 s |
| WSL2 in `67ff4265`, full matrix | 500 | 0 | 3 | 40.70 s |
| Windows on `67ff4265`, full matrix | 496 | 0 | 2 | 50.06 s |
| WSL2 in `67ff4265`, headless ASan/UBSan, compression and focused subset | 175 | 0 | 0 | 10.52 s |
| WSL2 after diagnostic review, replay, compression and Qt Quick | 48 | 0 | 0 | 11.54 s |
| Windows after diagnostic review, replay, compression and Qt Quick | 48 | 0 | 0 | 14.32 s |
| WSL2 in `eb63f4a7`, compression | 23 | 0 | 0 | 0.84 s |
| Windows on `eb63f4a7`, compression | 23 | 0 | 0 | 1.19 s |

The Linux matrix includes the test of the headless installation and tests of
Python tools. The two jumps on both systems are optional ignition and injector
fixtures, missing in the configured path. WSL2 also jumped the location with
decimal comma. Sanitizers ran in separate Debug, with detection of leaks and
executables without PIE on the WSL2 bench. The filter covered replay, USB by
fixtures, calibration, recording, rotation, integrity, DSP, compression and
export.

## Pipeline e RPC no WSL2

We use a warm-up and five runs per configuration in the Linux filesystem. The
table shows the median between the five runs of the internal percentile of
each. The first step of the replay starts with the empty internal cache. The
second pass repeats the pattern of seeks. The page cache remained active.

Run the commands below in the build directory.

```bash
./benchmark_pipeline --channels 8 --raw16 --sync-on-close --json pipeline-raw.json
./benchmark_pipeline --channels 8 --no-replay-cache --json pipeline-sem-cache.json
./benchmark_pipeline --channels 8 --replay-cache-mib 32 --json pipeline-cache32.json
./librescope_ipc_bench ./librescope_acqd --channels 8 --seconds 4
./librescope_ipc_bench ./librescope_acqd --channels 8 --seconds 4 --push
```

| Operation | Population per implementation | P50 | P95 | P99 | Typical maximum |
|---|---:|---:|---:|---:|---:|
| Block Writing Raw16, 8 × 500 samples | 1.000 | 13.3 µs | 57.8 µs | 104.6 µs | 272.9 µs |
| Raw16 closing with sync | 1 | 34.10 ms | | | |
| Raw16 Open and Index | 1 | 16.54 ms | | | |
| Search Float32 no cache, repeat pass | 500 | 50.35 µs | 114.1 µs | 134.9 µs | 225.4 µs |
| Float32 search with 32 MiB budget, repeated passage | 500 | 23.50 µs | 40.3 µs | 98.6 µs | 212.0 µs |
| FFT Hann, 16,384 points | 50 | 529.3 µs | 686.2 µs | 1,011.8 µs | 1,011.8 µs |
| MATH A − B, 50 thousand samples | 100 | 69.4 µs | 138.7 µs | 189.9 µs | 200.8 µs |
| X–Y with sketch, 50 thousand points | 100 | 450.15 µs | 546.9 µs | 624.3 µs | 673.3 µs |
| Envelope min/max CPU, 8 × 100 mil em 1.920 colunas | 100 | 263.65 µs | 336.9 µs | 398.0 µs | 413.7 µs |
| 32 MiB History Ingestion and Avoidance | 3.000 | 7.9 µs | 15.5 µs | 55.9 µs | 155.6 µs |

The complete execution Raw16 lasted 1,7985 s, used 1,4663 s of CPU and
presented RSS peak of 39.06 MiB, medians between five executions. The writing
measurements per block are logical writing. Synchronized closing has its own
line. The apparent flow of 425.1 MiB/s during writing calls is influenced by
cache. The Float32 sample with cache contaminated 2.026 hits and 972 mises,
with 16.30 MiB retained. No cache, there was 2.998 mises.

| RPC simulated, 8 channels | Quadros novos/s | MiB/s | CPU daemon / cliente | RSS daemon/client Peak | P99 do status |
|---|---:|---:|---:|---:|---:|
| Poll every 50 ms | 9,0 | 1,396 | 3.8% / 2.0% | 28,3 / 19.2 MiB | 0.979 ms |
| Subscription, teto 20 Hz | 9,4 | 1,457 | 4.0% / 1.2% | 28,3 / 19.2 MiB | 0.986 ms |

Each RPC mode had five useful windows of four seconds after heating and
alternating order. CPU is a percentage of a core in wall time. Polling has
P50/P95/P99 round and round 0,707/0,943/1,127 ms, with 80 called by
execution. During the status measurement there is a second client with 100
ms range. The instrumentation distinguishes timestamp absence (`n=0
unavailable`) and measures the arrival cadence of the pushes apart. The
simulator does not provide the arrival timetamp of the USB device.

With the same simulator and five three-second runs, the following matrix
varies the client configuration and history. The 16,384 points request is
the RPC path used for analysis and measures data delivery. The FFT
calculations are measured by the DSP benchmark and the GUI execution.

| RPC Profile | Quadros novos/s | MiB/s | CPU daemon / cliente | Daemon RSS Peak | P99 entre pushes |
|---|---:|---:|---:|---:|---:|
| Preview only, 8 channels | 9,6 | 0,307 | 3.9% / 1.3% | 28.1 MiB | 148.28 ms |
| Analysis, 1 channel | 9,3 | 0,188 | 2.3% / 1.3% | 14.6 MiB | 120.36 ms |
| Analysis, 8 channels, request of 16,384 points | 9,3 | 1,438 | 4.3% / 1.3% | 28.3 MiB | 120.19 ms |
| Analysis and recording, 8 channels | 9,3 | 1,439 | 6.3% / 1.3% | 28.8 MiB | 120.97 ms |
| Analysis, 8 channels, history off | 9,5 | 1,466 | 3.0% / 1.6% | 12.3 MiB | 120.24 ms |
| Analysis, 8 channels, history of 4 MiB | 9,5 | 1,470 | 3.6% / 1.3% | 16.3 MiB | 120.14 ms |
| Polling lento, intervalo de 250 ms | 4,0 | 0,617 | 3.3% / 0.7% | 28.3 MiB | N/A |

To repeat, use `librescope_ipc_bench ./librescope_acqd --seconds 3` with
`--channels 1|8`, `--push`, `--no-analysis`, `--record`, `--fft-points
16384`, `--history-mib 0|4`, or `--interval-ms 250`. The automated churn
test has exercised 40 rounds of 12 customers, including unsubscription
change and unscrib-free disconnection. Slow polling measures consumer
cadence. The behavior of a subscriber who leaves the pipe saturar needs a
test of its own.

## Recording and durability

```bash
./benchmark_recording 2 gravacao-f32.lsrec 8 triggered --sync-on-close
./librescope_acqd --device sim --channels 8 --duration 3 --rotate-seconds 1 \
  --sync-on-close --output sessao.lsrec --verify
python3 /caminho/LibreScope1008C/tools/audit_soak_manifest.py --min-span-seconds 0 \
  ./librescope_acqd sessao.lsrec.manifest.json
```

In the five plays Float32 in WSL2, the benchmark recorded and verified 101
blocks per execution, without gaps or refusals. The medians between
executions were 5.99 MiB/s end to end of the simulator, 0.120 s of CPU and
10.96 MiB peak of RSS. The synchronized closing took 42.66 ms. The range of
callback up to writing had P50/P95/P99 of 0,429/0,793/0,889 ms. The largest
typical queue flush was 0.362 ms. In the five rotated executions, each final
manifest described three segments and 151 blocks, without gaps, with CRCs and
identity conferred.

To isolate format and rotation, the same writer received 1.000 eight-channel
blocks with 500 identical values per channel in each configuration. The four
configurations used sync and manifesto. The rotated ones maintained the
synchronization of segments in the background. There were five repetitions
and one heating, alternating the order. All final manifests passed in the
audit without gaps, with 1,000 blocks per session.

| Formato | Segmentos | P50 / P95 / P99 | Closure | CPU | Parede |
|---|---:|---:|---:|---:|---:|
| Raw16 | 1 | 24,9 / 101,4 / 361.9 µs | 86.97 ms | 63.77 ms | 135.67 ms |
| Raw16 | 4 | 15,6 / 59,9 / 322.8 µs | 94.14 ms | 45.64 ms | 126.69 ms |
| Float32 | 1 | 20,2 / 271,7 / 402.3 µs | 73.54 ms | 53.64 ms | 123.06 ms |
| Float32 | 4 | 21,4 / 307,8 / 575.0 µs | 177.02 ms | 74.26 ms | 236.19 ms |

The sum of the segments was about 7.66 MiB in Raw16 and 15.29 MiB in
Float32. In the unpaced rotational test, the closing also drains the sync
backlog. In the separate real-time capture test, periodic telemetry
recorded, for example, 43.82 ms for the largest segment sync in one run,
with peak row of a block. The P50 per isolated block does not replace the
total time measurement and durability.

In Windows with MinGW 13.1, the same isolated benchmark Raw16 used in WSL2
had P50 logical writing 12,7 μs, P99 140,6 μs and median 27.08 ms in sync.
The working set in the final reading was 8.97 MiB. The benchmark uses
buffers, file, temporization and own duration.

The simulated recording also ran along with the Arch E/Zstd experimental
compression of a LSREC06 of 256 MiB. In the five pairs, the median flow
remained around 6.0 MiB/s and all recordings were verified without gaps,
overruns or refusals. The P99 of callback until writing rose from 1,48 to
1.89 ms, and the longest typical time on the recorder rose from 1,29 to 2,14
ms. The trial included the I/O and CPU of the experimental process. The
synchronization policy of both paths remained independent.

## Qt Quick and presentation

The tests run the interface under Xvfb in VM and count both `frameSwapped`
and data update signals. Useful windows have two seconds after heating, five
runs per configuration.

| Backend observado | Area | FPS | Swaps / updates | P50 | P95 | P99 / typical maximum |
|---|---|---:|---:|---:|---:|---:|
| Software | 800×480 | 31,25 | 63 / 63 | 33.84 ms | 34.70 ms | 36.70 ms |
| Software | 1024×600 | 31,30 | 63 / 62 | 34.18 ms | 35.12 ms | 37.28 ms |
| Software | 1280×720 | 31,72 | 64 / 63 | 34.40 ms | 35.39 ms | 37.51 ms |
| OpenGL, Mesa llvmpipe | 1024×600 | 38,71 | 77 / 63 | 32.14 ms | 34.89 ms | 35.76 ms |

```bash
QT_QUICK_BACKEND=software xvfb-run -a ./librescope_quick_tests \
  --benchmark-frames 8 --benchmark-seconds 2 --benchmark-size 1024x600
QSG_INFO=1 QSG_RHI_BACKEND=opengl xvfb-run -a ./librescope_quick_tests \
  --benchmark-frames 8 --benchmark-seconds 2 --benchmark-size 1024x600
```

The observed OpenGL uses software rasterization. In the Windows offscreen
test, asking D3D11 resulted in backend Software. WSL2 did not bring a
configured ICD Vulkan. The results show a cadence of the Qt, without
confirmation of physical panel presentation. The touch synthesized in Qt
Quick used 12 touches on 1024×600 and led 2.27 ms on P50 and 5.68 ms on the
P95 release until the waveform layout change. Physical validation in Pi 4 has
its own record.

With the acquisition of a simultaneous daemon-simulated Roll and recording,
the 1024×600 interface in Software produced 9,51 swaps/s with deactivated
analysis and 9,46 swaps/s with FFT and MATH. The P95 of the swap interval was
118.19 ms and 121.26 ms, respectively, in five alternate pairs. The two
configurations had typical 19 updates in two seconds. The test with analysis
awaited a valid FFT of 16,384 samples and a MATH result of 17,000 samples.
Roll allows concatenating contiguous blocks of history. Triggered uses
independent windows by acquisition, and the simulator delivers 4,000 samples
per block in this mode. The simultaneous recording was closed and verified by
daemon.

The service started without acquisition used about 4.56 MiB of RSS and
presented 20 voluntary context exchanges every two seconds, with about one
CPU tick. The resolution of `/proc` counters in this test is 10 ms.

The interface copies the waveforms in the synchronisation of the Scene
Graph. The geometry isolated benchmark measures only vertices scanning and
preparation. Frame measurement includes the rest of Qt's pipeline, without
individual uploading, GPU and presentation. The round corrected the
alignment of the measurement table and the contrast of the replay labels.
The three images of README were captured in Qt Quick, with synthetic data
and real styles. The compact image was taken with a LSREC manifesto
generated by the simulator. The capture plays with `librescope_quick_tests
--exercise-readme-screenshots DIRETORIO MANIFESTO` in a viewport session of
at least 1600×900 and source with support for the toolbar symbols.

## Cost per lot and calibration

In the x86-64, `ChannelTransform` occupies 116 B and `SampleBatch` occupies
1.552 B before the allocations of the samples. The eight channels use Raw16
8.000 B and Float32 16.000 B for blocks with 500 samples per channel, as
well as methadata and retained capacity. The queue receives the full block
before preview. In the preview session there is a copy of the batch to
normalize or complete the representation, followed by a copy for history and
limited copy of physical values for the preview snapshot. The RPC history
can return Raw16 codes and volts from the same window. The profile of this
load does not measure individual allocations, so these sizes describe
capacity and copy points, with cost of CPU recorded in the intake scenario
of the previous table.

`benchmark_calibration` compares product function, conversion with batch
strategy selection and short linear search, and a LUT of 4.096 floats. The
inputs are deterministic, with pseudo-random ramps and sequences, in 500 and
16,384 samples blocks. Each execution has 16 heating conversions and 250
measurements for each combination. The conference compares Float32 bits in
4.096 codes for each profile, including extrapolation, gain, offset, tip and
inversion. The inverse conversion function remains the same and is covered by
the calibration suite.

LUT has 16 KiB per channel and cost approximately 22 μs to prepare in the
nine-point profile. For the long random block, delivered 0.647 ns/amostra, with
median 15.95 ns/amostra in the product conversion in the first round. The
decision to maintain LUT as an experiment considers the rate observed in
hardware, transformation invalidation, the eight simultaneous channels and the
cache in Pi 4. A LUT full of eight channels would have 128 KiB. A persistent
implementation would have to change the table along with profile, track, zero,
tip, offset or effective inversion. The short linear search has its own column
in CSV. The tests preserve the coefficients and normal floating point options.
On Windows, the CPU column of the microbenchmark uses `GetProcessTimes`. On
both systems, the times per block use `steady_clock`. Bit-bit comparison also
passed on the native Windows executable.

## CPU profile and comparison

```bash
perf record -e cpu-clock:u -F 499 --sample-cpu --call-graph fp -o pipeline.perf.data -- \
  ./benchmark_pipeline --channels 8 --raw16 --sync-on-close
perf report --stdio --no-children --sort srcline,symbol -i pipeline.perf.data
./benchmark_calibration > calibration.csv
```

The etl2md opened `f5acf7c543a64ddd` and `91ad80d74524929d` with 721 and 626
samples of CPU in user, respectively. In both samples, all samples were
decoded and linked to a pile. There were no reported losses. The `diagnose`
report found five partial records, seven timeless records in the first
profile and no waiting coverage or I/O in this set of events. `cpu.hotspots`
and `inspect S35` located the instruction and stack of the example `E61`.
The server has no root of configured local symbols. With the original ELF in
WSL2, `perf report` assigned 63.94% from the reference samples to the
measurement function and located the histogram lines and RMS integration per
cycle. `compare` confirmed the drop in sample count by complete execution.
The time gain below comes from five alternate executions per version,
measured outside `perf record`.

The `5d39e290` commit prevents testing the calibration strategy by sample,
maintains the order of the scale operations and reuses batch conversion. In
DSP, the histogram to finite batches avoids checking each value again. The
cycle RMS divides the sum of the integer intervals once and separately
preserves the two fractional tips. The differential comparison with the
initial code printed in hexadecimal the 20 results and indicators for 2.400
deterministic signals, with diverse levels, periodic waves, constants, NaN
and gaps. All coincided bit by bit in the build GCC 14 of the test. The same
2.400 cases also coincided with ARM64, compiled with GCC 13.3 and executed
on QEMU. This test test test testifies to the numerical results of the
cross-build. The flow of Pi 4 needs to be measured on the equipment. An
additional check compared byte to byte batch conversion and the inverse
conversion of the reference and candidate to 160 valid deterministic
profiles, giving the 4.096 codes in each profile. The files coincided in
x86-64 and in the ARM64 assay under QEMU.

| Subsistema | Workload | Baseline | Otimizado | Ganho | Validation |
|---|---|---:|---:|---:|---|
| Pipeline | CPU, Eight Channel Raw16, Synchronized Shutdown | 1,492 s | 1,378 s | −7.6% | Five pairs alternated |
| Pipeline | Wall, same load | 1,815 s | 1,708 s | −5.9% | Five pairs alternated |
| DSP | Measurements in 8 × 4 thousand, median | 160.80 µs | 144.35 µs | −10.2% | P95 rose from 239,0 to 253,6 μs |
| DSP | Measurements in 8 × 100 thousand, median | 4,245.55 µs | 3,814.40 µs | −10.2% | P95 dropped from 4.683,1 to 4.576,5 μs |
| DSP | Measurements in 8 × 250 thousand, median | 11,059.7 µs | 9,582.4 µs | −13.4% | P95 dropped from 12.327,2 to 10.648,2 μs |
| Calibration | In addition, random counts, 16,384 samples | 1,251 ns/amostra | 1,038 ns/amostra | −17.0% | Bits Float32 iguais |
| Calibration | Three points, same counts | 7,007 ns/amostra | 6,195 ns/amostra | −11.6% | Bits Float32 iguais |
| Calibration | Nine points, tip, offset and inversion, same counts | 15,234 ns/amostra | 15,173 ns/amostra | −0.4% | Inside the observed dispersion |

## Selective Replay of LSREC06

The synthetic fixture of 268,510,120 bytes contains 2,048 blocks Raw16 of
8,192 samples per channel, eight channels and a multipoint curve in CH1. The
reader audited it with zero corruption and zero gaps and the exporter
produced 512 samples of CH1 and CH8, numerically checked on the accuracy of
CSV. The replay was executed under virtual address limit of 128 MiB and
compared the Float32 output of CH1 with the expected curve in each window.
The limit is the process. The cache of the system pages is still subject to
the memory of WSL2. The same LSREC06 also passed the Arch E experimental
conversion with Zstd in an integrity run. The deliberately repetitive data
pattern serves to check the format.

The first trial compared zero internal cache and 32 MiB with the same
sequence of 500 repeated random seeks and 500 sequential windows of 512
samples. The complete cache accelerated sequential access, but each
selective miss decoded all channels and all samples of the block. The
product now uses slice reading in Raw16 block selective seeks larger than a
scan snippet. Access to the same block or contiguous advance reuses the
integral cache. The slice path reads and verifies the full payload CRC. Gain
comes from less conversion and retention of buffers.

| Subsistema | Workload | Baseline | Otimizado | Ganho | Validation |
|---|---|---:|---:|---:|---|
| Replay | Random search, median | 184.60 µs | 93.40 µs | −49.4% | 500 windows per run, selection CH1/CH8 |
| Replay | Random search, P95 / P99 | 427,50 / 680.70 µs | 183,30 / 242.90 µs | −57.1% / −64.3% | Five pairs with alternate order |
| Replay | Random search, typical maximum | 922.20 µs | 351.50 µs | −61.9% | Cinco pares |
| Replay | Sequential Seek after Random Round, Median | 7.2 µs | 7.1 µs | −1.4% | Cache heated by previous phases |
| Replay | Sequential Seek after Random Round, P95 / P99 | 173,40 / 236.80 µs | 303,40 / 420.10 µs | +75.0% / +77.4% | Block retention is smaller after the random round |
| Replay | RSS Peak under address limit of 128 MiB | 36.32 MiB | 16.29 MiB | −55.1% | Same fixture, selection and cache budget |

The opening with full index and envelope had medians of 539.66 ms and 618,10
ms. The section that builds the index did not receive the cache selection,
and the five openings of the reference ranged from 534,60 to 738.32 ms. The
initial condition was approximated with `POSIX_FADV_DONTNEED` over the file
before each execution. The 512 bins overview came out of the index in about
19 μs. The reader kept 31.63 MiB in the old cache and 12.05 MiB with the
selective policy in the same complete dash. The materialized
`BlockIndexEntry` type occupies 120 B. The internal index vectors and runes
have another layout.

Replay tests cover cache limits, corrupted file after indexing, gaps,
decimation, segments, and rotation. The new regression gives that the first
selective window of a large block preserves the curve without filling the
LRU, and that repeated readings recover the same values and become hits.
Full reading of a block maintains the normal cache policy. The writer’s
durability policy remains independent.

## Compilation and vectorization

The clean build of WSL2 took 264.47 s wall, with 955.37 s user and 170.68 s
system added between the processes. With changes in the shared header of
samples, the recompilation reached 133 steps and took 217.38 s wall in the
same configuration with six jobs. The suite of 502 tests of this build took
39.73 s, measured separately.

The longest units in the Ninja log include the Qt Quick (51.83 s smoke in the
initial build), the local service tests (30.63 s) and the compression test
(24.41 s). They are points for studying division of tests and dependencies of
headers. In the first compilation, the indexed replay led 19.05 s in the test
and 8.13 s in the reader. Arch E v2, the two compression suites, experimental
containers and the USB backend ranged from 6,38 to 12.33 s per file. The
initial link led 1.60 s in daemon, 1.93 s in Qt Quick and 2.61 s application
in the Qt Quick smoke. They are durations of competing tasks, without direct
equivalence in time of CPU.

The test below compiles only the calibration benchmark, without debugging
symbols, and measures five executions after heating. The largest resident
memory observed by a child when compiling the first variant GCC was 229 MiB.
Clang 18 generated `-ftime-trace` and the vectorization report. GCC
generated `-fopt-info-vec-optimized`. Reports identify vectorized four-width
loops and scalar loops in the search for curve segments.

| Compiler and level | Binary | In addition, long random trial | Nine points, long random test |
|---|---:|---:|---:|
| GCC 14, `-O2` | 35.944 B | 1,044 ns/amostra | 15,442 ns/amostra |
| GCC 14, `-O3` | 43.504 B | 0.488 ns/amostra | 15,070 ns/amostra |
| GCC 14, `-Os` | 24.200 B | 3,565 ns/amostra | 16,095 ns/amostra |
| Clang 18, `-O2` | 30.704 B | 0.513 ns/amostra | 18,079 ns/amostra |

The size and time of these four variants describe a small executable.
Distribution defaults remain the same. PCH, LLD, IPO and PGO are used as
toolchain alternatives. A representative result for them needs to include
full application link, Qt header dependencies, recording and replay profiles
in Pi 4. Previous codecs and filters studies have already compared SIMD with
self-vectored code. In this round, we have maintained portable
implementation without requiring AVX2 or a specific extension of ARM.

The comparison in the clang-tidy 23.1.3 covered eight units in the reference
and nine in the review with the microbenchmark. The collection, with the
extraction of the reference tree, took about ten minutes in the bench. No
unit gave parsing error nor additional diagnosis `clang-analyzer` appeared
in the comparison. The counts include old headser warnings and style
warnings in test banks. The review dealt with code access to the optional
experimental header, read-size conversions, comparison of timestamps and
constants of dimensions and scale. The fixed microbenchmark seed ensures the
repetition of the same codes. The logs and diagnostic differences are in
`.work/performance/`.

## Remaining physical validation

In the next native round of Pi 4, register temperature and throttling with
`vcgencmd measure_temp` and `vcgencmd get_throttled`, as well as frequency,
governor, storage, kernel, graphical backend and revision. Repeat the
cursor/FFT matrix in 1024×600, compare the LRU with 0 and 32 MiB in the same
LSREC06 and measure segment latency with sync in the background during a
Roll capture. Keep the mask and rate constant in each pair.

For USB, turn Triggered, Roll and Scan with a continuous mask and 0x81. In
each case register points delivered per second to the host, request duration,
CPU, queue, gaps and segment identity. Separate boot, regime and rotation.
Include a capture of pipe/arquivo under recording load and a real touch test.
Use a source checked for any amplitude test. The precision test in Pi 3B+ and
a new ETW collection with profiling permission need the corresponding
environment.

Auxiliary scripts and bottom-up logs on the bench are in
`.work/performance/`. Data on the Linux filesystem are under
`/root/ls-perf-6510/evidence` and the ASan/UBSan build in
`/root/ls-perf-asan`. The ETLs and the `perf.data` exported to the MCP are
under `C:\Traces\input`. These artifacts and the corresponding symbols are
outside the Git.
