# Experimental Study of Lossless Compression, Streaming and Random Access for LSREC Recordings

**Scope:** Architecture assessment based on real measurements in the Raspberry Pi 4 (without changing the LSREC format of production or the acquisition pipeline in production).

> [!WARNING]
> **Errata (3 round):**Roll/Scan compression ratios of this report were measured without chunk closing time; with the recommended deadline here (500–1000 ms) the real ratio in Roll 8ch is `1,3–2,0×`, not `3,4–5,4×`. The deadline guarantee was not worth with idle input (corrected bug), the loss in power was not limited (without periodic fsync) and the Zstd multithread test was not parallelism. See [`lsrec-compression-realtime-policy.md`](lsrec-compression-realtime-policy.md).

---

## 1. Ambiente Experimental

| Item | Measurement / Value |
|---|---|
| Placa | Raspberry Pi 4 Model B Rev 1.5 (`aarch64`, 64 bits) |
| CPU | 4 × ARM Cortex-A72, 600–1800 MHz (`ondemand`, observed 1600–1800 MHz during testing) |
| RAM / Swap | 7.6 GiB available (`8 GB` physical) + 256 MiB zram |
| Operating System | Debian GNU/Linux 12 (`bookworm`), kernel `6.12.115+rpt-rpi-v8` |
| Armazenamento | Pendrive USB 3.2 SanDisk (`sda2`, `ext4`, 56.8 GiB) |
| Temperatura / Throttling | `37.4–39.9 °C` during the tests, `throttled=0x0` |
| Compilador e Flags | Debian Clang 22.1.8, LLD 22.1.8, `-O3 -DNDEBUG -std=c++2b` (C++23) |
| Compression Libraries | `libzstd 1.5.4`, `liblz4 1.9.4`, `zlib 1.2.13`, `liblzma 5.4.1`, `libflac 1.4.2` |
| Platforms not available | Raspberry Pi 3B+ physical and host x86-64 were not available in this environment; no number was invented for these platforms (the Pi 3B+ section features dimensioning derived from the RAM/CPU profiles measured in the Pi 4). |

### Appraisal of Dependencies and Licenses

| Biblioteca | Version | License | Remarks |
|---|---|---|---|
| `zstd` (`libzstd`) | 1.5.4 | BSD-3-Clause / GPLv2 (dual) | Main candidate; API stable in C/C++; streaming + skippable native frames. |
| `lz4` (`liblz4`) | 1.9.4 | BSD-2-Clause | High flow rate and very low RAM; lower compression in Roll/Triggered without strong filter. |
| `zlib` | 1.2.13 | zlib License | Already present on the system; 3–10× slower than Zstd L1 with similar rate. |
| `flac` (`libFLAC`) | 1.4.2 | BSD-3-Clause | Only whole (Raw16); 3–4× slower to compress than Zstd L1 e ~4× slower to decompress. |
| `xz` (`liblzma`) | 5.4.1 | 0BSD / Public Domain | LZMA2 (~5–9 MiB/s compression); unfeasible for real-time streaming, useful only for offline archiving. |

Compression dependencies were kept strictly optional in [`benchmarks/CMakeLists.txt`](../../benchmarks/CMakeLists.txt) and restricted to experimental targets (`benchmark_lsrec_compression` and `test_lsrec_compression`).

---

## 2. Current LSREC Implementation Analysis

The survey of [`capture_format.hpp`](../../include/hantek/recording/capture_format.hpp), [`capture_writer.cpp`](../../src/recording/capture_writer.cpp), [`capture_reader.cpp`](../../src/recording/capture_reader.cpp), [`indexed_capture_reader.cpp`](../../src/recording/indexed_capture_reader.cpp), [`capture_recovery.cpp`](../../src/recording/capture_recovery.cpp), [`rotating_capture_writer.cpp`](../../src/recording/rotating_capture_writer.cpp) and [`recording_queue.hpp`](../../include/hantek/recording/recording_queue.hpp) highlights critical architectural points:

- **File head (64 bytes + extensions):** `CaptureFileHeader` (64 B, CRC32 in 60 first bytes), optional `CaptureTransformExtension` (196 B in V4/V5 Raw16) and `CaptureSegmentExtension` (24 B in V5: `session_uuid` + `segment_index` + CRC32).
- **Blockhead (`BlockHeader`, 36 bytes):**`0xAA55BEEF`, `seq_id` (8 B), `timestamp_ns` (8 B), `points_per_channel` (4 B), `payload_bytes` (4 B), `channel_mask` (1 B), `flags` (1 B: gaps, overrun, truncated, HW error and watch provenance in the bits 4–6), `trailing_adc_words` (1 B), `physical_scan_width` (1 B) and `block_crc32` (4 B; covers payload in V1/V2 and bytes 0–31 of the header + payload in V3–V5).
- **Payload and incomplete scan:**Aintted vectors per active channel (`RawAdc12_Int16` in `uint16_t` 0–4095 or `Float32_Volts` IEEE-754) followed by `trailing_adc_words` words of 16 bits of partial scan in order of arrival.
- **Closing and recovery:**`CaptureCompletionTrailer` (`LSEND01\0`, 64 B) or terminal marker `USB_GAP_TRAILER` (`LSGAP01\0`, 8 B). In `IndexedCaptureReader`, the compressed index maintains `StoredBlock` (20 B/bloco) + `OffsetRun` + `AttributeRun` + `SequenceRun` and LRU cache limited by default to 32 MiB.

**What needs to be accessible without decompressing large regions of the file:**
1. Session and segment metadata (`version`, `sample_format`, `channel_mask`, fees, faixas/transformações, `session_uuid`, `segment_index`).
2. `seq_id` interval mapping, `global_sample_offset`, `timestamp_ns`, blocos/amostras count and lacuna/erro flags per chunk or segment.
3. Disk position and size comprimido/descomprimido of each decompression independent unit.

---

## 3. Experimental Corpus and Characterization

### 3.1. Real captures available (read only)

Files were inventoried and audited **40 files LSREC in `/home/pi/gravacoes/`**and**238 files in `/home/pi/librescope-pi4-evidence/`** (278 files in total without modifying any originals):

| Set / File | Origem | Version / Fmt | Channels / Mask | Taxa/ch nominal | Tamanho (B) | Blocks | Pts/blk (P50) | Payload/blk (P50) | Overhead Headers | Taxa efetiva | Integridade |
|---|---|---|---|---|---|---|---|---|---|---|---|
| `pi4-usb-1h-b/roll_part0001..0013` (13 segs) | Physical Hantek USB (Roll) | v5 / Raw16 | 8 (`255`) | 89.1 Sa/s | 9.347.296 (part01: 776.252) | 117.013 (part01: 9.712) | 3 | 48 B | **45.09%** | 32,4 blk/s · 2,59 KB/s | `Complete` |
| `pi4-usb-1h/roll_part0001..0009` (9 segs) | Physical Hantek USB (Roll) | v5 / Raw16 | 8 (`255`) | 89.1 Sa/s | 7.560.224 (part09: 349.116) | 110.603 (part09: 5.122) | 2 | 32 B | **52.85%** | 44,2 blk/s · 3,01 KB/s | `Complete` (1–8), `RecordedGaps` (part09 `LSGAP01`) |
| `ab-roll/.../10_r10_m1_1/c_part0001.lsrec` | Physical Hantek USB (Roll 1ch) | v5 / Raw16 | 1 (`1`) | 401.0 Sa/s | 81.262 | 1.804 | 4 | 8 B | **80.35%** | 90,3 blk/s · 4,07 KB/s | `Complete` |
| `matrix-trig/t_r0_c8.lsrec` | Physical Hintek USB (Triggered) | v4 / Raw16 | 8 (`255`) | 300 kSa/s | 964.644 | 120 | 500 | 8.000 B | 0.48% | 30,5 blk/s · 244,9 KB/s | `Complete` |
| `matrix-trig/t_r3_c1.lsrec` | Physical Hintek USB (Triggered) | v4 / Raw16 | 1 (`1`) | 200 kSa/s | 635.168 | 79 | 4.000 | 8.000 B | 0.50% | 20,3 blk/s · 162,9 KB/s | `Complete` |
| `matrix-cont/trig_r2_m129.lsrec` | Physical Hintek USB (not contiguous) | v4 / Raw16 | 2 (`129`) | 200 kSa/s | 763.744 | 95 | 2.000 | 8.000 B | 0.49% | 24,1 blk/s · 193,7 KB/s | `Complete` |
| `matrix-cont/scan_r10_m255.lsrec` | Physical Hantek USB (Scan) | v4 / Raw16 | 8 (`255`) | 100.0 Sa/s | 15.484 | 202 | 2 | 32 B | **49.06%** | 49,3 blk/s · 3,78 KB/s | `Complete` |
| `trigger/range_400mV.lsrec` | Physical Hintek USB (saturated 400 mV) | v4 / Raw16 | 1 (`1`) | 200 kSa/s | 482.484 | 60 | 4.000 | 8.000 B | 0.51% | 20,4 blk/s · 164,1 KB/s | `Complete` |
| `capture-3cce588c-e275efa0-70d594bf.lsrec` | Simulador (4ch Float32) | v3 / Float32 | 4 (`15`) | 200 kSa/s | 21.836.404 | 341 | 4.000 | 64.000 B | 0.06% | 50,1 blk/s · 3.21 MB/s | `Complete` |
| `capture-1d9e62f4-9ee4807c-b73215c6.lsrec` | Simulador (4ch Float32) | v3 / Float32 | 4 (`15`) | 200 kSa/s | 14.920.516 | 233 | 4.000 | 64.000 B | 0.06% | 50,2 blk/s · 3.22 MB/s | `Complete` |
| `capture-3023af4c-98340ce2-12cd2555.lsrec` | Simulador (4ch Float32) | v3 / Float32 | 4 (`15`) | 200 kSa/s | 8.773.060 | 137 | 4.000 | 64.000 B | 0.06% | 50,4 blk/s · 3.22 MB/s | `Complete` |
| `rec-sim/s_KILL_part0013.lsrec` | Simulador (SIGKILL) | v5 / Float32 | 8 (`255`) | 200 kSa/s | 914.556 | valid 7 | 4.000 | 128.000 B | 0.04% | — | `Corrupted` (final truncated block) |

**Critical finding about Roll:**In Roll mode with small blocks, the 36 bytes header of the `BlockHeader` represents **45.1% to 80.35%** of the entire saved file. Any scheme that compresses block to block alone or preserves 36 bytes headers without grouping wastes much of the economy possible.

### 3.2. Synthetic deterministic corpus

Implemented in [`lsrec_corpus.cpp`](../../benchmarks/compression/lsrec_corpus.cpp) with fixed seed (`0x4C535245433031ULL`), cobrindo 12 Sign classes (`constant`, `sine`, `square`, `ramp`, `pwm`, `ignition`, `ckp_cmp`, `transients`, `dc_noise`, `random_noise`, `uniform_adc12`, `mixed_channels`), in the formats `Raw16` e `Float32`, in addition to extreme cases IEEE-754 (`-0.0`, `±Inf`, subnormais, NaNs with arbitrary payloads) and `trailing_adc_words`.

---

## 4. Codec Comparison (No Reversible Filter, 64 Chunks KiB, 1 Thread)

Memory measurements (`--suite codecs --repeat 5`), validating bit-round-trip on 100% of 684 plays:

| Dataset | Codec / Level | Reason | Economia | Bytes/Sa | Compression (MiB/s) | Decompression (MiB/s) | Latency P95/chunk (μs) |
|---|---|---|---|---|---|---|---|
| `roll_part0001.lsrec` (Raw16 8ch) | `zstd -5` | 2,53× | 60.4% | 0,79 | 96,9 | 1102,2 | 709,0 |
| | `zstd -1` | 3,03× | 67.0% | 0,66 | 75,3 | 1019,5 | 774,1 |
| | **`zstd 1`**|**3,30×**|**69.7%**|**0,61**|**79,8**|**954,5**|**1014,8** |
| | `zstd 3` | 3,41× | 70.7% | 0,59 | 58,6 | 921,3 | 1248,6 |
| | `zstd 5` | 3,48× | 71.2% | 0,58 | 24,2 | 783,6 | 2691,1 |
| | `lz4` (fast=1) | 1,60× | 37.3% | 1,25 | 209,5 | 1804,6 | 463,0 |
| | `lz4hc 3` | 2,28× | 56.1% | 0,88 | 23,8 | 2677,8 | 2676,6 |
| | `zlib 1` / `6` | 3,22× / 3,60× | 69.0% / 72.2% | 0,62 / 0,56 | 38,3 / 5,4 | 609,1 / 641,4 | 1741,7 / 12539,8 |
| | `flac 0` / `5` | 2,96× / 3,60× | 66.2% / 72.3% | 0,68 / 0,55 | 56,3 / 28,1 | 285,1 / 233,0 | 1288,9 / 1978,2 |
| | `lzma2 1` | 4,19× | 76.1% | 0,48 | 5,7 | 26,8 | 12681,6 |
| `t_r0_c8.lsrec` (Raw16 8ch Trig) | `zstd -1` / `1` / `3` | 3,69× / 4,20× / 4,34× | 72.9% / 76.2% / 76.9% | 0,54 / 0,48 / 0,46 | 123,7 / 93,5 / 62,1 | 1094 / 929 / 886 | — |
| | `lz4` | 1,83× | 45.5% | 1,09 | 239,5 | 1642,3 | — |
| `capture-3cce588c` (Float32 4ch) | `zstd -1` / `1` / `3` | 1,97× / 2,16× / 2,17× | 49.3% / 53.7% / 53.9% | 2,03 / 1,85 / 1,84 | 723,3 / 251,1 / 175,4 | 5697 / 1625 / 1465 | 87,9 / 259,6 / 955,0 |
| | `lz4` | 1,97× | 49.3% | 2,03 | 899,3 | 7914,6 | 110,1 |
| | `zlib 1` / `6` | 2,19× / 2,20× | 54.4% / 54.6% | 1,83 / 1,82 | 26,8 / 22,6 | 806,9 / 785,7 | 2546,4 / 2981,3 |
| | `lzma2 1` | 2,72× | 63.2% | 1,47 | 4,8 | 20,2 | 14113,7 |

**Multithreading no Zstd (L3, `syn_mixed_channels` 4 MiB Raw16 + `delta1-shuffle`):**
- Chunk 256 KiB: 1 thread = `84,2 MiB/s`, 2 threads = `85,7 MiB/s`, 4 threads = `87,8 MiB/s` (ganho < 5%).
- Chunk 1 MiB: 1 thread = `73,6 MiB/s`, 2 threads = `61,5 MiB/s`, 4 threads = `60,1 MiB/s` (overhead of sincronização/alocação worsens the flow!).
**Conclusion:** A single compression thread is clearly superior in watt efficiency, simplicity and memory in Pi 4.

---

## 5. Specialized Reversible Filters and 12 bit packaging

### 5.1. Raw16 (12 bits em `uint16_t`)

| Dataset | Filtro + Codec | Reason | Economia | Bytes/Sa | Comp (MiB/s) | Decomp (MiB/s) |
|---|---|---|---|---|---|---|
| `roll_part0001.lsrec` | `none` + `zstd 1` | 3,30× | 69.7% | 0,61 | 79,8 | 954,5 |
| | `pack12` puro (`none`) | 1,33× | 25.0% | 1,50 | 584,0 | 4698,6 |
| | `pack12` + `zstd 1` | **2,93×** | 65.9% | 0,68 | 72,4 | 818,1 |
| | `pack12` + `lz4` | 2,03× | 50.8% | 0,98 | 156,0 | 2390,9 |
| | `shuffle` + `zstd 1` | 3,38× | 70.4% | 0,59 | 120,5 | 1342,3 |
| | **`delta1-shuffle` + `zstd 1`**|**3,55×**|**71.8%**|**0,56**|**125,9**|**1082,0** |
| | `delta1-bitshuffle` + `zstd 1` | 3,70× | 73.0% | 0,54 | 51,1 | 165,0 |
| `t_r0_c8.lsrec` | `none` + `zstd 1` | 4,20× | 76.2% | 0,48 | 93,5 | 928,6 |
| | `pack12` + `zstd 1` | **3,88×** | 74.2% | 0,52 | 84,6 | 1049,3 |
| | **`delta1-shuffle` + `zstd 1`**|**5,44×**|**81.6%**|**0,37**|**127,0**|**1107,9** |
| | `delta1-shuffle` + `lz4` | 2,92× | 65.8% | 0,68 | 248,6 | 1646,6 |
| | `delta1-bitshuffle` + `zstd 1` | 5,46× | 81.7% | 0,37 | 68,5 | 184,8 |
| `t_r3_c1.lsrec` | `none` + `zstd 1` | 4,98× | 79.9% | 0,40 | 103,4 | 896,8 |
| | **`delta1-shuffle` + `zstd 1`**|**6,39×**|**84.4%**|**0,31**|**108,5**|**1122,7** |
| `trig_r2_m129.lsrec` | `none` + `zstd 1` | 4,87× | 79.5% | 0,41 | 88,5 | 813,2 |
| | **`delta1-shuffle` + `zstd 1`**|**6,09×**|**83.6%**|**0,33**|**132,8**|**1100,6** |
| `syn_mixed_channels` | `none` + `zstd 1` | 4,45× | 77.5% | 0,45 | 140,0 | 1452,0 |
| | `pack12` + `zstd 1` | 3,94× | 74.7% | 0,51 | 150,9 | 1519,7 |
| | **`delta1-shuffle` + `zstd 1`**|**7,39×**|**86.5%**|**0,27**|**216,8**|**1377,6** |
| `syn_uniform_adc12` (pior caso) | `none` + `zstd 1` | 1,17× | 14.4% | 1,71 | 187,0 | 742,3 |
| | **`pack12` + `zstd 1`**|**1,33×**|**25.0%**|**1,50**|**410,6**|**3532,1** |

**Key found for Raw16:**
1. **`pack12` before Zstd worsens real signals**(`3,30× → 2,93×` on Roll, `4,20× → 3,88×` on Triggered, `4,45× → 3,94×` on `syn_mixed_channels`) because it breaks the alignment of bytes and mixes the 4 null bits of high byte. It only helps uniform white noise (or combined with `lz4` without filter).
2. **`delta1-shuffle` + Zstd L1 is the optimal Pareto point:**increases compression to**3,55×–7,39×**E**celebrate compression**(`79,8 → 125,9 MiB/s` in Roll, `93,5 → 127,0 MiB/s` in Triggered), because high bytes are almost constant (`0x00`), reducing the work of Zstd.
3. **`bitshuffle` scalar does not compensate:** wins only `0,02–0,15×` over `delta1-shuffle` at the cost of **2× less flow on compression and 6× less on decompression**(`165–210 MiB/s` vs `1082–1378 MiB/s`).

### 5.2. Float32 (preservando bits exatos IEEE-754)

| Dataset | Filtro + Codec | Reason | Economia | Bytes/Sa | Comp (MiB/s) | Decomp (MiB/s) |
|---|---|---|---|---|---|---|
| `capture-3cce588c` (21.8 MB) | `none` + `zstd 1` | 2,16× | 53.7% | 1,85 | 251,1 | 1624,9 |
| | **`shuffle` + `zstd 1`**|**3,49×**|**71.4%**|**1,14**|**317,7**|**3621,8** |
| | **`xor-shuffle` + `zstd 1`**|**3,68×**|**72.8%**|**1,09**|**238,1**|**2910,5** |
| | `xor-shuffle` + `lz4` | 3,46× | 71.1% | 1,16 | 482,3 | 3392,1 |
| `syn_sine` (Float32) | `none` / `shuffle` + `zstd 1` | 10,80× / **18,74×** | 90.7% / **94.7%** | 0,37 / **0,21** | 416,8 / 391,9 | 3986 / 3331 |
| `syn_dc_noise` (Float32) | `none` / `shuffle` + `zstd 1` | 1,26× / **1,43×** | 20.7% / **29.9%** | 3,17 / **2,80** | 206,5 / 225,1 | 874 / 970 |
| `syn_random_noise` (Float32) | `none` / `shuffle` + `zstd 1` | 1,09× / 1,11× | 8.0% / 9.5% | 3,68 / 3,62 | 178,0 / 126,0 | 917 / 692 |

In `Float32`, `byte_shuffle` and `xor-shuffle` transform `2,16×` into **`3,49×–3,68×`** (and `lz4 + xor-shuffle` reaches `3,46×` to **`482 MiB/s`**), maintaining bit equality even for `-0.0`, `±Inf` and `NaN` with payloads.

---

## 6. Internal structure of Zstd, Frame Granularity and Dictionaries

### 6.1. Internal RFC 8878 (`--suite internals`)

Inspecting RFC 8878 block headers (`Raw_Block=0`, `RLE_Block=1`, `Compressed_Block=2`) in 256 KiB buffers (Zstd 1.5.4, L1 and L3):
- `syn_raw16_constant` (262.144 B → 64 B in L1): `2 Compressed_Block` (Zstd 1.5.4 compressor prefers compressed block repeat sequences to `RLE_Block` explicit).
- `syn_raw16_uniform_adc12` (262.144 B → 224.264 B): `2 Compressed_Block` (because of 4 high zeroed bits).
- Total random Bytes (`test_lsrec_compression`): Zstd automatically drops to **`Raw_Block`** (9 bytes of frame for 32 KiB).

### 6.2. Frame granularity and closing times (`--suite frames`)

| Input | Granularidade / Prazo | Arch D (`zstd L1`) Size / Reason | Arch E (`zstd L1 + filtro`) Size / Reason |
|---|---|---|---|
| `roll_part0001.lsrec` (776.252 B, 9.712 blks) | **1 frame per block** | 1.562.113 B (**0,50× — doubles the size!**) | 1.514.423 B (**0,51×**, 9711 fallbacks) |
| | Agrupado **4 KiB** | 448.232 B (1,73×, 191 chunks) | 275.440 B (2,82×) |
| | Agrupado **16 KiB** | 349.560 B (2,22×, 48 chunks) | 238.197 B (3,26×) |
| | Agrupado **64 KiB** | 328.382 B (2,36×, 12 chunks) | **227.260 B (3,42×)** |
| | Agrupado **256 KiB** | 320.463 B (2,42×, 3 chunks) | 221.309 B (3,51×) |
| | Prazo **100 ms** (Roll ~32 blk/s) | 723.663 B (1,07×, ≤4 blk/chunk) | — |
| | Prazo **500 ms** | 456.539 B (1,70×, ≤17 blk/chunk) | — |
| | Prazo **1000 ms** | 404.501 B (1,92×, ≤33 blk/chunk) | — |
| | Prazo **5000 ms** | 347.069 B (2,24×, ≤164 blk/chunk) | — |
| `t_r0_c8.lsrec` (964.644 B, 120 blks) | **1 frame per block**(8 KB/blk) | 265.980 B (3,63×) | 204.169 B (4,72×) |
| | Agrupado **64 KiB** | 241.485 B (3,99×, 15 chunks) | **179.933 B (5,36×)** |
| `capture-3cce588c` (21.8 MB, 64 KB/blk) | **64 KiB** (1 blk/chunk) | 10.322.027 B (2,12×, 341 chunks) | **5.969.273 B (3,66×)** |
| | Agrupado **256 KiB** | 9.985.295 B (2,19×, 86 chunks) | 5.263.347 B (4,15×) |

**Zstd Dictionary (`--suite dict`):**32 dictionary trained KiB in split circuit (4,000 blocks of Roll →`roll_part0007..0009` evaluation; and 231 blocks of Triggered →`t_r2/r3_c8` evaluation):
- **Roll block by block:** without `0,90×` dictionary (expand 10%), with `1,15–1,19×` dictionary. By comparison, group 16–64 KiB without dictionary gets **`2,36–3,42×`** without depending on external artifact.
- **Triggered block by block:** without `3,28–3,41×` dictionary, with `3,39–3,46×` dictionary ( marginal win < 3%).
**Decision:**Dictionaries do not justify operational complexity or external coupling in decoding.

### 6.3. Zstd Context Memory (`ZSTD_sizeof_CCtx` / `DCtx`)

| Chunk | Level Zstd | `CCtx` (compression) | `DCtx` (decompression) |
|---|---|---|---|
| 64 KiB | `-5` / `-1` | 280,9 KiB | 93,7 KiB |
| **64 KiB** | **1** | **296,9 KiB** | **93,7 KiB** |
| 64 KiB | 3 / 5 | 648,9 KiB / 1.032,9 KiB | 93,7 KiB |
| 256 KiB | 1 / 3 | 568,9 KiB / 1.016,9 KiB | 93,7 KiB |
| 1 MiB | 3 / 5 | 1.272,9 KiB / 3.576,9 KiB | 93,7 KiB |

---

## 7. Comparison of Architectures (A, B, C, D, E) and Replay/Seek

### 7.1. Architectures A–E (`--suite arch` & `--suite extra`)

| File | Arq. | Config | Tamanho Final | Reason | Comp (MiB/s) | Compatible `zstd -d` (byte-a-byte) |
|---|---|---|---|---|---|---|
| `roll_part0001.lsrec` (776.252 B) | **A** | LSREC atual | 776.252 B | 1,00× | — | Original |
| | **B** | Continuous Stream Zstd L1 / L3 | 326.382 / 302.677 B | 2,38× / 2,56× | 53,9 / 23,2 | Yes |
| | **C** | Zstd Seekable 64 KiB L1 / L3 | 327.600 / 317.600 B | 2,37× / 2,44× | 64,5 / 39,6 | Yes (`exit=0`, identical) |
| | **D** | Skippable Meta + Zstd 64 KiB L1 / L3 | 328.382 / 318.382 B | 2,36× / 2,44× | 51,8 / 36,0 | Yes (`exit=0`, identical) |
| | **E** | Container experimental 64 KiB (`delta1-shuffle`, dir comp.) Zstd L1 / L3 | **227.260 / 222.000 B** | **3,42× / 3,50×** | 52,3 / 40,7 | Rebuilds identical LSREC via own reader |
| | **E** | Idem, without compressing block directory (`compress_dir=0`) | 395.006 B | 1,97× | — | Legible block metadata without decompression |
| `t_r0_c8.lsrec` (964.644 B) | **B / C / D** | Zstd L1 (64 KiB para C/D) | 238.300 / 240.400 / 241.485 B | 4,05× / 4,01× / 3,99× | 74,5 / 80,9 / 72,6 | Yes (`exit=0`, identical) |
| | **E** | `delta1-shuffle` + Zstd L1 (64 KiB) | **179.933 B** | **5,36×** | **76,5** | Rebuilds identical LSREC |
| `capture-3cce588c` (21.836.404 B) | **B / C / D** | Zstd L1 (64 KiB para C/D) | 9.740.000 / 10.068.000 / 10.322.027 B | 2,24× / 2,17× / 2,12× | 154,6 / 205,1 / 188,8 | Yes (`exit=0`, identical) |
| | **E** | `xor-shuffle` + Zstd L1 (64 KiB) | **5.969.273 B** | **3,66×** | **131,9** | Rebuilds identical LSREC |

### 7.2. Random Access, Opening and Amplification (`--suite replay`)

100 random seeks with 1.000 sample window (`16.000 B` requested):

| Dataset | Arq. | Opening (cold/hot) | RAM Index | Seek P50 (frio / quente) | Seek P95 (frio / quente) | Amplif. Reading | Amplif. Descomp. |
|---|---|---|---|---|---|---|---|
| `capture-3cce588c` (21.8 MB) | **A** | 121,1 / 37.5 ms | — | 182,4 / 239.2 µs | 351,7 / 525.1 µs | — | — |
| | **C** | 34,8+99,5 / 0,07+69.8 ms* | 35,3 KiB | 530,4 / 540.6 µs | 963,8 / 1011.5 µs | 4,17× | 9,05× |
| | **D** | 65,8 / 7.1 ms | 36,9 KiB | 483,6 / 500.3 µs | 822,5 / 955.4 µs | 4,15× | 9,01× |
| | **E** | **58,1 / 2.2 ms** | **30,1 KiB** | **234,7 / 199.6 µs** | **645,3 / 427.7 µs** | **1,35×** | **5,00×** |
| `t_r0_c8.lsrec` (965 KB) | **A** | 14,5 / 2.4 ms | — | 109,4 / 105.3 µs | 382,9 / 240.5 µs | — | — |
| | **E** | **2,2 / 0.13 ms** | 1,6 KiB | 362,9 / 376.6 µs | 770,4 / 985.5 µs | **0,96×** | 5,14× |
| `roll_part0001.lsrec` (776 KB) | **A** | 7,6 / 4.3 ms | — | 602,6 / 494.6 µs | 2463,8 / 1458.9 µs | — | — |
| | **E** | **0,20 / 0.15 ms** | **1,3 KiB** | 3532 / 3784 µs | 6102 / 6774 µs | 1,61× | 4,96× |

*\*In **C**, opening only the Seek Table (2.689 B) takes `0,07 ms` (hot), but building the LSREC block index requires decompressing all frames (`+69,8 ms` hot / `+99,5 ms` cold). Without the final table (truncated file), the linear frame scan of the Arq. C led `79,4 ms` cold / `19,5 ms` hot.*

- **LRU Chunks Cache (8 chunks) in Arq. E (`--suite extra`):**pan/zoom located on the file's 25%, the hits were**96–97%**Roll/Triggered (`P50 = 0,09 µs`, `P95 = 0,15–0,24 µs`) and **51%**Float32 (`P50 = 0,33 µs`, `P95 = 235,4 µs`).
- **Rotationary complete session (`pi4-usb-1h-b/roll.lsrec.manifest.json`, 13 segments, 117,013 blocks, 9.35 MB):**
  - Arq. A: opening `65,4 ms`, Seek `P50 = 313 µs`, `P95 = 557 µs`.
  - Arq. E: total size **`2,74 MB` (`3,42×`)**, opening of 13 segments in**`1,45 ms`**(footer),**RAM total index `16,5 KiB`**, seek `P50 = 2,90 ms` (no cache LRU between Queries).

---

## 8. Benchmark de Streaming, Pipeline e I/O Real (`RecordingQueue`)

Executed with a single working thread in `RecordingQueue` + `fflush` periodic + `fsync` optional (`--suite streaming`):

| Scene | Escritor | Bytes em disco | `wchar` / `write_bytes` | CPU (s) | Pico Queue | Drops | `max_wr` (µs) | `sync` (ms) |
|---|---|---|---|---|---|---|---|---|
| **Roll 8ch Raw16** (220 blks, ~44 Hz) | Arq. A (`sync`) | 15.088 B | 15.088 / 16.384 | 0,0273 | 1 | 0 | 26,9 | 5 |
| | Arq. E (`Zstd 1`, 64K, `sync`) | 10.434 B | 10.434 / 12.288 | 0,0255 | 1 | 0 | 25,2 | 6 |
| **Triggered 8ch Raw16** (140 blks, ~28 Hz) | Arq. A (`sync`) | 1.125.168 B | 1.125.168 / 1.126.400 | 0,0314 | 1 | 0 | 117,0 | 40 |
| | **Arq. E (`Zstd 1`, 64K, `sync`)**|**157.142 B**|**157.142 / 159.744**|**0,0407**|**1**|**0**|**59,4**|**12** |
| **Stress 8ch Raw16 200 kSa/s** (400 blks burst) | Arq. A (`sync`) | 3.214.528 B | 3.214.528 / 3.215.360 | 0,0309 | 400 | 0 | 582,7 | 1317 |
| | **Arq. E (`Zstd 1`, 64K, `sync`)**|**447.680 B**|**447.680 / 450.560**|**0,0327**|**392**|**0**|**914,7**|**181** |
| **Stress 4ch Float32 200 kSa/s** (400 blks burst) | Arq. A (`sync`) | 6.414.528 B | 6.414.528 / 6.418.432 | 0,0440 | 400 | 0 | 552,8 | 176 |
| | Arq. E (`LZ4 + filt`, 64K, `sync`) | 2.673.239 B | 2.673.239 / 2.674.688 | 0,0541 | 400 | 0 | 826,9 | 73 |

** Repeated writing test + `fsync` in 8.77 MB Float32 (`capture-3023af4c`, 3 repeats):**
- **Arq. A** (`8,77 MB` without compression + `fsync`): `277,6 ms`, `427,2 ms`, `254,6 ms` (**median `277,6 ms`**).
- **Arq. E** (`Zstd 1 + xor-shuffle` → `2,36 MB` + `fsync`): `152,2 ms`, `125,5 ms`, `139,7 ms` (**mediana `139,7 ms` — ~2,0× faster in total, including the time of CPU compression!**).

The `RecordingQueue`'s single thread had wide clearance: at Triggered 8ch (`~220 KB/s`), it spent only `40,7 ms` of CPU on `5,0 s` (< 1% of a core) and reduced `write_bytes` traffic by **7,1×**.

*(Note: the optional experiment of transparent Btrfs was not performed because `btrfs-progs` is not installed and there was no authorised experimental volume Btrfs in the environment.)*

---

## 9. Lossless Integrity, Recovery and Validation

All integrity cases were checked in the GoogleTest [`lsrec_compression_test.cpp`](../../tests/recording/lsrec_compression_test.cpp) suite (**6/6 tests passing on 71–81 ms**) and on actual interrupted catches:

- **Lossless loyalty:** B, C, D files validated byte a byte against the original including via CLI official `zstd -d`. Architecture E reconstructed byte a byte all the original CRCs (`BlockHeader::block_crc32`), `trailing_adc_words`, gap flags, `SegmentIdentity` and `CaptureCompletionTrailer` (`LSEND01`).
- **Trunking and no final table / trailer:**
  - Arq. C truncated in end 30% (without Seek Table): player fallsback by linear scan of Zstd headers and recovers all previous full frames.
  - Arq. And truncated inside the last chunk (without footer): recovers all previous complete chunks (`N - 1`).
- **Intermediate corruption:** Flip bytes on chunk 1 (from 4+) both in Arq. D and in Arq. E: the reader detects CRC/frame error, resyncs by the skippable frame marker (`0x184D2A51`) or `kArchEChunkSync` (`0x4C534348`), discards only the corrupted chunk and fully recovers the prefix (chunk 0) and all subsequent chunks (chunks 2.N).
- **Mixed Input Protection (Memory DoS):**Forged Header declaring `payload_raw_bytes = 2 GiB` is rejected by the `kMaxSafeFrameBytes` (64 MiB) ceiling without allocation or infinite loop.
- **Real interrupted chapters:**
  - `pi4-usb-1h/roll_part0009.lsrec` (`RecordedGaps`, `LSGAP01`, 5,122 blocks): `349.116 B → 99.292 B` in Arq. E, recovered **5.122/5.122 blocks**.
  - `rec-sim/s_KILL_part0013.lsrec` (`Corrupted` by SIGKILL in the 8th block, 7 intact blocks): `914.556 B → 244.366 B`, recovered **7/7 intact blocks**.
- **Maximum loss by interruption/corruption:**limiting chunks to **64 KiB**decompressed (and with maximum closing time of **500–1000** in slow acquisitions), the maximum loss in an abrupt failure or punctual corruption of a chunk is limited to **≤64 KiB**(or ≤ 0,5–1.0 s of data in Roll), preserving fully all previous chunks already flushed.

---

## 10. Answers to Architecture Issues

1. **Which codec offers the best cost-to-economy ratio in Raspberry Pi?**
   **Zstandard level 1** (`zstd 1`). `3,30–5,44×` delivery in Raw16 (with `delta1-shuffle`) and `3,49–3,68×` in Float32 (with `shuffle`/`xor-shuffle`) the `126–318 MiB/s` compression and `1,0–3,6 GiB/s` decompression in Cortex-A72, using `~297 KiB` only, `CCtx` and `~94 KiB` of `DCtx`. `LZ4` is a good second option only if the target requires > 400 MiB/s compression (e.g.: Float32 with `xor-shuffle` with 482 MiB/s), but in Raw16 delivers half of the Zstd economy (`1,60–2,92×`).
2. **Which granularity of frames is more suitable?**
   **64 KiB decompressed**(with maximum closing time of **500 ms to 1000 ms** in slow acquisitions such as Roll/Scan).A frame per block destroys compression in Roll (`0,50×`, expanding 2×); 64 KiB captures > 95% of maximum compression gain (`3,42×` vs `3,52×` in 1 MiB) keeping thin seed and maximum loss by failure ≤ 64 KiB.
3. **Is it possible to apply reversible filters before compression?**
   **Yes, strongly.**In Raw16, `delta1-shuffle` elevates `t_r0_c8` from `4,20×` to `5,44×` and accelerates Zstd from `93,5` to `127,0 MiB/s`. In Float32, `byte_shuffle` / `xor-shuffle` elevates `capture-3cce588c` from `2,16×` to `3,49–3,68×` (and `317,7 MiB/s` with `byte_shuffle`). `bitshuffle` scalar does not compensate the higher cost 6× in decompression.
4. **Value to package the samples of 12 bits?**
   **Not as general filter before Zstd.** `pack12` reduces real structured signals (`3,30× → 2,93×` in Roll; `4,20× → 3,88×` in Triggered) because it destroys byte alignment. It is only useful as specific fallback for uniform white noise data of 12 bits (`1,17× → 1,33×`).
5. **Are skippable frames useful for LibreScope metadata?**
   **Yes, when direct compatibility with `zstd -d` CLI is priority** (Architecture D). They allow storing UUID, chunk indexes, timestamps and checkpoints without preventing byte-byte reconstruction by the default decoder, provided that the metadata have CRC32 itself and are not the only source of essential metadata.
6. **Is the Zstd Seekable Format sufficient for our needs?**
   **Not in isolation.** It solves the seek by offset of decompressed bytes, but does not index `seq_id`, samples per channel, timestamps or gaps without decompressing the entire file to mount the second index level (`+70–100 ms` in 21.8 MB), and its single final table is lost in crash without scan fallback.
7. **Do we need a LSREC container with native compression?**
   **Not immediately for production, but Architecture E is technically superior if the goal is to write compressed streaming with efficient Seek and Roll.** While Architecture D reaches only `2,36×` in Roll (because 36 bytes headers remain scattered in the stream), Architecture E reaches **`3,42×` in Roll**(compressing the block directory by chunk) and**`5,36×` in Triggered** with `read_amp = 0,96–1,35×` in the replay and opening in `< 2,5 ms`. If priority is only to reduce post-session or archive disk, compress closed segments with Zstd Seekable / Arq. D preserves 100% from the current simplicity of `CaptureWriter`.
8. **How much data can we lose in a interruption or corruption?**
   With independent chunks of **64 KiB** and closing deadline of **500–1000 ms** aligned with `flush_interval` of `RecordingQueue`, an abrupt break (`SIGKILL`/power drop) loses only the pending data of the open chunk (**≤64 KiB** or **X1 s** in Roll), and the corruption of an intermediate chunk loses only that single chunk, keeping recoverable prefix and suffix.
9. **Does the reduction of I/O justify the additional complexity?**
   **For long sessions and scenarios with `fsync` on USB/SD media, yes.**In 8.77 MB Float32, compress + burn + `fsync` on Arq. And it was **~2× faster**(`139,7 ms` vs `277,6 ms` in Arq. A), and in the 8ch Raw16 burst reduced `fsync` from `1317 ms` to `181 ms` (7,3× less stall!), mitigating exactly the neck that caused the queue to overflow in previous rotations in Pi 4. For short or low-rate recordings (Roll 8ch = `3 KB/s`), the real-time economy of I/O is irrelevant (`~15 MB/h` → `~4,5 MB/h`); the post-rotation compression already solves the disk space without playing the recorder in real time.
10. **Is a recording thread enough?**
    **Yes.** The current single thread of `RecordingQueue` easily supports serialization + CRC + `delta1-shuffle`/`xor-shuffle` + `Zstd L1` + I/O plus `125 MiB/s` (far above the physical `~0,22 MiB/s` of the Hantek USB Triggered and `~3,2 MiB/s` of the 4ch Float32 simulator).
11. **What settings are appropriate for Pi 3B+?**
    Considering the limited RAM of **1 GB** and the Cortex-A53 of Pi 3B+ (not physically tested in this round):
    - **Codec/Level:**`Zstd L1` (or `-1` if CPU press Float32 200 kSa/s) with **1 thread**; avoid levels ≥ 3 and chunks ≥ 256 KiB to not raise `CCtx` above 1 MiB.
    - **Chunk:** **64 KiB**(`CCtx ≈ 297 KiB`, `DCtx ≈ 94 KiB`), closing time **500 ms**, limited queue (`RecordingQueue` ≤ 512–1024 slots) and replay cache LRU ≤ **16 MiB**.
    - **Filtros:** `delta1-shuffle` (Raw16) e `byte_shuffle` / `xor-shuffle` (Float32); evitar `bitshuffle` escalar.

---

## 11. Architectural Recommendation

1. **Short term (less risk, zero change in LSREC of production):**Keep current `CaptureWriter` for real-time recording and add asynchronous compression**spinning segment**(or offline) using **Architecture D**(Zstd L1 frames of 64 KiB with metadata in skippable frames, compatible with `zstd -d`) or **Architecture E**if `3,4×` is desired also in high block count Roll sessions.
2. **Medium term (if the product evolves to native compressed recording in Pi 3B+/Pi 4 with slow media):** Adopt the model of **Earchitecture**(independent chunks of 64 KiB, `Zstd L1`, `delta1-shuffle` for Raw16, `xor-shuffle` for Float32, block directory compressed by chunk, automatic fallback for raw in incompressible chunks, CRC32 preserved by block and Chunk, optional footer with fallback by linear scan and closing time of 500–1000 ms).

---

## 12. Playable Commands

```bash
# Compilar benchmarks e testes experimentais (dependências de compressão opcionais)
cmake -S . -B build-pi-bench -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER=clang-22 -DCMAKE_CXX_COMPILER=clang++-22 \
    -DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld-22 \
    -DLIBRESCOPE_BUILD_GUI=OFF -DLIBRESCOPE_BUILD_BENCHMARKS=ON
cmake --build build-pi-bench --target benchmark_lsrec_compression test_lsrec_compression -j 4

# Executar suíte funcional e de recuperação (GoogleTest)
./build-pi-bench/test_lsrec_compression

# Caracterizar corpus LSREC real
./build-pi-bench/benchmark_lsrec_compression --characterize /home/pi/gravacoes/

# Benchmark de codecs e filtros
./build-pi-bench/benchmark_lsrec_compression --suite codecs \
    --input /home/pi/gravacoes/pi4-usb-1h-b/roll_part0001.lsrec \
    --input /home/pi/gravacoes/capture-3cce588c-e275efa0-70d594bf.lsrec \
    --repeat 5 --csv /tmp/codecs_filters.csv

# Granularidade, arquiteturas A-E, replay/seek e streaming I/O
./build-pi-bench/benchmark_lsrec_compression --suite frames \
    --input /home/pi/gravacoes/pi4-usb-1h-b/roll_part0001.lsrec \
    --input /home/pi/gravacoes/capture-3cce588c-e275efa0-70d594bf.lsrec
./build-pi-bench/benchmark_lsrec_compression --suite arch \
    --input /home/pi/gravacoes/pi4-usb-1h-b/roll_part0001.lsrec \
    --input /home/pi/gravacoes/capture-3cce588c-e275efa0-70d594bf.lsrec
./build-pi-bench/benchmark_lsrec_compression --suite replay \
    --input /home/pi/gravacoes/pi4-usb-1h-b/roll_part0001.lsrec \
    --input /home/pi/gravacoes/capture-3cce588c-e275efa0-70d594bf.lsrec \
    --manifest /home/pi/gravacoes/pi4-usb-1h-b/roll.lsrec.manifest.json
./build-pi-bench/benchmark_lsrec_compression --suite streaming
./build-pi-bench/benchmark_lsrec_compression --suite extra \
    --input /home/pi/gravacoes/pi4-usb-1h-b/roll_part0001.lsrec \
    --input /home/pi/gravacoes/capture-3cce588c-e275efa0-70d594bf.lsrec
```
