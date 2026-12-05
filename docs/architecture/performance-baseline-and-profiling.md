# Performance Baseline and End-to-End Profiling (G36)

The `benchmark_pipeline` target measures isolated steps with synthetic data. Run
`benchmark_pipeline --json caminho.json` to record a report with UTC date,
compiler, configuration, system, and architecture of the build. Unarguably
execution prints the results on the terminal. JSON identifies whether the
reported memory matches the current resident set or peak. Physical USB
validation, displayed rendering, and end-to-end competition requires own
testing.

Use `--sync-on-close` to measure closing with disk synchronization. The
report indicates the selected option and measures closing separately from
writing calls and index opening.

`--channels 1` or `--channels 8` selects the mask of the simulated acquisition
and capture LSREC. The other tests of DSP keep their synthetic loads fixed.
`--raw16` uses precalculated synthetic ADC counts. The standard profile records
physical values in float32. Generation and quantization are out of writing
measurement.

`--replay-cache-mib N` sets the limit of the internal block cache.
`--no-replay-cache` equals a zero limit. The two passages use the same
search sequence. JSON records hits, cache errors and estimated bytes. The
operating system cache remains active in both profiles.

## 1. Scope of historical measurements

The G36 round measured separate steps of the LibreScope1008C with software
generated signals. The range between callbacks characterizes the simulator.
Writing times include the system page cache. Decimation measures the work of
CPU that prepares geometry.
[current performance round](../benchmarks/performance-optimization-study.md)
e a [USB matrix in Pi 4](../goal/raspberry-pi4-production-validation-round2.md).

## 2. Testing & Hardware Environment
- **Operating System:** Windows 10/11 x86_64
- **Compilador:** GCC MinGW-w64 13.1.0 (`-O3 -DNDEBUG -std=c++23`)
- **Graphic Framework:**Qt 6.7.0 (Qt Quick Scene Graph RHI)
- **Biblioteca USB:** libusb-1.0.30
- **Data format:**LSREC v2 partitioned with CRC32 IEEE 802.3

## 3. Quantitative Baseline Results (Baseline G36)
The historical data below were collected with the target `benchmark_pipeline`.

| Pipeline Stage | Samples / Settings | Mediana | P95 | P99 | Standard Desv. | Flow/Rate |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: |
| **Simulator interval** | 8 channels, synthetic batches | 31.26 ms | 31.42 ms | 31.42 ms | 0.49 ms | 4.32 MB/s (1.13 MSa/s) of simulated data |
| **LSREC block writing with CRC32** | 8 channels $\times$ 500 Sa (4000 Sa/bloco) | 28.10 $\mu\text{s}$ | 94.70 $\mu\text{s}$ | 146.5 $\mu\text{s}$ | 28.55 $\mu\text{s}$ | **377.1 MB/s** Logical Writing |
| **Random Search and Indexed Reading** | 512 px window on long file | 384.8 $\mu\text{s}$ | 582.6 $\mu\text{s}$ | 645.9 $\mu\text{s}$ | 107.0 $\mu\text{s}$ | > 1.700 buscas/s |
| **20 Automatic Measures (8 channels)** | Janela Preview (4.000 Sa/canal) | 130.4 $\mu\text{s}$ | 146.9 $\mu\text{s}$ | 159.7 $\mu\text{s}$ | 6.78 $\mu\text{s}$ | 237.9 MSa/s |
| **20 Automatic Measures (8 channels)** | Average Window (20.000 Sa/canal) | 667.3 $\mu\text{s}$ | 732.7 $\mu\text{s}$ | 960.0 $\mu\text{s}$ | 43.7 $\mu\text{s}$ | 236.1 MSa/s |
| **20 Automatic Measures (8 channels)** | Long Window (100.000 Sa/canal) | 4.34 ms | 5.04 ms | 5.39 ms | 0.25 ms | 179.7 MSa/s |
| **FFT Radix-2 Hanning (1024 pts)** | 1024 bins espectrais com Hanning | 75.65 $\mu\text{s}$ | 91.80 $\mu\text{s}$ | 110.9 $\mu\text{s}$ | 11.8 $\mu\text{s}$ | > 13.000 FFT/s |
| **FFT Radix-2 Hanning (2048 pts)** | 2048 bins espectrais com Hanning | 153.9 $\mu\text{s}$ | 166.0 $\mu\text{s}$ | 184.2 $\mu\text{s}$ | 5.59 $\mu\text{s}$ | > 6.400 FFT/s |
| **FFT Radix-2 Hanning (4096 pts)** | 4096 bins espectrais com Hanning | 334.5 $\mu\text{s}$ | 361.4 $\mu\text{s}$ | 376.2 $\mu\text{s}$ | 16.1 $\mu\text{s}$ | > 2.900 FFT/s |
| **Mathematical channel ($A - B$)** | 50.000 amostras com unidades | 53.50 $\mu\text{s}$ | 185.5 $\mu\text{s}$ | 234.8 $\mu\text{s}$ | 48.7 $\mu\text{s}$ | - |
| **Plano X-Y Lissajous com Deskew** | 50.000 pairs with interpolation | 320.5 $\mu\text{s}$ | 478.3 $\mu\text{s}$ | 563.0 $\mu\text{s}$ | 53.6 $\mu\text{s}$ | - |
| **Scene Graph Decimation (8 channels)** | 100k Sa/canal, viewport de 1920 px | 401.5 $\mu\text{s}$ | 412.5 $\mu\text{s}$ | 415.4 $\mu\text{s}$ | 6.50 $\mu\text{s}$ | **0.4 ms de CPU** |

## 4. Memory Profile (Working Set / RSS)
- **RSS Initial (Process Charge):**3.59 MB
- **RSS Final (after 1000 blocks and 1M of decoded and recorded samples):**5.45 MB
- **Difference between RSS readings:**+1.86 MB. Two isolated readings do not measure allocations or retention over a session.

## 5. Platform Targets (SLA Performance for G37)
As required by the G36 acceptance criterion, the formal SLA targets were set:

### 5.1. Plataforma Desktop (x86_64, Windows / Linux)
- **Scene Graph:**60 FPS (continuous $\le 16.6\,\text{ms}$ table budget; P95 CPU $\le 10.0\,\text{ms}$).
- **Latency of DSP (20 measured in 8 channels):**P95 $\le 5.0\,\text{ms}$ for the 100k sample window; P95 $\le 0.5\,\text{ms}$ for the 4k sample window.
- **Disk recording (LSREC v2):** Sustained throughput $\ge 50\,\text{MB/s}$ with 0 block losses in the circular queue (`dropped_blocks == 0`).
- **RSS Memory Usage:**$\le 150\,\text{MB}$ during long-term continuous sessions.

### 5.2. Boarding Platform / SBC (Raspberry Pi 3B+ / Pi 4)

Planned goals, still unmeasured in Raspberry Pi. No recorded essay checks these numbers.

- **Scene Graph:**$\ge 30\,\text{FPS}$ stable (table budget $\le 33.3\,\text{ms}$; P95 CPU $\le 20.0\,\text{ms}$).
- **Latency of DSP (20 measured in 8 channels):**P95 $\le 15.0\,\text{ms}$ for 100k samples; P95 $\le 2.0\,\text{ms}$ for 4k samples.
- **USB intake:**The nominal rate describes the acquisition window.A physical measurement needs to count the samples received by the host per second in each mode.
- **RSS Memory Usage:**$\le 100\,\text{MB}$ under maximum display and recording load.

## 6. Identified Claws for Optimization (G37)
1. **20 Calculation Measures in Long Windows (100k Sa):**Consome ~4.3 ms per cycle.Achievable optimization via SIMD/AVX2 for vectorization of min/max, RMS and zero crossing count.
2. **Deskew interpolation in the X-Y Plan:**P95 of 478 $\mu\text{s}$ for 50k points. It can be optimized with prior decimation before interpolation.
3. **Allocation of intermediate buffers in Scene Graph:** Minimize `std::vector<float>` reallocations in the data passage between backend and frontend through reused buffers (`std::span` and block pools).
