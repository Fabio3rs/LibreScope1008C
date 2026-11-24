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
| - mutex trylock   |                               | - 8 slots fixos    |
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

1. **Slots Pré-Alocados:** A `RecordingQueue` possui capacidade fixa (`capacity = 8` blocos de lote).
2. **Preservação de `raw16` Zero-Copy / Zero-Recalculação:**
   - As amostras brutas de 12 bits (`RawSample`, inteiros de 16 bits `0..4095`) são preservadas diretamente em `raw_channels` sem recálculo de ponto flutuante nem reconversão para Volts na fila.
   - Quando a gravação é configurada como `--storage raw`, o `CaptureWriter` grava diretamente da memória bruta de 16 bits para o payload binário do arquivo.
3. **Métricas de Ocupação:**
   - `in_flight_bytes()`: Calcula em tempo real o volume de bytes de memória atualmente enfileirados nos blocos ativos da fila.
   - `allocated_memory_bytes()`: Retorna o teto total de memória alocado pelos vetores dos slots.
4. **Teto Garantido (< 64 MB):**
   - Com 8 slots e o tamanho máximo de payload por bloco de 40.000 pontos em 8 canais ($40.000 \times 8 \times (4 + 2)\text{ bytes} \approx 1,92\text{ MB}$ por slot), a fila ocupa no máximo $\approx 15,4\text{ MB}$, rigorosamente inferior ao teto de 64 MB.

---

## 5. Abort de Emergência (`emergency_abort`)

Para situações de encerramento forçado da sessão (cancelamento pelo usuário, perda de conexão USB ou erro irrecuperável de hardware):

- Método: `queue.emergency_abort(std::optional<core::DeviceError> error)`
- **Tempo Determinístico (< 100 ms):**
  - Sinaliza atomicamente `emergency_aborted_ = true`.
  - Notifica todas as variáveis de condição (`available_.notify_all()` e `space_available_.notify_all()`).
  - O thread consumidor abandona imediatamente todos os slots pendentes (`statistics_.abandoned += size_`), não tenta executar chamadas pendentes de `flush()` e encerra a thread de escrita.
  - Testes em `tests/test_recording_queue_control.cpp` confirmam encerramento imediato (< 1 ms medido, teto aceito < 100 ms) mesmo com sink simulando lentidão de 200 ms por bloco.

---

## 6. CLI e Telemetria de Serviço Local

### 6.1 Opção de Linha de Comando no `librescope_acqd`
```bash
librescope_acqd --device usb --output sessao.lsrec --queue-policy <stop|drop|block>
```
- `--queue-policy stop`: Interrompe gravação com erro em caso de fila cheia (padrão).
- `--queue-policy drop`: Descarta blocos excedentes registrando `Flag_GapDetected`.
- `--queue-policy block`: Bloqueia o produtor aguardando vaga na fila (timeout padrão de 1000 ms).

### 6.2 Telemetria JSON no Serviço Local (`local_server`)
No endpoint `{"op": "recording", "v": 1}`, foram adicionados os novos campos:
- `preview_dropped_frames`: Contagem acumulada de frames de tela descartados pelo Preview devido a sobrecarga da UI.
- `in_flight_bytes`: Bytes de dados atualmente retidos na fila de gravação em trânsito para o disco.
- `queue_capacity`: Capacidade total de blocos da fila (8).
- `overflow_policy`: Política ativa (`"stop"`, `"drop"` ou `"block"`).

---

## 7. Cobertura de Testes

Os critérios de aceite da tarefa G15 são validados pela suíte `tests/test_recording_queue_control.cpp` (registrada no CTest como `TestRecordingQueueControl`):

| Caso de Teste | Validação |
|---|---|
| `test_policy_stop_on_overflow` | Sink lento com política StopOnOverflow rejeita bloco excedente, define `BufferOverflow` e drena blocos válidos. |
| `test_policy_drop_and_record_gap_with_capture_file` | Sink lento com política DropAndRecordGap gera arquivo `.lsrec` com `Flag_GapDetected` verificado por `CaptureReader`. |
| `test_policy_block_producer` | Backpressure sob produtor assíncrono drena 100% dos blocos sem perda (`rejected == 0`). |
| `test_policy_block_producer_timeout` | Timeout configurado (40 ms) dispara `BufferOverflow` caso o sink demore mais que o limite. |
| `test_emergency_abort_deterministic_time` | Abort de emergência fecha o worker em tempo determinístico (< 100 ms) sob backlog cheio. |
| `test_memory_and_in_flight_accounting` | Bytes em trânsito batem com os lotes e teto de memória alocada é inferior a 64 MB. |
| `test_raw16_preservation_in_queue` | Amostras cruas do ADC (12 bits inteiros) são preservadas na íntegra sem recálculo. |
| `test_preview_decoupling_under_heavy_load` | UI lenta consultando preview não causa nenhum drop na gravação em disco. |
