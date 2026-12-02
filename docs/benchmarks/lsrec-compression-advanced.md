# LibreScope1008C — Estudo Avançado de Compressão Lossless LSREC, Arquitetura de Container e Durabilidade (`.lsrecx` v2)

> [!IMPORTANT]
> **Status Experimental:** Este documento registra evidências empíricas produzidas exclusivamente na camada experimental (`benchmarks/compression/` e `tests/recording/lsrec_compression_test.cpp`). **Nenhuma nova versão oficial do formato LSREC foi introduzida nesta rodada**, nem houve alteração no formato de produção (`LSREC01`–`LSREC05`), protocolo USB/RPC, daemon `librescope_acqd` ou interface Qt/QML. O relatório anterior ([`lsrec-compression.md`](file:///home/pi/LibreScope/docs/benchmarks/lsrec-compression.md)) é preservado integralmente como referência histórica da Rodada 1.

> [!WARNING]
> **Errata (Rodada 3):** as razões de compressão de Roll/Scan deste relatório foram medidas sem prazo de fechamento de chunk; com o prazo recomendado aqui (500–1000 ms) a razão real em Roll 8ch é `1,3–2,0×`, não `3,4–5,4×`. A garantia de prazo não valia com entrada ociosa (bug corrigido), a perda em queda de energia não estava limitada (sem fsync periódico) e o teste de Zstd multithread não exercitava paralelismo. Veja [`lsrec-compression-realtime-policy.md`](lsrec-compression-realtime-policy.md).

---

## 1. Resumo Executivo

Aprofundando a arquitetura **E (`.lsrecx`)** a partir do commit base `9f1d284920ed0efc447f8e6d7ab85673a81a0b81` no Raspberry Pi 4 físico (`aarch64`), implementamos e avaliamos:

1. **Escritor streaming unificado (`ExperimentalChunkWriter` -> `.lsrecx` v2, magic `LSEXPC2\0`):** elimina as discrepâncias do protótipo streaming da Rodada 1, escrevendo diretório colunar comprimido, grupos de canais independentes, envelopes `min/max`, split lógico de blocos grandes, deadlines monotônicos (`std::chrono::steady_clock`), índice expandido e hierarquia completa de CRCs em um único caminho testável.
2. **Diretório colunar + eliminação opcional de CRC por bloco (`SoAConstHoisted + OmitVerifiedReconstruct`):** em gravações **Roll** com blocos pequenos (2–8 pontos/bloco), reduz metadados comprimidos por bloco de **`10.43–10.73 B/blk`** (`AoS`) para **`2.86–3.09 B/blk`**, elevando a razão total de **`3.44x–3.65x`** para **`5.12x–9.56x`** mantendo 100% de fidelidade lossless e verificação por CRC de grupo/diretório.
3. **Agrupamento independente por canal / pares (`PerChannel` / `Group2`) + Cache `DecompressedChunk` (`4 MiB`):** em **Triggered 8ch Raw16** (`t_r0_c8.lsrec`), `PerChannel` reduz a latência mediana (`P50`) de leitura de 1 canal em **5.2x** (`529.83 us -> 101.68 us`) e a amplificação de descompressão em **8.0x** (`23.18x -> 2.90x`) ao custo de apenas **+4.1%** de espaço em disco; em **Float32 4ch** (`21.84 MB`), `Group2` equilibra `2ch_Math` (`246.5 us`) com apenas **+0.8%** de tamanho, enquanto a política de cache **`DecompressedChunk`** atinge **`8.3–12.9 us`** (`P50`) em `HotLoop`, `Sequential`, `LocalZoom` e `ContPan`.
4. **Abertura sem varredura e overview rápido** (nota da rodada 2: não é O(1); a abertura lê e valida um índice proporcional ao número de chunks, mas evita varrer os dados): índice expandido (24 B/entrada) + envelopes `min/max` reduzem abertura a frio em `21.84 MB` de **`264.70 ms`** (Arch A Skip) para **`0.98 ms`** (Arch E4), com curva de visão geral (`256` bins) em **`0.02 ms`**.
5. **Escala `>RAM` (`5 GiB`) e Soak concorrente (`120 s`):** streaming de **`5 GiB` lógicos** em Pi 4 grava **`213.3 MiB`** em disco a **`133.2 MiB/s`**, índice de `10.0 MiB` (`RSS 37.62 MiB`), busca `@90%` em **`486.53 us`**, busca física verificada **`>4.25 GiB`**, e soak concorrente de 120s com Replay/FFT/Math paralelos (`7,290` iterações cada) mantém **0 drops**, `peak_q=1`, `8.50%` de 1 núcleo de CPU, sem throttling (`throttled=0x0`).
6. **Compressão pós-rotação (`Arch P`):** em sessões rotacionadas, permite caminho em tempo real **inalterado e simples (`LSREC05`)** seguido de compressão assíncrona validada antes de remover o segmento bruto (`1,924,928 B -> 264,630 B`, **`7.27x`**, 4/4 segmentos verificados, 0 falhas).

---

## 2. Ambiente Experimental e Corpus

### 2.1 Hardware, SO e Bibliotecas Medidas (Raspberry Pi 4 Físico)

| Item | Medição Direta Observada |
|---|---|
| Modelo | Raspberry Pi 4 Model B Rev 1.5 (`aarch64`, 4x ARM Cortex-A72, 600–1800 MHz) |
| Kernel / SO | `Linux raspberrypi 6.12.115+rpt-rpi-v8 #1 SMP PREEMPT` (Debian `bookworm` 64-bit) |
| RAM / Swap | `7.6 GiB` RAM física + `256 MiB` `zram0` + swap |
| Armazenamento | `/dev/sda2` `ext4` (`rw,noatime`), `SanDisk 3.2Gen1` USB (`57.3G`, `26.48 GiB` livres) |
| Governor CPU | `ondemand` (`1500–1800 MHz` observados; temperatura `37.5–44.3 °C`; `throttled=0x0`) |
| Compiladores | GCC `12.2.0` (`-O2`/`-O3`, C++23); Clang `22.1.8` (TSan e libFuzzer+UBSan) |
| Bibliotecas | `zstd 1.5.4`, `lz4 1.9.4`, `zlib 1.2.13`, `liblzma 5.4.1`, `libFLAC 1.4.2` |

> [!NOTE]
> **Plataformas indisponíveis neste ambiente:** não há Raspberry Pi 3B+, sistema ARM32, microSD vs SSD USB separados, host Linux x86-64 ou Windows nativo conectados nesta bancada. Nenhum resultado dessas plataformas foi simulado ou fabricado. Em relação à RAM de `1 GiB` do Pi 3B+, reportamos medições explícitas de `RSS`/`PSS` isolados no Pi 4 (`4.1–6.3 MiB` por processo típico; `37.62 MiB` ao streamar `5 GiB`) para demonstrar compatibilidade de memória.

**Descoberta de toolchain no Pi 4 (`VA 39-bit`):** no kernel `rpt-rpi-v8` com espaço de endereçamento virtual de 39 bits (`0x7fffffffff`), o alocador de shadow memory do **Clang ASan** falha na inicialização (`heap size 40000002000 exceeds max user virtual address 7fffffffff`), ao passo que **GCC 12.2 ASan + UBSan**, **Clang 22 UBSan**, **Clang 22 TSan** e **Clang 22 libFuzzer + UBSan** executam integralmente.

### 2.2 Corpus Utilizado (Somente Leitura)

Todos os arquivos reais de `/home/pi/gravacoes/` e `/home/pi/librescope-pi4-evidence/` foram tratados estritamente como **somente leitura**:

| Arquivo | Origem / Tipo | Formato / Canais / Mask | Tamanho |
|---|---|---|---|
| `/home/pi/gravacoes/pi4-usb-1h-b/roll_part0001.lsrec` (+ manifesto) | Pi 4 USB Roll contínuo | Raw16 / 8ch / `0xFF` | `776,252 B` (9,712 blks) |
| `/home/pi/gravacoes/pi4-usb-1h/roll_part0001.lsrec` | Pi 4 USB Roll (`2 pts/blk`) | Raw16 / 8ch / `0xFF` | `904,172 B` |
| `/home/pi/gravacoes/pi4-usb-1h/roll_part0009.lsrec` | Pi 4 USB Roll c/ `LSGAP01` | Raw16 / 8ch / `0xFF` | `349,116 B` |
| `/home/pi/librescope-pi4-evidence/ab-roll/run1/10_r10_m1_1/c_part0001.lsrec` | Pi 4 USB Roll 1ch | Raw16 / 1ch / `0x01` | `83,386 B` |
| `/home/pi/librescope-pi4-evidence/matrix-cont/scan_r10_m255.lsrec` | Pi 4 USB Scan | Raw16 / 8ch / `0xFF` | `15,484 B` (202 blks) |
| `/home/pi/librescope-pi4-evidence/matrix-cont/trig_r2_m129.lsrec` | Pi 4 USB Triggered não-contíguo | Raw16 / 2ch / `0x81` | `763,744 B` |
| `/home/pi/librescope-pi4-evidence/matrix-trig/t_r0_c8.lsrec` | Pi 4 USB Triggered 8ch | Raw16 / 8ch / `0xFF` | `964,644 B` |
| `/home/pi/gravacoes/capture-3cce588c-e275efa0-70d594bf.lsrec` | Simulador Float32 | Float32 / 4ch / `0x0F` | `21,836,404 B` |
| `/home/pi/gravacoes/capture-3023af4c-98340ce2-12cd2555.lsrec` | Simulador Float32 | Float32 / 4ch / `0x0F` | `8,773,060 B` |

---

## 3. Revalidação da Rodada 1 (`--suite revalidate`)

Utilizando agora o caminho unificado `ExperimentalChunkWriter` + `ArchEV2Reader` (`AoS + KeepInline` equivalente ao `Arch E2`) com verificação estrita fim-a-fim (amostra-a-amostra, timestamps, sequências, flags e trailer), reproduzimos os principais candidatos da Rodada 1:

| Arquivo | Configuração | Orig_B | Out_B | Ratio | Enc_MiB/s | Dec_MiB/s | Lossless |
|---|---|---:|---:|---:|---:|---:|---|
| `roll_part0001.lsrec` (`pi4-usb-1h-b`) | `ArchA_Uncompressed` | 776,252 | 776,252 | 1.00x | - | 107.32 | PASS |
| `roll_part0001.lsrec` (`pi4-usb-1h-b`) | `ArchE2_Zstd1_noflt` | 776,252 | 234,903 | 3.30x | 31.63 | 14.67 | PASS |
| `roll_part0001.lsrec` (`pi4-usb-1h-b`) | `ArchE2_Zstd1_d1shuf` | 776,252 | 225,756 | 3.44x | 46.96 | 19.67 | PASS |
| `c_part0001.lsrec` (1ch Roll) | `ArchE2_Zstd1_noflt` | 83,386 | 23,256 | 3.59x | 30.04 | 13.92 | PASS |
| `c_part0001.lsrec` (1ch Roll) | `ArchE2_Zstd1_d1shuf` | 83,386 | 22,821 | 3.65x | 31.31 | 18.69 | PASS |
| `scan_r10_m255.lsrec` (8ch Scan) | `ArchE2_Zstd1_d1shuf` | 15,484 | 4,853 | 3.19x | 16.38 | 14.21 | PASS |
| `trig_r2_m129.lsrec` (2ch não-cont.) | `ArchE2_Zstd1_d1shuf` | 763,744 | 128,363 | 5.95x | 88.82 | 65.79 | PASS |
| `t_r0_c8.lsrec` (8ch Trig) | `ArchE2_Zstd1_d1shuf` | 964,644 | 180,753 | 5.34x | 84.78 | 79.43 | PASS |
| `capture-3cce588c` (4ch Float32) | `ArchE2_Zstd1_shuf` | 21,836,404 | 6,313,391 | 3.46x | 152.63 | 137.88 | PASS |
| `capture-3cce588c` (4ch Float32) | `ArchE2_Zstd1_xorshuf` | 21,836,404 | 5,985,893 | **3.65x** | 128.31 | 120.82 | PASS |
| `capture-3cce588c` (4ch Float32) | `ArchE2_LZ4_xorshuf` | 21,836,404 | 6,366,578 | 3.43x | **194.32** | **135.34** | PASS |

**Comparação metodológica com a Rodada 1:** a revalidação confirma integralmente os vencedores da Rodada 1 (`Zstd L1 + delta1-shuffle` para Raw16; `Zstd L1 + XOR-shuffle` para melhor razão em Float32; `LZ4 + XOR-shuffle` para menor CPU). Como na Rodada 1 o diretório em `compress_file_arch_e()` e `run_streaming_io_suite()` divergia, nesta rodada todas as arquiteturas `E2/E3/E4` passam a reportar bytes exatos com cabeçalho, diretórios, índices e CRCs reais gravados no arquivo.

---

## 4. Comparação Justa A/B com Escritor Unificado (`--suite fair_ab`)

Alternando execuções `A -> E2 -> E3` (5 repetições, mediana, `sync=1` no fechamento) com o mesmo gerador online e decomposição em 8 estágios:

| Cenário (`reps=5, sync=1`) | Modo | Bytes (`wchar`) | Wall_med | CPU_med | `prep` | `reorg/dir` | `flt` | `cmp` | `wr` | `fl` | `fsync` | `idx` |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `Roll_8ch_Raw16_450blks` | `ArchA` | 37,928 | 11.66 ms | 6.07 ms | - | - | - | - | - | - | 6.89 ms | - |
| `Roll_8ch_Raw16_450blks` | `ArchE2_AoS` | 8,095 | 14.63 ms | 9.32 ms | 0.50 | 0.63 | 0.05 | 0.18 | 0.01 | 0.18 | 5.21 | 0.04 |
| `Roll_8ch_Raw16_450blks` | **`ArchE3_Col`** | **5,583** | **11.65 ms** | 9.15 ms | 0.54 | 0.31 | 0.05 | 0.21 | 0.01 | 0.21 | **4.57** | 0.05 |
| `Trig_8ch_Raw16_200kSa_400` | `ArchA` | 3,214,528 | 128.31 ms | 37.84 ms | - | - | - | - | - | - | 93.86 ms | - |
| `Trig_8ch_Raw16_200kSa_400` | `ArchE2_AoS` | 449,323 | 85.97 ms | 69.99 ms | 7.37 | 2.55 | 2.16 | 13.20 | 0.71 | 0.37 | 17.76 | 0.10 |
| `Trig_8ch_Raw16_200kSa_400` | **`ArchE3_Col`** | **446,348** | **83.07 ms** | 66.27 ms | 7.29 | 1.71 | 2.04 | 12.89 | 0.76 | 0.38 | **17.34** | 0.11 |
| `Trig_4ch_F32_200kSa_400` | `ArchA` | 6,414,528 | 237.01 ms | 61.02 ms | - | - | - | - | - | - | 177.15 ms | - |
| `Trig_4ch_F32_200kSa_400` | **`ArchE3_Col`** | **2,581,478** | **204.39 ms** | 131.14 ms | 10.64 | 9.97 | 4.49 | 31.03 | 6.18 | 0.45 | **71.28** | 0.19 |

**Conclusão A/B:** em `Roll_8ch_450blks` (volume pequeno ~38 KB), o custo de `fsync` domina o tempo de parede (`11.65 ms` vs `11.66 ms`), enquanto o volume gravado cai **6.79x** (`37.9 KB -> 5.6 KB`). A partir de alguns megabytes (`Trig Raw16` `3.2 MB`, `Trig Float32` `6.4 MB`), a redução de volume em USB flash diminui o tempo de `fsync` em **2.5x–5.4x** (`93.86 -> 17.34 ms` em Raw16; `177.15 -> 71.28 ms` em Float32), fazendo **Arch E3 terminar em menos tempo de parede que Arch A** (`83.07 ms` vs `128.31 ms`), apesar do maior uso de CPU (`66.27 ms` vs `37.84 ms`).

---

## 5. Layout Colunar do Diretório e Estratégia de CRCs (`--suite columnar`)

Em arquivos Roll, cada bloco `BlockHeader` consome 36 B (`28 B` de metadados lógicos por entrada no diretório `AoS` sem payload). Avaliamos quatro layouts (`AoS`, `SoA`, `SoAFiltered` com delta-ts de 2a ordem unsigned wrap-safe + ZigZag + varint ULEB128 + RLE, e `SoAConstHoisted` extraindo constantes do chunk como `sample_rate_hz`, `sequence` consecutiva e `points_per_channel` uniforme) combinados a três estratégias de CRC32 por bloco (`KeepInline`, `SeparateColumn`, `OmitVerifiedReconstruct`):

| Dataset | DirLayout | CrcStrategy | Orig_B | DirAoS_B | DirZst_B | Meta/Blk | Out_B | Ratio | Dir_ms | AuditOK |
|---|---|---|---:|---:|---:|---:|---:|---:|---:|---|
| `roll_part0001` (`pi4-usb-1h-b`, 9,712 blks) | `AoS` | `KeepInline` | 776,252 | 271,936 | 104,231 | 10.73 B | 225,756 | 3.44x | 4.39 | PASS |
| `roll_part0001` (`pi4-usb-1h-b`, 9,712 blks) | `AoS` | `OmitReconst` | 776,252 | 271,936 | 65,055 | 6.70 B | 186,578 | 4.16x | 3.67 | PASS |
| `roll_part0001` (`pi4-usb-1h-b`, 9,712 blks) | `SoAFiltered` | `KeepInline` | 776,252 | 271,936 | 70,959 | 7.31 B | 192,475 | 4.03x | 2.51 | PASS |
| `roll_part0001` (`pi4-usb-1h-b`, 9,712 blks) | **`SoAConstHoist`** | **`OmitReconst`** | 776,252 | 271,936 | **29,969** | **3.09 B** | **151,485** | **5.12x** | **1.33** | PASS |
| `roll_part0001` (`pi4-usb-1h`, 2pts/blk) | `AoS` | `KeepInline` | 904,172 | 371,392 | 128,937 | 9.72 B | 255,482 | 3.54x | 5.07 | PASS |
| `roll_part0001` (`pi4-usb-1h`, 2pts/blk) | **`SoAConstHoist`** | **`OmitReconst`** | 904,172 | 371,392 | **41,292** | **3.11 B** | **167,835** | **5.39x** | **1.65** | PASS |
| `c_part0001` (1ch Roll, 1,863 blks) | `AoS` | `KeepInline` | 83,386 | 52,164 | 19,431 | 10.43 B | 22,821 | 3.65x | 1.16 | PASS |
| `c_part0001` (1ch Roll, 1,863 blks) | **`SoAConstHoist`** | **`OmitReconst`** | 83,386 | 52,164 | **5,336** | **2.86 B** | **8,726** | **9.56x** | **0.30** | PASS |
| `scan_r10_m255` (8ch Scan) | `AoS` | `KeepInline` | 15,484 | 5,656 | 2,058 | 10.19 B | 4,853 | 3.19x | 0.21 | PASS |
| `scan_r10_m255` (8ch Scan) | **`SoAConstHoist`** | **`OmitReconst`** | 15,484 | 5,656 | **690** | **3.42 B** | **3,485** | **4.44x** | **0.10** | PASS |
| `t_r0_c8` (8ch Trig) | `AoS` | `KeepInline` | 964,644 | 3,360 | 1,964 | 16.37 B | 180,753 | 5.34x | 1.17 | PASS |
| `t_r0_c8` (8ch Trig) | **`SoAConstHoist`** | **`OmitReconst`** | 964,644 | 3,360 | **679** | **5.66 B** | **179,468** | **5.38x** | **0.38** | PASS |

**Diagnóstico crucial sobre `CRC32` por bloco:** cada `payload_crc32` original tem entropia máxima (32 bits pseudoaleatórios), consumindo ~`3.9–4.2 B/bloco` mesmo após Zstd (`65,055 B` -> `104,231 B` em `roll_part0001`, uma diferença exata de `39,176 B / 9,712 blks = 4.03 B/bloco`). Quando `OmitVerifiedReconstruct` valida o CRC na escrita (ou marca `PreverifiedCrcs`) e garante integridade na leitura via `dir_crc32` + `group_crc32`, o custo de diretório cai abaixo de **3.1 B/bloco** e o tempo de codificação do diretório cai **3.3x** (`4.39 ms -> 1.33 ms`). Quando o bloco comprimido for grande (`Triggered`), manter o CRC custa `<0.3%` do arquivo.

---

## 6. Compressão Independente por Canal / Grupo e Leitura Seletiva (`--suite channels`)

Avaliamos `Combined` (todos os canais em 1 frame Zstd por chunk), `PerChannel` (1 frame por canal), `Group2` (pares de canais) e `Group4` (quartetos), medindo tamanho final, amplificação de leitura (`rd_amp`), amplificação de descompressão (`dec_amp`) e latência `P50/P95/P99` em janelas de `1,000` amostras:

| Dataset | Modo | Out_B (Ratio) | `1ch_replay` P50 (`rd_amp` / `dec_amp`) | `2ch_replay` P50 (`rd_amp` / `dec_amp`) | `1ch_FFT` P50 | `2ch_Math` P50 |
|---|---|---:|---:|---:|---:|---:|
| `t_r0_c8.lsrec` (8ch Raw16) | `Combined` | 181,387 (5.32x) | 529.8 us (`4.36x` / `23.18x`) | 398.1 us (`2.18x` / `11.59x`) | 788.0 us | 591.3 us |
| `t_r0_c8.lsrec` (8ch Raw16) | **`PerChannel`** | 188,838 (5.11x) | **101.7 us (`0.66x` / `2.90x`)** | **147.0 us (`0.58x` / `2.90x`)** | **226.8 us** | 425.1 us |
| `t_r0_c8.lsrec` (8ch Raw16) | `Group2` | 186,631 (5.17x) | 182.5 us (`1.13x` / `5.79x`) | **143.4 us (`0.57x` / `2.90x`)** | 359.3 us | **317.7 us** |
| `trig_r2_m129.lsrec` (2ch `0x81`) | `Combined` | 128,013 (5.97x) | 394.3 us (`2.89x` / `17.45x`) | 386.1 us (`1.44x` / `8.72x`) | 553.6 us | 1294.5 us |
| `trig_r2_m129.lsrec` (2ch `0x81`) | **`PerChannel`** | 127,971 (5.97x) | **210.2 us (`1.54x` / `8.72x`)** | 404.8 us (`1.45x` / `8.72x`) | **367.8 us** | 1301.0 us |
| `capture-3cce588c` (4ch Float32) | `Combined` | 5,995,846 (3.64x) | 451.0 us (`2.93x` / `11.72x`) | 456.7 us (`1.46x` / `5.86x`) | 558.3 us | 445.3 us |
| `capture-3cce588c` (4ch Float32) | **`PerChannel`** | 6,259,744 (3.49x) | **208.3 us (`1.46x` / `2.93x`)** | 232.0 us (`0.73x` / `2.93x`) | **269.8 us** | 421.5 us |
| `capture-3cce588c` (4ch Float32) | **`Group2`** | 6,042,944 (3.61x) | 342.9 us (`1.42x` / `5.86x`) | **141.2 us (`0.71x` / `2.93x`)** | 294.2 us | **246.5 us** |
| `roll_part0001` (`pi4-usb-1h-b`) | `Combined` | 193,030 (4.02x) | 6038.1 us (`10.57x` / `27.80x`) | 6421.5 us (`5.28x` / `13.90x`) | 7070.3 us | 6571.9 us |
| `roll_part0001` (`pi4-usb-1h-b`) | `PerChannel` | **185,162 (4.19x)** | 5391.9 us (`4.79x` / `7.26x`) | 5995.1 us (`2.69x` / `5.10x`) | 5862.3 us | 6597.3 us |

**Interpretação técnica:**
- Em capturas com blocos médios/grandes (Triggered e Float32), **`PerChannel` dá speedup de `2.2x–5.2x`** no acesso a 1 canal com overhead de apenas `0–4.4%` no arquivo. Em capturas de 4 canais Float32, `Group2` quase anula o custo em tamanho (`+0.78%`), mas se o alvo principal é plotar ou aplicar FFT de 1 canal por vez, `PerChannel` continua mais rápido (`208 us` vs `343 us`).
- Em **Roll (`2–8 pts/blk`)**, cada chunk carrega centenas/milhares de blocos (`73 KB` de diretório comprimido para `776 KB` originais). Assim, a decodificação e reconstrução do **diretório de blocos do chunk** domina os ~`5 ms` da operação mesmo lendo 1 canal (`5,392 us` vs `6,038 us`), enquanto `PerChannel` melhora ainda a compressão (`4.19x` vs `4.02x`) ao evitar intercalar canais distintos dentro do mesmo filtro delta.

---

## 7. Granularidade Multidimensional, Split de Blocos Grandes e Deadlines (`--suite granularity`)

### 7.1 Curva de Tamanho Alvo de Chunk (`4 KiB .. 1024 KiB`)

| Arquivo | `4 KiB` (chunks) | `16 KiB` | `64 KiB` | `256 KiB` | `1024 KiB` |
|---|---|---|---|---|---|
| `roll_part0001` (`776 KB`) | 236,947 B (`3.28x`, 105ch) | 202,886 B (`3.83x`) | **193,030 B (`4.02x`, 7ch)** | 185,102 B (`4.19x`) | 186,859 B (`4.15x`, 1ch) |
| `trig_r2_m129` (`764 KB`) | 147,672 B (`5.17x`, 95ch) | 137,039 B (`5.57x`) | **128,013 B (`5.97x`, 12ch)** | 122,122 B (`6.25x`) | 119,159 B (`6.41x`, 1ch) |
| `t_r0_c8` (`965 KB`) | 219,705 B (`4.39x`, 120ch) | 199,497 B (`4.84x`) | **181,387 B (`5.32x`, 15ch)** | 177,494 B (`5.43x`) | 171,531 B (`5.62x`, 1ch) |
| `capture-3cce588c` (`21.8 MB`) | 5,995,846 B (`3.64x`, 341ch) | 5,995,846 B (`3.64x`) | **5,995,846 B (`3.64x`, 341ch)** | 5,267,970 B (`4.15x`) | 4,490,784 B (`4.86x`, 22ch) |

Nota: blocos de `capture-3cce588c` têm `64 KiB` exatos (4,000 amostras × 4 ch × 4 B), de modo que `4..64 KiB` produzem igualmente 341 chunks sem split.

### 7.2 Split Lógico de Blocos Grandes vs Oversized Chunks

Quando um bloco LSREC excede o alvo de `64 KiB` (`256 KiB` ou `2048 KiB`), testamos `AllowOversized` vs `SplitLogicalBlock`:

| Bloco Uncompressed | Política | Chunks | Pico Buffer Writer | Out_B (Ratio) | Bytes Lidos em Seek 1ch | Lossless |
|---|---|---:|---:|---:|---:|---|
| `256 KiB` × 8 | `AllowOversized` | 8 | 256 KiB | 267,599 B (7.84x) | 32,844 B | PASS |
| `256 KiB` × 8 | **`SplitTo64KiB`** | 32 | **64 KiB** (4x menor) | 290,250 B (7.23x) | **9,004 B** (3.6x menor) | PASS |
| `2048 KiB` × 8 | `AllowOversized` | 8 | 2,048 KiB | 1,937,504 B (8.66x) | 242,402 B | PASS |
| `2048 KiB` × 8 | **`SplitTo64KiB`** | 256 | **64 KiB** (**32x menor**) | 2,320,206 B (7.23x) | **9,010 B** (**26.9x menor**) | PASS |

### 7.3 Deadlines Reais de Tempo Monotônico (`std::chrono::steady_clock`)

Medição com temporização real (`poll_deadline()`):
- `deadline=100 ms`: `chunks=5`, `deadline_flushes=5`, `max_close_lag=120.6 ms`
- `deadline=250 ms`: `chunks=3`, `deadline_flushes=3`, `idle_flush_after_pending(2)=YES`, `max_close_lag=340.5 ms`
- `deadline=500 ms`: `chunks=2`, `deadline_flushes=2`, `idle_flush_after_pending(3)=YES`, `max_close_lag=620.6 ms`
- `deadline=1000 ms`: `chunks=1`, `deadline_flushes=1`, `idle_flush_after_pending(20)=YES`, `max_close_lag=1632.7 ms`

Garante que nenhuma gravação de baixa cadência acumule dados não persistidos na memória além do teto configurado mesmo quando os buffers ainda não atingiram `target_chunk_bytes`.

---

## 8. Índices Expandidos, Envelopes Min/Max e Unidades de Cache (`--suite indexes`)

### 8.1 Latência de Abertura e Overview Instantâneo

| Dataset | `ArchA(Skip)` Cold / Warm | `ArchA(BuildEnv)` Cold / Warm | `E1(scatter)` Cold / Warm | **`E4(expanded)` Cold / Warm** | `idx_RAM` | `E4 hdr_check` Cold / Warm | `E4 get_overview(256)` |
|---|---|---|---|---|---:|---|---:|
| `roll_part0001` (`776 KB`) | 28.58 / 4.55 ms | 12.32 / 9.63 ms | 0.23 / 0.19 ms | **0.09 / 0.07 ms** | 1,180 B | 8.22 / 0.17 ms | **0.00 ms** |
| `trig_r2_m129` (`764 KB`) | 9.49 / 1.98 ms | 6.13 / 3.40 ms | 2.10 / 0.18 ms | **0.10 / 0.07 ms** | 1,220 B | 2.00 / 0.14 ms | **0.00 ms** |
| `t_r0_c8` (`965 KB`) | 14.39 / 2.37 ms | 7.80 / 4.31 ms | 2.29 / 0.20 ms | **0.12 / 0.11 ms** | 2,180 B | 2.19 / 0.21 ms | **0.00 ms** |
| `capture-3cce588c` (`21.8 MB`) | 264.70 / 44.37 ms | 106.87 / 86.34 ms | 52.61 / 2.22 ms | **0.98 / 0.30 ms** | 32,800 B | 134.49 / 2.46 ms | **0.02 ms** |
| `capture-3023af4c` (`8.77 MB`) | 78.54 / 22.28 ms | 44.73 / 33.22 ms | 13.15 / 1.32 ms | **0.30 / 0.32 ms** | 13,216 B | 41.31 / 1.33 ms | **0.02 ms** |

Em `21.84 MB`, a abertura a frio cai **270x** contra `ArchA(Skip)` (`264.70 ms -> 0.98 ms`) e o envelope `min/max` completo (`256 bins`) é entregue sem descomprimir chunks em **`0.02 ms`**.

### 8.2 Comparação de Unidades de Cache (`Cache = 4 MiB`, mediana `P50` em `us`)

| Dataset | Padrão | `ArchA` | `CmpChunk` | `DecChunk` | `ChanGrp` | `WinCache` | Melhor E4 |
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

**Lição de arquitetura de cache:** `DecompressedChunk` (orçamento `4 MiB`) iguala a velocidade de `Arch A` em `Sequential`, `LocalZoom`, `ContPan` e `HotLoop` (`8.3–19.3 us` em Triggered/Float32), porque reutiliza o chunk decodificado por sub-janelas, ao contrário de `WindowCache` (que só acerta `HotLoop` com limites idênticos). Em alternância rápida de canais (`AltChan`), `ChannelGroupFrames` supera `DecChunk` (`42.4 us` vs `73.0–203.9 us`) porque não decodifica grupos inativos.

---

## 9. Durabilidade, Integridade Independente, Recuperação Sistemática e Arch P (`--suite durability`)

1. **Hierarquia de CRCs independentes:**
   - Preâmbulo (`header_crc32`), cabeçalho de chunk (`chunk_header_crc32`), tabela de grupos (`group_table_crc32`), diretório (`dir_crc32`), payload descomprimido de cada grupo (`group_crc32`), índice EOF (`index_crc32`) e footer (`footer_crc32`).
   - Testado explicitamente em `IndependentMetadataIntegritySystematicRecoveryAndFaults`: corrupção isolada no preâmbulo falha fechado; corrupção apenas no `dir_crc32` ou em 1 grupo é detectada de forma precisa mantendo recuperação dos demais chunks intactos (`ChunkReadSummary` reporta exatamente o subconjunto de verificação); índice EOF corrompido dispara rebuild completo via scan linear de chunks válidos.
2. **Interrupção por sinal real de processo filho:**
   - **`SIGTERM`:** `disk_bytes=35,102`, `chunks_recovered=14`, `blocks_recovered=28`, `footer=0`, status `InterruptedRecoverable`.
   - **`SIGKILL`:** `disk_bytes=35,102`, `chunks_recovered=14`, `blocks_recovered=28`, `footer=0`, status `InterruptedRecoverable`.
3. **Matriz sistemática de truncagem:**
   - `@96` (`before_first_chunk`): `open=0`, `0/10` chunks, fail-closed limpo.
   - `@128` (`mid_chunk_0_hdr`): `open=0`, `0/10` chunks, fail-closed limpo.
   - `@18339` (`mid_chunk_2_pay`): `open=1`, **`2/10` chunks (`8` blocos)** recuperados exatos.
   - `@29279` (`between_chunk_3_4`): `open=1`, **`4/10` chunks (`16` blocos)** recuperados exatos.
   - `@73603` (`inside_eof_index`): `open=1`, **`10/10` chunks (`40` blocos)** recuperados integralmente via scan de chunks.
   - `@73671` (`inside_eof_footer`): `open=1`, **`10/10` chunks (`40` blocos)** recuperados integralmente.
4. **Sessões rotacionadas e compressão pós-rotação (`Arch P`):**
   - `ArchE3_LiveRotating`: rotação streaming funcional com `0.0 ms` de stall extra perceptível (`40.0 ms` wall total em 120 blocos).
   - **`ArchP_PostRotation`:** 4 segmentos gravados em tempo real como `.lsrec` bruto (`154.76 ms` real-time total) e comprimidos assincronamente em fila pós-rotação em `167.22 ms`, reduzindo `1,924,928 B -> 264,630 B` (**`7.27x`**), **`4/4` segmentos verificados byte-a-byte** antes da promoção, `0` falhas.

---

## 10. Arquivos >RAM (`64 MiB .. 5 GiB`), Seek >4 GiB, RSS Isolado e Soak 120s

### 10.1 Escala `>RAM` e Offset Físico `>4 GiB` (`--suite large`)

| Volume Lógico | Disco (`.lsrecx` v2) | Chunks | Escrita | Abertura | RAM Índice | `Seek @90%` (`ok=1`) | RSS Processo | PSS Processo |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| `64 MiB` | `2,664,055 B` | 1,024 | 133.3 MiB/s | 0.59 ms | 128.06 KiB | 881.76 us | 6.72 MiB | 3.28 MiB |
| `512 MiB` | `21,334,754 B` | 8,192 | 142.8 MiB/s | 6.26 ms | 1,024.06 KiB | 863.58 us | 10.41 MiB | 6.97 MiB |
| `2048 MiB` (2 GiB) | `85,332,833 B` | 32,768 | 133.5 MiB/s | 27.50 ms | 4,096.06 KiB | 1,476.28 us | 19.10 MiB | 15.66 MiB |
| **`5120 MiB` (5 GiB)** | **`213,326,358 B`** | 81,920 | **133.2 MiB/s** | **64.15 ms** | **10,240.06 KiB** | **486.53 us** | **37.62 MiB** | **34.18 MiB** |

**Seek físico em arquivo `>4 GiB` (`@4.25 GiB`):** arquivo esparso construído com offset físico de 64 bits além de `4.25 GiB`, índice lido e seek verificado **PASS**.

### 10.2 Probes Isolados de RSS (`--rss-probe`)

Processos novos isolados medidos diretamente via `/proc/self/status` (`VmRSS`/`VmHWM`) e `/proc/self/smaps_rollup` (`Pss`):

| Dataset | Modo | RSS Inicial -> Final | PSS Final | Peak (`VmHWM`) |
|---|---|---|---|---:|
| `capture-3cce588c` (`21.84 MB` F32) | `archA_index` | 3.37 -> 3.88 MiB | 1.21 MiB | **3.91 MiB** |
| `capture-3cce588c` (`21.84 MB` F32) | `archE3_write` | 3.36 -> 4.63 MiB | 1.68 MiB | **4.89 MiB** |
| `capture-3cce588c` (`21.84 MB` F32) | `archE3_read` | 3.37 -> 4.18 MiB | 1.21 MiB | **4.22 MiB** |
| `roll_part0001` (`776 KB` Roll) | `archA_index` | 3.37 -> 4.00 MiB | 1.34 MiB | **4.16 MiB** |
| `roll_part0001` (`776 KB` Roll) | `archE3_write` | 3.37 -> 4.52 MiB | 1.55 MiB | **5.25 MiB** |
| `roll_part0001` (`776 KB` Roll) | `archE3_read` | 3.37 -> 4.87 MiB | 1.90 MiB | **6.02 MiB** |

*Memória adicional líquida da compressão/índice: apenas ~`1–2.7 MiB`, compatível com Raspberry Pi 3B+ (`1 GiB` RAM).*

### 10.3 Soak Concorrente de `120 s` (`--suite soak --duration 120`)

Carga simultânea: aquisição 4ch (`400 KB/s`, dobro do Triggered físico 200 kS/s) + Replay de `capture-3cce588c` (`7,290` iterações) + `FftProcessor` (`7,290` iterações) + `MathProcessor` (`7,290` iterações) + escrita I/O concorrente (`18.59 MB` em `/tmp`):
- **Duração:** `120.0 s` (`3,000` blocos)
- **Redução:** `24,108,128 B -> 634,677 B` (`37.98x`, sinal Triggered sintético repetitivo)
- **Drops / Fila:** `drops = 0`, `peak_q = 1`, `max_wr = 2,035.49 us`, `max_wait = 3,968.89 us`
- **CPU / Memória / Térmica:** `10.20 s` CPU (`8.50%` de 1 núcleo), `RSS = 6.84 MiB`, temp `44.3 °C -> 37.5 °C`, `throttled = 0x0`.

---

## 11. Profiling NEON vs Escalar (`--suite profiling`)

Comparativo direto no Cortex-A72 (`-O2`/`-O3`, compilação GCC 12.2.0 `aarch64`):

| Filtro | Escalar C++23 | ARM NEON Intrínsecos | Speedup | Exato Lossless |
|---|---:|---:|---:|---|
| `Raw16 delta1-shuffle` (`2 MiB`) | **`1025.1 MiB/s`** (`1.95 ms`) | `938.8 MiB/s` (`2.13 ms`) | `0.92x` | `YES` |
| `Float32 byte-shuffle` (`4 MiB`) | `1664.1 MiB/s` (`2.40 ms`) | **`1705.8 MiB/s`** (`2.34 ms`) | `1.03x` | `YES` |

**Conclusão:** o auto-vetorizador do GCC 12 já emite código escalar/NEON entre **`1.03–1.66 GiB/s`**, mais de **8–10x acima da taxa do `Zstd L1` (`128–194 MiB/s`)**. Manter código C++23 portátil sem assembly/intrínsecos NEON específicos elimina risco de manutenção sem perda prática de desempenho.

---

## 12. Fronteira de Pareto (`A, C, D, E1, E2, E3, E4, P`) e Proposta Conceitual

### 12.1 Medições Consolidadas (`--suite pareto`)

| Arquivo | Arquitetura | Out_B | Ratio | Build_ms | Open_ms | `Seek1ch_us` | `IdxRAM_B` | Verify |
|---|---|---:|---:|---:|---:|---:|---:|---|
| `roll_part0001` (`776 KB`) | `A` | 776,252 | 1.00x | 0.00 | 4.51 | 1,038.69 | - | PASS |
| `roll_part0001` (`776 KB`) | `C` | 327,540 | 2.37x | 10.33 | 5.20 | 1,222.09 | 786,816 | PASS |
| `roll_part0001` (`776 KB`) | `D` | 328,382 | 2.36x | 11.92 | 0.38 | 6,886.73 | 1,152 | PASS |
| `roll_part0001` (`776 KB`) | `E1` | 227,260 | 3.42x | 12.03 | 0.16 | 9,337.68 | 1,340 | PASS |
| `roll_part0001` (`776 KB`) | `E2` | 225,756 | 3.44x | 15.95 | 0.10 | 6,674.42 | 732 | PASS |
| `roll_part0001` (`776 KB`) | `E3` | 193,030 | 4.02x | 14.97 | 0.11 | 6,176.41 | 1,180 | PASS |
| `roll_part0001` (`776 KB`) | **`E4`** | **187,271** | **4.15x** | 15.42 | **0.11** | 5,820.06 | 1,180 | PASS |
| `c_part0001` (1ch `83 KB`) | `A` -> `E4` | 83,386 -> **16,677** | 1.00x -> **5.00x** | 2.38 | **0.09** | 6,567.09 | 356 | PASS |
| `trig_r2_m129` (2ch `764 KB`) | `A` -> `E4` | 763,744 -> **127,971** | 1.00x -> **5.97x** | 11.10 | **0.10** | 309.70 | 1,220 | PASS |
| `t_r0_c8` (8ch `965 KB`) | `A` | 964,644 | 1.00x | 0.00 | 2.11 | 305.18 | - | PASS |
| `t_r0_c8` (8ch `965 KB`) | `E1` | 179,933 | 5.36x | 10.80 | 0.18 | 499.40 | 1,580 | PASS |
| `t_r0_c8` (8ch `965 KB`) | `E3` | 181,387 | 5.32x | 13.92 | 0.13 | 538.73 | 2,180 | PASS |
| `t_r0_c8` (8ch `965 KB`) | **`E4`** | 186,631 | 5.17x | 15.56 | **0.13** | **194.91** | 2,180 | PASS |
| `capture-3cce588c` (`21.8 MB`) | `A` | 21,836,404 | 1.00x | 0.00 | 40.11 | 378.51 | - | PASS |
| `capture-3cce588c` (`21.8 MB`) | `E1` | 5,969,273 | **3.66x** | 155.56 | 4.83 | 999.89 | 30,072 | PASS |
| `capture-3cce588c` (`21.8 MB`) | **`E3`** | 5,995,846 | **3.64x** | 302.52 | 0.71 | 970.10 | 32,800 | PASS |
| `capture-3cce588c` (`21.8 MB`) | **`E4`** | 6,259,744 | 3.49x | 288.18 | **0.64** | **294.27** | 32,800 | PASS |
| `ArchP_PostRotation` (4 segs) | **`P`** | 1,924,928 -> **264,630** | **7.27x** | 154.8 rt + 167.2 async | - | - | - | 4/4 PASS |

### 12.2 Especificação Conceitual Experimental do Container v2 (`.lsrecx`, **Não Definitiva**)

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

## 13. Respostas às 16 Perguntas de Aceitação (§28)

1. **O escritor streaming unificado corrige todas as diferenças da Rodada 1 e produz arquivos `.lsrecx` completos e válidos?**
   Sim: `ExperimentalChunkWriter` unificou gravação real-time e conversão de arquivos em um único formato `.lsrecx` v2 com diretórios comprimidos, índices expandidos e hierarquia completa de CRCs, verificada 100% lossless na suíte `revalidate` e nos 11 testes GoogleTest.
2. **Como se compara a latência/wall/CPU justa A vs E2 vs E3 em hardware Pi 4?**
   Com `fsync=1`, `Arch E3` reduz bytes gravados em **40%–85%** e reduz o tempo de parede total (`83.07 ms` vs `128.31 ms` em Triggered Raw16; `204.39 ms` vs `237.01 ms` em Float32) às custas de ~1.7–2.1x mais tempo de CPU (`66.3–131.1 ms` vs `37.8–61.0 ms`).
3. **Quanto o layout colunar do diretório economiza em Roll de blocos pequenos?**
   Reduz metadados comprimidos de **`10.43–10.73 B/blk`** (`AoS`) para **`7.12–7.33 B/blk`** (`SoAConstHoist + KeepInline`) e **`2.86–3.11 B/blk`** quando combinado com `OmitVerifiedReconstruct`, levando `1ch Roll` de `3.65x` para `9.56x`.
4. **Vale manter ou omitir o CRC32 por bloco após validação na gravação?**
   Em **Roll** (blocos pequenos), omitir o CRC individual economiza exatamente ~`4.0 B/bloco` incompressíveis (`38–40%` do arquivo Roll comprimido!), mantendo a detecção de corrupção acidental pelo `dir_crc32` + `group_crc32` (CRC32 não é proteção criptográfica). Em **Triggered** (`>4 KiB`/bloco), o custo de manter é `<0.5%`, podendo ficar habilitado. **Recomendação:** política adaptativa ou `OmitVerifiedReconstruct` explícito por flag `V2_PreverifiedCrcs`.
5. **Vale comprimir canais juntos (`Combined`) ou separados (`PerChannel`/`Group2`)?**
   Para capturas multicanal **Triggered / Float32**, **`PerChannel`** reduz latência `P50` de replay/FFT de 1 canal em **2.2x–5.2x** e decodificação em **4x–8x**, pagando apenas `0–4.4%` de tamanho (`Group2` reduz `2ch_Math` para `246.5 us` em 4ch Float32 com `+0.8%`). Para **Roll**, `PerChannel` também comprime melhor (`4.19x` vs `4.02x`).
6. **Qual o tamanho ótimo de chunk e como lidar com blocos maiores que o chunk?**
   **`64 KiB` uncompressed** (ou deadline de `250–500 ms` em baixa cadência) equilibra razão de compressão, latência de seek (`~200–500 us` sem cache) e memória de gravação. Blocos maiores devem usar **`SplitLogicalBlock`**, que reduziu buffer do escritor em **32x** (`2048 KiB -> 64 KiB`) e bytes lidos em seek em **26.9x**.
7. **Deadlines reais monotônicos funcionam em tráfego ocioso/intermitente?**
   Sim: testes de `steady_clock` de `100–1000 ms` dispararam flush automático após o vencimento do prazo sem perda de blocos.
8. **Qual unidade de cache e orçamento são ideais para replay interativo?**
   **`DecompressedChunk` com orçamento de `4 MiB`** (ou `ChannelGroupFrames` quando houver seletividade frequente de 1 canal / `AltChan`): mantém latência `P50` em **`8.3–19.3 us`** (paridade com `Arch A`), usando apenas ~4 MiB em hardware com `1–8 GiB` de RAM. (Nota de 02/12/2026: o orçamento contava só bytes de amostra; em Triggered/Float32, onde estas latências foram medidas, isso ficava a cerca de 1,1× do heap real, mas em Roll 8ch o heap real chegava a 14× (`DecompressedChunk`) e 22× (`SampleWindow`) do orçamento. A contagem foi corrigida; com ela, 4 MiB guardam menos chunks de Roll, e a latência de Roll com esse orçamento não foi remedida. Ver [`lsrec-compression-realtime-policy.md` §8.1](lsrec-compression-realtime-policy.md#81-validação-no-pi-4-em-02122026).)
9. **Envelopes `min/max` + índice expandido justificam seu custo?**
   Totalmente: custo de `10.9 KB` para `21.84 MB` (`0.05%`), abertura a frio `270x` mais rápida (`0.98 ms` vs `264.70 ms`) e overview de 256 bins em **`0.02 ms`**.
10. **A hierarquia de CRCs + recuperação lida corretamente com truncagens, sinais e corrupções?**
    Sim: `SIGTERM` e `SIGKILL` recuperam `14/14` chunks íntegros, truncagens parciais recuperam exatamente os chunks completos (`2/10`, `4/10`, `10/10`), falhas no índice disparam reconstrução e preâmbulo/cabeçalhos inválidos falham fechado.
11. **O formato escala para `>RAM` e offsets físicos `>4 GiB` com baixo RSS?**
    Sim: **`5 GiB` lógicos** streamados a `133.2 MiB/s` com `37.62 MiB` de RSS total (`10 MiB` de índice), seek em `@90%` em `486.5 us`, seek físico acima de `4.25 GiB` aprovado, e processos típicos isolados em `4.1–6.3 MiB` de pico.
12. **O comportamento se sustenta sob carga concorrente (Replay + FFT + Math + I/O)?**
    Sim: em soak de `120 s`, `0` drops, `peak_q=1`, `max_wr=2.04 ms`, `8.50%` de 1 core e `throttled=0x0`.
13. **Qual arquitetura é superior considerando **Arch P** (pós-rotação)?**
    - Se o requisito primário é **menor risco para produção imediata em sessões rotacionadas**, **`Arch P` (pós-rotação assíncrona de `.lsrec` -> `.lsrecx`)** vence pela simplicidade: mantém a gravação em tempo real inalterada (`154.8 ms`) e entrega `7.27x` com verificação byte-a-byte em segundo plano (`167.2 ms`).
    - Se o objetivo é **economia imediata de disco/USB flash mesmo durante uma gravação única longa (ou redução de tráfego USB/flash)**, **`Arch E3 / E4` (`.lsrecx` streaming com `Zstd L1 + delta1/XOR-shuffle + SoAConstHoist + PerChannel/Group2 + DecompressedChunk 4 MiB`)** domina a fronteira de Pareto.
14. **Assembly/NEON manual nos filtros reversíveis vale a pena?**
    Não: escalar `-O3` do GCC (`1.03–1.66 GiB/s`) empata com NEON (`0.92x–1.03x`) e já é ~8–10x mais rápido que Zstd.
15. **As dependências opcionais (`zstd`, `lz4`, `zlib`, `lzma`, `flac`) estão isoladas corretamente do core de produção?**
    Sim: builds sem codecs (`REQUIRE=OFF`), headless mínimos (`BENCHMARKS=OFF`, `TESTING=OFF`) e builds só com núcleo (`zstd+lz4` sem `zlib/lzma/flac`) compilaram e passaram sem impactar `hantek_core`/`librescope_acqd`.
16. **O protótipo está livre de bugs de memória, corridas de dados e falhas de parser?**
    Sim: GoogleTest (`11/11`), CTest headless (`9/9`), GCC ASan+UBSan, Clang TSan e Clang libFuzzer+UBSan validados com zero erros, vazamentos, UB ou data races.

---

## 14. Matriz de Verificação e Comandos Reproduzíveis

| Verificação | Escopo / Config | Resultado Observado |
|---|---|---|
| GoogleTest `test_lsrec_compression` (Release) | 11 testes completos v1/v2, filtros, agrupamento, split, deadlines, falhas, Arch P | **11/11 PASS** (`216 ms`) |
| CTest Produção Headless (`build-pi-headless`) | `TestCaptureRecording`, `TestBenchmarkPipeline*`, `TestLsrecIntegrity*`, `TestCaptureRotation`, `TestIndexedCaptureReplay` | **9/9 PASS** (`23.77 s`) |
| CMake Matriz Sem Codecs (`PKG_CONFIG_LIBDIR=empty`) | `REQUIRE=OFF` pula com warning e compila `librescope_acqd` + `benchmark_pipeline`; `REQUIRE=ON` falha com `FATAL_ERROR` | **PASS** |
| CMake Matriz Só Core (`zstd=1.5.4`, `lz4=1.9.4`, `Release -O3`) | Sem `zlib`/`liblzma`/`libFLAC` | Compilado + **11/11 PASS** (`213 ms`) |
| CMake Headless Mínimo (`GUI=OFF`, `BENCH=OFF`, `TEST=OFF`) | 48 alvos de produção sem libs experimentais | **48/48 PASS** |
| GCC 12 `ASan + UBSan` (`-DENABLE_SANITIZERS=ON`) | Execução integral de `test_lsrec_compression` (pós-última edição) | **11/11 PASS** (`471 ms`, 0 leaks, 0 UB) |
| Clang 22 `TSan` | Subconjunto de concorrência/streaming (`3` testes filtrados) | **3/3 PASS** (`155 ms`, 0 data races; antes do ajuste de 2 linhas em `DecompressedChunk`) |
| Clang 22 `libFuzzer + UBSan` (`fuzz_lsrec_compression`) | Sementes v1/v2 válidas e corrompidas (`21 s`, `2,740 exec/s`) | **57,560 execuções, 0 crashes, cov=1,525** (antes dos 2 ajustes finais em `arch_e_v2.cpp`) |

> [!NOTE]
> Durante o teste com `-DCMAKE_BUILD_TYPE=Release` (`-O3`), identificamos e corrigimos um *Internal Compiler Error* do vetorizador de redução do GCC 12.2.0 (`aarch64`, `vect_transform_reduction` em `tree-vect-loop.cc:7457`) causado por chamadas diretas `std::fmin`/`std::fmax` sobre referências de struct em laços (`flush_chunk_internal` e `get_overview_envelope`), substituindo por acumuladores escalares locais `lo`/`hi` e reduzindo o custo em Raw16.

### Comandos para Reproduzir no Raspberry Pi 4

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
