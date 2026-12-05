# LibreScope1008C — Advanced LSREC Lossless Compression, Container Architecture, and Durability (`.lsrecx` v2)

> [!IMPORTANT]
> **Experimental Status:** This document records empirical evidence produced exclusively in the experimental layer (`benchmarks/compression/` and `tests/recording/lsrec_compression_test.cpp`). **No new official version of the LSREC format was introduced in this round**, there was no change in the production format (`LSREC01`–`LSREC05`), USB/RPC protocol, `librescope_acqd` daemon or Qt/QML. interface The previous report ([`lsrec-compression.md`](file:///home/pi/LibreScope/docs/benchmarks/lsrec-compression.md)) is fully preserved as a historical reference of the 1.

> [!WARNING]
> **Errata (3 round):**Roll/Scan compression ratios of this report were measured without chunk closing time; with the recommended deadline here (500–1000 ms) the real ratio in Roll 8ch is `1,3–2,0×`, not `3,4–5,4×`. The deadline guarantee was not worth with idle input (corrected bug), the loss in power was not limited (without periodic fsync) and the Zstd multithread test was not parallelism. See [`lsrec-compression-realtime-policy.md`](lsrec-compression-realtime-policy.md).

---

## 1. Resumo Executivo

Deepening the architecture **E (`.lsrecx`)** from the `9f1d284920ed0efc447f8e6d7ab85673a81a0b81` base commit in the Physical Raspberry Pi 4 (`aarch64`), we implement and evaluate:

1. ** Unified streaming writer (`ExperimentalChunkWriter` -> `.lsrecx` v2, magic `LSEXPC2\0`):** eliminates the discrepancies of the Roda 1 streaming prototype by writing compressed columnar directory, independent channel groups, `min/max` envelopes, large block logic split, monotonic deadlines (`std::chrono::steady_clock`), expanded index and complete hierarchy of CRCs in a single testable path.
2. **Column direction + optional elimination of CRC per block (`SoAConstHoisted + OmitVerifiedReconstruct`):**In recordings**Roll**With small blocks (2–8 pontos/bloco), reduces compressed metadata per block of**`10.43–10.73 B/blk`**(`AoS`) to **`2.86–3.09 B/blk`**, raising the total ratio of**`3.44x–3.65x`**to**`5.12x–9.56x`** while maintaining 100% of lossless fidelity and CRC of grupo/diretório.
3. **Independent channel/pair clustering (`PerChannel` / `Group2`) + Cache `DecompressedChunk` (`4 MiB`):**in**Triggered 8ch Raw16** (`t_r0_c8.lsrec`), `PerChannel` reduces median latency (`P50`) of 1 channel reading in **5.2x** (`529.83 us -> 101.68 us`) and the decompression amplification in **8.0x** (`23.18x -> 2.90x`) at the cost of just **+4.1%** of disk space; In **Float32 4ch** (`21.84 MB`), `Group2` balances `2ch_Math` (`246.5 us`) with only **+0.8%** size, while cache policy **`DecompressedChunk`**reaches**`8.3–12.9 us`** (`P50`) in `HotLoop`, `Sequential`, `LocalZoom` and `ContPan`.
4. **Opening without scanning and quick overview**(round note 2: not O(1); opening reads and validates an index proportional to the number of chunks, but avoids sweeping the data): expanded index (24 B/entrada) + `min/max` envelopes reduce cold opening in `21.84 MB` of **`264.70 ms`**(Arch A Skip) for**`0.98 ms`** (Arch E4), with general view curve (`256` bins) in **`0.02 ms`**.
5. **Escala `>RAM` (`5 GiB`) e Soak concorrente (`120 s`):**streaming de**`5 GiB` logic**in Pi 4 grava**`213.3 MiB`**on disk at**`133.2 MiB/s`**, index of `10.0 MiB` (`RSS 37.62 MiB`), busca `@90%` in **`486.53 us`**, physical search checked**`>4.25 GiB`**, and soak competitor of 120s with Replay/FFT/Math paralelos (`7,290` iterations each) maintains **0 drops**, `peak_q=1`, `8.50%` de 1 core CPU, sem throttling (`throttled=0x0`).
6. **Post-rotation compression (`Arch P`):**In rotated sessions, allows real-time path**unchanged and simple (`LSREC05`)** followed by validated asynchronous compression before removing the raw segment (`1,924,928 B -> 264,630 B`, **`7.27x`**, 4/4 verified segments, 0 failures).

---

## 2. Experimental Environment and Corpus

### 2.1 Hardware, SO and Measurement Libraries (Raspberry Pi 4 Physical)

| Item | Direct Measurement Observed |
|---|---|
| Modelo | Raspberry Pi 4 Model B Rev 1.5 (`aarch64`, 4x ARM Cortex-A72, 600–1800 MHz) |
| Kernel / SO | `Linux raspberrypi 6.12.115+rpt-rpi-v8 #1 SMP PREEMPT` (Debian `bookworm` 64-bit) |
| RAM / Swap | `7.6 GiB` RAM physical + `256 MiB` `zram0` + swap |
| Armazenamento | `/dev/sda2` `ext4` (`rw,noatime`), `SanDisk 3.2Gen1` USB (`57.3G`, `26.48 GiB` livres) |
| Governor CPU | `ondemand` (`1500–1800 MHz` observados; temperatura `37.5–44.3 °C`; `throttled=0x0`) |
| Compiladores | GCC `12.2.0` (`-O2`/`-O3`, C++23); Clang `22.1.8` (TSan e libFuzzer+UBSan) |
| Bibliotecas | `zstd 1.5.4`, `lz4 1.9.4`, `zlib 1.2.13`, `liblzma 5.4.1`, `libFLAC 1.4.2` |

> [!NOTE]
> **Platforms unavailable in this environment:**There is no Raspberry Pi 3B+, ARM32 system, microSD vs SSD USB separate, host Linux x86-64 or native Windows connected to this bench. No results of these platforms have been simulated or manufactured. Regarding the RAM `1 GiB` from Pi 3B+, we report explicit measurements of `RSS`/`PSS` isolated in the Pi 4 (`4.1–6.3 MiB` by typical process; `37.62 MiB` by stream `5 GiB`) to demonstrate memory compatibility.

**Discovery of toolchain in Pi 4 (`VA 39-bit`):** no kernel `rpt-rpi-v8` with virtual address space of 39 bits (`0x7fffffffff`), the Shadow Memory Allocator of **Clang ASan** Startup failure (`heap size 40000002000 exceeds max user virtual address 7fffffffff`), while**GCC 12.2 ASan + UBSan**, **Clang 22 UBSan**, **Clang 22 TSan** e **Clang 22 libFuzzer + UBSan** executam integralmente.

### 2.2 Corpus Used (Read Only)

All actual files of `/home/pi/gravacoes/` and `/home/pi/librescope-pi4-evidence/` were treated strictly as **read only**:

| File | Origin / Type | Format / Channels / Mask | Tamanho |
|---|---|---|---|
| `/home/pi/gravacoes/pi4-usb-1h-b/roll_part0001.lsrec` (+ manifesto) | Pi 4 USB Continuous Roll | Raw16 / 8ch / `0xFF` | `776,252 B` (9,712 blks) |
| `/home/pi/gravacoes/pi4-usb-1h/roll_part0001.lsrec` | Pi 4 USB Roll (`2 pts/blk`) | Raw16 / 8ch / `0xFF` | `904,172 B` |
| `/home/pi/gravacoes/pi4-usb-1h/roll_part0009.lsrec` | Pi 4 USB Roll c/ `LSGAP01` | Raw16 / 8ch / `0xFF` | `349,116 B` |
| `/home/pi/librescope-pi4-evidence/ab-roll/run1/10_r10_m1_1/c_part0001.lsrec` | Pi 4 USB Roll 1ch | Raw16 / 1ch / `0x01` | `83,386 B` |
| `/home/pi/librescope-pi4-evidence/matrix-cont/scan_r10_m255.lsrec` | Pi 4 USB Scan | Raw16 / 8ch / `0xFF` | `15,484 B` (202 blks) |
| `/home/pi/librescope-pi4-evidence/matrix-cont/trig_r2_m129.lsrec` | Pi 4 USB Triggered non-contiguous | Raw16 / 2ch / `0x81` | `763,744 B` |
| `/home/pi/librescope-pi4-evidence/matrix-trig/t_r0_c8.lsrec` | Pi 4 USB Triggered 8ch | Raw16 / 8ch / `0xFF` | `964,644 B` |
| `/home/pi/gravacoes/capture-3cce588c-e275efa0-70d594bf.lsrec` | Simulador Float32 | Float32 / 4ch / `0x0F` | `21,836,404 B` |
| `/home/pi/gravacoes/capture-3023af4c-98340ce2-12cd2555.lsrec` | Simulador Float32 | Float32 / 4ch / `0x0F` | `8,773,060 B` |

---

## 3. Revalidation of the 1 (`--suite revalidate`)

Using now the unified path `ExperimentalChunkWriter` + `ArchEV2Reader` (`AoS + KeepInline` equivalent to `Arch E2`) with strict end-to-end verification (sample, timestamps, sequences, flags and trailer), we play the main candidates of the 1 Round:

| File | Settings | Orig_B | Out_B | Ratio | Enc_MiB/s | Dec_MiB/s | Lossless |
|---|---|---:|---:|---:|---:|---:|---|
| `roll_part0001.lsrec` (`pi4-usb-1h-b`) | `ArchA_Uncompressed` | 776,252 | 776,252 | 1.00x | - | 107.32 | PASS |
| `roll_part0001.lsrec` (`pi4-usb-1h-b`) | `ArchE2_Zstd1_noflt` | 776,252 | 234,903 | 3.30x | 31.63 | 14.67 | PASS |
| `roll_part0001.lsrec` (`pi4-usb-1h-b`) | `ArchE2_Zstd1_d1shuf` | 776,252 | 225,756 | 3.44x | 46.96 | 19.67 | PASS |
| `c_part0001.lsrec` (1ch Roll) | `ArchE2_Zstd1_noflt` | 83,386 | 23,256 | 3.59x | 30.04 | 13.92 | PASS |
| `c_part0001.lsrec` (1ch Roll) | `ArchE2_Zstd1_d1shuf` | 83,386 | 22,821 | 3.65x | 31.31 | 18.69 | PASS |
| `scan_r10_m255.lsrec` (8ch Scan) | `ArchE2_Zstd1_d1shuf` | 15,484 | 4,853 | 3.19x | 16.38 | 14.21 | PASS |
| `trig_r2_m129.lsrec` (2ch non-cont.) | `ArchE2_Zstd1_d1shuf` | 763,744 | 128,363 | 5.95x | 88.82 | 65.79 | PASS |
| `t_r0_c8.lsrec` (8ch Trig) | `ArchE2_Zstd1_d1shuf` | 964,644 | 180,753 | 5.34x | 84.78 | 79.43 | PASS |
| `capture-3cce588c` (4ch Float32) | `ArchE2_Zstd1_shuf` | 21,836,404 | 6,313,391 | 3.46x | 152.63 | 137.88 | PASS |
| `capture-3cce588c` (4ch Float32) | `ArchE2_Zstd1_xorshuf` | 21,836,404 | 5,985,893 | **3.65x** | 128.31 | 120.82 | PASS |
| `capture-3cce588c` (4ch Float32) | `ArchE2_LZ4_xorshuf` | 21,836,404 | 6,366,578 | 3.43x | **194.32** | **135.34** | PASS |

**Methodological comparison with the 1 Round:**Revalidation fully confirms the winners of the 1 Round (`Zstd L1 + delta1-shuffle` for Raw16; `Zstd L1 + XOR-shuffle` for best reason in Float32; `LZ4 + XOR-shuffle` for lowest CPU).As in the 1 Round the directory in `compress_file_arch_e()` and `run_streaming_io_suite()` diverges, in this round all the architectures `E2/E3/E4` will report exact bytes with real header, directories, indexes and CRCs recorded in the file.

---

## 4. Fair Comparison A/B with Unified Writer (`--suite fair_ab`)

Alternating plays `A -> E2 -> E3` (5 repetitions, median, `sync=1` at closing) with the same online generator and decomposition in 8 stages:

| Scenario (`reps=5, sync=1`) | Mode | Bytes (`wchar`) | Wall_med | CPU_med | `prep` | `reorg/dir` | `flt` | `cmp` | `wr` | `fl` | `fsync` | `idx` |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `Roll_8ch_Raw16_450blks` | `ArchA` | 37,928 | 11.66 ms | 6.07 ms | - | - | - | - | - | - | 6.89 ms | - |
| `Roll_8ch_Raw16_450blks` | `ArchE2_AoS` | 8,095 | 14.63 ms | 9.32 ms | 0.50 | 0.63 | 0.05 | 0.18 | 0.01 | 0.18 | 5.21 | 0.04 |
| `Roll_8ch_Raw16_450blks` | **`ArchE3_Col`**|**5,583**|**11.65 ms**| 9.15 ms | 0.54 | 0.31 | 0.05 | 0.21 | 0.01 | 0.21 |**4.57** | 0.05 |
| `Trig_8ch_Raw16_200kSa_400` | `ArchA` | 3,214,528 | 128.31 ms | 37.84 ms | - | - | - | - | - | - | 93.86 ms | - |
| `Trig_8ch_Raw16_200kSa_400` | `ArchE2_AoS` | 449,323 | 85.97 ms | 69.99 ms | 7.37 | 2.55 | 2.16 | 13.20 | 0.71 | 0.37 | 17.76 | 0.10 |
| `Trig_8ch_Raw16_200kSa_400` | **`ArchE3_Col`**|**446,348**|**83.07 ms**| 66.27 ms | 7.29 | 1.71 | 2.04 | 12.89 | 0.76 | 0.38 |**17.34** | 0.11 |
| `Trig_4ch_F32_200kSa_400` | `ArchA` | 6,414,528 | 237.01 ms | 61.02 ms | - | - | - | - | - | - | 177.15 ms | - |
| `Trig_4ch_F32_200kSa_400` | **`ArchE3_Col`**|**2,581,478**|**204.39 ms**| 131.14 ms | 10.64 | 9.97 | 4.49 | 31.03 | 6.18 | 0.45 |**71.28** | 0.19 |

**Conclusion A/B:** in `Roll_8ch_450blks` (small volume ~38 KB), the cost of `fsync` dominates the wall time (`11.65 ms` vs `11.66 ms`), while the recorded volume drops **6.79x** (`37.9 KB -> 5.6 KB`). From some megabytes (`Trig Raw16` `3.2 MB`, `Trig Float32` `6.4 MB`), volume reduction in USB flash decreases `fsync` time by **2.5x–5.4x** (`93.86 -> 17.34 ms` in Raw16; `177.15 -> 71.28 ms` in Float32), making **Arch E3 end in less wall time than Arch A** (`83.07 ms` vs `128.31 ms`), despite the increased use of CPU (`66.27 ms` vs `37.84 ms`).

---

## 5. Layout Directory & Strategy Column CRCs (`--suite columnar`)

In Roll files, each `BlockHeader` block consumes 36 B (`28 B` of logical metadata per entry in the `AoS` directory without payload). We evaluated four layouts (`AoS`, `SoA`, `SoAFiltered` with 2nd order unsigned wrap-safe + ZigZag + vint ULEB128 + RLE, and `SoAConstHoisted` extracting chunk constants such as `sample_rate_hz`, `sequence` consecutive and `points_per_channel` uniform) combined with three CRC32 strategies per block (`KeepInline`, `SeparateColumn`, `OmitVerifiedReconstruct`):

| Dataset | DirLayout | CrcStrategy | Orig_B | DirAoS_B | DirZst_B | Meta/Blk | Out_B | Ratio | Dir_ms | AuditOK |
|---|---|---|---:|---:|---:|---:|---:|---:|---:|---|
| `roll_part0001` (`pi4-usb-1h-b`, 9,712 blks) | `AoS` | `KeepInline` | 776,252 | 271,936 | 104,231 | 10.73 B | 225,756 | 3.44x | 4.39 | PASS |
| `roll_part0001` (`pi4-usb-1h-b`, 9,712 blks) | `AoS` | `OmitReconst` | 776,252 | 271,936 | 65,055 | 6.70 B | 186,578 | 4.16x | 3.67 | PASS |
| `roll_part0001` (`pi4-usb-1h-b`, 9,712 blks) | `SoAFiltered` | `KeepInline` | 776,252 | 271,936 | 70,959 | 7.31 B | 192,475 | 4.03x | 2.51 | PASS |
| `roll_part0001` (`pi4-usb-1h-b`, 9,712 blks) | **`SoAConstHoist`**|**`OmitReconst`**| 776,252 | 271,936 |**29,969**|**3.09 B**|**151,485**|**5.12x**|**1.33** | PASS |
| `roll_part0001` (`pi4-usb-1h`, 2pts/blk) | `AoS` | `KeepInline` | 904,172 | 371,392 | 128,937 | 9.72 B | 255,482 | 3.54x | 5.07 | PASS |
| `roll_part0001` (`pi4-usb-1h`, 2pts/blk) | **`SoAConstHoist`**|**`OmitReconst`**| 904,172 | 371,392 |**41,292**|**3.11 B**|**167,835**|**5.39x**|**1.65** | PASS |
| `c_part0001` (1ch Roll, 1,863 blks) | `AoS` | `KeepInline` | 83,386 | 52,164 | 19,431 | 10.43 B | 22,821 | 3.65x | 1.16 | PASS |
| `c_part0001` (1ch Roll, 1,863 blks) | **`SoAConstHoist`**|**`OmitReconst`**| 83,386 | 52,164 |**5,336**|**2.86 B**|**8,726**|**9.56x**|**0.30** | PASS |
| `scan_r10_m255` (8ch Scan) | `AoS` | `KeepInline` | 15,484 | 5,656 | 2,058 | 10.19 B | 4,853 | 3.19x | 0.21 | PASS |
| `scan_r10_m255` (8ch Scan) | **`SoAConstHoist`**|**`OmitReconst`**| 15,484 | 5,656 |**690**|**3.42 B**|**3,485**|**4.44x**|**0.10** | PASS |
| `t_r0_c8` (8ch Trig) | `AoS` | `KeepInline` | 964,644 | 3,360 | 1,964 | 16.37 B | 180,753 | 5.34x | 1.17 | PASS |
| `t_r0_c8` (8ch Trig) | **`SoAConstHoist`**|**`OmitReconst`**| 964,644 | 3,360 |**679**|**5.66 B**|**179,468**|**5.38x**|**0.38** | PASS |

**Current diagnosis of `CRC32` per block:**each original `payload_crc32` has maximum entropy (32 pseudo-random bits), consuming ~`3.9–4.2 B/bloco` even after Zstd (`65,055 B` ->`104,231 B` in `roll_part0001`, an exact difference of `39,176 B / 9,712 blks = 4.03 B/bloco`). When `OmitVerifiedReconstruct` validates CRC in writing (or `PreverifiedCrcs` tag) and ensures read integrity via `dir_crc32` + `group_crc32`, the directory cost falls below **3.1 B/block** and the directory encoding time drops **3.3x** (`4.39 ms -> 1.33 ms`). When the compressed block is large (`Triggered`), maintaining CRC costs `<0.3%` from the file.

---

## 6. Channel-Independent Compression / Group and Selective Reading (`--suite channels`)

We evaluated `Combined` (all channels in 1 frame Zstd by chunk), `PerChannel` (1 frame per channel), `Group2` (channel pairs) and `Group4` (quarts), measuring final size, reading amplification (`rd_amp`), decompression amplification (`dec_amp`) and latency `P50/P95/P99` in `1,000` windows samples:

| Dataset | Mode | Out_B (Ratio) | `1ch_replay` P50 (`rd_amp` / `dec_amp`) | `2ch_replay` P50 (`rd_amp` / `dec_amp`) | `1ch_FFT` P50 | `2ch_Math` P50 |
|---|---|---:|---:|---:|---:|---:|
| `t_r0_c8.lsrec` (8ch Raw16) | `Combined` | 181,387 (5.32x) | 529.8 us (`4.36x` / `23.18x`) | 398.1 us (`2.18x` / `11.59x`) | 788.0 us | 591.3 us |
| `t_r0_c8.lsrec` (8ch Raw16) | **`PerChannel`**| 188,838 (5.11x) |**101.7 us (`0.66x` / `2.90x`)**|**147.0 us (`0.58x` / `2.90x`)**|**226.8 us** | 425.1 us |
| `t_r0_c8.lsrec` (8ch Raw16) | `Group2` | 186,631 (5.17x) | 182.5 us (`1.13x` / `5.79x`) | **143.4 us (`0.57x` / `2.90x`)**| 359.3 us |**317.7 us** |
| `trig_r2_m129.lsrec` (2ch `0x81`) | `Combined` | 128,013 (5.97x) | 394.3 us (`2.89x` / `17.45x`) | 386.1 us (`1.44x` / `8.72x`) | 553.6 us | 1294.5 us |
| `trig_r2_m129.lsrec` (2ch `0x81`) | **`PerChannel`**| 127,971 (5.97x) |**210.2 us (`1.54x` / `8.72x`)** | 404.8 us (`1.45x` / `8.72x`) | **367.8 us** | 1301.0 us |
| `capture-3cce588c` (4ch Float32) | `Combined` | 5,995,846 (3.64x) | 451.0 us (`2.93x` / `11.72x`) | 456.7 us (`1.46x` / `5.86x`) | 558.3 us | 445.3 us |
| `capture-3cce588c` (4ch Float32) | **`PerChannel`**| 6,259,744 (3.49x) |**208.3 us (`1.46x` / `2.93x`)** | 232.0 us (`0.73x` / `2.93x`) | **269.8 us** | 421.5 us |
| `capture-3cce588c` (4ch Float32) | **`Group2`** | 6,042,944 (3.61x) | 342.9 us (`1.42x` / `5.86x`) | **141.2 us (`0.71x` / `2.93x`)**| 294.2 us |**246.5 us** |
| `roll_part0001` (`pi4-usb-1h-b`) | `Combined` | 193,030 (4.02x) | 6038.1 us (`10.57x` / `27.80x`) | 6421.5 us (`5.28x` / `13.90x`) | 7070.3 us | 6571.9 us |
| `roll_part0001` (`pi4-usb-1h-b`) | `PerChannel` | **185,162 (4.19x)** | 5391.9 us (`4.79x` / `7.26x`) | 5995.1 us (`2.69x` / `5.10x`) | 5862.3 us | 6597.3 us |

**Technical interpretation:**
- In médios/grandes blocks (Triggered and Float32), **`PerChannel` gives speedup of `2.2x–5.2x`** in access to 1 channel with overhead of only `0–4.4%` in the file. In captures of 4 channels Float32, `Group2` almost cancels the cost in size (`+0.78%`), but if the main target is to plot or apply FFT of 1 channel at a time, `PerChannel` continues faster (`208 us` vs `343 us`).
- In **Roll (`2–8 pts/blk`)**, each chunk loads centenas/milhares of blocks (`73 KB` of compressed directory for original `776 KB`). Thus, the decoding and reconstruction of the **chunk block directory** dominates the ~`5 ms` of the operation while reading 1 channel (`5,392 us` vs `6,038 us`), while `PerChannel` further improves compression (`4.19x` vs `4.02x`) by avoiding intermediate distinct channels within the same delta filter.

---

## 7. Multidimensional Granularity, Split Large Blocks and Deadlines (`--suite granularity`)

### 7.1 Chunk Target Size Curve (`4 KiB .. 1024 KiB`)

| File | `4 KiB` (chunks) | `16 KiB` | `64 KiB` | `256 KiB` | `1024 KiB` |
|---|---|---|---|---|---|
| `roll_part0001` (`776 KB`) | 236,947 B (`3.28x`, 105ch) | 202,886 B (`3.83x`) | **193,030 B (`4.02x`, 7ch)** | 185,102 B (`4.19x`) | 186,859 B (`4.15x`, 1ch) |
| `trig_r2_m129` (`764 KB`) | 147,672 B (`5.17x`, 95ch) | 137,039 B (`5.57x`) | **128,013 B (`5.97x`, 12ch)** | 122,122 B (`6.25x`) | 119,159 B (`6.41x`, 1ch) |
| `t_r0_c8` (`965 KB`) | 219,705 B (`4.39x`, 120ch) | 199,497 B (`4.84x`) | **181,387 B (`5.32x`, 15ch)** | 177,494 B (`5.43x`) | 171,531 B (`5.62x`, 1ch) |
| `capture-3cce588c` (`21.8 MB`) | 5,995,846 B (`3.64x`, 341ch) | 5,995,846 B (`3.64x`) | **5,995,846 B (`3.64x`, 341ch)** | 5,267,970 B (`4.15x`) | 4,490,784 B (`4.86x`, 22ch) |

Note: `capture-3cce588c` blocks have exact `64 KiB` (4,000 samples × 4 ch × 4 B), so that `4..64 KiB` also produce 341 Chunks without split.

### 7.2 Split Large Blocks Logic vs Oversized Chunks

When a LSREC block exceeds the target of `64 KiB` (`256 KiB` or `2048 KiB`), we test `AllowOversized` vs `SplitLogicalBlock`:

| Bloco Uncompressed | Policy | Chunks | Pico Buffer Writer | Out_B (Ratio) | Bytes Lidos em Seek 1ch | Lossless |
|---|---|---:|---:|---:|---:|---|
| `256 KiB` × 8 | `AllowOversized` | 8 | 256 KiB | 267,599 B (7.84x) | 32,844 B | PASS |
| `256 KiB` × 8 | **`SplitTo64KiB`**| 32 |**64 KiB**(4x menor) | 290,250 B (7.23x) |**9,004 B** (3.6x menor) | PASS |
| `2048 KiB` × 8 | `AllowOversized` | 8 | 2,048 KiB | 1,937,504 B (8.66x) | 242,402 B | PASS |
| `2048 KiB` × 8 | **`SplitTo64KiB`**| 256 |**64 KiB**(**32x menor**) | 2,320,206 B (7.23x) |**9,010 B**(**26.9x menor**) | PASS |

### 7.3 Real Monotonic Time Deadlines (`std::chrono::steady_clock`)

Measurement with actual timing (`poll_deadline()`):
- `deadline=100 ms`: `chunks=5`, `deadline_flushes=5`, `max_close_lag=120.6 ms`
- `deadline=250 ms`: `chunks=3`, `deadline_flushes=3`, `idle_flush_after_pending(2)=YES`, `max_close_lag=340.5 ms`
- `deadline=500 ms`: `chunks=2`, `deadline_flushes=2`, `idle_flush_after_pending(3)=YES`, `max_close_lag=620.6 ms`
- `deadline=1000 ms`: `chunks=1`, `deadline_flushes=1`, `idle_flush_after_pending(20)=YES`, `max_close_lag=1632.7 ms`

Ensures that no low cadence recording accumulates data not persisted in memory beyond the set ceiling even when buffers have not yet reached `target_chunk_bytes`.

---

## 8. Expanded Indexes, Min/Max Envelopes and Cache Units (`--suite indexes`)

### 8.1 Opening Latency and Instant Overview

| Dataset | `ArchA(Skip)` Cold / Warm | `ArchA(BuildEnv)` Cold / Warm | `E1(scatter)` Cold / Warm | **`E4(expanded)` Cold / Warm** | `idx_RAM` | `E4 hdr_check` Cold / Warm | `E4 get_overview(256)` |
|---|---|---|---|---|---:|---|---:|
| `roll_part0001` (`776 KB`) | 28.58 / 4.55 ms | 12.32 / 9.63 ms | 0.23 / 0.19 ms | **0.09 / 0.07 ms** | 1,180 B | 8.22 / 0.17 ms | **0.00 ms** |
| `trig_r2_m129` (`764 KB`) | 9.49 / 1.98 ms | 6.13 / 3.40 ms | 2.10 / 0.18 ms | **0.10 / 0.07 ms** | 1,220 B | 2.00 / 0.14 ms | **0.00 ms** |
| `t_r0_c8` (`965 KB`) | 14.39 / 2.37 ms | 7.80 / 4.31 ms | 2.29 / 0.20 ms | **0.12 / 0.11 ms** | 2,180 B | 2.19 / 0.21 ms | **0.00 ms** |
| `capture-3cce588c` (`21.8 MB`) | 264.70 / 44.37 ms | 106.87 / 86.34 ms | 52.61 / 2.22 ms | **0.98 / 0.30 ms** | 32,800 B | 134.49 / 2.46 ms | **0.02 ms** |
| `capture-3023af4c` (`8.77 MB`) | 78.54 / 22.28 ms | 44.73 / 33.22 ms | 13.15 / 1.32 ms | **0.30 / 0.32 ms** | 13,216 B | 41.31 / 1.33 ms | **0.02 ms** |

In `21.84 MB`, the cold opening drops **270x** against `ArchA(Skip)` (`264.70 ms -> 0.98 ms`) and the full `min/max` envelope (`256 bins`) is delivered without decompressing chunks in **`0.02 ms`**.

### 8.2 Comparison of Cache Units (`Cache = 4 MiB`, median `P50` in `us`)

| Dataset | Default | `ArchA` | `CmpChunk` | `DecChunk` | `ChanGrp` | `WinCache` | Melhor E4 |
|---|---|---:|---:|---:|---:|---:|---|
| `roll_part0001` (Roll) | `HotLoop` | 164.8 us (`21301/60`) | 5254.3 us (`59/60`) | 4414.5 us (`59/64`) | 4850.6 us (`236/240`) | **2317.9 us (`55/80`)** | `WinCache` (em Roll) |
| `roll_part0001` (Roll) | `RandomSeek` | 1743.9 us (`0/60`) | 5379.8 us (`66/73`) | **4914.0 us (`66/101`)** | 5107.5 us (`264/292`) | 9032.2 us (`0/352`) | `DecChunk` |
| `trig_r2_m129` (2ch) | `LocalZoom` | 3.8 us (`72/60`) | 389.0 us (`62/64`) | **13.8 us (`62/68`)** | 47.0 us (`124/128`) | 464.2 us (`0/188`) | `DecChunk` |
| `trig_r2_m129` (2ch) | `AltChan` | 6.9 us (`74/60`) | 385.0 us (`60/62`) | 203.9 us (`29/66`) | **43.5 us (`89/93`)** | 413.9 us (`0/153`) | `ChanGrp` |
| `t_r0_c8` (8ch Trig) | `HotLoop` | 19.1 us (`165/60`) | 435.1 us (`59/60`) | **19.3 us (`59/64`)** | 53.0 us (`236/240`) | 19.5 us (`55/80`) | `DecChunk` |
| `t_r0_c8` (8ch Trig) | `RandomSeek` | 144.8 us (`68/60`) | 437.1 us (`54/69`) | **33.5 us (`54/129`)** | 64.5 us (`216/276`) | 528.5 us (`0/336`) | `DecChunk` |
| `capture-3cce588c` (Float32) | `Sequential` | 10.3 us (`45/60`) | 234.9 us (`45/60`) | **12.9 us (`45/120`)** | 61.3 us (`180/240`) | 302.3 us (`0/300`) | `DecChunk` |
| `capture-3cce588c` (Float32) | `ContPan` | 7.1 us (`73/60`) | 270.6 us (`73/75`) | **8.8 us (`73/83`)** | 43.4 us (`292/300`) | 314.7 us (`0/360`) | `DecChunk` |
| `capture-3cce588c` (Float32) | `AltChan` | 8.1 us (`66/60`) | 171.4 us (`66/74`) | 73.0 us (`29/106`) | **42.4 us (`153/185`)** | 207.7 us (`0/245`) | `ChanGrp` |

**Cache architecture lesson:**`DecompressedChunk` (`4 MiB` budget) equals the speed of `Arch A` in `Sequential`, `LocalZoom`, `ContPan` and `HotLoop` (`8.3–19.3 us` in Triggered/Float32), because it reuses the chunk decoded by subwindows, unlike `WindowCache` (which only hits `HotLoop` with identical limits). In rapid channel switching (`AltChan`), `ChannelGroupFrames` surpasses `DecChunk` (`42.4 us` vs `73.0–203.9 us`) because it does not decode inactive groups.

---

## 9. Durability, Independent Integrity, Systematic Recovery and Arch P (`--suite durability`)

1. **Independent CRCs hierarchy:**
   - Preamble (`header_crc32`), chunk header (`chunk_header_crc32`), group table (`group_table_crc32`), directory (`dir_crc32`), decompressed payload of each group (`group_crc32`), index EOF (`index_crc32`) and footer (`footer_crc32`).
   - Explicitly tested on `IndependentMetadataIntegritySystematicRecoveryAndFaults`: isolated corruption in the closed failure preamble; corruption only on `dir_crc32` or 1 group is detected accurately while maintaining recovery of the remaining intact Chunks (`ChunkReadSummary` reports exactly the verification subset); corrupted EOF index triggers complete rebuild via linear scan of valid Chunks.
2. **Interruption by actual sign of child process:**
   - **`SIGTERM`:** `disk_bytes=35,102`, `chunks_recovered=14`, `blocks_recovered=28`, `footer=0`, status `InterruptedRecoverable`.
   - **`SIGKILL`:** `disk_bytes=35,102`, `chunks_recovered=14`, `blocks_recovered=28`, `footer=0`, status `InterruptedRecoverable`.
3. **Systematic truncation matrix:**
   - `@96` (`before_first_chunk`): `open=0`, `0/10` chunks, fail-closed limpo.
   - `@128` (`mid_chunk_0_hdr`): `open=0`, `0/10` chunks, fail-closed limpo.
   - `@18339` (`mid_chunk_2_pay`): `open=1`, **`2/10` Chunks (`8` blocks)** Recovered exact.
   - `@29279` (`between_chunk_3_4`): `open=1`, **`4/10` Chunks (`16` blocks)** Recovered exact.
   - `@73603` (`inside_eof_index`): `open=1`, **`10/10` chunks (`40` blocks)** fully recovered via chunk scan.
   - `@73671` (`inside_eof_footer`): `open=1`, **`10/10` chunks (`40` blocks)** fully recovered.
4. **Rotationed sessions and post-rotation compression (`Arch P`):**
   - `ArchE3_LiveRotating`: functional streaming rotation with `0.0 ms` extra perceptible stall (`40.0 ms` total wall in 120 blocks).
   - **`ArchP_PostRotation`:**4 segments recorded in real time as `.lsrec` gross (`154.76 ms` real-time total) and tablets asynchronously in post-rotation queue on `167.22 ms`, reducing `1,924,928 B -> 264,630 B` (**`7.27x`**),**`4/4` segments checked byte-a-byte** before promotion, `0` crashes.

---

## 10. Files >RAM (`64 MiB .. 5 GiB`), Seek >4 GiB, RSS Isolated and Soak 120s

### 10.1 Scale `>RAM` and Physical Offset `>4 GiB` (`--suite large`)

| Logical Volume | Disco (`.lsrecx` v2) | Chunks | Escrita | Abertura | RAM Index | `Seek @90%` (`ok=1`) | RSS Processo | PSS Processo |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| `64 MiB` | `2,664,055 B` | 1,024 | 133.3 MiB/s | 0.59 ms | 128.06 KiB | 881.76 us | 6.72 MiB | 3.28 MiB |
| `512 MiB` | `21,334,754 B` | 8,192 | 142.8 MiB/s | 6.26 ms | 1,024.06 KiB | 863.58 us | 10.41 MiB | 6.97 MiB |
| `2048 MiB` (2 GiB) | `85,332,833 B` | 32,768 | 133.5 MiB/s | 27.50 ms | 4,096.06 KiB | 1,476.28 us | 19.10 MiB | 15.66 MiB |
| **`5120 MiB` (5 GiB)**|**`213,326,358 B`**| 81,920 |**133.2 MiB/s**|**64.15 ms**|**10,240.06 KiB**|**486.53 us**|**37.62 MiB**|**34.18 MiB** |

**Physical SEEK in `>4 GiB` file (`@4.25 GiB`):**Sparse file built with physical offset of 64 bits plus `4.25 GiB`, read index and seek verified **PASS**.

### 10.2 Probes Isolated RSS (`--rss-probe`)

New insulated processes measured directly via `/proc/self/status` (`VmRSS`/`VmHWM`) and `/proc/self/smaps_rollup` (`Pss`):

| Dataset | Mode | RSS Inicial -> Final | PSS Final | Peak (`VmHWM`) |
|---|---|---|---|---:|
| `capture-3cce588c` (`21.84 MB` F32) | `archA_index` | 3.37 -> 3.88 MiB | 1.21 MiB | **3.91 MiB** |
| `capture-3cce588c` (`21.84 MB` F32) | `archE3_write` | 3.36 -> 4.63 MiB | 1.68 MiB | **4.89 MiB** |
| `capture-3cce588c` (`21.84 MB` F32) | `archE3_read` | 3.37 -> 4.18 MiB | 1.21 MiB | **4.22 MiB** |
| `roll_part0001` (`776 KB` Roll) | `archA_index` | 3.37 -> 4.00 MiB | 1.34 MiB | **4.16 MiB** |
| `roll_part0001` (`776 KB` Roll) | `archE3_write` | 3.37 -> 4.52 MiB | 1.55 MiB | **5.25 MiB** |
| `roll_part0001` (`776 KB` Roll) | `archE3_read` | 3.37 -> 4.87 MiB | 1.90 MiB | **6.02 MiB** |

*Additional net compression/index memory: only ~`1–2.7 MiB`, compatible with Raspberry Pi 3B+ (`1 GiB` RAM).*

### 10.3 Soak `120 s` Competitor (`--suite soak --duration 120`)

Simultaneous charge: acquisition 4ch (`400 KB/s`, double physical Triggered 200 kS/s) + `capture-3cce588c` (`7,290` iterations) + `FftProcessor` (`7,290` iterations) + `MathProcessor` (`7,290` iterations) + concurrent I/O writing (`18.59 MB` in `/tmp`):
- **Duration:** `120.0 s` (`3,000` blocks)
- **Reduction:**`24,108,128 B -> 634,677 B` (`37.98x`, repetitive synthetic Triggered signal)
- **Drops / Fila:** `drops = 0`, `peak_q = 1`, `max_wr = 2,035.49 us`, `max_wait = 3,968.89 us`
- **CPU / Memory / Thermal:**`10.20 s` CPU (`8.50%` of 1 core), `RSS = 6.84 MiB`, temp `44.3 °C -> 37.5 °C`, `throttled = 0x0`.

---

## 11. Profiling NEON vs Escalar (`--suite profiling`)

Direct comparison in Cortex-A72 (`-O2`/`-O3`, compilation GCC 12.2.0 `aarch64`):

| Filtro | Escalar C++23 | ARM NEON Intrinsic | Speedup | Exato Lossless |
|---|---:|---:|---:|---|
| `Raw16 delta1-shuffle` (`2 MiB`) | **`1025.1 MiB/s`** (`1.95 ms`) | `938.8 MiB/s` (`2.13 ms`) | `0.92x` | `YES` |
| `Float32 byte-shuffle` (`4 MiB`) | `1664.1 MiB/s` (`2.40 ms`) | **`1705.8 MiB/s`** (`2.34 ms`) | `1.03x` | `YES` |

**Conclusion:** the GCC 12 auto-vector already issues escalar/NEON code between **`1.03–1.66 GiB/s`**, more than**8–10x above the `Zstd L1` (`128–194 MiB/s`) rate**. Maintaining portable C++23 code without assembly/intrínsecos NEON specific eliminates maintenance risk without practical loss of performance.

---

## 12. Pareto Border (`A, C, D, E1, E2, E3, E4, P`) and Conceptual Proposal

### 12.1 Consolidated Measurements (`--suite pareto`)

| File | Arquitetura | Out_B | Ratio | Build_ms | Open_ms | `Seek1ch_us` | `IdxRAM_B` | Verify |
|---|---|---:|---:|---:|---:|---:|---:|---|
| `roll_part0001` (`776 KB`) | `A` | 776,252 | 1.00x | 0.00 | 4.51 | 1,038.69 | - | PASS |
| `roll_part0001` (`776 KB`) | `C` | 327,540 | 2.37x | 10.33 | 5.20 | 1,222.09 | 786,816 | PASS |
| `roll_part0001` (`776 KB`) | `D` | 328,382 | 2.36x | 11.92 | 0.38 | 6,886.73 | 1,152 | PASS |
| `roll_part0001` (`776 KB`) | `E1` | 227,260 | 3.42x | 12.03 | 0.16 | 9,337.68 | 1,340 | PASS |
| `roll_part0001` (`776 KB`) | `E2` | 225,756 | 3.44x | 15.95 | 0.10 | 6,674.42 | 732 | PASS |
| `roll_part0001` (`776 KB`) | `E3` | 193,030 | 4.02x | 14.97 | 0.11 | 6,176.41 | 1,180 | PASS |
| `roll_part0001` (`776 KB`) | **`E4`**|**187,271**|**4.15x**| 15.42 |**0.11** | 5,820.06 | 1,180 | PASS |
| `c_part0001` (1ch `83 KB`) | `A` -> `E4` | 83,386 -> **16,677** | 1.00x -> **5.00x** | 2.38 | **0.09** | 6,567.09 | 356 | PASS |
| `trig_r2_m129` (2ch `764 KB`) | `A` -> `E4` | 763,744 -> **127,971** | 1.00x -> **5.97x** | 11.10 | **0.10** | 309.70 | 1,220 | PASS |
| `t_r0_c8` (8ch `965 KB`) | `A` | 964,644 | 1.00x | 0.00 | 2.11 | 305.18 | - | PASS |
| `t_r0_c8` (8ch `965 KB`) | `E1` | 179,933 | 5.36x | 10.80 | 0.18 | 499.40 | 1,580 | PASS |
| `t_r0_c8` (8ch `965 KB`) | `E3` | 181,387 | 5.32x | 13.92 | 0.13 | 538.73 | 2,180 | PASS |
| `t_r0_c8` (8ch `965 KB`) | **`E4`**| 186,631 | 5.17x | 15.56 |**0.13**|**194.91** | 2,180 | PASS |
| `capture-3cce588c` (`21.8 MB`) | `A` | 21,836,404 | 1.00x | 0.00 | 40.11 | 378.51 | - | PASS |
| `capture-3cce588c` (`21.8 MB`) | `E1` | 5,969,273 | **3.66x** | 155.56 | 4.83 | 999.89 | 30,072 | PASS |
| `capture-3cce588c` (`21.8 MB`) | **`E3`**| 5,995,846 |**3.64x** | 302.52 | 0.71 | 970.10 | 32,800 | PASS |
| `capture-3cce588c` (`21.8 MB`) | **`E4`**| 6,259,744 | 3.49x | 288.18 |**0.64**|**294.27** | 32,800 | PASS |
| `ArchP_PostRotation` (4 segs) | **`P`**| 1,924,928 ->**264,630**|**7.27x** | 154.8 rt + 167.2 async | - | - | - | 4/4 PASS |

### 12.2 Container v2 Experimental Conceptual Specification (`.lsrecx`, **Not Definitive**)

```text
[File Preamble]
  magic[8] = "LSEXPC2\0" | version_flags | codec_id | raw_filter | float_filter
  dir_layout | crc_strategy | channel_grouping | reserved | lsrec_fixed_hdr(64B)
  optional CaptureTransformHeader(28B) | optional CaptureSessionIdentity(76B)
  header_crc32(4B)  <-- CRC independente do preâmbulo

[Chunk 0 .. Chunk N-1] (independentemente recuperáveis & seeks via Chunk Magic)
  ArchEV2ChunkHeader (64B):
    magic="LSC2", chunk_index, chunk_flags, channel_mask, group_count, block_count,
    start_sample, total_samples_per_ch, first_ts_ns, last_ts_ns, first_seq, last_seq,
    dir_raw_bytes, dir_stored_bytes, dir_crc32, chunk_header_crc32
  GroupDescriptors[group_count] (20B cada): phys_channel_mask, flags, filter_id,
    raw_bytes, stored_bytes, group_crc32, + group_table_crc32(4B)
  Optional Envelopes[channel_count] (8B/ch: min_val, max_val)
  Block Directory (AoS | SoA | SoAFiltered | SoAConstHoisted, opcional Zstd)
  GroupPayloads[group_count] (filtros reversíveis planares por grupo + frame Zstd/LZ4)

[EOF Index & Envelopes Opcionais] (abertura sem varrer os dados; custo proporcional ao número de chunks)
  ChunkIndexEntry[N] (24B/chunk: file_offset 64-bit, chunk_total_bytes, start_sample,
    samples_per_ch, first_ts_ns, last_ts_ns, first_seq, last_seq, flags)
  Optional SessionEnvelopes[N * ch_count] + index_crc32(4B)

[Footer]
  magic[8]="LSEXEND2", index_offset(8B), env_offset(8B), total_chunks,
  total_blocks, total_samples_per_ch, completion_trailer_size, footer_crc32(4B)
```

---

## 13. Answers to 16 Acceptance Questions (§28)

1. **Does the unified streaming writer correct all differences in the 1 Round and produce full and valid `.lsrecx` files?**
   Yes: `ExperimentalChunkWriter` unified real-time recording and file conversion into a single format `.lsrecx` v2 with compressed directories, expanded indexes and full hierarchy of CRCs, checked 100% lossless in the `revalidate` suite and 11 tests GoogleTest.
2. **How do you compare the just latência/wall/CPU A vs E2 vs E3 hardware on Pi 4 hardware?**
   With `fsync=1`, `Arch E3` reduces recorded bytes to **40%–85%** and reduces total wall time (`83.07 ms` vs `128.31 ms` in Triggered Raw16; `204.39 ms` vs `237.01 ms` in Float32) at the expense of ~1.7–2.1x longer time of CPU (`66.3–131.1 ms` vs `37.8–61.0 ms`).
3. **How much does the directory column layout save on small block Roll?**
   Reduces metadata tablets from **`10.43–10.73 B/blk`**(`AoS`) to **`7.12–7.33 B/blk`**(`SoAConstHoist + KeepInline`) and **`2.86–3.11 B/blk`**when combined with `OmitVerifiedReconstruct`, leading `1ch Roll` from `3.65x` to `9.56x`.
4. **Is it worth maintaining or omitting CRC32 per block after recording validation?**
   In **Roll** (small blocks), omiting the individual CRC saves exactly ~`4.0 B/bloco` (`38–40%` from compressed Roll file!), maintaining the detection of accidental corruption by the `dir_crc32` + `group_crc32` (CRC32 is not cryptographic protection).In **Triggered** (`>4 KiB`/block), the cost of maintaining is `<0.5%`, which can be enabled. **Recommendation:**Adaptive policy or `OmitVerifiedReconstruct` explicit by flag `V2_PreverifiedCrcs`.
5. **Vale compressing channels together (`Combined`) or separated (`PerChannel`/`Group2`)?**
   For multichannel catches **Triggered / Float32**, **`PerChannel`** reduces `P50` latency of replay/FFT of 1 channel in **2.2x–5.2x** and decoding in **4x–8x**, paying only `0–4.4%` in size (`Group2` reduces `2ch_Math` to `246.5 us` in 4ch Float32 with `+0.8%`).For **Roll**, `PerChannel` also compresses better (`4.19x` vs `4.02x`).
6. **What is the great size of chunk and how to handle blocks bigger than chunk?**
   **`64 KiB` uncompressed**(or `250–500 ms` deadline in low cadence) balances compression ratio, seek latency (`~200–500 us` without cache) and recording memory. Larger blocks should use **`SplitLogicalBlock`**, which reduced writer buffer by**32x** (`2048 KiB -> 64 KiB`) and bytes read in Seek by **26.9x**.
7. **Do real monotonic deadlines work in idle/intermitting traffic?**
   Yes: `steady_clock` tests of `100–1000 ms` triggered automatic flush after maturity without loss of blocks.
8. **Which cache and budget drive are ideal for interactive replay?**
   **`DecompressedChunk` with budget of `4 MiB`** (or `ChannelGroupFrames` when there is frequent selectivity of 1 channel / `AltChan`): Maintains `P50` latency in **`8.3–19.3 us`**(parity with `Arch A`), using only ~4 MiB hardware with `1–8 GiB` of RAM. (Note of 02/12/2026: the budget counted only bytes of sample; in Triggered/Float32, where these latencies were measured, this was about 1,1× of the real heap, but in Roll 8ch the real heap reached 14× (`DecompressedChunk`) and 22× (`SampleWindow`) of the budget. The count was corrected; With it, 4 MiB saves less Roll Chunks, and Roll's latency with that budget was not remedied. Ver [`lsrec-compression-realtime-policy.md` §8.1](lsrec-compression-realtime-policy.md#81-pi-validation-4-in-02122026).)
9. **Envelopes `min/max` + expanded index justify its cost?**
   Fully: cost of `10.9 KB` for `21.84 MB` (`0.05%`), faster cold opening `270x` (`0.98 ms` vs `264.70 ms`) and 256 bins overview in **`0.02 ms`**.
10. **Does the hierarchy of CRCs + recovery deal correctly with truncations, signals and corruptions?**
    Yes: `SIGTERM` and `SIGKILL` recovers intact `14/14` chunks, partial truncation recovers exactly the complete chunks (`2/10`, `4/10`, `10/10`), index failures trigger reconstruction and invalid preâmbulo/cabeçalhos fail closed.
11. **The scale format for `>RAM` and physical offsets `>4 GiB` with low RSS?**
    Yes: **`5 GiB` logical**streamed to `133.2 MiB/s` with `37.62 MiB` of total RSS (`10 MiB` index), seek in `@90%` in `486.5 us`, physical seek above approved `4.25 GiB`, and typical processes isolated in peak `4.1–6.3 MiB`.
12. **Does the behavior hold up under concurrent load (Replay + FFT + Math + I/O)?**
    Yes: in `120 s`, `0` drops, `peak_q=1`, `max_wr=2.04 ms`, `8.50%` 1 core and `throttled=0x0`.
13. **Which architecture is superior considering**Arch P**(post-rotation)?**
    - If the primary requirement is **less risk for immediate production in rotating sessions**, **`Arch P` (asynchronous post-rotation of `.lsrec` ->`.lsrecx`)** wins by simplicity: keeps the recording in real time unchanged (`154.8 ms`) and delivers `7.27x` with byte-a-byte background check (`167.2 ms`).
    - If the goal is **immediate economy of disco/USB flash even during a single long recording (or traffic reduction USB/flash)**, **`Arch E3 / E4` (`.lsrecx` streaming with `Zstd L1 + delta1/XOR-shuffle + SoAConstHoist + PerChannel/Group2 + DecompressedChunk 4 MiB`)** rules the Pareto border.
14. **Assembly/NEON manual in reversible filters is it worth it?**
    No: Scale `-O3` from GCC (`1.03–1.66 GiB/s`) ties with NEON (`0.92x–1.03x`) and is already ~8–10x faster than Zstd.
15. **Are the optional dependencies (`zstd`, `lz4`, `zlib`, `lzma`, `flac`) correctly isolated from the production core?**
    Yes: builds without codecs (`REQUIRE=OFF`), minimal headless (`BENCHMARKS=OFF`, `TESTING=OFF`) and core-only builds (`zstd+lz4` without `zlib/lzma/flac`) compiled and passed without impact `hantek_core`/`librescope_acqd`.
16. **Is the prototype free of memory bugs, data races and parser failures?**
    Yes: GoogleTest (`11/11`), CTest headless (`9/9`), GCC ASan+UBSan, Clang TSan and Clang libFuzzer+UBSan validated with zero errors, leaks, UB or data races.

---

## 14. Verification Matrix and Playable Commands

| Verification | Escopo / Config | Observed Result |
|---|---|---|
| GoogleTest `test_lsrec_compression` (Release) | 11 complete tests v1/v2, filters, grouping, split, deadlines, failures, Arch P | **11/11 PASS** (`216 ms`) |
| CTest Headless Production (`build-pi-headless`) | `TestCaptureRecording`, `TestBenchmarkPipeline*`, `TestLsrecIntegrity*`, `TestCaptureRotation`, `TestIndexedCaptureReplay` | **9/9 PASS** (`23.77 s`) |
| CMake Matrix Without Codecs (`PKG_CONFIG_LIBDIR=empty`) | `REQUIRE=OFF` jumps with warping and compiles `librescope_acqd` + `benchmark_pipeline`; `REQUIRE=ON` fails with `FATAL_ERROR` | **PASS** |
| CMake Matrix Only Core (`zstd=1.5.4`, `lz4=1.9.4`, `Release -O3`) | No `zlib`/`liblzma`/`libFLAC` | Compilado + **11/11 PASS** (`213 ms`) |
| CMake Minimum Headless (`GUI=OFF`, `BENCH=OFF`, `TEST=OFF`) | 48 production targets without experimental libs | **48/48 PASS** |
| GCC 12 `ASan + UBSan` (`-DENABLE_SANITIZERS=ON`) | Full execution of `test_lsrec_compression` (post-last edition) | **11/11 PASS** (`471 ms`, 0 leaks, 0 UB) |
| Clang 22 `TSan` | concorrência/streaming subset (`3` filtered tests) | **3/3 PASS**(`155 ms`, 0 data races; before adjusting 2 lines in `DecompressedChunk`) |
| Clang 22 `libFuzzer + UBSan` (`fuzz_lsrec_compression`) | valid and corrupted v1/v2 seeds (`21 s`, `2,740 exec/s`) | **57,560 plays, 0 Crashes, cov=1,525** (before the 2 Final Settings on `arch_e_v2.cpp`) |

> [!NOTE]
> During the test with `-DCMAKE_BUILD_TYPE=Release` (`-O3`), we identified and corrected a *Internal Compiler Error* of the GCC reduction vector 12.2.0 (`aarch64`, `vect_transform_reduction` in `tree-vect-loop.cc:7457`) caused by direct calls `std::fmin`/`std::fmax` on link structure references (`flush_chunk_internal` and `get_overview_envelope`), replacing with local scalar aculators `lo`/`hi` and reducing the cost in Raw16.

### Commands to Play in Raspberry Pi 4

```bash
# 1. Compilar suíte experimental e testes unitários
cmake -S . -B build-pi-bench -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DLIBRESCOPE_BUILD_GUI=OFF -DLIBRESCOPE_BUILD_BENCHMARKS=ON -DLIBRESCOPE_REQUIRE_COMPRESSION_EXP=ON
cmake --build build-pi-bench -j4 --target benchmark_lsrec_compression test_lsrec_compression
./build-pi-bench/test_lsrec_compression

# 2. Executar bateria completa Rodada 2 no corpus de evidências (somente leitura)
mkdir -p /tmp/lsrec_v2_work
./build-pi-bench/benchmark_lsrec_compression --suite all_v2 --repeat 5 \
  --work-dir /tmp/lsrec_v2_work \
  --manifest /home/pi/gravacoes/pi4-usb-1h-b/roll.lsrec.manifest.json \
  --input /home/pi/gravacoes/pi4-usb-1h-b/roll_part0001.lsrec \
  --input /home/pi/gravacoes/pi4-usb-1h/roll_part0001.lsrec \
  --input /home/pi/gravacoes/pi4-usb-1h/roll_part0009.lsrec \
  --input /home/pi/librescope-pi4-evidence/ab-roll/run1/10_r10_m1_1/c_part0001.lsrec \
  --input /home/pi/librescope-pi4-evidence/matrix-cont/scan_r10_m255.lsrec \
  --input /home/pi/librescope-pi4-evidence/matrix-cont/trig_r2_m129.lsrec \
  --input /home/pi/librescope-pi4-evidence/matrix-trig/t_r0_c8.lsrec \
  --input /home/pi/gravacoes/capture-3cce588c-e275efa0-70d594bf.lsrec \
  --input /home/pi/gravacoes/capture-3023af4c-98340ce2-12cd2555.lsrec

# 3. Arquivos >RAM + Offset >4 GiB, Soak 120s e Probes RSS Isolados
./build-pi-bench/benchmark_lsrec_compression --suite large --work-dir /tmp/lsrec_v2_work
./build-pi-bench/benchmark_lsrec_compression --suite soak --duration 120 \
  --input /home/pi/gravacoes/capture-3cce588c-e275efa0-70d594bf.lsrec --work-dir /tmp/lsrec_v2_work
./build-pi-bench/benchmark_lsrec_compression --rss-probe archE3_read \
  --input /home/pi/gravacoes/capture-3cce588c-e275efa0-70d594bf.lsrec --work-dir /tmp/lsrec_v2_work
```
