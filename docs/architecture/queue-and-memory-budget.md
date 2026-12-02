# Controle de Filas, Perdas e Orçamento de Memória (G15)

## 1. Visão Geral e Motivação

Durante a aquisição contínua de alta taxa do Hantek 1008C (até 2,4 MSa/s agregado em varredura ou taxas contínuas de 440 Sa/s a dezenas de kSa/s por canal), a escrita persistente em disco (formato `.lsrec`) e o consumo para renderização gráfica (`Preview` a 10–60 Hz) possuem características temporais e restrições de latência substancialmente distintas:

1. **Escrita em Disco:** Sujeita a variações de latência do sistema de arquivos do sistema operacional (I/O burst, flush de cache de disco, gravação em pendrive USB ou SSD saturado).
2. **Interface Gráfica / Visualização:** A renderização de formas de onda na GPU/Scene Graph ou na CPU pode sofrer congelamentos temporários por janelas modais, redimensionamento ou carga pesada do sistema operacional.
3. **Hardware USB / ADC:** O buffer interno do microcontrolador Hantek 1008C e o endpoint USB isócrono/bulk não toleram paradas não drenadas, gerando perda imediata de pacotes e estouro de buffer de hardware (`Flag_BufferOverrun`).

A tarefa **G15** implementa controle estrito de filas, políticas configuráveis de descarte/bloqueio, contabilidade explícita de bytes em trânsito e teto determinístico de consumo de RAM, garantindo que lentidão de I/O ou de interface nunca degrade a integridade dos dados nem estoure os limites de memória da aplicação.

---

## 2. Arquitetura do Pipeline Desacoplado

```
                     +----------------------------+
                     |    USB / ADC Acquisition   |
                     |  (Thread de Hardware USB)  |
                     +--------------+-------------+
                                    |
                    Batch de Amostras (raw16 + volts)
                                    |
          +-------------------------+-------------------------+
          |                                                   |
          v                                                   v
+-------------------+                               +--------------------+
|   Preview Queue   |                               |   RecordingQueue   |
| (Desacoplada UI)  |                               | (Buffer Circular)  |
| - mutex trylock   |                               | - 4.096 slots     |
| - rate limit 10Hz |                               | - política overflow|
| - drop accounting |                               | - in-flight bytes  |
+---------+---------+                               +---------+----------+
          |                                                   |
          v                                                   v
+-------------------+                               +--------------------+
|  GUI / Controller |                               |    Disk Worker     |
| (QML Scene Graph) |                               | (CaptureWriter I/O)|
+-------------------+                               +--------------------+
```

### 2.1 Desacoplamento entre Gravação e Preview
- O `Preview` opera através de `publish()` com lock não-bloqueante (`std::try_to_lock`) e limitação de taxa (mínimo de 100 ms entre publicações de tela).
- Caso a interface gráfica esteja ocupada processando um frame, o `Preview` incrementa atomicamente o contador `preview_drops_` sem bloquear o thread produtor.
- A gravação em disco (`RecordingQueue`) opera de forma totalmente independente e isolada, garantindo que lentidão na UI nunca provoque drop na gravação em disco.

---

## 3. Políticas de Overflow (`QueueOverflowPolicy`)

A `RecordingQueue` suporta três políticas explícitas e configuráveis para quando o disco não consegue acompanhar a taxa de aquisição (`size_ == capacity`):

| Política | Identificador | Comportamento sob Fila Cheia | Tratamento no Formato LSREC | Caso de Uso Recomendado |
|---|---|---|---|---|
| **StopOnOverflow** | `0` | Rejeita bloco excedente, define erro fatal `DeviceError::BufferOverflow` e encerra a gravação. | Gravação finalizada imediatamente, preservando integridade dos blocos aceitos antes do erro. | Testes de certificação, gravações que não toleram nenhuma perda pontual de amostras. |
| **DropAndRecordGap** | `1` | Descarta o bloco excedente, incrementa estatísticas de descarte/gap (`rejected`, `gaps_detected`) e não aborta. | O próximo bloco aceito recebe a flag `BlockFlags::Flag_GapDetected` (0x01) no cabeçalho binário do bloco `.lsrec`. | Datalogging de longa duração (sessões de diagnóstico automotivo de várias horas em pendrive lento). |
| **BlockProducer** | `2` | Bloqueia a thread produtora através de `condition_variable::wait_for` até liberação de vaga ou timeout configurado. | Preserva todos os blocos sequenciais sem perda enquanto a drenagem ocorrer antes do timeout. | Benchmarks controlados, sinks síncronos e processamento em lote (batch processing). |

### 3.1 Sinalização de Lacuna (`Flag_GapDetected`)
Quando a política `DropAndRecordGap` descarta blocos:
- A fila marca `pending_gap_ = true`.
- Quando uma vaga é liberada e o próximo lote é aceito na fila, o pulo de `sequence_id` assegura que `CaptureWriter::write_batch` detecte `batch.sequence_id != expected_seq_` e aplique `Flag_GapDetected = 0x01` no cabeçalho do bloco de 36 bytes.
- Na leitura pelo `CaptureReader`, a função `gaps_detected()` contabiliza exatamente as descontinuidades introduzidas pelos descartes.

---

## 4. Orçamento e Teto de Memória RAM

Para evitar alocações dinâmicas repetidas e fragmentação de heap durante sessões longas de datalogging:

1. **Slots pré-alocados:** A capacidade é fixa durante a sessão, entre 2 e 4.096 blocos, com padrão de 4.096 desde 01/12/2026 (64 até 29/11/2026; 1.024 entre essas datas). A CLI aceita `--queue-blocks N` e o serviço aceita `queue_blocks` ao iniciar a gravação. Os vetores de amostras crescem conforme os lotes ocupam cada slot.
2. **Preservação de `raw16`:**
   - As amostras brutas de 12 bits (`RawSample`, inteiros de 16 bits `0..4095`) são preservadas diretamente em `raw_channels` sem recálculo de ponto flutuante nem reconversão para Volts na fila.
   - Quando a gravação é configurada como `--storage raw`, o `CaptureWriter` grava diretamente da memória bruta de 16 bits para o payload binário do arquivo.
3. **Métricas de Ocupação:**
   - `in_flight_bytes()` contabiliza a capacidade dos slots ocupados, inclusive o bloco em escrita.
   - `allocated_memory_bytes()` inclui a reserva dos slots vazios. Após drenar, a reserva permanece disponível para reutilização até a destruição da fila.
4. **Dimensionamento:** A fila limita a quantidade de blocos. Para estimar a reserva de amostras, multiplique a capacidade em blocos pelos pontos por canal, canais presentes e bytes por representação mantida. Some a estrutura dos slots e a capacidade excedente dos vetores. Em teste com o consumidor bloqueado, 64 blocos de oito canais Float32 com 4.000 pontos por canal retiveram aproximadamente 8,25 MB na fila. Com 1.024 blocos, a reserva chegou a 132,07 MB. Esses valores descrevem o cenário medido. Consulte [as evidências de consolidação](../goal/consolidation-evidence.md).

   Desde 29/11/2026 a fila volta ao slot 0 sempre que esvazia. Assim, só crescem os slots usados pelo maior acúmulo da sessão, e a capacidade deixa de determinar a memória retida. No Raspberry Pi 4, com o simulador em oito canais Float32 (cerca de 33 KB por bloco) e rotação a cada 10 s com sincronização, o pico de RSS foi de 30 MB com 4.096 blocos (antes, 321 MB) e de 40 MB com 1.024 (antes, 134 MB). O padrão passou de 64 para 1.024 blocos. Com 64, as duas capturas físicas longas registradas pararam por fila cheia: a de 5 h 25 min no WSL2 e a de 42 min no Pi, em que um `fflush` levou 1,59 s enquanto outro processo escrevia no mesmo volume. Em Roll de oito canais (44 blocos/s no Pi), 1.024 blocos cobrem cerca de 23 s de escrita parada; em Triggered de oito canais (28 blocos/s), cerca de 36 s. O pior caso continua sendo capacidade × tamanho do bloco, atingido só se o disco parar por todo esse tempo.

### 4.1 Teto de RAM, capacidade por tempo e fsync fora da thread de escrita (01/12/2026)

A capacidade em blocos dá folgas muito diferentes conforme o modo: com 1.024 blocos eram ~34 s em Triggered de 8 canais (30 blocos/s), mas só ~11 s em Roll de 1 canal (93 blocos/s), justamente o modo que quase não usa memória. Por isso o limite passou a ser medido em bytes:

- **Teto de RAM da fila** (`RecordingQueue::set_memory_budget`, CLI `--queue-memory-bytes N`). Ao atingir o teto, aplica-se a política de overflow, como numa fila cheia. Por padrão o `librescope_acqd` usa 5% da `MemAvailable` na abertura, entre 16 MiB e 512 MiB (~350 MiB no Pi 4 com 7 GiB livres; ~30 MiB no Pi 3B+). `0` desliga o teto. Um bloco sempre entra numa fila vazia, mesmo que sozinho passe do teto.
- **Capacidade padrão de 4.096 blocos** (antes 1.024). Com o teto em bytes, a contagem de blocos deixa de ser o limite de memória e passa a definir a folga em tempo nos modos de muitos blocos pequenos (Roll 1ch: ~44 s). O vetor de slots vazios custa ~4 MB.
- **Devolução de memória após picos.** Quando a fila esvazia e a reserva passa de ¼ do teto (16 MiB sem teto), os slots além dos 64 primeiros liberam seus vetores. Sem isso, um único stall deixava a memória do pico retida até o fim da sessão.
- **Novos contadores:** `memory_rejections` (overflows causados pelo teto), `trimmed_bytes` e `memory_budget_bytes`, exibidos na linha de status.
- **fsync da rotação em segundo plano.** Com `--sync-on-close`, a rotação fazia fsync do segmento fechado e do checkpoint do manifesto na thread de escrita, segurando o mutex. Agora o `RotatingCaptureWriter` só fecha o segmento (`fflush`) e entrega a uma thread própria, em ordem: fsync do segmento → manifesto → fsync do manifesto → publicação → fsync do diretório. Um manifesto publicado continua listando só segmentos já sincronizados. Falhas aparecem no próximo `write_batch`/`flush` e no `close()`, que espera os syncs pendentes. `RotationPolicy::background_sync = false` volta ao comportamento anterior. A linha de status mostra `Sync segmento max ns`.
- **Unit `librescope-record@`:** passa a usar `--queue-policy drop` (um overflow numa sessão sem operador vira lacuna marcada, não o fim da gravação) e `OOMScoreAdjust=-500` (com a RAM da fila limitada, o gravador é o último processo que o OOM killer deve escolher).

Medição no Pi 4 (simulador, 4 canais Float32, ~3,2 MB/s, rotação a cada 10 s com `--sync-on-close`, 75 s, outro processo gravando 256 MB com fsync em loop no mesmo pendrive): veja [`lsrec-compression-realtime-policy.md`](../benchmarks/lsrec-compression-realtime-policy.md#9-produção-fsync-da-rotação-fora-da-thread-de-escrita).

---

## 5. Abort de Emergência (`emergency_abort`)

Para situações de encerramento forçado da sessão (cancelamento pelo usuário, perda de conexão USB ou erro irrecuperável de hardware):

- Método: `queue.emergency_abort(std::optional<core::DeviceError> error)`
- Marca o aborto sob o mutex e acorda produtores e consumidor. O produtor que aguarda capacidade recebe rejeição.
- O aborto aguarda a escrita ou o flush já em execução e então descarta os blocos ainda pendentes. Uma escrita que já retornou sucesso fica fora da contagem de abandonados. O tempo de retorno depende da operação de E/S em andamento.

---

## 6. CLI e Telemetria de Serviço Local

### 6.1 Opção de Linha de Comando no `librescope_acqd`
```bash
librescope_acqd --device usb --output sessao.lsrec --queue-policy <stop|drop|block>
```
- `--queue-policy stop`: Interrompe gravação com erro em caso de fila cheia (padrão).
- `--queue-policy drop`: Descarta blocos excedentes registrando `Flag_GapDetected`.
- `--queue-policy block`: Bloqueia o produtor aguardando vaga na fila (timeout padrão de 1000 ms).
- `--queue-memory-bytes N`: Teto de RAM da fila (0 = sem teto; padrão 5% da RAM disponível, entre 16 MiB e 512 MiB).

### 6.2 Telemetria no Serviço Local (RPC `recording.report`)
O `RecordingReport` do RPC binário traz, entre outros, os campos:
- `preview_dropped_frames`: Contagem acumulada de frames de tela descartados pelo Preview devido a sobrecarga da UI.
- `in_flight_bytes`: Bytes de dados atualmente retidos na fila de gravação em trânsito para o disco.
- `queue_capacity`: Capacidade total de blocos da fila na sessão.
- `retained_queue_bytes`: Reserva contabilizada na última leitura da fila ativa.
- `last_retained_queue_bytes`: Última medição da sessão após liberar a fila.
- `overflow_policy`: Política ativa (`"stop"`, `"drop"` ou `"block"`).

---

## 7. Cobertura de Testes

Os critérios são validados pela suíte Google Test `RecordingQueueControlTest` (`tests/recording/recording_queue_control_test.cpp`, executável `librescope_tests`, registrada no CTest via `gtest_discover_tests` como `core.RecordingQueueControlTest.*`):

| Caso de Teste | Validação |
|---|---|
| `PolicyStopOnOverflow` | Sink lento com StopOnOverflow rejeita o bloco excedente, define `BufferOverflow` e drena os blocos válidos. |
| `PolicyDropAndRecordGapWithCaptureFile` | Sink lento com DropAndRecordGap gera `.lsrec` com `Flag_GapDetected` verificado por `CaptureReader`. |
| `PolicyBlockProducer` / `PolicyBlockProducerTimeout` | Backpressure sem perda; timeout dispara `BufferOverflow`. |
| `EmergencyAbortDeterministicTime` / `EmergencyAbortWakesBlockedProducer` / `SinkFailureWakesBlockedProducer` | Aborto e falha de escrita acordam o produtor e preservam o erro. |
| `MemoryAndInFlightAccounting` / `LargeCapacityRetainsOnlyPeakBacklog` | Contabilidade de bytes; só os slots do pico crescem. |
| `MemoryBudgetCapsBacklogAndReleasesItAfterDrain` | Teto de RAM recusa com slots livres; bloco maior que o teto entra em fila vazia; memória devolvida após drenar. |
| `RepeatedBudgetSaturationAndDrainCycles` (rodada 2) | Cinco ciclos de saturação por bytes e drenagem: sem catraca de memória, cada ciclo marca exatamente uma lacuna, `rejected == memory_rejections == gaps_detected`. |
| `FinishDuringBacklogDrainsAcceptedBlocks` (rodada 2) | Stop com 200 blocos pendentes grava todos, em ordem, sem abandonos. |
| `BlockProducerWaitsOnMemoryBudget` (rodada 2) | Em `block`, o teto de bytes também aplica backpressure, sem recusa. |
| `PendingProbeKeepsFlushingWhileSinkHoldsData` | Flush periódico continua sem novas escritas enquanto o sink guarda dados. |
| `Raw16PreservationInQueue` / `PreviewDecouplingUnderHeavyLoad` | Raw16 preservado; UI lenta não causa perda na gravação. |

### 7.1 Observações da rodada 2 (02/12/2026, Pi 4)

- **Telemetria no serviço:** o `RecordingReport` não traz `memory_rejections`, `trimmed_bytes` nem `memory_budget_bytes`; o caminho `--serve` usa sempre o teto automático (sem opção no RPC). `rejected_blocks` inclui as recusas por memória. Não foi alterado porque o codec do RPC é posicional e um campo novo quebraria clientes de outra versão.
- **Custo fixo:** com 4.096 slots vazios a fila retém ~3,9 MiB (~990 B por slot) antes de qualquer backlog.
- **Encerramento = drenagem:** o stop grava todo o backlog aceito. Com rotação a cada bloco e outro processo gravando 256 MB com fsync no mesmo pendrive, uma criação de segmento levou 2,4 s, a espera na fila chegou a 9,2 s e o encerramento passou de 3,0 s para 11,2 s, sem perda. Dimensione `TimeoutStopSec` pelo tempo de drenagem e de sincronização, não pela duração do bloco.
