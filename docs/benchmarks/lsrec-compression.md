# Estudo Experimental de Compressão Lossless, Streaming e Acesso Aleatório para Gravações LSREC

**Escopo:** Avaliação arquitetural baseada em medições reais no Raspberry Pi 4 (sem alterar o formato LSREC de produção nem o pipeline de aquisição em produção).

> [!WARNING]
> **Errata (Rodada 3):** as razões de compressão de Roll/Scan deste relatório foram medidas sem prazo de fechamento de chunk; com o prazo recomendado aqui (500–1000 ms) a razão real em Roll 8ch é `1,3–2,0×`, não `3,4–5,4×`. A garantia de prazo não valia com entrada ociosa (bug corrigido), a perda em queda de energia não estava limitada (sem fsync periódico) e o teste de Zstd multithread não exercitava paralelismo. Veja [`lsrec-compression-realtime-policy.md`](lsrec-compression-realtime-policy.md).

---

## 1. Ambiente Experimental

| Item | Medição / Valor |
|---|---|
| Placa | Raspberry Pi 4 Model B Rev 1.5 (`aarch64`, 64 bits) |
| CPU | 4 × ARM Cortex-A72, 600–1800 MHz (`ondemand`, observado 1600–1800 MHz durante ensaios) |
| RAM / Swap | 7,6 GiB disponíveis (`8 GB` físicos) + 256 MiB zram |
| Sistema Operacional | Debian GNU/Linux 12 (`bookworm`), kernel `6.12.115+rpt-rpi-v8` |
| Armazenamento | Pendrive USB 3.2 SanDisk (`sda2`, `ext4`, 56,8 GiB) |
| Temperatura / Throttling | `37.4–39.9 °C` ao longo dos ensaios, `throttled=0x0` |
| Compilador e Flags | Debian Clang 22.1.8, LLD 22.1.8, `-O3 -DNDEBUG -std=c++2b` (C++23) |
| Bibliotecas de Compressão | `libzstd 1.5.4`, `liblz4 1.9.4`, `zlib 1.2.13`, `liblzma 5.4.1`, `libflac 1.4.2` |
| Plataformas não disponíveis | Raspberry Pi 3B+ físico e host x86-64 não estavam disponíveis neste ambiente; nenhum número foi inventado para essas plataformas (a seção de Pi 3B+ apresenta dimensionamento derivado dos perfis de RAM/CPU medidos no Pi 4). |

### Dependências e Licenças Avaliadas

| Biblioteca | Versão | Licença | Observação |
|---|---|---|---|
| `zstd` (`libzstd`) | 1.5.4 | BSD-3-Clause / GPLv2 (dual) | Candidato principal; API estável em C/C++; streaming + skippable frames nativos. |
| `lz4` (`liblz4`) | 1.9.4 | BSD-2-Clause | Altíssima vazão e baixíssima RAM; menor compressão em Roll/Triggered sem filtro forte. |
| `zlib` | 1.2.13 | zlib License | Já presente no sistema; 3–10× mais lento que Zstd L1 com taxa similar. |
| `flac` (`libFLAC`) | 1.4.2 | BSD-3-Clause | Apenas inteiros (Raw16); 3–4× mais lento para comprimir que Zstd L1 e ~4× mais lento para descomprimir. |
| `xz` (`liblzma`) | 5.4.1 | 0BSD / Public Domain | LZMA2 (~5–9 MiB/s compressão); inviável para streaming em tempo real, útil apenas para arquivamento offline. |

As dependências de compressão foram mantidas estritamente opcionais em [`benchmarks/CMakeLists.txt`](../../benchmarks/CMakeLists.txt) e restritas aos alvos experimentais (`benchmark_lsrec_compression` e `test_lsrec_compression`).

---

## 2. Análise da Implementação Atual do LSREC

O levantamento de [`capture_format.hpp`](../../include/hantek/recording/capture_format.hpp), [`capture_writer.cpp`](../../src/recording/capture_writer.cpp), [`capture_reader.cpp`](../../src/recording/capture_reader.cpp), [`indexed_capture_reader.cpp`](../../src/recording/indexed_capture_reader.cpp), [`capture_recovery.cpp`](../../src/recording/capture_recovery.cpp), [`rotating_capture_writer.cpp`](../../src/recording/rotating_capture_writer.cpp) e [`recording_queue.hpp`](../../include/hantek/recording/recording_queue.hpp) destaca os pontos arquiteturais críticos:

- **Cabeçalho de arquivo (64 bytes + extensões):** `CaptureFileHeader` (64 B, CRC32 nos 60 primeiros bytes), opcional `CaptureTransformExtension` (196 B em V4/V5 Raw16) e `CaptureSegmentExtension` (24 B em V5: `session_uuid` + `segment_index` + CRC32).
- **Cabeçalho de bloco (`BlockHeader`, 36 bytes):** marcador `0xAA55BEEF`, `seq_id` (8 B), `timestamp_ns` (8 B), `points_per_channel` (4 B), `payload_bytes` (4 B), `channel_mask` (1 B), `flags` (1 B: lacunas, overrun, truncado, erro HW e proveniência de relógio nos bits 4–6), `trailing_adc_words` (1 B), `physical_scan_width` (1 B) e `block_crc32` (4 B; cobre payload em V1/V2 e bytes 0–31 do cabeçalho + payload em V3–V5).
- **Payload e varredura incompleta:** vetores contíguos por canal ativo (`RawAdc12_Int16` em `uint16_t` 0–4095 ou `Float32_Volts` IEEE-754) seguidos por `trailing_adc_words` palavras de 16 bits da varredura parcial em ordem de chegada.
- **Encerramento e recuperação:** `CaptureCompletionTrailer` (`LSEND01\0`, 64 B) ou marcador terminal `USB_GAP_TRAILER` (`LSGAP01\0`, 8 B). Em `IndexedCaptureReader`, o índice compactado mantém `StoredBlock` (20 B/bloco) + `OffsetRun` + `AttributeRun` + `SequenceRun` e cache LRU limitado por padrão a 32 MiB.

**O que precisa estar acessível sem descomprimir grandes regiões do arquivo:**
1. Metadados de sessão e segmento (`version`, `sample_format`, `channel_mask`, taxas, faixas/transformações, `session_uuid`, `segment_index`).
2. Mapeamento de intervalos de `seq_id`, `global_sample_offset`, `timestamp_ns`, contagem de blocos/amostras e flags de lacuna/erro por chunk ou segmento.
3. Posição em disco e tamanho comprimido/descomprimido de cada unidade independente de descompressão.

---

## 3. Corpus Experimental e Caracterização

### 3.1. Capturas reais disponíveis (somente leitura)

Foram inventariados e auditados **40 arquivos LSREC em `/home/pi/gravacoes/`** e **238 arquivos em `/home/pi/librescope-pi4-evidence/`** (278 arquivos no total, sem modificar nenhum original):

| Conjunto / Arquivo | Origem | Versão / Fmt | Canais / Máscara | Taxa/ch nominal | Tamanho (B) | Blocos | Pts/blk (P50) | Payload/blk (P50) | Overhead Cabeçalhos | Taxa efetiva | Integridade |
|---|---|---|---|---|---|---|---|---|---|---|---|
| `pi4-usb-1h-b/roll_part0001..0013` (13 segs) | Hantek USB físico (Roll) | v5 / Raw16 | 8 (`255`) | 89,1 Sa/s | 9.347.296 (part01: 776.252) | 117.013 (part01: 9.712) | 3 | 48 B | **45,09%** | 32,4 blk/s · 2,59 KB/s | `Complete` |
| `pi4-usb-1h/roll_part0001..0009` (9 segs) | Hantek USB físico (Roll) | v5 / Raw16 | 8 (`255`) | 89,1 Sa/s | 7.560.224 (part09: 349.116) | 110.603 (part09: 5.122) | 2 | 32 B | **52,85%** | 44,2 blk/s · 3,01 KB/s | `Complete` (1–8), `RecordedGaps` (part09 `LSGAP01`) |
| `ab-roll/.../10_r10_m1_1/c_part0001.lsrec` | Hantek USB físico (Roll 1ch) | v5 / Raw16 | 1 (`1`) | 401,0 Sa/s | 81.262 | 1.804 | 4 | 8 B | **80,35%** | 90,3 blk/s · 4,07 KB/s | `Complete` |
| `matrix-trig/t_r0_c8.lsrec` | Hantek USB físico (Triggered) | v4 / Raw16 | 8 (`255`) | 300 kSa/s | 964.644 | 120 | 500 | 8.000 B | 0,48% | 30,5 blk/s · 244,9 KB/s | `Complete` |
| `matrix-trig/t_r3_c1.lsrec` | Hantek USB físico (Triggered) | v4 / Raw16 | 1 (`1`) | 200 kSa/s | 635.168 | 79 | 4.000 | 8.000 B | 0,50% | 20,3 blk/s · 162,9 KB/s | `Complete` |
| `matrix-cont/trig_r2_m129.lsrec` | Hantek USB físico (não contíguo) | v4 / Raw16 | 2 (`129`) | 200 kSa/s | 763.744 | 95 | 2.000 | 8.000 B | 0,49% | 24,1 blk/s · 193,7 KB/s | `Complete` |
| `matrix-cont/scan_r10_m255.lsrec` | Hantek USB físico (Scan) | v4 / Raw16 | 8 (`255`) | 100,0 Sa/s | 15.484 | 202 | 2 | 32 B | **49,06%** | 49,3 blk/s · 3,78 KB/s | `Complete` |
| `trigger/range_400mV.lsrec` | Hantek USB físico (saturado 400 mV) | v4 / Raw16 | 1 (`1`) | 200 kSa/s | 482.484 | 60 | 4.000 | 8.000 B | 0,51% | 20,4 blk/s · 164,1 KB/s | `Complete` |
| `capture-3cce588c-e275efa0-70d594bf.lsrec` | Simulador (4ch Float32) | v3 / Float32 | 4 (`15`) | 200 kSa/s | 21.836.404 | 341 | 4.000 | 64.000 B | 0,06% | 50,1 blk/s · 3,21 MB/s | `Complete` |
| `capture-1d9e62f4-9ee4807c-b73215c6.lsrec` | Simulador (4ch Float32) | v3 / Float32 | 4 (`15`) | 200 kSa/s | 14.920.516 | 233 | 4.000 | 64.000 B | 0,06% | 50,2 blk/s · 3,22 MB/s | `Complete` |
| `capture-3023af4c-98340ce2-12cd2555.lsrec` | Simulador (4ch Float32) | v3 / Float32 | 4 (`15`) | 200 kSa/s | 8.773.060 | 137 | 4.000 | 64.000 B | 0,06% | 50,4 blk/s · 3,22 MB/s | `Complete` |
| `rec-sim/s_KILL_part0013.lsrec` | Simulador (SIGKILL) | v5 / Float32 | 8 (`255`) | 200 kSa/s | 914.556 | 7 válidos | 4.000 | 128.000 B | 0,04% | — | `Corrupted` (bloco final truncado) |

**Achado crítico sobre Roll:** Em modo Roll com blocos pequenos, o cabeçalho de 36 bytes do `BlockHeader` representa **45,1% a 80,35%** de todo o arquivo gravado. Qualquer esquema que comprima bloco a bloco isoladamente ou preserve cabeçalhos de 36 bytes sem agrupamento desperdiça grande parte da economia possível.

### 3.2. Corpus sintético determinístico

Implementado em [`lsrec_corpus.cpp`](../../benchmarks/compression/lsrec_corpus.cpp) com semente fixa (`0x4C535245433031ULL`), cobrindo 12 classes de sinais (`constant`, `sine`, `square`, `ramp`, `pwm`, `ignition`, `ckp_cmp`, `transients`, `dc_noise`, `random_noise`, `uniform_adc12`, `mixed_channels`), nos formatos `Raw16` e `Float32`, além de casos extremos IEEE-754 (`-0.0`, `±Inf`, subnormais, NaNs com payloads arbitrários) e `trailing_adc_words`.

---

## 4. Comparação de Codecs (Sem Filtro Reversível, Chunks de 64 KiB, 1 Thread)

Medições em memória (`--suite codecs --repeat 5`), validando round-trip bit a bit em 100% das 684 execuções:

| Dataset | Codec / Nível | Razão | Economia | Bytes/Sa | Compressão (MiB/s) | Descompressão (MiB/s) | Latência P95/chunk (µs) |
|---|---|---|---|---|---|---|---|
| `roll_part0001.lsrec` (Raw16 8ch) | `zstd -5` | 2,53× | 60,4% | 0,79 | 96,9 | 1102,2 | 709,0 |
| | `zstd -1` | 3,03× | 67,0% | 0,66 | 75,3 | 1019,5 | 774,1 |
| | **`zstd 1`** | **3,30×** | **69,7%** | **0,61** | **79,8** | **954,5** | **1014,8** |
| | `zstd 3` | 3,41× | 70,7% | 0,59 | 58,6 | 921,3 | 1248,6 |
| | `zstd 5` | 3,48× | 71,2% | 0,58 | 24,2 | 783,6 | 2691,1 |
| | `lz4` (fast=1) | 1,60× | 37,3% | 1,25 | 209,5 | 1804,6 | 463,0 |
| | `lz4hc 3` | 2,28× | 56,1% | 0,88 | 23,8 | 2677,8 | 2676,6 |
| | `zlib 1` / `6` | 3,22× / 3,60× | 69,0% / 72,2% | 0,62 / 0,56 | 38,3 / 5,4 | 609,1 / 641,4 | 1741,7 / 12539,8 |
| | `flac 0` / `5` | 2,96× / 3,60× | 66,2% / 72,3% | 0,68 / 0,55 | 56,3 / 28,1 | 285,1 / 233,0 | 1288,9 / 1978,2 |
| | `lzma2 1` | 4,19× | 76,1% | 0,48 | 5,7 | 26,8 | 12681,6 |
| `t_r0_c8.lsrec` (Raw16 8ch Trig) | `zstd -1` / `1` / `3` | 3,69× / 4,20× / 4,34× | 72,9% / 76,2% / 76,9% | 0,54 / 0,48 / 0,46 | 123,7 / 93,5 / 62,1 | 1094 / 929 / 886 | — |
| | `lz4` | 1,83× | 45,5% | 1,09 | 239,5 | 1642,3 | — |
| `capture-3cce588c` (Float32 4ch) | `zstd -1` / `1` / `3` | 1,97× / 2,16× / 2,17× | 49,3% / 53,7% / 53,9% | 2,03 / 1,85 / 1,84 | 723,3 / 251,1 / 175,4 | 5697 / 1625 / 1465 | 87,9 / 259,6 / 955,0 |
| | `lz4` | 1,97× | 49,3% | 2,03 | 899,3 | 7914,6 | 110,1 |
| | `zlib 1` / `6` | 2,19× / 2,20× | 54,4% / 54,6% | 1,83 / 1,82 | 26,8 / 22,6 | 806,9 / 785,7 | 2546,4 / 2981,3 |
| | `lzma2 1` | 2,72× | 63,2% | 1,47 | 4,8 | 20,2 | 14113,7 |

**Multithreading no Zstd (L3, `syn_mixed_channels` 4 MiB Raw16 + `delta1-shuffle`):**
- Chunk 256 KiB: 1 thread = `84,2 MiB/s`, 2 threads = `85,7 MiB/s`, 4 threads = `87,8 MiB/s` (ganho < 5%).
- Chunk 1 MiB: 1 thread = `73,6 MiB/s`, 2 threads = `61,5 MiB/s`, 4 threads = `60,1 MiB/s` (overhead de sincronização/alocação piora a vazão!).
**Conclusão:** Uma única thread de compressão é claramente superior em eficiência por watt, simplicidade e memória no Pi 4.

---

## 5. Filtros Reversíveis Especializados e Empacotamento de 12 bits

### 5.1. Raw16 (12 bits em `uint16_t`)

| Dataset | Filtro + Codec | Razão | Economia | Bytes/Sa | Comp (MiB/s) | Decomp (MiB/s) |
|---|---|---|---|---|---|---|
| `roll_part0001.lsrec` | `none` + `zstd 1` | 3,30× | 69,7% | 0,61 | 79,8 | 954,5 |
| | `pack12` puro (`none`) | 1,33× | 25,0% | 1,50 | 584,0 | 4698,6 |
| | `pack12` + `zstd 1` | **2,93×** | 65,9% | 0,68 | 72,4 | 818,1 |
| | `pack12` + `lz4` | 2,03× | 50,8% | 0,98 | 156,0 | 2390,9 |
| | `shuffle` + `zstd 1` | 3,38× | 70,4% | 0,59 | 120,5 | 1342,3 |
| | **`delta1-shuffle` + `zstd 1`** | **3,55×** | **71,8%** | **0,56** | **125,9** | **1082,0** |
| | `delta1-bitshuffle` + `zstd 1` | 3,70× | 73,0% | 0,54 | 51,1 | 165,0 |
| `t_r0_c8.lsrec` | `none` + `zstd 1` | 4,20× | 76,2% | 0,48 | 93,5 | 928,6 |
| | `pack12` + `zstd 1` | **3,88×** | 74,2% | 0,52 | 84,6 | 1049,3 |
| | **`delta1-shuffle` + `zstd 1`** | **5,44×** | **81,6%** | **0,37** | **127,0** | **1107,9** |
| | `delta1-shuffle` + `lz4` | 2,92× | 65,8% | 0,68 | 248,6 | 1646,6 |
| | `delta1-bitshuffle` + `zstd 1` | 5,46× | 81,7% | 0,37 | 68,5 | 184,8 |
| `t_r3_c1.lsrec` | `none` + `zstd 1` | 4,98× | 79,9% | 0,40 | 103,4 | 896,8 |
| | **`delta1-shuffle` + `zstd 1`** | **6,39×** | **84,4%** | **0,31** | **108,5** | **1122,7** |
| `trig_r2_m129.lsrec` | `none` + `zstd 1` | 4,87× | 79,5% | 0,41 | 88,5 | 813,2 |
| | **`delta1-shuffle` + `zstd 1`** | **6,09×** | **83,6%** | **0,33** | **132,8** | **1100,6** |
| `syn_mixed_channels` | `none` + `zstd 1` | 4,45× | 77,5% | 0,45 | 140,0 | 1452,0 |
| | `pack12` + `zstd 1` | 3,94× | 74,7% | 0,51 | 150,9 | 1519,7 |
| | **`delta1-shuffle` + `zstd 1`** | **7,39×** | **86,5%** | **0,27** | **216,8** | **1377,6** |
| `syn_uniform_adc12` (pior caso) | `none` + `zstd 1` | 1,17× | 14,4% | 1,71 | 187,0 | 742,3 |
| | **`pack12` + `zstd 1`** | **1,33×** | **25,0%** | **1,50** | **410,6** | **3532,1** |

**Achados chave para Raw16:**
1. **`pack12` antes do Zstd piora sinais reais** (`3,30× → 2,93×` em Roll, `4,20× → 3,88×` em Triggered, `4,45× → 3,94×` em `syn_mixed_channels`) porque quebra o alinhamento de bytes e mistura os 4 bits nulos do byte alto. Só ajuda ruído branco uniforme (ou combinado com `lz4` sem filtro).
2. **`delta1-shuffle` + Zstd L1 é o ponto ótimo de Pareto:** aumenta a compressão para **3,55×–7,39×** E **acelera a compressão** (`79,8 → 125,9 MiB/s` em Roll, `93,5 → 127,0 MiB/s` em Triggered), porque os bytes altos ficam quase constantes (`0x00`), reduzindo o trabalho do Zstd.
3. **`bitshuffle` escalar não compensa:** ganha apenas `0,02–0,15×` sobre `delta1-shuffle` ao custo de **2× menos vazão na compressão e 6× menos na descompressão** (`165–210 MiB/s` vs `1082–1378 MiB/s`).

### 5.2. Float32 (preservando bits exatos IEEE-754)

| Dataset | Filtro + Codec | Razão | Economia | Bytes/Sa | Comp (MiB/s) | Decomp (MiB/s) |
|---|---|---|---|---|---|---|
| `capture-3cce588c` (21,8 MB) | `none` + `zstd 1` | 2,16× | 53,7% | 1,85 | 251,1 | 1624,9 |
| | **`shuffle` + `zstd 1`** | **3,49×** | **71,4%** | **1,14** | **317,7** | **3621,8** |
| | **`xor-shuffle` + `zstd 1`** | **3,68×** | **72,8%** | **1,09** | **238,1** | **2910,5** |
| | `xor-shuffle` + `lz4` | 3,46× | 71,1% | 1,16 | 482,3 | 3392,1 |
| `syn_sine` (Float32) | `none` / `shuffle` + `zstd 1` | 10,80× / **18,74×** | 90,7% / **94,7%** | 0,37 / **0,21** | 416,8 / 391,9 | 3986 / 3331 |
| `syn_dc_noise` (Float32) | `none` / `shuffle` + `zstd 1` | 1,26× / **1,43×** | 20,7% / **29,9%** | 3,17 / **2,80** | 206,5 / 225,1 | 874 / 970 |
| `syn_random_noise` (Float32) | `none` / `shuffle` + `zstd 1` | 1,09× / 1,11× | 8,0% / 9,5% | 3,68 / 3,62 | 178,0 / 126,0 | 917 / 692 |

Em `Float32`, `byte_shuffle` e `xor-shuffle` transformam `2,16×` em **`3,49×–3,68×`** (e `lz4 + xor-shuffle` atinge `3,46×` a **`482 MiB/s`**), mantendo igualdade bit a bit inclusive para `-0.0`, `±Inf` e `NaN` com payloads.

---

## 6. Estrutura Interna do Zstd, Granularidade de Frames e Dicionários

### 6.1. Blocos internos RFC 8878 (`--suite internals`)

Inspecionando os cabeçalhos de bloco RFC 8878 (`Raw_Block=0`, `RLE_Block=1`, `Compressed_Block=2`) em buffers de 256 KiB (Zstd 1.5.4, L1 e L3):
- `syn_raw16_constant` (262.144 B → 64 B em L1): `2 Compressed_Block` (o compressor do Zstd 1.5.4 prefere sequências de repetição em bloco comprimido a `RLE_Block` explícito).
- `syn_raw16_uniform_adc12` (262.144 B → 224.264 B): `2 Compressed_Block` (por causa dos 4 bits altos zerados).
- Bytes totalmente aleatórios (`test_lsrec_compression`): o Zstd cai automaticamente para **`Raw_Block`** (9 bytes de framing para 32 KiB).

### 6.2. Granularidade de frames e prazos de fechamento (`--suite frames`)

| Input | Granularidade / Prazo | Arch D (`zstd L1`) Tamanho / Razão | Arch E (`zstd L1 + filtro`) Tamanho / Razão |
|---|---|---|---|
| `roll_part0001.lsrec` (776.252 B, 9.712 blks) | **1 frame por bloco** | 1.562.113 B (**0,50× — dobra o tamanho!**) | 1.514.423 B (**0,51×**, 9711 fallbacks) |
| | Agrupado **4 KiB** | 448.232 B (1,73×, 191 chunks) | 275.440 B (2,82×) |
| | Agrupado **16 KiB** | 349.560 B (2,22×, 48 chunks) | 238.197 B (3,26×) |
| | Agrupado **64 KiB** | 328.382 B (2,36×, 12 chunks) | **227.260 B (3,42×)** |
| | Agrupado **256 KiB** | 320.463 B (2,42×, 3 chunks) | 221.309 B (3,51×) |
| | Prazo **100 ms** (Roll ~32 blk/s) | 723.663 B (1,07×, ≤4 blk/chunk) | — |
| | Prazo **500 ms** | 456.539 B (1,70×, ≤17 blk/chunk) | — |
| | Prazo **1000 ms** | 404.501 B (1,92×, ≤33 blk/chunk) | — |
| | Prazo **5000 ms** | 347.069 B (2,24×, ≤164 blk/chunk) | — |
| `t_r0_c8.lsrec` (964.644 B, 120 blks) | **1 frame por bloco** (8 KB/blk) | 265.980 B (3,63×) | 204.169 B (4,72×) |
| | Agrupado **64 KiB** | 241.485 B (3,99×, 15 chunks) | **179.933 B (5,36×)** |
| `capture-3cce588c` (21,8 MB, 64 KB/blk) | **64 KiB** (1 blk/chunk) | 10.322.027 B (2,12×, 341 chunks) | **5.969.273 B (3,66×)** |
| | Agrupado **256 KiB** | 9.985.295 B (2,19×, 86 chunks) | 5.263.347 B (4,15×) |

**Dicionários Zstd (`--suite dict`):** Treinado dicionário de 32 KiB em split disjunto (4.000 blocos de Roll → avaliação em `roll_part0007..0009`; e 231 blocos de Triggered → avaliação em `t_r2/r3_c8`):
- **Roll bloco a bloco:** sem dicionário `0,90×` (expande 10%), com dicionário `1,15–1,19×`. Em comparação, agrupar 16–64 KiB sem dicionário obtém **`2,36–3,42×`** sem depender de artefato externo.
- **Triggered bloco a bloco:** sem dicionário `3,28–3,41×`, com dicionário `3,39–3,46×` (ganho marginal < 3%).
**Decisão:** Dicionários não justificam a complexidade operacional nem o acoplamento externo na decodificação.

### 6.3. Memória de Contextos Zstd (`ZSTD_sizeof_CCtx` / `DCtx`)

| Chunk | Nível Zstd | `CCtx` (compressão) | `DCtx` (descompressão) |
|---|---|---|---|
| 64 KiB | `-5` / `-1` | 280,9 KiB | 93,7 KiB |
| **64 KiB** | **1** | **296,9 KiB** | **93,7 KiB** |
| 64 KiB | 3 / 5 | 648,9 KiB / 1.032,9 KiB | 93,7 KiB |
| 256 KiB | 1 / 3 | 568,9 KiB / 1.016,9 KiB | 93,7 KiB |
| 1 MiB | 3 / 5 | 1.272,9 KiB / 3.576,9 KiB | 93,7 KiB |

---

## 7. Comparação de Arquiteturas (A, B, C, D, E) e Replay/Seek

### 7.1. Arquiteturas A–E (`--suite arch` & `--suite extra`)

| Arquivo | Arq. | Config | Tamanho Final | Razão | Comp (MiB/s) | Compatível `zstd -d` (byte-a-byte) |
|---|---|---|---|---|---|---|
| `roll_part0001.lsrec` (776.252 B) | **A** | LSREC atual | 776.252 B | 1,00× | — | Original |
| | **B** | Stream contínuo Zstd L1 / L3 | 326.382 / 302.677 B | 2,38× / 2,56× | 53,9 / 23,2 | Sim |
| | **C** | Zstd Seekable 64 KiB L1 / L3 | 327.600 / 317.600 B | 2,37× / 2,44× | 64,5 / 39,6 | Sim (`exit=0`, idêntico) |
| | **D** | Skippable Meta + Zstd 64 KiB L1 / L3 | 328.382 / 318.382 B | 2,36× / 2,44× | 51,8 / 36,0 | Sim (`exit=0`, idêntico) |
| | **E** | Container experimental 64 KiB (`delta1-shuffle`, dir comp.) Zstd L1 / L3 | **227.260 / 222.000 B** | **3,42× / 3,50×** | 52,3 / 40,7 | Reconstrói LSREC idêntico via leitor próprio |
| | **E** | Idem, sem comprimir diretório de blocos (`compress_dir=0`) | 395.006 B | 1,97× | — | Metadados de bloco legíveis sem descompressão |
| `t_r0_c8.lsrec` (964.644 B) | **B / C / D** | Zstd L1 (64 KiB para C/D) | 238.300 / 240.400 / 241.485 B | 4,05× / 4,01× / 3,99× | 74,5 / 80,9 / 72,6 | Sim (`exit=0`, idêntico) |
| | **E** | `delta1-shuffle` + Zstd L1 (64 KiB) | **179.933 B** | **5,36×** | **76,5** | Reconstrói LSREC idêntico |
| `capture-3cce588c` (21.836.404 B) | **B / C / D** | Zstd L1 (64 KiB para C/D) | 9.740.000 / 10.068.000 / 10.322.027 B | 2,24× / 2,17× / 2,12× | 154,6 / 205,1 / 188,8 | Sim (`exit=0`, idêntico) |
| | **E** | `xor-shuffle` + Zstd L1 (64 KiB) | **5.969.273 B** | **3,66×** | **131,9** | Reconstrói LSREC idêntico |

### 7.2. Acesso Aleatório, Abertura e Amplificação (`--suite replay`)

100 seeks aleatórios com janela de 1.000 amostras (`16.000 B` solicitados):

| Dataset | Arq. | Abertura (frio / quente) | RAM Índice | Seek P50 (frio / quente) | Seek P95 (frio / quente) | Amplif. Leitura | Amplif. Descomp. |
|---|---|---|---|---|---|---|---|
| `capture-3cce588c` (21,8 MB) | **A** | 121,1 / 37,5 ms | — | 182,4 / 239,2 µs | 351,7 / 525,1 µs | — | — |
| | **C** | 34,8+99,5 / 0,07+69,8 ms* | 35,3 KiB | 530,4 / 540,6 µs | 963,8 / 1011,5 µs | 4,17× | 9,05× |
| | **D** | 65,8 / 7,1 ms | 36,9 KiB | 483,6 / 500,3 µs | 822,5 / 955,4 µs | 4,15× | 9,01× |
| | **E** | **58,1 / 2,2 ms** | **30,1 KiB** | **234,7 / 199,6 µs** | **645,3 / 427,7 µs** | **1,35×** | **5,00×** |
| `t_r0_c8.lsrec` (965 KB) | **A** | 14,5 / 2,4 ms | — | 109,4 / 105,3 µs | 382,9 / 240,5 µs | — | — |
| | **E** | **2,2 / 0,13 ms** | 1,6 KiB | 362,9 / 376,6 µs | 770,4 / 985,5 µs | **0,96×** | 5,14× |
| `roll_part0001.lsrec` (776 KB) | **A** | 7,6 / 4,3 ms | — | 602,6 / 494,6 µs | 2463,8 / 1458,9 µs | — | — |
| | **E** | **0,20 / 0,15 ms** | **1,3 KiB** | 3532 / 3784 µs | 6102 / 6774 µs | 1,61× | 4,96× |

*\*Em **C**, abrir apenas a Seek Table (2.689 B) leva `0,07 ms` (quente), mas construir o índice de blocos LSREC requer descomprimir todos os frames (`+69,8 ms` quente / `+99,5 ms` frio). Sem a tabela final (arquivo truncado), o scan linear de frames da Arq. C levou `79,4 ms` frio / `19,5 ms` quente.*

- **Cache LRU de chunks (8 chunks) na Arq. E (`--suite extra`):** em pan/zoom localizado sobre 25% do arquivo, os acertos foram **96–97%** em Roll/Triggered (`P50 = 0,09 µs`, `P95 = 0,15–0,24 µs`) e **51%** em Float32 (`P50 = 0,33 µs`, `P95 = 235,4 µs`).
- **Sessão rotacionada completa (`pi4-usb-1h-b/roll.lsrec.manifest.json`, 13 segmentos, 117.013 blocos, 9,35 MB):**
  - Arq. A: abertura `65,4 ms`, seek `P50 = 313 µs`, `P95 = 557 µs`.
  - Arq. E: tamanho total **`2,74 MB` (`3,42×`)**, abertura dos 13 segmentos em **`1,45 ms`** (footer), **RAM total de índice `16,5 KiB`**, seek `P50 = 2,90 ms` (sem cache LRU entre queries).

---

## 8. Benchmark de Streaming, Pipeline e I/O Real (`RecordingQueue`)

Executado com uma única thread trabalhadora em `RecordingQueue` + `fflush` periódico + `fsync` opcional (`--suite streaming`):

| Cenário | Escritor | Bytes em disco | `wchar` / `write_bytes` | CPU (s) | Pico fila | Drops | `max_wr` (µs) | `sync` (ms) |
|---|---|---|---|---|---|---|---|---|
| **Roll 8ch Raw16** (220 blks, ~44 Hz) | Arq. A (`sync`) | 15.088 B | 15.088 / 16.384 | 0,0273 | 1 | 0 | 26,9 | 5 |
| | Arq. E (`Zstd 1`, 64K, `sync`) | 10.434 B | 10.434 / 12.288 | 0,0255 | 1 | 0 | 25,2 | 6 |
| **Triggered 8ch Raw16** (140 blks, ~28 Hz) | Arq. A (`sync`) | 1.125.168 B | 1.125.168 / 1.126.400 | 0,0314 | 1 | 0 | 117,0 | 40 |
| | **Arq. E (`Zstd 1`, 64K, `sync`)** | **157.142 B** | **157.142 / 159.744** | **0,0407** | **1** | **0** | **59,4** | **12** |
| **Stress 8ch Raw16 200 kSa/s** (400 blks burst) | Arq. A (`sync`) | 3.214.528 B | 3.214.528 / 3.215.360 | 0,0309 | 400 | 0 | 582,7 | 1317 |
| | **Arq. E (`Zstd 1`, 64K, `sync`)** | **447.680 B** | **447.680 / 450.560** | **0,0327** | **392** | **0** | **914,7** | **181** |
| **Stress 4ch Float32 200 kSa/s** (400 blks burst) | Arq. A (`sync`) | 6.414.528 B | 6.414.528 / 6.418.432 | 0,0440 | 400 | 0 | 552,8 | 176 |
| | Arq. E (`LZ4 + filt`, 64K, `sync`) | 2.673.239 B | 2.673.239 / 2.674.688 | 0,0541 | 400 | 0 | 826,9 | 73 |

**Ensaio repetido de escrita + `fsync` em 8,77 MB Float32 (`capture-3023af4c`, 3 repetições):**
- **Arq. A** (`8,77 MB` sem compressão + `fsync`): `277,6 ms`, `427,2 ms`, `254,6 ms` (**mediana `277,6 ms`**).
- **Arq. E** (`Zstd 1 + xor-shuffle` → `2,36 MB` + `fsync`): `152,2 ms`, `125,5 ms`, `139,7 ms` (**mediana `139,7 ms` — ~2,0× mais rápido no total, incluindo o tempo de CPU da compressão!**).

A thread única do `RecordingQueue` apresentou folga ampla: em Triggered 8ch (`~220 KB/s`), gastou apenas `40,7 ms` de CPU em `5,0 s` (< 1% de um núcleo) e reduziu o tráfego `write_bytes` em **7,1×**.

*(Nota: o experimento opcional de Btrfs transparente não foi executado porque `btrfs-progs` não está instalado e não havia volume Btrfs experimental autorizado no ambiente.)*

---

## 9. Integridade, Recuperação e Validação Lossless

Todos os casos de integridade foram verificados na suíte GoogleTest [`lsrec_compression_test.cpp`](../../tests/recording/lsrec_compression_test.cpp) (**6/6 testes passando em 71–81 ms**) e sobre capturas interrompidas reais:

- **Fidelidade lossless:** Arquivos B, C, D validados byte a byte contra o original inclusive via CLI oficial `zstd -d`. Arquitetura E reconstruiu byte a byte todos os blocos, CRCs originais (`BlockHeader::block_crc32`), `trailing_adc_words`, flags de gap, `SegmentIdentity` e `CaptureCompletionTrailer` (`LSEND01`).
- **Truncamento e ausência de tabela final / trailer:**
  - Arq. C truncada em 30% do fim (sem Seek Table): leitor faz fallback por scan linear de cabeçalhos Zstd e recupera todos os frames completos anteriores.
  - Arq. E truncada dentro do último chunk (sem footer): recupera todos os chunks completos anteriores (`N - 1`).
- **Corrupção intermediária:** Flip de bytes no chunk 1 (de 4+) tanto em Arq. D quanto em Arq. E: o leitor detecta erro de CRC/frame, resincroniza pelo marcador de skippable frame (`0x184D2A51`) ou `kArchEChunkSync` (`0x4C534348`), descarta apenas o chunk corrompido e recupera integralmente o prefixo (chunk 0) e todos os chunks posteriores (chunks 2..N).
- **Proteção contra entrada malformada (DoS de memória):** Cabeçalho forjado declarando `payload_raw_bytes = 2 GiB` é rejeitado pelo teto `kMaxSafeFrameBytes` (64 MiB) sem alocação nem loop infinito.
- **Capturas interrompidas reais:**
  - `pi4-usb-1h/roll_part0009.lsrec` (`RecordedGaps`, `LSGAP01`, 5.122 blocos): `349.116 B → 99.292 B` em Arq. E, recuperados **5.122/5.122 blocos**.
  - `rec-sim/s_KILL_part0013.lsrec` (`Corrupted` por SIGKILL no 8º bloco, 7 blocos íntegros): `914.556 B → 244.366 B`, recuperados **7/7 blocos íntegros**.
- **Perda máxima por interrupção/corrupção:** limitando chunks a **64 KiB** descomprimidos (e com prazo máximo de fechamento de **500–1000 ms** em aquisições lentas), a perda máxima em uma falha abrupta ou corrupção pontual de um chunk é limitada a **≤ 64 KiB** (ou ≤ 0,5–1,0 s de dados em Roll), preservando integralmente todos os chunks anteriores já flushed.

---

## 10. Respostas às Questões Arquiteturais

1. **Qual codec oferece a melhor relação entre custo e economia no Raspberry Pi?**
   **Zstandard nível 1** (`zstd 1`). Entrega `3,30–5,44×` em Raw16 (com `delta1-shuffle`) e `3,49–3,68×` em Float32 (com `shuffle`/`xor-shuffle`) a `126–318 MiB/s` de compressão e `1,0–3,6 GiB/s` de descompressão no Cortex-A72, usando apenas `~297 KiB` de `CCtx` e `~94 KiB` de `DCtx`. `LZ4` é uma boa segunda opção somente se o alvo exigir > 400 MiB/s de compressão (ex.: Float32 com `xor-shuffle` a 482 MiB/s), mas em Raw16 entrega metade da economia do Zstd (`1,60–2,92×`).
2. **Qual granularidade de frames é mais adequada?**
   **64 KiB descomprimidos** (com prazo máximo de fechamento de **500 ms a 1000 ms** em aquisições lentas como Roll/Scan). Um frame por bloco destrói a compressão em Roll (`0,50×`, expandindo 2×); 64 KiB captura > 95% do ganho máximo de compressão (`3,42×` vs `3,52×` em 1 MiB) mantendo seek fino e perda máxima por falha ≤ 64 KiB.
3. **Vale aplicar filtros reversíveis antes da compressão?**
   **Sim, fortemente.** Em Raw16, `delta1-shuffle` eleva `t_r0_c8` de `4,20×` para `5,44×` e acelera o Zstd de `93,5` para `127,0 MiB/s`. Em Float32, `byte_shuffle` / `xor-shuffle` eleva `capture-3cce588c` de `2,16×` para `3,49–3,68×` (e `317,7 MiB/s` com `byte_shuffle`). `bitshuffle` escalar não compensa o custo 6× maior na descompressão.
4. **Vale empacotar as amostras de 12 bits?**
   **Não como filtro geral antes de Zstd.** O `pack12` reduz sinais estruturados reais (`3,30× → 2,93×` em Roll; `4,20× → 3,88×` em Triggered) porque destrói o alinhamento de bytes. Só é útil como fallback específico para dados de ruído branco uniforme de 12 bits (`1,17× → 1,33×`).
5. **Os skippable frames são úteis para os metadados do LibreScope?**
   **Sim, quando a compatibilidade direta com `zstd -d` CLI for prioridade** (Arquitetura D). Eles permitem armazenar UUID, índices de chunk, timestamps e checkpoints sem impedir a reconstrução byte a byte pelo decodificador padrão, desde que os metadados tenham CRC32 próprio e não sejam a única fonte de metadados essenciais.
6. **O Zstd Seekable Format é suficiente para nossas necessidades?**
   **Não isoladamente.** Ele resolve o seek por offset de bytes descomprimidos, mas não indexa `seq_id`, amostras por canal, timestamps nem lacunas sem descomprimir todo o arquivo para montar o segundo nível de índice (`+70–100 ms` em 21,8 MB), e sua tabela final única é perdida em crash sem fallback de scan.
7. **Precisamos de um container LSREC com compressão nativa?**
   **Não imediatamente para produção, mas a Arquitetura E é tecnicamente superior se o objetivo for gravação comprimida em streaming com seek e Roll eficientes.** Enquanto a Arquitetura D atinge apenas `2,36×` em Roll (porque os cabeçalhos de 36 bytes continuam dispersos no stream), a Arquitetura E atinge **`3,42×` em Roll** (comprimindo o diretório de blocos por chunk) e **`5,36×` em Triggered** com `read_amp = 0,96–1,35×` no replay e abertura em `< 2,5 ms`. Se a prioridade for apenas reduzir disco pós-sessão ou arquivar, comprimir segmentos fechados com Zstd Seekable / Arq. D preserva 100% da simplicidade atual do `CaptureWriter`.
8. **Quanto de dados podemos perder em uma interrupção ou corrupção?**
   Com chunks independentes de **64 KiB** e prazo de fechamento de **500–1000 ms** alinhado ao `flush_interval` da `RecordingQueue`, uma interrupção abrupta (`SIGKILL`/queda de energia) perde apenas os dados pendentes do chunk aberto (**≤ 64 KiB** ou **≤ 1 s** em Roll), e a corrupção de um chunk intermediário perde apenas esse único chunk, mantendo prefixo e sufixo recuperáveis.
9. **A redução de I/O justifica a complexidade adicional?**
   **Para sessões longas e cenários com `fsync` em mídia USB/SD lenta, sim.** Em 8,77 MB Float32, comprimir + gravar + `fsync` na Arq. E foi **~2× mais rápido** (`139,7 ms` vs `277,6 ms` na Arq. A), e no burst de 8ch Raw16 reduziu o `fsync` de `1317 ms` para `181 ms` (7,3× menos stall!), mitigando exatamente o gargalo que causava overflow da fila em rotações anteriores no Pi 4. Para gravações curtas ou em baixa taxa (Roll 8ch = `3 KB/s`), a economia de I/O em tempo real é irrelevante (`~15 MB/h` → `~4,5 MB/h`); a compressão pós-rotação já resolve o espaço em disco sem tocar o gravador em tempo real.
10. **Uma thread de gravação é suficiente?**
    **Sim.** A thread única atual da `RecordingQueue` suporta facilmente serialização + CRC + `delta1-shuffle`/`xor-shuffle` + `Zstd L1` + I/O a mais de `125 MiB/s` (muito acima dos `~0,22 MiB/s` físicos do Hantek USB Triggered e `~3,2 MiB/s` do simulador 4ch Float32).
11. **Quais configurações são apropriadas para o Pi 3B+?**
    Considerando a RAM limitada de **1 GB** e o Cortex-A53 do Pi 3B+ (não testado fisicamente nesta rodada):
    - **Codec/Nível:** `Zstd L1` (ou `-1` se CPU apertar em Float32 200 kSa/s) com **1 thread**; evitar níveis ≥ 3 e chunks ≥ 256 KiB para não elevar `CCtx` acima de 1 MiB.
    - **Chunk:** **64 KiB** (`CCtx ≈ 297 KiB`, `DCtx ≈ 94 KiB`), prazo de fechamento **500 ms**, fila limitada (`RecordingQueue` ≤ 512–1024 slots) e cache LRU de replay ≤ **16 MiB**.
    - **Filtros:** `delta1-shuffle` (Raw16) e `byte_shuffle` / `xor-shuffle` (Float32); evitar `bitshuffle` escalar.

---

## 11. Recomendação Arquitetural

1. **Curto prazo (menor risco, zero mudança no LSREC de produção):** Manter o `CaptureWriter` atual para gravação em tempo real e adicionar compressão assíncrona **pós-rotação de segmento** (ou offline) usando **Arquitetura D** (frames Zstd L1 de 64 KiB com metadados em skippable frames, compatível com `zstd -d`) ou **Arquitetura E** caso se deseje `3,4×` também em sessões Roll de alta contagem de blocos.
2. **Médio prazo (se o produto evoluir para gravação comprimida nativa em Pi 3B+/Pi 4 com mídia lenta):** Adotar o modelo da **Arquitetura E** (chunks independentes de 64 KiB, `Zstd L1`, `delta1-shuffle` para Raw16, `xor-shuffle` para Float32, diretório de blocos comprimido por chunk, fallback automático para raw em chunks incompressíveis, CRC32 preservado por bloco e por chunk, footer opcional com fallback por scan linear e prazo de fechamento de 500–1000 ms).

---

## 12. Comandos Reproduzíveis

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
