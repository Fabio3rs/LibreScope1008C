# LSREC Compressão — Rodada 3: Política de Prazo de Chunk, fsync e Tolerância a Stall em Tempo Real

> [!IMPORTANT]
> **Status.** A compressão (`.lsrecx` v2) continua experimental, restrita a `benchmarks/compression/`, e o formato de produção (`LSREC01`–`LSREC05`) não muda. Esta rodada também altera a **gravação de produção** para sistemas sob pressão (§9): fsync da rotação numa thread própria, teto de RAM da fila com devolução de memória após picos, capacidade padrão de 4.096 blocos, `PendingProbe` opcional em `RecordingQueue` e a unit `librescope-record@` com `--queue-policy drop` e `OOMScoreAdjust=-500`. Detalhes em [`queue-and-memory-budget.md`](../architecture/queue-and-memory-budget.md#41-teto-de-ram-capacidade-por-tempo-e-fsync-fora-da-thread-de-escrita-01122026).
>
> Esta rodada **corrige conclusões** de [`lsrec-compression.md`](lsrec-compression.md) (Rodada 1) e [`lsrec-compression-advanced.md`](lsrec-compression-advanced.md) (Rodada 2). Veja a §1.

---

## 1. Por que esta rodada existe (correções às Rodadas 1 e 2)

Uma revisão de metodologia encontrou problemas que mudam as recomendações:

| # | Afirmação anterior | O que estava errado | Status |
|---|---|---|---|
| 1 | Roll comprime `4,0–5,4×` (1ch `9,56×`) com chunks de 64 KiB e prazo de fechamento de `500–1000 ms` | As razões foram medidas **offline sem prazo**: o arquivo inteiro cabia em 1–7 chunks. Em Roll (~1,4 KB/s de payload), encher 64 KiB leva ~46 s, então quem fecha o chunk é o prazo. Com 500 ms a razão cai para **`1,33×`** (8ch). | Corrigido na §3 |
| 2 | "Deadlines monotônicos garantem que nenhuma gravação de baixa cadência acumule dados não persistidos além do teto" | **Bug**: `poll_deadline()` só era chamado no flush da `RecordingQueue`, e esse flush só é armado por uma escrita. Com a entrada ociosa, o chunk aberto ficava em RAM **indefinidamente** (até o `finalize`). | Corrigido e testado (§4) |
| 3 | Perda máxima `≤ 64 KiB / ≤ 1 s` em "SIGKILL / queda de energia" | O teste mata o processo; o page cache sobrevive. O escritor só fazia `fsync` no fechamento, então nada limitava a perda em queda de energia ou kernel panic. SIGTERM e SIGKILL deram resultado idêntico por construção (sem handler, kill sempre aos 160 ms). | `fsync_interval` novo e medido (§5) |
| 4 | Zstd multithread não ajuda no Pi 4 | Com `ZSTD_c_nbWorkers`, entradas ≤ 512 KiB rodam em uma thread só e 1 MiB vira 1 job; o teste media overhead. Paralelismo **por chunk** escala (§7). | Remedido |
| 5 | Soak 120 s `37,98×`, `8,5%` de CPU; escala 5 GiB a `133 MiB/s` | Payload idêntico repetido (soak) e seno repetido sem fsync (escala). CPU era do processo inteiro, não da thread de escrita. | Fsync/stall (§5, §6) agora usam capturas reais em cadência nativa e CPU da thread de escrita |
| 6 | Arch P verifica "byte a byte" antes de promover/remover o original | `audit_integrity()` só confere CRCs gerados pelo próprio compressor; não compara com o `.lsrec` de origem. | **Em aberto** (§8). A suíte `deadline_policy` desta rodada compara byte a byte |
| 7 | "Livre de data races" (TSan) | TSan rodou antes das últimas edições, em 3 testes quase sem concorrência. `ArchEV2Reader` não é thread-safe (cache mutável, um `FILE*`). | **Em aberto** (§8) |

---

## 2. Ambiente

Mesmo Raspberry Pi 4 Model B Rev 1.5 das rodadas anteriores (`aarch64`, kernel `6.12.115+rpt-rpi-v8`, governor `ondemand`, `throttled=0x0`), Clang 22.1.8 `-O3`, `zstd 1.5.4`. Diretório de trabalho e evidências em `/home/pi/librescope-pi4-evidence/r3/` (pendrive USB 3 SanDisk, `ext4`; `/tmp` **não** é tmpfs nesta imagem). Saídas brutas: `deadline_policy.txt`, `idle_deadline.txt`, `stall.txt`, `fsync_cadence.txt`.

Novos controles (em `ArchEV2Options` e no CLI):

| Opção | CLI | Protege contra | Padrão |
|---|---|---|---|
| `max_chunk_duration` (prazo do chunk) | `--chunk-deadline 30` | **Crash do processo**: o chunk aberto só existe em RAM | `0` (off) |
| `deadline_clock = BlockTimestamp` | (usado na conversão offline) | — reproduz offline o fatiamento de uma gravação ao vivo com o mesmo prazo | `HostMonotonic` |
| `fsync_interval` | `--fsync-interval 60` | **Kernel panic / falta de energia**: dados no page cache | `0` (só no fechamento) |
| `RecordingQueue(..., PendingProbe)` | — | Mantém o timer de flush armado enquanto o escritor tiver chunk aberto | vazio (comportamento antigo) |

Os dois prazos são independentes: o prazo do chunk limita a perda num crash do processo; o intervalo de fsync limita a perda num crash do sistema. Valores sugeridos como predefinições: `30 s`, `60 s`, `120 s` e `off`.

---

## 3. Razão de compressão × prazo de chunk (`--suite deadline_policy`)

Configuração E4 (`SoAConstHoisted` + `PerChannel`, Zstd 1, `delta1-shuffle` / `xor-shuffle`), prazo medido pelos timestamps dos blocos. **Cada uma das 196 saídas foi reconstruída e comparada byte a byte com o `.lsrec` original: 196/196 PASS.**

`max_window_s` = maior intervalo de tempo de dados coberto por um chunk (= perda máxima num crash do processo). `fill 64 KiB` = tempo para o payload encher 64 KiB na taxa da captura.

### 3.1 Roll / Scan (baixa cadência) — alvo 64 KiB

| Captura | fill 64 KiB | 0,5 s | 1 s | 5 s | **30 s** | 60 s | off |
|---|---:|---:|---:|---:|---:|---:|---:|
| `pi4-usb-1h-b/roll_part0001` 8ch, keep CRC | 46 s | 1,33× | 2,04× | 3,35× | **4,12×** | 4,19× | 4,19× |
| idem, omit CRC | | 1,43× | 2,27× | 4,02× | **5,26×** | 5,38× | 5,38× |
| `pi4-usb-1h/roll_part0001` 8ch, keep | 46 s | 1,49× | 2,19× | 3,45× | **4,13×** | 4,20× | 4,20× |
| idem, omit | | 1,63× | 2,51× | 4,33× | **5,55×** | 5,68× | 5,68× |
| `c_part0001` 1ch, keep | 82 s | 3,13× | 3,76× | 4,69× | **5,00×** | 5,00× | 5,00× |
| idem, omit | | 4,37× | 5,65× | 8,30× | **9,54×** | 9,54× | 9,54× |
| `scan_r10_m255` 8ch, keep | 34 s | 1,56× | 2,18× | 3,31× | **3,31×** | 3,31× | 3,31× |
| idem, omit | | 1,70× | 2,46× | 4,00× | **4,00×** | 4,00× | 4,00× |

(`c_part0001` e `scan_r10_m255` duram só 20 s e 4 s; acima disso o prazo não tem mais efeito.)

### 3.2 Roll com alvo 256 KiB

Com alvo maior, prazos acima do tempo de enchimento de 64 KiB voltam a contar:

| `pi4-usb-1h-b/roll_part0001` | 30 s | 60 s | 120 s | off |
|---|---:|---:|---:|---:|
| 64 KiB keep / omit | 4,12× / 5,26× | 4,19× / 5,38× | 4,19× / 5,38× | 4,19× / 5,38× |
| 256 KiB keep / omit | 4,12× / 5,26× | 4,25× / 5,49× | 4,34× / 5,66× (janela 120 s) | 4,35× / 5,66× (janela 184 s) |

### 3.3 Triggered / Float32 (alta cadência)

Com alvo de 64 KiB, o alvo de bytes sempre fecha o chunk antes do prazo, e o prazo não tem efeito em nenhum valor testado (0,5 s a off). Com 256 KiB, só prazos ≤ 1 s interferem:

| Captura | fill 64 KiB | 64 KiB keep (qualquer prazo) | 256 KiB keep, prazo 0,5 s | 256 KiB keep, prazo ≥ 5 s |
|---|---:|---:|---:|---:|
| `t_r0_c8` 8ch Raw16 | 0,3 s | 5,11× | 5,28× | 5,48× |
| `trig_r2_m129` 2ch Raw16 | 0,3 s | 5,97× | 6,03× | 6,07× |
| `capture-3cce588c` 4ch Float32 | < 0,1 s | 3,49× | 3,89× | 3,89× |

### 3.4 Leitura

- **Prazo de 30 s entrega 97–100% do ganho máximo** com alvo de 64 KiB em todas as capturas Roll/Scan, com perda máxima de 30 s num crash do processo.
- Prazos de 60 s e 120 s **não mudam nada com alvo de 64 KiB** em Roll 8ch, porque o chunk enche em ~46 s. Só fazem diferença com alvo maior (256 KiB: +3–5%).
- O prazo é só um teto: em Triggered/Float32 ele nunca dispara, então um prazo longo não custa memória nem latência nas taxas altas.
- Os números "sem prazo" das Rodadas 1/2 só valem para conversão offline ou para prazos ≥ ~46 s.

---

## 4. Prazo com entrada ociosa (`--suite idle_deadline`)

Gravação ao vivo (`RecordingQueue` + `ExperimentalChunkWriter`, flush a cada 250 ms): 3 s de blocos Roll a 32 blk/s, depois nenhum bloco.

| Prazo | `PendingProbe` | Bytes ociosos que chegaram ao disco | Tempo até persistir | `max_lag` |
|---|---|---:|---|---:|
| 2 s | off (comportamento antigo) | **0** | **nunca (só no `finalize`)** | — |
| 2 s | **on** | 1.451 B | 1,0 s após a parada (limite: 2,25 s) | 3 ms |
| 5 s | off | **0** | **nunca** | — |
| 5 s | **on** | 3.307 B | 2,0 s após a parada (limite: 5,25 s) | 3 ms |

Entrada esparsa (1 bloco a cada 3 s, prazo 1 s, probe on): 5 chunks, 5 fechamentos por prazo, atraso máximo 1 ms.

**Correção:** `RecordingQueue` aceita um `PendingProbe` opcional, chamado na thread de escrita depois de cada flush temporizado; se ele retorna `true`, o timer é rearmado mesmo sem escrita nova. Com isso, o atraso de fechamento fica limitado a `flush_interval` (250 ms). Testes: `RecordingQueueControlTest.PendingProbeKeepsFlushingWhileSinkHoldsData` e `LsrecCompressionTest.ChunkDeadlinePolicyAndFsyncCadence`.

---

## 5. Custo da cadência de fsync no pendrive (`--suite fsync_cadence`)

Réplica ao vivo de capturas reais na cadência nativa por 30 s por execução, no pendrive USB real (`ext4`). **A** = `CaptureWriter` de produção (fsync via segundo descritor, que age no mesmo inode); **E** = `.lsrecx` E4 com prazo de chunk de 30 s. O fsync roda na thread de escrita, depois do flush temporizado da fila. `max_wait` = maior tempo que um bloco esperou na fila; `fechamento` inclui o fsync final. CPU é da **thread de escrita** (`CLOCK_THREAD_CPUTIME_ID`), não do processo. 0 drops em todas as 30 execuções.

> Nota: nesta execução a contagem de fsync do E não incluía o fsync do fechamento (o tempo estava incluído em `fechamento`); isso foi corrigido no código depois da medição.

### 5.1 Simulador Float32 4ch (3,2 MB/s, 50 blk/s) — caso pesado

| fsync | Arch | Bytes escritos | fsyncs | maior fsync | soma fsync | pico fila | `max_wait` | fechamento | CPU escrita |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| off | A | 96,1 MB | — | — | — | 1 | 0,2 ms | **8.172 ms** | 2,7% |
| off | E | 27,5 MB | — | — | — | 4 | 66 ms | **3.643 ms** | 7,0% |
| 1 s | A | 96,2 MB | 27 | 258 ms | 3.089 ms | 13 | 249 ms | 28 ms | 2,9% |
| 1 s | E | 27,6 MB | 28 | 180 ms | 1.091 ms | 9 | 180 ms | 32 ms | 7,1% |
| 5 s | A | 96,1 MB | 5 | **3.839 ms** | 6.274 ms | **192** | **3.830 ms** | 385 ms | 2,7% |
| 5 s | E | 27,5 MB | 5 | 139 ms | 761 ms | 7 | 137 ms | 125 ms | 7,1% |
| 30 s | A | 96,1 MB | 1 + close | 2.431 ms | 2.431 ms | 1 | 2,5 ms | 0,3 ms | 2,7% |
| 30 s | E | 27,5 MB | 1 | 694 ms | 702 ms | 1 | 2,4 ms | 14 ms | 7,0% |
| 60 s | A | 96,1 MB | — | — | — | 1 | 4,1 ms | 3.351 ms | 2,5% |
| 60 s | E | 27,5 MB | — | — | — | 1 | 0,7 ms | 895 ms | 7,1% |

### 5.2 Triggered 8ch Raw16 real (244 KB/s, 30 blk/s)

| fsync | A: soma / maior fsync | E: soma / maior fsync | A / E bytes | A / E `max_wait` | CPU escrita A / E |
|---|---|---|---|---|---|
| off | fechamento 207 ms | fechamento 51 ms | 7,29 / 1,43 MB | 1,9 / 0,2 ms | 0,40% / 1,13% |
| 1 s | 372 / 16,5 ms (29×) | 162 / 7,9 ms (29×) | 7,40 / 1,54 MB | 2,1 / 5,9 ms | 0,45% / 1,21% |
| 5 s | 225 / 48 ms | 77 / 13,8 ms | 7,31 / 1,45 MB | 28 / 10 ms | 0,41% / 1,17% |
| 30 s | 135 / 135 ms | 23 / 17,9 ms | 7,29 / 1,43 MB | 0,1 / 0,1 ms | 0,40% / 1,14% |

### 5.3 Roll 8ch real (1,4 KB/s)

Irrelevante em custo: A e E fazem fsync em 7–11 ms; com fsync a cada 1 s, A escreve 180 KB de blocos de metadados/journal para 78 KB de dados (2,3×), E escreve 29 KB para 19 KB. O E com prazo de 30 s só tem dados novos a cada 30 s, então fsyncs mais frequentes não fazem nada (2 fsyncs em 30 s com intervalo de 1 s).

### 5.4 Leitura

- O **E reduz o custo de cada fsync** na mesma proporção do volume: no caso pesado, fsync de 5 s custou no máximo 139 ms (E) contra **3,8 s** (A), e o A acumulou 192 blocos na fila.
- O **custo não cresce linearmente com o intervalo**: o kernel já faz writeback por conta própria (`dirty_writeback` 5 s, `dirty_expire` 30 s), então um fsync a cada 30–60 s encontra pouco pendente. O pior caso observado é fsync a cada ~5 s no A, que coincide com o writeback do kernel.
- A CPU da thread de escrita fica em **1,2% (Triggered real) e 7% (simulador 3,2 MB/s)** de um núcleo no E, contra 0,4% / 2,7% no A.
- O fsync roda na thread de escrita: cada stall vira atraso na fila (`max_wait`). Com a folga da §6 (20–34 s), nenhum stall medido chega perto de causar drop.
- **Perda máxima em queda de energia ≈ prazo do chunk + intervalo de fsync** (o chunk aberto está em RAM; os fechados podem estar no page cache até o próximo fsync). Com 30 s + 30 s: ≤ 60 s, e na prática ~30–35 s por causa do writeback do kernel.

---

## 6. Tolerância a stall do escritor (`--suite stall`)

Um único stall de `S` segundos injetado na thread de escrita 2 s após o início, política `DropAndRecordGap`, capacidade padrão de 1024 slots, Arch E, réplica de capturas reais em cadência nativa:

| Captura | Folga prevista (1024 × período do bloco) | Stall 2 s | 5 s | 10 s | 30 s |
|---|---:|---|---|---|---|
| `t_r0_c8` 8ch Raw16, 30 blk/s, 244 KB/s | 33,9 s | 0 drops, pico 61, 0,5 MiB | 0 / 152 / 1,3 MiB | 0 / 303 / 2,6 MiB | **0** / 907 / 7,8 MiB |
| `capture-3cce588c` 4ch Float32, 50 blk/s, 3,2 MB/s | 20,5 s | 0 / 101 / 6,3 MiB | 0 / 251 / 15,6 MiB | 0 / 501 / 31,0 MiB | **476 drops** / 1024 / **63,5 MiB** |

- A folga real coincide com `capacidade × período do bloco`. Ela não depende da compressão.
- **Memória:** o backlog guarda blocos descomprimidos. Na taxa do simulador Float32, uma fila cheia ocupa **63,5 MiB**, o que é relevante para o Pi 3B+ (1 GiB). Em Triggered real são 7,8 MiB.
- Com stalls de fsync no pendrive de 2–10 s (medidos antes nesta bancada), a capacidade padrão aguenta todas as taxas reais testadas.

---

## 7. Paralelismo por chunk (experimento ad hoc)

Medido fora do CLI: compressão independente de chunks de 64 KiB do arquivo `capture-3cce588c` (bytes do arquivo, sem filtro), cada thread com seu próprio `ZSTD_CCtx`, mediana de 5 repetições:

| Threads | Zstd 1 (MiB/s) | Zstd 3 (MiB/s) |
|---:|---:|---:|
| 1 | 322 | 269 |
| 2 | 636 | 347 |
| 3 | 913 | 321 |
| 4 | 1126 | 283 |

L1 escala quase linearmente (3,5× com 4 threads). L3 satura a partir de 2 threads, provavelmente por disputa do L2 compartilhado de 1 MiB (contexto de ~650 KiB por thread); a causa não foi confirmada. Para as taxas atuais (≤ 3,2 MB/s) uma thread sobra; se for preciso mais vazão, o caminho é paralelizar **por chunk** em L1, não `nbWorkers`.

---

## 8. Recomendação atualizada e pendências

**Política proposta para gravação comprimida ao vivo (`.lsrecx`):**

1. Prazo do chunk **30 s por padrão**, configurável (`30 s / 60 s / 120 s / off`); alvo de 64 KiB. Em Roll, 60 s+ só vale a pena junto com alvo de 256 KiB.
2. `fsync_interval` independente do prazo do chunk, padrão **30 s** (custo ≤ 0,7 s de stall a cada 30 s no caso de 3,2 MB/s, ≤ 18 ms em Triggered real). Sob bateria, `off` + writeback do kernel também é aceitável; o fsync de 1 s só se justifica se a perda tolerada for de poucos segundos.
3. `RecordingQueue` sempre construída com `PendingProbe` quando o sink guarda dados em memória.
4. CRC por bloco: `OmitVerifiedReconstruct` em Roll/Scan (+21% a +91% de razão com prazo de 30 s), `KeepInline` em Triggered/Float32 (diferença < 0,3%).

**Pendências (não resolvidas nesta rodada):**

- ~~Arch P: verificar a saída contra o `.lsrec` de origem antes de publicar~~ (feito na validação de 02/12/2026, §8.1). Falta rodar o compressor com `nice`/`ioprio` baixos e medir a interferência com uma gravação ao vivo no mesmo pendrive.
- ~~Modelo de leitura concorrente~~: um `ArchEV2Reader` por consumidor foi validado com TSan (§8.1). Uma mesma instância continua não sendo thread-safe.
- Visualização ao vivo durante a gravação não vê o chunk aberto (até 30 s); a UI precisaria ler esse chunk da memória.
- Corpus: Float32 só do simulador; mais sessões Triggered reais.

### 8.1 Validação no Pi 4 em 02/12/2026

Rodada de validação para produção ([relatório](../goal/raspberry-pi4-production-validation-round2.md)). O formato `.lsrecx` v2 continua experimental.

| Item | Antes | Agora |
|---|---|---|
| Arch P (`AsyncPostRotationCompressor`) | Podia substituir um destino existente; publicava após a auditoria interna; tinha opção de remover o original | Recusa destino existente; reconstrói o `.lsrec` a partir da saída preparada e compara byte a byte com a origem antes de publicar; falha no sync do diretório conta como falha; a remoção do original saiu do código |
| CRC de bloco guardado (`KeepInline`) de uma origem já corrompida | `audit_integrity` não conferia o CRC com o payload e `reconstruct_lsrec` marcava `original_crcs_verified = true` sempre: a origem danificada aparecia como `ByteExactComplete` (os bytes voltavam danificados, sem reparo, mas o rótulo dizia "verificado") | As duas funções conferem cada CRC guardado (fragmentos divididos reunidos, cabeçalho do primeiro fragmento), contam `source_crc_mismatches` e classificam como `SourceCrcMismatchPreserved`; a Arch P recusa essa origem |
| Orçamento do cache do leitor | Contava só bytes de amostra. Em Roll 8ch real (9.767 blocos em 7 chunks) o heap retido foi 14,4× o contado em `DecompressedChunk` e 21,7× em `SampleWindow` | `put_cache` mede a entrada (capacidades, `sizeof(SampleBatch)` = 944 B, overhead por alocação, nós da LRU): 0,8–1,3× em todas as unidades, Roll e Triggered |
| Leitura concorrente | Não validada | 4 threads, cada uma com seu `ArchEV2Reader` sobre o mesmo arquivo (cache por chunk e por janela, 3 passagens em ordem permutada e auditoria): 0 divergências em relação à leitura sequencial e 0 avisos do TSan, em Roll e Triggered |
| Fragmento central de bloco dividido corrompido | Sem teste | O bloco nunca volta como válido: a reconstrução o descarta e marca `truncated_incomplete_blocks_dropped`, e a janela de amostras não o devolve inteiro |
| `deadline_policy` com capturas físicas desta revisão (segmento do soak Roll 8ch, Roll r8, Scan 1ch, Triggered 8ch e máscara 0x55, reconfiguração e simulador Float32) | — | 196/196 reconstruções idênticas byte a byte; Roll 8ch com prazo de 1 s: 2,12×, 30 s: 4,93× (CRC omitido); Triggered 8ch: 2,08× |

A razão de compressão mede o tamanho lógico dos arquivos. Ela não equivale à redução de escritas físicas na memória flash: o controlador do pendrive grava em páginas e blocos de apagamento próprios, e chunks pequenos fechados por prazo, `fsync` frequente e metadados do ext4 podem gravar bem mais bytes físicos do que o arquivo cresce. A redução de desgaste não foi medida.

Testes novos: `CorruptedSplitFragmentIsNeverReassembledAsValid`, `CacheBudgetCountsPerBatchOverheadOfSmallBlocks` (falha nas unidades 2 e 5 com a contagem antiga), e o caso `KeepInline` em `ColumnarMetadataNonMonotonicTsAndCrcReconstruct` (três expectativas falhavam antes). As razões vêm de CH1/CH8 na quadrada de calibração e CH2–CH7 com cabos soltos, e não estimam sinais automotivos.

### 8.2 Contratos de remontagem e da Arch P (revisão de 02/12/2026)

| Item | Antes | Agora |
|---|---|---|
| Remontagem de blocos divididos | Duas implementações. A auditoria abria um acumulador sempre que a sequência mudava, mesmo num `SplitMid`/`SplitEnd` sem início; a reconstrução seguia `SplitStart`/`Mid`/`End`. Nenhuma limitava o tamanho acumulado | `SplitReassembler`, uma máquina de estados usada pelas duas. Uma continuação exige bloco aberto com a mesma identidade (sequência, timestamp, máscara, flags e CRC guardado); só a última fatia leva trailing words; o payload acumulado é limitado a `MAX_BLOCK_PAYLOAD_BYTES` (50 MiB). Transição inválida, chunk perdido ou limite excedido descartam o bloco e contam a perda uma vez por bloco lógico (`blocks_dropped`). `blocks_recovered` passou a contar blocos lógicos, e `fragments_read` conta as fatias |
| Trailer `LSEND01` na reconstrução | Restaurado com `chunks_lost == 0`, mesmo com blocos incompletos descartados | Só é restaurado sem chunk perdido, sem bloco descartado e com `total_blocks`/`total_samples_per_channel` do trailer iguais ao que foi remontado (`trailer_totals_mismatch`). A conferência dos totais também pega uma fatia ausente quando o CRC é omitido, caso que a identidade não distingue. Nesses casos a classificação é `ContainerCorruptedRecovered`, salvo quando há CRC de origem divergente, que tem precedência (`SourceCrcMismatchPreserved`) |
| Comparação lossless da Arch P | Reconstruía um `.lsrec` temporário completo e comparava com `fread`, sem checar erro de leitura (dois `fread` com falha terminavam como "iguais"). Pico de disco: original + comprimido + cópia descomprimida | `reconstruct_lsrec(LsrecByteSink&)` e `ComparingByteSink`: a reconstrução é comparada com a origem enquanto é produzida, em blocos de 64 KiB, com `std::ifstream` (caminho largo no Windows). Erro de leitura (`read_error`) e diferença de bytes ou de tamanho (`mismatch`) são distintos. Não há segunda cópia em disco. `bench_suites_rt` usa o mesmo sink |
| Classificação da origem na Arch P | A comparação provava fidelidade à origem, inclusive a uma origem com trailer danificado | `CaptureReader::audit_integrity()` de produção classifica a origem antes da conversão. `PostRotationResult` mantém separados: estado da origem, container íntegro, conversão lossless, publicação e publicação durável. `PostRotationStats` conta `sources_complete`, `sources_incomplete` e `sources_damaged`. Uma origem com o CRC do trailer corrompido é convertida sem perdas e registrada como danificada |

Testes novos: `SplitReassemblerStateMachine`, `MissingSplitStartKeepsTrailerOutAndClassification` (com o ponto de falha `SkipSplitStartSlice`, que omite o primeiro `SplitStart` e mantém todos os chunks válidos e o footer coerente; roda com CRC guardado e omitido), `ComparingByteSinkChecksBytesAndLength` e `PostRotationClassifiesSourceWithProductionAudit`.

A leitura por janela (`read_sample_window`) mantém uma montagem própria e tolerante, porque uma janela pode começar no meio de um bloco.

---

## 9. Produção: fsync da rotação fora da thread de escrita

Medições com o `librescope_acqd` de produção (`.lsrec` sem compressão), simulador de 4 canais Float32 (~3,2 MB/s, 50 blocos/s), rotação a cada 10 s com `--sync-on-close`, 75 s, no pendrive USB. "Sob pressão" = outro processo gravando arquivos de 256 MB com `conv=fsync` em loop no mesmo pendrive. Antes = binário da `main`; depois = esta branch (fsync da rotação em segundo plano, 4.096 slots, teto de RAM automático de 352 MiB). Todas as execuções: 3.750 blocos, 0 recusados, 0 gaps.

| Cenário | Versão | Rotação máx. (thread de escrita) | Espera máx. na fila | Pico da fila | Pico de bytes na fila | Sync do segmento (em 2º plano) |
|---|---|---:|---:|---:|---:|---:|
| Sem pressão | antes | 1.125 ms | 1.107 ms | 57 / 1024 | 3,7 MB | — |
| Sem pressão | **depois** | **1,6 ms** | **38 ms** | **3** / 4096 | 0,2 MB | 991 ms |
| Sob pressão #1 | antes | 6.492 ms | 6.469 ms | 325 / 1024 | 21,1 MB | — |
| Sob pressão #1 | **depois** | **1,9 ms** | 3.188 ms | 160 / 4096 | 10,4 MB | 14.984 ms |
| Sob pressão #2 | antes | **10.906 ms** | 10.887 ms | **546 / 1024** | 35,5 MB | — |
| Sob pressão #2 | **depois** | **3,5 ms** | 2.987 ms | 151 / 4096 | 9,8 MB | — |

- A rotação deixa de travar a gravação: de 1,1–10,9 s para 1,6–3,5 ms. O fsync continua acontecendo (até 15 s sob pressão), mas numa thread própria.
- Sob pressão, ainda sobram travamentos de ~3 s num `write`/`fflush` comum: o pendrive saturado pelo outro processo bloqueia a escrita no kernel. Isso só a folga da fila absorve: 4.096 blocos ≈ 82 s nesta taxa, e 352 MiB de teto ≈ 110 s.
- Na execução #2 da versão antiga a fila chegou a 546 de 1.024 blocos (53%). Um travamento ~2× maior teria encerrado a gravação com a política padrão `stop`.
- Recomendação de hardware: um SSD reduz os dois tempos (fsync e escrita sob concorrência). As mudanças acima continuam valendo com SSD, porque o travamento vem da disputa pelo mesmo dispositivo, que também acontece num SSD sob carga, só que em escala menor.

Evidências: `/home/pi/librescope-pi4-evidence/r4/` (`baseline*`, `new*`, `repeat.txt`).

## 10. Verificação

| Verificação | Resultado |
|---|---|
| `test_lsrec_compression` (Release, inclui `ChunkDeadlinePolicyAndFsyncCadence`) | 12/12 PASS; 14/14 após a validação de 02/12/2026 (§8.1) |
| `librescope_tests` (produção; inclui `PendingProbeKeepsFlushingWhileSinkHoldsData`, `MemoryBudgetCapsBacklogAndReleasesItAfterDrain`, `BackgroundSegmentSyncKeepsManifestOrderAndReportsFailure`) | 308 PASS, 7 SKIP (arquivos AMR / locale ausentes, sem relação) |
| CTest `TestDoctorPassive`, `TestLinuxInstalledHeadless` | 2/2 PASS |
| Clang 22 TSan (`halt_on_error=1`), código final: `RecordingQueue*`, `CaptureRotation*`, `CaptureRecording*` + `test_lsrec_compression` | 45/45 + 12/12 PASS, 0 races |
| Gravações de §9: manifesto final, segmentos auditados | `final=true`, 0 gaps, `Complete` |
| `deadline_policy`: reconstrução comparada byte a byte com o original | 196/196 PASS |

## 11. Comandos

```bash
cmake --build build-pi-bench -j4 --target benchmark_lsrec_compression test_lsrec_compression librescope_tests
E=/home/pi/librescope-pi4-evidence; G=/home/pi/gravacoes; W=$E/r3/work
B=./build-pi-bench/benchmark_lsrec_compression

$B --suite deadline_policy --work-dir $W \
   --input $G/pi4-usb-1h-b/roll_part0001.lsrec --input $G/pi4-usb-1h/roll_part0001.lsrec \
   --input $E/ab-roll/run1/10_r10_m1_1/c_part0001.lsrec --input $E/matrix-cont/scan_r10_m255.lsrec \
   --input $E/matrix-trig/t_r0_c8.lsrec --input $E/matrix-cont/trig_r2_m129.lsrec \
   --input $G/capture-3cce588c-e275efa0-70d594bf.lsrec
$B --suite idle_deadline --work-dir $W
$B --suite stall --work-dir $W --input $E/matrix-trig/t_r0_c8.lsrec --input $G/capture-3cce588c-e275efa0-70d594bf.lsrec
$B --suite fsync_cadence --duration 30 --work-dir $W \
   --input $G/pi4-usb-1h-b/roll_part0001.lsrec --input $E/matrix-trig/t_r0_c8.lsrec \
   --input $G/capture-3cce588c-e275efa0-70d594bf.lsrec
# Valores próprios: --chunk-deadline 30,60,120,0  --fsync-interval 0,10,60  --stall 5,20
```
